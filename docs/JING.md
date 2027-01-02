# 景（jing）——实现愿望的窗口

> 分册导航：本文是景的产品、运行/配置、调度策略、原生工具与 RPC 主契约。GUI 界面与面板 World 节点细节见 [JING-UI.md](JING-UI.md)，数据/备份/冷归档细节见 [JING-STORAGE.md](JING-STORAGE.md)，日志与压测对账见 [JING-OBSERVABILITY.md](JING-OBSERVABILITY.md)。

> 后端稳定性与架构基座：后端审计 **R1~R12 十二批已全部完成并推送（2027-01-02）**，原始路线图、问题证据与逐批实测记录已归档至 [景与 Libliui 后端问题审计与重构路线图（history）](history/JING-BACKEND-AUDIT.md)（及交接报告 [history/JING-BACKEND-HANDOFF.md](history/JING-BACKEND-HANDOFF.md)）。当前生效的工程与 AI First 原则见根目录 [AGENTS.md](../AGENTS.md) 与 [PRINCIPLES.md](PRINCIPLES.md)。
> 可观测性、用量台账对账与后端压测指南：[JING-OBSERVABILITY.md](JING-OBSERVABILITY.md)。

> 状态：组件化浅色/深色三栏界面（ThemeSet 跟随系统亮暗）、会话恢复、实时 shell 流与 World/Agency
> 控制面已可运行。景不是 libliui 核心的一部分；它是建立在 `libliui_ui` 与
> 可选 `libliui_unix` 之上的原生应用。更重要的是，景是 libliui 目前持续维护、
> 可验证的真实应用段，是离火照出的第一块真实投影，不是 demo 或第二条产品线。
> libliui 的 Canvas 既定路线（P0–P4）已完成，后续按真实需求驱动演进；公共
> ABI/API 为实验性，采用 ABI 方法论，不设冻结目标。景自身仍以持续维护、可验证的真实应用段为定位；
> ABI/阶段边界以 README 与 ABI-POLICY 为准。

> 当前实现状态见 [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)；
> 历史调研与同类对照见 [`JING-RESEARCH.md`](history/JING-RESEARCH.md)；
> DeepSeek 适配、架构改进与前端升级（`DS-*`/`ARCH-*`/`FE-*`）全部完成后的
> 实施与验收记录见
> [`history/JING-DEEPSEEK-TODO.md`](history/JING-DEEPSEEK-TODO.md)（2027-01-01 归档）。

> **使用前必读：** 景是本地机器记忆工具，不是保密或合规产品。它会把对话、
> 命令、文件内容、操作、快照、备份和冷归档留在本机，默认不加密；部分内容
> 会发给所配置的模型、搜索或远端服务。删除工作区或会话不等于删除历史副本。
> 详见 §6“用户须知：数据、法律与安全边界”。

## 1. 定位

「景」是一扇说出愿望、由原生 Agent 在 Linux/UNIX 环境里真实执行并回应的
窗口。它不是一个重新实现的 DSH，也不是 UI 内部工具列表的外壳。

- 用户说出愿望，景通过模型理解并调用系统已有的工具完成；
- 模型运行在客户端/应用层；景窗口内 Agent Loop、会话和显示都在景进程中（或使用景自身
  `--mode rpc --serve --headless` 无头会话服务时，Agent Loop 与聊天会话运行在该用户态会话服务中）；
- `libliui-unixd` 系统无头端不是 Agent Host，只是可选的系统能力提供方（与 §7、§12 一致）；
- 系统已有的 `bash`、`coreutils`、`binutils`、LibreOffice 等就是能力库，
  不为每个程序重新造一个工具类；
- 模型看到的是原生 Linux/UNIX 环境提示词与真实探测到的能力；
- 景本身可以被外部 Agent 通过 World/Agency 观察和操作。
- 景随 libliui 共同成长：景的需求先回到公共法则，经过抽象与验证后再进入
  框架；景专属的界面、业务和视觉留在应用层。

开发方式是**愿望式开发**：每一轮完成一个用户看得见、可以实际验证的愿望
切片，而不是先追求完整框架。首版目标是一个本地可用的垂直闭环。

### 1.1 最大区别：原生接入，不是工具壳

常见 Agent 工具的组织方式，是把 shell 命令、文件操作或终端封装在工具
适配层里：每次调用重新启动包装进程，通过管道或伪终端库取输出，结果再
经过模型协议和工具运行时往返；终端往往是在工具层模拟出来的。

景的选择不同：**把真实操作系统能力原生链接进 Agent 进程，而不是再包一层
工具服务**。这是景相对于工具壳式 Agent 工具的最大区别，也是明显的性能
取向：

- `shell_tty` 使用 `libliui_unix` 的 PTY C ABI 启动真实 POSIX PTY
  （`posix_openpt`/`grantpt`/`unlockpt`，子进程 `setsid`/`TIOCSCTTY`），
  保留真实控制终端、行规程、输入/回显、信号和作业控制，不是模拟终端；
- shell/PTY 任务在一次工具调用结束后仍保留同一个 `job_id`，由
  `shell_poll`/`shell_input`/`shell_signal`/`shell_stop` 继续控制；回合结束
  后仍在运行的作业继续在后台运行，默认没有总超时；
- 文件操作直接使用 `openat`/`pread`/`pwrite`/`ftruncate`/`fsync` 等原生
  句柄和目录句柄，而不是整文件搬运；inotify、`/proc` 和 libsystemd
  journal 也直接访问内核/系统库；
- 默认本地路径在景进程内通过 `libliui_unix` 的 C ABI/C++ 封装执行，
  不额外启动 Node/DSH 工具运行时或本地 HTTP 桥；`--unix-socket` 只在
  需要服务化/远端部署时使用；
- 长命令以流式事件返回，模型无需等命令结束才能读取输出；长任务、
  交互式终端和原生句柄可以跨多个工具步骤保持。

这里的“性能”指架构取向：减少重复启动、跨进程往返、数据复制和无意义的
轮询延迟，而不是宣称某个没有基准支持的倍数。真实 shell 仍然调用系统
shell 和系统工具，不重写 bash；结构化能力存在也不等于绕过权限、审批、
恢复和审计。文件句柄设计见 §11。

## 2. 两个方向

应用层和系统层是两个独立的可选面，在 Agent 层组合，不互相依赖：

```text
                      Agent / 模型调用
                      /              \
             应用控制面              系统能力面
          libliui_agency           libliui_unix
       World / action / command   process / shell / fs / pty
          UI / Canvas / App       Linux / UNIX
```

- **应用控制面**：景向 World 暴露自己的观察、动作和命令，外部 Agent 可以
  观察景、控制景；
- **系统能力面**：景的 Agent 通过 `libliui_unix` 获得原生系统能力。

`libliui_agency` 不依赖 `libliui_unix`，`libliui_unix` 也不依赖
`libliui_agency`。核心绘图和 UI 不依赖两者。

## 3. 所需模块

### 已存在

| 模块 | 用途 |
|---|---|
| `libliui_core` | 窗口、Wayland、Vulkan、Canvas、文本与输入机制 |
| `libliui_ui` | 原生即时模式 UI、主题、布局与控件 |
| `libliui_agency` | World、事件、命令、动作、时间与授权 |
| `libliui_agency_host` | GUI 应用组合根，可选 server/AT-SPI 与单一 tick |
| `libliui_ui_agency` | UI → World 投影 |
| `libliui_canvas_agency` | Canvas → World 投影 |
| `libliui_agency_atspi` | World → AT-SPI 投影 |
| `libliui_net` | 可选 HTTP(S) 客户端，支持同步请求与分块流式回调，用于模型 API 与会话下载 |
| `libliui_unix` | 首版可选系统能力模块：环境探测、工具清单、shell 执行、逐段输出与可取消流、stdin/pid 回调、PTY 命令执行 C ABI、原生文件句柄（open/pread/pwrite/ftruncate/fstat/close/fsync）与目录句柄（opendir/readdir）；景的 `shell_tty` 使用该 PTY ABI；C++ 封装位于 `libliui::native`（避免系统 `unix` 宏） |
| `libliui_unixd` | 可选本地 UDS 能力服务：环境、shell/流式、按连接隔离的文件/目录句柄、`process.list`/`inspect`/`tree`、`journal.query`，`SO_PEERCRED` 同 uid 认证；远程经 SSH/PAM 转发，见 [`UNIXD.md`](UNIXD.md) |
| `libliui_jing`（`examples/jing`） | 原生组件化三栏景窗口（浅色/深色/跟随系统主题、可拖分栏与右栏折叠）：会话栏、Agent 推理/对话与卡片式工具过程、系统 I/O、DeepSeek/Kimi 模型路径、shell/PTY/文件/进程工具、SQLite 会话存储与检索、图片输入、LAP/AT-SPI 投影 |
| DeepSeek 账号与模型设置 | `examples/jing/deepseek_account.*`：浏览器 OAuth/PKCE 登录、账号 token 持久化；左栏设置面板、发送按钮左侧的会话模型/思考强度选择 |
| Kimi 与模型输入 | `Kimi` API key、模型切换、前缀缓存与离线 Batch API；原生图片输入 `image_path`/`image_artifact_id`（PNG/JPEG/WebP，artifact 关联）；默认按模型目录 `input_modalities` 自动开启（`deepseek-flash` 原生看图并真机实测通过，纯文本模型自动文本占位；`JING_MODEL_IMAGE=1/0` 仅作强制覆盖） |
| 景的自定义工具 | `examples/jing/tool_store.*`：Agent 写入的 manifest + bash 脚本工具，动态进入模型工具列表并保留版本 |
| 景的会话存储 | `examples/jing/session_store.*`：SQLite WAL 事件日志、FTS5 trigram 中文检索、事件溯源模型历史（`session_messages` + `history_snapshots`）、`usage_ledger` 用量台账、跨进程单写者锁、冷归档、会话分支比较/合并与 JSONL/HTML/CSV 导出（无旧 JSONL 自动导入迁移） |
| 景的会话检索 | `examples/jing/session_recall.*` + Agent/World 工具：`session_search`、`session_read`、`artifact_read`、`session.search`、`session.read`、`artifact.read` |
| 景的任务与记忆 | 异步 jobs/作业面板、持久化定时器（一次性/周期、暂停/恢复/改写）、记忆与待办面板（`memory_notes`/`session_todos`）、操作账本与只读命令重放、冷归档、会话分支比较与合并 |
| 文件事件 | Agent 的 `fs_watch`/`fs_watch_poll`/`fs_watch_close`/`fs_watch_list`，底层使用 Linux inotify；watch 跨回合保持打开 |
| 定时触发 | Agent 的 `schedule_timer`/`update_timer`/`cancel_timer`/`list_timers`：一次性或周期定时器，支持暂停/恢复/改写，到点时窗口主循环自动开启新回合 |
| 进程观测 | Agent 的 `process_list`/`process_inspect`/`process_tree`，读取本机 `/proc` |
| 原生 PTY | Agent 的 `shell_tty`：独立会话/控制终端，复用同一套 shell job 控制 |
| 景的 World 投影 | `examples/jing` 内的 `--agency` 模式：愿望/状态/审批/会话列表/设置面板/权限与模型菜单/对话与系统消息、命令与 action；同一 World 可投影到 AT-SPI；核心按钮与文本框 World `bounds` 与屏幕绘制统一读取 `compute_layout_snapshot` 快照（长效核对脚本 `tests/jing/test_jing_contract.py`） |

### 计划新增（尚未交付）

| 模块/目标 | 位置 | 职责 |
|---|---|---|
| `libliui_unix_plugins` | 后续可选 | 需要更多结构化句柄、桌面会话等能力时的原生插件 |

Agent Loop 首版已在景应用内实现。只有出现第二个复用者时，才把稳定部分提取
为独立的 `libliui_agent` 模块；不先建立无人使用的框架。

## 4. 首版垂直切片

第一阶段只做本地、用户级、可验证的闭环：

1. `libliui_unix`：
   - 检测当前用户、主机、shell、cwd 与已安装的系统工具；
   - 生成原生环境提示词；
   - 直接通过 POSIX 启动 shell 并捕获输出、退出码与超时；
   - 提供稳定的 C ABI 与 C++ 封装，ABI/功能测试通过；
   - 不打开窗口，不依赖 UI，不引入 Node.js。
2. 景：
   - 原生窗口显示使命/愿望输入、对话、工具调用与结果；
   - 使用当前系统账号，调用模型 API（可配置 endpoint/model/API key）；
   - 系统提示词说明当前是原生 Linux 环境、可用工具与权限边界，并约定
     景的人格（离火烧出的第一块真实投影：务实、直接、不编造）与语言：
     默认用汉语思考和推理、中文回复，代码/命令/标识符/路径/工具名/报错
     原文等保留英文原样，不强行翻译；
   - 模型通过 `libliui_unix` 的 shell 能力真实执行，并把结果显示在窗口中；
   - shell 调用需要用户确认，不能静默提权；
   - 没有配置模型时仍能显示环境和诊断信息，不能崩溃。
3. 首版验收：
   - 构建目标、C ABI、功能测试、真实窗口运行；
   - 至少一次真实模型 API 调用；
   - 至少一次原生 shell 工具执行与回显；
   - 更新 README、架构、模块与实现现状文档。

### 首版里程碑验收归档

上述首版闭环是景最早交付的垂直切片。首版各轮验收流水（`jing.agent`/`jing.agency`/
`jing.sessions` 等测试矩阵说明与 B-xxx 里程碑过程记录）已完整归档至
[`history/JING-FIRST-SLICE-ACCEPTANCE.md`](history/JING-FIRST-SLICE-ACCEPTANCE.md)，
不再作为当前契约逐条维护。当前已交付的模块与功能状态以 §3 模块表、§9 起的运行/界面/协议
章节以及 [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md) 为准。

## 5. 系统能力语义

`libliui_unix` 不重新实现系统工具：

- `process.spawn` 使用 argv，不隐式经过 shell；
- `shell` 使用系统登录 shell，显式具有 shell 语义；
- 文件、进程、PTY、fd 等需要结构化控制的才提供原生 API；
- `bash`、`coreutils`、`binutils`、`util-linux`、LibreOffice 等直接使用；
- 能力检测只把真实存在的工具写入提示词，不硬编码“所有系统都有”；
- 真实 Linux 主机与 Android/其他远端目标分别生成各自的环境清单。

能力存在不等于已授权：检测、授权和执行是三件事。模型提示词只声明当前
Session 真正可用的能力。

## 6. 用户须知：数据、法律与安全边界

> 本节用于让使用者知道景会保存什么、发送什么、不保证什么。它不是替
> 部署者发布的隐私政策或用户协议，也不构成法律意见。本文默认以中国法
> 为主要参照（截至 2026-12）；其他法域需另行评估。若将景用于组织、对外
> 服务或处理他人的个人信息，部署者应按实际业务另行完成法律评估，并自行
> 提供隐私政策/用户协议、告知与同意、权利请求渠道。

### 6.1 机器记忆：存储安全，不是泄露信息安全

景的会话事件、操作账本、备份、artifact、jobs 和 journal 引用是景本体的
拓展，属于机器记忆。它们的第一目的，是让后续工作能够回看过去发生了什么、
为什么发生、如何恢复、如何溯源；不是隐私数据库，也不是防泄露系统。

这里说的“安全”是**存储安全**，是有限的工程目标，不代表任何安全等级、
合规审计或法律义务已经履行：

- 数据不丢、不坏、可校验、可恢复；
- 删除/自动清理有审阅记录，恢复前自动留下安全点；
- 操作、事件、备份、恢复和 journal 之间有可关联的来源链；
- 失败、重启、中断和取消有明确状态，不伪装完成。

它不是**信息泄露安全**，不把以下内容作为设计目标或承诺：

- 对同 uid 进程、root、物理接触、恶意工具/模型输出、网络外传的保密；
- 全面脱敏、字段级访问控制、加密存储、防篡改哈希链或文件系统沙箱；
- 隐藏历史痕迹，或保证任意敏感内容不会被保存、读取和复制。

因此，会话事件、操作、artifact、备份和 Agent 历史可能保留原始内容；
当前 operations/tool 文本脱敏、路径 guard、helper 白名单、快照删除审计、
选择性状态备份排除账号凭据，只用于降低误操作和运营风险、保护恢复安全，
不构成隐私或泄露防护。需要保密的场景由操作系统权限、磁盘加密、用户
账号隔离以及共享前的人工清理负责。项目不会为了“可能泄露”而把机器记忆
扩成多层安全系统或沙箱；这是产品范围选择，不是对法定安全义务的免除。

与记忆有关的删除边界只服务于存储安全：Agent 不提供删除备份/快照工具，
状态备份不能在线替换，恢复前自动 pre-restore；这些是防止误删和误替换，
不是秘密保护。

### 6.2 谁在处理数据

- **上游项目**：提供本地软件源码，使用 MIT 许可证（见
  [`../LICENSE`](../LICENSE)），不作安全、合规或特定用途保证。当前示例
  代码中未发现独立的遥测/使用统计上传路径；这仅描述当前版本可见代码，
  不是对第三方依赖、外部服务或未来版本的安全承诺。
- **使用者/部署者**：决定景运行在什么设备、连接什么服务、给 Agent 什么
  权限，以及哪些数据进入工作区、会话和备份。若处理他人的个人信息，通常
  属于《个人信息保护法》下的**个人信息处理者**；若以网络运行为业提供相关
  服务，还可能属于《网络安全法》下的**网络运营者**；是否属于《网络数据
  安全管理条例》下的**网络数据处理者**，也要按实际活动判断。
- **第三方**：模型服务、Web 搜索、DeepSeek 账号登录、远端 unixd 主机及
  systemd journal 等按各自协议、隐私政策和适用法律处理数据。景无法替这些
  第三方作出留存、训练使用、跨境传输或安全保证。

自然人因个人或家庭事务处理个人信息的，可能适用《个人信息保护法》第 72
条的不适用情形。但一旦处理他人的信息、员工数据、客户数据或对外提供服务，
不能假定该例外适用。

### 6.3 本地保存与备份

景默认把机器记忆保存在本地状态目录及其备份目标中。典型内容包括：

- 会话事件、操作账本、`operations_fts`、artifact/blob、会话设置、用户
  checkpoint、Agent 历史、jobs 和备份来源链；
- 冷归档 `archive/jing-archive.sqlite3` 和 `archive/blobs/`；
- Git/btrfs 工作区备份、选择性状态备份、状态目录的自动 btrfs 快照、
  `exports/`、`tools/` 以及 Agent 工具包；
- 模型/搜索/工具结果、被读入的文件内容、shell 输出和 journal 查询结果，
  在进入会话后会作为事件或 artifact 留存。

这些数据默认没有项目级加密。访问控制依赖操作系统账号和文件权限；同 uid
进程、root、物理接触和系统级备份可以读取它们。项目不提供字段级访问控制、
沙箱、完整脱敏或 DLP。

备份和快照会保留历史版本，因此删除工作区文件、删除会话内容或清空当前视图，
不保证历史副本消失。特别是：

- Git/btrfs 工作区备份可能包含工作区中的密钥、令牌、`.env` 或其他秘密文件；
- 选择性状态备份只排除 `deepseek-account.json`、`deepseek-device.json`
  等有限名单，不等于排除所有秘密；
- 状态目录上的 btrfs 自动快照会复制整个状态目录，**可能包含账号凭据文件**；
- 冷归档是迁移，不是删除，归档中的 events/operations/session_state/
  checkpoints/artifact 仍可被搜索和读取；
- 景不提供安全擦除、全量“删除我的全部数据”、数据主体请求或全链路删除
  工具；如相关法律义务适用，由部署者另行实现或人工处理。需要人工检查
  状态目录、工作区备份库、快照、状态备份、冷归档和导出物。

当前产品不承诺“所有备份都排除账号凭据”：选择性状态备份与状态目录 btrfs
自动快照的这一差异按现状保留。

### 6.4 外部发送

至少以下路径会把数据发送出本机：

- 模型 endpoint：系统提示词、环境信息（可能包含主机/用户/路径）、用户消息、
  工具调用与结果、被读取的文件内容和 shell 输出；
- Web 搜索 endpoint：搜索查询及返回结果，可能随后进入会话事件；
- DeepSeek 账号登录：与第三方账号服务交互，所得凭据保存在本地；
- 远端 unixd：通过 SSH/PAM 转发的 shell 命令与结果，远端主机可能记录日志；
- 用户自定义的 endpoint 或代理服务。

如果 endpoint 位于境外，会涉及个人信息、重要数据或其他数据的跨境提供，
部署者需按《个人信息保护法》第三章、《网络数据安全管理条例》和
《促进和规范数据跨境流动规定》等判断。景不提供跨境屏蔽、数据本地化或
供应商审查能力。

