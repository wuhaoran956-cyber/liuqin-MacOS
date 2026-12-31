// SPDX-License-Identifier: BSD-2-Clause-Patent
// Runs the shader that puts a frame on the panel (Conversion::Turn), thread by thread: every value it depends on is put in for the instruction
// that reads it, and NIR's constant folding does the rest. What it stores is compared with the rule in screen_rows.h.
[[maybe_unused]] static int printShaders();
#define main printShaders
#include "../../backend/builtin_shaders.cc"
#undef main
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include "util/half_float.h"

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

namespace {

std::map<uint64_t, uint32_t> memory, stored;           // words, by their addresses
constexpr uint64_t record = 0x7ffffff0;
uint32_t thread[2];

uint64_t addressOf(const nir_src &src) { return nir_src_as_uint(src); }

bool answer(nir_builder *b, nir_intrinsic_instr *instr, void *) {
    b->cursor = nir_before_instr(&instr->instr);
    nir_def *value = nullptr;
    switch (instr->intrinsic) {
    case nir_intrinsic_load_workgroup_id:
        value = nir_imm_ivec3(b, thread[0] / adreno::conversionThreads, thread[1] / adreno::conversionThreads, 0);
        break;
    case nir_intrinsic_load_local_invocation_id:
        value = nir_imm_ivec3(b, thread[0] % adreno::conversionThreads, thread[1] % adreno::conversionThreads, 0);
        break;
    case nir_intrinsic_load_push_constant:
        CHECK(nir_src_as_uint(instr->src[0]) == shader::recordAddressOffset(shader::Stage::Compute));
        value = nir_imm_ivec2(b, uint32_t(record), uint32_t(record >> 32));
        break;
    case nir_intrinsic_load_global: {
        if (!nir_src_is_const(instr->src[0])) return false;
        nir_const_value words[NIR_MAX_VEC_COMPONENTS] = {};
        CHECK(instr->def.bit_size == 32);
        for (unsigned i = 0; i < instr->def.num_components; i++) {
            const auto word = memory.find(addressOf(instr->src[0]) + 4 * i);
            CHECK(word != memory.end());               // it reads nothing outside the frame's rows and the record
            words[i].u32 = word->second;
        }
        value = nir_build_imm(b, instr->def.num_components, 32, words);
        break;
    }
    case nir_intrinsic_store_global:
        if (!nir_src_is_const(instr->src[0]) || !nir_src_is_const(instr->src[1])) return false;
        CHECK(nir_src_bit_size(instr->src[0]) == 32);
        for (unsigned i = 0; i < nir_src_num_components(instr->src[0]); i++)
            CHECK(stored.emplace(addressOf(instr->src[1]) + 4 * i, nir_src_comp_as_uint(instr->src[0], i)).second);
        nir_instr_remove(&instr->instr);
        return true;
    default:
        printf("%s\n", nir_intrinsic_infos[instr->intrinsic].name);
        CHECK(!"known");
    }
    nir_def_replace(&instr->def, value);
    return true;
}

void run(const nir_shader_compiler_options *options) {
    nir_shader *shader = conversion(options, turn);
    for (bool progress = true; progress;) {
        progress = nir_shader_intrinsics_pass(shader, answer, nir_metadata_none, nullptr);
        progress |= nir_opt_constant_folding(shader);
        progress |= nir_opt_copy_prop(shader);
        progress |= nir_opt_dead_cf(shader);
        progress |= nir_opt_remove_phis(shader);
        progress |= nir_opt_dce(shader);
    }
    nir_foreach_function_impl(impl, shader)
        nir_foreach_block(block, impl)
            nir_foreach_instr(instr, block)
                CHECK(instr->type != nir_instr_type_intrinsic);
    ralloc_free(shader);
}

float encoded(float x) { return x <= 0.0031308f ? x * 12.92f : 1.055f * powf(x, 1 / 2.4f) - 0.055f; }

void check(const nir_shader_compiler_options *options, bool half, bool linear) {
    // More than a threadgroup wide, rows with room at their ends, and a frame across a multiple of 4 GiB.
    constexpr uint32_t width = 40, height = 24;
    const adreno::ScreenRows rows = {.frame = 0x1fffffe00, .screen = 0x4fffffc00, .frameBytesPerRow = height * (half ? 8 : 4) + 32,
                                     .screenBytesPerRow = width * 4 + 64, .width = width, .half = half, .linear = linear};
    memory.clear();
    stored.clear();
    for (size_t i = 0; i < sizeof(rows); i += 4)
        memcpy(&memory[record + i], reinterpret_cast<const char *>(&rows) + i, 4);
    std::map<std::pair<uint32_t, uint32_t>, std::array<int, 3>> frame;   // blue, green, red
    srand(1);
    for (uint32_t y = 0; y < width; y++) {
        for (uint32_t x = 0; x < height; x++) {
            const uint64_t at = rows.frame + uint64_t(y) * rows.frameBytesPerRow + x * (half ? 8 : 4);
            std::array<int, 3> &color = frame[{x, y}];
            if (!half) {
                for (int &c : color) c = rand() % 256;
                memory[at] = color[0] | color[1] << 8 | color[2] << 16 | uint32_t(rand() % 256) << 24;
                continue;
            }
            uint16_t texel[4];
            for (int c = 0; c < 4; c++) {
                texel[c] = _mesa_float_to_half((rand() % 1400 - 200) / 1000.0f);   // also below zero and above one
                const float value = fminf(fmaxf(_mesa_half_to_float(texel[c]), 0), 1);
                if (c < 3) color[2 - c] = lrintf((linear ? encoded(value) : value) * 255);
            }
            memory[at] = texel[0] | uint32_t(texel[1]) << 16;
            memory[at + 4] = texel[2] | uint32_t(texel[3]) << 16;
        }
    }
    for (thread[1] = 0; thread[1] < height / adreno::screenBlock; thread[1]++)
        for (thread[0] = 0; thread[0] < width / adreno::screenBlock; thread[0]++)
            run(options);
    CHECK(stored.size() == width * height);
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            const auto pixel = stored.find(rows.screen + uint64_t(y) * rows.screenBytesPerRow + x * 4);
            CHECK(pixel != stored.end() && pixel->second >> 24 == 0xff);
            const std::array<int, 3> &color = frame.at({y, width - 1 - x});
            for (int c = 0; c < 3; c++)
                CHECK(abs(int(pixel->second >> 8 * c & 255) - color[c]) <= (linear ? 1 : 0));
        }
    }
}

}  // namespace

int main() {
    const struct fd_dev_id id = {.chip_id = shader::chipID};
    const struct fd_dev_info info = fd_dev_info(&id);
    const struct tu_compiler_options wanted = {};
    struct tu_compiler compiler;
    CHECK(tu_compiler_init(&compiler, &id, &info, &wanted, info.props.max_sets - 1, info.props.supports_double_threadsize, shader::ucheTrapBase,
                           vk_default_allocator()) == VK_SUCCESS);
    const nir_shader_compiler_options *options = ir3_get_compiler_options(compiler.ir3);
    check(options, false, false);
    check(options, true, false);
    check(options, true, true);
    printf("turned frames: all passed\n");
}
