# AGENCY 0.3 历史实现清单与 L1+L2 变更公告（归档）

> 归档说明（2027-01-02）：本文归档原 AGENCY-PROTOCOL.md 开头的实现状态与测试清单（原复核日期 2026-12-19~2027-01-01）以及 L1+L2 批次升级变更说明。当前线协议唯一权威见原位 [AGENCY-PROTOCOL.md](../AGENCY-PROTOCOL.md)。

---
## 一、历史实现状态清单

内部模型与公共入口已落地：

- 内部：`src/core/detail/agency/world.{hpp,cpp}` 与 `protocol.{hpp,cpp}`，
  测试 `core.agency_world`；
- 公共：`libliui_agency` 共享库与 `include/libliui/agency/agency.h`，C ABI
  覆盖节点/命令/事件/时间/会话/JSON-RPC 处理；
- 传输：`session_serve_stdio`、单客户端 `session_serve_unix`、多客户端
  `libliui_agency_server_*`（每客户端独立 Session、共享 World、可选 Grant），
  以及供宿主事件循环步进的 `libliui_agency_server_poll`；
- 授权：`libliui_agency_grant`、`session_create_with_grant`；`session.hello`
  只能在 grant 允许的 Profile 内协商，方法按 capability 执行；
- 运行期 hello 授权队列：`libliui_agency_server_desc.flags` 可设置
  `LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO`，连接先停在 pending 状态；解析
  `session.hello` 后通过 `libliui_agency_server_next_authorization` 交给宿主，
  宿主用 `libliui_agency_server_decide_authorization` 允许/拒绝/缩减能力；
  `libliui_agency_host_next_authorization` / `decide_authorization` 是对应
  Host 包装。`agency.authorize_hello` 覆盖 poll 与 serve 两种驱动；
- **AT_HELLO 超时与挂起期回执（P3-G，`libliui_agency` `SOVERSION` 2→3）**：
  `server_desc` `struct_size` 尾部新增 `pending_auth_timeout_ms`（`uint32_t`，默认 0→60000ms 即 60s）。
  客户端 `session.hello` 进入 pending 后先收到服务端 notification `session.authorization_pending`
  （`params.timeout_ms`）；等待期间非 `hello` 请求收到 `error.data.reason=authorization_pending`
  提示且连接保持不断开；重复 `session.hello` 回 `reason=duplicate_hello_pending` 错误并关闭连接；
  超过 `pending_auth_timeout_ms` 未决策（含已被 `next_authorization` 拉走 `delivered=true` 未决的项）
  由服务端回收器清理 `authorizations`/`authorization_decisions` 及 `delivered` 状态、回
  `error.data.reason=authorization_expired` 错误并 `close_after_flush` 半关释放 `max_clients` 槽位；
  此后对过期 `request_id` 调 `decide_authorization` 返回 `INVALID_STATE`（`expired` 语义与头注释一致）。
  满槽拒绝先发 `reason=server_busy` JSON 错误再半关关闭；同步 `authorize` 回调在驱动线程执行
  （契约禁止阻塞 IO/弹窗），耗时 >20ms 向 stderr 打 WARN；`session_serve_unix` accept 加 15s 超时
  （定位内部短连接辅助用途）；`server_create` 在 `bind` 前自动创建缺失父目录（新建 `0700`）并校验属主。
- **景宿主放权与连接准入诚实接线（P3-G，§4.4 已定决策）**：
  - 默认保持开发期静态 grant 直通；显式传 `--agency-ask`（或宿主 `app_settings` `agency_ask=1`）开启 `AUTHORIZE_AT_HELLO`，外部客户端 `session.hello` 挂起并收到 `session.authorization_pending`，由人或 AT 在景宿主侧授权卡点击「允许接入/拒绝接入」（`HOST_ONLY` 节点 `jing.agency_auth.allow`/`deny`，Agent 不可见不可 act）后才下发或拒绝 Session。
  - **放权与审批 `actor` 留痕**：`permission.set`、`model.set`、`approval.*`（command 与 `act` 的 `jing.permission.*`/`jing.approval.*` 节点）及 RPC `settings.set` 均在 `events` 事件流与当前会话 UI 流写入带 `actor=` 与前后模式/模型变化的留痕条目；LAP 来源 `actor` 形如 `lap_client:<session_id>`（如 `lap_client:server-1`），RPC 来源为 `rpc_client:<client_key>`，真人 UI 为 `human_ui`；外部代批在账本/UI 文本与 toast 明确显示「由外部连接代批」且 `delegated=true`。
  - **`allow_turn`/`remember` 返回覆盖范围**：`approval.allow`/`approval.allow_turn`/`approval.remember` 的 `command` 与对应 `act` 返回值均带 `actor`、`scope`（`once`/`turn`/`session`/`deny`）、`scope_description` 与 `coverage`（含当前命令、本回合全部后续命令标记、会话记住命令与当前会话 trusted 命令列表）。
  - **可选「审批卡 HOST_ONLY」开关（默认 `false`）**：宿主设置项 `app_settings` 键 approval_host_only（设为数值字符串 1 开启）开启后，审批卡按钮节点带 `LIBLIUI_AGENCY_NODE_HOST_ONLY` 对 LAP Agent 隐藏不可 `act`，外部 `approval.*` command 也被拒绝，仅人/AT 可在界面审批；`sync_world` 自动感知开关值变化重投影。
  Notepad 已用 `--agency SOCKET` + 设置面板三档颗粒度选择接入该流程
  （B-559/B-565）；选择关闭时通过 `disconnect_all` 断开已有 Session（B-560）；审批面板使用
  `LIBLIUI_AGENCY_NODE_HOST_ONLY` 标记，Agent Session 不可见也不可 act，AT-SPI
  仍可见（B-561）；宿主可通过 `libliui_agency_server_list_clients` 查看
  pending/active 连接，并通过 `disconnect_client` 断开单个连接（B-562）；
  Notepad 另可设置“逐连接审批”在设置面板逐个允许/拒绝/缩减 hello 请求，并
  可显式“记住设置”到下次启动（B-563/B-564）；其余参考应用仍使用开发期静态
  grant；