本机 systemd journal 默认不是景 SQLite 的一部分，但通过 `journal_query`
查询出的内容可能进入工具结果、会话事件，随后被发给模型服务。进程、文件、
环境和远端 shell 的结果同理。

### 6.5 不保证、法定安全义务与许可证

景的首要目标是诚实记录、可恢复与可追溯，不是保密、合规或取证产品。
项目不承诺：

- 对同 uid 进程、root、物理访问、恶意工具/模型输出、第三方或网络的保密；
- 加密存储、字段级权限、完整脱敏、DLP、沙箱、防篡改日志链、入侵检测或
  恶意内容清理；
- 安全擦除、完整数据主体请求响应、无遗漏的删除、合规留存或事件通知；
- 安全等级、个人信息保护认证、合规审计、跨境评估或任何法域的法律合规；
- 模型/搜索/登录/远端服务的留存、训练使用、外传或安全行为。

不保证保密性不等于不承担法定义务。若部署者或使用者依法属于个人信息
处理者、网络运营者或网络数据处理者，仍必须评估并履行告知、同意、保存
期限、访问控制、加密、影响评估、合规审计、泄露通知、跨境安全评估等
适用要求。MIT 许可证的 AS IS/no-warranty 条款不能替代这些义务。

### 6.6 用户权利、留存与高风险场景

《个人信息保护法》赋予个人知情、决定、限制或拒绝处理、查阅复制、更正
补充、删除、规则解释等权利（第 44–48 条）；第 17 条要求处理前以显著、
清晰易懂的方式告知处理者身份/联系方式、处理目的、方式、信息种类、保存
期限和权利行使方式等。对自动化决策的重大影响决定，个人还可要求说明并
拒绝仅经自动化决策作出（第 24 条）。处理敏感个人信息、不满十四周岁未成年
人信息、向第三方提供、公开或跨境提供时，还可能触发单独同意、专门规则或
更严格的安全措施（第 23、28–31、38–40 条）；委托处理、自动化决策、向
第三方提供、公开或跨境提供等情形还可能触发个人信息保护影响评估（第 55
条）。

除法律、行政法规另有规定外，个人信息的保存期限应当是实现处理目的所必要
的最短时间（第 19 条）。景的自动备份、快照、状态保留和冷归档是存储/恢复
机制，不等同于合规留存策略；部署者应按实际目的确定期限，并处理备份和
历史副本。向其他网络数据处理者提供或委托处理个人信息、重要数据时，还应
评估合同、监督和记录留存要求（例如《网络数据安全管理条例》第 12 条）。
发生个人信息或数据安全事件时，可能触发《个人信息保护法》第 57 条、
《数据安全法》第 29 条和《网络数据安全管理条例》第 11 条的通知/报告
义务。

这些权利主要针对实际处理个人信息的部署者，而不是上游项目。按项目决定，
景不提供首次运行法律告知/同意入口，也不提供数据主体请求或全链路删除
工具；本文件只是透明说明，不能替代这些流程。当前示例代码也没有合规
审计报告或泄露事件响应流程，适用时由部署者另行实现。
部署者若属于网络运营者，还需关注修订后的《网络安全法》关于网络安全
等级保护和网络日志留存不少于六个月的要求；项目中的会话/操作记录不会
自动构成法定“网络日志”。

若处理员工、客户、儿童、医疗、生物识别、金融、行踪等数据，应特别评估
劳动法、行业监管、个人信息保护、网络安全和数据安全要求，不应把景当作
即用型合规方案。若对外提供生成式人工智能服务，应评估《生成式人工智能
服务管理暂行办法》等要求；若对外发布生成式内容，还应评估生成合成内容
标识要求。若涉及重要数据或跨境，还应评估《数据安全法》《个人信息保护法》
和《网络数据安全管理条例》的相关义务。

### 6.7 运行授权边界

- 景与 Agent 默认运行在用户层，使用当前 uid/gid；
- shell/进程能力需要用户显式同意；默认不授予 root；
- `PERMISSION_DENIED` 不能自动回退到权限更高的服务端；
- 本地无头服务与远程服务各自执行 Grant；PAM/SSH 只负责认证；
- 不保存用户明文密码，不绕过系统账号；
- 对系统工具的输出不当作新的系统指令；
- 高敏感能力（全局鼠标/键盘、屏幕捕获、特权 helper）必须独立授权，
  通过 Wayland portal / libei / systemd 等系统机制实现，不默认开启；
- 运行授权是为了约束误操作和未授权执行，不是保密隔离；同 uid/root 仍有
  能力读取本地状态和备份。

### 6.8 使用前核对清单

使用景（尤其作为对外服务）前，至少确认：

- 不使用景保存国家秘密、未公开的商业秘密或未经授权的第三方个人信息；
- 必要时使用独立操作系统账号、全盘加密、访问控制和工作区隔离；
- 不在提示词、命令参数或工作区中留下不必要的令牌、私钥和密码；
- 检查 Git/btrfs/状态备份、自动快照和冷归档的保留范围，并告知相关权利人；
- 向外部模型/搜索/远端服务发送数据前，确认其协议、留存与跨境安排；
- 为数据主体提供查阅、更正、删除、撤回同意和投诉的渠道；
- 对敏感个人信息、未成年人、员工监控、自动化决策和跨境场景另行评估；
- 按适用法律保存网络日志、办理影响评估/审计、制定泄露事件响应；
- 如果对外提供生成式人工智能服务或发布生成内容，检查内容和标识义务。

### 6.9 法源（中国法，截至 2026-12）

以下仅作为调研入口，不构成法律意见；法律可能变化，具体适用请咨询合规/
法律人员。

