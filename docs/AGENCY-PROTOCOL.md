# libliui Agency Protocol（LAP）

> 状态：**线协议版本 libliui-agency/0.3（可运行实现，hello 强校验版本串，拒绝 0.2/0.1）；`libliui_agency` C ABI SOVERSION 3**（L1+L2 升 2，P3-G 升 3）**。公共 C ABI、`Grant`、stdio/UDS 传输、
> 运行期 hello 授权审批、暂停/步进时间与 Linux AT-SPI 投影均已实现并通过
> 测试（含真实 AT-SPI D-Bus 总线客户端测试），见下方实现状态。
> 总纲见 [PRINCIPLES.md](PRINCIPLES.md)。本文把“Agent 友好”和“无障碍”统一为
> 同一个 **World**，而不是写两套接口。

## 实现状态（2026-12-19 初版落地；2027-01-01 复核摘要）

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
  grouping；字段与角色边界见 [`AGENCY-AT-MAPPING.md`](AGENCY-AT-MAPPING.md)；
  AT 客户端通过 Value 接口更新 World 节点有真实总线测试。`terminal` 角色映射到
  AT-SPI terminal（`ATSPI_ROLE_TERMINAL`），固定网格文本表面用
  `libliui_agency_text_surface_*` 投影 `value`/`rects`/`caret`/`anchor`。
  主动播报不进入 World：`libliui_ui_a11y_announce` /
  `libliui_agency_atspi_announce` / `libliui_agency_host_announce` 向 AT-SPI 发
  `Announcement`；polite 在桥内按目标对象在固定时间窗合并（默认 100 ms，最后
  一条胜出），assertive 立即发出；公告不改变节点、World seq 或 LAP 事件流。
  字段、策略与验收见 [`AGENCY-AT-MAPPING.md`](AGENCY-AT-MAPPING.md) §5。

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

## 1. 目标

LAP 让一个程序从第一天就暴露自己的 **World**：

- 一个心智可以观察应用投影到 World 的对象与输出；
- 一个心智可以施加 World 声明的输入；
- 这种能力不依赖屏幕、窗口焦点或操作系统无障碍 API；
- 同一个 World 同时生成屏幕图像、HTML/AT 语义、离屏帧和 Agent 视图；
- 开发期由开发者全开；运行期由使用者授权。

“完整控制”的边界是：

> 人类通过程序界面能观察和操作、并且应用投影进 World 的全部对象、状态、
> 动作与输入，以及应用显式声明的命令；不包括任意进程内存、系统 API 或
> 越权窗口。未被投影的内部状态不在这份公共语义的覆盖范围内。

无头、离屏、无障碍、Agent 操控不是四种模式，而是同一个 World 的投影。

## 2. 术语

| 术语 | 含义 |
|---|---|
| World | 应用的语义现实：节点、状态、命令、事件、时间与授权 |
| Node | World 中稳定身份的语义对象：角色、名称、值、状态、边界、动作、子节点 |
| Command | 应用自己的动词，例如 `save`、`open`、`set_theme` |
| Profile | 同一个 World 的访问侧面：`at`、`agent` |
| Session | 一个客户端连接及其授权上下文 |
| Grant | 使用者或开发者给 Session 的进入许可 |
| Projection | World 的表现：屏幕、离屏图像、AT 语义树、Agent 协议 |

Node 的 ID 必须在同一 World 的生命周期内稳定；同一对象在屏幕、AT 和 Agent
视图中必须是同一个 ID。是否跨进程重启稳定由应用决定，但协议推荐持久化
稳定 ID。

## 3. 传输与消息

传输：**JSON-RPC 2.0**，以 UTF-8 JSON 每行一条消息，经 Unix domain socket
或 stdio 传输。

- 有窗口的运行期：Unix domain socket；
- 无头、嵌入测试、Agent 拉起的开发实例：stdio；
- 默认仅本地；跨机器/云端传输是部署层选择，不属于协议核心。

当前公开的 UDS 传输有两层：

- `session_serve_unix`：单客户端 UDS；socket 以 `0600` 创建，接受后校验
  `SO_PEERCRED` 与宿主同 UID，路径在客户端连接后移除；未终止的输入缓冲和
  单行均限制为 1 MiB，超限以 `INVALID_ARGUMENT` 结束服务并关闭连接；
  单条响应输出限制 4 MiB，超限把该条响应替换为 JSON-RPC `-32002 response exceeds
  server output limit` 错误响应并保持连接（通知不走单响应上限）；`session_serve_unix`
  自 0.2 起改非阻塞 socket + 3s 写超时，并按 20ms 周期主动推送订阅事件；
- `session_serve_stdio`：与 UDS 单客户端路径使用同一 1 MiB 输入上限，
  超限返回 `INVALID_ARGUMENT`；同样应用 4 MiB 输出上限和 `-32002` 语义；
- `libliui_agency_server_desc.authorize`：每个连接在创建 Session 前调用一次，
  参数为 peer uid/pid 与请求的 grant（开发期全权路径为 NULL）；返回 OK 才允许，
  其他结果立即关闭连接、不创建 Session。回调在 serve 线程运行；它是传输层的
  同步预授权，不等同于新的 hello 级运行期授权；
- `LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO`：连接不创建 Session，允许但仅
  等待 `session.hello`。请求通过 `libliui_agency_server_next_authorization`
  呈现给宿主；`libliui_agency_server_decide_authorization` 可跨线程提交决定，
  serve/poll 线程唤醒后应用。被允许的 capabilities 只能缩减请求集合；未决
  连接不会进入 World；拒绝会返回 `authorization denied`。Host 暴露同名包装；
- `libliui_agency_server_list_clients` 返回已连接客户端快照（pending/active、
  peer、profile、capabilities）；`disconnect_client` 按 client_id 在下次
  poll/serve 断开单个客户端，`disconnect_all` 断开全部。三者均可跨线程提出；
  Host 提供对应包装；快照在 server poll 线程更新（B-560/B-562）；
- `libliui_agency_server_create/serve/stop/destroy`：多客户端（0.2）；同一 UID 的
  多个客户端各自获得独立 Session，共享同一个 World；`server_desc.grant` 为空
  时沿用开发期全权路径，非空时每个 Session 使用该 Grant；默认最多 8 个客户端
  （上限 128，字段可省略）；每连接独立 NDJSON 输入/输出缓冲，单行/输入上限
  1 MiB、输出缓冲上限 4 MiB；响应/通知超过上限时返回 JSON-RPC
  `-32002 response exceeds server output limit` 并保持连接，输入超限仍断开；
  启动时探测并清理失效 socket，退出
  时删除 socket 路径；`stop()` 可跨线程唤醒阻塞的 `serve()`；
- Canvas Agency 对象可携带 `libliui_core_text` 或 `libliui_core_layer`：文本对象
  自动测量布局并发布 value/caret/anchor；Layer 对象自动读取 layer state，发布
  role=layer、变换后的 bounds 和 value JSON（alpha/blur/blend/flags，未显式给出
  时）；Path 自动使用精确路径 bounds，Image 自动使用显式放置 bounds 或内在
  宽高；text/layer/path/image 最多设置一个；
- Notepad 运行期 Agent 通道：`--agency SOCKET` 使用
  `AUTHORIZE_AT_HELLO` 创建多客户端 server。设置面板把授权收成一个三档
  选择：`关闭`、`自动允许`、`逐连接`（B-565）；`关闭` 自动拒绝 pending hello
  并调用 `libliui_agency_host_disconnect_all` 断开已有 Session（B-560），
  `自动允许` 按请求批准，`逐连接` 把 hello 放进待授权请求。设置面板节点
  标记为 host-only（B-561）：AT-SPI 能看到并操作，Agent 的 snapshot /
  describe / act / event 都过滤它们。设置面板还列出当前 pending/active 连接
  （PID、profile、能力）并提供逐个“断开”，由 `list_clients` /
  `disconnect_client` 驱动（B-562）。`--agency SOCKET --agency-auth ask` 启动时直接进入
  `逐连接` 档；待授权请求显示 peer/profile/请求能力，可用各能力开关缩减后
  允许或拒绝。`逐连接` 同时是逐连接审批入口（B-563）；“记住设置”只持久化
  三档选择与开关，不保存逐连接授权（B-564）。设置面板打开或待授权请求存在
  时，Agent 的 `input.inject` 被忽略（真实用户输入与 AT-SPI 不受影响）。
  `--agency SOCKET` 仍是开发期静态全权路径，两者不能同时使用；
- 真实宿主接入：Notepad 新增 `--agency SOCKET`，用 `server_poll(0)` 在 UI 线程
  驱动多客户端 server，每帧把 `Ui` 无障碍树同步进 World，World action 通过
  `libliui_ui_agency_dispatch_action_args` 回到 `Ui::request_activate` /
  `request_text_selection` / `request_text_scroll` / `request_text`；CTest `ui_agency.notepad`
  用外部 Agent 经 UDS 点击“帮助”→“关于 Notepad”并观察对话框、设置
  text_area 选区，以及打开“格式”→“阴影...”后设置 slider 数值（无 Wayland 时
  该测试 SKIP）；

