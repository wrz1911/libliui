# LLM-native 语言层

> 状态：设计原则（2026-12-19）。底层依据仍是
> [Principles](PRINCIPLES.md)、[Canvas Contract](CANVAS-CONTRACT.md)、
> [Canvas Usage](CANVAS-USAGE.md) 与 [Agency Protocol](AGENCY-PROTOCOL.md)；
> 本文只规定“怎样让 LLM 把 libliui 用得自然”，不新增第二套运行时或协议。
> 公共 ABI/API 当前是实验性，采用 ABI 方法论（快照、验证、索引、差异），
> 不设冻结目标；0.1.0 不构成兼容承诺，测试与 sanitizer 方法仍保留。这里的
> 相容性指人与 LLM 依据公开材料可编译、可运行、可测试的公共契约相容性。
> **AI First 坐标（2027-01-02）**：本文是项目 **AI First 根定位**在「LLM 怎么用 libliui 写程序」
> 这一维度的展开；完整的 AI First 定位（人提供愿望、框架做「够直接」的转换层且不规定上层用法）、
> 「地天泰」实现方法论、零兼容直接重构与单库 `SOVERSION` 规则，以
> [PRINCIPLES.md](PRINCIPLES.md) §9–§10 与 [ABI-POLICY.md](ABI-POLICY.md) 为准。

## 1. 目标

人用自然语言说出想要的效果，LLM 把它翻译成 libliui 程序，程序运行后通过
**LAP（libliui Agency Protocol）**给出语义快照、窗口帧和可操作入口，LLM
据此自纠错。最终体验应当是：

```text
说 → 选词 → 写最小的程序 → 运行 → 看 World / 帧 → 修正
```

这不是“多加一个聊天框”。它要求库本身提供一套**可被语言精确描述、可组合、
可验证的词**。GTK/Qt 的 API 不是为这种使用方式设计的；libliui 已经有
Canvas、World、Agency、LAP 和测试基础，现在补的是它们之上的语言层。

## 1.1 统一协议与自由风格

这里要统一的不是美术风格，而是**法**：

- **统一**：LAP 协议、World 语义、身份/时间/授权、ABI 与安全边界、可观察性和
  可执行性；
- **不统一**：配色、字体、圆角、间距、插画、布局习惯、控件长相。每个应用、
  每个创作者、每次 LLM 生成都可以有自己的视觉语言；风格是作品的一部分。

`libliui_ui` 的控件和 `draw_*` 快速入口是**可查看、可复用、可替换的 demo/
reference**，证明这套法能长出哪些形；它们不是强制控件库，也不应让所有 LLM
输出长成同一张脸。框架提供可组合的字与画法，应用决定自己的形与神。

这条边界与 [Principles](PRINCIPLES.md) 的“法由框架，形由应用”一致：应用可
自由定义视觉和交互，但不能绕过 LAP/World 的语义一致性、授权、可访问性和
可验证性。人和 LLM 共同创造的是具体的形，不是一套被框架预设的统一审美。

## 2. 三个不可混淆的层

### 2.1 词：本体与入口

一个“词”不是只有函数名，它必须有：

- 规范名与中文意图的对应；
- 所属层（World / Canvas / UI / LAP）；
- 单位和坐标空间；
- 所有者、生命周期与可复制/可移动边界；
- 默认值、可组合项与失败语义；
- 一个最小可用示例。

例如“裁剪”不是一个含糊的开关：它可能是
`Canvas::push_clip(rect)`（矩形裁剪）、`Canvas::push_clip_path(path)`（路径
裁剪）或 `Layer::set_mask(path)`（合成遮罩）。词表必须区分它们的语义，而不是
让模型靠猜测选择。

### 2.2 用法：recipe

recipe 是意图到最小程序之间的固定片段：它说明应使用哪些词、推荐顺序、
预期视觉结果以及如何用 LAP 观察。recipe 不是不可拆的控件，也不是框架的
隐式布局；简单路径用高层次入口，复杂路径可以下降到底层原语。

