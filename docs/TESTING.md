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
- **测试服务的是 Agent 的真值判断（AI First）**：测试约束的本质是维护 Agent 的正确性——
  让改对/改错立刻有客观 PASS/FAIL 信号、失败能稳定复现，不靠猜也不靠「应该没坏」自我安慰。
  因此断言要显式验证前提条件真实发生（例如压测中多会话切换确实成功计数 >0，而不是只发了请求就算压到）。
- **跨模块公共 ABI 大改**：全仓受影响的库/应用与测试 target 一起重编，跑全部 ABI 快照/库存/索引检查
  加受影响模块的定点功能测试，不默认跑无关 GUI 全量回归。
- **全量入口**：`cmake --workflow --preset verify-jing-release` 与
  `scripts/ci.sh` 预设矩阵由 GitHub Actions CI 执行；本地只在用户明确要求
  全量验证时运行。
- 依赖 Wayland/GPU/AT-SPI/密钥环等前置条件的测试会打印 `SKIP: ...`；
  CTest 把它们显示为 `***Skipped` 并列入 “The following tests did not run”，
  不混入 Passed（B-747）。看结果时同时看 Passed / Failed / Skipped。
- **测试注册统一入口 `libliui_add_test`**（顶层 `CMakeLists.txt` 定义）：
  全仓 `CMakeLists.txt` 与 `tests/**/CMakeLists.txt` 一律调用 `libliui_add_test(...)`
  而非裸 `add_test(...)`，也不再调用已删除的 `libliui_mark_skippable_tests()`。
  该封装在测试创建点自动打 `TIMEOUT`（默认 120 秒，后续 `set_tests_properties`
  的显式 `TIMEOUT` 覆盖它）与 `SKIP_REGULAR_EXPRESSION "SKIP:"`，保证零漏标。
- **CTest 并行与互斥锁**：各 `testPresets` 已设 `execution.jobs = 4`（可用
  `ctest -j N` 命令行覆盖）；`scripts/ci.sh` 用 `-j "$test_jobs"`（环境变量
  `LIBLIUI_CI_TEST_JOBS` 默认 4，避免容器 `nproc` 读到宿主机核数撑爆内存）。
  涉及 Wayland 显示 / 窗口 / 虚拟 KWin 的 GUI 测试统一带
  `RESOURCE_LOCK libliui_gui_display`（彼此串行，不阻塞无头 C++/RPC 测试并行）；
  两个起 sshd/PAM 的集成测试带 `RESOURCE_LOCK libliui_sshd_test`。
- **景测试零游离**：原 9 个游离 Python 测试已全部注册（`jing.auth_401`、
  `jing.document_parsing`、`jing.files_api`、`jing.model_catalog`、`jing.multimodal`、
  `jing.observability`、`jing.web_chat`、`jing.web_tools` 共 8 个在无 Wayland 下
  走 `--mode rpc` + 临时 `JING_STATE_DIR` 真跑 Passed；`jing.contract` 需
  Wayland，无显示时 Skipped，在独立虚拟 KWin 下 Passed）。
- **integration 脚本全部入 CTest 且禁内嵌编译**：`tests/integration/` 15 个 `.sh`
  全部注册（`integration.*`），由 CMake 传精确 target 二进制路径并靠
  `test.status` 真实退出码文件判成败（不依赖 KWin 自身退出码猜结果）；
  脚本内**禁止调用 `cmake --build`**，缺工具、未编译二进制或缺依赖包（如
  `orca`）一律打印 `SKIP: ...` 退出 0；起 KWin 一律自带私有
  `dbus-run-session`、私有 `XDG_RUNTIME_DIR`、唯一 socket 名并清除外层
  `WAYLAND_DISPLAY`/`WAYLAND_SOCKET`/`DISPLAY`/`XAUTHORITY`。
- **PNG 正分支 preset `jing-image`**：`jing-image`（Release、继承 `jing-release`
  并开 `LIBLIUI_BUILD_IMAGE=ON`，构建目录 `build-jing-image`）不改变 `jing-release`
  默认开关，专用于覆盖 `render.snapshot format=png` 正分支（此 preset 下
  `jing.agency` 自动带 `LIBLIUI_EXPECT_PNG=1`）。

## 0.2 `tests/testkit` 统一测试底座与默认桌面隔离（F3）

为避免每个测试重写假模型、借其它测试文件的脚手架、或直接连用户桌面，F3 建立
共享包 `tests/testkit/`（纯 Python 标准库，`sys.path.insert` 指向 `tests/` 后 `from testkit import ...`）：