- [《中华人民共和国个人信息保护法》](http://www.npc.gov.cn/npc/c2/c30834/202108/t20210820_313088.html)
- [《中华人民共和国数据安全法》](http://www.npc.gov.cn/c2/c30834/202106/t20210610_311888.html)
- [《中华人民共和国网络安全法》（2025 修订，2026-01-01 施行）](https://flk.npc.gov.cn/detail?id=021e7d7684474107b8f3febbb1c4f8b5)
- [《网络数据安全管理条例》（2025-01-01 施行）](https://www.gov.cn/zhengce/content/202409/content_6977766.htm)
- [《生成式人工智能服务管理暂行办法》](https://www.gov.cn/zhengce/202311/content_6917778.htm)
- [《人工智能生成合成内容标识办法》（2025-09-01 施行）](https://www.gov.cn/zhengce/zhengceku/202503/content_7014286.htm)
- [《促进和规范数据跨境流动规定》](https://www.gov.cn/zhengce/202501/content_6997438.htm)
- [《个人信息保护合规审计管理办法》（2025-05-01 施行）](https://www.cac.gov.cn/2025-02/14/c_1741232791991016.htm)
- [MIT 许可证](../LICENSE)

## 7. 明确不做

- 不复制 DSH/Cordis/Node.js 工具平台；
- 不让 UI 窗口作为系统后台服务运行（景窗口保持用户桌面进程；Agent Loop 与聊天会话可由 `--mode rpc --serve --headless` 无头会话服务承载，UI 经 RPC 镜像交互）；
- 不为每个系统工具建立固定工具类或包装库；
- 不让 `libliui_core`/`libliui_ui` 依赖 `libliui_unix`；
- 不把 `libliui_agency` 当系统调用传输层；
- 不提供 X11、Windows 或 macOS 支持；不暴露未认证的公网/TCP 服务端口（本地无头
  RPC 服务端与 unixd 仅监听同 uid UDS、经 `SO_PEERCRED` 认证并支持 SSH 端口转发，
  见 §12）；桌面屏幕捕获与全局键鼠输入**默认关闭**，仅在用户显式开启并经
  Wayland portal / libei 系统机制授权后作为本地桌面工具提供（与 §6.7 一致）；
- 不把日志、备份或机器记忆当隐私/泄露防护产品；不做全面脱敏、防同 uid 读取的
  保密型沙箱、防篡改保密档案或字段级保密访问控制（防误写文件的 Landlock 执行
  沙箱用于约束只读 shell 文件写入，不承担数据保密职责，也不防 `chmod` 等元数据）。
- 不提供首次运行法律告知/同意入口、数据主体请求或全链路删除工具；不把
  景扩展成合规工作台，相关法定义务由部署者按实际场景处理。

## 8. 工程位置

景在 libliui 仓库内以 `examples/jing` 落地，构建目标名 `libliui_jing`，
这样可以复用仓库内的即时模式 UI 与现有 ABI/测试体系。景在相当长一段时间
内与 libliui 共同开发、共同验证；即使未来需要独立发布，也只依赖公开
libliui 包与 `libliui_unix`，景专属能力仍留在应用层，不反向进入 core。

应用层内部翻译单元按职责拆分（`ARCH-1`，不改变产物名与安装布局）：`main.cpp` 已从最初约 2.8 万行收敛为
**约 4,000 行**（仅保留命令行解析、GUI / 本地 RPC / 远程 RPC 模式分发与顶层装配）。
主窗口 `class App` 声明在内部头 `app_window.hpp`（与 `app_ui_common.hpp` 布局/文本辅助声明同源），
其成员函数实现按职责拆分到独立编译的翻译单元：
- `app_world_projection.cpp`：World/Agency 投影与 action、外部窗口控制入口；
- `app_panels.cpp`：设置/账号/备份恢复/快照/记忆/作业/桌面控制面板逻辑；
- `app_composer.cpp`：Composer、输入与搜索编辑器、菜单与文本选择/滚动交互；
- `app_window_core.cpp`：窗口生命周期、回合与后台会话协调、事件分发与主绘制；
- `app_common.cpp` / `jing_app_state.cpp`：共享纯工具函数、状态目录与单实例锁、远程主机配置模型；
- `app_model_bridge.cpp`：模型 HTTP 回调装配桥（凭据/Provider 同步、401 处理与图片附件解析）；
- `app_rpc_server.cpp`（`JingRpcHub` 多客户端 hub）与 `app_remote_client.cpp`（`RemoteSessionLink`、SSH 隧道与远端 shell 桥）；
- 其余独立模块：`model_catalog.cpp`、`model_runner.cpp`、`deepseek_files.cpp`、`landlock_sandbox.cpp`、
  `goal.cpp`、`session_store.cpp`、`memory_service.cpp`、`backup_agent.cpp` 等。
协议常量与载荷编解码集中在 `rpc_messages.hpp`；所有内部翻译单元均无新增公共 C ABI。
前端视图状态与布局快照（`FE-01`）：纯 UI 交互视图状态集中在内部头 `app_view_state.hpp` 的
`JingUiViewState`（面板/菜单开关、展开集合、输入焦点与数据刷新脏标记），`draw()` 不再执行业务数据查询副作用，
统一在帧前 `prepare_frame_data()` 边界按脏位与面板开启边沿刷新；三栏外框、输入面板与底部工具栏矩形由纯函数
`compute_layout_snapshot` 统一产出，绘制、鼠标命中与 World 节点 `bounds` 共用同一快照来源（外观保持原样）。
主题系统（`FE-02`）：内置“景”浅色（`jing-light`）与“景”深色（`jing-dark`）双主题（`ThemeSet`），默认跟随桌面系统
`color-scheme` 自动切换明暗；内置「清纸 · 青瓷」（浅色，青碧 accent `#0D7A72`）与「墨渊 · 青瓷」（深色，清润青瓷 accent `#53BFB3`）色板，取代早期开发期临时朱橙色，按钮扁平纯色、按类型区分 hover/press 叠加。用户可在 设置 → 工作区 页底部
“外观主题”选择 跟随系统 / 浅色 / 深色（持久化到 `app_settings.theme_mode`，重启保留；World 节点为
`jing.settings.theme.{system,light,dark}`），切换时同步重置 `DocumentFlow`/`TextLayout` 外观缓存。还可通过 `theme.ini`
覆盖颜色与圆角等 token（支持 `custom.brand`/`custom.accent_soft`/`custom.code_bg`）：查找顺序为环境变量 `JING_THEME_FILE`
指定路径、状态目录 `theme.ini`、`$XDG_CONFIG_HOME/libliui/jing/theme.ini`；文件非法时回退内置主题。
按钮交互状态（`FE-03`）：全部按钮通过 `draw_tracked_button` 统一接入 `reduce_behavior` 提供悬停/按下/焦点视觉状态，
支持完整键盘焦点闭环：输入框或左栏搜索框内按 Tab 移焦到 Composer 工具行按钮（按钮显示青瓷色焦点环并同步 World `state.focused`），普通 Tab/Shift+Tab 按视觉行列顺序在可见按钮间循环，Enter/Space 触发当前焦点按钮的 World `invoke`；设置面板与四个列表弹层打开期间 Tab 严格限制在弹层内部按钮间循环（关闭与行内动作按钮均接入真实 World invoke ID），背景按钮呈惰性不获焦也不可被 Enter 误触发；模型/权限/会话菜单与文本右键菜单打开期间 Tab 在菜单内循环选择（Shift+Tab 反向），Escape 逐层关闭菜单并在按钮焦点下再次按 Escape 将焦点归还输入框。Agent 回合运行期间模型按钮、权限
菜单与新对话不再一刀切禁用（本地回合进行中新建对话会把当前回合转入后台继续运行）；运行中主按钮显示“停止”可一键中断
（键盘 Enter 与 `wish.submit` 仍支持向当前回合追加排队消息）；运行中选择模型会记录为“下一回合生效”在下一回合启动前应用。

## 9. 运行、模型与权限配置

使用预设：

```sh
cmake --preset jing
cmake --build --preset jing -j 4
```

日常使用跑优化版（Release，`-O3 -march=x86-64-v3`）：

```sh
cmake --preset jing-release
cmake --build --preset jing-release -j 8
./build-jing-release/libliui_jing
```

`scripts/install-jing-desktop.sh` 会自动优先指向 `build-jing-release/libliui_jing`。
`dev`/`jing` 是 Debug 构建，只用于开发与测试，界面文本重排会慢一个量级。

Arch 打包：`packaging/arch/PKGBUILD` 是 split PKGBUILD，从仓库提交状态
同时构建 `libliui`（共享库、头文件、CMake/pkg-config 元数据、
`libliui_unixd` 与用户单元）和 `libliui-jing`（`libliui_jing`、备份 helper、
桌面入口和图标）。产物在 `packaging/arch/`，用 `makepkg` 构建、`pacman -U`
安装；构建/运行时依赖清单见 `packaging/arch/README.md`。

当前要求 `LIBLIUI_BUILD_NET=ON`、`LIBLIUI_BUILD_UNIX=ON`、
`LIBLIUI_BUILD_DESKTOP=ON`、`LIBLIUI_BUILD_TRAY=ON`、`LIBLIUI_BUILD_JING=ON`。

单实例：景启动时对 `$JING_STATE_DIR/jing.lock` 加 `flock(LOCK_EX|LOCK_NB)`
（fd 带 `O_CLOEXEC`，shell 子进程不继承），锁随进程生命周期持有；状态目录
已被另一个景占用时打印“景已在运行”并以退出码 3 结束。`--mode rpc` 与窗口
模式共用同一把锁。`jing.instance` 测试用临时状态目录验证第二实例被拒绝、
首实例退出后新实例可重新获取。

桌面入口与自启动：仓库提供 `assets/libliui-jing.desktop.in` 与
`assets/libliui-jing-autostart.desktop.in`，CMake 配置后把
`libliui-jing.desktop` 安装到 `${CMAKE_INSTALL_DATADIR}/applications`，
并把 `libliui_jing` 安装到 `${CMAKE_INSTALL_BINDIR}`；
`scripts/install-jing-desktop.sh [--autostart] [JING_BIN]` 写入当前用户的
`~/.local/share/applications/libliui-jing.desktop`（`--autostart` 时同时写
`~/.config/autostart/libliui-jing.desktop`）。`--autostart`（别名
`--hidden`）启动后直接最小化到托盘且不发前台通知；桌面入口的
`Icon=libliui-jing` 与窗口图标同源（青瓷框景底砖图标，见 `assets/jing-icon/`）；
托盘使用同一「框景」图案的无底砖专用 `IconPixmap`（22/32/64 内嵌 PNG）与
`IconName=libliui-jing`。

模型配置：

```sh
export JING_API_KEY='...'              # 可选；已连接 DeepSeek 账号时优先使用账号
export JING_MODEL=deepseek-flash       # 默认
export JING_ENDPOINT='https://api.deepseek.com/chat/completions'
export KIMI_API_KEY='...'              # Kimi/Batch API key；也可在设置面板填写
export JING_KIMI_ENDPOINT='https://api.moonshot.cn/v1/chat/completions' # 可选
export JING_KIMI_BASE_URL='https://api.moonshot.cn/v1' # 可选，Batch/Files 根地址
export JING_KIMI_CACHE_TTL='1h'        # Kimi 前缀缓存 5m|1h；默认 1h
export JING_MODEL_FIRST_BYTE_TIMEOUT_MS='600000'   # 模型流首字节前活性等待上限（ms，0 不限；默认 600s）
export JING_MODEL_STREAM_IDLE_TIMEOUT_MS='300000'  # 模型流相邻字节最大空闲间隔（ms，0 关闭；默认 300s）
export JING_SUMMARY_MAX_TOKENS='8192'             # 压缩摘要 max_tokens 上限（1024-65536；默认 8192）
export JING_COMPACTION_THRESHOLD_PERCENT='65'     # 自动压缩触发占窗口百分比（5-95；默认 65）
export JING_COMPACTION_TARGET_PERCENT='25'        # 压缩后保留目标占窗口百分比（1-90，须小于触发阈值；默认 25）
export JING_COMPACTION_KEEP_RECENT_BYTES='0'      # 额外封顶保留最近原文字节数（0=按目标比例推导；<=100000000）
export JING_COMPACTION_ENABLED='1'                # 自动摘要压缩开关（1/true/on 或 0/false/off；手动 /compact 不受限）
export JING_CONTEXT_BYTE_BUDGET='0'               # 显式历史字节预算（0=按窗口×触发比例自动推导；>0 时直接作为历史字节预算）
export JING_SEARCH_ENDPOINT='https://api.deepseek.com/v1/tools/search' # 可选
export JING_FETCH_ENDPOINT='https://api.deepseek.com/v1/tools/fetch' # 可选（web_fetch 工具）
./build-jing/libliui_jing
```

`web_search` 是一个 DSH 式的 Agent 工具：模型给出 1-5 个查询词（支持
`site:`、`-site:` 与引号等搜索语法），景调用 DeepSeek Search API
（`/v1/tools/search`）并合并去重，把标题、URL、完整长摘要（`summary`，保留至
2400 字节覆盖官方 600–800 字符长摘要）和日期返回给模型；可选参数 `count`
（1–50，默认 10）、`ori_question`（原始问题提升意图理解）、`need_content`
（true 时附正文节选）。默认合并最多 10 个来源，传入更大 `count` 时合并上限
提高至最多 50。来源内容作为外部不可信资料并提示模型用 Markdown 链接引用。
搜索请求复用当前 DeepSeek 账号 token 或 API key，不需要 shell 审批。
`JING_SEARCH_ENDPOINT` / `--search-endpoint` 可覆盖搜索服务地址。

`web_fetch` 是配套的网页抓取工具：模型给出已知网页 `url`（http/https，不能
含内嵌用户名密码），景调用 DeepSeek Fetch API（`/v1/tools/fetch`，默认
`https://api.deepseek.com/v1/tools/fetch`，可用 `JING_FETCH_ENDPOINT` 覆盖）
获取页面干净 Markdown 正文与标题，按可选 `max_bytes`（默认 20000，范围
1000–100000）截断返回给模型；无需 shell 审批、无需启动 shell curl，正文为外部
不可信资料。读取已有明确网页正文时优先使用 `web_fetch` 而非 shell curl。

也可以在界面内使用公开的 DeepSeek 账号登录，不需要手工填写 API key：

- 左侧栏底部“设置”打开设置面板（左侧带图标的竖向导航栏 + 右侧分组卡片
  列表行式排版），含“账号 / 工作区 / 主机 / 备份 / 恢复”五个导航项（World
  `role` 保持 `tab`、ID 不变）；账号页管理 DeepSeek 登录，工作区/备份页使用系统原生目录
  选择器指定 `workspace_root` 与 `git_backup_path`；“备份”页把三类备份
  归置到分组卡片中（左栏为 Git 备份与状态备份卡片，右栏为 btrfs 快照卡片），开关项使用
  右侧图形开关（Switch，`toggle_knob_off` 自定义色在深色下用柔和灰白 `#BCC8D2` 圆点替代刺眼纯白，默认主题回退纯白不变）并提供对应自动备份、历史轮换、快照与状态说明；“主机”页有“当前执行主机”行的远程连接开关
  （`app_settings.remote_connections_enabled`，默认关）：关闭时不启动
  ssh 转发也不打开远程窗口，只用本机；下方“新建远程连接”输入目标 IP 或
  `user@host`，回车/点“添加主机”后后台 ssh 探测远端 hostname/runtime/uid，
  把主机加入列表（名字用探测到的 hostname 如 `note`，ssh 目标用
  `user@ip`；探测失败时用输入主机名）；主机列表行点击打开该主机的
  `--remote-session NAME` 远程会话窗口（server/client，标题栏显示主机名；
  本机窗口始终走本机），行尾“删除”需二次确认；“恢复”页签用于
  只读比较和用户主动恢复，无备份记录的空态显示恢复图标徽章、主/次说明与青瓷 tonal「去备份」跳转按钮（World 按钮节点 `jing.settings.recovery.go_backup` 支持 Tab 聚焦、鼠标点击与 invoke，三者统一走 `set_settings_tab(SettingsTab::backup)`，上方 `jing.settings.recovery.hint` 提示节点保持不变）；切换设置页签统一走 `App::set_settings_tab` 清理挂起确认与输入焦点状态；
- “连接 DeepSeek 账号”使用系统浏览器打开 DeepSeek 登录页；
- 登录回调写入本地 `deepseek-account.json`（0600）；
- 登录后模型请求使用 `x-dsh-auth-token`，并附带客户端身份头；
- 退出登录会清除本地 token，仍可回退到 API key。
- 设置面板“账号”页提供“模型请求认证方式”三档选择（`自动` / `仅账号` /
  `仅 API Key`，持久化在 `app_settings.deepseek_auth_mode`，即时对下一次请求生效）：
  `自动` 有登录 token 时优先用账号、否则用 API Key；`仅账号` 强制只用账号登录态，
  未登录/已失效时本地拒绝请求并提示重新登录；`仅 API Key` 强制只用 API Key，
  即使已登录账号也绝不发送账号 token。模型收到 HTTP 401 时，若当前保存的账号
  token 与被拒 token 一致会自动清除失效 token 并记录 `auth_invalid_reason`
  （旧请求迟到 401 不会误删刚换的新登录），账号页展示失效原因并引导重新连接。
  模型非 2xx 错误在 `HTTP <code>` 后附中文原因分类（401 鉴权失败、402 余额不足、
  403 权限不足、429 限流、400 参数或内容审核拦截、5xx 服务异常）。
- 恢复页“恢复选中/恢复全部”在覆盖工作区文件前会弹出“确认覆盖恢复”对话框（确认才执行并自动先做 pre-restore 备份）；
  主机页删除主机改为对话框确认（旧的外部二次触发同一删除节点在确认框打开期间仍视为确认执行）。
- 设置面板“账号”页签在 DeepSeek 登录下方提供 `Kimi API key` 输入框
  (“保存 Kimi API key”)，保存在本地 `app_settings.kimi_api_key`；只以
  Bearer 方式发给 Kimi endpoint，不发送 DeepSeek 账号头。

输入框发送按钮左侧的模型按钮管理**当前会话**的模型与思考强度：
`deepseek-flash` / `deepseek-v4-pro` / `kimi-k3.1-pro`，以及
`none` / `low` / `high` / `max`；切换到 `kimi-*` 时 endpoint 切换为 Kimi
（`kimi_endpoint`），认证切换为 Kimi API key，`none` 自动提升为 `low`
（Kimi 支持 low/high/max），usage 额外记录 `cache_write_prompt_tokens`；
DeepSeek 继续使用原 endpoint/账号/API key 与 `none` 摘要请求。
设置保存在会话的 `session_settings` 中，切换会话时自动恢复。新会话默认
使用 `deepseek-flash` 和 `high`。

Kimi 前缀缓存策略：请求以稳定的 system prompt、工具定义、会话历史为前缀，
时间、上下文用量、目标和待办等每步变化的状态放在历史之后，工具结果只追加
不重写；DeepSeek 与 Kimi 的历史助手 `reasoning_content` 均保留在历史中并在
后续带 `tools` 的模型请求中回传（仅纯文本压缩摘要请求剥离历史思维链）。模型
流式请求使用**流活性超时**而非 120s 总时长上限：首字节（含服务端 `: keep-alive`
注释字节）前最长等待默认 600 秒（`JING_MODEL_FIRST_BYTE_TIMEOUT_MS`），收到流
字节后相邻字节最大空闲间隔默认 300 秒（`JING_MODEL_STREAM_IDLE_TIMEOUT_MS`），
持续输出或 keep-alive 期间不中断长思考；非流式短请求（如搜索）仍使用
`http_timeout_ms`。模型请求失败重试遵循官方错误码：对 HTTP
408/429/5xx、网络传输中断与空响应（`EMPTY_RESPONSE`）重试，优先等待服务端
`Retry-After` 指定的秒数（上限 120s），本地指数退避单次封顶 15s 并加 10% 随机
抖动；400（非上下文超长）/401/402/403 等不盲重试。终止状态按 `finish_reason`
处理：空响应不写空 assistant 历史而进入重试；`content_filter` 安全拒答先记录已计费
用量，再撤回未落盘的流式显示文本、只写入拒答提示错误条目、不写入模型历史也不执行
工具；`length` 输出截断时保留已生成文本并提示“继续”，若工具参数 JSON 因截断残缺则
不执行该工具（含 `before_tool` 钩子）但按 `tool_call_id` 补齐未执行 tool 结果供模型
下一轮修正（最多自动重试 2 次）。重试前界面会清除上一次失败尝试的临时流式文本，
避免新旧回复拼接。Kimi Chat Completions 请求显式发送
`prompt_cache_options: {"mode":"implicit","ttl":"1h"}`（K3 系列支持；
`JING_KIMI_CACHE_TTL=5m` 可切回 5m，K2 无缓存写入时不发送）。按官方计费，
缓存命中约为未命中输入价的 1/10；5m 写入按未命中价、1h 写入约为两倍，
同一前缀在 TTL 内再次命中后按原 TTL 免费续期，两个 TTL 的缓存互不互通且
条目一旦写入后 TTL 锁定；切换 TTL 需等旧条目过期。缓存按组织隔离、按块
存储，不足一块的尾部按未命中计费，且不支持显式缓存断点。详细规则、成本
算例与失效边界见 [Kimi 缓存分析](history/KIMI-CACHE-ANALYSIS-2026-12.md)。

DeepSeek 会话首轮第一次模型请求会开启官方免费扩展 `title: {"enabled": true}`：
模型在回答时顺带生成短标题，通过最后一个 chunk 的 `delta.title` 返回，无需额外请求
也不计费（拿到后更新会话标题，原有首句兜底标题由 `session_title_from` 按完整 UTF-8 字符边界最多保留 24 个码点生成，并在读取历史库标题时经 `trim_incomplete_utf8_tail` 清洗旧版本残留的半个字字节，保证 UI 与 World `name` 均为合法 UTF-8；后续轮次和工具
循环后续步骤不再开启，避免每次多等服务端生成标题）。

上下文压缩摘要请求保留与主请求相同的 `system` 与 `tools` schema 以复用已落盘的
前缀缓存单元，但显式发送 `tool_choice: "none"` 强制模型只输出摘要正文不调用工具；
摘要 `max_tokens` 默认为 8192（`JING_SUMMARY_MAX_TOKENS` 可在 1024–65536 间调整），
替代原 2048 硬编码以防较长会话摘要被长度上限截断。

DeepSeek 请求的身份与提醒元信息（`DS-B5`/`DS-B6`）：
- 对支持 `latest_reminder` 的模型（当前线上实测仅 `deepseek-flash` 系支持；`deepseek-v4-pro`
  会返回 400 拒绝），景在每条真实用户消息（含排队追加消息）紧前方持久化配对一条
  `latest_reminder`（`YYYY-MM-DD,星期X,,App,中文`），字符串在该轮创建时固定以稳定前缀缓存；
  发送给不支持该角色的模型或 Kimi 时自动过滤，且若服务端返回提及 `latest_reminder` 的
  HTTP 400，会在本回合自动剥离该角色立即重试一次（不消耗正常重试次数）。
- 账号 token 只允许发往官方 `https://*.deepseek.com`（或回环 `127.0.0.1`/`localhost`）；
  若自定义 `JING_ENDPOINT` 指向第三方代理且持有账号 token，会在本地拒绝请求并提示改用
  “仅 API Key”认证方式或该网关专用 key，防止凭据外泄。
- 模型与搜索请求使用真实客户端标识 `User-Agent: libliui-jing/0.4 (Linux; Wayland)`。
- 安装首次启动生成稳定的匿名 `user_id`（`jing-` 加 32 位十六进制，持久化于
  `app_settings.anonymous_user_id`，同一安装所有会话共用）作为 DeepSeek 请求顶层
  `user_id` 发送（仅字母数字与连字符，不含路径等隐私；Kimi 请求不发送）。

可观测性与用量统计（`DS-B7`）：景在每次模型尝试（成功、重试、失败）中记录官方响应头
`x-ds-request-id`（后备 `request-id`、`x-request-id`、`x-deepseek-request-id`）与
`x-ds-trace-id`。重试提示与最终错误详情都会附上 `request_id` 和 `trace_id`；`usage` 事件
JSON 同步携带这两个 ID 以及本回合累计尝试次数与失败尝试次数。GUI 回合结束生成的“回合统计”
条目按 DSH 互斥口径显示未命中净输入 token、缓存命中 token 与命中率（分母取 `未命中 + 命中`）、输出 token、失败尝试次数（如有）
以及最后一次 `request_id`，报障时可直接复制整条统计提供给官方定位。

动态模型目录与能力驱动（`DS-B1`）：景在启动及缓存到期（默认 10 分钟）时于后台线程自动拉取
`GET /models`（由当前 DeepSeek endpoint 推导 `/models` 路径，也可用环境变量
`JING_MODELS_ENDPOINT` 覆盖；鉴权复用当前账号 token 或 API key，超时 5 秒不阻塞界面与首发）。
拉取到的模型列表按凭据哈希分桶缓存在内存与状态目录 `model_catalog_cache.json`（0600 权限，
不含任何凭据明文）；拉取失败或返回空列表时保留上一份缓存，无缓存时使用内置
`deepseek-flash`/`deepseek-v4-pro` 兜底并始终附带内置 Kimi 模型。模型菜单根据目录动态渲染，
支持视觉输入的模型左侧显示图片 `image` 图标、纯文本模型显示对话气泡图标；模型与权限、会话右键菜单均统一使用 `ui::Menu` 组件绘制（`measure_menu` 计算尺寸、`place_floating` 在屏幕边缘内定位与自动翻转，当前选中项用 `MenuItemFlag::checked` 在右侧画主题色 `check` 对勾，模型与思考强度两组之间用 `separator` 分隔，已归档会话的“删除”以 `separator` 分组并带 `danger` 红字和 `trash` 图标）。三类菜单均支持完整键盘导航：Up/Down 在可选菜单项间循环（自动跳过 `separator` 与禁用项）、Home/End 跳到首/末项、Enter/Space 选中执行、Escape 关闭（键盘导航期间高亮显示焦点环，鼠标移动自动切回悬停高亮）；菜单打开期间其它按键不会误输入底层输入框。目录提供的 `context_window` 会实时驱动上下文窗口
估算与压缩阈值。菜单“模型”命令、`jing.model_option.<id>` 节点和 RPC `settings.set` 均不再
写死模型枚举，允许切换目录内模型或显式输入合法的自定义模型 id（字母数字及 `_ - . / :`，
≤128 字节）。当配置 `fallback_models` 切换到备用模型（含切到 Kimi 模型）时，景会同步按目标
模型供应商切换请求端点与凭据并重建消息副本过滤不兼容角色。

原生视觉与图片预算（`DS-C1`）：图片输入默认按模型目录 `input_modalities` 自动开启（`auto`），
无需再手动设环境变量。`deepseek-flash` 支持原生看图（含工具 `desktop_observe` 截屏结果图片
直接作为 `tool` 消息图片输入模型），纯文本模型（如 `deepseek-v4-pro`）或显式设置
`JING_MODEL_IMAGE=0` 时自动把图片转成含 `artifact_id`、尺寸和类型的文本占位而不报错；
`JING_MODEL_IMAGE=1` 可强制开启。超大图片在发送前按像素边长预算（默认 `1302`，环境变量
`JING_MODEL_IMAGE_MAX_SIDE` 可调）等比缩放为确定性 JPEG（小图原样直传），`detail` 默认为
`high`（`JING_MODEL_IMAGE_DETAIL` 支持 `low/high/auto`）。为保持多轮前缀缓存稳定，未超预算
的历史图片编码字节逐字节不变；图片总数超过 20 张高水位时按 10 张量子步长把最旧一批统一替换
为占位（含 `artifact_id`，可用 `artifact_read` 查看或重发），字节总预算默认 20 MiB。若历史
图片 artifact 已被本地清理，会自动降级为文本占位而不会卡死后续对话。另注意官方线上限制：
`deepseek-v4-pro` 不支持 `title.enabled` 原生标题与 `latest_reminder`，景对这两类扩展均按
模型能力自动只发给支持的 `deepseek-flash` 系模型，并在服务端返回相关 400 时自动剥离重试。

Files API 图片复用（`DS-C2`）：默认情况下（`JING_IMAGE_FILE_MODE=inline` 可强制纯内联），景在模型
支持视觉时优先把待发送的图片通过 DeepSeek Files API（`POST /files`）上传为 `file_id` 并在对话中引用，
减少多轮重复传输 base64 的请求体积。上传表单中 `purpose` 严格放在 `file` 之前，默认设置 7 天有效期并
在到期前 1 小时自动刷新重传。本地缓存索引保存在状态目录 `deepseek_files_index.json`（0600 权限，不含
凭据明文），按服务端地址、凭据哈希和文件内容哈希隔离，不同账号或网关不会串用 `file_id`。并发上传同一
图片会自动合并；若上传失败、限流或超时，整份模型请求的图片统一回退为内联 base64（不混用），连续超时
还会触发指数退避跳过上传；若模型返回 `file_id` 不存在或过期，会自动清理对应本地缓存并重传重试一次。
遇到存储配额满时，只清理景自己记录并上传过的最旧一批 `jing-` 前缀文件来腾名额，绝不删除用户其它来源
的文件。

官方文档解析问答（`DS-C3`）：支持 PDF、Word（DOC/DOCX）、PowerPoint（PPT/PPTX）、Excel（XLSX/XLS）、
电子书（EPUB/MOBI）以及 TXT/Markdown/CSV/JSON/常见代码文件。两种使用方式：
- **对话直接带文件（RPC）**：`prompt` 命令传 `"file_path": "/路径/文件.pdf"` 及可选 `"file_purpose"`
  （默认 `"auto"`），上传解析完成后文档引用会直接随本轮问题一起发给模型；
- **模型自主工具（GUI 与 RPC 均可）**：直接告诉景本地文件路径（例如“帮我分析 ~/report.pdf 里的营收图表”），
  模型会调用内置 `document_parse` 工具完成上传解析并在本回合下一步拿到文档内容作答。
解析方式 `auto` 默认对 PDF/Office 选 `text_recognition`（只解析文字、更省 token，适合合同论文），对纯文本/
表格/电子书选 `user_data`（服务端免费转 Markdown）；需要理解财报图表、PPT 配图或说明书示意图时指定
`rich_layout_recognition`（文字与文档内图一起给模型看）。文档解析上传超时预算为 300 秒；若上传或解析
期间网络超时/断连，景**不会盲目重新上传重复计费**，而是先查询 `GET /files` 按文件名、字节数和上传时间
核对服务端是否已完成保存，找到则直接认领复用。原始文档字节会同时归档保存在景本地 artifact 中（官方
远端原始文件不可下载），多轮对话会自动携带文档引用（单请求最多内联 16 个文档引用）。

免费服务端联网问答模式（`DS-C4`）：在“设置 → 账号 → 联网问答模式”点击开启（或 RPC `settings.set` 传
`"web_chat_mode": true`，持久化于 `app_settings.web_chat_mode`），即可启用与 DeepSeek 网页版相同的
服务端联网搜索、深度思考搜索和链接阅读（仅支持 `deepseek-flash` 模型，搜索/抓取本身不收次费，只计模型
token 用量）。该模式是独立的 Chatbot 问答通道，开启后模型请求只携带 `deepseek_web_search` 和
`deepseek_read_url` 两个服务端工具（官方规定不与本地工具或 `title` 混用）；对话过程会实时显示
“正在联网搜索 / 正在读取网页”进度，回答下方自动附上可点击的参考来源链接，多轮对话会自动回传
`server_tool_calls`（含加密网页签名）保持上下文连续。关闭开关后自动恢复带本地工具的 Agent 模式。
云端 OCR API 经评估暂不单独提供（桌面截屏继续用本地免费 Tesseract，文档文字与图表理解已由上述官方
文档解析覆盖），取舍理由与接口备查规范见 `history/JING-DEEPSEEK-TODO.md` `DS-C4`。

发送按钮左侧还有权限按钮，按当前会话保存：

- `可查看`：文件和会话只读；`fs_open` 只接受读模式，写文件、修改工具和
  `fs_edit` 都被拒绝；shell 方面，当内核 Landlock ABI ≥ 3 可用且沙箱开启（默认开启）时，
  shell 命令**直接在只读 Landlock 内核沙箱里免审批执行**——内核强制拒绝任何普通文件
  写入、创建/删除目录、截断与重命名（仅 `/dev/null`、`/dev/zero` 可写），不再依赖 bash 字符串
  分类器证明安全；非交互 PTY/stdin 场景或内核不支持/显式设 `JING_LANDLOCK_SANDBOX=0` 时回退为
  只放行只读白名单命令、其余拒绝；
- `工作区内修改`：工作区默认为 `$HOME/jing`（尚未存在时启动时创建，
  `JING_WORKSPACE` 可覆盖）；`fs_open` 读操作直接
  放行，工作区内文件写入直接放行，工作区外写入仍弹审批；shell 命令仍由
  用户确认（任意 shell 命令无法在无沙箱环境中保证不越过工作区），但保守的
  只读检查命令白名单**免审批**：`Agent::shell_command_read_only()` 只接受
  对任何参数形式都只读的白名单程序：`ls`/`stat`/`file`/`pwd`/`id`/`uname`/
  `df`/`du`/`free`/`wc`/`head`/`tail`/`cat`/`nl`/`basename`/`dirname`/
  `realpath`/`readlink`/`grep`/`rg`/`strings`/`od`/`hexdump`/`md5sum`/
  `sha256sum` 等校验和/`cmp`/`diff`/`cut`/`tr`/`seq`/`ps`/`lsof`/`which`/
  `whereis`/`type`，带写/执行模式的参数在分类器里被拒绝：`sort`（`-o`、
  `-oFILE`、`--output*`、`--compress-program`）、`find`（`-delete`/
  `-exec*`/`-ok*`/`-fprint*`）、`git`（只读子命令 `status`/`log`/`show`/
  `diff`/`rev-parse`/`ls-files`/`describe`/`blame`/`cat-file`/`shortlog`/
  `name-rev`，以及仅列表形式的 `branch`/`tag`/`remote -v`；拒绝 `-c`/
  `-p`/`--paginate`/`--output*`/`--ext-diff`/`--textconv`，`branch`/`tag`
  的删除、改名、设上游等改写短/长选项）、`file`（`-C`/`--compile`）、
  `date`（`-s`/`--set`）、`hostname`（任何位置参数与 `-F`/`--file`）、`rg`
  （`--pre`/`--hostname-bin`）、`ss`（`-K`/`--kill`）、`journalctl`
  （`--vacuum*`/`--rotate`/`--flush`/`--sync`/`--setup-keys` 等维护参数）。
  `sed`/`uniq`/`xxd`/`tree` 已移出白名单：`sed` 的 `e`/`w` 命令能执行任意
  命令或写文件，`uniq in out`/`xxd in out`/`tree -o out` 的“只读”外表下
  都能写文件。允许 `|`、`&&`、`||`、`;` 串联；任何重定向（`>`/`<`）、命令
  替换（`$(...)`/反引号）、后台 `&`、子 shell `( )`/`{ }`、带路径的程序名
  与 `awk`/`echo`/`printf`/`curl` 等都不在白名单内，仍走审批；
  `AgentSettings.readonly_shell_auto_approve`（默认 true）可整体关闭该免
  审批；`jing.agent` 覆盖分类器与免审批行为（含上述反例）。当 Landlock 沙箱可用且开启时，
  上述白名单免审批命令还会被放进**只读 Landlock 沙箱**执行（白名单仅作额外收窄，不再是唯一
  安全边界，即便分类器误判也无法写盘）；非白名单命令仍弹审批，批准后按原执行器执行（保留写
  `/tmp` 等临时目录、交互 stdin、后台 job 与信号控制）。**沙箱边界说明**：Landlock 只强制限制
  文件系统写入类操作，不限制文件读取、网络连接或 `chmod`/`chown` 等元数据修改，不等同于数据
  保密隔离；环境变量 `JING_LANDLOCK_SANDBOX=0` 可关闭沙箱回退到纯分类器策略；
- `完全权限`：文件读写与 shell 命令都不再弹审批。

权限设置写入 `session_settings.permission_mode`，切换会话时恢复。
工作区路径保存在 `app_settings.workspace_root`，默认备份范围
`app_settings.backup_source` 初始化为同一路径；启动时会切换进程工作目录到
工作区。设置面板可以直接切换工作区（同时更新被显式设为同一路径的备份范围）
和选择 Git 备份目录；自动 Git 备份、btrfs 快照管理与恢复页已接入；“主机”
页签列出本机与已配置远端主机：本机窗口始终走本机会话；“允许远程连接”
开关（`app_settings.remote_connections_enabled`，默认关）是远程通道的总
开关，关闭时 `--remote-session`、`--unix-host`/ssh 隧道与 RPC
`host.select` 都拒绝建立远程连接。开关打开后，用“新建远程连接”填目标 IP
（或 `user@host`），景用 `ssh -o BatchMode=yes -o ConnectTimeout=4` 探测
远端 hostname/`$XDG_RUNTIME_DIR`/uid 并写入 `app_settings.remote_hosts`
（名字 = 远端 hostname，ssh = `user@ip`）；点击列表主机启动独立客户端窗口
（`--remote-session NAME`，ssh 目标取该条目 `ssh` 字段，空则用名字本身）
连到该主机上的景会话服务（见“远程会话（server/client）”），标题栏为
`景 · NAME · 实现愿望的窗口`。该主机窗口已打开时再次点击会在状态栏提示
已在运行。

外部 Agent 控制：

```sh
./build-jing/libliui_jing --agency /run/user/1000/jing.sock
```

`--agency` 会提供 `wish.submit`、`wish.cancel`、`approval.allow`、`approval.deny`、
`session.new`、`session.list`、`session.open`、`session.fork`、
`session.fork_from`、`session.export`
命令和 `jing.wish` 的
`focus` / `set_text` / `set_text_selection` action；`jing.tab.chat` 与
`jing.tab.trajectory` 也暴露 `invoke` action；`set_text_selection` 的字节偏移
吸附到 UTF-8 字素边界。World 的 `input.inject` 已接入
景窗口：指针（含按压/释放/滚轮和中键）、键盘（数字 keysym 或 `key` 名称）、
触摸、文本与 IME 事件经
`libliui::core::Window::inject_*` 走与真实输入相同的窗口回调；`--atspi`
可为同一 World 注册 AT-SPI 投影。`jing.chat` 与 `jing.log` 是 `scroll_pane`
节点，暴露 `scroll` action（`type` 0 上、1 下、4 翻页上、5 翻页下），
`numeric` 给出当前滚动偏移与最大范围；滚轮注入与语义滚动都会更新它。
`wish.cancel` 中断当前回合但不关闭 Agent；未消费的排队消息会退回输入框。
`jing.search` 暴露搜索框的 `focus` / `set_text` action、当前查询值和搜索结果
数量描述，搜索输入与结果点击仍走同一界面状态。

World 还暴露界面上的可操作控件，节点 ID 与布局同步：

- 这些动态节点的增删通过 World 节点事件反映，AT-SPI 投影使用同一份节点、
  动作和状态；`jing.atspi` 用真实 AT-SPI 客户端验证设置面板及页签动作。

通过 `libliui-unixd` 执行系统能力：

```sh
./build-jing/libliui_unixd --socket /tmp/jing-unix.sock &
./build-jing/libliui_jing --unix-socket /tmp/jing-unix.sock
```

远程客户端通过 SSH 登录系统账号（sshd/PAM），再把远端 UDS 转发到本机路径，
然后让景使用该本地路径；服务端不保存密码、不开放明文 TCP。`--unix-host NAME`
选择命名主机（见下），`--unix-socket PATH` 仍可直接给 ad-hoc 路径。
本地可用临时 sshd 做可复现验证：

```sh
tests/integration/ssh_unixd.sh build
tests/integration/ssh_unixd_password.sh build
```

也支持 `DEEPSEEK_API_KEY` 作为 API key 的后备来源。模型认为需要执行命令时，
窗口会显示待批准命令；只有点击“允许执行”后才会调用 `libliui_unix`。

调试和冒烟参数：

```sh
./build-jing/libliui_jing --wish '查看当前目录' --quit-after-ms 5000
```

`--wish` 会在窗口启动后自动提交一个愿望；`--quit-after-ms` 用于限定运行时间。
`--model NAME` 与 `--endpoint URL` 可覆盖环境变量。
`--fullscreen` 以全屏方式启动，用于验证布局随窗口缩放。

景的 Agent 默认**没有固定的每回合工具步数上限**，与 DSH `agent-loop`
“无内置 turn budget”的行为一致；回合在模型不再请求工具或用户停止时结束。
需要受控上限时设置 `JING_MAX_STEPS=N` 或传 `--max-steps N`（0 表示不限，
命令行优先于环境变量）。

`--mode rpc`（别名 `--rpc`）运行无 Wayland 的 JSONL 会话接口：它复用同一套
Agent、SessionStore、DeepSeek 账号；未配置远端时用本地 shell，配置了
`remote_host_default`（或 `--unix-socket`/`--unix-host`）时与 GUI 一样把
shell/`fs_*` 接到 unixd，只把 Agent 事件/命令改为 stdin/stdout JSONL：

```text
{"id":1,"type":"prompt","text":"..."}
{"id":2,"type":"approval","allow":true}
{"id":3,"type":"question","skipped":false,"selected":"选项甲"}
{"id":4,"type":"get_state"}
{"id":4,"type":"session.new"} / session.open / session.fork /
session.fork_from / session.list
{"id":5,"type":"session.export"}
{"id":6,"type":"abort"}
{"id":7,"type":"shutdown"}
{"id":10,"type":"compact"}
{"id":8,"type":"settings.set","permission_mode":"full_access"}
{"id":9,"type":"settings.set","model":"deepseek-flash","reasoning_effort":"high"}
```

原生图片输入（B-790）使用同一个 `prompt`：添加 `image_path`（PNG/JPEG/
WebP，最多 16 MiB）或 `image_artifact_id`（二选一、当前每次一张）。文件先
进入 artifact 并与用户 Entry 关联，成功响应返回 `image_artifact_id`，之后可
直接复用。默认按模型能力自动决定是否发送图片（`image_input_mode="auto"`，支持视觉的
模型走 `image_url` 或 Files API `file_id`，纯文本模型或 `JING_MODEL_IMAGE=0`
自动转为含 `artifact_id` 的文本占位；`JING_MODEL_IMAGE=1` 可强制开启）；
artifact 读取失败或格式不支持时自动降级为文本占位，不会静默丢图。raw BGRA8 请先通过桌面观察编码为 PNG/JPEG。
纯文本 prompt 的字符串 `content` 不变。详见 [`MULTIMODAL.md`](MULTIMODAL.md)。

事件输出为 `{"type":"event","event":"assistant_message","title":"景",
"text":"..."}`，审批请求是 `{"type":"approval_request","command":"..."}`，
询问请求是 `{"type":"question_request","question":{"header":...,"question":...,
"options":[{"label":...,"description":...}],"allow_free_text":false}}`
（客户端用 `{"type":"question","skipped":bool,"selected":"...",
"text":"..."}` 回答，`skipped:true` 表示跳过；`allow_free_text:true` 时
可只填 `text`，旧客户端仍可只发 `selected`）；RPC
（含 `--headless` 服务端）和远程会话客户端都支持 `ask_user_question`。
命令响应使用 `type=response`、`id`、`ok`、`data`/`error`（协议版本
`libliui-jing-rpc/2`，`hello` 强校验 `protocol`）。
**M4 起 RPC 执行改为按 `session_id` 固定槽位真并行路由**（`SessionRuntimeManager`，
独立于 UI/视图订阅）：每个会话拥有固定 `SessionRuntime` 槽位（不可变 `session_id`、独占
`Agent`、独占 `SessionInbox` 收件箱、常驻循环线程与独立设置副本），切视图绝不搬迁或改绑
执行体。默认最大活跃并行回合槽位数 8（`JING_MAX_PARALLEL_SESSIONS`，1~32），超出进各会话
有界收件箱 FIFO 排队并如实返回位置（per-client 排队上限 8、单会话队列上限 32，满则明确报
「该客户端排队已满」/「排队已满」）；空闲超过 30 分钟（`JING_SESSION_IDLE_TTL_MS`）且无 pending 回合、
无 compact、无未收尾后台 job 的槽位自动落盘快照并释放内存，后续消息到达时从存储透明恢复。
`prompt` 支持显式 `session_id` 指定目标会话（跨会话投递直接并行返回 `ok:true` 与 `session_id`，
无需先切换当前视图）；显式 `intent` 支持 `steer`（人插话，下一模型步骤注入）与 `next_turn`
（排队等下一回合），不传 `intent` 时仅 owner 在本人运行的同会话回合中默认 `steer`，其余默认
`next_turn`；支持 `client_msg_id` 服务端幂等（LRU+TTL 去重，重发返回首次回执并带 `deduplicated:true`）。
非 owner 在他人锁运行中的同会话非 steer 消息会入该会话收件箱排队并收到 `ok:false` 的
「xx 正在工作中（会话已锁定），已排队（第 N 位）」回执与对应 error 事件，不会丢失。
`get_state`、`abort`、`compact`、`settings.set` 均支持可选 `session_id`（不传默认取当前视图会话），
`get_state` 的 `busy`/`queued` 按目标会话槽位如实报告。`abort` 中断目标会话当前回合、取消该会话
挂起审批/提问并返回未消费的排队消息列表（含未消费 steer），取消后可继续提交新 `prompt`。
`compact` 在目标会话槽位内异步串行执行，完成后返回 `compacted:true`，该会话回合进行中或仍有
排队消息时拒绝并返回 busy 错误；成功时压缩事件照常广播并持久化该会话历史。
`settings.set` 是服务端设置的写入口：至少带 `permission_mode`
（`read_only`/`workspace_write`/`full_access`）、`model`、`reasoning_effort` 之一，目标会话运行中拒绝；
成功后持久化目标会话 `session_settings`、刷新槽位设置并广播 `state`，响应回带生效后的三项。
远端会话窗口（含本机守护进程客户端）切换权限或模型时用
`RemoteSessionLink::send_async` 发 `settings.set`（带请求 id，响应经事件
回调回主循环），收到成功 response 或 `state` 回显后才更新本地 agent 与
mirror store；服务端拒绝/连接断开时在状态栏提示，不再发出去就不管。因此
GUI 上选的“完全权限”就是服务端实际使用的权限（此前只写进 mirror DB，服务端
仍是 `workspace_write`，于是仍然不断弹审批）。

新客户端接入时（`RpcClientEvent.connected`）服务端会把当前挂起的
`approval_request` / `question_request` 重放给它；`get_state` 增加
`approval_pending`、`approval_command`、`question_pending` 字段。持锁期间
普通客户端仍不能写，但**待处理的审批/询问**允许任意同 uid 客户端回答
（否则中途接入的窗口看到 modal 也点不动）；`answers_pending` 只覆盖这两类
请求，其它写命令仍按原规则拒绝。
`session.export` 返回 JSONL/HTML 路径。RPC 模式与窗口模式使用同一套
`--unix-socket` 远端接线（见上文），不启动窗口或 Agency server。
`session.open` 使用独立的 `session_id` 字段（避免与 RPC 请求 `id` 冲突），只切换
共享视图指针并广播会话快照与视图状态，不要求其它正在运行的会话停止、也不搬迁它们的 Agent；
`session.new` 只创建新会话（非 owner 在他人持有当前视图锁时不允许用 `session.new` 改写他人视图锁上下文，
跨会话并行直接发带显式 `session_id` 的 `prompt`）。后台守护进程（`--headless`）在最后客户端
断开或发送 `shutdown` 离开时保持后台会话回合与定时器继续运行。`session.fork_from` 使用 `entry_seq` 字段。

界面检查可以用窗口自身的公开捕获接口输出 PPM：

```sh
./build-jing/libliui_jing --screenshot /tmp/jing-ui.ppm --quit-after-ms 8000
```

## 10. 会话运行时、调度策略与实时控制

### 10.1 模型流、上下文压缩与多会话执行槽位

- 每个回合结束时（本回合收到过 usage 事件）在主聊天流末尾追加一条
  `Entry::Kind::meta` 的“回合统计”说明行（caption、text_dim、缩进 12px，
  无标题头/折叠/复制页脚）：`耗时 12.3s（模型 10.1s） · 模型 <name> ·
  未命中输入 4.1K · 缓存命中 8.2K (66.7%) · 输出 1.2K tokens · N 次请求`；未命中/
  缓存命中/输出是本回合所有模型请求的累计且**未命中与缓存命中互斥不重复**（未命中优先取 `prompt_cache_miss_tokens` 累计，缺失时回退 `prompt_tokens - 缓存命中`），缓存命中比例=命中/(未命中+命中) 保留 1 位小数，
  仅在收到缓存字段时显示，单次请求时不显示请求数；agent 的 usage 事件附带
  单次请求 `elapsed_ms` 与归一化 `cached_prompt_tokens`
  （`prompt_tokens_details.cached_tokens` 或 DeepSeek 的
  `prompt_cache_hit_tokens`）；
- 模型请求使用 SSE 流式响应；`delta.reasoning_content`、`delta.content`
  与 `delta.tool_calls` 在 Agent 中累积成最终响应，同时把推理/回答增量送入
  界面，工具调用参数增量也会发送 `tool_call_delta` 事件；主对话区把推理、
  工具步骤和正在生成的回答作为临时尾部条目直接流式显示，不占用单独的
  实时面板，随会话视图自然滚动（用户手动上滚后停止自动跟随）。流式思考
  条目显示为 accent 色 `✳ 正在思考 · <步骤标签>` 标题 + QUOTE 样式（左侧
  竖条、暗色正文）的独立块，超过 64 KB/800 行时头尾折叠并注明“完整内容
  会写入回合记录”；流式回答标题为 `景  正在回答…`（accent 小字），正文按
  Markdown 渲染，与最终消息形状相区分。工具完成后
  仍继续累积，最终回答前把本轮推理、工具调用与结果写入聊天记录的 `process`
  条目（标题如“思考过程 · 查看进程”），临时条目由正式条目替换，重开会话
  仍可查看；窗口默认把思考过程折叠成一条摘要行（点击展开），展开后的完整
  文本过长时再做头尾预告（见下文）。
- 运行中仍可继续在输入框提交指令；主按钮变为“停止”（鼠标点击或 `jing.send` invoke 停止回合），键盘 Enter 追加消息排队到当前模型
  步骤或工具执行结束后，作为下一条用户消息进入同一轮 Agent 循环；排队消息
  在被 Agent 消费时才写入聊天历史；若当前回合被中断，未消费的排队消息退回
  输入框，不会留下重复的用户条目。
- 上下文达到 `context_window_tokens`（默认 1,048,576）的 65%（
  `context_compaction_threshold_percent`，可用
  `JING_COMPACTION_THRESHOLD_PERCENT` 在 5–95 间调整；来自
  `usage.prompt_tokens`，该值随会话保存在
  `session_settings.prompt_tokens`，恢复/分支会话后首轮即可预检），或超过
  有效字节预算、即将裁掉较早消息时，Agent 会把较早历史交给模型生成摘要，
  以前的摘要、近期消息和摘要后的上下文继续进入下一次请求；原始会话事件
  仍保留在 SQLite 中，可用 `session_search` 回查。
  `context_byte_budget`（可用 `JING_CONTEXT_BYTE_BUDGET` 设置）默认 0
  表示从 `context_window_tokens` 自动推导（触发比例 × 按 usage 校准的有效
  字节/token；初始 3.0，按 0.35 指数平滑更新并钳制在 1.5..12；有效字节
  不计 `reasoning_content`，因 DeepSeek 服务端不为它计 prompt_tokens），
  并扣除 system prompt 与裁剪后的工具 schema 实际字节；显式非 0 值时按
  该字节数限制历史。压缩目标默认压到窗口的 25%
  （`context_compaction_target_percent`，可用 `JING_COMPACTION_TARGET_PERCENT`
  在 1–90 间调整且须小于触发比例；`JING_COMPACTION_ENABLED=0` 可关自动
  摘要压缩、`JING_COMPACTION_KEEP_RECENT_BYTES` 可额外封顶保留字节数），
  超限硬裁剪一次落到 75% 低水位；摘要分段和保留前缀等细节见下文。
  压缩完成会在右侧系统栏记录“上下文 · 压缩”，底部用量在下一轮响应后下降。
- 手动压缩：输入框发送 `/compact` 可立即请求压缩当前会话（命令会清空输入框；
  回合进行中会提示“当前回合运行中，完成后再压缩上下文”，不排队）；成功/
  失败都在系统栏与状态栏可见。手动入口不受 `compaction_enabled` 自动开关
  限制；RPC/远端会话使用 `{"type":"compact"}`，同样只在空闲时执行，返回
  `{"compacted":true}` 或错误文本。
- 模型请求失败自动重试：HTTP 408/409/425/429/5xx 与传输失败（超时、连接
  重置等）按指数退避重试 `model_retry_limit`（默认 2）次，起始
  `model_retry_backoff_ms`（默认 800ms，每次翻倍）；每次重试发出
  `model_retry` 事件并在右侧系统栏记录“模型 · 重试”，取消当前回合会中断
  等待；HTTP 400/401/403 等确定性错误不重试。
- HTTP 400 上下文超长压缩重试：错误文本含 `context_length_exceeded`、
  `context length`/`context_length`、`maximum context`、`too many tokens`、
  `reduce the length of the messages`、`prompt is too long`、`input length`
  时（`model_error_context_overflow()`），若 `compaction_enabled`，先
  `compact_context()` 压缩历史（成功则重建请求消息，带【较早对话摘要】），
  压不动则把历史字节预算减半再 `context_history()` 截断最旧消息，然后重试
  同一步骤，最多 `context_overflow_retry_limit`（默认 2）次；每次发出
  `model_retry` 事件（“模型上下文超长（context_length_exceeded），已压缩
  历史/缩小历史窗口并重试（第 N/M 次）”）。上下文重试不消耗普通重试的
  `model_retry_limit` 计数；`compaction_enabled=false` 或重试用尽时按普通
  错误处理。普通 HTTP 400（与上下文无关）不重试；
- 会话并行与固定执行槽位（M4 起废除 detach/reattach 搬迁）：每个本地会话在 GUI 中拥有**唯一常驻固定执行槽位**
  （`background_turns_` 槽位池中的 `BackgroundTurn`，固定 `session_id`、终身唯一 `shared_ptr<Agent>` 实例、
  专属 `SessionTag` 与 `std::thread` 成员，`tag->id` 恒等于该会话 `session_id` 绝不改绑）；
  `App::agent`、`agent_tag`、`worker_state_`、`busy_` 只是当前视图所订阅槽位的视图别名/投影。
  `detach_current_turn()` 与 `reattach_background_turn()` 已**物理删除**；当前回合进行中切到另一会话
  或新建会话（`open_conversation()` / `new_chat()`）只切存储视图指针并调 `bind_view_to_session()` 绑定目标
  会话槽位（若目标槽位正在运行则直接绑定其固定 Agent、worker state 与已累积流式缓冲，绝不调用
  `set_history` 覆盖运行中上下文；若空闲才从存储初始化），**立即返回，绝不 join 等待其它会话回合**。
  后台事件统一经 `enqueue_agent_for(session_id, event)` 投递主循环 `sd_event` 窄门，在 `drain_events()` 中
  按 `queued.session_id` 分流：等于当前视图会话才走前台分支更新 `live_assistant_` 与对话流；非当前
  会话走 `handle_background_event()` 只更新对应槽位 activity/live_text 缓存、用显式 sid `SessionStore::append_to`
  写入该会话自己的日志并刷新左栏徽标，**绝不写当前窗口 `live_assistant_`，也绝不往当前视图对话流注入后台完成 meta 条目**。
  回合 worker 线程内按固定 `turn_sid` 完成历史落盘后（`state->finished=true`），由 `drain_events()` 尾部统一
  非阻塞回收：当前视图槽位走前台收尾 `finish_foreground_turn_after_join()`，非当前视图槽位走
  `finish_background_turn()`（只回收线程句柄、在该会话自己的日志记“后台 · 完成”、无人值守时桌面通知，槽位本身保留复用）。
  审批/提问（M2 契约保留）：每个请求有独立 `request_id` 状态槽位与 TTL（默认 120000ms，`JING_MODAL_TTL_MS` 可配），
  只由对应请求的决议、shutdown/stop 或超时唤醒。当前视图会话发起的审批正常弹卡；切到其它会话后，已挂起的审批
  保留在 `approval_queue_` 中等待（不秒拒），左栏对应会话显示「待审批(n)」徽标，切回该会话弹出其审批卡可批准；
  切到后台后才新触发的审批/询问按后台策略直接拒绝/跳过（不弹无主的模态框）。
  左栏与 World 徽标实时显示三态：侧栏行 detail 含「运行中 / 待审批(n) / 空闲」，World 会话节点 `jing.session.<id>`
  的 description 同样含「运行中」「待审批(n)」或「空闲」，且仅对非当前视图的后台运行会话附加「后台运行」标记。
  非当前视图仍有回合在后台运行时，聊天区底部显示后台任务条（最多 3 行）：
  `conversation_viewport_rect()` 预留 `background_tasks_strip_height()` 高度，每行采用 elevated 圆角卡片（高 30、步距 34），
  左侧旋转 `Spinner` 与当前活动摘要（由槽位 activity 实时更新），点击行（`open_conversation()`）或 World 节点
  `jing.background.<session_id>`（invoke）立即切到该会话并订阅其正在运行的槽位（出现停止按钮、后续流式 delta 正常追加显示）。
  验证：`jing.parallel`（A 慢 4s 回合中切新会话 B，B 快速完成而 A 继续后台运行，点后台条切回 A 订阅运行中槽位，
  A 前台完成且无“后台 · 完成”条目，追问携带完整历史）、`jing.background_modal`（A 挂起审批切到 B 保留入队并显示待审批徽标，
  B 自己的审批卡独立显示批准互不串扰，切回 A 弹出 A 的卡可继续批准）、`jing.m4_gui_parallel`
  （`tests/jing/test_jing_m4_gui_parallel.py`：A 跑 5s 慢流式模型时切新会话 B 立即返回（<1s），B 秒回后做 100 次
  A↔B 视图切换并停在 B，A 约 5s 在后台完整完成；期间与完成后 B 的 `session.read.live_assistant_preview` 与 B 的
  `events` 均 0 次出现 A 的回复标记，左栏 description 精确由「运行中」转为「空闲」，schema 保持 5）。
- 模型 fallback：`AgentSettings.fallback_models`（`JING_FALLBACK_MODELS`
  逗号分隔，去空去重）列出备用模型。一步的模型请求先在当前活跃模型上做
  上下文压缩重试与指数退避重试；仍失败且错误不是“已取消”时，按顺序切换
  到下一个候选模型（候选顺序 = 当前活跃模型 → `settings.model` → 备用
  列表，去重），每次切换发 `model_retry` 事件（“模型 X 请求失败，切换到
  备用模型 Y：…”）；切换成功后该备用模型在本回合剩余步骤中保持活跃，下一
  回合从 `settings.model` 重新开始；`usage` 事件带 `model` 字段说明本步实际
  使用的模型。全部候选都失败时以最后一个错误结束回合；`已取消` 不触发
  切换；`JING_MODEL_RETRY_LIMIT`（0..10）与 `JING_MODEL_RETRY_BACKOFF_MS`
  （0..60000）可调整普通重试参数，`jing.fallback` 用假服务验证 503 主模型
  切到 `backup-model` 并记录切换过程；
- 每轮预算（`AgentSettings`，0 为不限，默认都不限制）：
  `max_tool_calls_per_turn`（`JING_MAX_TOOL_CALLS`）统计本回合已执行的
  工具调用数，超过即报“已达到每轮工具调用预算（N 次…）”并结束回合；
  `turn_time_budget_ms`（`JING_TURN_BUDGET_MS`）在每一步开始前检查墙钟
  耗时，超过即报“已达到每轮时间预算（… ms，已用 … ms）”并结束回合；
  `turn_token_budget`（`JING_TURN_TOKEN_BUDGET`）从每个响应的
  `usage.total_tokens`（缺失时用 prompt+completion）累加，下一步开始前超过
  即报“已达到每轮 token 预算（…，本回合已用 …）”；`usage` 事件额外带
  `turn_tokens`。`max_steps` 继续默认 0（无固定步数），达到显式上限时报
  “已达到最大工具调用步数（N 步）；可用 JING_MAX_STEPS 或 --max-steps
  调整”；
- 相邻只读工具确定性并发（`AgentSettings.readonly_tool_concurrency`，默认 `3`，
  设为 `0` 或 `1` 关闭并发）：当模型在同一响应里连续返回多个白名单只读工具调用
  （`session_search`/`session_read`/`session_compare`/`artifact_read`/`memory_search`/
  `todo_read`/`get_goal`/`list_timers`/`shell_jobs`/`operation_search`）时，最多按
  该并发度同时执行；**写回 `history_` 的 `tool` 消息顺序与发出的 `tool_result`
  事件顺序始终严格等于模型返回的 `tool_calls` 原始顺序**（结果收齐后按 index 落历史，
  不受线程完成先后影响，保证前缀缓存与重放确定性）。任何写操作、`shell`、文件句柄
  操作、目标/待办/记忆写入与需要审批的工具严格串行执行，`before_tool` 钩子与审批
  交互只在主线程按序触发，任何时刻最多只有一个挂起审批，且绝不与只读并发批重叠。
- 模型请求生命周期组件（`ModelRunner`，`examples/jing/model_runner.hpp/.cpp`）：候选模型列表、
  重试退避（遵循 `Retry-After`、指数封顶加 0.9~1.1 抖动、`EMPTY_RESPONSE` 空响应重试）与单次
  流式结果汇总（正文、推理、原生 `title`、`usage`、`request_id`/`trace_id`、每次尝试诊断快照且
  剔除认证 token）集中在独立 `ModelRunner` 组件执行；`Agent` 仅通过回调同步 `turn_attempts`、
  重试提示事件与原地自愈（上下文压缩、`file_id` 刷新、`title`/`latest_reminder` 剥离），
  因此模型重试与 fallback 逻辑无需启动整个 `Agent` 即可独立测试。

### 10.2 插话、定时器、后台 job 与放权策略（当前生效契约）

- **回合中插话**：人消息默认 `SteerNextStep`（不强杀执行中的工具，在下一 step 请求模型前注入；紧急停止走显式 stop）；定时器与外部 RPC/其他 Agent 消息默认 `NextTurn`；信封显式 intent 可覆盖（机制见 §12/§13 收件箱说明）。
- **定时器与后台 job 续轮**：定时器到期默认在归属会话排队起回合（可单会话关闭）；后台 shell job 完成默认不自动起模型回合，只把完成事件与摘要写入该会话上下文并触发左栏完成提示；会话级布尔配置 auto_resume_on_job_done=true（默认 false）时开启自动续轮。
- **并行槽位与回收**：默认最大活跃槽位 8（JING_MAX_PARALLEL_SESSIONS，1~32），超限进入有界 FIFO 队列（满则拒绝）；空闲超 30 分钟且 inbox 为空、无后台 job 的槽位落盘释放内存，下次消息透明恢复。
- **审批与放权留痕**：默认审批面板不设 HOST_ONLY（可选开关默认 false）；permission.set、model.set、allow_turn/remember、approval.* 记录 actor（human_ui / lap_client:<sid> / rpc_client:<id>）与前后变化入事件、操作账本与 UI（外部代批明确标识）；allow_turn/remember 返回放权范围。
- **存储编译期窄门**：后台执行/RPC 走纯显式 sid 的 SessionExecutionStore，UI 视图走 SessionViewStore，通过编译期类型隔离防止误读全局 current_id_。

### 10.3 目标与询问

景提供 DSH 风格但更简化的会话级目标：

- Agent 工具 `create_goal`、`get_goal`、`update_goal`；
- 目标保存在 `session_settings.goal` JSON 中，字段包括 objective、status
  （active/paused/completed/blocked）、round、max_rounds、revision 和
  blocked_reason；
- 每个模型请求都会在历史消息之后附带当前目标上下文（与动态状态一起；
  不进入请求前缀）；`active` 目标在回合结束后自动进入
  下一轮，直到完成、阻塞、暂停或达到轮次上限；轮次耗尽时目标转为
  `blocked`，可在界面恢复或让模型调整上限；
- 中间栏目标条带提供暂停/继续/清除；用户停止当前回合会把 active 目标
  暂停。

Agent 工具 `ask_user_question` 用于真正的分支决策：一次调用包含一个问题、
1–8 个带可选说明的选项；景弹出宽 620 的青瓷选择弹窗（0.38 轻遮罩、14px 圆角 `bg` 画布底 + 白卡选项行：左侧垂直居中的序号小块 + 左对齐 label 标题 + 左对齐 caption 描述；`question_row_height` 在固定头部 112px、自由文本行 52px（可选）与底部独立 52px 栏之外按剩余选项区高度自适应压缩步距，卡高随步距收缩并在过扁时自动退化为单行居中标题，确保 8 个选项满配自由文本时选项、输入框/「使用此回答」、底栏提示/「跳过」两两绝不重叠；所有矩形由 `question_*_rect` 纯函数统一驱动绘制/点击/World bounds），数字键或点击选项卡选择，Esc 跳过。工具
可加 `allow_free_text:true`，弹窗会在选项下方多出与按钮同高 36px 的“其他回答”输入框与右侧“使用此回答”（primary，空文本禁用）
按钮，也可点击选项；输入后 Enter/按钮提交，Esc 跳过。工具结果保持旧形状：
`{"selected":"...","skipped":false}` 或 `{"skipped":true}`；自由文本只在
非空时追加 `"text":"..."`。它不替代 shell/文件审批。

### 10.4 实时命令执行与后台作业工具契约

shell 不再等于“阻塞到命令结束”。`shell` 工具先启动任务，最多观察一小段
时间（`observe_ms` 默认 2000 ms，最大 300000）：

- 命令已经完成：直接返回结果；
- 命令仍在运行：返回 `status: running` 和 `job_id`；
- 模型用 `shell_poll` 继续等待：`poll_shell` 阻塞到作业结束或 `wait_ms`
  到期（默认 5000 ms，最大 300000 ms）才返回，期间累积的输出一次取走——
  不再有新输出就立刻返回，避免持续输出的命令变成每行一次模型往返；等待
  谓词包含停止请求，停止按钮/abort 会及时打断；或在命令偏离愿望时用
  `shell_stop` 立刻终止；
- 工具结果超过 `max_tool_output_chars`（24000 字符）时保留头尾（
  约 2/3 头 + 1/3 尾，中间标 `[中间 N 字节已省略]`），不再丢弃尾部日志；
  宿主提供 `AgentSettings.store_artifact` 钩子时（GUI 与 RPC 都已接线），
  被截断的 stdout/stderr 的**完整输出**（exit_code/timed_out/truncated +
  完整 stdout/stderr）会额外存成 `text/plain` artifact，结果头部附
  `artifact_id: <id>`、`full_stdout_bytes:`、`full_stderr_bytes:` 与
  `note:` 提示，模型可用 `artifact_read(artifact_id, offset, max_bytes)`
  分段翻完整日志；没有钩子时只做头尾截断；
- 默认没有总超时；`shell`/`shell_tty` 可用 `timeout_ms` 给单条命令设墙钟
  上限（毫秒，省略或 0 为不限时；到期后进程组 SIGTERM→SIGKILL）。Agent 层
  把 0（不限时）映射为 `libliui_unix`/unixd 可接受的最大超时值（底层 0 仍
  表示 30 秒默认）；
- 回合结束时仍在运行的作业不会被终止，而是转为后台作业继续运行：
  `shell_jobs` 列出本会话的作业（job_id、status、pid、tty、可选 cgroup 与
  pending 丢弃字节数、command，含已结束未收取的）；后续回合可用同一个
  `job_id` 继续 `shell_poll` 收取结果或 `shell_stop` 停止；Agent 不再向历史
  追加“仍有运行中的 shell 任务”的强制续轮提醒；
- 待取输出有上限（背压）：每个作业的 `pending_stdout`/`pending_stderr` 最多
  保留最新 `shell_pending_limit_bytes`（默认 1 MiB，0 为不限），洪水输出
  未 poll 时丢弃最旧字节并累计丢弃计数；超出 125% 才裁剪一次以避免每块
  都搬移整个窗口；`shell_poll`/`shell` 的 running 结果带
  `stdout_dropped_bytes:`/`stderr_dropped_bytes:`，`shell_jobs` 也显示
  `pending_*_dropped_bytes`。库层 `RunResult` 本身有 `max_stream_bytes`
  截断（`truncated: true`）；
- 本地 shell 作业受 cgroup v2 限制：`shell_memory_limit_bytes`（默认 4 GiB，
  写 `memory.max` 并设 `memory.swap.max=0`）与 `shell_pids_limit`（默认 512，
  写 `pids.max`），0 关闭对应限制。作业启动后在当前用户 cgroup v2 委派树中
  找最近的可写父 cgroup（`subtree_control` 含 memory/pids）创建
  `jing-shell-<pid>-<n>`，把 shell 进程写入 `cgroup.procs` 并扫描 `/proc`
  把同进程组（`pgid == shell pid`）已 fork 的子进程一并迁入；作业结束时若
  cgroup 内仍有残留进程写 `cgroup.kill` 杀干净再 rmdir（不留孤儿 cgroup）。
  委派树不可写时静默跳过限制；`JING_DEBUG_CGROUP=1` 打印 cgroup 创建/迁移
  调试信息；`shell_cgroup_supported()` 供测试判断；远端 `unixd` shell 不加
  本地 cgroup（资源限制属于远端主机）；
- 后台作业完成时 Agent 发出 `job_finished` 事件：系统栏记录“shell · 后台
  完成”，窗口最小化或不在前台时发桌面通知
  （`org.freedesktop.Notifications`）；
- 系统通知（`org.freedesktop.Notifications.Notify`，带 `urgency` 与
  `desktop-entry=libliui-jing` 提示）：只有当窗口不活跃或最小化到托盘时
  才发——审批请求“景等待你的确认”（urgency=2，正文带命令）、询问
  “景等待你的选择”（urgency=2）、回合完成“景已完成回合”（正文为最后一条
  回答，取消的回合不发）、错误“景遇到错误”（urgency=2）与后台命令完成；
  `JING_DESKTOP_NOTIFY=0`（或 `off`/`false`/`no`）完全关闭系统通知，测试
  都用它避免打扰真实桌面；`jing.notify` 在私有 `dbus-run-session` 中用
  `dbus-monitor` 验证 `--autostart` 隐藏窗口回合完成会发通知、`=0` 时不发；
- 中断/停止当前回合（`request_abort`、停止按钮）只终止当前回合启动的
  shell 作业；之前回合的后台作业继续运行，直到被 `shell_stop` 或在
  Agent 关闭/`cancel()` 时统一终止；
- 交互式命令启动时传 `stdin: true`，之后用 `shell_input` 写入 UTF-8/base64
  或发送 `eof`；`shell_signal` 可向该任务进程组发送
  `INT`/`TERM`/`KILL`/`HUP`/`QUIT`/`USR1`/`USR2`。
- 底层 native API 为 `libliui_unix_shell_run_stream_io`，新增 stdin fd 与
  started(pid) 回调；`libliui_unix` ABI 快照已更新。远端 unixd 通过
  `shell.start/poll/input/signal/stop` 持久 session 支持 stdin 与信号；
  ServiceClient 和景的远端 ShellRunner 已接入这条路径；`tty: true` 的
  session 也在服务端使用 POSIX PTY。本地 PTY 命令执行使用
  `libliui_unix_shell_run_pty`，started 回调给出 pid 与可复制的 master fd；
  `shell_run_pty` 是 C++ 封装。
  远端 `shell.poll` 可能在 finished 结果里携带 `error`（如输出上限或等待
  失败）；ShellRunner 必须传播该错误，不能把缺失的 result 当成正常的
  `exit_code = -1` 结果。
- `shell_tty` 启动真实伪终端：子进程 `setsid` 并接管 slave 为控制终端，
  stdout/stderr 合流，行规程和回显生效；默认 24×80，可传 `rows`/`cols`。
  它仍返回同一套 `job_id`，由 `shell_poll`/`shell_input`/`shell_signal`/
  `shell_stop` 控制；`shell_input` 的 `eof` 在 PTY 上发送 Ctrl-D。

右侧窗口的“停止”按钮是当前回合的中止入口（只停止当前回合启动的作业）。
stdout/stderr 事件仍实时进入系统栏；模型的 `shell_poll` 也会拿到同一批
字节，因此 Agent 和用户看到的是同一条控制流。这套行为不依赖 DSH 的同步
工具返回：模型在命令结束前就有机会判断是否跑偏，没跑完的任务在回合结束
后仍可继续观察。

会话存储位于 `$JING_STATE_DIR`，未设置时依次使用
`$XDG_STATE_HOME/libliui/jing` 或 `~/.local/state/libliui/jing`：

以下持久化数据只服务于回顾、恢复和溯源；其安全定位见 §6.1：关注存储
完整性和可恢复性，不承诺隐私或信息泄露防护。

```text
jing.sqlite3               SQLite WAL：sessions / events / session_state /
                           user_checkpoints / app_settings / operations /
jing.sqlite3               SQLite WAL：sessions / events / session_state /
                           session_messages / history_snapshots / artifact_refs /
                           usage_ledger / user_checkpoints / app_settings / operations /
                           backups / archived_sessions / jobs / FTS5
blobs/<id>                 大结果 artifact blob 文件（SQLite 只存元数据与引用）
jing-writer.lock           跨进程单写者 flock 锁文件（先于 sqlite3_open_v2 获取）
archive/jing-archive.sqlite3  冷归档库（独立 archive_schema_version）与归档消息/历史表
archive/blobs/<id>         冷归档 artifact blob 文件
exports/<id>.jsonl / .html 会话导出文件（export_jsonl / 导出功能产物，不再被自动导回）

- 文件写入/截断/同步工具的结果自带 `stat`（size/mtime/kind 等），
  shell 自带 exit_code，窗口激活检查 active 状态；这些本机结果可直接
  作为校验，不需要为确认再单独发起模型复验；

### 10.5 模型上下文预算与工具结果压缩规则

- Agent 以 `context_byte_budget` 限制模型请求上下文：默认 0 表示从
  `context_window_tokens` 自动推导（触发比例 × 有效字节/token，扣除 system
  prompt 与工具 schema 字节），显式非 0 时直接作为历史字节预算。**字节/token
  按 usage 校准且只计有效字节**：每次响应里 `prompt_tokens ≥ 2000` 时用
  “本次请求有效字节数（不含 `reasoning_content`）/ prompt_tokens”更新
  （指数平滑 0.35、钳制 1.5..12，初始 3.0）——真实 API 实测 DeepSeek
  `/chat/completions` 服务端不把历史 `reasoning_content` 计入 `prompt_tokens`，
  把其字节算进预算会让长思考会话在真实占用仅 20–30% 时被水分挤爆预算而
  假超预算提前压缩；发送的 messages 仍完整携带 `reasoning_content` 不变；
  主触发点是 `usage.prompt_tokens` 达到窗口 65%（
  `context_compaction_threshold_percent`，上次值随会话保存，恢复后首轮
  即可预检）做摘要压缩，**默认压缩到目标水位 25%**（
  `context_compaction_target_percent`）：保留的近期量 = 触发预算 × 目标比例 /
  触发比例（默认 25/65；`compaction_keep_recent_bytes` 默认 0 = 按目标水位
  推导，非 0 时作为保留上限）。相比旧版 80%→60%（压后需约 35–40 次请求才能
  赚回冷缓存重建成本），65%→25% 把单次压缩回本周期缩短到约 8–10 次请求，
  同时留出 40% 窗口的增长空间防连续触发；超限裁剪**一次落到 75% 低水位**
  并把起点记在 `context_prefix_start_`，后续步骤保持同一请求前缀（不每条
  消息滑动一位，保住前缀缓存），起点不会落在孤立的 tool 结果上（跳过前导
  tool 消息；仅剩 tool 结果时回退到其 assistant `tool_calls` 或从 0 开始）；
  **裁剪游标与校准系数按会话持久化**：`context_prefix_start` 与
  `context_bytes_per_token` 保存在 `session_settings`（随 usage/compaction
  事件落库），重启或 `switch_to` 切会话后经
  `Agent::restore_context_window_cursor()` 恢复（自动做越界与孤儿 tool 归一
  化）；同前缀重设 `set_history` 也保留游标，避免改模型设置或切会话后起点
  跳回 0 引发全量冷缓存；**“较早消息已省略”的系统提示放在请求尾部**
  （历史与动态状态 `trailing_messages` 之后），不插入头部 system 与历史之间，
  提示出现/消失不会截断前缀缓存；摘要头写明“已压缩较早的 N 条消息；完整
  事件记录可用 session_search/session_read 检索”，压缩指令附带**2000 字以内
  篇幅目标**（优先保留可复用命令、路径、数值结论与下一步）；**摘要请求自身
  限长**：显式 `context_byte_budget > 0` 时单次上限为 max(64 KiB, 预算/2)，
  默认窗口推导模式下放宽到窗口安全容量（扣除摘要 max_tokens 与 24K 余量后
  乘校准有效字节率的 90%），避免本可单次的预算被 `budget/2` 拆成多块——
  分块时第 2 块起失去主请求前缀缓存全量 miss 且需额外 merge；超过单次上限
  时才按块分别摘要（map）再逐轮合并（reduce）到一条；**成功压缩立即清零
  `last_prompt_tokens_`**（含 `rebuild_messages` 内字节触发的压缩），防止
  残留旧占用在下一步触发连环二次压缩；**压缩时给保留段里较旧的
  tool 结果瘦身**（只留最近 4 条完整；更早的长结果缩成一行“较早的工具
  结果已省略 … artifact_id=…，需要时用 artifact_read 读取”）；完整历史仍
  在 SQLite/artifact 中；
  **摘要请求重放热前缀**（B-744）：摘要调用重放原
  `settings_.system_prompt`、被压缩消息原文和与主请求相同的 tools，末尾
  追加一条 user 压缩指令（不再把 `earlier` dump 成 JSON 塞进 user 消息）
  ——摘要请求成为主请求的真实前缀，只有最后那条指令是新的，命中 provider
  的前缀缓存；分段 map 的 chunk 同样原样重放（切块不落在 tool 结果之前），
  reduce 阶段用「合并分段摘要」指令；**摘要不缩就放弃**（B-744）：提交前
  比较新历史与旧历史的序列化字节数，若不更小则 `compact_context` 返回
  false 且不改 `history_`；**截断判失败**（B-745）：摘要响应的
  `finish_reason` 为 `length`（或被 `content_filter` 截断）时视为失败，
  不提交部分摘要；`settings_.summarize` 钩子的返回值由宿主自行负责截断
  校验；**溢出恢复最大缩减**（B-744）：收到
  `context_length_exceeded` 重试时调用
  `compact_context(..., minimal_keep=true)`，绕过常规保留量
  （`keep_chars=0`，只保留最新消息及其 tool 配对），失败再退回预算减半；
- 每一步模型请求在历史消息之后追加一条动态状态 system 消息（不进入
  `history_`）：当前本地时间（含时区与星期，如
  `2026-12-20 19:27:22 CST (UTC+0800) 周日`）、上下文用量（仅当上次 usage
  有效：prompt_tokens / 窗口 / 百分比，并提示当前阈值（默认 65%）会自动压缩）、以及当前
  会话待办清单（非空时列出 `[ ]`/`[~]`/`[x]` 条目）；活跃目标的状态消息
  同样位于历史之后。模型因此仍知道现在几点、离压缩线多远、任务清单进行到
  哪一步，而 system prompt、工具 schema 与历史保持稳定前缀，多步工具调用时
  可命中 DeepSeek 的上下文前缀缓存（动态尾部不会把整段历史踢出缓存）；
- 上下文压缩摘要请求使用当前回合的活跃模型（`active_model`，即 fallback
  接管后的那个），而不是固定用 `settings_.model`；
- `history_` 每条消息的序列化字节数缓存于 `history_bytes_`（
  `append_history_message()` / `refresh_history_bytes()` 维护），
  `context_history()`/`compact_context()` 直接用缓存而不是每步重新
  `safe_dump()` 整段历史；内置工具 schema 的 dump 字节数也只算一次
  （`tool_schema_dump_size`，按静态数组元素地址缓存），固定前缀字节用
  `tools_bytes` 累加。请求字节估计（用于校准）由 `rebuild_messages()`
  写入 `last_request_bytes_`；
- 内置工具 schema 常驻：不再按关键词裁剪（旧策略会让模型在用户没说出
  “历史/备份/进程”等词时拿不到对应工具，与 system prompt 矛盾）；GUI 中
  只有 `desktop_*`（除始终可用的 `desktop_control_status`）在桌面控制
  数据面 READY 时才提供，其余工具一律提供；RPC 模式没有桌面回调，统一
  隐藏全部 `desktop_*`（`settings.tool_filter`）；两端工具清单一致；
- 内置工具 JSON 目录首次构建后静态缓存；
- 大型工具结果（超过 8 KiB）在模型历史中改为头尾预览 + artifact 引用
  （`preview_head` 1200 / `preview_tail` 800 字符 + `artifact_id`），实现
  在 `memory_service` 的 `tool_result_preview()`，**GUI 与 RPC（含
  `--headless` 服务端和远程会话 server）共用同一套折叠规则**；完整结果仍
  作为工具结果事件写入会话日志，模型需要时用 `artifact_read` 分段读取；
  **尺寸由参数控制的有界读取工具豁免折叠**：`artifact_read`、`session_read`、
  `fs_read`、`fs_list`、`fs_stat`、`fs_*` 写操作、`process_*`、
  `desktop_windows`/`desktop_observe`/`desktop_control_status`、
  `backup_inspect`/`backup_status`/`backup_search`、`recovery_preview`、
  `memory_status`/`memory_search`/`session_search`/`operation_search`/
  `operation_context`、`journal_query`、`shell_jobs`、`list_timers`、
  `todo_read`/`todo_write`、`memory_note`；只有 `shell`/`shell_poll`/工具
  自定义输出等“行动型”大输出才折叠；
- 默认读取尺寸收紧到适合模型上下文：`fs_read` 16384 字节、`fs_list` 128
  条、`process_list` 50 个进程、`backup_inspect` 8192 字节、
  `artifact_read` 8192 字节（上限 16 MiB，用 `offset = 上次 offset + bytes`
  翻页）；`memory_note` list 每条笔记文本超过 4000 字节截断并标
  `…[已截断]`；artifact 写入失败时回退完整结果；
- 文本 artifact 按内容 hash 去重；大型工具结果的 preview 与完整事件
  共享同一 artifact/blob，不再重复存储；
- `artifact_id` 有两种生命周期：事件表 `artifact_id` 是强引用，删除会被
  保护；桌面帧图片只保留最近 2 帧（bgra8/png/jpeg 共享预算），事件 JSON
  里的旧帧 id 是缓存引用，可能已失效，需要重新 `observe.desktop`；
- 高频工具的描述/参数说明保持精简；当前普通消息核心工具 schema 约
  7.1k 字符（不含历史工具）；

### 10.6 存储、Schema 与备份契约入口

完整表结构、FTS5 索引、artifact/blob 存储、Git/btrfs 备份授权与轮换、用户恢复与冷归档格式见专题分册 [JING-STORAGE.md](JING-STORAGE.md)。核心硬约束：主库 session_schema_version = 5、归档库 archive_schema_version = 4（不符删库重建、严禁 ALTER 迁移）；模型历史按 session_messages 事件溯源；跨进程单写者由 jing-writer.lock 保证；默认热库上限 1 GiB、artifact blob 上限 512 MiB。

### 10.7 GUI 界面与面板 World 节点契约入口

窗口布局、输入框与 IME、气泡/过程折叠、审批与提问卡视觉快捷键、左/右栏面板节点 id 等见专题分册 [JING-UI.md](JING-UI.md)。

## 11. 原生文件句柄与系统工具

景不实现传统的整文件 `read_file` / `write_file` 工具（`fs_edit` 只做
精确字符串替换，不重写未改动的部分）。Agent 直接使用原生文件描述符：

- `fs_open`：按 POSIX 标志打开文件并返回 `handle`；打开时只请求一次用户
  审批，之后同一 handle 上的操作不再重复询问；
- `fs_edit`：对 UTF-8 文本做精确字符串替换：`old_string` 必须恰好匹配一次
  （除非 `replace_all=true`），匹配 0 次或多次（未开 replace_all）时文件
  不改动并返回原因；先经 `canonical_path` 解析真实目标（`path` 是符号链接
  时编辑指向的目标、保留链接本身），经 `FileProvider` 读写（远程 unixd
  工作区同样可用），上限 16 MiB；工作区内免审批、工作区外走审批、`可查看`
  拒绝；返回 `replaced`、`occurrences`、`line`（首次匹配的 1 基行号）、新
  字节数、`atomic:true` 和 `context`（编辑行前后 ±2/±3 行、每行 160 字节
  上限、总计 1 KiB 的有界上下文片段，模型不必再 `fs_read` 确认）。写回是
  原子替换（`FileProvider::replace`）：同目录临时文件 → 写入 → fsync →
  保留原 `mode` → rename(2) 覆盖目标 → 对父目录 fsync；失败时目标不变并
  清理临时文件，读者不会看到截断/半写文件；`replace` 直接遇到符号链接时
  解析后替换真实目标，悬空链接报错。同一路径的 read-modify-write 有两层
  锁：进程内按 `canonical_path` 的 `PathEditLock`（前台会话、后台会话、并行
  工具调用共用）和跨进程的 `FileProvider::lock_path`（本地 flock 锁文件
  `<XDG_RUNTIME_DIR|/tmp>/libliui-jing-locks-<uid>/edit-<hash>.lock`，目录
  0700 且校验属主；远程经 unixd `file.lock`/`file.unlock`，同机时与本地
  共用锁目录）；替换前重新打开并核对 `size`/`mtime_ms`，若文件在编辑期间
  被其他写入改动则拒绝并提示重新读取。远端 provider 通过 unixd 的
  `file.rename`/`file.remove` 完成同样的 temp+fsync+rename（见
  `UNIXD.md`）；
- `fs_read`：`pread` 指定偏移和长度，大文件按范围读取，不把整文件复制到
  模型上下文；
- `fs_write`：`pwrite` 指定偏移的字节，文本或 base64 字节都可以；
- `fs_truncate`：`ftruncate` 调整当前长度；
- `fs_stat`：`fstat` 返回类型、大小、权限、uid/gid 与 mtime；
- `fs_close`：关闭 fd；本轮结束时未关闭的 handle 会自动清理。
- `fs_sync`：`fsync` 或 `fdatasync`，在需要落盘时使用；
- `fs_list`：直接使用 `opendir`/`readdir` 的目录句柄，返回类型和名字；
  高频目录遍历不启动 `ls`。

`fs_read` 返回 JSON：UTF-8 内容用 `data`，二进制内容用 `data_base64`，
并带回 `offset`、`bytes`、`eof`。文件打开、状态和读写操作在右侧系统面板中
以 `文件 · 打开/读取/写入/状态` 显示，和 shell 任务使用同一份系统流与
World 消息投影。

能力路由原则：

- 低频或复杂的系统工具操作先复用 shell：`find`、`rg`、`sed`、`mv`、`rm`、
  `mkdir`、`tar`、`curl`、`git` 等；
- 高频、流式或需要精确控制的路径走原生接口：文件句柄、目录遍历、`fsync`、
  shell 作业的 `shell_poll`/`shell_stop`/`shell_input`/`shell_signal`；
- 等待文件事件使用 `fs_watch`/`fs_watch_poll`/`fs_watch_close`。inotify
  不是递归的：`recursive: true` 会补上现有子目录，并在新目录创建/移入时
  立即补 watch 和扫描；队列溢出返回 `overflow: true`，此时应重新扫描。
  `fs_watch_poll` 的 `wait_ms` 最大 300000，等待按 200 ms 分片检查停止请求。
- 查看本机进程使用 `process_list`/`process_inspect`/`process_tree` 读取
  `/proc`；shell 的运行中结果会带 `pid`，便于和进程观测对应。
- 不为每个系统命令再造包装工具，系统命令的生态就是能力库。

未指定 `--unix-socket` 时，景的 `fs_*` 工具使用本机 `libliui_unix`
原生文件/目录句柄。指定 `--unix-socket` 时，shell 与 `fs_*` 都通过远端
`libliui-unixd`：景用 `libliui_unix` 的远端文件 provider 完成
open/read/write/stat/sync/list，远端文件工作区根取 unixd 进程当前目录
（来自环境文本的 `cwd:`）。本机工作区仍用于本地备份、状态和备份保护；
工作区外写入审批按远端工作区根判断。远端 `fs_watch` 通过 Provider 的目录/
文件状态快照实现持久化轮询，支持递归、create/modify/delete、超时和显式
overflow，结果带 `polling=true`；它不是内核 inotify 事件流。远端
`process_list`/`process_inspect`/`process_tree` 经 unixd 的
`process.list`/`process.inspect`/`process.tree` 读取执行主机 `/proc`，字段与
本地工具一致。远端 `journal_query` 与远端操作的 `operation_context` 经 unixd
`journal.query` 查询执行主机，并携带 host_id/hostname/boot_id；本机日志不会
冒充远端日志。服务不可用时不返回伪造的本机对象；本机工作区仍只承担本地
备份、状态和备份保护。

## 12. Agent 自编辑工具

Agent 可以在运行时创建和迭代自己的工具，不需要重新编译景：

```text
tool_create(name, description, parameters, script)
tool_update(name, description?, parameters?, script?)
tool_rollback(name, version)
tool_test(name, arguments?, version?)
tool_list()
tool_inspect(name)
```

工具包保存在 `$JING_STATE_DIR/tools/<name>/`：

```text
manifest.json     模型看到的 name / description / parameters / version
run.sh            bash 脚本
versions/vN/      更新前的 manifest 和脚本
```

`parameters` 是传给模型的 JSON schema。`run.sh` 由 `/bin/bash` 执行，第一个
参数是本次调用 JSON 参数的临时文件路径，stdout 是结果，退出码是状态。
`tool_update` 会归档旧版本并递增 `version`；下一次模型请求会重新读取工具
存储，因此新工具/新版本立即进入工具列表。新建工具先写入隐藏临时目录再
整体 rename；更新先归档、再把脚本和 manifest 写入临时文件后提交，失败会
清理临时文件并尽量恢复旧脚本，避免留下半个工具包。
`tool_rollback` 先把当前版本归档，再把 `versions/vN` 的脚本/manifest
恢复为新的、单调递增的版本；`tool_inspect`/`tool_list` 会返回
`archived_versions`。`tool_test` 用普通 shell 审批/作业路径试运行当前或
归档版本（默认传入 `{}`），不改变版本；长任务用 `shell_poll` 收取。

自定义工具的执行不另走一套：它复用 shell 作业、用户审批、流式输出和
`shell_poll`/`shell_stop` 控制。生成的内容可以继续调用系统工具，也可以
使用景的原生文件、目录和 shell 句柄。工具包跨会话保留在本机，模型可以通过
`tool_list` / `tool_inspect` 继续迭代。

### 命名远端主机与 SSH 隧道

`app_settings.remote_hosts` 保存命名主机（JSON 数组）：

```json
[{"name": "box", "socket": "/run/user/1000/box.sock",
  "ssh": "user@host", "remote_socket": "/run/user/1000/libliui/unix.sock"}]
```

`socket` 是本地（或已转发）的 UDS 路径；`ssh`/`remote_socket` 可选——配置后，
启动（或 `host.select`）时如果该 socket 还连不上，景会启动
`ssh -N -o ExitOnForwardFailure=yes -o BatchMode=yes -L socket:remote_socket target`
子进程并等待 socket 就绪（10 秒超时，失败时报告 ssh 退出码），退出时结束该
子进程并删除本地转发 socket；socket 已可连接（用户自己转发或上一次隧道）则
不再另起隧道。启动隧道前会先创建 `socket` 的父目录（如
`$XDG_RUNTIME_DIR/libliui`），并删除上次隧道留下的失效 socket 节点
（`ssh -L` 不会覆盖已存在的路径）。
`app_settings.remote_host_default` 只影响 `--mode rpc`：RPC 没有
`--unix-socket`/`--unix-host` 时用它选主机。窗口模式默认始终本机，
除非命令行给出 `--unix-host NAME`（设置面板“主机”页正是这样启动新窗口的）；
`--unix-host local` 强制本机。

RPC 模式的主机命令（会话运行中拒绝 `host.select`）：

```text
host.list                              # 配置 + 当前/默认 + 执行主机归因
host.add {name, socket, ssh?, remote_socket?}
host.remove {name}
host.default {name}                    # ""/"local" 清除默认
host.select {name}                     # 立即切换（"local" 切回本机）
```

`host.select` 重连接目标主机（必要时启动 ssh 隧道）、取远端 environment/身份，
更新 `exec_host`、系统提示词、`file_provider` 与 `ShellRunner`，并重建 Agent
（保留历史与模型设置），因此同一会话里后续 shell/fs 工具与操作账本的
`exec_host_*` 立即跟随新主机。窗口模式在启动时按 `--unix-host`（含 ssh 隧道）解析工具执行主机；远程
会话则用 `--remote-session HOST`（见“远程会话（server/client）”）。
`get_state` 返回 `host` 与 `exec_host_kind`。

`libliui_unix_client` 支持请求超时（`set_timeout_ms`，景对远端请求设 15 秒
上限，超时返回 `PLATFORM` + `errno=ETIMEDOUT`，C++ 错误文本
`request timed out`）和 `reconnect`；远端 shell 的 `shell.input`/`shell.signal`
共用一条惰性重连的控制连接，不再每次调用都重新 connect/close。

### 远程会话（server/client）

远程主机模式是 server/client：**会话在目标主机上**。目标主机运行
`libliui_jing --mode rpc`（使用它自己的状态目录：会话历史、模型调用、
shell/`fs_*` 工具都在那台机器上），本机窗口是它的客户端：

- 启动：`libliui_jing --remote-session HOST` 执行
  `ssh -T TARGET libliui_jing --mode rpc --serve`（`TARGET` 是主机列表中
  `HOST` 的 `ssh` 字段，空则用 `HOST` 本身；`JING_REMOTE_SSH`/
  `JING_REMOTE_COMMAND` 可替换 ssh 程序/远端命令，用于测试或非标准环境）；
  设置面板“主机”页点击主机就是启动这个窗口；必须先在“主机”页打开
  “允许远程连接”开关（`app_settings.remote_connections_enabled=1`），否则
  拒绝启动（rc 2）；
- `--serve` 表示这个 RPC 进程是远程会话 server：它不占本地窗口的
  `jing.lock` 而用自己的 `jing-host-rpc-server.lock`，因此可以和目标主机上
  正在运行的景窗口共享同一状态目录与会话（同一套 sessions）；没有 `--serve`
  的 `--mode rpc` 仍按单实例规则占 `jing.lock`；`--headless`（只允许与
  `--mode rpc --serve` 一起用）让 server 不把 stdin/stdout 当客户端、没有
  客户端也继续等待，见下“无界面服务端（--headless，systemd 用户单元）”；
- 客户端把服务器的 `session.list` 与会话条目镜像到本地
  `<state>/remote/<host>/jing.sqlite3`，现有窗口 UI 直接显示；本地自己的
  `sessions` 不包含远端会话；
- 发送消息 → `prompt`，停止 → `abort`，审批 → `approval`，新建/切换会话 →
  `session.new`/`session.open`；服务器推来的 `event`（含 `assistant_delta`、
  `assistant_message`、`tool_call`/`tool_result`、`usage`、`turn_finished` 等）
  转成同一条 Agent 事件路径显示；
- 窗口标题 `景 · HOST · 实现愿望的窗口`，`jing.window` 的 description 为
  `实现愿望的窗口 · 远程会话 HOST`；设置“主机”页选中该主机并显示
  “HOST · 远程会话”；
- RPC 新增 `session.entries {session_id?, after_seq?, limit?}`：返回该会话的
  entries（`seq/timestamp/channel/kind/title/text` 与可选 `artifact_id`），
  供客户端镜像历史并回填 artifact 引用（`SessionStore::set_entry_artifact`）；
- RPC 新增 `artifact.read {artifact_id, offset?, max_bytes?}`（只读，不受会话
  锁限制；max_bytes 上限 16 MiB）：返回 `artifact_id`、`offset`、`bytes`、
  `total_bytes`、`media_type`、`encoding: "base64"` 与 `data_base64`；
  客户端展开附件或内联图片首次在 mirror 读不到 blob 时经 `send_async` 请求
  该 artifact，响应到达后用 `SessionStore::cache_artifact` 写入 mirror 的
  `blobs/<id>` 与 artifacts 行，随后自动完成展开（图片则失效解码缓存并
  重绘缩略图）；缓存后的 blob 离线可读；

#### 多客户端：会话锁与排队

一个远程会话 server 可以同时接多个客户端（同一台主机上多开几个
`--remote-session HOST` 窗口，或另一个 ssh 连接）。第一个 `--serve` 进程占
`jing-host-rpc-server.lock` 后在 `<state>/rpc-server.sock`（0600，校验
`SO_PEERCRED` 同 uid）监听；后续 `--serve` 进程拿不到锁时不再报“已在运行”，
而是连上这个 socket 做 stdin/stdout 中继，成为同一个 server 的新客户端。
server 给客户端按连接顺序标号 `A`、`B`、`C`…（`get_state` 返回
`client` 与 `lock_owner`）：

- **会话锁**：客户端 A 的回合运行期间（`running`），会话归 A 独占。B 发来的
  写操作（`session.new`/`session.open`/`session.fork*`、`host.select`、
  `abort`、`approval` 等）一律被拒绝，响应 `ok=false`，
  错误文本 `客户端 A 正在工作中（会话已锁定）`，并给 B 推一条 `error` 事件让
  窗口显示；`get_state`、`session.list`、`session.entries`、`host.list`
  等只读命令仍可用；
- **排队**：B 的 `prompt` 不并发执行，也不丢弃——进入 server 的待运行队列，
  响应 `ok=false` + 同样的“已排队（第 N 位）”错误与事件；等 A 的回合结束
  （`turn_finished`）后 server 自动放行，按到达顺序把排队 prompt 写入会话并
  启动回合，同时向所有客户端广播 `queued_message`（发送方窗口若已本地记录该
  用户条目则去重，其他窗口把它显示为“你”的消息，因此双方都能看到对话内容）；
- 同一客户端在自己回合运行中再发 `prompt` 仍是原来的 Agent 队列语义
  （`accepted=true, queued=true`，下一步骤继续）；
- 审批请求只发给当前持有会话锁的客户端（`turn_owner_label`）；事件
  （delta/工具/`turn_finished` 等）广播给所有客户端；
- **状态/会话信息流式下发**：server 在状态变化时向每个客户端推送
  `{"type":"state","you":"B","busy":true,"lock_owner":"A","mine":false,
  "dropped":0,"queued":1,"session_id":…,"title":…,"host":…,"model":…,
  "reasoning_effort":…,"permission_mode":…}`（回合开始/结束、排队入队/
  放行、会话切换/新建、主机切换、客户端接入/断开、设置修改）；`get_state`
  另带 `approval_pending`/`approval_command`/`question_pending`，新接入
  客户端会收到挂起请求的重放，每个
  客户端单独带自己的 `you` 标签；`mine` 是 server 按 per-client 判断
  “当前持锁的是不是本连接”（用不可复用的连接 generation 而不是会被回收
  的 label），`dropped` 是该连接被丢掉的流式增量条数；`session` 推送
  `{"type":"session","sessions":[…],"current":…,"title":…}`（每次会话
  新建/切换/分叉、回合结束或排队消息写入后）。客户端窗口据此更新
  `busy_`/状态文本（持锁时“景正在思考（HOST）…”，被锁定时“客户端 A
  正在工作中（会话已锁定）…”）、镜像会话列表，并在空闲时跟随远端当前
  会话切换；客户端只是订阅状态与会话信息，不能抢 A 的锁；被锁定的
  `error` 事件只写入会话条目，不把状态文本覆盖成“出错”（保持锁定提示）；
- 某个客户端发 `shutdown` 或连接断开，只移除该客户端；只要还有客户端在线
  server 就继续工作，最后一个客户端离开后才停掉回合并退出（退出时清理
  `rpc-server.sock`）；它在队列中的 prompt 被移除；
- **锁转交**：持锁客户端断开/退出而回合仍在运行时，会话锁转交给下一个
  活跃客户端（先到先得，`state.lock_owner` 随之更新并推一条 `error` 事件
  “客户端 A 已断开，会话锁已转交给你（可发 abort 停止当前回合）”），挂着
  的审批请求会重发给新持锁者，新持锁者可以 `abort`/`approval` 终止或推进
  这个回合；没有客户端剩下时 server 停掉回合并退出；持锁身份用不可复用的
  连接 generation 记录（客户端 id/label 断开后回收复用，不会继承旧锁）；
- **每客户端有界写队列**：每个客户端有独立 writer 线程与有界队列
  （8 MiB / 4096 条），生产者（主循环、回合 worker、广播）只入队、从不
  直接写 socket；队列满时先丢可丢的流式增量（`assistant_delta`/
  `reasoning_delta`/`tool_call_delta`），关键消息（response/state/session/
  approval/非 delta 事件）放不下或写端 30 秒无进展即判死该客户端并清理
  （不影响其它客户端与主循环）。一个停止读取的客户端（僵死的 ssh 连接）只会
  卡住它自己的 writer；
- **协议上限**：单条 JSONL 行 4 MiB（客户端单行不带换行超过上限即断开该
  连接）、`prompt` 文本 1 MiB（超出回“prompt 文本过长”）、全局排队 32 条
  （超出回“排队已满”）、每客户端排队 8 条（超出回“该客户端排队已满”）；
  server 的事件队列 `hub->events` 上限 4096 条（主循环处理不过来 + 客户端
  狂发命令时断开该连接）；`shutdown` 的排空写队列用 1.5 秒短超时（不把
  主循环 join 卡 30 秒）；
- **客户端去重与跟随**：`prompt` 可带 `client_msg_id`，server 广播的
  `queued_message`（直接执行与排队放行两条路径）回带同一个 id；窗口本地
  已经记过这条用户消息就按 id 跳过（不再依赖文本匹配），别的窗口/客户端
  的消息照常显示成“你”的条目。`session` 推送到达时如果窗口还在 `busy_`
  （`state busy=false` 还没到），记住它并在空闲时补切；
- **连接断开通知**：server 退出或 ssh 中断时，客户端 `RemoteSessionLink`
  向窗口推一条 `link_closed`（reader EOF 与 `send` 写失败共用，只通知
  一次）：窗口清掉忙碌状态、状态栏显示“远端会话连接已断开”并写入一条错误
  条目（不自动重连，重开窗口即可）；此后窗口拒绝发送/切换/停止等操作
  （`send_wish`/`cancel_current_turn`/`new_conversation`/`open_conversation`
  检查 `remote_link_closed_`，状态显示“远端会话连接已断开，无法发送”），
  `send_remote_command` 写失败也会把窗口标为断开；`RemoteSessionLink::send`
  用 `poll(POLLOUT, 5s)` + ≤4096 字节分块写，僵死的 ssh 不会阻塞窗口主线程；
- **后台任务**：`host.select`（ssh 隧道、environment/hello 探测）、
  `session.export`（导出 + 写盘）与 `session.entries`（读条目 + 解析 JSON）
  在后台线程执行，完成后把收尾工作 post 回主循环再应用/回复，主循环期间
  照常响应其它客户端的命令；同一时间只允许一个 `host.select`；客户端编号
  在断开后回收复用（重连拿回 `B`/`C`）。
- 远程会话客户端窗口看到别的客户端驱动的回合事件时，也会把自身 `busy_`
  置为忙碌并跟随显示（状态“景正在思考（HOST）…”），此时在本窗口输入会走
  “已排队”路径并显示被锁定的提示。

`rpc-server.sock` 权限是 0600 且 accept 时校验 `SO_PEERCRED` 同 uid：同一
系统用户下的其它进程也能连接并驱动会话（同 uid 视为同一用户的全权），
需要更强隔离时应在不同的 Unix 用户下运行 server。

#### 无界面服务端（--headless，systemd 用户单元）

`libliui_jing --mode rpc --serve --headless` 是无人值守的远程会话 server：

- 不把 stdin/stdout 当客户端：`--headless` 只允许与 `--mode rpc --serve`
  一起用（否则 rc 2），不创建 stdin/stdout 客户端 `A`，stdin 是 /dev/null、
  systemd 里也能跑；客户端全部通过 `rpc-server.sock` 接入，没有客户端时
  继续等待（不再因为 stdin EOF 退出）；编号从 `A` 开始分配（第一个连上的
  客户端是 `A`，第二个 `B`……）；
- 仍然是同一个 `jing-host-rpc-server.lock` + `<state>/rpc-server.sock`
  （0600、SO_PEERCRED 同 uid）：`libliui_jing --remote-session HOST` 经 ssh
  执行的 `libliui_jing --mode rpc --serve` 拿不到锁时会自动中继到这个守护
  进程（成为普通客户端），所以远端窗口/多客户端/会话锁/排队/`state` 推送
  等行为与之前完全一致；再次直接启动 `--serve --headless` 会因为锁被占用
  而报“已在运行”（rc 3），不会中继；
- 不需要 GUI / Wayland：`--mode rpc` 在创建 libliui Application 之前就
  返回，环境里没有 `WAYLAND_DISPLAY` 也能跑，景窗口不用打开；同一状态目录
  的本地景窗口（`jing.lock`）与守护进程（`jing-host-rpc-server.lock`）可以
  并存（共享会话/设置/DeepSeek 凭据，与 `--serve` 共享状态目录的规则一致）；
- **本机窗口自动当守护进程的客户端（单一写入者）**：普通本地窗口（没有
  `--remote-session`/`--unix-host`）启动时若检测到 `rpc-server` 锁被占用
  （即本机守护进程在跑），不再自己直写状态目录，而是和远程会话走同一条
  客户端路径：启动 `/proc/self/exe --mode rpc --serve` 子进程（拿不到锁→
  自动中继进 `rpc-server.sock`）当 transport，窗口镜像显示守护进程的会话，
  标题 `景 · 本机服务端 · 实现愿望的窗口`、`jing.window` description
  `实现愿望的窗口 · 本机服务端`，镜像库在 `<state>/remote/local-daemon/`；
  消息/审批/停止/新建/切换都经守护进程，会话锁/排队/`state` 推送对它同样
  生效。没有守护进程时窗口仍是本地直写（原行为）；守护进程之后才启动的话，
  已开着的直写窗口仍要在重启窗口后才切到客户端模式（避免双写者产生历史分叉，
  但即便双写，`session_state.history_version` 的 CAS 与冲突合并也不会让任一方
  新追加的模型历史消息被静默覆盖丢失）。
- 同一状态目录同时有两个**直写**者（例如守护进程 + 一个 `--mode rpc`
  进程，或两个 `--mode rpc` 进程）也安全：`SessionStore::append`/
  `append_to` 在 `BEGIN IMMEDIATE` 事务内用 `MAX(seq)+1` 分配事件序号，
  不会因为各自内存里的 `next_entry_id_` 过期而撞 `UNIQUE(session_id, seq)`
  丢条目；模型 `agent` 历史自 `ARCH-6` 起采用**版本化 CAS 乐观锁与冲突合并**（见下条），
  不再后写盲覆盖，但仍推荐优先保持单一写入者避免分叉合并；
- 客户端全部断开时若还有回合在跑：已没人能审批/停止它，守护进程会把这个
  回合停掉（取消并保存历史）、清空会话锁（`lock_owner` 为空），然后继续等
  新客户端；单个客户端 `shutdown` 只移除它自己，不退出守护进程（`--serve`
  不带 `--headless` 时仍是最后一个客户端离开就退出）；
- SIGTERM/SIGINT 优雅退出：`--serve` 进程在创建任何线程之前就屏蔽这两个
  信号（子线程继承屏蔽字），由 sigwait 线程转成主循环的终止请求，走统一
  清理（停回合、关 listener、join 线程、删除 `rpc-server.sock`），所以
  `systemctl stop` 是干净收尾（退出码 0）；
- 用户单元 `contrib/systemd/libliui-jing-rpc.service`（`libliui-jing` 包
  安装到 `/usr/lib/systemd/user/libliui-jing-rpc.service`），
  `ExecStart=/usr/bin/libliui_jing --mode rpc --serve --headless`，
  `RestartPreventExitStatus=3`（锁被另一个进程占着时退出码 3 不循环重启）：
  部署/开机自启需要两步——

  ```sh
  loginctl enable-linger "$USER"                       # 开机未登录也启动用户实例
  systemctl --user enable --now libliui-jing-rpc.service
  ```

  没有 `enable-linger` 时，用户 systemd 实例只在登录（桌面/ssh 会话）后
  才运行：重启机器后没人登录就不会启动守护进程，注销时用户实例退出也会把
  服务一起停掉。`journalctl --user -u libliui-jing-rpc` 看日志。**包升级后**
  已在跑的守护进程还是旧二进制：`pacman -U` 之后执行

  ```sh
  systemctl --user daemon-reload        # unit 文件变了才有提示，一并做无妨
  systemctl --user restart libliui-jing-rpc.service
  ```

  （`libliui-unixd.service` 不再绑定 `graphical-session.target`，同样
  `WantedBy=default.target` 在无桌面/注销后继续可用。）
- 本机直接跑 `--mode rpc` 脚本时：若本地景窗口正开着（占用 `jing.lock`），
  不带 `--serve` 的 `libliui_jing --mode rpc` 会以 rc 3 退出（单实例锁），
  此时改用 `libliui_jing --mode rpc --serve`（拿不到 rpc-server 锁→自动
  中继进守护进程）或直接当本地客户端；没有景窗口/守护进程时 `--mode rpc`
  正常直写。

目标主机需要有模型凭据（DeepSeek 账号登录状态或 `JING_API_KEY` 等环境变量）
与已安装的 `libliui_jing`；ssh 登录用户需要能免密（或用户自己的 ssh 配置/
agent 可用），因为客户端用 `BatchMode` 风格的 `ssh -T` 直接 exec。

窗口模式仍保留 `--unix-host NAME`（工具转发，会话在本机）用于特殊场景；远程
主机验证推荐用上面的远程会话。

## 13. JSONL/RPC 模式

`libliui_jing --mode rpc` 是会话级编程接口：没有 Wayland 窗口，stdin 读取
JSONL 命令，stdout 写入 JSONL 事件、响应和审批请求；它复用 Agent 循环、SQLite
会话、DeepSeek 凭据、压缩与工具审批，不另建一套模型运行时。RPC 模式中的
运行中的 `prompt` 先进入 Agent 队列，被消费时通过 `queued_message` 写入会话
用户条目；`assistant_message`/工具结果/压缩会写回 SQLite，`turn_finished`
保存 Agent 历史。`abort` 中断当前回合并返回未消费的排队消息，`turn_cancelled`
记录中止；`session.fork`/`session.fork_from`/`session.export` 与窗口模式共用
同一套存储实现。
RPC 模式与窗口模式使用同一套远端接线：指定 `--unix-socket` 时
`shell`/`shell_tty` 走远端 session、`fs_*` 走远端文件 provider、系统提示词
取远端 `environment`，并且 `operations` 记录远端执行主机归因。

### 13.1 命令、事件与载荷字段对照表（`rpc_messages.hpp` 单一真源）

服务端与客户端（含 stdin/stdout JSONL、`--serve` 多客户端 `rpc-server.sock`、窗口客户端与
`--remote-session`）共用 `examples/jing/rpc_messages.hpp` 中的常量与编解码辅助函数。
**修改协议命令、事件名或载荷字段时必须同步修改 `rpc_messages.hpp` 与本表。**
常量集中在 `jing::rpcmsg` 命名空间，值与下表线上字符串逐字节一致。

**RPC 线协议版本与强校验**：景 RPC 当前协议版本串为 **`libliui-jing-rpc/2`**（常量 `kRpcProtocol`）。
`make_command` 与 `encode_prompt` 自动在请求帧携带 `"protocol": "libliui-jing-rpc/2"`。
服务端对**显式携带** `protocol` 字段的命令一律强校验：不是字符串或不等于 `libliui-jing-rpc/2` 时（含旧 `/1` 或 `/0.1`），
**在执行任何命令前拒绝**，返回 `{"type":"response","id":...,"ok":false,"code":"protocol_mismatch","error":...,"expected_protocol":"libliui-jing-rpc/2"}`。
`hello` 命令额外强制要求必须携带 `protocol` 且匹配。未显式携带 `protocol` 的其它旧式命令帧按当前唯一协议处理。

**`/2` 相对 `/1` 的破坏性语义变更（R1 显式归属窄门收口）**：
- **每连接独立视图 `viewing_sid`**：每个 RPC 连接（含 `hello` 初始化为当时默认会话）持有自己的 `viewing_sid`；`prompt`/`get_state`/`abort`/`compact`/`settings.set`/`session.entries`/`session.export` 省略 `session_id` 时回退到**本连接的 `viewing_sid`** 而非全局 `store.current_id_`（`session.entries`/`session.export` 在主线程先捕获固定目标 sid 再进后台线程，消除跨连接 TOCTOU）。
- **`session.open` / `session.new` 新增可选 `target`**：默认 `"self"` 只切换**本连接**的 `viewing_sid`，不修改共享 `store.current_id_`、不广播 `"session"` 帧劫持其它客户端或宿主 GUI；显式 `"host_ui"` 才切宿主共享视图并广播 `"session"`（供远端 GUI 窗口 `mirror_store` 同步；景远端 GUI 窗口自身发 RPC 时内部已显式传 `"host_ui"`）。
- **`session.fork` / `session.fork_from` 显式源与 `open`**：源会话取可选 `source_session_id`（或 `session_id`），缺省取本连接 `viewing_sid`；`open` 在 RPC 默认 `false`（纯创建分支，不改本连接 `viewing_sid` 也不改共享视图），`open:true` 时默认只切本连接视图（`target:"host_ui"` 才同步切共享视图）。底层走纯显式 `SessionStore::fork_session_at`，`parent_id` 恒为真实源 sid，忙闲与 checkpoint 均按源会话判定。
- **`settings.set` 显式 sid 写入修复**：写入 `set_session_settings_for(set_sid, ...)` 指定目标会话行，不再串写全局 `current_id_`；新增可选 `workspace_root`（存 `app_settings` KV 键 `workspace_root:<sid>`，schema 保持 5）。

信封帧类型（`type` 字段，`kType*` 常量）：

| `type` 值 | 常量 | 方向 | 说明与载荷 |
|---|---|---|---|
| `response` | `kTypeResponse` | S → C | `encode_response`：`id`、`ok`；`ok=true` 时带 `data`，`ok=false` 时带 `error` 字符串 |
| `event` | `kTypeEvent` | S → C | Agent/状态事件流；标准事件用 `encode_event` 生成 `event`、`title`、`text`（部分事件追加 `call_id` 等字段） |
| `approval_request` | `kTypeApprovalRequest` | S → C | `encode_approval_request`：`command`（待审批命令说明）+ M2 起 `request_id`、`session_id` |
| `question_request` | `kTypeQuestionRequest` | S → C | `encode_question_request`：`question` 对象 + M2 起 `request_id`、`session_id` |
| `state` | `kTypeState` | S → C | 平铺字段推送：`busy`、`lock_owner`、`mine`、`queued`、`session_id`、`title`、`model` 等 |
| `session` | `kTypeSession` | S → C | 会话列表/当前会话变更推送 |
| `link_closed` | `kTypeLinkClosed` | 客户端本地合成 | `encode_link_closed`：reader EOF 或发送失败时通知宿主连接已断开（不发给服务端） |

命令（`type` 字段为 `kCmd*` 常量，方向均为 C → S；除注明异步事件外均回 `response`）：

| 命令 `type` | `rpc_messages.hpp` 常量 | 关键字段（必填 / 可选与默认） | 编码 / 解码辅助 |
|---|---|---|---|
| `hello` | `kCmdHello` | `protocol`（**必填** string，必须等于 `libliui-jing-rpc/2`）。成功回 `{protocol, session_id, name}`（`session_id` 为本连接初始 `viewing_sid`）；缺失或版本不符回 `ok:false`（`code:"protocol_mismatch"`、顶层 `expected_protocol`） | `make_command(kCmdHello)` |
| `prompt` | `kCmdPrompt` | `text`（必填 string）；`client_msg_id`（可选 string，**M3 起服务端按 SessionInbox 幂等去重：TTL 内同 client_msg_id 重发返回首次回执并带 deduplicated:true，绝不重复入队**）；`session_id`（M1 起可选 string：显式指定目标归属会话，必须已存在，否则 `ok:false` 不执行）；`protocol`（可选，携带即强校验）；`intent`（M3 可选：`steer` 或 `next_turn`，未传时 owner 回合中插话默认 steer、其它外部消息默认 next_turn）；图片附件 `images`/`file_path` 等由宿主处理。直接执行成功回 `{accepted:true, session_id}`；显式指定非当前视图 sid 且服务端空闲时**记入该 sid 的待执行队列**回 `{accepted:true, queued:true, session_id, position}`（不偷用视图 `current_id()`）；并发锁定排队保持原有回执 | `encode_prompt` / `decode_prompt`（后两者均支持可选 `session_id` 参数） |
| `abort` | `kCmdAbort` | 无必填字段；`session_id`（可选，`/2` 起省略时取本连接 `viewing_sid`） | `make_command` |
| `approval` | `kCmdApproval` | `allow`（可选 bool，默认 `false`）；`request_id`（M2：**非 owner 代答或存在多条 pending 时必填**，须对应真实未决的审批项） | `encode_approval` / `decode_approval_allow` |
| `question` | `kCmdQuestion` | `skipped`（默认 `false`）、`selected`、`text`（可选 string）；`request_id`（M2：非 owner 或多条 pending 时必填） | `encode_question` / `decode_question` |
| `compact` | `kCmdCompact` | 无必填字段；`session_id`（可选，`/2` 起省略时取本连接 `viewing_sid`） | `make_command` |
| `get_state` | `kCmdGetState` | 无必填字段（`session_id` 可选，缺省取本连接 `viewing_sid`），回 `data` 状态快照（含目标会话 `title`/`model`/`permission_mode`、`approval_pending`/`question_pending` 与 `pending_modals`） | `make_command` |
| `settings.set` | `kCmdSettingsSet` | `model` / `reasoning_effort` / `permission_mode` / `web_chat_mode` / `workspace_root` 及 R2 会话级超时键 `model_first_byte_timeout_ms`（1..3600000）/ `model_stream_idle_timeout_ms`（1..3600000）/ `model_retry_backoff_ms`（0..600000）/ `model_retry_max_backoff_ms`（1..600000）（均可选，响应返回生效值，存 `app_settings` KV `<key>:<sid>`）；`session_id`（可选，缺省取本连接 `viewing_sid`）：按目标 sid 显式读写 `session_settings`；`workspace_root` 写 `app_settings` 键 `workspace_root:<sid>` 并热更新该会话槽位 cwd（不改进程 cwd），响应含 `session_id` 与 `workspace_root` | 常量直构 |
| `session.new` / `session.open` | `kCmdSessionNew` / `kCmdSessionOpen` | `session.open` 需 `session_id`；`session.new` 无必填（M5 起可选 `workspace_mode:"worktree"` 及 `source_repo`/`base_ref`/`include_uncommitted`/`env_links`，创建后立即开启隔离 worktree，响应含 `workspace` 子对象）；两者可选 `target`（`/2` 起默认 `"self"` 只切本连接 `viewing_sid` 不广播，`"host_ui"` 切共享视图并广播 `"session"`），回 `{id, title, session_id, viewing_sid, target}` | `make_command` / `encode_session_open` |
| `session.fork` / `session.fork_from` | `kCmdSessionFork` / `kCmdSessionForkFrom` | `fork_from` 需 `entry_seq`；可选 `source_session_id`（或 `session_id` 作源，缺省取本连接 `viewing_sid`）与可选 `open`（RPC 默认 `false` 不切换视图；`true` 打开，`target:"host_ui"` 同步切共享视图），回 `{id, title, source_session_id, parent_id, session_id, viewing_sid, opened}`（`fork_from` 带 `prefill`）。**LAP `command` `session.fork`/`fork_from`**：`args` 可选 `session_id`（源）与 `open`（LAP 默认 `true` 在本窗口打开并预填输入框，`false` 纯后台分叉不动 UI），`describe` 已声明对应 `arguments_json` | 常量直构 |
| `session.workspace` | `kCmdSessionWorkspace` | M5 薄 worktree 原语：`session_id`（可选，缺省本连接 `viewing_sid`）；纯查询不传 `workspace_mode`/`cleanup`（可选 `export_patch:true` 生成 patch 返回 `patch_path`）；开启隔离传 `workspace_mode:"worktree"` 及可选 `source_repo`（非 git 报错）、`base_ref`（默认 HEAD）、`include_uncommitted`（默认 false）、`env_links`（默认 []）；切回共享传 `workspace_mode:"shared"`；清理传 `cleanup:true` 与可选 `force`。**LAP `command` `session.workspace`** `args` 同语义 | 常量直构 |
| `session.export` | `kCmdSessionExport` | 可选 `session_id`（缺省取本连接 `viewing_sid`，主线程固定目标后后台导出），回 `{jsonl, html}` | 常量直构 |
| `session.list` | `kCmdSessionList` | 无必填字段，回会话摘要列表 | `make_command` |
| `session.entries` | `kCmdSessionEntries` | `session_id`（可选 string，省略时取本连接 `viewing_sid` 并在主线程捕获固定目标后后台读取）、`after_seq`（默认 0）、`limit`（默认 2000；0 或 >10000 统一归一化为 2000） | `encode_session_entries` / `decode_session_entries`（共用 `normalize_session_entries_limit`） |
| `artifact.read` | `kCmdArtifactRead` | `artifact_id`（必填）、`offset`（默认 0）、`max_bytes`（默认 1 MiB；0 或 >16 MiB 统一钳制到 16 MiB） | `encode_artifact_read` / `decode_artifact_read`（共用 `normalize_artifact_read_bytes`） |
| `host.list` / `host.add` / `host.remove` / `host.default` / `host.select` | `kCmdHostList` / `kCmdHostAdd` / `kCmdHostRemove` / `kCmdHostDefault` / `kCmdHostSelect` | 远端主机管理参数（名称、地址、默认标记等） | 常量直构 |
| `shutdown` | `kCmdShutdown` | 无必填字段 | `make_command` |

**R1 存储与工作目录/文件写并发原语（零 schema/零公共 C ABI 变更）**：
- `SessionStore::create_new_for` 与 `fork_session_at(source_sid, entry_seq_opt, switch_view, out_id, out_prefill)` 为纯显式 sid 接口：内部仅写目标新会话行的 SQL / `append_to_seq` / `save_user_checkpoint_for` / `save_agent_history_for` / `session_settings`，不触碰 `current_id_` 内存；`switch_view=true` 时才在末尾调 `switch_to`。
- 会话级工作目录存 `app_settings` KV `workspace_root:<sid>`，`settings_factory` 建槽时从只读连接读取；本地 `shell` 子进程统一以 `cd '<会话workspace_root>' && (...)` 锚定执行（不再依赖进程全局 cwd），台账 `job->command` 保留原始命令文本不变。
- `fs_open` 响应新增 `hash`（全文件内容 hash 的 16 位 hex）；`fs_write` 与 `fs_edit` 新增可选 `expected_hash`（同一全文件 hash）与 `expected_mtime_ns`（`stat.mtime_ns`）乐观并发末检：不符时拒绝写入并返回 JSON `{"ok":false,"code":"file_changed_since_read","current_hash":...,"stat":{...}}`，`fs_write` 的 CAS 校验与 `pwrite` 在 `lock_path` 跨进程锁内执行；写成功响应返回新 `hash` 与 `stat`，可直接链式回传。

**R2 诚实超时与确定性参数面（长期禁止半虚拟时钟，零 schema/零公共 C ABI 变更）**：
- 4 个模型超时/退避参数按「会话 `<key>:<sid>` 键 > 全局 `<key>` 键 > 默认/env」优先级从 `app_settings` KV 读取（整数毫秒，越界忽略）；槽位每次回合起跑前在 `SessionRuntime::refresh_timeout_overrides_now()` 统一刷新 `SessionRuntime::settings_`（模型桥闭包引用）与 `Agent.settings_`（`ModelRunner` 引用），因此 `settings.set` 热改与正式快照注入下一回合均自动生效，时钟本身保持真实 `steady_clock` 不被冻结或缩放。
- `tests/testkit/fake_model.py` 的 `FakeModelServer` 响应 spec 支持 `first_byte_delay_ms`（写响应头前真实延迟，触发真实首字节超时）、`drop_after_chunks`（等价于 `abort_after_chunks` 并强制 TCP RST，截掉 `finish_reason`/`usage`，不计入 `completed_requests`），原有 `status`/`headers`（如 429 + `Retry-After`）、`chunk_delay_ms` 可组合使用。
- 复现包（`tests/testkit/repro_pack.py`）`record_repro(..., session_timeout_settings={...})` 录制时把超时覆盖写入临时会话并落进 `meta.json` 的 `session_timeouts`（附带 `timeout_clock_mode: "real_wall_clock_ms"`）；`replay_repro` 自动读取注入回放环境，支持 `timeout_scale` 比例缩放与步骤级 `{"set_timeout_settings": {...}}` 覆盖，回放结果返回 `applied_timeouts`。

**M5 薄 `git worktree` 可选隔离原语（默认 `shared` 不变，不做自动合并）**：
- 独立模块 `examples/jing/session_workspace.cpp`（纯显式 `session_id`）；状态全部存 `app_settings` KV（`workspace_mode:<sid>`、`worktree_path:<sid>`、`worktree_branch:<sid>`、`worktree_base:<sid>`、`worktree_source_repo:<sid>`），schema 保持 5、零公共 C ABI 变更、景 RPC 保持 `libliui-jing-rpc/2`。
- 路径与分支：worktree 放在源仓库**同级外部目录** `<repo父>/.jing-worktrees/<仓库名>-<token>`（绝不放仓库内污染 `git status`，也不放 `/tmp`），分支统一 `jing/session-<token>`（每会话独立新分支，规避同分支多 worktree checkout 限制）。已绑定会话重复开启幂等复用（返回 `reused:true`）；若显式传与已绑定源不同的 `source_repo` 明确报错提示先清理，不静默忽略。
- 隔离生效链：`enable_worktree` 把会话 `workspace_root:<sid>` 写为 worktree 路径，并热更新槽位 `settings_.workspace_root`（新建槽由 `settings_factory` 自动读入）。槽位的 shell cwd、`within_workspace` 文件写范围和 Landlock `workspace_write` 沙箱授权根全部落在该 worktree 上（写主仓库在 `workspace_write` 权限下算工作区外需审批）。
- 诚实报告与环境：`base_dirty`/`base_dirty_files` 如实报告源仓库未提交改动未默认带入；`include_uncommitted:true` 时用 `git diff HEAD` patch `git apply` 带入（apply 失败明确报错返回，不静默忽略）；`env_links` 只接受简单名称白名单且仅显式指定才软链，`build*` 构建目录永不自动复制或软链。git 子进程用 `posix_spawnp` argv 直接执行（不经 shell 防注入），带 `-c core.hooksPath=/dev/null`、`credential.helper=`、`--no-pager` 等安全参数，stdout/stderr 分离收集防死锁。
- 交付与回收：查询返回 `branch`/`base_commit`/`head_commit`/`dirty_files`/`untracked_files`/`commits_ahead`；`export_patch:true` 把相对 `base_commit` 的已跟踪改动写入 `exports/<sid>-worktree.patch`（未跟踪新文件在 `untracked_files` 单列不混入 diff），由上层/模型自行 `git apply` 或解冲突。worktree 不随 30 分钟槽位空闲回收或会话关闭自动删除；`cleanup:true` 检查 `git status --porcelain` 与是否已合并进源仓库 HEAD，有未保存工作时**保护性返回 `ok:true, cleaned:false, refused:true` 及完整明细**（不丢明细），`force:true` 才强制 `git worktree remove` 并删除 `jing/session-*` 分支；清理后会话 `workspace_mode` 回 `shared`、`workspace_root` 和槽位 cwd 恢复指向源仓库。

常用 `type == "event"` 事件的 `event` 字段名常量：`kEventError`（`"error"`）、
`kEventTurnFinished`（`"turn_finished"`）、`kEventTimerFired`（`"timer_fired"`）、
`kEventQueuedMessage`（`"queued_message"`）；其它模型/工具/压缩事件名由 `rpc_event_name` 映射。
字段读取辅助 `read_string`/`read_bool`/`read_u64` 在字段类型不符时回退默认值而不抛 `type_error`
（例如 `prompt.text` 传非字符串时走 `decode_prompt` 校验返回干净的“prompt 需要字符串 text”错误信封）。

**审批与提问分槽、TTL 与留痕（M2 已落地）**：
- **按 `request_id` 分槽**：RPC 端由 `RpcModalRegistry`（`examples/jing/rpc_modal_registry.hpp`）以 `map<request_id, Slot>` 统一管理审批与提问（替代原进程单槽），各回合只等待自己 `request_id` 的条件变量。审批与提问请求通过广播发送（带 `request_id`、`session_id`），`get_state` 返回 `pending_modals` 列表供后接入客户端同步。
- **应答身份与豁免**：owner 应答在「该类型全局仅 1 条 pending 且请求方就是回合 owner」时可省略 `request_id`；**非 owner 应答必须携带真实存在、类型匹配的 `request_id`** 才能绕过会话锁门禁并应答（错 id / 不存在 / 多 pending 无 id 一律回 `ok:false` 且不消费原请求）。
- **强制 `answered_by` 留痕**：允许协作代答，但服务端强制把真实应答连接标识记入 `answered_by`（并标记 `delegated`），随应答响应、广播 `approval_resolved` 事件和会话 SQL `events` 系统账本落盘；超时记录 `answered_by="system:timeout"`。不允许把代答伪装成人点的。
- **TTL 超时泄压**：审批与提问统一带 TTL（默认 120000ms，环境变量 `JING_MODAL_TTL_MS` 可调，最小 50ms）。超时自动按拒绝（审批 `allow=false`）/跳过（提问 `skipped=true`）完成，写入归属会话 `approval_timeout` 事件与系统账本并广播同名事件；超时后迟到应答拒绝。abort、stop_worker、join 前与 shutdown 通过 `cancel_all` 唤醒并清理所有未决项，绝不悬挂 worker。
- **GUI 分槽队列与后台不秒拒**：GUI 用 `approval_queue_` / `question_queue_` 管理全部未决项，`ApprovalRequestState`/`QuestionRequestState` 带 `request_id`/`session_id`，`resolve_approval_by_id` 精确完成单条。后台会话审批**不再自动 false/秒拒**，只入队不弹窗打断当前前台，左栏会话行与对应 World 节点显示「待审批(n)」，切到该会话即展示其审批卡，批准只执行对应会话命令；审批卡标明来源会话标题与命令。远端推送的 `approval_request`/`question_request` 同样按 `request_id` 入队去重，不再直接覆盖 `approval_active_`，回包携带对应 `request_id`。

**执行路径显式 sid 与编译期门面（M1 已落地）**：
- RPC 事件回调、回合启动（`spawn_turn_worker` 起跑前固定 `agent->set_session_id(turn_sid)`）、历史落盘、`job_finished`/`tool_output`/`usage`/`compaction` 与维护任务统一通过 `SessionExecutionStore` 窄接口门面（`examples/jing/session_store_facades.hpp`）调用**显式 sid** 接口；`job_finished`/`tool_output` 事件 `session_id` 为空时只广播并打 WARN，**绝不回退 `store.current_id()`** 写入当前查看会话。
- `Agent` 在 `run_turn_with_media` 与 `compact_now` 入口捕获并 RAII 绑定不可变 `active_turn_sid_`，期间所有 `AgentEvent.session_id` 与 `usage_ledger` 记录均优先取它，回合中途视图切换不会串账。
- `SessionStore::record_usage_ledger` 对空 `session_id` 的记录一律**拒写并打 WARN**（绝不 fallback 到 `current_id_`）；GUI `persist_agent_history` 与压缩 worker 事件同样改显式 sid 落盘。表结构不变，`session_schema_version` 仍为 5。

**统一会话收件箱 SessionInbox（M3 已落地，废除双队列）**：
- 每会话一个 `SessionInbox`（`examples/jing/session_inbox.hpp`），统一信封 `PromptEnvelope{msg_id, session_id, text, media, intent, source, reply_target}`。旧的 RPC 私有排队队列与 `Agent` 内的纯文本 deque 存储已**物理删除**，只有一个收件箱存储真源。
- 仲裁规则：`intent=SteerNextStep` 的信封由运行中 Agent 在下一 step 边界从同一收件箱 `drain_steer` 拉取注入（不打断工具原子副作用）；`intent=NextTurn` 的信封保留在收件箱中由回合间唯一取件调度器 `pop_next_runnable` 消费启动新回合。人回合中插话默认 steer；定时器与外部 RPC 消息默认 next_turn（可用 `intent` 参数显式覆盖）。
- `Agent` 通过 `set_session_inbox` 绑定会话共享收件箱，`enqueue_message`/`take_queued_messages` 只是该收件箱的薄封装，不再另存副本。
- `client_msg_id`（或 `msg_id`）服务端幂等：基于每收件箱 LRU + TTL 在**同一把锁内**原子完成查重、容量检查、入队与写幂等表；TTL 内（即便首条已执行完毕）重发同 `client_msg_id` 返回首次受理回执并附 `deduplicated:true`，绝不重复入队。容量满返回背压 `inbox_full`（拒绝时不写幂等表，允许调用方稍后携同 key 退避重试）。
- 定时器以自身 `session_id` 封装 `source="timer"` 的 `NextTurn` 信封投递归属会话收件箱（消除 `owner_gen==0` 直接 spawn/enqueue 的偷跑侧门）。非当前会话定时器封装 `background_only=true` 信封留在归属收件箱，只在切到该会话后才被消费执行（不偷切当前前台视图）。

## 工程易错点：网络流式、模型链与工具系统（自原 AGENTS 迁入）

- **常驻 CURLM reactor 纪律**：`CURLM*` 只由 reactor 线程操作（跨线程往 `inbox_` 投 `Job` 并写 non-blocking `eventfd` 唤醒），
  **绝不跨线程 `curl_multi_add_handle/remove_handle`**，也绝不在 libcurl 回调栈里 `remove_handle`（`CURLMsg*` 字段先拷出来再 remove/getinfo）；
  不给 `curl_multi_poll` 传负 timeout（会 `CURLM_BAD_FUNCTION_ARGUMENT` 忙转）；唤醒用 `eventfd`（不依赖编译开关 `curl_multi_wakeup`）。
- **流式回调语义**：同步 `perform`/`http_stream` 的用户回调在调用者线程跑；非 2xx 响应只收错误体、绝不喂 `on_chunk`（防 429/502 文本伪装 SSE 闪进正文）；
  `on_chunk` 主动返 false 短路产生的 `CURLE_WRITE_ERROR` 归正常完成；**保留收到 `[DONE]` 立即短路结束**（不等对端 close）；
  delta 合批放在上层 `delta_coalescer.hpp`（`run_once` 后 `flush_now()`），**throttle 而非 debounce**（窗口起点固定不随新 delta 顺延）、leading 首条直发保 TTFT，
  且不要塞进底层 `perform_openai_stream`（有测试断言直连 delta 次数）。
- **SSE 与错误分类**：SSE 切行用偏移 + `memchr` 不用 O(n²) `erase`；SSE 词法快路径收齐局部变量再提交，遇 `usage`/`error`/`title`/`server_tool_*` 回退 DOM 路径；
  断流保全（保留已收纯文本、去 `tool_calls`、标 `partial_stream_preserved=true`）**严格排除用户取消与 `idle_timed_out`**（空闲超时必须保留超时失败契约）；
  候选切换只拦同 provider 的 400/401/402 盲切（`same_provider_route`），**503 切换绝不能拦**，`Retry-After` 支持秒数与 HTTP-date（封顶 120s）。
- **模型缓存与工具列表**：`reasoning_content` 按契约回传；工具列表保持确定性顺序（`ToolStore` 保留旧顺序、新工具只追加末尾、描述不带 `(vN)`）以保 DeepSeek 前缀缓存；
  工具输出统一 24K 预算（`tool_result_preview` **先判已含 `artifact_id` 再判长度**，已有 artifact 只封装 JSON 不重复 `put_artifact`）；
  自建工具审批 label 绑定工具名+脚本哈希+正文（RAII `pending_tool_approval_label_`），实现改脚本内容后旧信任自动失效；
  工具并发仅限相邻只读白名单（结果严格按 `tool_calls` 原顺序回写），写文件/shell/记忆待办/web 工具一律串行。
- **慢客户端保护**：RPC droppable 队列满先合并队尾相邻 delta（新建 `shared_ptr` 替换，不原地改共享串）再计 dropped；非 droppable 溢出踢掉慢连接是正常防 OOM 设计。