`draw_card` 的一行用法和手写 `Path`/`Paint`/`Layer` 都是有效用法；区别是
前者服务常见意图，后者保留完全控制。不要把 recipe 做成第二套对象系统。

### 2.3 看：LAP 反馈

LAP 已经提供：

- `describe`：协议、角色、命令、方法、schema；
- `observe.snapshot`：World 的语义状态与节点；
- `render.snapshot`：窗口帧（BGRA8 或宿主支持的 PNG）；
- `act` / `input.inject` / `time.control`：动作、输入和时间；
- `command`：应用自己的动词。

`scripts/lap` 只是本地客户端，不是新的协议。它负责启动应用（默认注入临时
`JING_STATE_DIR`，可用 `--virtual-display` 拉起独立虚拟 KWin）、连接 socket、
握手、按 `id` 路由响应并分流推送事件、把窗口新帧保存为 PNG，以及 `session`
断言/租约/等待编排。协议本身、授权和 World 语义仍以
[AGENCY-PROTOCOL.md](AGENCY-PROTOCOL.md) 为准。

## 3. 从“说话”到“行动”的闭环

推荐的 LLM 工作顺序：

1. 先读 [llms.txt](../llms.txt)，按任务读
   [LLM-LEXICON.md](LLM-LEXICON.md) 和
   [LLM-RECIPES.md](LLM-RECIPES.md)；
2. 先调用 LAP 的 `describe`，确认当前应用实际暴露的命令、方法和能力，
   不靠猜；
3. 用最小公共 API 程序实现 recipe，不引入内部头文件；
4. 运行后取 `observe.snapshot` 和 `render.snapshot`；需要交互时再使用
   `act`、`input.inject`、`time.control`；
5. 用像素、World 节点、错误和文本/几何结果核对；失败时先回到最近的
   可观察差异，而不是盲改。

### 3.1 冷启动与热运行

LLM-native 验收需要两种运行形态：

- **冷启动**：清空会话状态、缓存和工作区，只给当前公开文档、公开头和
  starter；用来检验“文档和工具是否足够让一个没有记忆的新 Agent 从零
  重现”；
- **热运行**：保留完整会话、工程和此前结果，在同一个作品上继续迭代；
  这才是正常景的真实使用方式——它拥有完整记忆，能持续修改自己已经做过的
  程序。

清缓存只是测试自足性的仪器，不是日常使用模式。不要用“重置”代替记忆、
上下文管理和真正的持续协作。热运行时，Agent 的旧代码、旧观察和旧的错误
仍然是工作的一部分；LAP 提供新的结构化事实，而不是抹掉它。

### 3.2 强模型基准与“越学越聪明”

libliui 的目标模型是**能力强的模型**；不为了照顾弱模型而牺牲词的密度、
表达的灵活性和 API 的组合能力。弱模型可以作为兼容对象，但不是设计基线。

在这个基线上，冷启动盲测只是下限：它回答“只读公开材料的新 Agent 能不能
从零做出来”。真实景的目标正相反——保留完整会话、工程和历史结果，让它在
同一个作品与同一段关系里持续工作。理论上，这会让后续任务更容易：模型
复用自己写过的代码、验证过的 recipe、踩过的坑和已经建立的用户承诺，从而
**越学越聪明**。

但“越学越聪明”是目标与假设，不是自动保证。要把记忆变成能力，至少需要：

- 历史可检索、可引用；需要时知道去哪里找，而不是把所有上下文硬塞进去；
- 复用自己成功的代码、工具和 recipe，也记录失败及其约束；
- 上下文压缩不能丢掉承诺、未完成事项和已确认的边界；
- 旧结论可以被新的 LAP 事实纠正，避免陈旧知识或过拟合；
- 用 warm/cold 对比测量：同一任务在热运行中是否更快、更少错、更少步骤、
  更少回归，而不是只凭一次“看起来更顺”。

