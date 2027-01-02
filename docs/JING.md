# 景（jing）——实现愿望的窗口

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

## 9. 运行首版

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
`Icon=libliui-jing` 与窗口/托盘图标同源（见 `assets/jing-icon/`）。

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

- `jing.new_chat`、`jing.fork`、`jing.export`、`jing.settings`、
  `jing.permission`、`jing.model`、`jing.send` 是按钮，提供 `invoke` action；
  `jing.stop` 只在本回合运行中出现；
- `jing.jobs` 是右栏标题行的“作业”按钮（value `运行中/总数`，description
  列出 shell 与备份/恢复任务的 id、状态与命令，无任务时 disabled），
  `invoke` 打开/关闭
  作业面板；面板打开时出现 `jing.jobs.panel`（dialog）、
  `jing.jobs.row.<i>`（label，value 带“运行中/已结束”）与每个未结束任务的
  `jing.jobs.stop.<i>` 按钮（shell 停止、异步任务取消；`invoke` 只标记停止，
  不阻塞界面）、
  `jing.jobs.close`；面板最多显示 6 行；
- 左侧栏有 `jing.archive`“冷归档”按钮，打开 `jing.archive.panel`（青瓷分组列表弹层（双主题三级明度阶梯：浅色外灰 `bg` 内白 `elevated`，深色由弹层 `elevated` 抬升至内卡 `fill`、边框用 `surface_edge`）：
  标题+副标题与右上角关闭按钮、白卡列表按行数自适应高度）：
  显示归档会话/事件/操作数量与热库大小，并按「标题 + 条目数与时间」双行列出归档会话（不在屏幕拼接内部 ID）；
  `jing.archive.open.<i>` 打开归档会话（触发事件移回热库），另有
  `jing.archive.close`；
- 左侧栏底部有 `jing.memory`“记忆与待办”按钮，打开 `jing.memory.panel`（左右等高分组卡片并列，
  空态在各自卡片内居中，关闭按钮在右上角）：
  左栏展示最近 5 条跨会话记忆笔记（`jing.memory.note.<i>`，可删除），右栏展示当前会话
  最近 4 条待办（`jing.todo.row.<i>`，以勾选/圆圈状态标识并可切换 pending/completed）；
  数据来自 `memory_notes` 与 `session_todos`，不新增存储表；
- 左侧栏 `jing.operations`“操作账本”打开 `jing.operations.panel`，展示最近
  6 条操作记录（tool/command/workspace/cwd）；只读 shell 命令带
  `jing.operations.replay.<i>`“重放”按钮，通过 `Agent::replay_read_only_command`
  再执行一次，只允许通过只读白名单且当前设置不需要审批的命令，不写入新的
  操作账本行；重放使用当前工作区/权限，不恢复历史 cwd；其他命令不提供重放；
- `jing.sessions` 是会话列表分组，子节点 `jing.session.<id>` 提供 `invoke`
  action 打开会话并带当前会话的 `selected` 状态；搜索激活时改为
  `jing.search_results` 与 `jing.search_result.<session_id>.<seq>`；
- `jing.permission_menu` / `jing.model_menu` 只在菜单打开时出现，子项
  `jing.permission.<mode>`、`jing.model_option.<model>`、
  `jing.effort_option.<effort>` 用 `invoke` 选择模式；
- `jing.settings_panel`（role `dialog`）和
  `jing.settings.tab.<account|workspace|hosts|backup|recovery>` 与
  `jing.settings.hosts.item.<index>`
  只在设置面板打开时出现；面板本身提供 `close` action，页签提供 `invoke`；
- 新增命令 `permission.set`（`mode`）与 `model.set`（`model`、`effort`），
  便于外部 Agent 直接设置而不依赖菜单打开状态；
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

## 10. 界面、会话与实时系统流

![景的浅色三栏组件化界面](images/jing-ui-three-pane.png)

浅色主题下用户消息圆角卡片、思考过程折叠卡片、代码块圆角头部栏与右栏终端卡片同屏呈现（`FE-12` 实拍于真实 KWin Wayland）：

![景的深色主题界面](images/jing-ui-dark.png)

深色主题同样基于景的 `ThemeSet` 统一配色；窄窗口配合右栏一键折叠可将空间全部留给对话阅读：

![景的窄窗与右栏折叠态](images/jing-ui-narrow-folded.png)

上图来自 `--screenshot` 的窗口内容抓帧；标题栏等窗口装饰由服务端合成器绘制，
不在 `Window::capture_next` 的内容帧内。示例会话使用本地测试数据。

界面结构：

- 默认使用 `ThemeKind::light`；
- 窗口请求服务端装饰（`DecorationMode::server_side`），由合成器显示标题栏；
  窗口以 `set_app_id("libliui-jing")` 与 `set_icon_name("libliui-jing")`
  进入桌面，与 `.desktop` 的 `Icon=libliui-jing` 共用同一套图标；
- 应用图标：`examples/jing-icon` 用公开 Canvas API 在真实 Wayland 窗口帧里
  画“离卦之窗”图标（夜水色圆角窗形底、暖色火光径向晕、细窗框、离卦 ☲
  火色渐变与柔光、底部坎水线），`Window::capture_next` 回读，
  `libliui_desktop_encode_bgra8` 导出 `assets/jing-icon/libliui-jing-<N>.png`
  （16/22/24/32/48/64/96/128/256/512）；`scripts/render-jing-icons.sh`
  重新生成，`scripts/install-jing-icon.sh` 安装到
  `$XDG_DATA_HOME/icons/hicolor/<N>x<N>/apps/libliui-jing.png`；
  托盘的 64/32/22 `IconPixmap` 回退直接解码内嵌的同一套 PNG，桌面入口、
  窗口图标与托盘不再依赖临时绘制的占位图；
- 三栏占满整个窗口，不再使用外圈卡片和栏间空隙；栏间用 1px 细线隔离，
  标题区也用同一条水平细线与内容分开；
- 三栏之间支持 `Splitter` 拖拽调宽（双击把手恢复默认宽度，宽度偏好持久化到 `app_settings`，窗口拉窄时临时收缩不覆盖偏好）；右栏支持标题行 `chevron` 按钮或 World 节点 `jing.right.collapse` **一键折叠/展开**（折叠后右栏宽度归零、中栏自动占满空间，窗口右上角显示带底色 `chevron-left` 展开按钮；折叠状态存 `app_settings.right_collapsed`）；
  右栏标题行下方带 `ui::Segmented` 分段控件，在 **“终端卡片”**（默认）与 **“实时流”**（原始系统 I/O 流）之间切换；中间会话列最大 880px，
  输入卡最大 912px，二者共享同一条居中轴，窗口全屏时保持 DSH 式阅读宽度；
- 中间栏不再有“聊天/轨迹”页签；聊天、推理过程、目标条带和右侧系统控制流
  分栏承载原来轨迹页签的内容，启动后不再需要切换视图；
- 会话级目标存在时，中间栏顶部显示高 58px 圆角白卡目标条带：左侧状态小圆点 + 「目标」正文 label + 状态 `Badge`（进行中 accent / 已阻塞 danger / 已暂停与已完成 neutral）+ 弱色 caption 轮次，副标题为按可用像素宽截断的 caption 目标描述，
  右侧同高 28px 垂直居中排布“暂停/继续”（secondary）与“清除”（ghost）按钮；退出当前回合时 stop 会把 active 目标暂停，避免
  自动续轮绕过用户停止；
- 输入卡为**圆角卡片容器 + 无框自适应多行输入 + 底部集成工具行**（`FE-05`）：
  整张圆角卡片（12px 青瓷微圆角）承载聚焦主题色描边，内部输入区透明无内框；多行高度按 `ui::TextLayout`
  折行数自动在 **1～8 行**间增长（空态约 100px 紧凑总高，超出 8 行内部滚动），每次帧前按当前面板宽度
  重新测量行数，因此拖拽左右分栏或缩放窗口时高度实时自适应不冻结，发送清空后自动回落到 1 行最小高度；
  底部集成工具行固定单行不折行（高 30px，契约顺序左起紧凑排列：“控制”按钮、权限 `menu_button`（锁图标）、模型 `menu_button`
  （sparkles 图标）——三个辅助按钮平时统一 `ghost` 单色低噪音风格，菜单打开或 `full_access` 放权态切 `tonal` 轻高亮；
  最右侧为固定 80×30 的“发送/停止”统一主按钮，带 `send`/`square` 图标，busy 切换尺寸不变）；
  模型与权限按钮宽度按 `sync_composer_metrics` 帧首实测 label 像素宽 + 72 紧凑收缩（上限钳制），按钮内容由应用层
  `draw_tracked_menu_button` 左对齐绘制（icon 在 `x+12`、文字在 `x+34`、文字宽恒为 `rect.width - 68` 截断、chevron 固定在右侧 `x+width-26`），
  保证任意长度下文字与 chevron 恒留 8px 净距且绘制/点击命中/World bounds 共用同一 `LayoutSnapshot.toolbar` 矩形；
  卡片下方页脚精简为左侧弱色 `Enter 发送 · Shift+Enter 换行`（busy 时 `Enter 追加排队`）与右侧上下文占用，距窗口底边留有舒适呼吸空间；
- Composer 多行滚动与翻阅（第 26 批）：输入超过 8 行（`composer_max_lines`）封顶时，文本区右缘内侧自动绘制 4px 纵向细滚动条滑块（CPU 预混不透明灰阶色，与文字右界留 3px 净距、不改变折行宽度；轨道/热区由 `input_scrollbar_track_rect` / `input_scrollbar_hit_rect` 纯函数驱动绘制与命中同源），支持点击轨道按比例跳转与拖拽滑块；鼠标滚轮在文本区按标准 3 行步进翻阅并收敛到 `[0, max_scroll]`，翻阅期间挂起「光标强制拉回视野」，一旦输入文字、删除或移动光标立即恢复 caret 跟随，失焦后重置。
- 助手最终消息使用公共 Markdown 渲染器（`include/libliui/ui/markdown.hpp`，
  B-758 起由 vendored md4c 0.6 解析；景的 `main.cpp` 直接使用公共 API，并
  通过本地 helper 注入 `jing-copy-code:` 回调）：CommonMark/GFM 的
  ATX/Setext 标题、段落与软/硬换行、一体式圆角代码卡（连续紧贴的头栏与代码体合并绘制一张 8px 圆角细边外卡，头栏为语言标签 + `· 复制` 弱灰无下划线链接，下方紧贴等宽代码主体）、引用块（左侧 3px 圆角竖条读主题自定义色 `quote_bar`（景设浅 `#8BBDB7`/深 `#467A74` 柔和青瓷，外部默认主题回退原 `LINE`），字色 `text_dim` 保持安静克制）、嵌套无序/有序/任务列表、分隔线（1px 圆角 0 细线读主题自定义色 `rule_line`，景设浅 `#D8E2E8`/深 `#2C3843`，默认主题回退 `LINE`）、GFM 表格
  （结构化表格 `ui::DocumentTable`：8px 圆角细边框、表头 `fill` 底色加粗正文色、偶数数据行预混不透明斑马纹、行内边距 `pad_x=10`/`pad_y=6`、保留列对齐/合并与单元格内行内 run）、转义/实体、行内代码 span（圆润胶囊：景主题 `inline_code_bg` 浅 `#D8E4EA`/深 `#2E3C48` 底 + 青瓷 `accent` 等宽字色，`pad_x=4`/`pad_y=1.5` 圆角 4px 仅作用于绘制背景不影响排版宽高与折行；未提供该自定义 token 的外部应用回退原 `FILL` 行为）、
  粗体/斜体/粗斜体/删除线、内联/引用式/折叠式/快捷链接、图片（alt+链接
  回退，不加载网络图片）、自动链接；原始 HTML 禁用并按字面文本显示；
  任务列表项只读配色（景层 `polish_entry_code_headers` 原地改 `color` 不动文本与标志：`☑` 已完成项前缀青瓷 `accent` + 正文 `text_dim` 弱化，未完成的 `☐` 前缀 `text_dim` + 正文 `text` 保持深色，含链接与行内代码的正文 run 不覆盖）、标题垂直节奏分层（H1/H2 `before=14/after=5`、H3 `before=12/after=4`、H4 `before=10/after=3`，分节上方间距明显大于段落间距）；用户消息、推理过程和 shell 输出仍按纯文本（保留原有 ``` 围栏的简单
  处理，这是当前有意决定）；
- 空态视觉层级统一：中栏会话为空时在视口中上部绘制欢迎引导区（`accent_soft` 52×52 圆角徽章 + `sparkles` 青瓷图标、主标题「今天想做点什么？」、原副标题「说出你的愿望，景会在这里推理并回答。」、宽≥540 且高≥360 时追加三个 `fill` 扁平信息块「编写与修改 / 执行与调试 / 检索与阅读」配 `square-pen`/`keyboard`/`search` 图标，纯展示无按钮描边且不可滚动），右栏实时流为空时绘制居中的 `list-ordered` 图标徽章 + 原说明文字；右栏「终端卡片」空态为三行原说明上方加 `keyboard` 图标徽章，标题「暂无终端作业」改用正文色提升层级；
- 用户消息渲染在独立圆角浅灰气泡卡片中，思考折叠卡与工具卡片为 elevated 白卡细边外壳（与用户气泡分层），助手回复保持全宽 Markdown；
  助手消息末尾有精简的 `复制 · 导出` 小操作行（caption 无下划线链接），`复制`（与 `导出` 均为弱化的 caption 中性灰无下划线文字链接，点击仍可执行）把整条消息复制到剪贴板
  （带 artifact 时复制完整文本），`导出`（`jing-export-entry:<id>`）把该条文本写出到 `$JING_STATE_DIR/exports/message-<id>.md`，
  用户消息卡片内同样带此操作行；点击 `复制` 时状态栏显示
  “已复制此条”；聊天和控制流的文档链接由离屏 `DocumentHitTester::link_at`
  命中后分派：`jing-copy-code:<n>` 复制该条目第 n 个围栏代码块（按
  `markdown::code_blocks()` 的渲染顺序解析），`jing-copy-entry:<id>` 复制
  整条消息；`http://`、`https://`、`mailto:` 链接点击后由
  `jing::open_external_url()` 在后台线程用桌面默认程序打开（`xdg-open`，
  失败回退 `gio open`），状态栏显示“正在打开链接…”，不阻塞界面；其它未知
  scheme 的链接不处理；
- 聊天与控制流的事件标题统一为「标题 + 尾部弱化时间戳」：标题用 label
  样式（用户 accent、景 text、工具/过程/系统 text_dim、错误 danger），
  本地时区 `MM-DD HH:MM:SS` 时间戳移到标题末尾、改成 faint 小号说明文字
  （前面空两格分隔），不再和标题一样醒目；频道前缀（`[聊天]`/`[控制流]`）
  与 `· 附件` 标记也改为 faint caption；分支复制事件时保留原事件时间；
  中栏 `Entry::Kind::error` 按语义分为两级 Callout 卡（8px 圆角、`line` 细边、左侧 3px 竖条、语义图标与 indent 36 对齐的标题/正文/复制列，`entry_doc_layout_width` 统一测量/绘制/位置/链接宽度）：真实故障（标题 `出错了`/`连接已断开` 等）用 `danger_soft` 浅柔红底 + `danger` 竖条与 `circle-alert` 图标 + 红标题，降级/截断/内容安全/会话锁定等提示（`notice` 级，兼容历史标题为 `注意` 的旧记录自动按正文识别）用 `accent_soft` 青瓷浅雾底 + `accent` 竖条与 `info` 图标 + 正文色标题；错误详情若含原始 JSON 仅在展示层提取 `error.message` 并解码中文转义，存储与复制原文不变；源头事件标题保留 `event.title`（不再硬编码为 `注意`）；
- 卡片下方右侧显示当前上下文占用：48×4 细 `Progress` 小进度条 + `上下文 42% · 12.3K / 1.0M` 文字（左条右文垂直居中对齐，空间不足时只画文字，不再在会话视口顶部另画悬空进度条），数据来自
  Chat Completions 的 prompt token 用量与 `context_window_tokens`（默认
  1,048,576）；新会话或切换会话时清空显示，下一次模型响应后更新；
- 每个回合结束时（本回合收到过 usage 事件）在主聊天流末尾追加一条
  `Entry::Kind::meta` 的“回合统计”说明行（caption、text_dim、缩进 12px，
  无标题头/折叠/复制页脚）：`耗时 12.3s（模型 10.1s） · 模型 <name> ·
  未命中输入 4.1K · 缓存命中 8.2K (66.7%) · 输出 1.2K tokens · N 次请求`；未命中/
  缓存命中/输出是本回合所有模型请求的累计且**未命中与缓存命中互斥不重复**（未命中优先取 `prompt_cache_miss_tokens` 累计，缺失时回退 `prompt_tokens - 缓存命中`），缓存命中比例=命中/(未命中+命中) 保留 1 位小数，
  仅在收到缓存字段时显示，单次请求时不显示请求数；agent 的 usage 事件附带
  单次请求 `elapsed_ms` 与归一化 `cached_prompt_tokens`
  （`prompt_tokens_details.cached_tokens` 或 DeepSeek 的
  `prompt_cache_hit_tokens`）；
- 输入框启动后自动聚焦，聚焦时有可见光标与焦点描边；点击卡片任意空白处
  也会进入输入状态，输入法预编辑文本会显示在输入框内；
- 输入框支持完整多行编辑：Enter 发送、Shift+Enter 换行、方向键上下跨行、
  Home/End 行首行尾、Ctrl+Home/End 文档首尾、Shift+方向键选择、
  Ctrl+方向键按词移动、Backspace/Delete、Ctrl+Backspace/Delete 按词删除、
  Ctrl+Z/Y 与 Ctrl+Shift+Z 撤销/重做、Ctrl+A/C/V/X、鼠标点击定位、
  拖动选择、双击选词、三击选行；右键输入框弹出撤销/重做/剪切/复制/
  粘贴/全选菜单；输入框支持 IME 预编辑、滚轮纵向滚动和超长无断行机会
  文本的横向滚动；文本、选区、撤销/重做、IME preedit 与按键回退由公共
  `ui::TextEdit` 维护，多行折行、caret、selection 和 position 几何由公共
  `ui::TextLayout` 维护；景只保留滚动、键位映射、绘制样式与焦点策略；
  搜索框同样使用单行 `ui::TextEdit` 维护文本、选区和 IME 状态（外观由 `ui::SearchField` 绘制）；
- 英文/输入法关闭状态使用按键文本输入；中文输入法预编辑和提交会接管
  同一段文本，并撤回按键回退文本，避免拼音重复进入输入框；
- 输入法候选窗锚点跟随文本光标：按自动折行、纵向滚动和 preedit 光标计算
  光标矩形，并同步 surrounding、cursor、anchor；侧栏搜索框也跟随自己的
  光标，而不是把整个输入框矩形当作候选窗位置；
- 文本输入向 IME 声明内容类型：会话输入框为 multiline，搜索框、重命名和
  host 输入框为单行，均声明 `preedit_shown`；四个字段使用稳定 `field_id`，
  切换时由核心重新 enable 输入法上下文；preedit 范围和 hint 在输入框中
  以下划线显示（B-756）；
- 会话/系统面板的竖向滚动条支持点击轨道跳转和拖动滑块，滚轮滚动仍然可用；
  滚动条轨道/滑块几何、命中与拖动值换算复用公开
  `libliui_ui_scrollbar_layout`/`hit`/`drag_value`；
  会话和系统区正文都可以用鼠标拖选，选区以半透明高亮显示；右键选区弹出
  “复制”菜单，复制的是选中的文字片段，无选区时复制项禁用；两个面板复用
  同一套公开 `DocumentHitTester` 离屏命中与剪贴板路径；景不链接
  `libliui_core_internal`；