- Notepad 注册 World 命令 `document.new` / `document.save`，`describe` 可发现，
  `command` 可执行；Notepad grant 含 `command` 与 `time` 能力。
- 奇门注册 World 命令 `time.shift`（`hours` 整数，返回年/月/日/时/分）和
  `history.save`（返回历史条目数），可通过 `describe` 发现；
- 奇门 grant 含 `time`；Agency pump 以 16ms 推进 World 时钟，Qimen 的
  AnimatedFloat、菜单高亮与动画起始时间使用 `libliui_agency_world_time`，
  暂停/步进时动画冻结/精确步进；
- UI 投影的 focus 动作支持 `focus_filter(userdata, ui_id, role)`：宿主
  可按节点裁掉自己无法聚焦的节点；奇门启用 FOCUS_ACTIONS + filter，工具栏/
  时间字段/宫位/分栏/历史行映射到现有自定义焦点状态，编辑器按钮不声明 focus；
- UI 投影新增 `LIBLIUI_UI_AGENCY_DESC_NO_TEXT_SELECTION_SCROLL`：文本角色
  仍声明 `set_text`，但不声明宿主未实现的 `set_text_selection`/`scroll`；奇门
  使用该 flag；UI preview 的 text_input 回调已接入，可经 `input.inject` 的
  text/ime 输入文本；
- Notepad/UI preview 支持 World `input.inject`（pointer/key/text/ime/touch；触摸经
  `TouchPointer` 转成指针/双指滚动），奇门通过公共
  `libliui_core_window_inject_*` 支持 pointer/key/text/ime/touch；三者 grant 均含
  `input`（Notepad 还含 `command`/`time`）。
- 景也接入 World `input.inject`（pointer/key/text/ime/touch，含滚轮/中键），grant
  含 `input`；`jing.wish` 暴露 `focus`、`set_text`、`set_text_selection`，
  `jing.tab.chat` / `jing.tab.trajectory` 暴露 `invoke`。宿主通过公共
  `libliui::core::Window::inject_pointer/key/text_input/touch` 注入真实输入路径。
  `jing.chat` / `jing.log` 暴露 `scroll` action 与 numeric 滚动偏移/范围；
  `wish.cancel` 中断当前回合而不关闭 Agent；`session.fork_from` 从指定
  历史用户消息之前创建分支；`jing.search` 节点提供搜索框查询值、结果数量
  描述与 `focus`/`set_text` action。景还投影侧栏/设置/权限/模型控件、
  会话列表与搜索结果、设置页签和菜单项：动态节点按 UI 可见性增删，
  按钮与页签提供 `invoke`，面板提供 `close`；新增 `permission.set` 与
  `model.set` 命令。同一 World 可用 `--atspi` 投影，`jing.atspi` 以真实
  AT-SPI 客户端验证设置/页签动作。
- UI preview 同样支持 `--agency SOCKET`：Agent 可设置 slider 数值与 CJK
  text_area 选区与整段文本替换、World time pause/step/resume；CTest
  `ui_agency.preview` 验证 `set_value`、`set_text_selection`、`set_text` 与
  time.control；无 Wayland 时 SKIP；
- 奇门原生切片支持 `--agency SOCKET`：将既有 a11y 节点同步到共享 World，
  Agent 可观察盘面/控件并用 `set_value` 调整“主分栏”；Agent 线程通过
  `Application::post` 回到 UI 线程执行 `server_poll` 与 `atspi_process`；
  AT-SPI 也由同一 World 投影，`qimen.atspi` 用真实客户端把“主分栏”slider
  写成 0.5；`set_text` 可写入奇门年/月/日/时/分字段与历史备注、命理姓名，
  文本选区/滚动仍返回 unsupported；CTest `qimen.agency` / `qimen.atspi`
  仅在启用 `LIBLIUI_BUILD_QIMEN_EXAMPLE` 的构建中注册；
- `libliui_agency_server_poll(server, timeout_ms)`：宿主事件循环入口；单次
  非阻塞/短超时 poll 步进（`timeout_ms >= 0`），handler 在调用线程执行，因此
  UI 宿主可在帧首用 timeout=0 调用并保持 UI 线程亲和性；`serve()` 与
  `poll()` 是两种互斥驱动，不能在同一 server 上并发；每次调用仍受上述输入/
  输出缓冲上限约束，send 为非阻塞，输出未发完时由后续 poll 继续；
- 两者均为本地 IPC 卫生（同 UID、socket 权限、目录权限由宿主负责），不替代
  宿主在创建 Session 前作出的用户授权。多客户端 `serve()` 为单线程串行处理，
  handler 运行在 serve 线程；UI 宿主若要求 UI 线程亲和性，需自行提供事件循环
  集成，不能把 action handler 直接绑定到非线程安全的 UI。

每个请求带 `id`，事件作为没有 `id` 的 JSON-RPC notification 发送。

```json
{"jsonrpc":"2.0","id":1,"method":"observe.snapshot","params":{}}
```

### `0.3` / `libliui_agency` `SOVERSION 2` 变更说明（2027-01-02，L1+L2 批次）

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

## 4. Session 与授权

```json
{"jsonrpc":"2.0","id":1,"method":"session.hello","params":{
  "protocol":"libliui-agency/0.3",
  "profile":"agent",
  "capabilities":["observe","act"],
  "client":{"name":"example-agent","version":"0.1"}
}}
```

响应：

```json
{"jsonrpc":"2.0","id":1,"result":{
  "protocol":"libliui-agency/0.3",
  "session":"s-17",
  "mode":"live",
  "profile":"agent",
  "capabilities":["observe","act"],
  "features":["push","lease","diff","blob_chunk"],
  "app":{"name":"notepad","version":"0.1"}
}}
```

线协议版本串为 `libliui-agency/0.3`（hello 强校验，`0.2`、`0.1` 或其它版本一律返回
`-32602` 明确拒绝，不保留旧版本兼容栈）。`params.features` 为可选协议能力数组，支持
`push`（订阅主动推送）、`lease`（写租约）、`diff`（字段级 diff）、`blob_chunk`
（blob 分块读取）；未知 feature 返回 `-32602`，hello result 的 `features` 返回服务端
支持列表。

- 开发实例：开发者拥有此世界，可以直接建立完整 Session。
- 运行实例：由使用者授权后建立 Session；授权是 Session 建立时的行为，
  不是每个动作前的审批弹窗。新底层入口可在 `session.hello` 解析后把具体
  profile/capability 请求交给宿主（见实现状态）；Notepad 的
  `--agent-protocol` 使用设置面板三档选择作为最小运行期入口。
- 授权不通过协议内的“隐私问卷”完成，而由宿主（应用、操作系统或用户显式
  开关）决定。协议只携带结果：`capabilities`。
- 公共 C ABI 用 `libliui_agency_grant` 在 Session 创建时给出 `profiles` 与
  `capabilities`：Profile 必须是 grant 允许的 `agent`/`at` 之一；实际能力是
  Profile 固有范围与 grant 能力位的交集。`session.hello` 之后不能切换 Profile，
  未 `hello` 前除 `session.close`/`session.hello` 外的方法被拒绝并返回 `-32011`（`data.reason="not_initialized"`）；重复 `hello` 返回 `-32011`（`already_initialized`）；`session.close` 后再发请求返回 `-32011`（`session_closed`）。
- `session.hello` 可带可选 `capabilities` 数组，客户端只请求这些能力；未知
  名称返回 `-32602`。实际能力是 Profile 固有范围、Session grant 与请求集合的
  交集；请求了 Profile/grant 不提供的能力位会被静默裁掉，客户端以响应的
  `capabilities` 为准。
- 方法缺少所需能力时返回 **`-32010`**（`data.reason="capability_denied"`，含 `required_capability` 与 `session_capabilities`），**先查能力位再查写租约**；例如 AT Profile 即使拿到 grant 的全部位，也没有原始 input。`session_create` 是开发者全权限入口；
  `session_create_with_grant` 用于用户授权后的运行期 Session。
- Agent 与 AT 的授权彼此独立；它们共享 World，不共享信任。

### 4.1 授权层次

底层仍只有一套 Grant：profile + capabilities + Session。不同应用可按场景
选择授权入口，入口形式由应用决定，不改变底层语义：

| 层次 | 行为 | 当前例子 |
|---|---|---|
| 默认允许 | 服务端创建 Session 时直接给静态 Grant，不为连接请求发布 pending | 景的 `--agency SOCKET` 开发/默认允许路径 |
| 应用级开关 | 服务端 `AUTHORIZE_AT_HELLO` 发布请求，应用按自身开关批准或拒绝；关闭时可断开已有 Session | Notepad 的 `--agency SOCKET` + 设置面板三档选择（B-559/B-560/B-565） |
| 逐连接审批 | 服务端发布 pending hello，宿主按 peer/profile/capability 逐个决定，可缩减 | Notepad 的 `--agency SOCKET --agency-auth ask` 或三档选择 `逐连接` + 逐请求“允许/拒绝”与能力开关（B-563） |