景已有的会话存储、检索、记忆和自定义工具是这套学习闭环的基础；验收也应
从“单次能不能过”扩展到“第二次是否更好”。不能因为一次热运行成功，就
提前宣称已经实现持续学习。

本地快速入口：

```sh
# 启动 UI preview、握手、取 describe/observe，并保存一帧 PNG
scripts/lap probe --app build/libliui_ui_preview_demo \
    --capture /tmp/libliui-preview.png --pretty

# 只取某个应用的 describe
scripts/lap call describe --app build/libliui_ui_preview_demo --pretty

# 接入已经用 --agency SOCKET 启动的进程
scripts/lap call observe.snapshot --socket /tmp/app.sock --pretty

# 保留同一个应用/World，在同一 LAP Session 中执行多步
scripts/lap run --app build/libliui_ui_preview_demo \
    --socket /tmp/app.sock --pid-file /tmp/app.pid --pretty
scripts/lap session --socket /tmp/app.sock <<'EOF'
{"method":"describe"}
{"method":"observe.snapshot"}
{"capture":"/tmp/before.png"}
EOF
scripts/lap stop --pid-file /tmp/app.pid --pretty
```

`lap probe` 默认输出紧凑摘要（顶层 `protocol`、`app`、`capabilities`、`summary`
与请求截图时的 `capture`），加 `--full` 才输出完整 `describe` 与 `snapshot`。
`session` 步骤支持 `"expect"`/`"expect_error"`/`"wait_for"`/`"save_as"` 与首行
`{"lease":true}` 自动写租约。截图是把窗口捕获的新代次预乘 BGRA8 解码为直通
alpha 后写出的 PNG（`capture` 自动等待新 `frame_generation`）；不依赖 Python
第三方库。stdout 恒为 JSON/JSONL，失败含完整 `error.data` 并以非零码退出。

`lap run` 让应用进程和 World 跨命令保留；`lap session` 在**同一条 LAP
连接/Session** 中按 JSONL 顺序执行方法（包括 `{"capture":"path.png"}` 截图
步骤）；`lap call`/`lap capture` 每次建立新 Session 但仍作用于同一个
World。需要同一 Session 的授权、订阅或动作链时，用 `lap session`。
客户端在发送前拒绝超过 1 MiB 的请求，并把响应读取限制在 4 MiB；超限会
给出明确的 `LapError`，而不是无限缓存应用返回或只报告连接关闭。

## 4. 新能力的 LLM-first 验收

每次增加 Canvas/UI/World 能力，除原有 ABI、协议和性能要求外，再检查：

1. **可说性**：用户能用一句自然语言描述它，词表中有一个规范入口；
2. **词的正交性**：它复用已有概念，不产生同义 API 或隐含的第二套状态；
3. **可组合性**：能放进 minimal recipe，并被低层原语拆解；
4. **可观察性**：结果可由 LAP 的语义快照、渲染帧或公开测试检查；
5. **可纠错性**：失败返回具体错误，说明对象/参数/顺序问题，而不是只返回
   `INTERNAL`；
6. **边界**：不破坏 World 所有权、授权或既有渲染语义；当前 ABI 是实验性
   的，允许必要调整，但必须同步头文件、ABI 快照、测试与文档。
7. **成本**：静态资源不要求每帧重建；帧作用域资源的生命周期正确；不引入
   隐藏的每帧整屏 capture、重复 sync 或大面积临时 Layer；
8. **错误语义**：能区分永久错误与可重试的 `not ready`，错误文本能指导
   Agent 修正，而不是只让客户端盲重试。

如果做不到第 4 项，至少要为它提供确定性测试；没有观察手段的能力不进入
“LLM 可用”的清单。

### 4.1 评审标准：以 Agent 判断为准（2026-12-24 用户确认）