- 滚轮按事件的像素增量滚动，不以固定倍率放大；会话、系统和侧栏各自维护
  目标位置，通过 16ms 滚动泵做平滑逼近，内容高度变化时重新钳制目标；
  流式思考/回答期间用滚动条、滚轮或中键平移离开底部后，实时条目增删和
  重排不会把会话视图拉回顶部或底部，停留在用户预览的位置；
- 打开窗口、打开/切换/新建/分支会话时，会话视图默认定位到最底部（最后
  一条消息）；启动恢复上次会话时同样从底部开始；
- 按住鼠标中键可在会话或控制流区背景上下拖动来平移内容，拖动时使用抓取
  光标；滚动条和滚轮入口继续保留；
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
- 左侧栏：景品牌、带 `+` 图标的主题色主按钮“新对话”和应用层扁平自绘会话列表
  （双行：小图标 + 标题 + 条目数与时间；列表直接融入侧栏底色、无浮层托盘与阴影，当前会话以柔和 `accent_soft`
  浅雾底与主题色图标标识、文字保持正文灰阶，分支会话按层级缩进并带分支图标，悬停行显示浅灰圆角底并在右侧垂直居中
  出现 `⋯` 快捷菜单按钮且文字自动避让，右键菜单保持原语义，搜索结果行复用同一扁平行样式：第一行为会话标题与事件名、第二行改为 `HH:MM` 短时间 + 匹配上下文片段（`snippet` 单行清理）取代原先占满整行的长日期，搜索无结果时左栏居中显示 `search` 图标徽章、「没有匹配结果」与建议说明；非搜索结果会话行**仅当标题按 `fit_text_to_width` 实际被截断时**才提供「完整会话标题」悬停 Tooltip（450ms 延时高反差胶囊，完整可见标题不弹冗余 Tip，目标矩形避开右侧 `⋯` 按钮热区））；会话标题右侧有“导出”和“分支”
  按钮（右缘与搜索行右缘对齐，宽 56 紧凑 ghost，拖拽最小 200px 宽度下仍与标题保持净距）；搜索行由等高 34px 的搜索输入框与右侧细边圆角「全部/当前」范围按钮并排组成（选中「当前」时 `accent_soft` 浅雾底主题色文字）；左栏所有控件矩形由 `sidebar_*_rect_in(sb)` 纯函数族统一派生，无参包装与 `compute_layout_snapshot` 共同调用同一实现，确保 draw/点击命中/World bounds 严格同源；左栏底部为 2×2 ghost 图标网格（冷归档、账本、记忆、设置）；左右分栏边界带
  `Splitter` 拖拽把手（悬停/拖拽变色、双击把手恢复默认宽度），拖拽宽度在松开时持久化到
  `app_settings` 的 `sidebar_width` / `right_width`，窗口拉窄时临时收缩不覆盖已存偏好宽度，
  窗口恢复或重启后自动还原；“分支”复制当前会话创建一个独立分支，新会话记录 `parent_id`；右键
  用户消息还有“从此消息分支”，复制该消息之前的事件、恢复当时 Agent 历史并把
  原消息退回输入框，方便编辑后重发；“导出”
  把当前会话写到 `$JING_STATE_DIR/exports/<id>.jsonl` 与 `.html`；
- 会话列表按“当前会话”和“已归档”两组显示，并标出各组数量；右键点击会话行
  弹出菜单（`ui::Menu`，外框矩形统一由 `session_context_menu_rect` 给出，绘制/点击/World 同源）按相关性分三组：「重命名 / 分支此会话」（`jing.session_menu.rename` / `.fork`）｜「导出此会话 / 归档或取消归档」（`.export` / `.toggle`）｜已归档会话追加「删除」（`.delete` danger 红字）；菜单构建数据 `build_menu_entries("session")` 同时驱动绘制槽位、点击矩形、World 子项和鼠标点击 `world_action`（与键盘 Enter 同一 invoke 后端），分支/导出针对被右键的那个会话（非当前会话先切过去再执行）；“重命名”打开 420×212 青瓷模态对话框（0.38 轻遮罩、14px 圆角白卡双层阴影，标题“重命名会话”、预填当前标题的高 36 输入框（光标与 `field_pad_x` 同源）、64px 底部分隔按钮栏内“取消/保存”32px 按钮与弱色快捷键提示共线，
  “取消/保存”按钮，Enter 保存、Esc 取消、Ctrl+A 全选、支持粘贴/输入法），
  确认后调用 `SessionStore::rename_session`（去除首尾空白与换行、最多 80
  字节 UTF-8、更新 sessions 行、内存摘要与当前标题），状态栏“已重命名会话”；
  分支会话用分支折角图标与 `detail` 中的“分支 · 消息数量 · 时间”标识（普通会话为对话气泡图标），
  会话行高 48px 与 World `jing.session.<id>` 矩形同源，当前会话高亮；
- 模态确认与界面反馈（`FE-10`）：删除已归档会话、删除远程主机、恢复覆盖三类确认统一使用
  `ui::DialogDesc` 圆角卡片 + 0.38 轻遮罩 + 底部按钮栏分隔线（32px 按钮、正文逐行像素截断）+ 焦点陷阱（Tab/Shift+Tab 仅在确认/取消按钮间循环，Escape 取消、
  Enter 确认，打开期间其它按键与背景点击被拦截；关闭或确认后焦点归还给触发按钮，World 按钮节点通过
  `state.focused` 反映当前焦点供 LAP 校验）。右下角提供 `ui::Toast` 轻提示队列（最多 3 条、3.6 秒自动消失，
- 非胶囊控件圆角统一收口（第 28 批，参照 DSH unified corner-radius standard 与 hds#1470）：`toast` / `tooltip` / `text_area` 公共圆角由 `min(h/2, radius*2)`（14~16px 药丸）统一改为 `min(h/2, radius)`（8px 微圆角）；`segmented` 分段控件外轨道改 8px 微圆角、内滑块按 inset=3px 取同心圆角 `max(0, outer_radius - inset)`（即 8-3=5px），内外弧线严格平行不再「胶囊套胶囊」；`text_area` 同步去掉与 `text_field` 同款的内层 accent 描边双环。`slider` / `chip` 等刻意胶囊形态组件保留半圆不动。
  支持图标与错误色，长文本按像素宽省略号截断不硬切半字，用于复制/导出成功、备份完成、删除主机、远端断连提醒等，不拦截鼠标）；Agent 回合忙碌期间
  中栏顶栏状态文字（如「景正在思考…」）左侧显示青瓷色 `Spinner` 旋转指示（不占对话流位置、不遮挡刚发出的消息，全忙碌阶段一致）；图标按钮（右栏折叠按钮、会话行悬停 `⋯` 菜单按钮）悬停约 0.45 秒后弹出延时 `Tooltip` 说明气泡（深墨底白字高反差胶囊，随深浅主题 token 自动反转；模态/弹层/菜单打开期间不弹出底层悬停 Tooltip）。
- 删除已归档会话：只有已归档分组的会话菜单出现“删除”；点击后弹出一次确认
  对话框（标题“删除已归档会话”，显示会话标题、将删除的分支数，并写明
  “本机备份、状态备份与冷归档存档保持不动”；默认聚焦「取消」，Tab/←→ 方向键切换焦点，Enter/Space 触发当前焦点按钮（取消或删除），Esc 取消
  放弃）。确认后从主数据库删除该会话树——会话本身及所有 `parent_id` 后代
  分支的 `events`/`events_fts`、`session_state`、`user_checkpoints`、
  `session_settings`、`operations`（含 `operations_fts` 触发器）与 `sessions`
  行；**不动** `archived_sessions`/`archived_events` 等冷归档表、`backups`/
  `backup_links` 备份记录、`jobs` 与 artifact 文件（备份与存档不管）。若该树
  包含当前会话，先切到其它未归档会话（没有则新建）再删。删除后状态栏显示
  “已删除归档会话”（有分支时带分支数）；World 暴露 `jing.session_menu`
  （子项 `.toggle`/`.rename`/`.delete` 及新增的 `.fork`/`.export`）与 `jing.session_delete_confirm`
  （`.ok`/`.cancel`）节点；`jing.session_delete` 在真实窗口里用右键注入验证
  菜单项出现、取消不动、确认后会话/事件/状态/设置删除而 backup 与归档行仍在；
- 左侧栏会话列表上方有 `ui::SearchField` 搜索框（带放大镜图标与右侧 `×` 一键清除，`Ctrl+F` 聚焦，Esc 离开）；输入实时查询
  当前会话或全部会话（右侧“当前/全部”切换），结果列表显示会话标题、事件
  标题、通道、时间和 FTS 片段；点击结果（或按 Enter）会打开对应会话，按命中
  的频道分别滚动到主聊天区或右侧控制流，并在需要时继续加载更早事件；搜索框
  非空时，聊天和控制流条目里与查询匹配的子串以青瓷 `accent` 字色高亮（无下划线、不加粗改字宽，不引起折行跳动）（按空白
  拆成多个词、大小写不敏感、长词优先；文档缓存签名包含查询哈希，改查询即重绘，
  颜色/下划线不改字形布局）；查询文本、选区与 IME 状态由单行 `ui::TextEdit`
  维护；
- 中间栏：当前会话的 Agent 推理/对话与愿望输入；推理、工具步骤与回答增量
  进入主对话流，工具细节不伪装成助手回答；目标条带位于消息流顶部；
- `process`（思考过程）条目为独立圆角卡片：流式思考默认展开（卡片头 `▾ 思考过程 · 思考中…`），
  回合完成后按策略默认折叠为圆角摘要卡片（`▸ 思考过程 · <步骤后缀> · N 行 · 时间   展开`，高约 50px）；
  点击卡片头部行（`block 0`）或对 `process` 类型的 `jing.message.<id>` World 节点执行 `invoke`
  在展开/收起间切换（用户手动选择存入 `expanded_process_entries`/`collapsed_process_entries` 覆盖默认策略）；
  折叠策略可在“设置 → 工作区 → 思考过程折叠策略”切换“完成后折叠/保持展开”（存 `app_settings.reasoning_auto_fold`，
  对应 World 按钮 `jing.settings.reasoning.autofold` / `.keep`）。展开后整张卡片内按原始行分组显示：
  `[工具] …` 行高亮为标签样式，紧随其后的 `[结果] …` 行缩进 14px 并显示为
  说明文字，普通推理行保持暗色正文；完整文本超过 64 KB 或 800 行时只显示前
  300 行/24 KB 与后 300 行/24 KB，中间给出折叠计数，完整内容仍保存在会话
  记录中。右栏「实时流」中的 `shell · stdout/stderr` 流块采用紧凑等宽网格卡片（头部 `stdout`/`stderr` 小标签 + `HH:MM:SS` 弱色时间戳，正文 `caption` 等宽 `mono=true` 左缩进 12 对齐，超长仍按 4000B/40 行折叠并附 `jing-toggle-shell:<id>` 链接展开），非工具的系统过程说明条目正文用 `caption`/`text_dim` 灰阶退后一层；工具折叠胶囊的位置、高度与点击展开语义保持不变；控制流里的过程条目（如“控制 · 停止”）不折叠；会话存储与 Agent
  历史仍是全文；`jing.message.*` World 节点对超过 16KB 的条目发布头 7KB +
  尾 7KB 预览，中间一行 `……[景：World 预览省略 N 字节；完整内容见会话记录
  entry <id>]……`，并设 `help_text` 注明原文/省略字节数与 entry id（完整内容
  在会话记录中，用 entry id 检索）；
- 长条目在会话存储里转为 artifact 预览（超过 16 KiB 时 `entry.text` 为头段
  预览 + `…[artifact <id>]` 标记，`artifact_id` 指向完整文本）：界面上剥掉
  原始标记行，末尾显示 `▸ 展开全文 · 附件 <id>`，点击后从会话存储读取完整
  内容（一次最多 4 MiB，再大时按 200 KB/2000 行头尾折叠）并切换为
  `▾ 收起全文`；预览标记与正文渲染一致，聊天和系统控制流都支持。远端会话
  镜像首次没有 blob 时经 RPC `artifact.read` 异步取回并缓存到 mirror（状态栏
  “正在从远端读取附件…”），连接不可用或读取失败时在状态栏说明；
- 文本/输入框右键菜单直接复用公共 `ui::Menu` 组件（10px 圆角白卡、双层柔和阴影、内边距 6px、34px 行高、分隔线 9px、内置语义图标、悬停底色与焦点环，`place_floating` 在光标附近自动避让出屏）；菜单打开期间支持 Up/Down/Tab 跳过禁用项与分隔线循环、Enter/Space 执行焦点项、Esc 关闭，任意其它按键仅关闭菜单并拦截消费，**绝不穿透到被遮挡输入框触发编辑或误发送回车**。文本右键菜单直接复用公共 `ui::Menu` 组件（`draw_menu`/`measure_menu`）绘制而非手写自绘，与模型/权限/会话菜单像素级同一组件（消除自绘行宽 `width-12` 与公共 `width-18` 的 6px 偏差），并按分组插入 `MenuItemFlag::separator` 分隔线（输入框：撤销重做｜剪切复制粘贴｜全选；消息菜单：复制选区｜分支与编辑重发｜复制此条与导出此条）；`text_context_menu_slots()` 统一输出槽位序列（≥0 为原 action 索引，-1 为分隔线），绘制、命中 `text_context_menu_item_rect`（与公共 `item_band` 同公式）与键盘 Up/Down/Tab 循环共同消费同一槽位序列并自动跳过 disabled 与分隔线，菜单原 action 处理逻辑保持不变；菜单期间鼠标移动也只刷新行悬停不穿透选区。
- 会话/控制流的右键菜单保留“复制”（选区）与用户消息的“从此消息分支”，`entry_id_at_point` 补齐与左键一致的槽位垂直区间兜底（点在气泡内边距或文字右侧空白也能拿到条目 id，不再退化成缺「复制此条」的残缺菜单），
  并增加“复制此条”：复制鼠标所在条目的整段文本；条目带 artifact 时优先
  复制 artifact 里的完整文本，读不到再退回预览正文；“导出此条”把该条写入
  `<state>/exports/<session>-entry-<id>.md`（标题、时间与正文；工具结果包在
  代码围栏里，带 artifact 时导出完整文本），状态栏显示路径；用户消息还提供
  “编辑并重发”：原地调用 `SessionStore::truncate_from_entry` 删除该用户
  消息及之后的事件/operations/检查点，恢复该消息前的 Agent 历史，
  entries 快照同步收缩并复用被删的 seq 号；文本放回输入框（状态栏“已撤回
  这条消息，编辑后重新发送”），编辑后再发送；空会话时标题重置为“新对话”；
- 控制流里工具结果条目（标题以“结果”结尾或“询问 · 回答”）如果紧跟在
  同一通道的工具调用条目之后，显示为 `↳ <标题>` 小标题（12px 缩进、无时间戳），
  与上面的调用、stdout/stderr 片段在视觉上成组；
- shell 工具卡展开后的非 diff stdout/stderr 统一使用等宽字体（`mono=true`、`caption` 字号与 Markdown 代码块一致）并各自放入单个 `LIBLIUI_UI_DOCUMENT_BLOCK_CODE` 圆角代码卡（`pad_x=10`/`pad_y=6`，先经 `display_clean_text` 去除 ANSI 控制序列并裁去尾部空行）；`stdout`/`stderr` 小标签与代码框左缘同取 `indent=12` 与卡片标题左缘对齐，保证 `ps`/目录列表表格逐列对齐、编译器 `^` 诊断指针精确指向对应列；unified diff 继续保持原红绿增删行高亮分支不变；
- shell stdout/stderr 如果看起来是 unified diff（`diff --git` 或同时含
  `+++`/`@@` 标记），按行着色并改用等宽字体：`+` 行绿色、`-` 行红色、`@@`
  行水色、`diff --git`/`index`/`---`/`+++` 等头信息为暗色说明文字；其余
  输出保持纯文本；
- 右侧栏：系统控制与 shell I/O；命令、stdout/stderr 片段和结果实时进入面板；
  显示层会清理 ANSI/回车/制表符，把 shell 退出码、pid、job、信号和超时等
  折叠为摘要行，stdout/stderr 分区显示；输出超过 40 行或 4000 字节时默认按头
  12 行/2200 字节 + `…… 已折叠 N 行 / M 字节；点击展开完整输出 ……` + 尾
  12 行/2200 字节折叠，底部显示 `▸ 展开完整输出` 链接（点击后切换为
  `▾ 收起完整输出` 并显示全文；`jing-toggle-shell:<id>`，状态栏提示）；流式的
  `shell · stdout`/`shell · stderr` 条目同样按此折叠；超过 16 KiB 的整条结果
  仍走 artifact 预览、由附件页脚展开完整记录；工具结果中的 JSON 做缩进并按 token
  着色（键 accent、字符串值 wood、数字 water、`true`/`false` fire、`null`
  暗色、标点与缩进 text_dim，全部等宽字体）；连续同标题
  的 stdout/stderr chunk 在显示层沿用首个标题与时间；原始事件文本与 SQLite
  内容不变。控制流里的工具条目（`shell · 命令`、`shell · 结果`、`文件 · *`、
  `进程 · *`、`会话检索 · 结果` 等所有 `Kind::tool`，shell stdout/stderr
  流片段除外）默认折叠为一行摘要：`▸ 标题 · <正文首行（空白折叠、48 字节内）>
  ·  时间（点击展开）`（紧跟工具调用的结果行为 `↳ 标题 · 摘要（点击展开）`），
  折叠胶囊内采用「动作短标签 + 主体摘要」层级（`fit_path_budget` / `fit_label_px`）：`short_tool_verb_label` 将「文件 · 读取」提取为 `读取`（caption 灰小字前缀，固定完整保留），命令/输出/文件名摘要提升为 `label` 正文深色主体；路径类摘要经 `compact_path_display`（`/home/<u>/` 缩为 `~/`）与 `fit_path_budget` 优先保证完整文件名不被省略号截半、有余量再补父目录，非路径摘要头部截断；`summarize_tool_entry_text` 对 shell 键值对或 JSON 结果优先提取真实 `stdout`/`stderr` 首个非空行（非零退出优先 `stderr`）而非重复显示 `exit_code:` 前缀，并沿用校准字宽预算避免文字到 chevron 间留大块空白；胶囊外框矩形、`indent`、单 block 与点击折叠语义完全不变；点击摘要展开完整内容（JSON 着色/缩进、shell 输出、图片缩略图、附件页脚等），
  展开后标题行显示 `（点击收起）`、点击标题行收起；展开状态存于
  `expanded_tool_entries_`，文档签名包含展开位（256）；折叠时不查找、不叠加
  图片缩略图；
- 多模态内联：工具结果 JSON 带图像 artifact 时（`desktop_observe` 的
  `artifact_id`/`width`/`height`/`media.mime`/`media.artifact.media_type`，
  支持 `image/bgra8` 原始 BGRA 与 `image/png`）在条目末尾追加
  §BT§图片 W×H · PNG§BT§ 简洁说明行（caption、text_dim、与标题同为 §BT§indent=12§BT§ 左缘对齐）和一个
  §BT§style=0§BT§ 透明占位块（不可见 §BT§" "§BT§ run 以 §BT§spacing_before=kImageThumbFrameH=168§BT§ 撑出无背景无竖线的纯空白框，
  杜绝早期误用 QUOTE 样式占位多画出的左侧引用竖线；末尾 §BT§spacing_after=kImageThumbAfter=4§BT§）；绘制时
  §BT§draw_entry_image_overlay§BT§ 以同参 spacer 调 §BT§measure_document§BT§ 实测精确块高并反推出框位（与排版高度严格同源），
  在其中按原图宽高比 §BT§contain§BT§（§BT§image_thumb_fit_size§BT§，最大高 164px、不裁切不拉伸）**左对齐于 §BT§indent=12§BT§** 绘制
  8px 圆角缩略图并描 1px §BT§line§BT§ 细边（横图与竖屏截图均保持自然比例），解码结果与
  §BT§core::Texture§BT§ 各按 artifact id 缓存最近 8 张；解码中或远端镜像尚无 blob 时绘制带居中 §BT§image§BT§ 图标的圆角浅底占位框
  （远端镜像会在缺 blob 时异步请求 §BT§artifact.read§BT§，缓存后失效解码缓存并重绘）；§BT§SessionStore::artifact_info(id)§BT§ 查询媒体类型；