默认允许不是“没有授权”，而是宿主在打开服务端/授予静态 Grant 时已经作出
选择；开关与逐连接审批是更细的授权入口。

这三档是当前 Notepad 参考实现的验证入口，不是 ABI 的枚举，也不是需要其他
应用遵守的授权标准。优先保持稳定的部分是授权控制原语（当前 ABI 仍为
实验性）：grant、pending hello、
`next_authorization` / `decide_authorization`、连接查询与断开；具体 UI、入口、
默认策略、持久化方式、是否采用独立宿主窗口或物理输入隔离，都由宿主按自己
的场景决定。这个领域没有成熟框架可参照，现阶段不定义最终标准，留给时间和
真实需求验证。

Grant 是礼，礼依靠自觉。协议公开“谁能进入、能做什么、如何缩减或撤销”，
但不是要技术证明 Agent 善良，也不是把每个 Agent 当作入侵者。三个粒度、
host-only 过滤、输入忽略与持久化都是 demo 里验证原语的方式；Agent 是否
守礼由它自己决定，其他宿主是否采用更强的工程隔离也由宿主决定。这样
Grant 才是给 Agent 一个与 AT、用户共同进入 World 的平权入口，而不是戴在
Agent 身上的脚镣。这里只保留权利与义务的说明；至于某种授权真正需要出现
在哪些场景，不在协议阶段预设，交给实际需求与时间验证。

## 5. World 模型

### 5.1 节点

```json
{
  "id":"editor",
  "parent":"notepad-window",
  "role":"text_area",
  "name":"编辑器",
  "description":"文档正文",
  "value":"hello\n世界",
  "bounds":[12, 34, 840, 620],
  "state":{"focused":true,"focus_visible":true,"disabled":false,
           "focusable":true,"checked":false,"selected":false,"active":true},
  "help_text":"Ctrl K 打开命令面板",
  "numeric":{"value":25.0,"min":0.0,"max":100.0,"increment":5.0},
  "actions":["focus","set_text","set_text_selection","scroll"],
  "action_details":[
    {"name":"set_text","description":"替换全部文本",
     "arguments":{"type":"object","properties":{"text":{"type":"string"}},
                  "required":["text"]},
     "example":{"text":"新内容"}}],
  "text":{"caret":3,"anchor":0,"editable":true,
          "rects":[[12,34,8,16],[20,34,8,16],[28,34,8,16]]},
  "children":[],
  "extensions":{}
}
```

- `role`、`name`、`description`、`value` 是语义真源；`bounds` 是投影信息，
  可用于视觉操作与 AT Component。
- `actions` 是此节点显式支持的动作，不从角色猜测；
- `action_details` 是可选的动作自描述，与命令描述同构：`name` 必须出现在
  `actions` 中且唯一；`description` 说明动作语义；`arguments` 是该动作参数的
  JSON Schema（缺省为空对象，表示无参数）；`example` 是可选的调用示例。Agent
  可从 `observe.snapshot` 直接读到自定义动作的参数约定，不必读应用代码。
  C 结构对应 `libliui_agency_node_desc.action_details` /
  `action_detail_count`（元素为 `libliui_agency_action_desc`：
  `struct_size`/`name`/`description`/`arguments_json`/`example_json`）；
  旧描述符的 `struct_size` 止于 `text_rect_count` 时忽略这两个字段。发布时
  校验名字匹配已声明动作、不重复、`arguments_json` 必须是 JSON 对象，非法返回
  `INVALID_ARGUMENT`；`example_json` 为空时快照省略 `example`。`ui_agency` /
  `canvas_agency` 的投影不会自动填充该字段，由应用发布节点时提供。
- `extensions` 保留应用私有数据，AT/Agent 可以忽略；
- host-only 节点（`LIBLIUI_AGENCY_NODE_HOST_ONLY`）存放在同一 World 中，只供
  宿主/AT-SPI 使用；Agent Session 的 snapshot、describe、act 与事件投影会
  把它们过滤掉。当前 Notepad 用它隔离设置里的审批开关（B-561）；
- 文本节点支持 `caret`、`anchor`、`editable`；可选 `rects` 是每字符一个
  x/y/width/height 矩形（窗口坐标），供 AT-SPI Text 字符几何使用，开启精确
  逐字符命中/选区时由应用提供；缺省时桥退回均分近似。文本内容与视觉样式
  来自同一份状态。C 结构对应 `libliui_agency_node_desc.text_rects`
  （连续 4 个 double/矩形）与 `text_rect_count`。`caret`/`anchor` 是 value 的
  UTF-8 **字节偏移**，`rects` 数量等于 value 的**码点数**；AT-SPI 桥在字节偏移
  与字符偏移之间转换。固定网格（终端式）文本表面由 `libliui_agency` 的
  `libliui_agency_text_surface_measure/_project/_offset/_position`
  （`agency/text_surface.h`，G10）统一生成 `value`、逐码点 `rects`、
  `caret`/`anchor`、`role="terminal"` 与 cell ↔ 字节偏移互转；投影是纯函数，
  不绘制、不改 World，仍由 `libliui_agency_world_set_node` 发布。
- `state.focus_visible` 与 `state.active` 是独立语义；`numeric` 仅在节点声明
  `HAS_NUMERIC` 时出现，包含 value/min/max/increment；`help_text` 是操作提示，
  不等同于 description。

### 5.2 命令

`describe` 返回的命令描述的一部分：

```json
{
  "name":"save",
  "description":"保存当前文档",
  "arguments":{
    "type":"object",
    "properties":{
      "path":{"type":"string"}
    },
    "required":["path"]
  },
  "example":{"path":"notes.txt"}
}
```

命令是应用语言的动词，不是 UI 自动化脚本。人类点击按钮、键盘触发、Agent
调用 `command`，最终都必须走同一个应用动作，而不是三份实现。

`describe` 的 `arguments` 使用 JSON Schema 2020-12 的受支持子集：
`type`（`object`/`array`/`string`/`boolean`/`integer`/`number`/`null`）、
`properties`、`required`、`enum`、`minimum`、`maximum`，以及
`additionalProperties:false`；未列出的关键字按忽略处理，空 schema `{}`
接受任意对象。World 在调用命令前校验参数；失败返回命令错误，消息以
`invalid command arguments:` 开头。命令参数顶层始终必须是对象。

### 5.3 快照

```json
{
  "seq":42,
  "time":1280.5,
  "mode":"live",
  "window":"notepad-window",
  "focus":"editor",
  "nodes":[
    {"id":"notepad-window","role":"window","name":"Notepad","children":["editor"]},
    {"id":"editor","parent":"notepad-window","role":"text_area","name":"编辑器"}
  ],
  "commands":[
    {"name":"save","description":"保存当前文档"}
  ]
}
```

- `seq` 单调递增；快照在任何 `seq` 上都是原子的；
- `time` 是 World 使用的单调虚拟/实时毫秒数；
- 节点树根由 `window` 指向；无头实例仍然有根节点，只是没有显示器投影。

## 6. 方法

### `describe`

返回协议版本、Profile、节点角色、命令清单、参数 schema、**结构化方法清单 `methods`** 和示例。
它不是“给人类看的自述”，而是给 Agent 做接口检查与参数构造的唯一自描述 manifest。

- 0.3 起 `result.methods` 为**结构化对象数组**（不再是不透明字符串数组），固定包含 16 个 LAP 方法，每项含 7 个字段：
  - `name`（方法名，如 `"act"`）、`description`（一句话用途与关键参数容器提示）；
  - `params_schema`（JSON Schema 对象，精确声明参数键、类型、required 与枚举/范围）；
  - `required_capability`（所需能力位字符串或 `null`，如 `"observe"`/`"act"`/`"command"`）；
  - `lease_required`（布尔，标识是否受写租约门禁约束）、`errors`（该方法可能返回的错误码数组）、`example`（可直接参照的请求 `params` 示例对象）。
- `describe` 支持可选 `params.include` 过滤：
  - 字符串数组：只保留列出的顶层字段（始终保留 `protocol`）；
  - 对象 `{"methods":["act","describe"], "fields":["methods","commands"]}`：`methods` 按方法名筛选 `methods` 子集，`fields` 筛选 manifest 顶层字段（始终保留 `protocol`）。
- 节点自带动作参数 schema 也在 `describe` / 快照节点的 `action_details` 中给出（每项 `{name, description, arguments, example}`）。标准 UI 动作（`libliui_ui_agency` 投影与景统一 `set_node` 入口已补齐）的 `action_details.arguments` 明确给出 `set_text` → `required:["text"]`（`args.text` 字符串）、`set_text_selection` → `required:["caret","anchor"]`（非负整数）、`set_value` → `required:["value"]`（数值），`scroll` 给出宽松 schema，不再要求 Agent 猜参数容器。

### `observe.snapshot`

读取 World 全量快照或 `since_seq` 增量差异。

