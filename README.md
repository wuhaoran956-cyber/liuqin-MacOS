# liuqin macOS 27.3 — mac001 (shim / HFS 测试路线)

Xiaomi Pad 6 Pro（**liuqin / SM8475 / Adreno 730**）运行 macOS 27.3（**26C5035r**）的独立工作区。
本仓库只包含 **macOS / mac001** 路线的源码、补丁、构建脚本和文档；**不依赖、不引用也不修改** iPadOS 的 `speaker257` / `speaker258` 工作树或任何公共上游工作树。

> 本仓库默认且已实机验证的配置是 **8 GiB + 128/256 GB UFS（GPT 分区 `hfs` 32 GiB 测试区）**。
> **12 GiB 机型是独立适配分支**，不能直接套用 8 GiB 的内存参数；步骤见 [`docs/12G-ADAPT.md`](docs/12G-ADAPT.md)。

## 本分支：仅更新使用 Actions #73 初始化的 mac001（8 GiB，天马屏）

本分支从 #68 `5084338c` 合入 #73 的 Wi-Fi 和唤醒修复。保留屏幕键盘、键盘盖状态、Finder 偏好和两种 Metal 后端；默认 `gpu-turnip=0`（NativeAdrenoMetal V2）。亮屏沿用 #68 的 `gpu-dcvs-min=5`，息屏仍可降至 220 MHz。**仅有主机测试，不能当成平板实测。**

此分支的 Actions 只用于现有安装，不要按后文首次安装说明操作。必须同时选中 `with_wireless` 和 `skip_hfs_root`。CI 从同一仓库的产物 18360559453 读取 #73 普通镜像；ZIP 或 IMG 摘要错误、产物过期、原种子缺失时停止，不自动再造种子。使用新的干净构建目录，不要复用其它安装的缓存。

- 先在本地安全保存 RSA 接收私钥，仅将匹配的 X.509 **公有**证书（DER 编码后转单行 Base64）作为 `recipient_der`。不要把私钥、固件、镜像、种子或设备标识提交到仓库。
- CI 重建内核、两种 GPU 插件、无线组件、键盘和信任文件。只打包普通版；强制检查 8 GiB 布局、启动选项、原始种子、APFS 卷配置、板卡标识、插件及配套信任文件。通过后仅上传 CMS 加密文件 `mac001.img.cms`，不包含初始化版、系统根镜像或明文日志包。
- 先核对构建提交、运行记录和产物摘要，再在本地用接收私钥解密（OpenSSL 3，`cms -decrypt -binary -inform DER`）。只在解密成功后，用以下命令复核（Python 3.11+）。`BASE` 是 #73 精确的普通 IMG 或原产物 ZIP，`UPDATE` 是解密后的候选普通 IMG。即使校验通过，仍需由机主确认后再做一次非破坏性实机验证。临时启动不会刷写 boot，但系统启动时会更新 Data 上的组件，重要资料应先备份。

```sh
python3 scripts/test-mac001-update.py "$BASE" -v
python3 scripts/mac001-update.py "$BASE" --check "$UPDATE"
```

## 当前状态

- **8 GiB**：可构建、可启动到 macOS 桌面；Wi‑Fi/蓝牙、音频、触摸、显示、NativeMetal V2 等已实机使用。
- **快充**：双电量计认证与小米 UVDM 握手曾实机验证通过（小米 90 W USB‑A 特殊口 + 原装 A‑C 线，`adapter-id=0x7561`、`apdo-max/power-max=67`、`pd-verified=1`）；实际功率由充电固件按电量/温度调节，低电量下的 67 W 实际功率仍待验证。
- **12 GiB**：未验证，必须按 [`docs/12G-ADAPT.md`](docs/12G-ADAPT.md) 单独适配。

### 已知问题（截至 2026-12-27）

1. **图标/玻璃层条纹**：菜单栏电池/Wi‑Fi、通知图标、桌面小组件小图标、System Settings 的 Weather 图标会间歇出现横向条纹（截屏可见；点一下电池/重绘暂时恢复，过一会又出现）。desk131–136 已排除 desk117/118/120/132 以及 220 MHz 空闲下限；当前工作树 Metal 已回退到 desk116 状态，根因仍未定位。
2. **电量计异常**：当前电量计读数/状态存在不正常情况（与快充认证链路、电量/健康度显示相关的问题仍需排查）。
3. **Apple 互联（AirDrop / 接力 / Continuity）**：不可用。缺少 `awdl0` 数据面（WifiAwdl + `nw_wifi_awdl_*` ABI）和蓝牙 LE advertising / Continuity 支持；参考方案见 `AGENTS.md`。
4. **视频编解码**：VPU2 视频硬解/编码未实现，视频编解码能力不完整。
5. **微信提示无空间**：微信误报/提示存储空间不足，原因未定位（可能涉及 14 GiB Data overlay、HFS 分区容量上报或磁盘空间检查）。
6. **Safari / Finder 窗口缩放**：仍受 WebKit/AppKit CPU 软件光栅化路径（`CA::OGL::SW` / CoreText）限制，与 Metal 驱动无关。
7. **Edge Skia Graphite**：Graphite/Dawn 路径在 Adreno 上很慢；当前规避为关闭 Skia Graphite（恢复 ANGLE Metal Ganesh），驱动层未优化该路径。
8. **睡眠后网络**：有“睡醒后 Wi‑Fi 已连接但不发包”的未确认报告，尚未定位。
9. **内存上限**：8 GiB 机型可用约 5.75 GiB（5886 MiB），其余被 PIL/MTE/TZApps/HYP 等固件预留占用，不能安全扩充；换 UEFI 启动也无法回收这些固定预留。
10. **12 GiB 机型**：内存参数与 8 GiB 不同，未验证，禁止直接使用 8 GiB 镜像/参数。

