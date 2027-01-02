# libliui 项目记忆（AGENTS）

> **当前生效常驻契约（2027-01-02 Agent First 精简版，硬上限 ≤24KB）**。本文件只写每次会话都必须常驻的红线、版本/协议/schema 基线、Git/验证纪律与通用并发红线。
> 各模块专属踩坑已迁入对应契约文档末尾「工程易错点」节；全部契约入口唯一索引见根目录 [llms.txt](llms.txt)。历史流水与 711KB 整理前原件已归档至 [docs/history/README.md](docs/history/README.md)。

## 1. 根定位与哲学落地（AI First · 转换层 · 地天泰 · Grant 是礼）

- **AI First 根定位**：libliui 打造的是**人与 LLM 共同协作的世界**，围绕 **LLM 怎么用** 与 **LLM 怎么维护**（包括项目代码和景）。
  不是排斥人，而是不把「人是唯一使用者和维护者、人一次只看一个会话」当默认前提。**人的位置是提供愿望（许愿即编程）**：
  人说想法，Agent 负责实现；同时 Agent 自己也要用得顺手——原生 Agent First 环境由**整个 libliui 框架**提供，不只是景。
- **转换层定位与边界**：libliui 做的是连接心智与世界/系统能力的**转换层**，质量标准是让 Agent 觉得**够直接**：
  不绕截图/OCR/猜坐标的有损翻译，状态从 World 语义直读、动作直达真实状态机、结果与错误结构化可判；能语义化的给语义，
  本身只有物理语义的（如画布手绘）如实给物理接口。**像 Qt/GTK 一样不规定上层用户怎么用**：小白「做出来顺手用一遍满意」的
  自然闭环与严肃工程「动作留存附断言重放」的纪律闭环都支持——两者底层共用同一套动作原语与同一条状态机路径，
  区别只在于「顺手做的验证留没留下来变成可重放文件」，工程纪律可叠加而不必前置。
- **地天泰（实现方法论）**：「哲学只是指导，怎么实现、怎么实现不打架才是落地」。四条可检验判据：
  ① 意往下达用显式参数/载荷（显式 `session_id`、快照的 `owner_session_id`），执行路径不回读全局可变 `current_id_` 猜归属；
  ② 实往上达如实报结果、成本与缺口（compact 失败也落已耗 token 台账、溢出必发 `events.dropped`、无帧不伪造空帧）；
  ③ 交接只走唯一串行窄门（唯一收件箱、UI 主循环 `sd_event`、存储事务锁），不开侧门；
  ④ 能划所有权就不合租加锁，凡等待必有超时/TTL/取消唤醒/泄压口。
- **已落地与保留边界（勿把历史状态当现状）**：R1~R12、L1+L2（LAP `libliui-agency/0.3` 与 SOVERSION=3）、M1~M5（固定执行槽位、唯一收件箱、审批按 id 分槽、禁 detach/reattach、worktree 原语默认 `shared`）、P3-G/P3-T、R1（RPC `libliui-jing-rpc/2` 与每连接 `viewing_sid`）、R2（禁半虚拟时钟与超时参数面）均已落地推送。唯一刻意保留的共享视图边界：宿主 GUI 显示真源仍为 `store.current_id_`（多窗口同步语义），执行路径不回读它猜归属。
- **Grant 是「礼」，框架自带三层审核原语（已读码核实 `src/agency/agency.cpp`）**：
  ① 连接准入（socket `0600` + `SO_PEERCRED` 同 UID + `max_clients` + 宿主 `authorize` 回调，拒绝不建 Session）；
  ② `AUTHORIZE_AT_HELLO` 握手挂起人工审批（`handle_pending_hello` → `next_authorization` → `decide_authorization`，
  `DENY` 回 `-32001`，`ALLOW` 做 `decision.capabilities & requested` 只缩不放）；
  ③ Session 能力位与 Profile 门禁（生效能力 = Profile 固有 ∩ grant ∩ 请求 ∩ 批准交集，`hello` 后不可换 Profile，
  方法缺能力位回 `-32010`，且先查能力位再查租约）。测试 `agency.authorize`、`agency.authorize_hello` 覆盖。
  **区分层级**：景的「可查看 / 工作区内修改 / full_access」三档权限按钮 + Landlock 沙箱，以及 Notepad 的设置三档开关，
  都是**宿主在 Grant 原语之上自选的 demo/政策呈现**，不是 Grant 定义本身。Grant 不声称对抗 root 的物理安全保证
  （交出 root 密码后协议「礼」防不住恶意），剩余安全制度交给时间与真实使用验证，不提前做死工程边界。