- **严格参数键**：`params` 顶层**只允许** `include` 和 `since_seq` 两个键；出现任何未知键（例如把 `node_id` 放在顶层）立即返回 `-32602`，`data` 附 `field`、`received` 与 `supported_keys: ["include","since_seq"]`。
- **`include`** 为过滤对象（若传数组则视为字段白名单 `fields`），允许的子键为：
  - `fields`（字符串数组）：节点字段白名单，过滤后每个节点**只含 `id` 和 `fields` 中列出的字段**；
  - `node_ids`（字符串数组）/ `prefixes`（字符串数组）/ `roles`（字符串数组，0.3 新增）：筛选节点 id 精确匹配、前缀匹配或 `role` 匹配的节点；**节点过滤会自动保留祖先链**，使返回树中每个保留节点的 `parent` 引用都能在本次 `nodes` 列表内解析闭合（若同时指定了 `include.fields`，字段同样按白名单裁剪，因此需要读 `parent` 时应在 `fields` 中包含 `"parent"`）；
  - `commands`（布尔，`false` 时返回 `commands: []`）。
  - `include` 内含上述 5 个之外的未知键同样返回 `-32602` 并附 `supported_keys`。
- **`since_seq`**（非负整数，0.3 新增）：基于有界事件日志计算 `(since_seq, current_seq]` 的增量：
  - 未跨越日志最旧边界时返回：`{"mode":"diff","base_seq":<since_seq>,"seq":<current_seq>,"changes":[...],"removed_ids":[...],"time":...}`（`changes` 元素为 `{target,type,fields}`，`removed_ids` 为期间被移除的节点 id 数组；同受 `include` 过滤）；
  - 跨越了事件日志裁剪边界（`base_seq+1 < oldest_event_seq`）时**不返回误导性残缺 diff**，明确返回：`{"mode":"resync_required","reason":"journal_compacted","base_seq":...,"seq":...,"oldest_seq":...}`，客户端收到此模式后必须改拉一次不带 `since_seq` 的全量 `observe.snapshot` 重同步。
- 不带 `since_seq` 且不带 `include` 时返回完整快照（`seq`、`time`、`nodes`、`commands` 等）。图像不混在快照里，使用 `render.snapshot` 单独请求，避免每次状态读取都携带像素。

### `observe.subscribe` 与 `observe.unsubscribe`

订阅事件。可选参数：`after_seq`（从指定事件序号之后开始回放/订阅，省略则从当前最新序号起）、
`include`（过滤对象，同 `observe.snapshot` 的 `include`）、`diff`（布尔）、`full_node`（布尔，0.3 新增）。

0.3 订阅推送语义：
- **真主动推送**：响应先确认订阅并返回当前游标 `seq`，之后服务端在事件产生时主动向客户端推送 `observe.event` notification（客户端必须用后台 reader 按 `id` 路由响应、把无 `id` 带 `method` 的消息交给通知队列）。
- **目标过滤与游标推进**：对 `node.changed` / `node.added` / `node.removed` 事件按 `include.node_ids` / `prefixes` / `roles` / `fields` 匹配过滤，不匹配的节点事件不发出，但**本地游标照常前进**（被过滤事件不会造成后续 `events.dropped` 假缺口）。
- **精简 diff（0.3）**：当 `diff:true` 且事件为 `node.changed` 时，默认只推送精简字段：
  `params` 只含 `{seq, time, type, target, diff}`（其中 `diff` 是本次变更的 `{字段名: 新值}` 映射对象，受 `include.fields` 过滤），**不再附 `changes` 全量节点负载**；
  只有显式传 `full_node:true` 时才额外附带 `changes`。实测相同文本变更下精简 `diff:true` 推送字节数不到 `full_node:true` 的一半。非 `node.changed` 事件或 `diff:false` 时仍带 `changes`。
- **时钟事件**：`time.control` 的 `pause`/`resume`/`step`/`set_rate` 在 0.3 会写入一条 `type:"time.changed"` 事件并推进 `seq`，订阅者能实时收到时钟变化。
- **队列、背压与断连（沿用 R11 机制，0.3 不变）**：
  - 每个连接使用**独立响应队列 `resp_q` 与通知队列 `note_q`**（响应优先写出）；通知游标仅在通知真正进入出站队列后才推进（peek → 入队 → commit，0.3 对被过滤事件同样推进游标）；
  - 队列积压采用高/低水位迟滞：总字节超 16 MiB 高水位暂停该 fd 的读，降到 4 MiB 低水位恢复，形成内核背压而不静默丢响应；
  - `session.close` 等 `close_after_flush` 场景写完已排队响应后 `shutdown(SHUT_WR)` 半关写，读到 EOF 或超时（无进展 5s / 绝对 15s）再关闭。

推送的 `diff:true` notification 形如：

```json
{"jsonrpc":"2.0","method":"observe.event","params":{
  "seq":43,"time":1291.0,"type":"node.changed","target":"editor",
  "diff":{"value":"hello 世界!"}
}}
```

`observe.unsubscribe` 取消当前 Session 的事件订阅（幂等）。事件类型包括 `node.added`、`node.removed`、`node.changed`、`focus.changed`、`text.changed`、`command.finished`、`time.changed`、`events.dropped` 等。事件和快照使用同一个 `seq`，客户端可以先快照后订阅（传 `after_seq` = 快照 `seq`），并忽略 `seq` 不大于快照的事件。

事件日志有界（当前约 8 MiB 序列化预算、最多 32768 条）：更旧的事件会被裁剪并折叠进回放基线。若订阅游标落后于最旧保留事件，服务器先发送一条 `type:"events.dropped"` 的 `observe.event`（`params.seq` 为缺口末序号，`params.changes` 为 `{"from_seq":…,"to_seq":…,"snapshot_required":true}`，`params.target` 为空字符串），随后发送仍保留的事件；客户端收到 `events.dropped` 后必须重新 `observe.snapshot` 重同步。

### `act`

语义动作，不依赖鼠标坐标。参数键为 `node`（字符串节点 id）、`action`（动作名）、可选 `args`（**参数对象**，默认 `{}`）与可选 `include` / `idempotency_key`：

```json
{"jsonrpc":"2.0","id":9,"method":"act","params":{
  "node":"editor","action":"set_text","args":{"text":"hello"}
}}
```

- **参数容器与预检（0.3）**：动作参数一律放在 `args` 对象内（`set_text` 传 `args.text`，**不是** `args.value` 或顶层 `text`）。`act` 参数缺 `node`/`action` 或类型不对回 `-32602`（`data` 附 `field`/`expected`/`supported_keys:["node","action","args","include"]`）。若节点的 `action_details` 为该动作声明了 `arguments` JSON Schema（含 `required`/`properties`/`type`/`enum`/`minimum`/`items` 数组元素校验等），World 在调用宿主 handler **之前**先执行 schema 预检：不合法返回 `-32602`（`data.reason="schema_invalid"`、`data.field="args"`、`data.message` 写明具体字段错误），**handler 调用次数为 0**。schema 不隐式设置 `additionalProperties:false`，不会误伤多带附加参数的宿主 handler。
- **节点/动作错误（`-32001`）**：节点不存在回 `data.reason="node_not_found"`（`retryable:true`，提示先拉快照查当前 id）；动作未在该节点声明回 `data.reason="action_unsupported"`（提示读 `node.actions` / `node.action_details`）。
- **内嵌变更响应（0.3 一次往返闭环）**：成功时 `result` 统一为：

  ```json
  {"result":{"ok":true},"seq":42,"time":1291.0,"semantic_changed":true,
   "changes":[{"target":"editor","type":"node.changed","fields":{"value":"hello"}}],
   "visual_pending":true}
  ```

  其中 `result` 为 handler 返回的自定义结果对象，`seq`/`time` 为 handler 执行后的 World 序号与逻辑时间，`changes` 为本次调用产生的新事件整理出的受影响节点变化（可用 `params.include` 过滤字段），`semantic_changed` 表示 `changes` 是否非空，`visual_pending` 在非无头且语义变化时提示像素帧可能尚未完成重绘。
  **契约改为「语义确认当场从响应读，视觉确认按需 `render.snapshot`」**——不再要求 Agent 在每次 `act` 后强制再拉一次 `observe.snapshot` 来确认文本/状态是否改变。
