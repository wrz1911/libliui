# 测试

> 状态：当前测试指南（2026-12-23 整理）。逐轮历史测试记录已归档到
> [`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)；
> 当前实现状态见 [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)，
> CI 与安装 smoke 见 [`CI.md`](CI.md)。

## 0. 环境角色（2026-12-20 用户约定）

- **开发机**（本机，`~/jing/libliui`，Arch + KDE Wayland）：改代码、
  增量构建与 Wayland/GUI 测试，并在干净 `BUILDDIR`/`PKGDEST`/`SRCDEST` 下
  用 `packaging/arch/PKGBUILD` 执行 `makepkg` 打包（`source` 指向本地 git
  `main`，打包前先提交代码）。**本机绝不执行 `pacman -U` 安装景包**。
- **真实用户平台 `note`**（`ssh note`，192.168.1.3，wrz，Arch + KDE
  Plasma/Wayland）：接收开发机打好的 `libliui` / `libliui-jing` 双包，核对
  SHA256 一致后用**同一条** `sudo pacman -U` 同时安装并重启用户服务实测；
  无头 RPC 服务端（`libliui-jing-rpc.service`）与 `libliui-unixd` 也部署在
  这里。打包格式只保留 `packaging/arch/`（Arch），暂不提供其他发行版配置。
- **CI 容器 `libliui-ci`**（`ssh libliui-ci`，路由器上的 Arch 容器，root，
  4 核 8 GiB，无 `/dev/dri` 与 Wayland 会话）：与 GitHub Actions
  （`.github/workflows/ci.yml` → `scripts/ci.sh` 预设矩阵 + 文档链接/World
  覆盖检查、`scripts/install_smoke.sh`、ASan 预设）一样跑测试。容器里没有
  Wayland 会话，`jing.*` GUI 测试会打印 `SKIP: no Wayland session`
  （脚本返回 0，但 CTest 按 `SKIP_REGULAR_EXPRESSION` 标为 Skipped），
  纯 C++ 单元测试照常执行。仓库源码可从 GitHub 直接 clone 进容器
  （容器能访问 github.com 与 Arch 镜像）。

## 0.1 验证入口（本地增量优先，CI 全量矩阵）

- **本地默认走增量**（纪律见 [`../AGENTS.md`](../AGENTS.md)）：只构建改动
  影响的库/应用 target 与对应测试 target，再用 `ctest --preset <name> -R '...'`
  点名跑相关测试，或直接单跑 `tests/jing/test_jing_*.py <二进制>`；景的 UI、
  面板、菜单、World 节点和 RPC 改动优先用 `scripts/lap` 做真窗冒烟与截图核对。
- **防旧二进制假失败（B-746）**：跑 `ctest -R` 前务必把该测试对应的测试
  target 一起增量构建（只构建 `libliui_jing` 不会更新测试二进制或旧
  `libliui_unixd`）。
- **全量入口**：`cmake --workflow --preset verify-jing-release` 与
  `scripts/ci.sh` 预设矩阵由 GitHub Actions CI 执行；本地只在用户明确要求
  全量验证或跨模块公共 ABI 大改并说明理由时运行。
- 依赖 Wayland/GPU/AT-SPI/密钥环等前置条件的测试会打印 `SKIP: ...`；
  CMake 对每个测试设置 `SKIP_REGULAR_EXPRESSION "SKIP:"`，CTest 把它们
  显示为 `***Skipped` 并列入 “The following tests did not run”，不再混入
  Passed（B-747）。看结果时同时看 Passed / Failed / Skipped。

## 1. 基线

- Linux 唯一支持目标与硬基线：Clang 23+、C++26、systemd、Wayland、Vulkan；
- 唯一验收环境为 Arch Linux rolling、x86-64-v3；非滚动发行版和更老 CPU 不在测试范围；
- 不把 X11、Windows/macOS 或旧编译器当成测试路径；
- 无头测试使用独立的 headless 后端，不冒充用户可见窗口后端；
- 测试与库实现同样使用 Clang，保持同一编译基线。

## 2. 必测层次

### 2.1 C ABI 与头文件

- 每个公共 C 头分别用 C 和 C++ 编译；
- C++26 封装头编译与 `std::expected` 错误路径测试；
- 公共结构体 `struct_size`、字段偏移/大小、枚举常量和导出符号进入 ABI baseline；
- 新增字段后，用旧结构大小的调用方仍能正确工作；
- 版本号和 ABI 检查必须在发布前运行。

### 2.2 core

- systemd `sd-event` 循环中的 fd、定时器和任务调度；
- Wayland 窗口创建/销毁、surface 尺寸、输入事件和焦点；
- 指针、键盘、IME 预编辑/提交、剪贴板、拖放事件；
- 分数缩放、显示器信息和 DPI；
- Vulkan 设备选择、交换链重建、离屏渲染；
- 字体发现、HarfBuzz 整形、CJK 换行、字形图集和图标；
- 窗口销毁后不再访问回调对象，错误路径不泄漏资源。

### 2.3 ui

- 即时模式控件状态、ID 稳定性和布局；
- 输入、焦点、文本编辑、滚动、菜单、模态和提示；
- Light/Dark 两套主题使用同一控件行为；
- 逐帧状态/输入模拟 + 固定字体/固定 DPR 的离屏截图回归；
- 动态尺寸、最小窗口、缩放和重新布局；
- 不依赖 Qt 或真实鼠标键盘的确定性测试。

### 2.4 集成

- 真实 Linux Wayland 会话中的键盘/指针/IME/剪贴板测试；
- 可使用嵌套合成器/虚拟 Wayland 会话，但不使用 X11；
- 关闭全部可选模块时，core/ui 的构建和测试必须通过；
- 每个新增可选模块都提供独立的编译开关测试矩阵；
- 媒体模块接入后在 Linux/QEMU/PipeWire 等目标上单独测试。

## 3. 图形测试

- headless/离屏 Vulkan 作为主要快速回归；
- 真实 Wayland 会话用于窗口、缩放、输入法、剪贴板和合成器交互；
- 截图基准记录固定字体、主题、DPR 和设备环境；
- GPU 驱动差异不能作为“结果一致”的绝对保证；失败要保留诊断快照；
- 不把性能数字写成跨机器常数。

## 4. ABI 门禁（实验性 ABI 方法论，以 [ABI-POLICY.md](ABI-POLICY.md) 为准）

- 每次修改公共 C 头或模块 C ABI，必须同步更新 ABI 符号/头快照
  （`tests/core/expected_*_abi*.txt` 等，用 `abi_header_snapshot.py` 生成）、
  `LLM-API-INDEX.md`、相关契约、示例与迁移记录，并通过 ABI 对比检查；
- **未同步快照或迁移记录的 ABI 差异阻断提交与 CI**；实验期**允许有意的**
  签名修改、结构体调整或旧符号变更，但 0.1.0 不作旧二进制兼容承诺，变化
  必须可观察、可复核、有迁移记录；
- ABI 对比使用仓库自研快照/库存检查（`core.abi_symbols`、`core.abi_headers`、
  `core.abi_inventory` 等）与安装消费者 smoke，保留可复核基线产物。

## 5. 暂不覆盖

- Windows、macOS 后端（当前不支持；Windows 仅保留评估，macOS 无限期延后），
  以及对应的 Windows UI Automation / macOS AX 投影；
- 动态插件 ABI（初期不做）；

> 注：Linux AT-SPI 与屏幕阅读器**已纳入覆盖**——`libliui_agency_atspi` 与
> `ui_agency.notepad_atspi`、`ui_agency.preview_atspi`、`jing.atspi` 等真实
> AT-SPI D-Bus 总线测试已落地（无总线环境下按规则 Skipped），Orca 屏幕阅读器
> 亦已在下游应用实测。
- 32 位目标及低于 x86-64-v3 的 CPU（不支持）。

## 6. 执行入口

日常本地验证以增量构建受影响 target + `ctest --preset <name> -R '...'`
定点测试（及景 Python 脚本 / `scripts/lap` 冒烟）为入口；全量
`cmake --workflow --preset verify-jing-release` 仅在用户明确要求或跨模块
公共 ABI 大改时本地运行。CI 的默认预设矩阵、文档链接与 World 覆盖检查、
安装 smoke 与 sanitizer 见 [`CI.md`](CI.md)。历史逐轮测试命令和现场记录见
[`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)。

> 逐轮测试记录（原 §7–§353）已归档到
> [`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)。