## 2. 当前技术基线速查（2027-01-02 核准代码与 CMake）

- **硬平台基线**：仅 Linux（Arch Linux rolling 唯一验收目标）、Wayland（无 X11/XWayland 回退）、systemd 262+（`sd-event`/`sd-bus`）、
  Vulkan 1.3+（无 OpenGL 回退）、Clang 23+、C++26、libstdc++、x86-64-v3。不引入 Qt/GTK/SDL/GLFW/GLib/ImGui 依赖；
  Windows 仅保留评估，macOS 无限期延后。公共库语言与接口：`libliui_core`/`libliui_ui`/`libliui_agency` 等以 C ABI（`.h`）为二进制边界，
  C++26 封装（`.hpp`）为源码级 API；公共 C 头不得暴露 Wayland/Vulkan/systemd 类型，需同时通过 C11 与 C++26 编译。
- **版本与 SOVERSION**：`CMakeLists.txt` 为 `project(libliui VERSION 0.1.0)`（`PROJECT_VERSION_MAJOR = 0`）。
  - `SOVERSION = 3` 的 1 个库：`libliui_agency`；`SOVERSION = 2` 的 1 个库：`libliui_unix`；`SOVERSION = 1` 的 2 个库：`libliui_agency_host`、`libliui_net`；
  - 其余公共库（`libliui_core`、`libliui_log`、`libliui_ui`、`libliui_agency_atspi`、`libliui_ui_agency`、`libliui_canvas_agency`、image/icons/desktop/tray/media_* 等）
    均 `SOVERSION ${PROJECT_VERSION_MAJOR}`（即 0）。生成 `.so` 文件名形如 `liblibliui_<name>.so.<N>`（双 `lib` 前缀）。
- **协议版本**：Agency / LAP = **`libliui-agency/0.3`**（`hello` 强校验 protocol 与 `push/lease/diff/blob_chunk` features，0.2/0.1 回 `-32602`）；
  `libliui-unixd` = **`libliui-unix/0.2`**（32 字节小端 `JUN2` 帧头 + JSON 控制 + 裸 payload，能力位 `mux/raw_payload/resume`，拒绝 0.1 NDJSON）。