- UI 分段控件（`Ui::segmented`）现在会消费 AT-SPI 的 `request_activate`，因此未选中的单选项也能通过无障碍动作切换（B-565）；普通指针点击、键盘 roving focus 保持原行为；
- AT-SPI 兼容投影：独立可选库 `libliui_agency_atspi`（`include/libliui/agency/
  atspi.h`、`src/agency/atspi.cpp`），把 World 快照映射到 AT-SPI 投影；
  支持节点/角色/状态/文本/动作映射、AT DoAction -> World action、Value ->
  set_value 与文本选区/滚动/整段文本 -> set_text_selection/scroll/set_text
  World action 回传；
  真实 AT-SPI 客户端测试覆盖 Value、文本选区和文本滚动；Notepad 的 `--atspi` 已切到
  该 World 投影路径（UI tree -> World -> AT-SPI），CTest
  `ui_agency.notepad_atspi` 用真实总线客户端验证菜单/对话框；UI preview 的
  `--atspi` 同样走 World 投影，CTest `ui_agency.preview_atspi` 用真实总线
  客户端验证 slider Value 写入；
- Canvas 状态/对象投影（可选 `libliui_canvas_agency`）：Canvas 尺寸、transform、
  alpha、层/clip 深度和语义对象进入同一 World；对象可携带内建
  `libliui_core_text`，自动发布测量后的 text 节点；对象动作由宿主 World action
  handler 调用 `libliui_canvas_agency_dispatch_action*` 校验并回写；
- Time 接入：Agent 的 `time.control` pause/step/resume/set_rate 驱动 World 逻辑时钟；
  景宿主在 TM-step1 后由 50ms 宿主时钟定时器按真实单调钟平滑推进（无需 AT-SPI），`pause` 时零周期唤醒；
  时钟动作发 `time.changed` 事件并推进 `seq`；公共 `libliui_agency_world_is_paused` / `world_rate` 供宿主投影；
- 测试：`agency.c_abi`（C11）、`agency.stdio`、`agency.unix`、`agency.server`
  （真实子进程多客户端 serve）、`agency.server_poll`（同一测试用 poll 步进）、
  `agency.abi_symbols`、`agency.abi_headers`、`agency.atspi_api`、`ui_agency.notepad`
  与 `ui_agency.preview`（真实 Notepad/UI preview + 外部 Agent，需要 Wayland）、
  `ui_agency.notepad_atspi` / `ui_agency.preview_atspi`（真实 Notepad/UI preview
  + AT-SPI 客户端，需要 Wayland 与无障碍总线）、`qimen.agency` / `qimen.atspi`
  （可选 Qimen 构建的外部 Agent 与真实 AT-SPI 客户端验收）、景的
  `jing.agency` / `jing.agency_remote` 与 `jing.atspi`（外部 Agent/真实
  AT-SPI 客户端，需要 Wayland 与无障碍总线）、
- Canvas 公开验收增加 `--atspi` 观察模式和 `acceptance.canvas_atspi`：同一
  CanvasAgency World 经 `libliui_agency_atspi` 投影，真实 AT-SPI 客户端读取
  semantic object 的 slider role/范围/值，并经 AT Value 写回触发对象 action
  与捕获；这是 Canvas 对象“Agent + AT”两扇门读写的公开契约验收；
  `acceptance.canvas_agency`（公开契约 Canvas 场景的外部 Agent 参数控制、Canvas
  状态/对象观察、语义对象 action 回写与窗口捕获），以及真实总线
  + 客户端 `agency.atspi` 集成测试（fixture + Python Atspi）；