- 会话渲染按条目缓存测量高度，滚动区域只绘制当前可见的条目；流式追加
  只测量新增条目，不再每帧为整段会话重建文档；尾部临时流式条目通过
  `DocumentFlow::invalidate` 局部重算，不重排整段历史。

### 轨迹页签的移除

景最初按 DSH 的模式保留了独立的 Trajectory 页签，但实际使用后确认：它承载
的事件流已经由中间主对话和右侧控制流完整覆盖，额外页签只会增加一次切换。
中间栏现在只显示对话、过程、目标和输入；右侧栏显示系统调用、shell 输出、
工具结果和搜索/控制流定位；会话搜索按事件频道直接跳转到对应栏。历史事件
仍保存在 `events`，导出、分支、归档和备份语义不变。

### 目标与询问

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

### Agent 的实时控制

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
- 右栏“终端卡片”视图（`FE-09` 默认）：按 shell 作业/命令分组展示圆角白卡（细边框，运行中卡片左侧带 3px 主题色状态竖条，
- 右栏终端卡与输入框统一（第 27 批）：① 终端卡补齐 `stderr` 证据链（`g.output` 为空时合并 `stdout_text` + `stderr_text`，非空且未含本次 stderr 时补齐追加，避免 GCC/测试失败只显示 `exit N` 和「(无标准输出)」）；② 输出仅留末 3 行且前文被截断时，在输出框右上角画弱色 `省略前 N 行` 提示并自动收窄首行文字宽度避让，超宽 mono 行采用「短前缀 26% + … + 剩余全部给行尾」的中段省略以优先露出 `PASSED [ N% ]` / 错误正文；③ 公共 `ui::draw_text_field` 圆角由 `min(h/2, radius*2)`（16px 药丸）改为与按钮一致的 `min(h/2, radius)`（8px 微圆角），并去掉聚焦时内层 accent 描边与外层焦点环叠画的双环，统一只画一圈公共 `draw_focus_ring`；④ `stderr` 标签（实时流与中栏 shell 展开卡）不再一律标红：仅当文本含 `error:` / `error[` / `fatal` / `FAILED` / `Traceback` / `panic:` 等明确错误特征时用 `danger`，普通 warning/进度输出保持 `text_dim` 灰阶。
  最新组在上），每张卡片头部为单行化命令标题（换行与字面转义折叠为空格，按 Badge/按钮实测位置像素截断避让）与同中心线对齐的
  状态 `Badge`（`运行中`/`exit N`/`完成`）、`code_bg` 冷灰底等宽字体的最新 3 行实时输出尾行预览（垂直居中、左右对称内边距）；仍在运行且有 `job_id` 的作业卡片提供
  **“停止”按钮**（调 `Agent::request_stop_job`，对应 World 节点 `jing.terminal.stop.<job_id>`）和 **PTY/stdin 输入行**
  （点击聚焦后可正常输入文本/IME/编辑，Enter 调用 `Agent::write_shell_input` → `shell_input` 把文本加换行写入该 job 标准输入），
  输出预览和输入草稿随卡片高度固定公式虚拟化滚动保护性能；World 同时暴露 `jing.terminal` 容器与各卡片的
  `jing.terminal.output.*` 输出文本节点和 `jing.terminal.input.*` 输入框节点，切到“实时流”分段可回到原始系统流视图。
- 作业视图：右栏标题行左侧为与中栏同基线的“系统”标题，右侧依次为“作业”按钮（固定在折叠按钮左侧，不随 busy 状态位移；回合运行中的临时“停止”按钮固定出现在“作业”左侧）与最右折叠图标；分段控件下移至 `panel.y+62` 消除与标题重叠。“作业”按钮（有运行中任务时显示 `作业 N`，
  否则在无任务时禁用）；点击打开模态面板（`任务中心`）列出 shell 作业和
  最近 40 条异步备份/恢复任务（青瓷白卡行式列表：主标题命令/请求 + 状态耗时副标题 + 右侧按钮），
  运行中的 shell 行带“停止”按钮（`Agent::request_stop_job()` 只置
  `stop_requested` 并
  notify，不在 UI 线程等待），Esc 或“关闭”收起；`Agent::shell_job_snapshot()`
  给界面与 agency World 提供轻量快照（id/command/pid/tty/finished/background/
  stop_requested/started_unix_ms/pending 字节数/exit_code）；异步任务来自
  `SessionStore::recent_jobs(40)`，按钮调用 `AsyncBackupJobs::cancel()`；
  App 在每帧与
  `sync_world()` 刷新；`jing.jobs_view` 通过 agency socket 在真实窗口里验证
  节点出现、打开面板、点“停止”让作业结束并变成“已结束”、关闭面板；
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

- 会话事件是 append-only 的 `events` 行，按 `seq` 排序；
- `app_settings` 保存全局设置（`workspace_root`、`backup_source`、
  `git_backup_path`、`git_backup_enabled`、`btrfs_snapshot_enabled`、
  `git_history_retention_enabled`、`state_backup_path`、
  `state_retention_enabled`、`memory_db_limit_bytes`、
  `memory_blob_limit_bytes`、`memory_archive_enabled`、
  `memory_archive_days`、`archive_retention_days` 等），与单会话的
  `session_settings` 分离；
- `operations` 以工具调用的 `call_id` 为键记录一次工具执行：工具名、
  command、args、workspace_root、cwd、开始/结束时间和对应的 tool_call/
  tool_result 事件序号，另有 `boot_id` 与解析出的 `pid`；Agent 通过
  `operation_search` 跨本地会话检索（大 args 会被截断），尚无独立操作
  回忆 UI。执行主机归因记录在 `exec_host_kind`（`local` / `remote` /
  `unknown`，旧行为 `unknown`）、`exec_host_id`（machine-id 或 hostname
  回退）、`exec_hostname` 与 `exec_boot_id` 列；`--unix-socket` 时从
  unixd `hello` 的 `host_id`/`hostname`/`boot_id` 取值，远端
  `shell.poll` 返回的 pid 也会写回 Agent job 与账本（`pid` 现在是执行
  主机的进程组 id）。本机操作默认 `local` 并填本机 machine-id/boot id。
  `operation_context` 只在操作属于本机（`local`，或 host_id 等于本机
  machine-id，例如 localhost unixd）时查询本机 journal；远端或
  `unknown` 操作返回 `journal.available=false` 与原因，不再用本机 boot_id
  误归因（见 [`JING-RESEARCH.md`](history/JING-RESEARCH.md) §5）。
  `operations_fts` 使用 FTS5 trigram 索引 tool/command/args/workspace/
  cwd/call_id，与 operations 由触发器同步（external-content FTS）；schema 版本不符重建库时全新建表建索引，
  不做旧库索引迁移；
- `backups` 记录外部 Git 提交和 btrfs 快照的 source、target、ref、
  session_id、时间和消息；Git 备份使用标准 git 命令，把外部裸仓库作为
  GIT_DIR、备份源作为 work-tree，不会在备份源中创建 `.git`。手动备份和每轮
  结束后的自动备份（`git_backup_enabled`）共用同一路径，无新变化时不创建
  新提交；恢复前创建的 `pre-restore` 备份也写入此表；自动/手动备份带
  `turn_anchor_seq` 关联到最近会话事件，`origin` 区分
  manual/auto/agent/pre_restore/checkpoint，`backup_links` 记录
  operation call_id 与 backup 的 created/restored/pre_restore/checkpoint/
  turn_backup 关系，
  `verified_at`/`verification` 保存最近一次健康检查结果，
  `deleted_at`/`deletion_note` 记录审阅后的删除；
- `jobs` 保存异步 backup/recovery/verify/drill 任务的 kind、status、request、
  result/error、session/call_id 与时间；启动清理会把 owner_boot_id 不同、
  owner_pid 已退出或启动时刻不匹配的未完成 queued/running 标为 failed；
  owner 仍存活的 queued 任务可被任意 worker 通过原子 claim 领取，claim 写入
  owner 与 60 秒 lease，运行中每 10 秒续租；空闲 worker 会扫描数据库中的
  queued 任务（最多 32 条）以支持跨进程领取；Agent 用 `job_poll` 查询（`wait_ms` 可阻塞到任务离开
  queued/running 或到期，最大 300000 ms，长备份一次调用即可）；jobs 另有
  `progress`（JSON 阶段）、`cancel_requested` 与 `cancelled` 终结状态；
  结果超过 8 MiB 会转为 failed 而不是写入无界文本；只保留最近 2000 条 finished job，
  queued/running 不清理；
- 备份/恢复调用的外部 git/helper 进程 stdout+stderr 合计超过 16 MiB 时
  返回错误，避免大仓库输出撑爆内存；默认 30 分钟超时，超时会杀掉整个
  进程组并回收子进程，避免挂死备份任务；
- `memory_notes` 表保存跨会话长期记忆（`memory_note` 工具 add/list/delete，
  文本最长 64 KiB）；`memory_search` 结果含 `notes` 命中（ref 形如
  `note:<id>`），支持在各自时间窗内按子串匹配；
- `session_todos` 表保存每个会话的有序待办清单（`todo_write` 覆盖提交
  content + status: pending/in_progress/completed，最多 100 项；`todo_read`
  读回）；删除会话时一并清理；每一步的动态状态消息（位于历史之后）展示
  当前清单；
- `sessions` 记录可选 `parent_id`；`SessionStore::fork_current()` 复制当前
  会话的事件、Agent 历史、模型/思考强度与权限设置到新会话，原会话不变。
  `SessionStore::fork_from_entry()` 从指定用户消息之前分叉：复制此前事件、
  恢复该消息之前的 Agent 历史、保留已有用户消息检查点，并把原消息文本返回
  给调用方作为输入；`session.fork_from` 命令和右键消息菜单走同一路径；
- FTS5 搜索索引每新增 2000 条事件会合并一次（`INSERT INTO
  events_fts(events_fts) VALUES('optimize')` + VACUUM，
  `app_settings.fts_optimize_events` 记录上次合并时的事件数），避免
  trigram 段无限增长（本机 43MB → 33.7MB）；
- `user_checkpoints`（以及 `session_state.history`）保存的 Agent 历史 JSON
  以 zstd 压缩 BLOB（magic `JZ2`；旧版 zlib `JZ1` 与明文 JSON 行仍可读）存储；首次打开
  时一次性把长旧行压缩并 VACUUM（`app_settings.history_compression=1` 标记，
  之后跳过）。本机 95MB 库中 checkpoint 占 29MB → 6.7MB；
- `user_checkpoints` 保存每条用户消息进入 Agent 历史前的快照；初始发送由
  界面/RPC 在启动回合前写入，排队消息由 Agent 的 `queued_message` 事件携带，
  分支恢复只依赖 SQLite，不另建树状事件库；每个会话只保留最新 64 个检查点
  （`max_user_checkpoints`，写入新检查点后同一事务外裁剪更旧的），被裁剪
  消息的 `fork_from_entry` 返回 false（界面提示“没有可用的分支快照”）；
  旧版本会话没有这些快照，仍可做完整分支，但不能从历史消息回退；
- `sessions.archived` 是归档标记，不是删除；`SessionStore::set_archived()`
  只改标记，事件、Agent 历史、artifact 和 FTS 索引都保留。归档当前会话时
  会切换到下一个未归档会话；没有未归档会话时新建当前会话；
- 真正的删除只发生在已归档会话的右键“删除”确认后：
  `SessionStore::session_tree_ids(id)` 返回该会话及 `parent_id` 后代，
  `SessionStore::delete_session_tree(id, &deleted)` 在一个事务里按树逐会话
  `DELETE` `events_fts`（FTS 影子表不随外键级联，必须手工删）、`events`、
  `operations`（触发器清 `operations_fts`）、`session_state`、
  `user_checkpoints`、`session_settings`、`sessions`，随后 `reload_sessions()`；
  当前会话在树内时返回 false（由界面先切走）。冷归档表、`backups`/
  `backup_links`、`jobs`、artifact 不在删除范围；
- `SessionStore::export_jsonl()` / `export_html()` 导出当前会话的可见事件；
  超过内联阈值的正文会从 artifact 还原；HTML 带独立样式并转义文本，
  `session.export` 返回 JSONL/HTML 文件路径；
- 超过 16 KiB 的事件正文自动存入 `blobs/<id>`，事件只保存
  `artifact_id + 预览`（`process` 思考过程条目例外，保持完整正文内联）；
  `SessionStore::read_artifact()` 可按范围读回原文；FTS5 索引保存完整正文，
  因此检索和 snippet 不只覆盖预览；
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
- `desktop_observe` 的 OCR 文本按原始帧内容 hash、尺寸和语言在本进程内
  缓存，命中时跳过 Tesseract，并在响应中返回 `ocr_cache_hit=true`；
- `observe.desktop` 还返回原始帧 `frame_hash` 与相对上一次成功观察的
  `frame_changed`，供内部 Agent/外部客户端复用不变画面；
- `frame_hash` 在本机 libxxhash 可用时使用 XXH3（缺失回退 FNV-1a）；
  它只是本地缓存/变化检测键，不是安全摘要或持久化 ID；
- 桌面预览的 box 缩放对整除比例使用固定块/移位快路径，非整除比例预计算
  边界；输出像素语义与原 box filter 一致；
- base64 编码使用预分配快速路径；已修复余 2 字节时多写 `=` 的 padding
  错误（影响 artifact/图像/远端 shell 的 base64 响应）；
- base64 解码也使用预分配路径，并拒绝 padding 出现在非末尾分组；
- 这套 base64 实现现在位于 `src/core/detail/core/base64.hpp`，unix、
  unixd、media 与景的渲染/解码路径共用，避免继续复制实现；
- 缩小的 PNG 预览使用 libpng fast 压缩（更快、文件更大）；完整尺寸 PNG
  保持默认压缩；
- `memory_status` 在热库统计之外增加 `local`：L2 OCR/帧/工具结果预览
  命中计数、RAM 总量/可用量、CPU 缓存层级与线程数，以及只读探测的
  ROCm/NPU 设备/运行时状态；这些字段只表示探测结果，`semantic_backend`
  当前为 false，语义计算仍未接入；
- OCR 缓存同时受 8 条和 1 MiB 文本上限约束，超限淘汰最旧条目；
- SQLite 热库连接显式使用 64 MiB `cache_size` + 256 MiB `mmap_size`，
  `memory_status.database` 报告实际 `sqlite_cache_bytes`/`sqlite_mmap_bytes`；
- 高频工具的描述/参数说明保持精简；当前普通消息核心工具 schema 约
  7.1k 字符（不含历史工具）；
- 文件写入/截断/同步工具的结果自带 `stat`（size/mtime/kind 等），
  shell 自带 exit_code，窗口激活检查 active 状态；这些本机结果可直接
  作为校验，不需要为确认再单独发起模型复验；
- 中文/英文全文检索 ≥3 字查询使用 FTS5 `trigram`（external-content 表 + 触发器同步，不手工改 `*_fts` 行）；
  **1~2 字短查询**因 trigram 不匹配 <3 字符，改走 `(ts DESC, id DESC)` 索引倒序 + `instr` 匹配全文（不用 `LIKE` 通配扫描）；
- 检索 API 支持当前会话或指定会话过滤，默认留空时扫描全部会话；
- SQLite 使用 WAL、`synchronous=NORMAL`、`busy_timeout=5000`、`auto_vacuum=INCREMENTAL`、
  `wal_autocheckpoint=1000`（WAL 下 `NORMAL` 在进程崩溃时不丢已提交事务，只牺牲极端掉电最后事务持久性以大幅降低 fsync）；
  会话切换默认只加载最近 1000 条到 UI/World，更早事件仍保存在 SQLite，可用 `session_read`/
  `session_search` 完整回查；UI 中按 PageUp 可每次向前加载 500 条；
- **Agent 模型历史采用增量事件溯源（R9 起）**：`session_messages` 表按 `(session_id, msg_seq)` append-only
  追加消息，压缩或截断写入屏障行并在 `history_snapshots` 存 ZSTD 压缩后的完整目标历史快照；重放 = 基线快照
  + `msg_seq > snapshot.msg_seq` 的非屏障增量 + `repair_tool_pairing`（保证 `tool_calls`/`tool` 配对）。
  `session_state` 只保存 `base_snapshot_id`/`head_msg_seq` 等游标与 `'[]'` 占位（不再存全量 JSON 历史）；
- **Schema 版本与零兼容重建**：主库以 `session_schema_version`（当前 **5**，写入 `PRAGMA user_version`）管理，
  冷归档库独立以 `archive_schema_version`（当前 **4**）管理；主库或归档库版本不符时，直接删除对应旧库文件
  （含 `-wal`/`-shm` 及关联的 `blobs/`、`archive/blobs/` 文件）并重建全新 schema（**无 `ALTER TABLE` 补列迁移、
  无 `migrate_legacy`、无旧 `sessions/<id>.jsonl` 自动导入**；JSONL/HTML 仅为导出的文件产物）。
  打开已有同版本主库前执行 `PRAGMA quick_check`，失败则把损坏文件改名隔离为
  `jing.sqlite3.corrupt-<时间戳>`（同时清理 WAL/SHM）并重建空库；
- **跨进程单写者**：`SessionStore::open` 在任何 `sqlite3_open_v2` 之前获取 `<state>/jing-writer.lock` 的 `flock`
  （进程内按路径共享 fd 且核对 `owner_pid == getpid()`）；后来者若存在 `rpc-server.sock` 则自动以 RPC relay
  接入 owner 而不直接写 SQLite，避免多进程双写。
- `SessionStore::checkpoint()` 可显式截断 WAL，供快照前使用；
  `SessionStore::snapshot()` 只有在状态目录是 btrfs 子卷时才会创建只读快照。
- 每轮 Agent 完成后，景会调用 `automatic_snapshot(7)`：如果状态目录是
  btrfs 子卷，就在同级 `<state>.snapshots/` 下创建只读快照并保留最近 7 个；
  普通 ext4 等文件系统直接返回空操作，不会伪造成功。
- `storage_capabilities.*` 提供文件系统类型、reflink、btrfs 子卷/快照探测，
  以及 `copy_file_reflink()`（支持时 `FICLONE`，否则普通复制）；
  btrfs 子卷探测优先使用 `BTRFS_IOC_GET_SUBVOL_INFO` 和根 inode 256，
  避免普通用户执行 `btrfs subvolume show` 时遇到的权限问题；命令探测仅
  作为兼容 fallback。

文件系统能力通过 `examples/jing/storage_capabilities.*` 探测：ext4/xfs 等
普通文件系统走 SQLite WAL 的完整可靠路径；检测到 btrfs 时额外提供子卷
快照和 reflink 能力。本机实际验证使用 `/mnt/data/jing-log` 子卷：自动快照
创建成功且 `ro=true`；删除快照仍需要相应的 btrfs 管理权限。

### 工作区 btrfs 快照 helper

设置面板“备份”页右栏的“btrfs 快照”分组卡片显示快照源、是否为 btrfs 子卷、快照
数量和快照列表，
并提供“初始化工作区子卷 / 创建 btrfs 快照 / 自动快照 / 删除”入口。默认
工作区 `~/jing` 初始是普通目录；btrfs 快照要求源是子卷，且快照不包含嵌套
子卷，所以先在空工作区上执行一次“初始化工作区子卷”（只允许空目录，不移动
已有文件）。默认快照目录是状态目录下的 `snapshots/`，由 helper 创建为
root 所有、0755，快照本身由 btrfs 创建为只读子卷。