- **宿主契约**：action handler 返回前必须把改变的公共语义同步进 World。景（`libliui_jing`）的节点 handler 在返回前已同步执行 `app->sync_world()`；通用 UI 投影宿主 `preview` 在 `act` handler 返回前同步排空 `Ui` 的 `request_text`/`request_value`/`request_activate` 等下一帧请求队列并执行一次纯 CPU 的 `ui.begin`…`ui.end()`（触发 `AutoProjection` 立即把新值写入 World，不嵌套跑 Vulkan present），因此两者 `act` 响应内嵌的 `changes`/`semantic_changed` 都真实反映刚完成的修改。
- **`idempotency_key`（0.3 新增）**：可选字符串（1~128 字符），在 `act`/`command`/`input.inject` 上生效。每个 Session 独立维护有界 LRU（容量 1024 条、TTL 60 秒）：同 Session 相同 key 重发时不执行 handler，直接返回首次缓存的 `result` payload 并附加 `"deduplicated": true`，JSON-RPC 响应顶层 `id` 始终回显**当前这次请求**的 `id`。超过 128 字符回 `-32602`。
- **人源输入不再有无 `seq` 盲区（L2-5 已落地）**：在景 GUI 中，人类真实键盘（`App::handle_key`）、指针（`App::handle_pointer`）、粘贴（`App::handle_paste`）以及所有调用 `App::request_frame()` 的交互路径，在处理结束时都会调用 `App::schedule_agency_world_sync()`。该方法复用既有的 `agency_poll_posted_` 原子位合并去重（每个事件循环回合最多 post 一次），把 `agency_poll_task` post 到 UI 主循环 `sd_event` 执行：若 `world_dirty_` 为真则立即 `sync_world()`（推进 `seq`、产生 `node.changed` 事件），并执行 `libliui_agency_host_tick` 立即把订阅推送发给客户端。**人敲键盘/点击不再需要 Agent 先戳 Agency socket 才触发同步**，订阅者被动即可收到人源输入引起的公共语义变化。方案取舍：协议采用「人源输入改变公共状态时同步并推 `seq`」这一条统一规则，不引入第二套 `expected_human_seq` 计数器。

动作全部进入应用的同一套状态机、撤销栈、焦点和无障碍路径；不能有“Agent 专用旁路”。动作执行失败不回滚已发生的副作用。`time.control` 只驱动 World 时间，使用独立墙钟的动画/计时器不会被暂停（见 `time.control` 节）。

### `input.inject`

原生输入注入，走与真实输入相同的仲裁与事件路径：

```json
{"jsonrpc":"2.0","id":10,"method":"input.inject","params":{
  "event":{"type":"pointer","phase":"press","x":248,"y":112,"button":"left"}
}}
```

`pointer`、`key`、`text`、`ime`、`touch` 均已实现。原始输入与语义 `act`
的差别只是粒度，不是两套世界。需要精确模拟用户或测试输入仲裁时使用
`input.inject`；需要稳定控制对象时使用 `act` 和 `command`。

事件字段：

- pointer：`phase` = `enter`/`leave`/`move`（或 `motion`）/`press`/`release`/
  `scroll`/`relative_motion`；`x,y` 为窗口内容逻辑像素；`button` =
  `left`/`right`/`middle`；scroll 可用 `scroll_x`/`scroll_y`/`wheel`/`stop`；
  可选 `cancelled`/`time`/`serial`/`mods`/`click_count`/`double_click`；
  可选 `relative_x`/`relative_y`；景、Notepad、UI preview、Qimen 均解析
  这些字段并传给各自的指针输入/窗口注入路径。
- key：`phase` = `press`/`release`；`keysym` 为 XKB keysym 数值，或提供
  `key` 字符串作为 xkbcommon keysym 名（`keysym` 非 0 时优先，大小写不敏感）；
  `mods` 使用 shift=1、ctrl=2、alt=4、super=8；可选 `text`、`repeat`、`serial`。
- text：`text`/`commit` 为待提交文本，可选 `delete_before`/`delete_after`；
- ime：同上，并可带 `preedit`/`preedit_cursor`；
- touch：`phase` = `down`/`move`/`up`/`cancel`；`id` 为触点 id；`x,y` 为
  窗口内容逻辑像素；可选 `serial`/`time`；宿主经公共
  `libliui_core_window_inject_touch` 或内部 wl 窗口钩子投递；Notepad/
  UI preview 接到 `TouchPointer`，景/奇门把单触点触摸映射为指针按下/移动/
  释放（取消映射为 cancelled release）；
- 宿主收到事件后经 `libliui_core_window_inject_pointer/key/text_input` 或内部
  wl 窗口注入，走与真实输入相同的窗口回调；命令式语义仍应优先使用
  `act` / `command`。

### `observe.desktop`

`observe` capability 的桌面来源。宿主可挂接桌面 provider；当前景的
provider 来自 `libliui_desktop` 的 PipeWire latest-frame。它不新增
desktop capability/session，仍需 `observe` grant 和用户的 portal 显式
授权。

参数（可选）：

```json
{"after_seq": 42, "timeout_ms": 1000, "kind": "video", "transport": "auto",
 "encoding": "png", "max_width": 1280, "max_height": 720, "quality": 85,
 "ocr": true, "ocr_languages": "chi_sim+eng"}
```

返回最新帧对象，至少包含：

```json
{"source":"desktop","seq":43,"width":1920,"height":1080,
 "stride":7680,"format":"bgra8","image_base64":"...",
 "media":{"kind":"video","mime":"image/bgra8","transport":"cpu",
          "inline_base64":true,"seq":43,"width":1920,"height":1080,
          "stride":7680,"timestamp_ns":0}}
```

`timeout_ms=0` 且 `after_seq=0` 时返回当前最新帧；否则按 after_seq 等待
下一帧。0.2 起宿主的 `observe.desktop` 走异步观察通道：长 `after_seq` 等帧挂起
期间不占用 UI 线程（请求先挂起、帧到达后经 mailbox 按原 `id` 投递响应），同 server
其它客户端请求与界面绘制照常运行。当前 `kind` 只接受 `video`，其它值返回 unsupported；没有桌面
provider、未授权或没有帧时返回错误，不能伪造空帧。`media` 是未来原生
视频/音频的统一描述；旧顶层字段保留兼容，详见
[`MULTIMODAL.md`](MULTIMODAL.md)。

`transport` 可选 `auto`（默认）、`inline`、`artifact`。`auto` 在 base64
不超过 2 MiB 时内联，超过时把原始帧写入本地 artifact 并返回引用：

```json
{"source":"desktop","media":{"kind":"video","mime":"image/bgra8",
 "transport":"artifact","inline_base64":false,
 "width":2560,"height":1440,"stride":10240,
 "artifact":{"id":"...","size":14745600,"media_type":"image/bgra8"}},
 "artifact_id":"..."}
```

大帧不返回 `image_base64`。客户端用 `command` 调用 `artifact.read`
（需要 command capability）分段读取；单次建议 `max_bytes <= 1048576`，
避免再次超过输出上限。artifact 的媒体类型是原始 BGRA8，读回的二进制
片段由客户端按 `width`/`height`/`stride` 重建；artifact 生命周期与配额
仍遵循景的存储配额。

`transport=inline` 超过 2 MiB base64 时返回 `-32602`（provider
INVALID_ARGUMENT），不是静默断连；`auto` 始终会自动改走 artifact。
景的 frame artifact 与引用按存储配额和引用计数生命周期管理（0.2 起单响应上限
4 MiB；经景命令 `artifact.read` 读取时建议 `max_bytes <= 600*1024`，超出会自动按
600 KiB 分页返回 `offset`/`total_bytes`/`eof`，客户端循环拼接即可读完整大文件而不
触发 `-32002`）。

`encoding` 可选 `bgra8`（默认）、`png`、`jpeg`；`max_width`/`max_height`
为 0 或省略表示不缩放，编码预览按等比 box 过滤，不会放大；`quality`
仅用于 JPEG，省略或 0 表示 85。编码后 `format`/`media.mime` 为
`png`/`jpeg`，`media.kind=image`；顶层和 `media` 的 `width`/`height`
是返回图像尺寸，`source_width`/`source_height` 是原始帧尺寸。缩放后的
大帧同样按 2 MiB base64 阈值自动 inline/artifact；JPEG/PNG artifact 的
`media_type` 分别是 `image/jpeg`/`image/png`。预览帧与 BGRA8 共用最近
2 帧的总保留预算。

`ocr` 为 true 时对**原始帧**执行 Tesseract OCR（不是缩放后的预览），
响应增加 `ocr_text` 和 `ocr_languages`；`ocr_languages` 省略时景默认
`chi_sim+eng`。OCR 失败使本次请求失败，不会用空文本伪装成功；成功但
没有识别到文字时 `ocr_text` 为空字符串。OCR 结果按会话 generation、
原始帧内容 hash、原始尺寸和语言缓存（最近 8 条）；命中时响应增加
`ocr_cache_hit=true`，不会再调用 Tesseract，也不会改变 `ocr_text`/语言的
语义。缓存只在本进程内有效，桌面会话重启即失效。每个响应还增加
`frame_hash`（原始 BGRA 帧内容的 16 位十六进制 hash）和
`frame_changed`（相对本进程上一次成功 `observe.desktop` 的原始帧内容是否
变化）；重复观察同一静态画面时第二次 `frame_changed=false`。这两个字段
只用于本地复用/变更检测，不是持久化 ID。

### `input.desktop`

`input` capability 的桌面来源。参数与 `input.inject` 一样使用 `event`
对象，但 provider 把它交给 EIS/libei 桌面输入；当前支持 pointer
move/press/release/scroll、key（evdev `keycode`）与 touch
down/move/up/cancel（id + x/y）。另外支持高层键盘动作：

```json
{"type":"key","key":"enter","phase":"press"}
{"type":"keycombo","combo":"ctrl+s"}
{"type":"text","text":"hello","mode":"keyboard"}
{"type":"text","text":"你好","mode":"text"}
```