本项目是新的、实验性的、传统编程尚未覆盖的领域，目标是**落地**而不是
商业产品。因此评审与验收以 **Agent 能否实际用好**为第一标准，兼容性与
稳定性只作为方法论（快照、验证、索引、差异），不作为冻结目标或束缚。

具体判断顺序：

1. **可发现**：新能力能从公开入口找到——JSON/LAP、词表、catalog/schema、
   工具清单和自动生成的 API 索引互相一致，Agent 不必读源码猜字段；
2. **可执行**：Agent 能通过同一 JSON/LAP 入口发现、调用、观察、修改和
   重复这整套流程；不能只提供 C++ 内部实现或只能由宿主手写接线；
3. **可自纠错**：错误和诊断给出对象、字段、原因和可执行建议；solve/patch
   阶段能发现的问题不应拖到运行期才报错；Agent 能在同一轮内完成
   “观察→修改→验证”；
4. **可观察**：语义快照、Plan、a11y/World 投影和渲染帧应能验证结果；
   Agent 看到的索引/几何必须与实际绘制、命中、动作一致；
5. **少歧义**：默认值、几何假设、作用范围和状态归属写清楚；不能让 Agent
   从实现细节反推契约；有歧义时优先让默认行为安全或直接给出诊断。

实现方式可以为了 Agent 好用而做必要的不兼容调整，只要同步头文件、ABI
快照、索引、契约、示例、测试与文档。运行期才暴露的 Agent 闭环缺陷
（例如 solve 通过但动作报错、投影索引与操作索引不一致、默认命中与绘制
不一致）按缺陷处理，不以“内部实现完整”为由放过。

## 5. Debug：可选的眼睛，不是核心 ABI

LAP 是正常观察路径。只有在结构化快照还不够时才需要更深的眼睛：

- 生命周期/内存/线程/GPU 同步问题；
- 驱动、字体、Vulkan 或 Wayland 层的异常；
- 无法通过 `observe`/`render` 定位的崩溃。

当前首批可选 sidecar 是 `scripts/lap debug`：

```sh
scripts/lap debug --pid PID --socket /tmp/app.sock \
    --capture /tmp/debug.png --pretty
```

它读取 `/proc/PID` 的基本信息，可选通过 LAP 观察/捕获；需要更底层信息时调用
`gdb -batch -p PID -ex "thread apply all bt"`，输出结构化 JSON。它不需要应用
改代码、不新增核心 ABI，也不需要应用链接调试库；GDB 不存在或 ptrace 被拒绝时
记录错误，不影响 `lap probe/call` 的主路径。

因此 debug 模块应是**可选的 sidecar**：

- 当前首批是外部 `scripts/lap debug`，不要求应用改代码或链接调试库；
- 若未来加入更深的 C++ debug 模块，应使用独立构建开关、目标与头文件，
  默认生产构建不依赖它，也不改变核心 ABI；
- 输出结构化快照、帧、事件或时间线，优先服务机器阅读；
- GDB/LLDB 脚本作为最后手段；
- 本地开发默认授权，生产环境由使用者决定是否开放。

不要把 GDB 会话变成每个任务的必经步骤；也不要把调试能力塞进
`libliui_core` 的稳定公共契约。

## 6. 反模式

- 不在库里实现自然语言解析器；模型就是语言层。
- 不把 recipe 做成不可拆的 widget/状态树。
- 不让 LLM 靠猜隐藏默认值、生命周期或坐标空间。
- 不为“方便”复制一份语义状态；World 仍是公共语义的唯一真源。
- 不新增 MCP server 或其他第二协议；LAP 是进入 World 的公共入口。
- 不把调试接口永久暴露在生产核心 ABI 中。
- 不把“功能更多”当作“LLM 更好用”；减少歧义、降低反馈成本同样重要。

## 7. 当前入口