- `VirtualKWinSandbox` / `ensure_isolated_display()`（`kwin_sandbox.py`）：私有 `XDG_RUNTIME_DIR`
  与配置目录、唯一 socket 名（含 UUID 防 `.lock` 撞车）、清除外层 `WAYLAND_DISPLAY`/
  `WAYLAND_SOCKET`/`DISPLAY`/`XAUTHORITY`、等 socket 就绪超时打日志尾部、退出按进程组
  SIGTERM→SIGKILL 并只删自身 `mkdtemp` 目录。`sb.assert_process_on_sandbox(pid)` 读
  `/proc/<pid>/environ` 铁证被测进程连的是沙箱虚拟 socket（内置 exec 后 environ 就绪等待）。
- **景 GUI 测试默认桌面安全**：所有含 `WAYLAND_DISPLAY` 检查的景 GUI 测试默认调用
  `ensure_isolated_display()` 自动在独立虚拟 KWin 沙箱里运行（即使外层有 `WAYLAND_DISPLAY`
  或没有 Wayland 显示）——不再直连用户桌面 `wayland-1`，也不因无头而无谓全 SKIP；
  只有显式 `JING_TEST_USE_CURRENT_DISPLAY=1` 才允许使用调用者当前桌面；无 `kwin_wayland`
  环境打印 `SKIP:` 由 CTest 如实标 Skipped。
- `FakeModelServer`（`fake_model.py`）：标准 `ThreadingHTTPServer` 假 OpenAI 服务，支持自定义
  handler `(request, index_1based, ctx) -> spec`（SSE 分片/慢流/`length`/`content_filter`/
  `tool_calls`/429+`Retry-After`/503/中途 `abort` TCP RST 断流），自动按请求字节估算
  `prompt_tokens`（`len(raw)//4`），只在完整发出且未 BrokenPipe 时记 `completed_requests`
  供台账对账。断流 `abort=True` 会自动截掉收尾 `finish_reason`/`usage` chunk 并发 TCP RST。
- `LapWorld` 与 `Agent`/`connect_with_retry`/`wait_for`（`lap_client.py`）：`LapWorld` 基于 F2
  防串台 `LapClient` 提供 `act`/`command`（解包业务结果）/`node`/`wait_node`/`wait_value`/
  `click_node`/`assert_ids_present`/`assert_no_overlap`/`check_png` 等高层断言原语；
  `Agent` 兼容返回 `{"result": ...}` 外壳但底层同样走防串台 `LapClient`。
  **禁止再从其它 `test_jing_*.py` import 脚手架**（原 14 个借 `test_jing_agency` 的测试
  已全部改从 `testkit` 导入）。
- `record_repro` / `replay_repro`（`repro_pack.py`）：最小故障复现包 v1，录制 `steps.jsonl`、
  `events.jsonl`、`model_trace.jsonl`（实际发出的 HTTP 状态/headers/响应字节）、`stderr.log`、
  台账汇总与关键 World 业务摘要；回放时在全新临时 state/沙箱里按**请求顺序索引**原样
  回放响应字节（含录制时的 `usage` 值），严格核对台账 COUNT 与 token 差为 0。
- `test_jing_testkit_f3.py`（CTest `jing.testkit_f3`）覆盖：外层 `WAYLAND_DISPLAY=wayland-1`
  干扰下桌面隔离与正式库 mtime 不变、毫秒首字节超时重试、断流同三元组日志链、复现包
  含 `act` 与模型回合录制回放对账误差为 0。
- 超时与退避分支用现成毫秒环境参数缩短（`JING_MODEL_FIRST_BYTE_TIMEOUT_MS`、
  `JING_MODEL_STREAM_IDLE_TIMEOUT_MS`、`JING_MODEL_RETRY_LIMIT`、
  `JING_MODEL_RETRY_BACKOFF_MS`、`JING_MODEL_RETRY_MAX_BACKOFF_MS`），不依赖 `time.control`。
- 确定性 preset 提醒：`jing`/`jing-release` 已显式声明 `LIBLIUI_BUILD_IMAGE: OFF`——
  CMake preset 的 `cacheVariables` 未显式写 `OFF` 的布尔开关会被本地 CMakeCache 历史残留
  污染（曾致 `build-jing-release` 意外带 `IMAGE=ON`），写 preset 默认开关必须显式写出。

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
- **实验期零兼容**：允许直接修改/重排字段与签名，变更后必须全仓重编并通过 ABI 快照比对；
  **不测试也不承诺**「旧结构大小的未重编调用方继续正确工作」（见 [ABI-POLICY.md](ABI-POLICY.md)）；
- 版本号和 ABI 检查在修改公共 ABI 后及发布前运行。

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
  （`tests/**/expected_*_abi*.txt` 等，头快照用 `abi_header_snapshot.py --write` 生成）、
  `LLM-API-INDEX.md`（`python3 tests/core/check_llm_api_index.py --write`）、相关契约、示例与变更说明，
  破坏性变更同时只升该库自身的 `SOVERSION`（不改 `project(VERSION)` major），并通过 ABI 对比检查；