`key` 名字支持 Linux 键名/别名和单字符；`keycombo` 按 `+` 分隔并逆序
释放；`text` 的 `keyboard` 模式仅支持 ASCII（US 布局），`text` 模式
通过 EIS text-capable 设备发送 UTF-8 文本事件（等价文本 commit，不是完整
IME 组合状态），不读写用户剪贴板；后端不支持时返回 `UNSUPPORTED`。旧
`clipboard` 值保留 ABI 兼容但固定返回 `UNSUPPORTED`，不再写 Klipper。
原始 `keycode` 事件保持兼容。它同样需要 `input` grant 和 portal 授权，
不另设 desktop capability。window source 只隔离捕获；输入仍是 seat 级并
受合成器当前焦点影响，当前不做被选窗口 UUID/KWin active-window 身份比对。

### 多 handler 路由

World 的 action/command/input 均可通过
`libliui_agency_world_add_*_handler` 注册有序 handler，返回
`LIBLIUI_RESULT_UNSUPPORTED` 表示交给下一个 handler；首个 OK 生效。原有的
`set_*_handler` 作为所有新增 handler 之后的 fallback。token 用于
`remove_*_handler`，userdata 生命周期由宿主保证。action/command 还可用
`libliui_agency_world_add_*_result_handler` 返回 JSON 对象结果（host 分配、
Agency 释放，NULL 表示空对象）；UNSUPPORTED 同样继续路由。

### `command`

应用动作：

```json
{"jsonrpc":"2.0","id":11,"method":"command","params":{
  "name":"save","args":{"path":"notes.txt"}
}}
```

- 参数为 `name`（非空字符串）和可选 `args`（对象，默认 `{}`）。World 在调用宿主 command handler 前按命令注册的 `arguments` JSON Schema 预检（同样校验 `items` 等元素约束），失败返回 `-32602`（`data.reason="schema_invalid"`）且 handler 调用次数为 0。
- 未注册的命令名返回 `-32001`（`data.reason="command_not_found"`，附 `command` 名与 `hint`）。
- 响应与 `act` 一致为 `{result, seq, time, semantic_changed, changes, visual_pending}`；同样支持 `idempotency_key`（幂等命中回 `deduplicated:true` 且不重复执行命令副作用）。

### `time.control`

```json
{"jsonrpc":"2.0","id":12,"method":"time.control","params":{
  "action":"pause"
}}
```

动作：`pause`、`resume`、`step`、`set_rate`、`replay`（未知 action 一律返回 `-32602`，`data.reason="unknown_action"` 并附 `expected` 列表与 `received`）。
`step` 当前参数为 `{"ms":16}`（必须提供有限非负 `ms`，缺 `ms` 返回 `-32602`；传 `frames` 参数明确返回 `-32602`，`data.reason="unsupported_parameter"` 并提示改用 `ms`）。
**当前真实语义与边界（P3-T TM-step1 及 R2 修订后生效）**：
- `step` 固定步进指定毫秒 `ms`：**不受 `rate`（含 `rate=0`）缩放**（`rate` 只作用于连续 `advance`）。`step` 的 `ms` 与 `set_rate` 的 `rate` 必须有限非负，否则 `-32602`；
- `pause`/`step` 只控制 `World` 逻辑时钟与显式消费它的宿主逻辑（如景的滚动动画）。景在 pause 下收到 `step` 会即时结算一次滚动推进、同步 World 并请求一次底层重绘；
- `sd_event` 定时器源、Wayland 帧回调、HTTP/socket 连接与流超时、shell 子进程超时以及租约安全 TTL（`steady_clock`）一律使用真实单调时钟，**绝不会被 `pause` 冻结**（R2 起为长期架构红线：禁止向真实 I/O 与安全 TTL 注入半虚拟时钟，详见 [`AI-FIRST-ALIGNMENT.md`](AI-FIRST-ALIGNMENT.md) §4.6）；
- 景宿主无 AT-SPI 时也能平滑推进逻辑钟：非暂停时 50ms 宿主时钟 timer 推进，`pause` 时定时器取消实现零周期唤醒，`resume` 后按真实间隔平滑恢复、不把暂停时长一次性补跳；
- 无头实例默认从暂停状态开始；运行实例默认随事件循环运行；
响应包含 `time`、`paused`、`rate` 与 `seq`。0.3 起 `pause`/`resume`/`step`/`set_rate` **均写入 `time.changed` 事件并推进 `seq`**（事件 `target` 为 `"clock"`，`changes` 含 `action`/`time`/`paused`/`rate`），订阅者收到 `time.changed` 推送；`replay` 为只读重建不推进 `seq`。

`replay` 是对 **World 公共语义时间线**的只读确定性回放，不会回退应用的
内部状态，也不会修改当前 World：

```json
{"jsonrpc":"2.0","id":13,"method":"time.control","params":{
  "action":"replay","from_seq":1,"limit":20
}}
```

- `from_seq`（默认 0）是包含的第一个事件序号；`to_seq` 可选；`limit` 默认 20、
  上限 200；
- 响应在 `result.replay` 中返回按 `seq` 排序的 `events`，以及基于事件日志
  重建的 `snapshot`（截至最后一个返回事件）；`has_more` 和 `next_seq` 用于
  继续翻页；
- 回放覆盖 World 的事件、节点、命令与生命周期；应用内部状态和渲染帧不由
  协议保存，因此不在 `replay` 中回退；
- 事件日志是公开语义的唯一根据，回放不依赖墙钟或当前 World 状态，因此
  Agent 可以在任意时刻重看同一段执行步骤；
- 事件日志有界：`oldest_seq` 是当前最旧保留事件序号，`truncated` 表示所请求的
  `from_seq` 早于该边界（部分事件已不可回放）；`snapshot` 仍由折叠基线加保留
  事件重建截至 `last_seq` 的公共状态，事件序号不因裁剪改变。

### `time.control` 的 replay 结果

```json
{"jsonrpc":"2.0","id":13,"result":{
  "time":1280.5,"paused":true,"rate":1.0,"seq":42,
  "replay":{
    "from_seq":1,"has_more":false,"last_seq":7,
    "truncated":false,"oldest_seq":1,
    "events":[{"seq":7,"time":250.0,"type":"node.changed",
               "target":"editor","changes":{"node":{}}}],
    "snapshot":{"seq":7,"time":250.0,"nodes":[]}
  }
}}
```

### `render.snapshot`

```json
{"jsonrpc":"2.0","id":13,"method":"render.snapshot","params":{
  "target":"window",
  "format":"png"
}}
```

返回帧尺寸、编码和图像数据引用。当前由宿主通过
`libliui_agency_world_set_render_handler` 注册 render provider，Provider 返回
一个 JSON 对象；当前推荐的结果形状是：

```json
{
  "width": 800,
  "height": 600,
  "encoding": "png",
  "image_base64": "..."
}
```

`params` 现在会原样（作为紧凑 JSON）交给参数化 provider；旧
`libliui_agency_world_set_render_handler` 仍可用，但会忽略 params。
参数化 provider 由 `libliui_agency_world_set_render_handler_ex` 注册。

参考应用的请求参数约定：

```json
{
  "target": "window",
  "format": "bgra8",
  "transport": "artifact"
}
```

- `format`：`bgra8` 或 `png`。`png` 需要宿主在
  `LIBLIUI_BUILD_IMAGE=ON` 时链接 `libliui_image`；
- `transport`：`inline`、`artifact` 或 `auto`。`artifact` 把帧写入
  `libliui_agency_world_put_blob`，响应返回：

```json
{
  "width": 1680,
  "height": 1020,
  "encoding": "bgra8",
  "transport": "artifact",
  "artifact": {
    "id": "blob-1",
    "size": 6854400,
    "media_type": "image/bgra8"
  },
  "artifact_id": "blob-1"
}
```

客户端随后用 `blob.read` 分块读取 `artifact_id`。`inline` 仍返回
`image_base64`；`auto` 对 base64 超过 2 MiB 的帧自动改用 artifact。
Agency 仍不内置 PNG 编码或离屏渲染器；PNG/artifact 策略由宿主 provider 决定。
Provider 未注册时返回 `-32000 renderer is not attached to this world`；
Provider 失败、无 JSON、非法 JSON 或非对象结果同样返回 `-32000`。
参考应用的按需 provider 在尚无缓存帧时返回
`-32000 render provider is not ready; retry request`，同时安排下一帧捕获；
有缓存时返回最近一次捕获帧并刷新下一帧，因此不保证响应恰好是请求瞬间的
当前帧。客户端应在收到就绪错误时重试。
`-32000` 的 message 是错误分类的一部分：只有明确的 `not ready; retry request`
才适合定时重试；未挂接 provider、handler 失败或返回非法 JSON 等是永久错误，
应修复或放弃，不应盲目重试到超时。

参考 provider 的结果附带 `frame_generation`：每接受一次
`AgencyFrameSnapshot::set_frame` 递增；客户端比较相邻响应的 generation
可以判断是否拿到了新捕获帧。它只是捕获代次，不是“请求瞬间帧”的承诺；
需要动作后的视觉变化时仍应观察并使用新代次。`scripts/lap capture` 与
`session` 的 `capture` 步骤已自动记录基线代次并轮询直到 `frame_generation`
大于基线再保存；若直接裸调 `render.snapshot`，客户端仍需自行比较代次。