详见 [`docs/STATUS.md`](docs/STATUS.md) 和 [`AGENTS.md`](AGENTS.md)。

## 存储边界（非常重要）

**所有镜像只允许写入 GPT 分区 `hfs`。Android 的 `userdata` 分区绝对禁止读取、写入、格式化或 `fastboot flash`。**

默认 `device/board.toml`：

```toml
[userdata]
partition = "hfs"          # 实际写入/挂载的 GPT 分区名
first_lba = 53343227       # LUN 0，4096 B LBA
last_lba  = 61731834       # 32 GiB 测试窗口
```

- 根镜像 `images/hfs-root-liuqin-mac001.simg` → **`fastboot flash hfs ...`**
- 启动镜像 `images/shim-boot-liuqin-mac001.img` / `...-hfs-init.img` → **`fastboot boot ...`**（不刷 `boot`）
- 启动参数里用 `ufsroot=hfs` 选择该分区；内核 `ShengUfs` 只会在 `ufsroot` 指定的 GPT 分区内读写。
- 如果你的机器/测试盘不是 `hfs`，必须先阅读 [`docs/BUILD-mac001.md`](docs/BUILD-mac001.md#分区目标与写入位置) 修改分区名、LBA 和 `ufsroot`，不要直接把 `hfs` 镜像刷到别的分区。

## 目录

```text
env.sh                 可移植环境脚本（不依赖 iPadOS 目录）
AGENTS.md              给接手 AI/开发者的完整交接说明（先读）
README.md              本文件
firmware/              ABL DTB 与固件说明
device/                liuqin macOS 27.3 设备树 + mac001 修改
core/UniXNU/           pinned UniXNU 核心与子模块源码（含本地 16K/HFS 适配）
core/ionetworking/     IONetworkingFamily ABI 输入
core/mac-inputs/       UniXNU-sheng macOS 27.3 ABI 输入
migration/             NativeMetal V2 构建树（脚本、profile、补丁、NativeMetal 源码）
shim/                  LIUQIN01/03 shim loader 源码
shim-tools/            ADT、mkpayload_v3、mkbootimg 等主机工具
scripts/               构建、校验、打包、日志脚本
docs/                  构建/外部依赖/12G 适配/分区/状态文档
patches/               历史补丁（当前源码修改已直接保存在树中）
```

构建产物 `images/`、`logs/`、`core/UniXNU/out/`、`migration/build/`、`refs/`、`tools/` 二进制等通过 `.gitignore` 排除，不入库。

## 快速开始（8 GiB）

```bash
source ./env.sh
bash scripts/check-deps-mac001.sh
# 按 docs/BUILD-mac001.md 拉取 IPSW/依赖与生成 Data seed 后：
bash scripts/build-all-mac001.sh
```

完整步骤（包括 macOS 26.7 + Xcode 26.6、Homebrew 工具、IPSW 26C5035r、Mesa、14 GiB Data seed、根镜像）见：

- [`docs/BUILD-mac001.md`](docs/BUILD-mac001.md) — 从干净 clone 到出镜像
- [`docs/EXTERNAL-DEPS.md`](docs/EXTERNAL-DEPS.md) — 所有外部依赖与版本
- [`docs/12G-ADAPT.md`](docs/12G-ADAPT.md) — 12 GiB 单独适配步骤
- [`docs/read-logs.md`](docs/read-logs.md) — 设备端/构建端日志读取
- [`docs/HFS-TEST-mac001.md`](docs/HFS-TEST-mac001.md) — 实机测试流程
- [`docs/PUSH-GITHUB.md`](docs/PUSH-GITHUB.md) — 源码 tar 包与推送 GitHub 步骤

## 实机命令（由机主执行；仅 `hfs`）

```sh
fastboot getvar partition-size:hfs      # 可选只读检查：期望 34359738368
fastboot flash hfs /Volumes/share/hfs-root-liuqin-mac001.simg
fastboot boot  /Volumes/share/shim-boot-liuqin-mac001-hfs-init.img   # 首次初始化 Data overlay（会重置 hfs 内 Data）
fastboot boot  /Volumes/share/shim-boot-liuqin-mac001.img            # 正常持久化启动
```

**严禁执行 `fastboot flash userdata`。** 本仓库不提供刷机脚本，只提供镜像构建命令与 `fastboot` 示例。

## 日志

- 设备端（macOS Terminal）：`bash scripts/read-logs-mac001.sh`，或 `--full` / `-o FILE`，说明见 [`docs/read-logs.md`](docs/read-logs.md)。
- 主机端构建日志：`bash scripts/read-build-logs-mac001.sh list|errors|tail`。