- 词表：[LLM-LEXICON.md](LLM-LEXICON.md)
- 公开 C ABI/头文件清单：[LLM-API-INDEX.md](LLM-API-INDEX.md)
- 可执行 recipe 索引：[LLM-RECIPES.md](LLM-RECIPES.md)
- 最小 LAP starter：[examples/lap-starter/README.md](../examples/lap-starter/README.md)
- 顶层压缩入口：[llms.txt](../llms.txt)
- LAP 契约：[AGENCY-PROTOCOL.md](AGENCY-PROTOCOL.md)
- LAP 本地客户端：[scripts/lap](../scripts/lap)
- 公开 Canvas 入口：[CANVAS-USAGE.md](CANVAS-USAGE.md)
- 样式/排版求解器：[XUN-WEI-FENG-STYLE.md](XUN-WEI-FENG-STYLE.md)
  （巽为风；header-only 实现与 JSON 投影在
  [xun.hpp](../include/libliui/xun.hpp)、
  [xun_json.hpp](../include/libliui/xun_json.hpp)，仍是实验性 API）。
- 公开 UI 边界：[PUBLIC-UI-CONTRACT.md](PUBLIC-UI-CONTRACT.md)
- 新 Agent 验收：[AGENT-ACCEPTANCE.md](AGENT-ACCEPTANCE.md)

## 8. 地基审计观察项（2026-12-20 记录，历史数据快照）

> 以下性能数字与当时观察项保留自 2026-12-20 那一轮审计，作为趋势参考而非当前常数门槛；
> 后续 Canvas P0–P4 已完成并归档（见 `history/CANVAS-ROADMAP.md`）。当前维护视角请结合
> [PRINCIPLES.md](PRINCIPLES.md) §9（转换层损耗以 Agent 盲用时的猜测/试错轨迹衡量）。

这一轮按“健壮性与成本优先”做了审计，先记录仍需要观察的项：

- `lap` 已做到：永久 render 错误不误重试、stale socket 可清理、`stop` 拒绝
  非 LAP 进程、非透明/透明帧共用正确的 BGRA→PNG 路径，不透明帧走快路径；
- `CanvasAgency` 已有真实窗口回调同步基准；World 节点查找改为内部索引，
  1024/2048 对象同步约 0.65/1.39 ms，`seq` 不无故推进。其余成本仍看真实
  路径/GPU 基准；
- 资源生命周期陷阱已补内核级修复（B-611）：Gradient/Image/Texture/Layer 的
  GPU texture 销毁延迟到帧边界，临时资源可在最后一次绘制后丢弃；CPU 句柄
  销毁后仍不可再用。B-625 起 Material 句柄也可在最后一次绘制后丢弃，uniform
  slot 在 GPU 提交完成后释放；仍在复用的 Layer 必须先清除/替换材质。
  文本图集清空/替换 sheet 时旧纹理也会延迟到帧末，本帧已记录的 glyph
  prims 不再引用被释放或复用的纹理（B-640）。路径掩码缓存的淘汰/析构和
  Layer 尺寸/滤镜纹理替换也改为帧末回收（B-646）；LLM
  生成程序仍可能每帧重建静态渐变/图片。B-635 真实窗口基准（8 面板、
  92x64 图片）测得每帧重建约 0.077/0.017ms，复用约 0.005/0.006ms，低于
  每帧新路径几何的约 20.8ms；更大图片/更多资源仍需另测；
- Canvas P4 的真实窗口路径基准已补（B-612）：64 条路径复用/每帧重建同几何
  约 0.034/0.057ms，每帧新几何约 20.8ms；它测的是 frame callback 记录成本，
  不是完整 GPU timestamp。B-641 把新掩码改为 draw 开头批量提交/等待：
  64 条新几何的 callback 记录约 1.1ms，但 GPU 等待已移出 callback，故不能
  直接比较；帧间隔约 9.6–11.2ms（原约 23.2ms，仍只是调度观察）。掩码仍
  不是异步生成；B-643 增加默认关闭的 Vulkan timestamp query：512 条新掩码
  GPU 中位约 0.222ms，CPU（含展平、资源、提交/等待）约 0.993ms；它只测
  掩码 batch，不是完整帧或 present timing。B-644 又给窗口主 draw 加
  per-slot timestamp：`new` 64 条路径的 mask batch GPU 约 1.80–1.98ms、
  主 draw GPU 约 2.02–2.25ms（两次提交，分项不是单次完整帧）；B-645 绑定
  `wp_presentation`，真实窗口 present 延迟约 7.7–9.0ms（请求 feedback 到
  compositor presented，不是 GPU 时间）。早期逐帧 `capture_next` 读回在本机
  约 323ms/帧（0 条路径也如此），不能作为成本指标；B-764 增加
  `capture_next_async` 并补受控 capture 基准（见 `PERFORMANCE.md`）；