提权通过 `pkexec` 调用 root helper，使用系统 Polkit/PAM 原生认证对话框；
helper 的源文件是 `examples/jing/backup_helper.cpp`，构建/安装：

```sh
cmake --build build --target libliui_jing_backup_helper
sudo install -D -o root -g root -m 0755 \
  build/libliui_jing_backup_helper \
  /usr/local/libexec/libliui_jing_backup_helper
```

应用默认查找 `${CMAKE_INSTALL_FULL_LIBEXECDIR}/libliui_jing_backup_helper`
（当前构建配置为 `/usr/local/libexec/...`），也可用 `JING_BACKUP_HELPER`
指向其他 root 拥有且 group/other 不可写的路径。helper 只接受
`ensure-subvolume`、`snapshot`、`snapshot-prune`、`prune`、`delete`、
`list` 白名单命令，不执行 shell；
它从 `PKEXEC_UID` 取得调用者、要求路径位于调用者家目录、校验源目录归属与
btrfs 子卷属性、快照目录权限和快照名格式，删除只允许 `jing-` 前缀的目标。
UI 删除快照需要两次点击确认（按钮变为“确认删除”），helper 再校验目标。

“自动快照”默认关闭；开启后每轮 Agent 结束尝试创建快照。默认情况下每次
特权 helper 操作经过 Polkit 认证；设置面板“备份”页可开启“备份授权缓存”，
通过受控的 root helper 服务减少重复授权（见下）。快照是本地、只读的历史版本，会保留
已删除的敏感数据，也不替代异地备份。`jing.backup_helper` 在支持用户命名空间
和 btrfs 家目录测试时验证子卷初始化、只读快照创建与列表；删除真实快照
需要 root/Polkit，未在自动测试中执行。

### 备份授权缓存与常驻 helper

设置面板的“备份”页有“授权缓存”图形开关（app_settings
`btrfs_helper_authorization_cache`，默认关）。关闭时仍按旧路径：每次
btrfs helper 操作由 `pkexec` 单独认证一次。

开启后，第一次实际 helper 操作在需要时启动一个受 TTL 限制的 root helper
服务：

- 应用通过 `pkexec systemd-run --unit=... --property=RuntimeMaxSec=1800 ...`
  启动 `helper serve <uid> 1800`；
- 服务只在抽象 Unix socket `libliui-jing-backup-<uid>` 上接受同 uid 连接；
  对端 uid 由 `SO_PEERCRED` 校验；
- 每个请求由服务 fork/exec 同一个 helper，只接受
  ensure-subvolume/snapshot/snapshot-prune/prune/delete/list 白名单操作，
  并按请求方 uid 设置 PKEXEC_UID；
- 授权缓存默认有效 1800 秒；TTL 到期或用户在设置中关闭时停止，下次操作
  再请求一次授权；
- 缓存开启但服务无法启动/不可用时，helper 操作直接报错，不静默再弹一次
  `pkexec`；
- 这只缓存本次授权的 helper 能力，不改变 `/etc/polkit-1` 规则，也不缓存
  其他 `pkexec` 命令。

该服务依赖本机 `systemd-run`；如果没有 systemd-run 或 Polkit，授权缓存
会启动失败，关闭缓存即可回到每次授权。helper daemon 不跨登录/重启永久
常驻，退出后没有文件残留。`jing.backup_helper` 在用户命名空间验证
`serve` 的 ping/list/shutdown 协议，真实 systemd-run/Polkit 启动需在本机
重新安装 helper 后验证。

自动快照使用 `jing-auto-` 名称；保留策略按时间桶只保留一份：最近 24 小时
每小时、14 天每日、8 周每周、6 个月每月。`jing-pre-restore-` 保留最近
7 天每日一份并始终保留最新一份；`manual` 和 Agent 的 `ai` 快照不自动
清理。启用保留且新 helper 支持 `snapshot-prune` 时，同一次 helper 调用
会提交清理列表；旧 helper 不带清理能力，应用会在 retention
启用时按 `btrfs_auto_snapshot_cap`（默认 64）停止自动快照，避免无界增长。
磁盘剩余低于 256 MiB 时跳过自动 Git/btrfs 备份。更新 helper 后需重新
安装到 `/usr/local/libexec/libliui_jing_backup_helper` 才能启用自动清理。
自动快照还有最小间隔（`btrfs_auto_min_interval_seconds`，默认 300 秒；
设为 0 关闭）以减少重复 Polkit 交互；间隔未到时直接跳过。

### Git 备份历史轮换与归档

Git 提交是线性祖先链，不能像 btrfs 那样直接删除中间提交。景不重写提交
哈希；备份页签的“Git 历史轮换”默认开启（`git_history_retention_enabled`），
在以下时机运行（`retain_git_history_json`）：

- 景启动时；
- Agent 的 Git 备份任务中；
- UI Git 备份完成后的异步 `backup.git.history` 任务。

活动裸仓达到下列任一阈值时，会原地轮换为
`<repo>.archives/<YYYYmmdd-HHMMSS>/`，并重新初始化活动裸仓：

- `git_history_rotation_max_commits` 默认 2000；
- `git_history_rotation_max_age_days` 默认 180（最老提交年龄）；

轮换前建立归档目录、成功后把旧 `backups.target` 记录改指向归档路径；
原提交哈希不改变，仍可直接用 `git show`/恢复。新活动仓暂时为空，下一个
Git 备份会创建新基线提交。归档根也纳入备份写路径 guard，Agent shell
不能直接删除它。

归档超过 `git_history_archive_retention_days`（默认 180）后可自动清理，
但只删除其全部存活备份记录都是 `origin=auto` 或 `origin=checkpoint` 的
归档；只要包含 manual、agent 或 pre_restore 备份，整个归档保留。最新存活
Git 备份所在归档也始终保留。删除目录成功后才把相关备份记录标记
`deleted_at` / `git history retention`。检查点提交不会单独触发轮换，会
随下一次 Git 备份或下次启动纳入轮换。

### 用户主动恢复

“恢复”页签列出 `backups` 表中目标仍存在的 Git 备份和 btrfs 快照。点击
一行后先做只读比较（Git 用 `git diff --name-only`，btrfs 快照用
`rsync -anc -i` 的 dry-run），列出当前工作区相对该备份修改或缺失的文件；
此时不会写入工作区。文件列表支持滚轮、逐项勾选，底部提供“恢复选中”和
“恢复全部”；Agent 没有恢复命令，恢复只能由用户通过界面发起。

恢复前一定先留安全备份，失败则中止恢复：

- Git 备份：在选中的外部 bare repo 中为当前工作区创建一个 `pre-restore`
  提交（无变化时沿用现有 HEAD）；
- btrfs 快照：通过 `pkexec` helper 为当前工作区创建 `pre-restore` 只读快照。

安全备份也会写入 `backups`（`pre-restore` 消息），随后才执行恢复：Git 用
`git checkout <commit> -- ...`，btrfs 快照用 `rsync -aI`（选中文件使用
relative 路径）。恢复使用当前工作区作为目标，恢复全部只覆盖备份中存在的
文件，**不会删除**当前工作区后来新增的文件。

每次恢复在 `operations` 表中记录一条 `tool = restore` 的操作，包含备份
kind/ref、选中路径（或 `all`）、开始/结束时间；它不写会话事件，因此
`event_seq/result_seq` 为 0。快照比较/恢复依赖 `rsync`；Git 恢复保留备份
库中的提交。

### 离线恢复包

恢复页签选中备份后点击“导出离线包”，通过原生目录选择器指定一个导出
目录；导出不会修改工作区，后台执行：

- Git 备份：`git bundle create <dir>/jing-recovery-git-<ref>.bundle HEAD`，
  并写同名的 `.txt` 说明和 `.sh` 恢复脚本；bundle 包含 HEAD 历史，选中的
  提交必须位于 HEAD 历史中（否则导出直接报错）；
- btrfs 快照：用 `rsync -a` 将只读快照复制为
  `<dir>/jing-recovery-btrfs-<snapshot>/`，并写 `.txt` 说明和 `.sh` 恢复
  脚本。

恢复脚本都接受一个目标目录参数：Git 脚本 `git clone` bundle 后 checkout
所选提交；btrfs 脚本用 `rsync -a` 把导出的快照副本复制到目标目录。脚本
和导出物本身是普通用户拥有的文件，系统级/离线恢复由用户在 live 环境或
故障恢复环境挂载目标文件系统后主动运行；景不自动执行系统级/根文件系统
恢复。`jing.recovery` 验证 bundle 导出、快照副本导出及两个恢复脚本。

### 选择性状态备份

“备份”页左列的状态备份区用于备份景自己的状态，默认只纳入：

- `jing.sqlite3`：通过 SQLite online backup API 生成一致副本，不复制运行中
  的 WAL/SHM 文件；
- `archive/jing-archive.sqlite3` 与 `archive/blobs/`：同样用在线备份/按
  目录复制；
- `blobs/` 与 `tools/`：按目录递归复制。

默认排除 `deepseek-account.json`、`deepseek-device.json`、`exports/`、
`snapshots/` 以及任何未列入白名单的文件。用户选择状态备份目录后点击
“立即备份景状态”，会在该目录下生成唯一的
`jing-state-YYYYMMDD-HHMMSS/`，并写入 `README.txt`、数据库、blobs 和
tools；内容先写入隐藏的临时目录，完成后再整体 rename 为最终备份目录，
避免崩溃留下半个可见备份；备份记录写入 `backups`（`kind=state`）。备份目录不能位于状态目录
内。状态恢复需要先停止景，再按备份目录中的 README 离线复制数据库、blobs
和 tools；景不自动替换运行中的数据库。

状态备份自动保留（`app_settings.state_retention_enabled`，默认开，状态
页签可切换）：始终保留最新一份，最近 24 小时内全部保留，之后按 14 天每日、
8 周每周、6 个月每月各保留一份，更旧或被同桶覆盖的删除。与 btrfs 快照
不同，当前状态备份没有单独的 auto origin，手动/AI/未来 auto 记录都参与
保留；删除前校验目标必须是绝对路径、`jing-state-*` 普通目录且不与状态
目录重叠，删除成功后才把 `backups` 记录标记 `deleted_at` 并写
`state retention`。清理会在景启动、打开开关、Agent 状态备份完成后以及
UI 状态备份完成后的异步维护任务中执行；关闭开关不会删除任何状态备份。

### 热库容量限制与写入降级

`SessionStore::storage_stats()` 统计热库主文件/WAL/SHM、sessions、events、
operations、artifact 的行数与文本字节，以及磁盘剩余空间；Agent 通过只读
工具 `memory_status()` 读取这些数字和当前限制。两个 app_settings 控制写入：

- `memory_db_limit_bytes`：热数据库（主文件+WAL+SHM）默认上限 1 GiB；
- `memory_blob_limit_bytes`：artifact 文件总量默认上限 512 MiB；
- 设为 0 表示该项不限制。

当超过热库或 blob 限制时，`put_artifact` 返回明确错误；普通事件写入仍继续。
若 >16 KiB 的事件本应写入 artifact，`append` 会降级为前 2 KiB 的有效 UTF-8
预览并附加“存储降级：完整内容未保存”标记，事件不会丢失，FTS 只索引这份
预览；`memory_status` 的 `degraded` 反映当前是否处于超限状态。写入背压
与冷归档是两条独立路径：即使 artifact 写入被截断，已有旧数据仍会按下面
的冷归档规则迁移。

### 冷归档（events / operations / blobs）

冷库是状态目录下的 `archive/jing-archive.sqlite3`，包含
`archived_events`、`archived_operations` 及各自的 FTS5 表；被移走的
artifact 文件位于 `archive/blobs/<id>`。热库仍保留 `sessions` 行，所以
侧栏会话列表和最老事件引用不会消失。

- `memory_archive_enabled` 默认开，`memory_archive_days` 默认 90；景启动
  和 Agent 每轮结束时，把非当前会话中 `updated_at` 超过阈值的整会话
  events/operations（以及 session_state、user_checkpoints）移到冷库；
- 如果热库超过 `memory_db_limit_bytes`，同样的维护会忽略年龄阈值，按
  `updated_at` 从旧到新迁移非当前会话，直到热库回到限制以下；
- 当前会话永不归档；整会话迁移前保留原始事件/操作 id 与 seq；仅当某个
  artifact 不再被任何热事件引用时才把它移到 `archive/blobs/`；
- `archive_retention_days` 默认 365；归档维护时删除 `archived_at` 超过
  该天数的归档会话（连同其冷库 events/operations/state/checkpoints、FTS、
  `archived_sessions` 映射和热库 `sessions` 行）；设为 0 关闭自动清理；
- `session_search`/`memory_search`/`operation_search` 同时查热库与冷库
  FTS；`session_read`、`operation_by_id`、`read_artifact` 有冷库回退；
- `switch_to` 打开一个已归档会话时会把它的事件/操作移回热库（保留 id/
  seq），从而继续编辑和追加；已移动的 blob 仍可经归档路径读取；
- 冷归档文件是单个 SQLite 文件，不是月度分片；自动清理只对过期归档会话
  生效，未引用的冷 blob 暂不单独垃圾回收。`state_backup` 会通过 SQLite online backup 复制归档数据库并复制
  `archive/blobs/`，因此离线状态备份包含冷数据。

外部 Agent 可以通过 World 的 `session.new/list/open` 命令调用同一套会话路径；
`jing.session` 节点提供当前会话 id/标题。右侧系统消息以
`jing.message.*` 的 `role=log` 节点投影，因此外部 Agent 也可以观察系统流
（超过 16KB 的条目 `value` 为头尾预览，完整文本用节点 id 中的 entry id 查会话
记录）。

景的 Agent 可以按需回忆历史：

```text
session_search(query?, session_id?, since?, until?, limit?, channel?, kind?)
                                              # 默认搜索全部本地会话；
                                              # since/until 时间窗（-30m、now、
                                              # YYYY-MM-DD HH:MM[:SS] 本地时间、
                                              # Unix 秒/毫秒），query 为空时按
                                              # 时间窗列出事件（旧→新）；
                                              # channel=conversation/system，
                                              # kind=user/assistant/process/
                                              # tool/error/meta 过滤
session_compare(session_a, session_b, limit?)   # 比较两个会话/分支的公共前缀与分叉后事件
session_merge(source_id, target_id, from_seq?, to_seq?, limit?)
                                              # 将分支事件追加到目标会话；默认只合并公共前缀后的事件
session_read(session_id, after_seq?, limit?)  # 按 seq 读取事件窗口
artifact_read(artifact_id, offset?, max_bytes?) # 读取大内容范围
operation_search(query?, workspace?, since_ms?, until_ms?, limit?)
                                              # 结构化操作账本
memory_search(query?, since?, until?, limit?)    # 会话/操作/备份统一检索；
                                              # since/until 同 session_search，
                                              # query 为空时按时间窗列出三类
memory_status()                                # 容量/降级 + 本地缓存/CPU/RAM/加速器探测
operation_context(operation_id, journal_limit?)
                                              # 操作+事件+备份+journal
backup_status(limit?)                          # 当前配置/helper/最近备份引用
backup_search(query?, kind?, before_id?, limit?) # 旧备份分页搜索
backup_inspect(backup_id, path?, max_bytes?)   # 列出或读取备份内容
backup_compare(backup_id_a, backup_id_b, limit?) # 比较同类型备份的两个时间点
recovery_preview(backup_id, limit?)            # 只读比较 Git/btrfs 备份
recovery_apply(backup_id, paths?, all?)        # 恢复选中或全部文件
backup_run(kind)                              # 创建 git/btrfs/state 备份
backup_verify(backup_id)                      # 检查备份健康并记录验证时间
job_poll(job_id, wait_ms?)                    # 查询异步任务状态（可阻塞等待）；
                                              # wait_ms 最大 300000
job_cancel(job_id)                            # 排队立即取消；运行中安全阶段停止
job_retry(job_id)                             # 失败/取消任务按原请求重新排队
kimi_batch(action, batch_id?, requests?, jsonl?, completion_window?)
                                              # Kimi 离线 Batch API：
                                              # submit/status/results
memory_note(action, text?, id?, limit?)       # 长期记忆 add/list/delete
todo_write(todos[]) / todo_read()             # 会话待办清单（覆盖式）
fs_edit(path, old_string, new_string, replace_all?)
                                              # 文本精确字符串替换
backup_drill(backup_id)                       # 临时目录真实恢复演练（异步）
journal_query(since?, until?, scope?, boot?, unit?, comm?, pid?,
              priority?, query?, limit?)       # 按需查询 systemd journal
web_search(queries[])                         # 联网搜索 1-5 个查询，合并最多 10 个来源

World: session.search / session.read / artifact.read /
       desktop.windows / desktop.activate_window
```

`session_read_json()`（`session.entries` 的返回体）带 `has_more` 与
`next_after_seq`：先读 `limit` 条，再多探测 1 条判断是否还有下一页。
`SessionStore::read_entries()` 的上限是 10000（`Agent::session_read` 工具
层仍限制 1..200）；远程会话窗口的 mirror 在首次拉取与打开未镜像会话时
按 5000 条一页循环拉取直到 `has_more=false`（旧 server 没有 `has_more`
时以“整页 5000 条”作为还有下一页的信号），不再被旧的 200 条钳制截断；
`SessionStore` 内部持有一把递归互斥量（`mutex_`，随移动构造转移）：
所有方法和访问器都加锁，`current_id()`/`current_title()`/
`agent_history()`/`newest_entry_id()`/`model_setting()` 等返回加锁拷贝，
`sessions()`/`entries()` 也返回加锁拷贝；热点路径改用
`sessions_snapshot()`/`entries_snapshot()` 的共享只读快照（写路径失效后
懒拷贝，`draw()`/`sync_world()` 不再每帧复制整份会话），
因此 GUI 的 worker 回调、`AsyncBackupJobs` 线程、RPC 的回合 worker 与
UI/主循环线程可以共享同一个 `SessionStore`；`append()` 返回新事件在本会话
内的 seq（失败返回 0），需要新 id 的调用方直接用它，不再 `append()` 后
再 `newest_entry_id()`（那样会与并发 append 竞争）；RPC 模式因此去掉了
外部 `store_mutex`（40 处 lock_guard）；`append_to()` 只就地更新缓存
summary 并按 `updated_at`/`id` 重排，不再每条后台事件都 `reload_sessions()`
做一次全表查询；后台会话事件同样把完整正文交给 `append()` 路径（超过
16 KiB 走 artifact 预览），不再额外截断到 8000 字符；`append_entry()`
写库失败时返回 0 而不是上一条的 id；`compact_context()` 的摘要请求使用
当前活跃模型（fallback 接管后即 fallback 模型）；

上下文被裁剪时，系统提示会告诉模型使用这些工具回查，而不是要求用户重述。
跨会话长期记忆保存在 `memory_notes` 表（`memory_note`）：`action=add` 存一条
文本，`list` 按 id 倒序列出，`delete` 按 id 删除；同样会在 `memory_search`
的 `notes` 字段里返回（ref `note:<id>`）。每个会话的待办清单存在
`session_todos` 表（`todo_write` 覆盖提交完整列表，`todo_read` 读回），
每一步的动态系统状态消息会显示当前清单。修改文本文件优先用 `fs_edit`（见
下一节），无需整文件重写或 `sed -i`。
这与 SQLite FTS5 和 artifact 存储使用同一份数据，不另建一套历史副本。