- 公开窗口帧捕获已提供（`libliui_core_window_capture_next` / C++ `Window::capture_next`）：
  一次性读取下一帧 BGRA8 像素；Agency `render.snapshot` 已接入宿主 render
  provider 分发，未注册或 provider 失败时保持 `-32000`；帧编码与离屏挂接仍由
  宿主负责；
- 端到端样例：`examples/agency-window-render` 用公开 API 捕获真实窗口帧，
  经宿主 provider 返回 base64 BGRA8，再经 `render.snapshot` 取回并核对同一
  帧；CTest `acceptance.agency_render`；
- render 参数与 blob 传输：`libliui_agency_world_set_render_handler_ex`
  把 `render.snapshot` 的 params JSON 传给宿主；`libliui_agency_world_put_blob`
  写入 per-World blob，render 能力下的 `blob.read` 支持分块读取；Notepad、UI preview、
  Qimen、Canvas acceptance 已注册按需 provider，支持 `inline`/`artifact` 传输；
  选择 `png` 时，只有构建启用 `LIBLIUI_BUILD_IMAGE` 且链接 `libliui_image`
  的参考应用会编码 PNG；Agency 本身仍不内置 PNG 编码或离屏渲染器。景也
  已通过共享 provider 注册按需 `render.snapshot`（bgra8/artifact）；启用
  image 时景支持 PNG-only（`format:"png"`），未启用时明确返回错误，不扩展
  JPEG/WebP/GIF（B-771）；
- AT-SPI 投影：角色/状态/文本/动作以及 Description、HelpText、Value 属性已映射；
  激活请求路由到 World 的 click/toggle 类动作；Value 写入从 AT 归一化值映射到
  节点 numeric 范围后走 `set_value`，文本选区/滚动走 `set_text_selection`/
  `scroll` World action；`generic` 角色保留为 AT-SPI 的 unknown 角色，不混作
  grouping；字段与角色边界见 [`AGENCY-AT-MAPPING.md`](../AGENCY-AT-MAPPING.md)；
  AT 客户端通过 Value 接口更新 World 节点有真实总线测试。`terminal` 角色映射到
  AT-SPI terminal（`ATSPI_ROLE_TERMINAL`），固定网格文本表面用
  `libliui_agency_text_surface_*` 投影 `value`/`rects`/`caret`/`anchor`。
  主动播报不进入 World：`libliui_ui_a11y_announce` /
  `libliui_agency_atspi_announce` / `libliui_agency_host_announce` 向 AT-SPI 发
  `Announcement`；polite 在桥内按目标对象在固定时间窗合并（默认 100 ms，最后
  一条胜出），assertive 立即发出；公告不改变节点、World seq 或 LAP 事件流。
  字段、策略与验收见 [`AGENCY-AT-MAPPING.md`](../AGENCY-AT-MAPPING.md) §5。

公共 C ABI 通过 `libliui_agency_session_handle_json` 提供传输无关的 JSON-RPC
入口；stdio/UDS 是当前的无头与本地开发传输。当前线协议版本为 `libliui-agency/0.3`（实验期允许破坏性演进并同步升协议号），公共库 `libliui_agency` 当前为 `SOVERSION 3`（`libliui_agency_host` 为 `SOVERSION 1`）。

本地 LLM 入口使用 `scripts/lap`（Python 标准库，仅客户端、不是第二协议）：
- **安全状态与显示默认**：`lap run` 及所有 `--app` 短会话/`session --app`
  **默认创建独立临时 `JING_STATE_DIR`**（覆盖外层环境变量），应用停止或会话
  结束时自动清理（`--keep-state` 保留调试）；只有显式 `--state-dir PATH` 或
  `--allow-default-state` 才使用外部状态目录。传 `--virtual-display` 可自动拉起
  独立 `kwin_wayland --virtual`（私有 runtime dir）供应用运行。
- **客户端内核**：`LapClient` 单后台守护 reader 线程按响应 `id` 路由到对应
  挂起请求（id 单调递增不复用、超时摘除后迟到响应丢弃到诊断计数、断线/EOF
  立即唤醒所有挂起请求抛连接错误），带 `method` 的通知一律进入独立有界事件
  队列（`next_event(timeout)`），发送 id/组包/`sendall` 在同一把锁原子完成。
- **输出与退出码契约**：stdout 恒为 JSON（`session` 为每步一行 JSONL），失败
  也输出结构化 JSON（含 `code`、`message` 与**完整 `error.data`**）并返回非零
  退出码，同时 stderr 打一行简短提示（RPC/超时/IO 错误不抛裸 traceback）。