- `World::snapshot` 的 children 全表扫描已改为每次线性构建 parent 映射；
  公开 `snapshot_json` 已复用 `snapshot_dump` 缓存（B-631）：未变化时
  1025/2049 节点重复快照约 0.004/0.007 ms；每次失效重建约 4.05/8.06 ms，
  已为当前节点增加按 id 的 `node_json` 缓存（B-632）：只修改一个节点时
  1025/2049 节点重建约 3.03/6.09 ms，剩余成本是节点复制、children 拼接与
  JSON 序列化。仅时间推进（节点/seq 不变）时只更新缓存顶层 `time`
  （B-636），并只替换序列化字符串的时间字段（B-637）：1025/2049 节点约
  0.0037/0.0081 ms；节点变化仍走完整 dump。
  `snapshot_at` 回放也已为 node/command 建立局部索引；1025 节点、2000/8000
  次更新的 replay 约 6.08/9.93 ms，剩余成本是事件 payload 解析与 JSON；
- `lap run` 的 PID 身份已补（B-626）：状态文件记录 `pid`、`/proc` starttime、
  socket/log，`lap stop` 在 PID 复用但 starttime 不符时拒绝停止；旧整数 PID
  文件仍兼容但只能退回命令行校验。自动创建的临时目录也记入状态文件，
  `lap stop --cleanup-temp` 可删除；默认仍保留日志便于排错（B-633）。
  `lap run` 启动失败时会在打印日志尾部后清理自动临时目录（B-642），
  需要完整日志时传 `--log`；
- UNIX 模块的 fd/信号卫生（B-610）已补：socket 不再进入 shell 子进程、
  stdin 原 fd 在子进程关闭、spawn 清空信号屏蔽并重置 `SIGPIPE`、unixd 不
  抢占 live socket；会话/传输生命周期又补了 owner 断开清理、daemon 退出
  停止会话、finished session TTL、单客户端及 lap 客户端输入/输出边界、
  本地 connect/accept 的 EINTR 重试（B-614..B-624）。unix client 的请求
  读/写超时已由 `set_timeout_ms` 覆盖（B-630）；unixd 默认并发连接上限 64、session 上限 256
  （`LIBLIUI_UNIXD_MAX_CLIENTS` / `LIBLIUI_UNIXD_MAX_SESSIONS`，
  B-627/B-628）。客户端连接线程在服务退出时 shutdown+join（B-629）；
  服务端 `send_line` 有总 deadline（B-639，默认 5s，
  `LIBLIUI_UNIXD_SEND_TIMEOUT_MS`），慢客户端不再无限占用连接线程；
  session job_id 为随机 128-bit token（B-638），不能从序号枚举；每连接
  一线程、同 uid 获知 job_id 后仍可访问 session 仍是已知限制；
- 公开 C ABI/头文件清单已由 `tests/core/check_llm_api_index.py` 自动生成
  `docs/LLM-API-INDEX.md`（B-634；2026-12-25 重新生成），CTest 防止漂移：
  32 个共享库、774 个 C 符号、248 个公开头文件。它只解决入口可发现性；自然语言词表仍是人工
  维护，长尾语义映射仍需按需补齐。

这些是下一轮地基层的输入，不应靠新增渲染功能来掩盖。