`operation_search` 返回命令/工具、workspace/cwd、Unix 毫秒时间、`boot_id`、
`pid` 以及 `exec_host_kind`/`exec_host_id`/`exec_hostname`/`exec_boot_id`，
按时间倒序；`journal_query` 使用原生 `sd-journal` 按需读取
systemd journal，不把日志复制进 SQLite。它支持相对时间（如 `-15m`）、
Unix 秒/毫秒、ISO 本地时间、`now`、`@0`，按 boot/current、unit、PID、
comm、priority 过滤并按消息子串过滤；省略 since/until 时默认只查最近
24 小时，显式 `since=@0` 才扫描全部历史。结果按时间正序返回，包含格式化
时间、`realtime_usec`、`boot_id`、`pid`、comm、systemd unit、priority 和
截断后的 message。扫描有 2 秒软上限（`timeout_ms`，0 为关闭），超时会
返回已扫描条目并置 `timed_out=true`；底层 journal 调用本身不可中断。
日志正文是外部不可信数据；可用 operation_search 的时间/boot/pid 关联
定位对应系统日志。

AI 也可以直接使用备份/恢复能力（无需打开设置面板）：

- `backup_status` 返回当前备份源、Git 库、快照目录、状态备份目录、helper
  状态和最近备份记录，包含稳定 `backup_id`；
- `backup_inspect` 对 Git、btrfs 和状态备份列出文件，或读取单个相对路径；
  文本按 UTF-8 返回，二进制返回 base64，超过上限返回 `truncated=true`；
- `backup_compare` 比较两个同类型备份：同仓库 Git 备份用
  `git diff --name-status --no-renames`，快照/状态备份按文件内容比较，
  返回 `added/removed/modified` 路径与 `summary`；只读，不改变备份；
- `recovery_preview` 只读比较 Git 或 btrfs 备份与当前备份源；
- `recovery_apply` 恢复选中路径或 `all=true`；恢复前自动创建 Git pre-restore
  提交或 btrfs pre-restore 快照，并写入 backups。恢复需要 workspace-write
  或 full-access 权限；状态备份只能在停止景后离线恢复；
- `backup_run` 可以创建 Git、btrfs 或状态备份；btrfs 创建经 Polkit helper，
  可能弹出系统认证；
- `backup_verify` 实际检查 Git 仓库/提交/连接性、btrfs 子卷可读性或状态
  SQLite `quick_check`，并把 `verified_at`/`verification` 写回 backups；
- `backup_search` 支持按 query/kind 过滤和 `before_id` 向下分页，覆盖
  recent window 之外的旧备份；`backup_drill` 把 Git/btrfs/状态备份实际恢复
  到隔离临时目录并核对（Git archive/tar、rsync、SQLite quick_check），
  临时目录由 `mkdtemp` 以 0700 创建，完成后删除临时副本，不触碰当前
  工作区；它也是异步 job；
- `backup_run`、`recovery_apply`、`backup_verify`、`backup_drill` 是异步
  job：返回 `job_id`，用 `job_poll` 轮询到 `succeeded`/`failed`/
  `cancelled`；任务持久化在 jobs 表，长备份/恢复/Polkit 不再阻塞模型
  回合。默认 3 个 worker，用 `git`/`btrfs`/`state` 资源锁隔离同类操作，
  `recovery` 同时持有三类锁；不同类备份可以并行，同类操作和恢复互斥。
  `job_cancel` 对排队任务立即取消，对运行中任务只在安全阶段边界生效；
  `job_retry` 只接受 failed/cancelled 任务，按原 kind/request/call_id
  创建新的 queued job；`job_poll` 返回 `progress` 和 `cancel_requested`；
- `kimi_batch` 是 Kimi Batch API 的离线入口：`action=submit` 把
  `requests`（Chat Completions 请求体数组）或预构建 `jsonl` 上传到
  Files API 后创建 `/v1/batches`（endpoint `/v1/chat/completions`，默认
  `completion_window=24h`），返回 batch_id；`status` 查询状态；`results`
  在完成后下载输出/错误文件，按 `custom_id` 统计成功失败，汇总
  prompt/completion/total/cached/cache_write token，并标记
  `batch=true` 与 `billing_multiplier=0.6`。Batch 不阻塞交互回合，
  缓存命中为 best-effort；提交时去掉 `stream`/`stream_options`，需要
  Kimi API key；
- 可能修改工作区的 Agent 操作（`fs_write`/`fs_truncate`、写 flags 的
  `fs_open`、非只读 shell、`shell_input`、未知自定义工具）会在执行前
  自动创建 Git checkpoint，写入 backups.origin=checkpoint，并以
  `backup_links.role=checkpoint` 链接到该 operation；只读 shell/工具跳过；
- Agent 的 shell 和写路径检查会拒绝触及 Git 仓库、快照目录或状态备份目录
  的写入；shell 检查同时识别工作区/家目录相对路径及 `~`、`$HOME`、
  `${HOME}` 变体，并在出现 helper 文件名时拒绝 delete/prune；
  `btrfs subvolume delete` 也会被拒绝。这是 best-effort 工具层边界，
  仍可通过间接命令/编码绕过，不是文件系统沙箱，也不是隐私/泄密防护；
- operations 的 command/args 以及新写入的 tool 类事件文本会对常见
  password/token/secret/Authorization/Bearer/api_key 等值脱敏；用户/
  助手消息、process/error 事件和 Agent 的运行时/持久化历史仍可能保留
  原始文本；已存在的事件与 artifact 不会追溯重写；
- **Agent 不提供删除备份/快照的工具**；删除仍只能通过设置面板由用户主动
  两次确认；快照删除/自动清理会在 backups 记录 deleted_at/deletion_note。

AI 的回溯闭环按稳定引用连接：

```text
event:<session_id>:<seq>
operation:<operation_id>
backup:<backup_id>
```

`memory_search` 同时查会话 FTS（`events.ts`）、operations_fts
（`started_at`）和 backups（`created_at`），`since`/`until` 时间窗对三类同时
生效；返回的这些引用
可交给 `session_read`、`operation_context`、`backup_inspect` 展开。备份对象
保留 `ref` 兼容字段，同时提供无歧义的 `stable_ref`（`backup:<id>`）和
`ref_value`（实际提交/快照名）。
`operation_context` 会返回操作本身、邻近事件、通过 `backup_links` 显式
关联的 created/restored/pre_restore/checkpoint/turn_backup 备份，以及按
boot_id/时间窗查询的 journal（仅本机操作；远端/`unknown` 操作返回
`available=false` 而不是拿本机 journal 顶替）；UI 在回合开始时记录用户
消息的 event seq，
自动 Git/btrfs/状态备份把 `turn_start_seq` 随 outcome 传下并挂到
`(turn_start_seq, turn_anchor_seq]` 内的全部 operation；旧会话、无显式
起点时退回最后一条 user 事件，再退回锚点前最后一个 operation。journal
内容仍是外部不可信数据。

## 11. 原生文件句柄

景不实现传统的整文件 `read_file` / `write_file` 工具（`fs_edit` 只做
精确字符串替换，不重写未改动的部分）。Agent 直接使用原生文件描述符：

- `fs_open`：按 POSIX 标志打开文件并返回 `handle`；打开时只请求一次用户
  审批，之后同一 handle 上的操作不再重复询问；
- 工具审批卡片（`FE-08` 由全屏遮罩模态改为会话内吸底醒目卡片）：位于 Composer 输入卡片正上方、居中于对话栏，
  不带全屏黑遮罩（上下文保持可见、审批期间可滚动阅读聊天流，点击卡片外部不关闭也不拦截），以细边框与左侧主题色状态竖条、警示图标、
  `待确认` Badge、code_bg 冷灰等宽字体命令预览框和底部按钮栏（细分隔线、32px 按钮，右侧「拒绝」与最右主按钮「允许执行」，左侧「本会话记住/本回合全部允许」）呈现；标题行右侧 `待确认` Badge 左侧提供「展开全部/收起」与「复制命令」ghost 辅助按钮（纯函数 `approval_expand_rect`/`approval_copy_rect` 驱动绘制与点击，窄卡 <450px 自动用短标签），点击展开后卡片向上生长（`approval_panel_rect` 按可用空间最高 476px，折叠态保持 232px，展开态新命令弹出时自动复位收起）且底部四个决策按钮始终原位可见；命令预览改用 `approval_command_display_preview` 按 `cmd_box` 高度折算完整可容纳行数（`caption` 等宽），行数放得下就完整显示、放不下则显示前 N-1 行完整代码 + 一行「其余 N 行未展开」摘要，绝不再用半行硬切或藏起后半段风险命令；「复制命令」直接复制完整未截断的 `approval_command_` 到剪贴板并提示「已复制完整命令」Toast，无需先允许执行；
  除“允许执行/拒绝”外有“本回合全部允许”（键 `A`：本回合剩余审批
  自动通过，回合开始/结束时复位）和“本会话记住”（本会话内相同命令不再
  询问）；World 对应 `jing.approval`（常驻容器节点，仅在有待批请求时带 `allow`/`deny` 等 action 与挂载子按钮）
  及 `jing.approval.allow`/`jing.approval.allow_turn`/`jing.approval.remember`/`jing.approval.deny` 子按钮，以及同名去 `jing.` 前缀的