### `blob.read`

`blob.read` 需要 `render` capability，用于读取 provider 通过
`libliui_agency_world_put_blob` 存入的 blob：

```json
{"jsonrpc":"2.0","id":14,"method":"blob.read","params":{
  "id":"blob-1",
  "offset":0,
  "max_bytes":2097152
}}
```

返回 `id`、`offset`、`size`、`total`、`media_type` 和 `data_base64`；
`max_bytes` 默认 1 MiB、上限 2 MiB（避免再次触及 4 MiB 服务端输出上限）。

变更说明（2027-01-02，零协议版本/ABI 变更的实现缺陷修复）：0.2 实现中
`blob.read` 分支局部字符串变量 `id` 曾遮蔽请求 JSON-RPC `id`，导致响应顶层
`id` 误填为 blob 字符串 ID（使按 `id` 路由响应的标准 JSON-RPC 客户端收不到
匹配响应）。现已修复为响应顶层 `id` 严格等于请求 `id`，`result` 内的 `"id"`
字段仍为所读取的 blob ID；调用方无需改动。
Blob 是 per-World 的，最多 32 个、总预算 64 MiB；超预算按最旧优先淘汰，
客户端应在取得 artifact 后及时读取。Blob 不跨 World/Session 持久化，也不
进入 snapshot/事件；完整帧的压缩和长期 artifact 生命周期仍由具体应用负责。

### 桌面来源（规划；方向已确认）

桌面捕获和桌面输入不另立一套 Agent 协议，也不新增独立的 desktop
capability/session。它们复用 LAP 的 `observe`/`input` 能力：桌面观察是
observe 的并行来源，桌面输入是 input 的并行来源，与当前应用 World 来源
同级；不能把桌面来源做成只有特定宿主才能访问的旁路。具体的 source 选择
参数与返回形状在 PipeWire/EIS 数据面接入时按 LAP 兼容扩展。

两道授权门槛必须同时成立：Agency grant 允许 `observe`/`input`，且用户
通过 portal 显式授予本次桌面 source 的捕获/输入权限。portal 授权只作用于
本次桌面 source，不自动扩大为 World 权限或持久后台权限。`libliui_desktop`
是低层实现 backend；Agent 侧的协议入口仍由 Agency 持有。桌面观察/输入
已通过 `observe.desktop` / `input.desktop` 暴露；会话运行期是否真有帧或
已恢复的 EIS 设备由 status 的 `capture_ready` / `input_ready` 报告。

宿主可把桌面后端探测报告作为普通 World 节点（景为
`jing.desktop.capabilities`）和 Agent 工具状态暴露；它报告机制
available/implemented 与缓存，不新增权限也不改变 observe/input 的
协议归属。Agent 只应选择 available 且 implemented 的机制。

### `session.lease_acquire` 与 `session.lease_release`

0.3 写租约（多客户端写互斥、fencing 凭证与 FIFO 协调）：

- **`session.lease_acquire` 参数与返回**：
  - `ttl_ms`（可选，默认 30000）：租约时长，服务端钳制到 **[1000, 120000]** 毫秒区间；返回的 `ttl_ms` 与 `expires_in_ms` 都是**实际钳制后的真实值**（例如请求 `ttl_ms:999999` 返回 `120000`）。
  - 成功立即获得时返回：`{"token":"<hex>","lease_token":"<hex>","lease_epoch":N,"ttl_ms":实际毫秒,"expires_in_ms":实际毫秒}`（`token` 与 `lease_token` 同值；同 Session 重复 acquire 续约时保持会话既有 token，过期后重新 acquire 生成新 token 并递增 `lease_epoch`）。租约按 `steady_clock` 计时，过期自动失效；Session 断开/销毁/`session.close` 时自动释放本 Session 持有的租约。
  - **`wait_ms` 非阻塞排队（0.3）**：可选参数 `wait_ms`（毫秒）。当租约正被他人持有时，若带 `wait_ms > 0`，请求**不会阻塞**服务端事件循环：该请求进入 FIFO 等待队列（`World` 维护 `lease_waiters_`），同步路径不产生空响应；租约释放或过期时按入队顺序授予最早等待者，授予结果通过服务端异步响应通道发给该等待者（携带**原请求的 `id`**）；若等待超过 `wait_ms` 仍未获得租约，服务端主动向该等待者发送错误响应：`-32003`，`data.reason="lease_wait_timeout"`（附 `current_seq`、`retryable:true` 与 `hint`）。不带 `wait_ms` 时他人持租约立即返回 `-32003` `lease_held`。
- **`lease.revoked` notification（0.3）**：当某 Session 持有的租约被释放或到期失效时，服务端向**原持有者 Session 的连接**主动发送通知：
  `{"jsonrpc":"2.0","method":"lease.revoked","params":{"reason":"released"|"expired"|...,"new_holder":"<新持有者或空串>","lease_epoch":N}}`。旧持有者收到后应立即停止携带旧凭证写入。
- **`session.lease_release`**：参数可省略或带 `{"lease_token":"..."}`（本会话持有租约时自动释放本会话租约）。
- **写门禁与 fencing 硬规则（0.3，适用于 `act`/`input.inject`/`input.desktop`/`command`/`time.control` 非 replay）**：
  1. **先查能力位**：Session 缺少该方法所需能力位时一律先回 `-32010`（即使租约被他人持有也回 `-32010` 而非 `-32003`）。
  2. **fencing 凭证规则（§4.7 拍板）**：写请求 `params` 顶层**只要出现了 `lease_token`/`token` 或 `lease_epoch` 中任意一个键**，就必须同时带齐这两个键，且 `lease_token` 等于当前有效租约的 token、`lease_epoch` 等于当前有效 `lease_epoch`——少带一个、值不匹配、或租约已过期（即便此刻没有任何持有者）出示旧凭证的，**一律在副作用发生前返回 `-32003`，`data.reason="stale_lease"`**（附最新 `current_seq` 和提示重新 `lease_acquire` 的 `hint`）。
  3. **完全不带租约凭证的默认规则**：请求里完全不带上述三个凭证键时，若当前无有效租约持有者则**自由写**（单客户端零摩擦）；若当前有他人持有的有效租约，则返回 `-32003`，`data.reason="lease_held"`（附 `holder_session_id`、`remaining_ttl_ms`、`retryable:true`）。`lease_token`/`lease_epoch`/`expected_seq` 均放在 `params` **顶层**。
  4. **乐观并发 `expected_seq`**：可选非负整数，提供时若当前 `World.seq != expected_seq` 返回 `-32009`（`data` 含 `expected_seq`、`current_seq`），不执行写。
  5. `scripts/lap` 客户端已支持租约缓存：取到租约后自动在后续写请求中同时注入 `lease_token` 与 `lease_epoch`，天然满足 fencing 规则。

### `session.close`

关闭 Session。应用应撤销该 Session 的授权、清除其订阅、释放其持有的写租约，不改变其他 Session
或 World 本身；传输层在发完响应后走 `close_after_flush` 优雅半关连接。

## 7. 两个 Profile

### AT Profile

面向屏幕阅读器、键盘、开关、语音和其他辅助技术：

- `observe` 节点语义、焦点、文本、选区；
- `act` 标准动作；
- 标准 role/state/action 到 AT-SPI / UI Automation / AX 等系统协议的映射；
- 不要求 frame/time/render；
- 由同一个 World 投影，不另造语义树。

系统 AT 适配器是兼容投影，可以按部署选择开启或关闭；它不是 Agent 能力的前置
条件，也不是底层世界之外的第二个真相。当前兼容实现是可选库
`libliui_agency_atspi`：它读取同一个 World 快照、使用固定数字投影 id，把根窗口
放在合成应用根之下，并把 AT `DoAction` 路由回 World action handler；World
字符串 id 仍是语义身份，数字 id 只属于该 AT 投影。

### UI 无障碍节点汇入

现有公开 UI 无障碍快照（`libliui_ui_a11y_node`）可以通过可选库
`libliui_ui_agency` 汇入 Agency World：

- `libliui_ui_agency_create(world, desc, &projection)`：绑定 World；`id_prefix`
  用于隔离共享 World 中多个 UI/应用节点命名空间，缺省为 `ui`；
- `libliui_ui_agency_sync(projection, nodes, count)`：更新镜像节点，删除上次
  同步存在、本次消失的节点；空快照会清空镜像；重复同步同一快照不产生事件；
- 非零 UI id 映射为 `<prefix>:p:<id>`；id 0 的匿名节点（例如 label）使用
  parent/role/name 派生 key 并加出现序号，保持同一快照内稳定；parent id 为
  0 的节点成为 World 根；
- 同步 role、name、description、value、rect、focus/focus_visible、disabled、
  focusable、checked、selected、active、text/caret/anchor、numeric、help_text；