- **`probe` / `call` / `capture`**：`probe` 默认输出紧凑摘要 `summary`（节点数、
  role 分布、命令与方法名示例、部分节点摘要），`--full` 输出全量 `describe` 与
  `snapshot`，`--fields`/`--node-ids`/`--prefixes`/`--include` 可过滤快照；
  `call` 支持 `--lease-token`/`--expected-seq` 等参数；`capture` 自动轮询直到
  `frame_generation` 大于基线代次再写 PNG（输出含 `base_generation` 与
  `frame_generation`）。
- **`session` 步骤编排**：同一连接执行 JSONL，步骤支持 `method`+`params`、
  `capture` 截图、`expect`（递归字段子集断言）与 `expect_error`（匹配 `code`/
  `message_contains`/`data`，匹配到视为通过）、`wait_for`（按小快照轮询+
  订阅事件排空等待节点字段等于期望值，超时返回 `wait_timeout` 与 `actual`）、
  `save_as` 与 `$name.field` 引用；首行写 `{"lease": true, "chain_seq": true}`
  可自动申请/续期写租约、自动给写步骤带 `lease_token` 并链式携带上一步 `seq`
  作 `expected_seq`；`--app` 直接拉起应用并在结束时自动停止清理；`--follow`
  持续输出订阅事件 JSONL（可配 `--follow-timeout`）。
- **`run` / `stop`**：`lap run` 保留应用/World 并写含 `start_time_ticks`、
  `state_dir`、`auto_state_dir` 的 JSON PID 状态文件；`lap stop` 校验进程身份
  （PID 复用拒绝停止）后停止应用与 `--virtual-display` 的虚拟 KWin，默认删除
  自动临时 `JING_STATE_DIR`（`state_removed`），`--cleanup-temp` 同时删 socket
  临时目录，`--keep-state` 保留状态库。
- **`lap debug --pid ... [--socket ...]`**：可选 GDB sidecar，输出顶层
  `gdb_ok`/`lap_ok`（未请求或 `--no-gdb` 跳过为 `null`），**所执行的检查任一项
  失败则整体 `ok=false` 且退出码非零**；`--no-gdb` 只走 LAP 观察与截图而不暂停
  进程线程。这些入口只改变客户端行为，不增加协议方法或核心 ABI。

## 二、L1+L2 批次变更说明

> 版本提示：本节记录 L1+L2 批次从 `SOVERSION` 1 升到 2 的变更；其后 P3-G 已将该库 `SOVERSION` 从 2 升至当前 **3**（见 §0/§1 当前基线与下方 P3-G 条目）。

本次为**一次性破坏性协议与 ABI 跃迁**（不保留 `0.2` 双栈或旧签名 shim）：

- **线协议**：`libliui-agency/0.2` → **`libliui-agency/0.3`**；`session.hello` 只接受 `0.3`，传 `0.2`/`0.1` 一律 `-32602`；
- **C ABI 破坏点**（仅升 `libliui_agency` 的 `SOVERSION` 1 → **2**，`project(VERSION)` 仍为 `0.1.0`，`libliui_agency_host` 头与符号未变、`SOVERSION` 保持 1）：
  1. `libliui_agency_action_result_fn` 与 `libliui_agency_command_result_fn` 签名末尾各增加出参 `char **out_error_message`；
  2. 新增导出函数 `libliui_agency_world_set_error_message(libliui_agency_world *world, const char *message)`；
  3. 头快照与符号快照（共 64 个导出符号）已同步，`docs/LLM-API-INDEX.md` 已由脚本重新生成。
- **为什么改 / 调用方怎么改**：0.2 的 result 回调在非 `OK`（非 `UNSUPPORTED`）时直接丢弃回调写的文本，只回固定粗词，Agent 拿不到真实失败原因。0.3 调用方改为：
  - 失败时由回调分配（`malloc`）UTF-8 原因字符串赋给 `*out_error_message`（或调 `libliui_agency_world_set_error_message(world, msg)`），返回非 `OK` 结果码；Agency 读取后统一 `free`，**把原文放进 JSON-RPC `error.message`**（优先级：`out_error_message` → `set_error_message` 文本 → 非 `{` 开头的 `*out_result_json` 兜底文本），并回 `data.reason="handler_error"`；调用方不再自行释放这两个出参；
  - `LIBLIUI_RESULT_UNSUPPORTED` 仍表示「本路由不处理，尝试下一个路由」，不视为失败；`LIBLIUI_RESULT_OK` 时 `*out_result_json` 照常传 `malloc` 的 JSON 结果字符串（`NULL` 视为 `{}`）。
  - 重新编译所有链接 `libliui_agency` 的二进制（SONAME 变为 `liblibliui_agency.so.2`）。
