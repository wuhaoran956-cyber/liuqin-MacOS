// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "compiler.h"
#include "machine_code.h"

#include <llvm/Analysis/AliasAnalysis.h>
#include <llvm/Analysis/AssumptionCache.h>
#include <llvm/Analysis/InstructionSimplify.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/OptimizationRemarkEmitter.h>
#include <llvm/Analysis/ProfileSummaryInfo.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/PassInstrumentation.h>
#include <llvm/IR/PassManager.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Transforms/Scalar/LoopUnrollPass.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Utils/Evaluator.h>
#include <llvm/Transforms/Utils/Local.h>
#include <llvm/Transforms/Utils/LoopUtils.h>

namespace compiler {
namespace {

constexpr uint64_t kMostInstructions = 8192;

// Takes out what constants decide.
void fold(llvm::Function &function) {
    const llvm::SimplifyQuery query(function.getParent()->getDataLayout());
    for (bool progress = true; progress;) {
        progress = false;
        for (auto &instruction : llvm::make_early_inc_range(llvm::instructions(function)))
            if (auto *value = llvm::simplifyInstruction(&instruction, query.getWithInstruction(&instruction)); value && value != &instruction) {
                progress |= !instruction.use_empty();
                instruction.replaceAllUsesWith(value);
                if (llvm::isInstructionTriviallyDead(&instruction)) instruction.eraseFromParent();
            }
        for (auto &block : function) progress |= llvm::ConstantFoldTerminator(&block, true);
        progress |= llvm::removeUnreachableBlocks(function);
    }
}

// Program-scope constants that depend on function constants are computed by a function that runs before the entry point. All it reads is
// known here, so its results take its place, and what they decide is taken out. Otherwise Core Animation's general shader chooses between a
// buffer and such a constant while it runs, and one pointer of NIR's cannot lead into both.
void runConstructors(llvm::Module &module) {
    auto *list = module.getNamedGlobal("llvm.global_ctors");
    auto *entries = list && list->hasInitializer() ? llvm::dyn_cast<llvm::ConstantArray>(list->getInitializer()) : nullptr;
    if (!entries) return;
    for (auto &function : module)
        if (function.getName().starts_with("air.normalize_function_constant_predicate"))
            while (!function.use_empty()) {
                auto *call = llvm::cast<llvm::CallInst>(function.user_back());
                call->replaceAllUsesWith(call->getArgOperand(0));
                call->eraseFromParent();
            }
    for (auto &global : module.globals()) {
        if (global.getAddressSpace() != Constant || !global.hasInitializer()) continue;
        if (llvm::isa<llvm::UndefValue>(global.getInitializer())) global.setInitializer(llvm::Constant::getNullValue(global.getValueType()));
        global.setExternallyInitialized(false);
        global.setLinkage(llvm::GlobalValue::InternalLinkage);
    }
    const llvm::TargetLibraryInfoImpl libraries{llvm::Triple(module.getTargetTriple())};
    const llvm::TargetLibraryInfo library(libraries);
    llvm::Evaluator evaluator(module.getDataLayout(), &library);
    for (auto &entry : entries->operands()) {
        auto *function = llvm::dyn_cast<llvm::Function>(llvm::cast<llvm::Constant>(entry)->getAggregateElement(1u)->stripPointerCasts());
        llvm::Constant *result = nullptr;
        if (!function || !evaluator.EvaluateFunction(function, result, llvm::SmallVector<llvm::Constant *>())) return;
    }
    for (auto &[global, value] : evaluator.getMutatedInitializers()) global->setInitializer(value);
    for (auto &global : module.globals())
        if (global.getAddressSpace() == Constant) global.setConstant(true);
    list->eraseFromParent();
    for (auto &function : module)
        if (!function.isDeclaration()) fold(function);
}

// Metal's front end marks loops for its back end to unroll. Variables indexed by such a loop's counter fit in registers only after that. NIR
// unrolls the short ones. Leaves a function alone that would grow beyond reason (MPS's recurrent networks).
void unrollLoops(llvm::Function &function) {
    llvm::ModuleAnalysisManager modules;
    llvm::FunctionAnalysisManager functions;
    modules.registerPass([] { return llvm::PassInstrumentationAnalysis(); });
    modules.registerPass([] { return llvm::ProfileSummaryAnalysis(); });
    functions.registerPass([] { return llvm::PassInstrumentationAnalysis(); });
    functions.registerPass([&] { return llvm::ModuleAnalysisManagerFunctionProxy(modules); });
    functions.registerPass([] { return llvm::DominatorTreeAnalysis(); });
    functions.registerPass([] { return llvm::LoopAnalysis(); });
    functions.registerPass([] { return llvm::AssumptionAnalysis(); });
    functions.registerPass([] { return llvm::TargetLibraryAnalysis(); });
    functions.registerPass([] { return llvm::TargetIRAnalysis(); });
    functions.registerPass([] { return llvm::ScalarEvolutionAnalysis(); });
    functions.registerPass([] { return llvm::OptimizationRemarkEmitterAnalysis(); });
    functions.registerPass([] { return llvm::AAManager(); });

    auto &loops = functions.getResult<llvm::LoopAnalysis>(function);
    auto &evolution = functions.getResult<llvm::ScalarEvolutionAnalysis>(function);
    uint64_t unrolled = 0;
    for (auto &block : function) {
        uint64_t copies = 1;
        for (auto *loop = loops.getLoopFor(&block); loop; loop = loop->getParentLoop())
            if (llvm::hasUnrollTransformation(loop) == llvm::TM_ForcedByUser) copies *= std::max(1u, evolution.getSmallConstantTripCount(loop));
        unrolled += copies * block.size();
    }
    if (unrolled > kMostInstructions) return;

    llvm::FunctionPassManager passes;
    passes.addPass(llvm::LoopUnrollPass(llvm::LoopUnrollOptions(2).setPartial(false).setRuntime(false).setPeeling(false)));
    passes.addPass(llvm::SROAPass(llvm::SROAOptions::PreserveCFG));
    passes.run(function, functions);
}

// Whether an index that only the running function knows leads into a private variable, which keeps it out of registers.
bool indexesVariables(const llvm::Module &module) {
    for (auto &function : module)
        for (auto &instruction : llvm::instructions(function))
            if (auto *step = llvm::dyn_cast<llvm::GetElementPtrInst>(&instruction);
                step && !step->hasAllConstantIndices() && llvm::isa<llvm::AllocaInst>(llvm::getUnderlyingObject(step)))
                return true;
    return false;
}

}  // namespace

struct Compiler::State {
    CodeGenerator generator;
};

Compiler::Compiler(std::unique_ptr<State> state) : state(std::move(state)) {}
Compiler::~Compiler() = default;

std::unique_ptr<Compiler> Compiler::create(std::string &error) try {
    return std::unique_ptr<Compiler>(new Compiler(std::make_unique<State>()));
} catch (const std::exception &e) {
    error = e.what();
    return nullptr;
}

std::variant<std::vector<uint8_t>, std::string> Compiler::compile(std::span<const uint8_t> bitcode, const shader::CompileKey &key) try {
    llvm::LLVMContext context;
    llvm::StringRef bytes(reinterpret_cast<const char *>(bitcode.data()), bitcode.size());
    auto module = llvm::parseBitcodeFile(llvm::MemoryBufferRef(bytes, "function"), context);
    if (!module) return "The function's bitcode cannot be read: " + llvm::toString(module.takeError());
    runConstructors(**module);
    const EntryPoint entry = readEntryPoint(**module);
    if (entry.stage != key.stage) return "The function is not of the stage its key names";
    if (key.codedTextures && key.stage == shader::Stage::Vertex) return "Textures of video or BGR10_XR are not supported in vertex functions";
    if (entry.patchVertices != key.tessellation.vertices) return "The function is not made for the pipeline's patches";

    struct Reply {
        std::vector<uint8_t> bytes;
        unsigned privateAccesses;
    };
    auto translate = [&] {
        auto [stages, stage] = Translator(entry, **module, key, state->generator.options()).run();
        Reply reply{std::vector<uint8_t>(sizeof stage)};
        reply.privateAccesses = state->generator.generate(std::move(stages), key, entry.maxTotalThreads, stage, reply.bytes);
        memcpy(reply.bytes.data(), &stage, sizeof stage);
        return reply;
    };
    Reply reply = translate();
    if (reply.privateAccesses && indexesVariables(**module)) {
        for (auto &function : **module)
            if (!function.isDeclaration()) unrollLoops(function);
        if (!indexesVariables(**module))
            if (Reply unrolled = translate(); unrolled.privateAccesses < reply.privateAccesses) reply = std::move(unrolled);
    }
    return std::move(reply.bytes);
} catch (const std::exception &e) {
    return std::string(e.what());
}

}  // namespace compiler