- **景应用独立仓库（现状）**：景已拆分到公开仓库 [wrz1911/jing](https://github.com/wrz1911/jing)。景 RPC（`libliui-jing-rpc/2`）、存储 schema、会话/备份/工具代码、测试（原 `tests/jing`）、图标工具（`tools/jing-icon`）与图标资产（`assets/jing-icon`）**全部归景仓维护**；本仓不再含 `examples/jing`、`tests/jing` 或 `LIBLIUI_BUILD_JING` 开关，也不再打包 `libliui-jing`。公库只维护上层应用共用的公开 C ABI / 共享库（`libliui_log`、公开 `process`/`journal`、公开 `frame_snapshot` 组件等）。
- **模块拓扑**：core/ui 公共层、独立 World 内核 agency 与投影模块、host 组合根、unix/unixd 边界见 [ARCHITECTURE.md](docs/ARCHITECTURE.md) §2 与 [MODULES.md](docs/MODULES.md)。做菜单/弹层/设置面板等声明式 UI 优先用自带「巽为风」解析与布局引擎（`libliui/xun.hpp`、`xun_json.hpp`，`scene_from_json`/`solve`/`draw_plan`/`hit_test`，契约见 [XUN-JSON](docs/XUN-JSON.md)）。
- **常用 preset 与构建目录**：CMake configure/test presets 有 `dev`、`image`、`net`、`unix`、`static`、`asan`、`icons`、`media` 等（完整列表看 `CMakePresets.json`）。历史 preset 名 `jing`、`jing-release`、`jing-static`、`jing-image` 保留兼容既有脚本与目录（如 `build-jing-image` 供相邻外部应用链接），但均为**纯公库配置**（`LIBLIUI_BUILD_IMAGE=ON` 时含 `render.snapshot format=png` 正分支）。

## 3. Git、提交与文档纪律

- **远端与分支**：GitHub `origin` = `wrz1911/libliui`，分支 `main`。Gitee 同名仓库是**纯代码镜像与托管备份**（自动同步自 GitHub，
  不合并 Gitee PR），一切修改以 GitHub 主仓为准。
- **直接提交推送**：用户已授权每轮任务完成后直接 commit & push，无需再问。commit message 与文档用**简体中文**；
  把提交说明写到 `/tmp/<name>_commit_msg.txt` 后用 `git commit -F /tmp/<name>_commit_msg.txt`（避免 shell 转义问题）。
- **只 add 明确文件**：显式列出本次修改/新增/移动的文件路径执行 `git add <明确文件...>`（含 `git mv` 的原路径与新路径），**严禁 `git add .`**。
- **push 前检查远端，绝不 force**：先 `git fetch origin main` 并比较本地落后数；若远端有新提交（Gitee 镜像同步可能产生 README 文档提交），
  先 commit 本地改动后执行 `git pull --rebase`（或 `git rebase origin/main`）再正常 `git push`；**严禁 `--force` 或 `--force-with-lease`**。
  确认工作区干净、无残留测试进程、不提交 `build*` 或临时文件。
- **文档链接与 World 覆盖检查**：移动或重命名任何 `.md` 时，必须用脚本按绝对路径重算相对链接（同时修正被移动文件内部的相对链接），
  再运行 `python3 scripts/check_docs_links.py`（扫描全仓含 `docs/history/` 的所有 `.md`，必须 `missing=0`）；
  改动 World 命令/节点清单后跑 `python3 scripts/check-world-coverage.py`（须清单内全部 apps 为 `ok`）并更新 `docs/WORLD-COVERAGE.json`；
  提交前跑 `git diff --check`。`docs/history/` 内文件保留历史叙述原貌，不作为当前契约权威来源。
- **文档卫生硬约束**：`AGENTS.md` 体积不得超过 24KiB（24576 字节）；活跃契约文档标题与正文不得新增 `B-xxx` 批次流水小节，历史流水一律写进 `docs/history/`；新增或移动活跃 .md 必须在 `llms.txt` 登记链接（脚本检查覆盖率 100%）。每次文档整理后跑 `python3 scripts/check-docs-hygiene.py` 与 `python3 scripts/check_docs_links.py`。
- **自动生成文件勿手改**：`docs/LLM-API-INDEX.md` 只能用 `python3 tests/core/check_llm_api_index.py --write` 生成（`core.llm_api_index` 校验）。

## 4. 实验期「零兼容直接重构」与存储/ABI/协议铁律

详细规则见 [`docs/ABI-POLICY.md`](docs/ABI-POLICY.md)。核心铁律：

- **架构大改直接重构**：遇到较大架构问题，选最合适的新结构直接破坏性重构，全仓调用方、测试、示例一起改一起重编；
  **不留旧符号 shim / 旧包装、不留双协议栈或 0.1/0.2 双解析、不做隐式降级回退**。
- **破坏性 C ABI 只升对应库自身 `SOVERSION`**：哪个库的 C ABI 被破坏性修改，就只把该库 target 在 `CMakeLists.txt` 的 `SOVERSION` 加 1
  （直接写数字如 `SOVERSION 1`）；**严禁修改 `project(VERSION)` 的 major**（否则所有写 `${PROJECT_VERSION_MAJOR}` 的几十个库会一起跳 SONAME）。
- **ABI 变更同步四件套（唯一步骤真源在 ABI-POLICY §5）**：改 `.h` 同步 `.hpp` 与实现 → 只升本库 `SOVERSION` → 重编受影响目标并更新头布局/符号快照与 `LLM-API-INDEX.md` → 跑定点 `abi_symbols|abi_headers|abi_inventory|llm_api_index` 与模块测试（完整命令见 [ABI-POLICY.md](docs/ABI-POLICY.md) 第 5 节）。注意内部函数受 `-fvisibility=hidden` 限制，跨库导出需显式 default visibility。
- **时间/时钟长期红线（R2 拍板，严禁违反）**：禁止把 socket/HTTP 超时、子进程超时、租约安全 TTL 与 `sd_event` 定时器源改接 World 逻辑钟或虚拟时钟；禁止「I/O 空闲自动快进时钟」（真实 socket 会被抢跑制造假超时）。超时/退避复现走诚实路径：纯内存函数显式传 `now`、会话级真实墙钟超时配置 + 本地假服务故障注入。
- **应用私有存储与凭证边界**：公库公共 C ABI 不暴露任何上层应用（如独立景仓）的 SQLite 表结构；应用的 schema 零迁移、运行时事务/WAL 崩溃恢复不变量与登录凭证文件保护规则在对应应用仓库维护（景见 [景仓 AGENTS.md](https://github.com/wrz1911/jing/blob/main/AGENTS.md)）。公库自身的通用存储/序列化模块若有 schema，同样严禁隐式破坏性迁移且无声明变更 ABI。
- **协议升级**：直接换协议版本串并在 `hello` 强校验版本与能力位/features（如 `libliui-unix/0.2`、`libliui-agency/0.3`），
  不符明确报错拒绝（LAP 为 `-32602`），同步修改 `scripts/lap`、全部客户端与测试。

## 5. 增量测试、桌面与进程红线

### 5.1 测试范围纪律（增量优先，不默认全量）

- **纯文档/注释改动**：不跑构建或测试套件，只跑秒级 `python3 scripts/check_docs_links.py`、`python3 scripts/check-docs-hygiene.py` 与 `git diff --check`（涉及 World 命令/覆盖时加跑 `python3 scripts/check-world-coverage.py`）。
- **代码改动**：只增量构建受影响库/应用 target **以及对应测试 target**（只编应用不重编测试二进制会拿旧二进制假跑），再用 `ctest --test-dir build -R '^core\.xxx$' --output-on-failure` 精确定点跑测试；跨模块公共 ABI 变更加跑全部 ABI 快照检查（ABI-POLICY §5）。**禁止默认跑全量 CTest 或全预设 ci.sh**（全量由 CI 执行）。
- **统一测试注册**：新增测试一律用顶层 `libliui_add_test(...)`（禁止裸 `add_test`），默认带 `TIMEOUT 120` 与 `SKIP_REGULAR_EXPRESSION "SKIP:"`；会开 Wayland 窗/虚拟 KWin 的测试必须加 `RESOURCE_LOCK libliui_gui_display`。脚本内禁止内嵌 cmake 构建，由 CMake 传二进制路径。
- **善用 LAP 做增量验证**：`scripts/lap` 是 LAP 本地客户端不是第二协议（`run/probe/call/session/capture/stop/debug`）。`lap run` 默认自动创建并清理独立临时 `JING_STATE_DIR`（加 `--virtual-display` 自动起私有虚拟 KWin，绝不碰用户桌面）；先调 `describe` 与 `observe.snapshot` 查节点 id 与 action 参数再 `act`（未投影/滚出视口的节点回 `-32001` 属防盲点特性）；模型回合优先接本地假 HTTP 服务（参考 testkit `FakeModelServer`）做确定性验证。

### 5.2 用户桌面与虚拟 KWin 红线（绝不打扰用户桌面）
- **用户桌面 KWin 绝不能动**（当前桌面 KWin 常驻进程，绝不 kill、不重启、不发调试信号），**绝不直接在用户桌面 `wayland-1` 起测试窗口**；
  **绝不单独 `bash xxx_wrap.sh` 跑景**（只设环境变量的 wrapper 不起新合成器，会把窗口直接开在用户桌面 `wayland-1`！）。
- **Wayland/GUI 测试一律用独立虚拟 KWin**：`kwin_wayland --virtual --width 1800 --height 1150 -s <唯一socket名>`
  `--no-lockscreen --no-global-shortcuts --no-kactivities --exit-with-session <可执行 wrapper 脚本>`。
- **虚拟 KWin 六条防坑（均实测踩过）**：
  1. **socket 名每次唯一**（带时间戳/PID）：`/run/user/1000/<name>.lock` 残留锁文件会让同名 KWin 秒退；
  2. **外层 Python 起 `kwin_wayland` 前必须从 env 清除 `WAYLAND_DISPLAY`、`WAYLAND_SOCKET`、`DISPLAY`、`XAUTHORITY` 四个变量**（`WAYLAND_SOCKET` 在 libwayland 里优先级高于 `WAYLAND_DISPLAY`——它是已连接 socket 的 fd 编号，只 pop `WAYLAND_DISPLAY` 若残留 `WAYLAND_SOCKET` 仍会连回用户桌面！前人教训见 [rinch #2429](https://github.com/joeleaver/rinch/issues/2429) 与 [cordial #147](https://github.com/luohoa97/cordial/pull/147)），并传 `XDG_RUNTIME_DIR=/run/user/1000`、
     `DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus`；**wrapper 脚本里绝不硬编码 export `WAYLAND_DISPLAY`**
     （KWin 会自动给 `--exit-with-session` 子进程注入正确 socket，覆盖会导致连错桌面或秒退）；
  3. `--exit-with-session` 必须传**可执行的 shell wrapper 脚本**（`chmod +x`，里面再 `exec python3 /tmp/real_test.py`），
     直接传无执行权限的 `.py` 会被静默跳过并拿旧截图造成假图；不要在 wrapper 里手动 `export LIBLIUI_EXPECT_PNG=1`（按构建/测试自身逻辑判断）；
  4. **外层 Python 驱动脚本一律写独立 `.py` 文件用 `python3 /tmp/outer.py` 执行**（不要用 `python3 - <<'PY'` heredoc 驱动 spawn KWin 的脚本——
     KWin 会抢读继承的 stdin 把 Python 后半截脚本吃掉，导致外层提前 EOF 退出码 0 假成功）；`Popen` 显式传 `stdin=subprocess.DEVNULL`；
  5. **内部 `p.wait(timeout=...)` 必须显著小于工具 `timeoutMs`**（例如工具 `timeoutMs: 60000` 配 Python `wait(timeout=25)`，
     超时用 `os.killpg(proc.pid, signal.SIGKILL)` 清理整个进程组并打印异常）：否则外层 bash 超时被杀会丢弃已捕获 stdout，
     出现 `exitCode=0 + 空输出` 的假成功。工具长任务超约 60s 被 promote 为后台 job 时，用 `tools.job_output(job_id, {wait:true, timeout_ms})` 收取；
  6. 全屏几何测试优先使用应用官方支持的全屏参数（KWin `--width/--height` 只钳小不撑大）；测试结束核对虚拟 KWin 与其子进程全部退出。
- **GUI 测试默认沙箱隔离**：公库 UI 测试与外部应用测试中的 Wayland 脚本默认通过 `tests/testkit/kwin_sandbox.py` 的 `ensure_isolated_display()` / `VirtualKWinSandbox` 在私有 KWin 里跑——**不直连外层 `WAYLAND_DISPLAY`，无外层 Wayland 但有 `kwin_wayland` 时也真跑**（无 `kwin_wayland` 如实 `SKIP:`）。

### 5.3 进程与临时目录清理红线（防自杀、防误杀并行测试）
- **清理进程只用精确名字或精确 PID**：`pgrep -x libliui_unixd`（或测试脚本实际二进制 `comm` 名）
  拿到 PID 后核对 `/proc/<pid>/environ` 确认属于本次测试临时目录再 `kill`；
  **严禁 `pkill -f`、`pgrep -f`、`ps | grep` 匹配命令行后 kill**——会匹配到当前正在执行的 bash/python 命令行自身导致自杀或误杀别的任务。
- **清理临时目录只删精确路径**（记录本次 `mktemp` 返回的完整路径再删），**绝不用 `rm -rf /tmp/prefix-*` 通配删除**
  （曾把并行运行的 TSan 测试临时库误删导致假 `OperationalError`）；含凭证临时副本的目录删前先确认凭证路径精确无误。
- 清理完成后用 `pgrep -x <精确二进制名>` 确认零残留，并确认用户桌面 KWin 未受影响。

### 5.4 真实 DeepSeek API 与 Shell 环境约定
- 需要真实模型验证时：**先用本地假模型验证逻辑分支**，再用真实 DeepSeek API 少量验证目标场景。
- **限流防 429**：遵守「先确认没有另一路模型压测在打同一账号，少量、串行、按需发请求」；不要对线上 API 跑高并发压测（高并发压测只用本地假 HTTP 服务）。
- GUI 需要账号登录态时，把凭证文件复制进**独立临时 `JING_STATE_DIR`**（绝不污染正式状态目录），测完随临时目录 `rmtree` 精确清理；
  token 走 `x-dsh-auth-token` 请求头 + `x-client-version`（账号 token 区别于普通 `sk-` API key），日志与错误摘要严禁写入 token。
- **401 防误删**：只有被拒绝的 token 仍是当前已保存 token 时才清除认证并提示重登（防旧请求迟到 401 把用户刚登录的新 token 删掉）。
- **Shell 工具 `-c` 固定用 bash**（4 条路径统一：`shell_run_stream`、PTY `run_pty_result`、Landlock `run_shell_sandboxed`、远端 unixd `pty_shell_path`，
  优先级 `bash` in PATH → `/bin/bash` → `/bin/sh`，环境提示里的 shell 路径必须与真实执行器一致）；测试脚本里探测 bash 直接看 `$BASH_VERSION`，
  别用 `ps -p $$`（包装层展开不可靠）。

## 6. 通用并发与锁红线（每任务常驻）

- **锁内不做外部回调/IO/重入加锁**：`Agent::history_mutex_`（`recursive_mutex`）绝不持锁调 `emit`、模型网络请求或工具执行（`emit` 会同步进 RPC 回调造成重入/AB-BA）；
  `compact_context` 在锁内拷快照 → 锁外跑摘要网络 → 写回段原子加锁，emit 放锁外。

- **同一 mutex 的锁内绝不再调用会加同一把锁的函数**：例如 unixd 客户端 `perform_call` 失败分支不能在持 `pending_mutex`/`write_mutex` 时调
  `mark_client_broken`（自死锁）——先存 `errno`、出锁再调；`jobs_mutex_` 锁块内不调用非递归锁的 `reap_idle_jobs()`。

> 通用线程/fd 生命周期细则见 docs/ARCHITECTURE.md 文末易错点节；各模块专属踩坑见对应契约末尾「工程易错点」节（索引见 llms.txt）。

## 7. 环境角色、打包实测与 CI（按需使用）

- **源码发布与滚动更新（打包基线）**：当前只以源码形式发布、滚动更新，默认支持 Arch Linux rolling 并在 `packaging/arch/PKGBUILD` 提供正式包（单包 `libliui`，按默认启用全部官方仓库可支持模块配置系统依赖）；不新增 deb/rpm/AppImage/Flatpak。
  版本号用 commit 号（`pkgver()` 自动生成 `0.1.0.r<提交数>.g<commit短哈希>`）。景独立仓库在 `~/jing/jing`，litty 在 `~/jing/litty`；三者各自的 PKGBUILD 分别打包 `libliui`、`libliui-jing`、`litty`。
  日历模块随系统包默认开启（`third_party/tyme4cpp` submodule 指向 Gitee/GitHub 共有 commit，tyme 静态链入自包含；打包只改 CMake install/.pc/Config 与 PKGBUILD，不改 C ABI 与 SOVERSION）。系统包随附本地离线文档到 `share/doc/libliui`（生成脚本 `cmake/install_system_docs.py`，安装时自检本地路径零断链）与 `/usr/bin/libliui-lap`。
- **开发测试与正式推送系统包流程**：开发新功能、测试期间**可以直接链接本地工作目录**（如 `libliui` 工作目录构建树、`../libliui` 或 `jing` 工作目录的构建产物）增量编译并跑定点测试，不必每次先打系统包；**测试好后直接推送系统包，走 `makepkg` 流程**：
  ① 先 commit 到 `main` 并 push GitHub（`source` 为 `git+file://...#branch=main`，**未 commit 的改动打不进包**）；
  ② 在 `packaging/arch/` 执行 `makepkg -s --noconfirm` 出正式包；
  ③ 用户已授权用 `pacman -U` **直接安装到本机系统包与远端 `note` 机器**（`libliui` 库包与 `libliui-jing`、`litty` 应用包尽量在同一条 `pacman -U` 中一起升级；装后核对 `ldd` 无 `not found`，并重启相关用户服务）。
  `PKGDEST` 使用干净目录并核对包时间戳。
- **真实用户目标机 `ssh note`**（`192.168.1.3`，用户 `wrz`，免密，Arch + KDE Plasma Wayland）：安装 `libliui` 新库前先停目标机正在链接旧库的应用与 `libliui-unixd.service`（防止新旧 `.so` 混跑），用 `sudo pacman -U` 安装后重启服务；景应用包需使用含 `libliui_log` 与 `libliui_unix` SOVERSION ≥ 2 的本仓新版本一起匹配更新（景包在新仓打包）。
- **CI 容器 `ssh libliui-ci`**（`192.168.1.1:2222`，root，Arch 容器 4 核 8 GiB，无 `/dev/dri`/Wayland）：跑本仓公库预设矩阵与安装 smoke；容器无 Wayland，GUI 测试 Skipped 属设计使然，纯 C++ 单测照跑；拷源码用 `git archive HEAD | ssh libliui-ci 'tar -x -C /root/libliui-ci'`。

## 8. 历史档案与外部笔记索引（按需查阅，非当前契约）

- 完整架构契约地图：**`llms.txt`**（仓库根目录，唯一现行契约索引，覆盖全部活跃契约文档）。
- 全部历史归档总索引（含 711KB 整理前 AGENTS 原件 `docs/history/AGENTS-FULL-LOG-2027-01-02.md` 与其它批次实测流水）：[`docs/history/README.md`](docs/history/README.md) 与 [`docs/history/AGENTS-FULL-LOG-2027-01-02.md`](docs/history/AGENTS-FULL-LOG-2027-01-02.md)。
- 外部开放探讨笔记（不入 git、非定稿规范；正式原则以 `docs/PRINCIPLES.md` 为准）：`/home/wrz/notes/景-哲学与实现-地天泰-开放探讨记录.md`。