- 镜像现有 UI 无障碍桥的一动作规则：button/link/radio/page_tab/menu_item →
  `click`，toggle_button/check_box/switch → `toggle`；slider → `set_value`；
  text_field/text_area/password_text → `set_text_selection`、`scroll`、
  `set_text`；若宿主在 `libliui_ui_agency_desc.flags` 打开
  `LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS`，focusable（非 window）节点额外提供
  `focus`；id 0
  节点不暴露动作；
- `libliui_ui_agency_dispatch_action(projection, node_id, action, callback, userdata)`
  供宿主 World action handler 调用，将动作解析回原 UI 节点 id；非镜像节点或
  动作返回 `UNSUPPORTED`，宿主可继续自己的分发。适配层不安装 action handler；
- `libliui_ui_agency_dispatch_action_args(...)` 增加参数透传回调，args 约定：
  `set_value` → `{"value": number}`（节点 numeric min..max）；
  `set_text_selection` → `{"caret": uint, "anchor": uint}`（UTF-8 byte offset）；
  `scroll` → `{"start": uint, "end": uint, "type": 0..6, "to_point": bool,
  "x": number, "y": number}`；桥只校验 node/action 镜像存在性，由宿主解析并
  应用到 UI；
- 适配层不拥有 World，保留 World 中其他节点；使用线程与 World 相同。
- 现有的内部 `Ui::accessibility()` 树可以通过内部转换辅助
  `export_public_accessibility()` 转成公共节点快照后同步；公开 ABI 仍以
  `libliui_ui_a11y_node` 为边界。
- `Ui`/`AutoProjection` 自动投影：`Ui` 的帧尾观察者可自动导出公共无障碍快照并
  调用 `libliui_ui_agency_sync`；`libliui::ui_agency::AutoProjection<Ui>` 提供
  一次接线。它只同步节点，不安装 World action handler；Canvas 语义对象与
  自定义 World 节点仍由宿主显式声明。
- 真实 Ui 集成测试 `ui_agency.projection` 覆盖完整闭环：内部 Ui 节点 →
  World → Agent Session 的 `observe.snapshot` 与 `act` → 宿主 action handler
  → UI id → `Ui::request_activate` → 下一帧真实控件激活。

### Agent Profile

面向开发、测试、自动化和智能助手：

- 完整 `describe` / `observe`；
- `act`、`input.inject`、`command`；
- `time.control`、`render.snapshot`；
- 完整帧、事件和输入控制；开发实例默认开放，运行实例需要使用者授权。

Agent 是“无体之心”；AT 是“不同的身体”；两者共享同一个 Agency。

## 8. 一致性与错误

- 一个 World 只有一个公共语义序列；每个状态只有一个所有者，屏幕、AT、Agent 不各自保存另一份权威副本。所有者同步进 World 的内容构成带 `seq` 的公共视图；未被投影的内部状态不在公共视图内。
- 每个快照绑定 `seq`；动作、输入、事件按 `seq` 可排序；输入和动作在应用线程上串行生效。人源键盘/指针/粘贴等输入修改公共状态后主循环立即同步 World 并推进 `seq`（见 `act` 节 L2-5 说明）。
- 同一个 server 的多个 session 共享一个 World；服务端单线程按 poll/连接顺序完整串行处理请求（异步回调如 `lease_acquire` 的 `wait_ms` 授予、`lease.revoked`、异步桌面观察结果通过 mailbox 投递到 `server` 事件循环回包，不在后台线程并发改 World）。0.3 提供可选写租约（含 fencing 与 `wait_ms` FIFO）、`expected_seq` 和 `idempotency_key`（见各方法节）。
- 语义动作必须经过与人类操作相同的状态机、焦点和输入仲裁；不得有 Agent 专用逻辑。
- 动作执行失败不回滚已经发生的副作用；需要事务的应用应提供显式原子命令，而不是假装每个动作都可回滚。

### 0.3 错误码与 `error.data` 契约

**统一硬约束**：0.3 所有 JSON-RPC 错误的 `error.data` **恒为 JSON 对象**，并且**始终包含** `retryable`（布尔）与 `hint`（非空字符串恢复提示）两个字段（`Protocol::error` 统一兜底注入）。

| 错误码 | 场景 | `data` 关键字段与 `reason` |
|---|---|---|
| `-32700` / `-32600` | JSON 解析失败 / 非法 JSON-RPC 请求对象或缺 `method` | `reason`（解析/请求错误） |
| `-32601` | 未知 `method` | `method`（请求的方法名） |
| `-32602` | 参数错误：`hello` 版本非 `0.3` 或未知 `features`/`capabilities`/`profile`；`act`/`command` **schema 预检失败**；`observe.snapshot` 未知顶层或 `include` 键；`time.control` 未知 action / 缺 `ms` / 传 `frames`；`idempotency_key` 超 128 字符等 | `field`、`expected`（或 `supported_keys`/`received`）；schema 预检失败带 `reason:"schema_invalid"`、`message`；`time.control` 带 `reason:"unknown_action"` / `"unsupported_parameter"` |
| `-32000` | 服务端渲染/通用错误（如 `render.snapshot` 未挂 renderer 或返回结构不符） | `reason`（如渲染错误说明） |
| `-32001` | 动作/命令/输入执行失败（能力足够、非参数预检错） | `reason`：`node_not_found`（`retryable:true`）、`command_not_found`、`action_unsupported`、`handler_error`（`message` 含 handler 原文）等；附 `node`/`action` 或 `command`、`message` |
| `-32002` | 单条响应超过 4 MiB 输出上限（仅替换该条响应，不断连） | `actual_bytes`、`limit_bytes`、`hint`；**异步任务产生的超限响应同样携带原请求的 `id`**（已修复 0.2 异步路径 `id:null` 缺陷） |
| `-32003` | 写租约冲突、fencing 失败或排队超时 | `reason`：`lease_held`（他人持有效租约且未带凭证）、`stale_lease`（凭证缺一半/值不符/已过期，即便此刻无持有者）、`lease_wait_timeout`（`wait_ms` 到期未授予）；公共字段 `current_seq`、`remaining_ttl_ms`、`holder_session_id`（有持有者时）、`retryable`（`lease_held`/`lease_wait_timeout` 为 `true`，`stale_lease` 为 `false`） |
| `-32009` | `expected_seq` 乐观并发不匹配 | `expected_seq`、`current_seq` |
| `-32010` | **能力位拒绝**（缺 `observe`/`act`/`input`/`command`/`time`/`render` 能力；profile 不被允许等） | `reason:"capability_denied"`、`required_capability`、`session_capabilities`（本会话实际能力数组）；**先于租约检查** |
| `-32011` | **Session 生命周期状态错误** | `reason`：`not_initialized`（未 `hello`）、`already_initialized`（重复 `hello`）、`session_closed`（关闭后请求） |

## 9. 验收

1. **开发者检查**：一个只读 `describe`、`observe.snapshot` 的 Agent 能指出
   接口的正交性、必需步骤、是否有坐标/隐藏约定。
2. **一端操控**：用户通过语言让 Agent 完成“打开文档、改字号、切换主题、保存”，
   Agent 不需要系统无障碍树或屏幕坐标。
3. **AT 等价**：同一 World 的节点、焦点、文本、动作能被 AT Profile 映射到
   标准无障碍语义，不出现两棵树。
4. **无头可控**：没有窗口和显示器的情况下，`describe`、`observe`、`act`、
   `input`、`time.control` 仍可工作；`render` 是可选的图像投影。
5. **开发期全开**：开发 Agent 可以在无授权摩擦的 Session 中观察、控制、步进、
   截帧；运行期同一接口由使用者授权。

## 10. 当前未决项（libliui-agency/0.3）

> 注：转换层直接度增强（`act` 响应内嵌变更与真实同步、`since_seq` 增量、精简 `diff`、
> `idempotency_key`、错误码细化、fencing 与 `wait_ms` 租约协调、人源输入无盲区）已在 L1+L2
> 批次随 `libliui-agency/0.3` 与 `libliui_agency` `SOVERSION` 2 落地（其后 P3-G 将 `SOVERSION` 升至 3）；下列为剩余长期项。

- 大帧 artifact/blob 的压缩、长期生命周期和跨会话清理；当前只有 per-World
  有界 blob（32 个/64 MiB，最旧淘汰）与分块 `blob.read`；
- 其他平台（Windows UI Automation / macOS AX）的 AT 映射尚未立项；当前
  Linux AT-SPI 字段映射见 [`AGENCY-AT-MAPPING.md`](AGENCY-AT-MAPPING.md)；

这些未决项不妨碍先实现最小 World：稳定 Node、`describe`、快照/事件、
语义动作、原始输入、用户授权、无头模式和逻辑时间控制（非虚拟化真实 I/O 时钟）。

## 11. 与 MCP 的边界

libliui 不实现 MCP server，也不把 World 镜像成 MCP server 的第二套语义。
Agent 与 AT 进入程序世界的公开入口是 LAP/World；MCP server 不是 LAP 的替代品
或兼容层。

MCP 客户端属于工具接入，是 Agent 的“手和脚”，不是世界本体或协议层。它以后再做；
当前不实现，也不为它预留协议或 ABI 形态。