- **未同步快照或变更说明的 ABI 差异阻断提交与 CI**；实验期**允许并鼓励**架构需要时直接进行
  破坏性重构（含删除/重排/改签名/删符号），不保留旧符号 shim，0.1.0 不作旧二进制兼容承诺，
  变化必须可观察、可复核、有变更说明（文档与提交记录说明，非 SQL 迁移）；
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
定点测试（及景 Python 脚本 / `scripts/lap` 冒烟）为入口；跨模块公共 ABI 大改
需全仓重编受影响目标并加跑全部 ABI 快照/索引检查；全量
`cmake --workflow --preset verify-jing-release` 仅在用户明确要求时本地运行。CI 的默认预设矩阵、文档链接与 World 覆盖检查、
安装 smoke 与 sanitizer 见 [`CI.md`](CI.md)。历史逐轮测试命令和现场记录见
[`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)。

> 逐轮测试记录（原 §7–§353）已归档到
> [`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)。

## 工程易错点：测试底座、断流模拟与压测防假阳性（自原 AGENTS 迁入）

- **构建与测试目标一致性**：全仓当前未开启 C++ Modules（无 `CXX_MODULES`/`SCAN_FOR_MODULES`）；验证修复必须同时重编测试 target 并确认新二进制生效（防 B-746 拿旧测试假跑），不靠临时改回原文做 A/B 对比。
- **测试底座统一 `tests/testkit`（F3）与 CMake cache 防坑**：写测试统一用 `testkit`（`VirtualKWinSandbox`/`FakeModelServer`/`LapWorld`/`Agent`/`record_repro`/`replay_repro`），**禁止再从其它 `test_jing_*.py` import 脚手架**（14 个原借用脚本已改 testkit）。CMake preset 的 `cacheVariables` 未显式写 `OFF` 的布尔开关会被本地 CMakeCache 历史残留污染（`build-jing-release` 曾残留 `IMAGE=ON` 导致 `jing.agency` 正负分支翻转）——默认开关必须在 preset 里显式写出。
- **假模型断流模拟与日志关联（F3）**：模拟「流中途断掉」必须**只发正文 delta chunk、截掉 `finish_reason`/`usage` 收尾 chunk 并发 TCP RST**（`SO_LINGER` l_onoff=1/l_linger=0 后 close）——若发了 `finish_reason` 或只发温和 FIN，景会按正常完成/正常 EOF 收尾（`r.has_value()` 为 true）而不走 `!response` 断流保全。景回合日志用入口捕获的 `origin_sid` + `t-N`/`t-N-req` 作为 `sid`/`turn`/`req` 关联整轮（含 `model.stream_broken`），`mr_id=mr-N` 作内部 id 字段；`journal_query` 在非 journald/stderr 模式下自动回落读 stderr 日志文件（`JING_LOG_FILE`/`/proc/self/fd/2` 普通文件/`$JING_STATE_DIR/stderr.log`）并输出 `session_id`/`turn_id`/`request_id`/`module` 字段。
- **压测与对账防假阳性/假警报**：
  - 假模型 prompt 里写进完整「完成标记」会随用户消息回显/历史回传造成 0.5ms 假命中——标记/nonce 必须只在模型回复中出现且每次随机，nonce 解析正则包含 `-`；
  - 假模型的 `usage.prompt_tokens` 必须按实际输入规模估算（如 `len(raw)//4`），恒报几十 token 会让自动压缩永不触发、历史涨到上万条撑爆 RSS；
  - 压测「多会话切换/压缩确实压到」必须统计真实成功次数（如 `admin_open_ok > 0`、`admin_compact_ok > 0`），不能只发请求就假设成功（非 owner 会被会话锁拒绝）；
  - 台账对账按**非空 `request_id`** 双向匹配正 token 行（`COUNT(DISTINCT request_id)` 会把空字符串 `''` 也计 1 个 distinct）；假 HTTP 服务只在完整发出 usage 且未 BrokenPipe 时记 completed；
  - `COUNT` 与 token 总量误差都要求严格为 0；
  - 假 HTTP 服务写响应吞 `BrokenPipeError`（客户端取消模型流的正常现象）；
  - **复现包模型回放用按请求顺序索引匹配**（第 N 次请求回放第 N 条录制响应，可宽松校验消息数/工具名并告警），**不做请求体字节 hash 严格匹配**——prompt 含临时路径/`session_id` 每次必变会导致严格匹配必失败（[AgentEval ADR-004](https://raw.githubusercontent.com/AgentEvalHQ/AgentEval/refs/heads/main/docs/adr/004-trace-recording-replay.md)）；副作用重放在干净临时目录沙箱里跑。
  - 长时间内存泄漏判据看**后半程稳态窗口（`t >= 50%`）线性斜率与首尾增量**，不把冷启动 glibc arena 扩展爬坡算进首尾差（同时结合 LSan/ASan 独立验证）；
  - sanitizer（ASan/UBSan/LSan/TSan）压测用**独立构建目录**；LSan 下不能通过 gdb/ptrace attach 后再指望正常 leak 判定（环境限制）。
