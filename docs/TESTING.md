# 测试

> 状态：当前测试指南（2026-12-23 整理）。逐轮历史测试记录已归档到
> [`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)；
> 当前实现状态见 [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)，
> CI 与安装 smoke 见 [`CI.md`](CI.md)。

## 0. 环境角色（2026-12-20 用户约定）

- **开发机**（本机，`~/jing/libliui`，Arch + KDE Wayland）：改代码、
  Debug/Release 构建、Wayland/GUI 测试，以及 `packaging/arch/makepkg` 打包。
- **真实用户平台 `note`**（`ssh note`，192.168.1.3，wrz，Arch + KDE
  Plasma/Wayland）：用项目里的 PKGBUILD 正常 `makepkg` 打包、`pacman -U`
  安装后运行验证；无头 RPC 服务端（`libliui-jing-rpc.service`）也部署在
  这里。打包只保留 `packaging/arch/`（Arch），暂不提供其他发行版配置。
- **CI 容器 `libliui-ci`**（`ssh libliui-ci`，路由器上的 Arch 容器，root，
  4 核 8 GiB，无 `/dev/dri` 与 Wayland 会话）：与 GitHub Actions
  （`.github/workflows/ci.yml` → `scripts/ci.sh` 预设矩阵 + 文档链接/World
  覆盖检查、`scripts/install_smoke.sh`、ASan 预设）一样跑测试。容器里没有
  Wayland 会话，`jing.*` GUI 测试会打印 `SKIP: no Wayland session`
  （脚本返回 0，但 CTest 按 `SKIP_REGULAR_EXPRESSION` 标为 Skipped），
  纯 C++ 单元测试照常执行。仓库源码可从 GitHub 直接 clone 进容器
  （容器能访问 github.com 与 Arch 镜像）。

## 0.1 验证入口（先构建全部测试目标）

- 完整验证入口：`cmake --workflow --preset verify-jing-release`。它按
  configure → build 全部目标 → test（`jing-release` 预设）的顺序执行，
  包含测试二进制与 `libliui_unixd`；只构建过 `libliui_jing` 的目录直接
  跑 `ctest` 可能因旧二进制/旧 `libliui_unixd` 报假失败（B-746）。
- 其他预设按同样方式：`cmake --build --preset <name>` 构建全部目标，再
  `ctest --preset <name>`。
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

## 4. ABI 门禁

- 每次修改公共 C 头或模块 C ABI，更新 ABI 记录并运行对比；
- 旧符号删除、签名修改、结构体字段重排/删除必须阻断提交；
- 新增符号、追加字段需要通过“旧调用方仍可编译/运行”的测试；
- ABI 对比可以是自研快照或专用工具（libabigail/abi-compliance-checker），
  但必须保留可复核的基线产物。

## 5. 暂不覆盖

- Windows、macOS 后端（当前不支持；Windows 仅保留评估，macOS 无限期延后）；
- 可访问性/屏幕阅读器；
- 动态插件 ABI（初期不做）；
- 32 位目标及低于 x86-64-v3 的 CPU（不支持）。

## 6. 执行入口

日常以 `cmake --workflow --preset verify-jing-release` 或
`cmake --build --preset <name> && ctest --preset <name>` 为入口；CI 的默认
预设矩阵、无头 Wayland 子集、安装 smoke 与 sanitizer 见
[`CI.md`](CI.md)。历史逐轮测试命令和现场记录见
[`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)。

> 逐轮测试记录（原 §7–§353）已归档到
> [`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)。