- 审批卡与过程展开分层（第 29 批）：吸底审批卡标题行右侧的「展开全部 / 收起」与「复制命令」已补入 World 节点 `jing.approval.expand` / `jing.approval.copy`（`invoke` 动作与鼠标点击完全同源，`bounds` 取自 `approval_expand_rect` / `approval_copy_rect`，绘制端 `draw_tracked_button` 同步绑定 `action_node`）；展开态卡片高度改为按完整命令 `measure_document` 实测折行高度计算（下限 232px、上限 `min(476, avail_h)`），短命令展开不再撑出大片空白灰底，长命令仍向上生长显示更多行。副标题与标题文字列（`x+44`）左对齐，`Enter` / `A` / `Esc` 用正文深色突出显示。过程折叠卡展开后的 `[工具]` / `[结果]` 行拆为「标签 run + 正文 run」（`[工具]` 青瓷 caption 标签配正文色 label、`[结果]` 弱色标签缩进配 `text_dim` 摘要，组间 9px / 组内 2px），**两个 run 文本拼接与原行字节完全一致**（保留 `[工具]`/`[结果]` 字面契约）。
- 提问卡键盘/鼠标焦点模型（第 30 批，参照 Claude AskUserQuestion Anatomy 与 ADR 0124）：修复了两个交互缺陷——① 原 `allow_free_text=true` 时键盘事件提前交给文本框并 `return`，底栏却写「数字键选择」（数字键根本选不了选项）；② 鼠标点击自由文本输入框区域在鼠标分支被直接 `return`，无法点击定位光标。现引入 `question_focus_index_`（`-1`=自由文本输入框聚焦，`>=0`=对应选项行聚焦）：自由文本卡打开时默认聚焦输入框可直接打字，纯选项卡默认聚焦选项 0；`↑`/`↓`/`Tab`（含 `Shift+Tab`）在选项行与输入框间移动焦点，焦点在选项时 `Enter`/`Space` 选择当前 Active row、数字键 `1`~`9` 直选对应项，焦点在输入框时数字正常输入、`Enter` 提交文本、`↑` 回到最后一个选项；在选项上直接敲可打印字符自动切回输入框并输入该字符。Active row 用 `accent_soft` 底色 + `accent` 描边 + `accent` 实心序号块（`on_accent` 数字自适应深浅对比）+ 右侧 `→` 箭头明示 Enter 落点；焦点环与 caret 只在输入框聚焦时出现（严格单焦点视觉）。输入框支持鼠标点击定位光标与拖选（复用 `input_text_layout()` 引擎 `position_at` 计算字节偏移）；底栏提示随焦点状态实时显示真实可用按键；World 节点 `FOCUSED` flag 与屏幕焦点同步，`jing.question.submit` / `.skip` 绘制端绑定 `action_node`。
- 四个列表弹层横向一致性精修（第 31 批）：① 冷归档与操作账本外框由写死 600px 高改为与任务中心同公式的高度自适应（`min(min(600, win_h-40), 108 + card_h + 52)`，行数提示由 `set_list_dialog_row_hints` 在快照刷新与绘制时同步，行与按钮矩形零偏移），消灭少量记录时下方大片空白底板；② 操作账本仅在有「重放」按钮的行预留 `112px` 右侧宽度，无按钮行预留 `20px` 让长命令充分伸展；③ 任务中心行右侧新增与右栏终端卡一致的状态 Badge（运行中/停止中用青瓷 accent，失败/非零 exit 用 danger 红，完成/排队用 neutral），副行元数据统一灰阶（错误信息红字），备份任务副行去掉重复的英文 `status` 前缀，文字 `reserve_right` 按 Badge 与停止/取消按钮位置动态精确计算不重叠；任务中心空态改为与其余弹层一致的居中文案；④ 记忆与待办弹层行内按钮高度统一为 `28px`（同步 `memory_*_rect` 纯函数，绘制/World 自动同源），「完成」按钮去掉在白卡上近乎隐形的 `tonal` 改为统一的 `secondary` 细框按钮，待办 `✓` 勾独立画成青瓷 `accent`（正文 `text_dim` 弱化）且保持 `✓  ` 间距不变，「完成/恢复」按钮绑定 World `jing.todo.toggle.N` `action_node`。所有 `jing.jobs.row.*` 的 World `value` 与计数文本保持原契约不变。
- 设置页全 5 tab 横向体检与选中态统一（第 32 批，参照 Daintree settings-pages 语法与 Cherry Studio settings-ui 规范）：① 修复设置页互斥选择器选中态「主次倒挂」——原选中项用 `ButtonKind::tonal`（公共实现仅画 alpha=0.13 薄雾叠层且无描边），在白色分组卡上反而比未选中的 `secondary`（有底有框）更像未选中；现设置页 `btn` 对 `tonal` 选中项统一画 `accent_soft` 实色浅底 + 1px `accent` 细描边 + `accent` 字色（空 label ghost `draw_tracked_button` 承接点击桥与焦点环，文字最后绘于最上层），覆盖「自动/仅账号/仅 API Key」「跟随系统/浅色/深色」「完成后折叠/保持展开」三组，选中一目了然；② 「联网问答模式」从全站唯一的「已开启/已关闭」文字按钮改为与全站布尔设置一致的标准 switch 开关（画在原 `web_chat_button_rect()` 点击热区内部并保留空 label ghost 注册 Tab 焦点桥，World `jing.settings.web_chat` ID/name/invoke 完全不变）；③ 备份页「手动快照」默认说明由 15 字被挤省略的「手动创建一次只读 btrfs 快照」精简为完整可读的「只读快照 · 源目录不变」（补充只读与不动源目录实质信息且不重复标签）；④ 主机页列表下方提示去掉与上方重复的前缀，改为增量行为与指引说明（「当前仅在本机执行命令；开启上方远程连接开关后可添加并切换远程主机。」）。
- 中栏顶栏状态与消息头时间扫读降噪（第 33 批）：① 消息卡头部时间改用专用 `entry_message_time_label`——当天消息只显示 `HH:MM`（去掉重复的 `MM-DD` 与秒数噪音），跨天消息显示 `MM-DD HH:MM`；仅作用于用户卡、助手/通用卡、错误卡、过程折叠卡的头部时间行，实时流 `HH:MM:SS` 截取、冷归档副行、导出文本与备份时间仍走原 `entry_time_label`（`%m-%d %H:%M:%S`）完全不变。② 中栏顶栏右侧复合初始状态「模型 xxx · …」去重：模型名已在底部工具行模型按钮展示，顶栏只显示后半段真实状态描述（如「未配置账号/API key」）；含「未配置」的凭据提示用正文深色 `text` 并在文字左侧画青瓷 `info` 小图标与普通「待命」`text_dim` 灰字区分。`status` 字符串本身与 World `jing.status` 的 `value` 完全不变，忙碌态 Spinner 按实际显示文字实测宽度紧贴左侧。
- Markdown 列表层级与视觉锚点精修（第 34 批，仅景层 `polish` 原地调整 `cached.blocks` 字段，不增删 vector 元素以保证 `cached.desc` 指针有效、零排版核心与 ABI 改动）：无序圆点 `•` 与有序序号（`1. ` 等）由灰字改为青瓷 `accent` 色锚点（与 `☑` 青瓷勾统一），任务 `☑` 保持青瓷勾+正文 `text_dim` 弱化、`☐` 方框弱灰；列表符号与正文间距增加呼吸（`• `→`•  `、`☐ `→`☐  `、`☑ `→`☑  ` 静态字面量赋值）；列表垂直节奏改为组首项 `spacing_before=6px`、一级组内 `4.5px`、嵌套子项 `3px`，嵌套列表 `indent` 在原层级上再加深 `6px` 让父子层级分明。正文超链接保留下划线与 `accent` 色（符合 W3C WCAG 1.4.1 F73/G183 不以单一颜色区分链接的无障碍规范）。
- 多段落引用连续贯穿竖线与呼吸节奏（第 35 批）：原 `document.cpp` 对每个 `QUOTE` block 各画一根自身高度的竖条，导致同一引用块含多个自然段时左侧竖条被段间距断成一节节短棒。现绘制循环识别**连续且 `indent` 相同的 QUOTE 块链**：由链首块画一根总高贯穿圆角竖线（高度 = 首块 `box_height` + 后续各块 `spacing_before + bh` 精确累加，止于链末块 `box_bottom` 不含末尾 `spacing_after`），链内其余块只画行内代码背景与文字不重复画竖条——测量代码与文字 `box_top` 坐标完全不动。景层 `polish` 同步微调引用链间距（链首 `spacing_before=8px`、链内 `before/after=4px`、链末 `spacing_after=10px`），使整组引用成一个视觉单元且与后续正文界限清晰。
- 深色开关 off 轨道槽色可见性与浅色选中底 AA 对比度精修（第 36 批）：深色主题下内卡底色为 `FILL`（`#232D36`），而 `ui::draw_toggle` 的 off 轨道填充色也是 `FILL`，两者零色差导致深槽隐形只剩一颗亮圆钮。公共 `toggle.cpp` 为非 disabled 的 off 轨道增加可选自定义色 `toggle_track_off`（通过已有 `libliui_ui_theme_custom_color` 读取，未配置时回退原 `FILL`，其它主题零影响），景双主题分别配置：深色 `#161D24`（内凹深槽配 1px `border` 细边与 `#BCC8D2` 圆钮，圆钮/槽对比度 9.98:1）、浅色 `#E4EBEF`（柔和浅灰槽配白圆钮）。同时将浅色 `accent_soft` 从 `#E0F2EF` 微调到 `#E3F4F2`，使 `accent`（`#0D7A72`）在 `accent_soft` 上的 WCAG 小字对比度从 4.48:1 提升到 4.57:1（深色 5.86:1 原本已达标）。
- 文本选区快捷复制与扩选（第 37 批）：修复「鼠标拖选消息后按 Ctrl+C 无效」缺陷——原拖选入口 `handle_text_selection_press` 会调用 `set_input_focus(false)` 让输入框失焦，而 Ctrl+C 只写在 `if (input_focused_)` 输入框分支内，导致选中消息后 Ctrl+C 无人响应。现于 `handle_key` 输入框分支之前（重命名/确认/提问/审批/搜索模态均已拦截返回之后，且排除设置面板 `account_panel_open_`）支持：`Ctrl+C` 复制当前文本选区（复用 `selected_text_for_target` 与右键「复制」一致的 `status = "已复制选区"`，不弹 Toast 防刷屏）；`Esc` 在输入框未聚焦且有选区时清除选区高亮；`Shift + 左键点击` 在已有同通道选区上保留原 `anchor` 只移动 `cursor` 到点击位置实现跨屏扩选（不进入拖拽态防松手误拖）。无选区或输入框内 Ctrl+C/Esc 原行为完全不变。
- 双击选中单词（第 38 批）：在消息/文档文本区左键双击（`click_count >= 2` 或 `double_click`）自动选中所在单词（ASCII 字母数字与下划线 `_`、连续 UTF-8 中文/非 ASCII 字符为词字符，遇空白与标点分隔；点在词尾空格边界时归入左侧相邻词，点在空白深处不强行误选）。词边界通过 `EntryViewCache::word_range_at_point` 直接读取与渲染同一份 `document_for_slot(slot, entry).desc.blocks[point.block]` 拼接 runs 文本计算（与 `extract_document_selection` 拼接规则一致），因此 `point.block` 与 `byte` 坐标与选区高亮和复制 100% 对齐。选中后不进入拖拽态，可直接配合 `Ctrl+C` 一键复制（「双击单词 → Ctrl+C」闭环）；折叠工具卡点击、链接点击在选区入口之前已先行处理，原交互不受影响。零公共头文件/ABI 改动。
- 主动停止后台任务的状态语义与防重复点击（第 39 批）：修复「用户点停止，界面却误报红色错误」的语义误导——此前停止后台 shell 任务后任务以非零退出码（如 `exit -1`）结束，终端卡与任务中心 Badge 只按 `exit_code != 0` 一律标成 `danger` 红，且顶栏 `status` 停在半截话「正在停止 shell-1」不恢复。现区分用户主动停止与执行失败：通过 `jobs_snapshot_` 的 `ShellJobInfo.stop_requested`（跨帧保留）与结果头 `cancelled: true`（`parse_shell_display().cancelled`）同步 `TerminalGroup.stop_requested` / `.cancelled` 私有标记，主动停止结束的任务在终端卡与任务中心显示**中性「已停止」Badge**（真正失败才红 `exit N`），终端卡空输出占位显示「（任务已手动停止）」，任务中心副行显示「已结束（手动停止）」；停止请求发出后未结束前按钮立即变「停止中」禁用态防重复点击（`stop_requested` 分支在鼠标点击与 World invoke 两侧都做幂等忽略）；点击停止后台任务的 `status` 统一改为完整陈述「已请求停止后台任务」。World `jing.jobs.row.*` 的 `value`（保留「已结束」字样）与节点 ID 不变。
- 三击选中整段补齐鼠标选区闭环（第 40 批）：在第 37、38 批基础上增加左键三击（`click_count >= 3`）选中当前文本块整段（`paragraph_range_at_point` 返回 `[0, block_text_len]`，与 `document_selection_for_entry` 整块字节范围一致），同一自然段因折行占多个视觉行时也会完整选中整段而不影响下一段。三击分支放在双击之前判断（双击条件改为 `click_count == 2` 或 `<3 && double_click`），避免原 `>=2` 把三击吞成选词。`EntryViewCache` 内把取块拼接文本抽成共用的 `block_joined_text_for_point` 供双击与三击复用。至此形成完整选区闭环：双击选词、三击选段、Shift+点击跨屏扩选、Ctrl+C 复制、Esc 取消。
- Goal 目标条与工具参数中文可读性精修（第 41 批，参照 CherryHQ #25785 目标可视化与 hermes-agent #72244 持久目标指示规范）：① 根治工具参数展开时中文显示成 `\uXXXX` 天书的问题——`display_pretty_json` 原 `parsed.dump(2)` 默认 `ensure_ascii=true`，改为 `parsed.dump(2, ' ', false)` 保留 2 空格缩进美化但中文按 UTF-8 原文输出，所有含中文参数的工具卡（create_goal、update_goal、写文件、提问等）参数区与结果区一致可读；② Goal strip 副行目标文本仅在实际被省略号截断时，悬停约 0.45s 弹出已有深色 8px 圆角 Tooltip 显示完整目标全文（不截断目标完整可见时不弹冗余 Tip）；③ `blocked` 且有 `blocked_reason` 时在轮次 `第 N/M 轮` 后追加展示具体阻塞原因（`danger` 色 caption 并按右侧按钮左界精确截断避让，区分外部凭据阻塞与轮次预算耗尽）；④ Goal 的「暂停/继续」「清除」按钮绘制端 `draw_tracked_button` 补绑既有 World ID `jing.goal.toggle` / `jing.goal.clear` `action_node`。
- 工具参数 JSON 原始键序保留与展开提示分隔（第 42 批）：`display_pretty_json` 原先 `nlohmann::json::parse`（内部默认 `std::map` 按 key 字母序重排），导致展开工具时 `path` 被排到 `bytes` 和超长 `content` 后面、展开先看到无关字段。改用 `nlohmann::ordered_json::parse`（仓库 `src/core/detail/agency/world.hpp` 已有使用的现成类型）保留工具调用原始字段顺序，让 `path` 等主参数排在展开首行一目了然；中文 UTF-8 原文输出保持第 41 批 `ensure_ascii=false` 效果。同时把非 shell 工具展开态与结果续行态头行的提示「（点击收起）」统一改为「  ·  点击收起」中点分隔，与全站链接/提示中点分隔语言一致、不再与标题文字括号粘连。
- 文本右键菜单快捷键提示标注（第 43 批）：公共 `ui::MenuItem` 仅含 label/icon/flags 无 shortcut 字段，为不改公共 ABI 在景层 `draw_text_context_menu` 的 `draw_menu` 之后叠加绘制右对齐弱灰 `caption` 快捷键文字（颜色 `ThemeColor::faint`，基线按 caption `line_height/ascent` 与菜单 label 同款居中公式对齐，矩形右端 `band.right - 10` 右对齐），**不修改菜单 label 文本、188px 菜单宽度与 item_rect 矩形**（World 节点 name 与命中/焦点 bounds 零变化）。标注的快捷键均逐项核对真实键位绑定：输入框菜单撤销 `Ctrl+Z`、重做 `Ctrl+Y`（同时支持 Ctrl+Shift+Z）、剪切 `Ctrl+X`、复制 `Ctrl+C`、粘贴 `Ctrl+V`、全选 `Ctrl+A`；选区/消息右键首项「复制」标 `Ctrl+C`（与第 37 批选区 Ctrl+C 快捷键一致）。
- 右键菜单键盘「复制」顺序 Bug 修复与空壳菜单治理（第 44 批）：① 根治键盘打开右键菜单按 `Enter` 执行首项「复制」选区无效的老 Bug——原键盘 Enter 分支先把 `text_context_menu_target_` 清成 `none` 再调用 `text_context_menu_action(action_idx)`，而第 0 项内部用 `selected_text_for_target(text_context_menu_target_)` 取通道选区，导致参数变 `none` 恒返回空串不执行复制（鼠标点击分支本来顺序就是先 action 后清状态所以鼠标一直正常；测试剪贴板残留还会把「没复制」伪装成「复制错了」）。现键盘 Enter 顺序改为与鼠标完全一致：先 `text_context_menu_action` 后清 `target`/`focus`。② 消除消息/系统流空白处右键弹出的「全项禁用空壳菜单」——原空白处右键 `entry_id=0` 无分支项，只剩唯一一项无选区时禁用的「复制」，既点不了键盘也无可用项；现于右键打开源头检查非输入框菜单且 `selected_text_for_target` 为空、`branch_entry` 与 `entry_id` 均为 0 时直接把 `target_` 置回 `none`（不画菜单也避免隐形菜单状态拦截后续键盘）。现有槽位映射 `slots[focus_idx]` 跳过分隔线与禁用项经 `wl-paste` 实测验证正确。
- 下拉菜单键盘首次落点与跨菜单焦点重置（第 45 批）：① 权限菜单安全防误触——原 `handle_overlay_menu_key` 在菜单刚打开（无键盘焦点项）时第一次按 `↓` 就从当前 `checked` 项 `+1` 跳到下一项：权限当前为「工作区内修改」（第 2 项）时按一下 `↓` 焦点直接落在「完全权限」上，再按 Enter 即误放权。现改为：无键盘焦点项但存在 `checked` 项时首次 `↑`/`↓`/`Tab` 先落在当前 `checked` 项本身（看清当前位置，再按一次才移动）；无 `checked` 项（如会话右键菜单）时 `↓` 落首项、`↑` 落末项，`Home`/`End` 直达首末项。② 跨菜单脏焦点继承修复——原打开模型/权限/会话菜单的 6 处入口（鼠标 toggle 2 处、World `jing.model`/`jing.permission` toggle 2 处、会话右键菜单打开 2 处）都不重置 `overlay_menu_focus` 与 `menu_key_nav`，导致上一个菜单键盘导航留下的焦点下标被下一个菜单继承串台。新增公共辅助 `reset_overlay_menu_keyboard_state()` 在六处打开入口统一重置，彻底杜绝跨菜单残留焦点。模型/权限/会话菜单的键盘 `Enter` 均先拷贝 `node_id`/目标 `id` 再执行 `world_action`，经审计无文本右键菜单那类顺序问题。
- 弹层内 Tab 焦点游标循环推进与待办键盘可达（第 46 批）：① 根治弹层内 Tab 卡死在首项——`handle_tab_focus_or_escape` 的弹层分支原先每次先 `focused_control_id.clear()` 再取 `scoped.front()`（Shift+Tab 取 `back()`），任务中心、账本、冷归档、记忆与待办、设置五个弹层内无论按多少次 Tab 都停在第 1 个按钮。现保留 `prev_focus` 后清空旧焦点，候选按视觉行列 `(floor(rect.y/24), rect.x)` 稳定排序去重并从 prev_focus 下标做 `(idx ± 1 + n) % n` 循环推进（无有效焦点首次进入时正向落首项、Shift+Tab 落末项），同步维护 `button_states_` 焦点环。② 记忆弹层待办切换按钮 World ID 是 `jing.todo.toggle.N`，原不在 `jing.memory.` 前缀下导致 Tab 候选过滤与 Enter/Space 触发双双跳过；现引入按当前实际打开弹层精确匹配的作用域函数 `in_active_panel_scope`（memory 弹层同时放行 `jing.memory.*` 与 `jing.todo.*`，Tab 候选与 Enter/Space 归属共用同一判定，并消除 A 弹层打开时可误触 B 弹层前缀节点的跨弹层白名单漏洞）。验证：虚拟 KWin 焦点环像素包围盒追踪确认正向 Tab 按「关闭 → 左1删除 → 右1待办完成 → 左2删除 → 右2待办完成 → 回到关闭」精确闭环，连续 Shift+Tab 反向逐格推进；Tab×3 聚焦待办「完成」按 Space 后 SQLite `session_todos.status` 变为 `completed`。
- 设置面板按钮与文本输入框 Tab 键盘可达补全（第 47 批）：① 设置面板 `app_panels.cpp` 中 19 处按钮在 World 投影 `app_world_projection.cpp` 里早已发布 `jing.settings.*` 按钮节点、且 `settings_action` 已支持对应 invoke（与鼠标点击核心动作同源），但绘制侧 `btn(...)` 漏传第 5 参 `action_node`（默认 `nullptr` 使 bridge 的 `action_node` 为空且 `key` 退化为几何串 `r:x_y_w`），导致这些按钮进不了 Tab 候选、确认框关闭后的 `restore_focus`（如 `jing.settings.hosts.delete.N`）也匹配不上焦点环。本次逐一核对 ID 与矩形一一对应后为 19 处 `btn` 补传既有 World 节点 ID（不新增/不改任何 World 节点 ID）：账号登录/退出 `account.action`、认证方式三按钮 `auth_mode.*`、选择工作区 `workspace.pick`、外观三按钮 `theme.*`、思考折叠两按钮 `reasoning.*`、添加/删除主机 `hosts.add`/`hosts.delete.N`（后缀核准为 `index-1` hosts 下标）、备份选择与运行 `backup.pick/run` 和 `state.pick/run`、快照初始化/创建/删除 `snapshots.initialize/create/delete.N`、恢复页 `recovery.go_backup/restore_selected/restore_all/back/export`。② 设置弹层两个文本输入框（账号页 Kimi API key、主机页主机地址）正式纳入弹层 Tab 序列（与按钮统一按视觉行列排序去重、循环游标推进）：聚焦输入框时设 `kimi_input_focused_`/`host_input_focused_` 并同步 IME（`sync_text_input_state`）、保持 `focused_control_id` 为空不画任何按钮焦点环；从输入框 Tab 移出到按钮时退出输入框焦点并只画按钮焦点环。③ 修复弹层输入框聚焦期间 Enter/Space 被残留 `focused_control_id` 劫持触发按钮的问题（`handle_tab_focus_or_escape` 的 Enter/Space 分支增加 `!kimi_input_focused_ && !host_input_focused_` 条件，回车顺流执行 `save_kimi_api_key()`/`start_add_remote_host()`、空格归输入框）。零公共 ABI 与 World 节点 ID 变更。验证：虚拟 KWin 实测工作区页 Tab 依次经过「关闭 → 选择工作区目录 → 跟随系统 → 浅色 → 深色 → 完成后折叠 → 保持展开 → 关闭」8 目标完整闭环；账号页 Kimi 输入框第 3 次 Tab 聚焦，输入含空格文本后回车 SQLite `kimi_api_key` 精确写入 `sk-p47-abc tail` 并恢复掩码显示，再 Tab 移出后「自动」按钮亮焦点环且空格文本不再进入输入框（像素变化 0）。
- 审批卡片非阻断键盘输入恢复与焦点同源修复（第 48 批）：审批卡片设计为「吸底非阻断卡片」（无全屏遮罩，鼠标点击卡片外部放行、可滚动聊天流），但键盘实现与之矛盾且存在安全级误放权隐患：① 原 `handle_key` 的 `if (approval_command_)` 分支在输入框分支之前无条件拦截并 `return` 一切按键——输入框聚焦时用户在底部打字会被全部吞掉，敲字母 `a` 直接触发 `resolve_approval(true, true)` 批准本回合全部命令，按 `Enter` 直接批准执行待审批 shell 命令，连 Tab、方向键翻历史、Ctrl+V 粘贴也全被吞掉；② 该分支还覆盖了标准焦点分发，导致按 Tab 把焦点环移到「拒绝」按钮上时按 Enter 仍强执「允许」（高亮与实际执行不一致）；③ `handle_tab_focus_or_escape` 主界面分支把 `approval_command_.has_value()` 列入 `other_text_input` 黑名单直接 `return false`，使审批期间 Tab 完全成为死键。修复：重写审批键盘分支为精细分流——输入框聚焦时打字、字母 a、Enter 发送补充消息、Ctrl+V 粘贴全部顺流回输入框，Esc 仅退出输入框焦点不误拒审批；输入框未聚焦且无上层弹层/菜单且无按钮焦点时才响应副标题承诺的裸键快捷键（`Enter` 允许一次、`A/a`（无修饰键）本回合允许、`Esc` 拒绝）；存在按钮焦点（`focused_control_id` 非空）时 Enter 放行给 `handle_tab_focus_or_escape` 按焦点节点 invoke 执行高亮按钮、Esc 先清按钮焦点再按一次才拒批；从 `other_text_input` 移除 `approval_command_.has_value()` 恢复审批期间 Tab 在可见按钮间循环。审批卡片副标题快捷键提示改为随输入焦点状态动态同源切换：输入态显示「景请求执行以下系统操作   输入中 Enter 发消息 · Tab 选按钮」，退出输入态自动恢复原文案「Enter 允许 · A 本回合允许 · Esc 拒绝」。验证：虚拟 KWin 假模型真实触发 shell 审批（`touch` 文件落盘断言）四组测试全过（打字含 a 正常入输入框不批准、输入态回车发送补充不批命令、Tab 第 6 步聚焦「拒绝」回车真拒绝且文件未生成、非输入态副标题 Enter 真执行允许并生成文件）。
- 设置开关行键盘 Tab 焦点桥与居中焦点环统一（第 49 批，参照 WAI-ARIA Switch Pattern）：设置页 7 个布尔开关中只有第 32 批改过的「联网问答模式」绑了空 label ghost 焦点桥（且桥矩形沿用旧文字按钮 104×30 宽块，开关缩在最右端导致焦点框偏左）；其余 6 个开关（主机页「当前执行主机」行右侧的允许远程连接、备份页的「自动备份」「历史轮换」「自动保留」「自动快照」「授权缓存」）只画了 `draw_settings_switch_row` 开关轨道，没有进按钮 bridge，Tab 走不到、也画不出焦点环（而它们的 World 节点 ID 与 `settings_action` invoke 早已存在且与鼠标点击同函数）。现把 `app_panels.cpp` 的 `switch_row` lambda 扩展可选第 4 参 `action_node`：非空时注册统一的紧凑居中焦点桥矩形（以 40×22 开关轨道四周各扩 8px 得 56×32，随开关中心对齐，y 与行基线对齐不影响同行排序桶），并同步传递 `disabled` 状态使禁用开关不进 Tab 候选。绘制顺序改为「先画 ghost 焦点桥、后画开关轨道」——避免公共 `draw_button` 的 ghost hover 实色 HOVER 底色后画把开关轨道盖灰一层。鼠标点击仍保留整行热区（点行文字也可切换开关），World 节点 ID 与 bounds 完全不变。验证：虚拟 KWin 实测备份页「自动备份」第 3 次 Tab 即聚焦（焦点框实测宽 61 高 37 居中套在开关上），按 Space SQLite `git_backup_enabled` 从关切到 '1' 再切回 '0' 可逆生效；「联网问答模式」焦点框宽度由原先偏左宽块收窄为 55px 居中套开关；主机页「当前执行主机/远程连接」开关第 2 次 Tab 即可聚焦。
- Toast 通知位置改为中栏底部居中并避让审批卡（第 50 批，参照 Material Snackbar 不遮主操作按钮规范与桌面聊天应用惯例）：原 `draw_toast_overlay` 把 Toast 固定在窗口右下角（`window_width - tw - 24, window_height - 20` 向上叠）——右栏展开时缩在右栏最底角远离中栏用户的复制/导出操作点，右栏折叠或窗口较窄时则**直接盖住底部 Composer 的「发送」主按钮**（实拍铁证：Toast 白框把发送按钮下半截盖掉）。现改为停靠在 `conversation_rect()`（中栏对话流可视区域）底部居中（底部锚点 `conv.bottom - 10`，位于输入框面板上方约 24px 处）：`tx = conv.x + (conv.width - tw)*0.5f` 水平居中且矩形严格限制在对话流宽度内（`max_toast_w` 取 360、窗宽 40%、conv.width-16 三者最小值防窄窗溢出）；吸底审批卡打开时底部锚点自动抬到 `approval_panel_rect().y - 10`（绝不遮审批卡按钮栏）；多条向上叠放（间隔 8px 不变）的封顶线改为动态 `max(conv.y + 8, Goal 条底 + 8)` 不越顶栏/Goal 条。`push_toast` 原有的最多 3 条队列与 3.6s 过期逻辑、图标/错误样式、文本省略截断及鼠标穿透（不拦截点击）均保持不变。Tooltip 触发（450ms 悬停、弹层/菜单打开时不弹）与位置避让（下方优先、底边越界翻上方、左右 8px 边距）经核查已规范，未做多余改动。验证：虚拟 KWin 实拍对比确认右栏展开与折叠两场景下 Toast 均端正居中于中栏输入框上方、发送按钮完整露出（实测 Toast 中心 x=539 与中栏中心 540 像素级对齐）；审批卡弹出期间触发复制 Toast 后，审批卡底部按钮栏区域像素与无 Toast 时差异为 0（完全不遮挡）。
- 右栏终端卡片输出折行排版与命令锚点精修（第 51 批）：终端卡固定 68px 输出框原先有三个可读性/排版瑕疵——① 长单行超宽用 fit_mono 中段省略（如 `ok: depl…nd all artifacts verified` 把主语拦腰截断），而框内明明还有高度可折行显示；② 超 3 行时「省略前 N 行」文字画在第一行 mono 文本同一基线的右侧并扣减首行宽度，既挤压首行导致更多截断（`Compil…g module_alpha.cpp  省略前 1 行`）又挤成一串；③ 块高公式写死 `mono_ascent*2 + mono_lh*2`（约 56px）导致只有 1 行文本时垂直位置偏上。现改为：① 按像素宽度把逻辑行拆成多个视觉行（`wrap_mono_line`，UTF-8 多字节字符步进边界安全，按 mono 实测像素宽超宽换行——与真终端按列折行一致），保留末尾视觉行让最新输出与错误关键状态完整呈现；② 「… 上方省略 N 行」在输出框顶部独占一行弱灰提示（18px 高），下方完整放 2 行满宽 mono 正文（无省略时放 3 行），提示绝不侵占任何正文行宽度；③ 块高按实际绘制行数计算（`mono_ascent + (body_rows-1)*mono_lh`）做精确垂直居中。同时在终端卡头部命令左侧加青瓷 `accent` 色 `❯` 提示符锚点（命令文字右移至 card.x+26 并同步从 `title_max_w` 扣除 14px 避让右侧 Badge），并删除已不再使用的旧 `fit_mono` lambda 保持零新增警告。卡片高度（116px）、输出框矩形（36/68）、滚动、点击、World 节点与 bounds 全部保持不变。验证：虚拟 KWin 用本地假模型真实执行 shell 命令产生原生终端组，实拍浅色/深色 Before/After 确认长单行 3 行完整折行展示、末尾状态全露出、省略提示独立成行不挤正文；「实时流」页签原有完整 stdout 展示经核查未改动。
- 底部 Composer「完全权限」放权态琥珀警示高亮（第 52 批，参照 VS Code 状态栏警示色与终端 Agent 放权提示惯例）：工具行权限按钮原先在 `full_access`（完全权限，免审批执行任意命令与文件修改的持续放权状态）时只用普通 `ButtonKind::tonal` 浅青瓷色——与用户「只是点开权限菜单看一眼」的选中高亮颜色完全相同，常驻放权状态毫无警示辨识度。现新增景主题自定义琥珀警示四色 `warn_soft` / `warn_hover` / `warn_fg` / `warn_edge`（浅色奶油琥珀软底 `#FBF1DE` + 深琥珀文字 `#8F5408`，深色暖琥珀暗底 `#3B2E1B` + 亮琥珀文字 `#F2B861`，双主题文字对比度均 > 5.5:1 超 WCAG AA）；景层 `draw_tracked_menu_button` 增加内部默认参数 `bool warn_tone = false`（非公共头文件/ABI 变更），`warn_tone && !disabled` 分支自绘琥珀软底 + 1px 琥珀细边 + 暖琥珀文字/锁图标/chevron，并保留 hover 底色切换与键盘 focus_ring 焦点外框（`warn_tone=false` 走原代码逐字不变路径，模型按钮与其他菜单按钮零影响）。权限按钮在 `perm_mode == full_access` 时传 `warn_tone=true`（菜单打开也保持琥珀警示一致），普通 `workspace_write` / `read_only` 保持原 ghost/tonal 不变。World `jing.permission` 的 `id` / `name` / `value` 完全不变，`description` 在 `full_access` 时补充为「当前权限模式：完全权限（自动执行命令与文件修改，无需逐次审批）」（对 AT-SPI 与 Agent 自描述明确风险提示）。另外核查了底部工具行窄窗分配（`composer_toolbar_rects_for_metrics` 已有 deficit 多段裁剪保护）与 Markdown 代码块卡片（公共 `document.cpp` 已把上下紧贴 CODE block 合并画一张圆角外卡，头栏横线为设计分隔线），均无问题未改动。验证：虚拟 KWin 实拍三态对比（常态 ghost / 浅色琥珀警示 / 深色琥珀警示）以及 Tab 聚焦到警示权限按钮时外圈青瓷焦点环清晰完整。
- 空会话欢迎页三张能力卡升级为可用快捷起手卡（第 53 批，参照 NN/g Affordance/Signifier 一致性与 Claude/ChatGPT 模板卡惯例）：空会话欢迎页「编写与修改 / 执行与调试 / 检索与阅读」三张带图标与标题的并排圆角卡片原先注释写「扁平浅灰信息块（非按钮描边，不误导点击）」，鼠标点上去完全无反应、无 World 节点、键盘不可达——但三张并排图标圆角卡在聊天应用里最典型的视觉语义就是「可点击的快捷起手模板」，纯静态反而造成「看着能点却点不动」的认知落差。现按布局同源原则将其升级为真正的快捷起手卡：① 抽取非静态纯函数 `welcome_starter_card_rects(viewport, &roomy)`（公式与原绘制逐像素一致），`draw_empty_state` 绘制循环改为直接消费该纯函数结果；② draw 中紧接中栏 `draw_entries_view` 后调用 `draw_welcome_starter_overlay`，以 `conversation_view_cache_.entry_count()==0`（与 draw_empty_state 的 `no_entries` 同帧同判据）和 `center_tab_ != trajectory` 记录 `welcome_starter_visible_frame_` 与 `welcome_starter_rects_frame_` 帧矩形，叠加绘制鼠标 hover 极浅青瓷底叠层（alpha 0.09）+ 1px accent 描边和键盘 accent 焦点外框，并把三张卡 push 进 `button_bridge_frame_` 使主界面 Tab/Shift+Tab 可循环聚焦；③ 鼠标左键点击命中（在所有弹层/右键菜单拦截分支之后、文本拖拽之前判断 `welcome_starter_rects_frame_`）、World 节点 `jing.welcome.starter.0/1/2`（role=button，bounds 取同一帧矩形数组，仅欢迎页实际显示时发布，不影响任何既有节点 ID 与契约）及外部 `act` invoke 统一调用 `App::apply_welcome_starter(index)`——把引导语（编写与修改→「帮我编写或修改代码：」、执行与调试→「帮我运行命令并排查问题：」、检索与阅读→「帮我查找并梳理项目中的代码：」）填入 Composer 输入框（输入框已有草稿时以空格分隔追加不丢草稿）、光标定位到末尾并聚焦输入框，**不自动发送**由用户确认续写后发送。验证：虚拟 KWin 实测 World bounds [270, 347.92, 172, 86] 与截图卡片像素 rect (270, 348, 172, 86) 重合（误差 <0.5px）；鼠标点击填词聚焦不发送、第二次点击空格追加不丢草稿、外部 invoke 同源、Tab 第 8 步聚焦卡片并画出青瓷焦点环按 Enter 精确填入对应引导语。
- 左栏会话列表与搜索结果行键盘 Tab 焦点桥（第 54 批，参照 WAI-ARIA 焦点与选中态区分原则）：左栏普通会话行（含分支行）和搜索激活时的结果行都由纯绘制函数 `draw_sidebar_row` 绘制（不走 `draw_tracked_button`），因此虽然 World 早已发布 `jing.session.<id>` / `jing.search_result.<sid>.<seq>` 按钮节点且 `world_action` 的 `invoke` 分支早已实现 `open_conversation` / `open_search_hit`（鼠标点击也能正常打开），但主界面 Tab 候选完全不含这些行——键盘用户按 Tab 只能在「新对话 / 导出 / 分支 / 底部导航」间循环，完全无法聚焦和打开任何历史会话或搜索结果。现新增 `App::register_sidebar_row_focus(canvas, vis_rect, action_node)` 在两处 `draw_sidebar_row` 调用后同步调用：把与视觉卡片圆角框完全重合的矩形 `sidebar_session_row_visual_rect(session_view, row_screen_y)`（44px 高）注册进 `button_bridge_frame_`（key 与 action_node 同为 World 节点 ID，action_node 非空故自然进入主界面 Tab 候选、按 `(floor(y/24), x)` 视觉顺序穿插在左栏对应位置），当 `focused_control_id` 匹配该 ID 时用 `ThemeColor::focus_ring` 画外扩 1.5px 的 1.5px 宽焦点外框（与「当前会话」已有的 `accent_soft` 选中底色严格分离——「当前选中会话」与「键盘当前焦点在哪行」两个概念视觉上清楚区分，支持 Tab 浏览非当前会话而不切换它，按 Enter/Space 才经 `world_action` invoke 真正切换会话或定位搜索结果）。鼠标点击仍走原 `sidebar_session_at` 分支、`row_in.hovered` 与 `row_in.selected` 视觉完全不变，不增删任何 World 节点 ID。验证：虚拟 KWin 预造 3 个会话实测 Tab 第 8 步聚焦到非当前会话行画出焦点环、按 Enter 后当前会话 id 从 S1 切换到目标会话；搜索关键词后 Tab 聚焦到搜索结果行、按 Enter 后从 S1 跨会话跳转定位到结果所属会话 B。
- 列表弹层滚轮翻页与数据截断透明性 + 按钮焦点描边同源（第 55 批，参照 VS Code 虚拟列表与 Uno Platform 窗口化无障碍规范）：冷归档（全量装入但只画前 6 条）、操作账本（只拉前 20 条且只画前 6 条）、记忆与待办（笔记拉 50 条只画前 5 条、待办全量只画前 4 条）此前超出上限的数据被静默隐藏，footer 固定文案完全没有截断提示（仅任务中心标注了「仅显示前 6 项」）。现三类弹层统一支持鼠标滚轮翻页浏览完整数据：① 采用「屏幕槽位 `slot` 算矩形/分隔线（`*_row_box(slot)` 等）、数据索引 `index = scroll + slot` 取数据与拼节点 ID 后缀」的严格同源映射——绘制循环、鼠标命中循环、World 发布循环遍历完全相同的可见区间 `[scroll, scroll + visible)`，World 节点（如 `jing.archive.open.<index>`、`jing.memory.delete.<index>`、`jing.todo.toggle.<index>`、`jing.operations.replay.<index>`）的后缀即数据索引、不随滚动漂移，`bounds` 精确等于屏幕槽位矩形，弹层 Tab 候选（来自 `draw_tracked_button` 注册的 `button_bridge_frame_`）只含当前可见按钮，外部 invoke 解析无需二次偏移；② 记忆与待办按两栏卡片中线区分鼠标所在列独立滚动左栏笔记或右栏待办；③ 滚动偏移在快照定时刷新（500ms `tick_due`）与删除刷新时只 clamp 防越界不清零（删除最后一页条目致页码越界时自动回退填满视口不留空），在 6 个打开动作入口（鼠标 3 处 toggle-open 分支与 World invoke 3 处）显式归零；④ footer 超限时实时显示窗口区间（归档「共 N 个归档 · 显示第 A–B 个 · 滚轮翻页 · Esc 关闭」，账本「显示第 A–B / 共 N 条 · 滚轮翻页 · Esc 关闭」，记忆「笔记 A–B/N · 待办 C–D/M · 对应栏滚轮翻页」按需拼接，未超限保持原文案），账本拉取上限从 20 放宽到 50（副标题同步「最近 50 条工具调用」）；⑤ 防虚拟列表「幽灵焦点」（参照 VS Code PR #330945）：滚轮使偏移变化时清除本弹层已滚出视口的按钮 `focused_control_id` 与 `button_states_` 焦点标志，避免先 Tab 聚焦再滚走按 Enter 误触不可见按钮；⑥ 顺带修复全局按钮焦点描边残留：底层 `reduce_pointer` 左键 `PRESS` 会把 `button_states_` 的 `focused` 置 true 且只在按 Tab 时清零，原 `draw_tracked_button` / `draw_tracked_menu_button` 同时判断 `st.focused || view_state_.focused_control_id == key`，导致鼠标先后点过的多个按钮永久同时挂着焦点描边；现统一只看 `view_state_.focused_control_id == key`，绘制焦点环与 World `FOCUSED` 标志严格同源。验证：虚拟 KWin 预造 14 个归档、12 条笔记、9 条待办、25 条只读命令实测全部索引/槽位/DB 副作用/幽灵焦点/焦点环像素断言通过，8 项定点 Python 测试（contract、jobs、background_modal、recovery、agency(PNG)、render、smoke、atspi）全部 rc=0 零 SKIP。
- 任务中心弹层滚轮翻页与全量后台任务可达（第 56 批，参照 Windows Task Manager jumping list 与 Qt 代理索引经验）：任务中心 `jobs_panel_max_rows = 6`，此前虽在 footer 标注了「仅显示前 6 项」但不支持滚动——当有 7 个以上 shell 或备份/恢复任务时，第 7 项之后的运行中任务完全无法在弹层里查看，也无法点击「停止/取消」。现接入与第 55 批三个列表弹层完全同一套的同源窗口映射：① 屏幕槽位 `slot`（0..5）算屏幕矩形（`jobs_row_box(slot, rows)`、`jobs_row_stop_rect(slot, rows)`）与分隔线（`slot > 0`）及徽标避让位置（`badge_right` 同步改用 `slot` 的停止按钮矩形，保证「运行中/已结束」胶囊精确贴在右侧按钮或行右缘左 10px）；合并数据索引 `index = jobs_scroll_ + slot` 取 `jobs_snapshot_[index]` 或 `backup_jobs_snapshot_[index - shell_rows]` 并作为节点与按钮 `action_node` 后缀（`jing.jobs.row.<index>` / `jing.jobs.stop.<index>`）。绘制、鼠标命中、World 发布遍历同一可见窗口 `[jobs_scroll_, jobs_scroll_ + limit)`，`world_action` 中 `jing.jobs.stop.<index>` 解析分支一行未改（后缀仍是快照合并数据索引），未滚动时节点 ID、bounds、`stop.0` 语义与之前完全一致；② 鼠标在弹层内滚轮每次滚动 1 行并钳制在 `[0, rows - 6]`，滚动偏移变化时清除 `jing.jobs.` 前缀残留按钮焦点防止误停滚出视口的任务；③ `refresh_jobs_snapshot()` 每次刷新只 clamp 偏移不清零，重开弹层在鼠标与 World 两个 toggle-open 入口显式 `jobs_scroll_ = 0`；④ footer 超限时改为实时显示「显示第 A–B / 共 N 项 · 滚轮翻页 · 点击右侧按钮结束任务」（未超限保持原文案）；⑤ 刻意不在浏览期间按状态实时重排任务行（依据 Windows Task Manager jumping list 教训与 Firefox about:processes #2090241 报告：实时重排会让正在点击「停止」的行跳走导致误停其它进程，且景 `shell_job_snapshot()` 按 job-id 字典序返回是公共 `Agent` 契约不能改），保持任务行位置稳定、状态徽标原地刷新；⑥ 窗口化语义同样约束外部 Agent：`act` 对滚出可见窗口未渲染的 `jing.jobs.stop.*` 节点直接返回 `unknown node` 拒绝，外部 Agent 不会误触不可见任务。验证：虚拟 KWin + 假 OpenAI 真实拉起 10 个 `sleep 90` 后台进程，实测初始 `[0..5]` → 滚 4 格变 `[4..9]` 且槽位矩形不动、Tab 聚焦 `stop.0` 滚走后按 Return 未误停任何任务（运行数保持 10/10）、滚到 `[4..9]` 点击屏幕首行停止按钮精确停掉 `index=4` 进程（`jobs.value` 变 9/10、`row.4` 变「已结束」而相邻 `row.5` 仍「运行中」）、重开归零、屏幕外节点 invoke 被拒且 invoke 可见 `stop.5` 精确停 `index=5`；8 项定点测试（jobs、contract、render、parallel、smoke、agency(PNG)、background_modal、atspi）全部 rc=0 零 SKIP。
- 设置页小窗口内容区独立滚动与焦点自动滚入视口（第 57 批，参照 solo-ist/prose #154、phase-rs/phase #3407 设置弹层滚动布局经验与 WAI-ARIA 焦点可见性原则）：设置面板 `account_panel_rect()` 高度被 `min(600, window_height - 40)` 压缩，但内部各页卡片偏移全部写死（账号偏好卡底 472、主机列表提示底最高 516、备份左下卡底 528、恢复详情底部操作按钮底 484）——窗口高度低于 570（分屏半高常见尺寸）时卡片直接画出面板圆角外框，而原鼠标逻辑「点击 `account_panel_rect()` 外区域即关闭弹层」导致底部按钮「看得见却一点就关窗」、根本点不到，且右侧内容区没有裁剪 `push_clip`。现按「只滚当前页签内容，固定页头/左侧页签栏/右上角关闭按钮」标准模式实现：① 内容卡片唯一 y 源头 `settings_card_rect` 引入全局内容滚动偏移 `g_settings_content_scroll`（固定 chrome `account_close_rect` / `settings_tab_rect` 及页头标题副标题不经过它、纹丝不动），因绘制、鼠标命中与 World `bounds` 全部统一派生自该函数族，三方矩形自动同步偏移，无需逐处改按钮坐标；② `settings_content_viewport_rect()` 划定右侧内容视口（`panel.y+96` 到 `panel.y+panel.height-14`），用 `push_clip`/`pop_clip` 精准包住 `switch (settings_tab_)` 内容块（`pop_clip` 放在最后 `btn(close_r, ...)` 之前，右上角关闭按钮绝不被裁）；③ 新增纯计算 `settings_content_max_scroll()` 与 `clamp_settings_content_scroll()`，按当前页签真实内容底边计算最大滚动偏移——默认窗口 1180×760（`panel.height=600`）下所有页 `max_scroll=0`、偏移恒为 0，像素级零变化；仅窗口变小导致内容超出视口时 `max_scroll>0`，滚轮每次滚动 32px 并钳制在 `[0, max_scroll]`（小窗口恢复详情页中，鼠标悬停在文件列表卡上时仍优先翻列表内部 7 行，悬停在其它位置时滚整个内容区让底部「恢复/返回」按钮能滚出来；`max_scroll=0` 时恢复页原有 `recovery_scroll_` 滚轮逻辑完全原样）；④ 防止点击被裁剪隐藏的按钮热区：鼠标 `press` 若落在右侧内容列（`x >= panel.x + kSettingsNavWidth`）但不在内容视口内，进入空守卫分支不触发任何按钮也不关闭弹层；滚轮滚动改变偏移时同步清理 `jing.settings.` 残留按钮焦点；⑤ 切页签（统一入口 `set_settings_tab`）与打开设置（鼠标点击与 World invoke）时重置滚动偏移为 0；⑥ 键盘 Tab 自动 reveal（滚入视口）：弹层 Tab 选中下一个候选（含按钮 kind 0、Kimi 输入框 kind 1、主机输入框 kind 2）后，若其屏幕矩形探出内容视口上/下缘，立即调整 `g_settings_content_scroll` 把它滚回视口内（留 8px 内边距）并 clamp，确保键盘焦点环永远落在可见区域、滚动后下一项 Tab 候选依然相邻顺畅。验证：虚拟 KWin 设定 `860×480` 小输出真实压缩景窗口，Before 二进制实测备份页底部控件底边 548 超出面板底边 460 且滚轮完全不动；After 二进制 6 组硬断言连续 3 轮（gdb 1 轮 + 非 gdb 2 轮）全部通过，8 项定点回归（contract、recovery、jobs、agency(PNG)、smoke、render、atspi、background_modal）全部 rc=0 零 SKIP。
- 提问卡片选项区防重叠与滚轮窗口翻页（第 58 批，参照 WCAG 2.5.8 目标尺寸间距与 Ink SelectInput 窗口化滚动经验）：`ask_user_question` 提问卡片原 `question_row_height` 把步距下限硬托在 `28px`（选项框高只剩 20px），当选项较多（如 7 个）且窗口偏矮时选项区总占位超出可用选项高度 `avail_opts`，最后一个选项直接压到底栏「跳过」按钮上，而鼠标点击循环先匹配选项矩形——实测在 `720×360` 小窗口下点击「跳过」按钮内部重叠区会返回 `{"selected":"方案七：全量蓝本替换","skipped":false}`（用户想跳过却误提交了选项）；同时自由文本输入框按全量 `options.size()` 算偏移被挤出面板外 24px。现按「最小可读步距 + 窗口化滚轮翻页」重构：① 统一纯函数 `compute_question_opt_metrics` 计算 `(pitch, vis_n)` 保证 `vis_n * pitch <= avail_opts` 且 `row.height <= pitch` 严格成立——理想高度足够时全部按理想步距显示（默认窗口下与原版完全一致）；理想高度不够但最小可读步距 40px（框高 32px ≥ 24px 目标尺寸、行间距 8px）能全放下时均匀压缩全部显示不滚动；仍放不下时按可读步距（≤48px）只显示 `vis_n` 行并通过滚轮翻看，自由文本框改为紧跟可见窗口下方 `pitch * vis_n` 处，底部提示行自动切换为「滚轮/↑↓ 翻看 · 第 A–B/N 项 · Enter 确认」；② 保持与前批列表一致的三方同源映射：槽位 `slot`（0..vis_n-1）算矩形 `question_option_rect(question, slot)` 与 World `bounds`，数据下标 `index = opt_scroll + slot` 取 `options[index]`、显示全局序号 `index+1`（与键盘数字键 1–9 直选严格对应）并拼节点 ID `jing.question.option.<index>`；鼠标点击只对当前可见槽位命中并调用 `resolve_question(false, index)`（先命中可见选项，重叠误触从结构上消失），`world_action` 的 `jing.question.option.<index>` invoke 解析分支零改动；③ 键盘 ↑↓/Tab 改变 `question_focus_index_`（数据索引）时通过 `reveal_question_option_in_window` 自动把当前可见窗口滚到包含焦点项（覆盖 `cur` 分支与「从输入框按 Up 直接进末项」提前返回分支两条键盘路径），Enter 提交当前 `question_focus_index_` 精确无误；新提问载入时偏移归零。验证：虚拟 KWin `720×360` 小窗口 + 假模型真实 `ask_user_question`（7 选项 + 自由文本），Before 实测重叠 18px、输入框溢出 24px 且点「跳过」误返回 `方案七`；After 鼠标与键盘 5 大组断言全部 `exit=0`，8 项定点回归（ask、remote_session、contract、background_modal、agency(PNG)、render、smoke、atspi）全部 rc=0 零 SKIP。
- 确认框置顶模态层级修复 + 长文本折行增高 + 双主题对比度精修（第 59 批，参照 Fluent「Message content never truncates」Reflow 规范与 WCAG 1.4.11 非文本对比度标准）：① **重大模态层级修复**：通用/删除确认框 `draw_active_confirm_dialog` 原在 `App::draw` 第 8380 行就绘制，而设置（8856）、任务中心、归档、记忆、提问卡等业务弹层在其后才画——从设置里触发「删除远程主机」或「覆盖恢复」确认框时，后画的设置面板先铺全屏 0.38 黑遮罩再画整块不透明 800×600 面板，把确认框彻底盖在底下（实测 Before 屏幕上只剩背景变灰看不见确认框）；而确认框的鼠标拦截（`handle_pointer` 4461 行）和键盘分支（6051 行）本就优先于弹层，造成「用户看不见确认框却点不动背景、甚至误点在看不见的按钮上」——此前测试全走 World `act` invoke 所以一直没暴露。现将 `draw_active_confirm_dialog` 移到所有业务弹层（含 `account_panel`）之后、Toast/Tooltip 之前，并补一层与列表弹层一致的冷青灰 `0.38 alpha` 模态压暗遮罩，实现绘制、鼠标键盘路由、World 三者模态层级严格一致；② **确认框正文不截断、折行并自适应增高**：原 `draw_active_confirm_dialog` 对 `detail` 逐自然行 `fit_text_to_width` 直接砍成省略号（长主机名/路径后缀被吞），框高固定 232px。现按像素宽度贪心折行（优先在空格处断英文单词，否则按 UTF-8 字素断行）完整保留文本，按真实 `line_height` 计算所需高度写入全局 `g_confirm_dialog_height`（默认 `<=4` 行仍保持 232 原高完全不变），`delete_session_dialog_rect()` 统一读取该高度（上限 `window_height - 24` 防超屏），绘制/鼠标按钮矩形/World bounds 自动同源，底部按钮与分隔线随高度自动下移；③ **双主题对比度精修**：开关 off 轨道在公共 `draw_toggle` 里用 `border` 色描边（白卡实测像素对比度仅 1.28:1、深卡 1.19:1，轨道边界几乎隐形），为不破坏全局 line-over-depth 细线色，在景层 `draw_settings_switch_row` 对关闭态轨道补一圈专用 token `toggle_track_edge_off`（浅 `0x8396A1`、深 `0x657985`，禁用态 alpha 降 45%）细描边——实测屏幕像素对比度浅 **1.28→3.02**、深 **1.19→3.04**（双达标 WCAG 1.4.11 ≥3:1）；同时把 `danger` 文字色由浅 `0xD64541`（白卡 4.39、soft 底 3.70）调为 **`0xC22F2B`**（白卡 5.62、soft 底 4.75），深 `0xE0665F`（soft 底 4.27）调为 **`0xEC756F`**（soft 底 5.03、深卡 5.42），全部通过 WCAG AA 4.5:1 且无需改动 `danger_soft` 背景色。验证：虚拟 KWin 双主题实拍实测全部对比度与高度断言 `exit=0`，8 项定点回归（session_delete、recovery、background_modal、contract、smoke、agency(PNG)、render、atspi）全部 rc=0 零 SKIP。
- 右栏终端卡片输出展开/收起 + shell 命令执行统一优先 bash（第 60 批，参照 Warp block collapse/expand 与 VS Code 终端输出折叠设计；bash 优先按用户明确要求）：① **终端卡展开功能**——右栏「终端卡片」此前输出框固定 68px 只显示末尾 2~3 行，超出部分仅写「上方省略 N 行」无展开入口（想看完整输出只能切「实时流」）。现新增默认折叠、按需展开：布局层 `TerminalCardLayout` 增加 `expand`（头部「展开/收起」按钮矩形）、`expand_hint`（折叠提示行热区）、`show_expand`、`expanded` 字段，所有矩形与卡片/输出框高度统一由 `compute_terminal_card_layouts` 与 `terminal_cards_total_height` 共用的 `terminal_card_height_for` 纯函数计算（折叠时 `output=68`、卡片高 `156/116` 与原版逐像素一致；展开后按真实 mono 字宽折行估算行数计算 `out_h = max(68, lines*mono_lh+20)`，卡片向下原地延展，`has_io` 时底部输入框矩形 `l.input` 同步下移）。真实 mono ASCII/CJK 字宽与 `mono_lh` 在 draw 中用 canvas 实测一次缓存为纯数值成员（`term_mono_ascii_w_` 等，仅数值无句柄悬垂风险），之后非 draw 期鼠标命中计算布局只读缓存数值即与实际折行数精确一致，高度严丝合缝无大留白。展开交互：头部状态徽标左侧新增「展开/收起」按钮（命令文本右界 `right_cluster_left` 自动避让不重叠），点击原地展开/收起；折叠时「… 上方省略 N 行」提示行字色由 faint 改为青瓷 accent 提示可点，点击提示行热区同样直接展开；展开时从顶部逐行绘制全部视觉行，由外层右栏 `terminal_scroll` 统一滚动浏览完整内容（无嵌套滚动冲突），展开/收起状态变化自动调整滚动总高。World 新增 `jing.terminal.expand.<key>` 按钮节点（`bounds` 取 `l.expand`）与 `world_action` invoke 分支，统一调用 `App::toggle_terminal_expanded(key)`，支持鼠标、Tab+Enter、外部 `act` 三方同源。② **shell 命令执行优先 bash**：原景 shell 工具三条本地/沙箱路径会落到用户登录 shell（如 fish），而模型生成的命令绝大多数为 bash/POSIX 语法，在 fish 下报 `不支持使用 '='` 等语法错误。现把「用 `-c` 执行脚本命令」的 shell 统一为优先 `bash`（`find_executable("bash")` → `/bin/bash`），检测不到 bash 才回退 `/bin/sh`（覆盖 `src/unix/unix.cpp` 非 PTY `shell_path` 与 PTY `bash_command_shell_path`、380 行环境信息 `shell:` 同步报告实际 bash 路径、`src/unixd/main.cpp` 远端 `-c` 执行、`examples/jing/landlock_sandbox.cpp` 沙箱执行共 4 条路径）；通用交互 PTY 默认程序 `pty_shell_path()` 保持原 `$SHELL` 语义不变，不改公共 C ABI。验证：虚拟 KWin 显式传 `SHELL=/usr/bin/fish` 实测执行含 `i=...` 赋值和 `while` 循环的命令由 `bash 5.3.20`（`$BASH_VERSION`）成功输出完整 20 行；终端卡 6 组交互断言与 ctypes 底层路径断言全过；CTest `unix.shell` Passed；8 项定点回归（render、jobs、process_fold、parallel、contract、smoke、agency(PNG)、atspi）全部 rc=0 零 SKIP。
- 中栏聊天与 Composer 跨分辨率自适应放宽 + Markdown 表格独立封顶（第 61 批，参照 WCAG SC 1.4.8 行长规范、Claude Code #63813 宽屏可读性反馈与 Roomy 宽表需求）：用户反馈全屏时中间聊天和信息界面没撑起左右两边、两侧浪费空间。审计确认三栏外框本身已把剩余宽度分给中栏，浪费根源在 `conversation_rect_for` 写死消息视口上限 `880px` 居中、`composer_panel_width_for` 写死上限 `912px`（2560×1440 全屏中栏外框宽 1840，消息区仅 880，两侧各空 480px 共浪费 960px；1920×1080 中栏 1200 两侧合计空 320px）。先完成排版风险源码评测：确认放宽不会产生文字重叠/高度错位（measure/draw/hit 共用 `measure_text_runs` 与 `entry_doc_layout_width`、缓存键含 `content_width`）或图片拉伸（`image_extent` scale<=1 只缩不放）；但 Markdown 表格默认带 `TABLE_STRETCH` 且各列等宽权重 `1.0`，直接全宽拉满会把两三列小表拉成超宽变形横幅，且超宽正文一行超百字影响可读性（WCAG 1.4.8 建议 CJK ≤40 字）。据此落地跨分辨率平滑方案：① 新增纯函数 `conversation_max_width_for_center(center_width)`（连续线性无折点：`min(1440, max(1280, center_width*0.5 + 640))`），`conversation_rect_for` 用它替代写死的 880、`composer_panel_width_for` 用 `该上限 + 32` 替代写死的 912（保持输入框相对消息视口左右各 16px 包裹对齐关系）——实现 1366/1440 笔记本与 1920 全屏（center≤1280）吃满中栏（仅留 16px 边距，1920 下消息宽 880→1168），2560 2K 全屏放宽到 1440（两侧空白各由 480 缩至 200），4K 超宽屏封顶 1440 不拉畸形超长行；② 在底层 `src/ui/public/document.cpp` 的 `table_descriptor` 中给 Markdown 表格 `STRETCH` 的 `available_width` 封顶 `1200px`（`STRETCH` 全仓库仅 Markdown 表格使用、现有测试 STRETCH 值均为 300 不受影响，且 measure/draw/hit/offscreen 四处共用该函数保证表格高度测量与绘制严格同源、零 ABI 变更），表格在窄屏完全不变、宽屏最多 1200 不拉变形；代码块外框随消息区放宽便于展示长代码行。验证：通过官方 `--fullscreen` 在 1440×900 / 1920×1080 / 2560×1440 三档虚拟全屏实测 `jing.chat` 宽度精确为 `788.8 / 1168 / 1440`（与公式一致），表格宽度符合封顶且无重叠；4 项 CTest（`jing.markdown`、`ui.document_flow`、`ui.canvas_c`、`ui.canvas_cpp`）全 Passed；8 项定点 Python 测试除 `render` 在批内因服务端 4MiB 输出限流偶发断连外全部一次通过，`render` 单独连跑 2 次均 `rc=0` 零 SKIP。
- DeepSeek token 回合统计互斥口径修复与真实 API 从头验证（第 62 批，对齐 DSH `packages/llm/llm/src/types.ts` `TokenUsage` 互斥定义）：用户要求排查数据库实测 token 量异常并对照旧 `/home/wrz/Src/dsh-zhcn/` DSH 源码。经真实 API 受控实验与源码核查确认根因：① **口径重叠**：DeepSeek `/chat/completions` 的 `prompt_tokens = prompt_cache_hit_tokens + prompt_cache_miss_tokens`（已含缓存命中），而 UI 直接累加 `prompt_tokens` 显示为「输入 X」再并列「缓存命中 Y」，把缓存命中部分在视觉上重复计入输入（如实测发一句 hi 多请求回合显示「输入 1.28M · 命中 1.26M」，实际未命中净输入只有约 2 万；DSH 明确规定 `inputTokens` 为 uncached only、与 `cacheReadTokens` 互斥，必须扣除命中部分）；现 UI 回合统计改为「未命中输入 X · 缓存命中 Y (Z.Z%) · 输出 W tokens」（未命中优先取 `prompt_cache_miss_tokens` 累计，缺失时回退 `prompt_tokens - 缓存命中`；命中率四舍五入保留 1 位小数，避免 0.8% 被整数除法抹成 0%），`agent.cpp` 的 `usage` JSON 与 `prompt_tokens` 字段保持不动以维持上下文窗口占用逻辑不变。② **16:44 命中率孤立掉 0% 根因查实**：并非缓存或统计故障，而是 16:38 的「shell 优先 bash」修改改了 `environment_text()` 里的 `shell:` 行（`/usr/bin/fish`→`/usr/bin/bash`），该行位于 `build_system_prompt` 末尾拼接的 `environment` 段内，恰好处在第 40/41 个 64-token 缓存块边界（约 2560/2624 tokens，实测 DeepSeek 按 64 块存取、命中数均为 64 倍数），导致 `shell:` 之前命中、之后历史全部断链；同版本后续重启前缀不变故恢复 98%。顺带把 `build_system_prompt` 与 `shell`/`shell_tty` 工具描述里过时的「系统 shell」表述同步为 bash（缺失回退 `/bin/sh`）。③ **标题异步写错会话隐患修复**：`main.cpp` 单实例 `native_title` 回调原来动态调用 `store.current_id()`，回合期间切换会话时异步标题会写到切换后的会话头上（老会话标题曾被写成 `hi`），改为加锁保存当前 agent 归属的固定 `session_id`（`apply_session_settings` 切会话时同步更新），按固定 ID 写库。验证：归档移走原测试 `jing.sqlite3` 后，在默认目录用全新空库连真实 DeepSeek API 从头跑 4 轮（首轮原生标题 `'景的自我介绍'`、两次优雅重启后工具回合与字面 `hi` 命中率分别为 `98.0%`/`98.2%`、未命中输入与缓存命中互斥数值重算自洽、字面 `hi` 正确落库且标题不被覆盖）全部通过；8 项定点 Python 脚本与 CTest `jing.agent`/`jing.markdown` 全部通过。注：上下文窗口常量 `1,048,576` 经核对官方 `/models` 缓存与 DSH `models.ts` `OFFICIAL_CONTEXT_WINDOW = 1_048_576` 确认无误，未改动。
- 上下文压缩缓存经济性与裁剪游标持久化改进（第 63 批，用户授权删库与真实 DeepSeek API 实测）：聚焦「只算模型 token 账单、不算本地硬件开销」前提下长会话压缩太贵的问题。用公式 `成本 ∝ 0.1·P + 0.9·M`（未命中等价输入）与「压后全量 miss 重建成本 vs 每轮省下的缓存重读底数」回本模型分析后落地：① **有效字节预算剔除 `reasoning_content`**（`history_message_bytes`/`history_bytes_` 统一用剔除 `reasoning_content` 后的序列化字节，实测服务端不计其 token，消除思考链字节水分导致的假超预算提前压缩；`compacted_bytes` 检查同步同口径）；② **省略提示移到请求尾部**（挪到 `trailing_messages` 之后，不再插在头部 system 与历史之间导致省略提示翻转时前缀全断）+ **裁剪游标按会话持久化**（`session_settings` 新增 `context_prefix_start` 与 `context_bytes_per_token` 两列含自动 `ALTER TABLE` 迁移，`SessionStore::set_context_window_cursor` 在 GUI/RPC 两条路径的 usage/compaction 事件落库；`App::apply_session_settings` 与 RPC 启动/设置恢复时调 `Agent::restore_context_window_cursor` 归一化恢复；`set_history` 在同前缀未变时保留游标）；③ **放宽默认模式单次摘要容量**（`context_byte_budget==0` 时 `summary_payload_cap` 由 `budget/2` 改为窗口安全容量，显式 `context_byte_budget>0` 保留原比例以兼容小预算分块语义）+ **摘要篇幅目标**（压缩与 merge 指令均加 2000 字以内约束，防长篇全价输出）；④ **修复连环二次压缩**（`rebuild_messages` 内字节裁剪触发的 `compact_context` 成功后原先漏清 `last_prompt_tokens_`，导致下一步循环看到残留旧 `prompt_tokens` 又压一次，现同步清零）；⑤ **默认压缩参数从 80%→60% 调优为 65%→25%** 并全部开放环境变量调节（`context_compaction_threshold_percent`/`context_compaction_target_percent` 入 `AgentSettings`，新增 `JING_COMPACTION_THRESHOLD_PERCENT`（5–95）、`JING_COMPACTION_TARGET_PERCENT`（1–90 且须小于阈值）、`JING_COMPACTION_KEEP_RECENT_BYTES`、`JING_COMPACTION_ENABLED`、`JING_CONTEXT_BYTE_BUDGET` 五个 env 解析与校验）；⑥ **修复 RPC 模式回合结束用空/旧快照覆盖 `session_state.history` 的严重持久化漏洞**：排查中发现 `SessionStore::history_` 并不随 `append()` 自动构造（只在 `set_agent_history` / `load_current` / CAS 写回时更新），GUI 路径每轮靠 `App::persist_agent_history()` 显式 `set_agent_history(agent->history())` 才正确落库，而 `run_rpc_mode`（`--mode rpc`、`--serve` 远程 RPC 服务共用）从未调用 `set_agent_history`，`turn_finished` 直接 `store.save_agent_history()` 把初始空数组 `[]` 写进 `session_state`——导致 RPC 重启/重连后模型上下文全丢，且因恢复 `history` 无 assistant 触发首轮 `title.enabled=true` 把老会话标题重写成新短消息标题（本轮真实测试复现标题被改写成 `收到`、history `count=0`）。现于 `turn_finished`、`turn_cancelled`、`compact` 命令成功与 `stop_worker` 清理四处保存前先 `set_agent_history(agent->history())`；并在 `tests/jing/test_jing_rpc_headless.py` 补充解压校验持久化 `history` 含 user/assistant 消息的防回归断言。验证：CTest `jing.agent`/`jing.markdown` Passed；9 项 Python 定点（render/observability/contract/smoke/jobs/process_fold/agency(PNG)/atspi/rpc_headless）在独立虚拟 KWin 下全部 `rc=0`；清空旧库后全新库真实 DeepSeek API 三阶段实测（`--mode rpc`）全过——基线重启命中率 98.14% 且标题 `景自我介绍` 不被覆盖；裁剪态游标 `start=2` 持久化后重启命中率 97.72%、切走再切回命中率 97.51%；真实摘要单次压缩生成 646 字摘要保留全部 3/3 关键档案字段，压后追问准确答出代号与口令、零二次连环压缩、压后命中率 98.97%/98.72%；非法 `JING_COMPACTION_TARGET_PERCENT` 配置正确以退出码 2 拒绝。旧测试库归档备份已彻底删除。
  command（如 `approval.allow`）；右栏与对话流中的 shell/工具执行条目以圆角描边卡片展示，卡片头含命令/工具摘要、
  右上角状态 `Badge`（`运行中`/`exit 0`/`exit N`/`工具` 等）与折叠 `chevron`，点击头部展开/收起详情；工具、shell 与附件展开状态统一存于 `card_expanded_map`；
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
