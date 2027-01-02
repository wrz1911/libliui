# libliui 架构

> 本文描述当前实现与模块拓扑。设计依据见
> [PRINCIPLES.md](PRINCIPLES.md)；Agent/AT 协议见
> [AGENCY-PROTOCOL.md](AGENCY-PROTOCOL.md)；绘图契约见
> [CANVAS-CONTRACT.md](CANVAS-CONTRACT.md)。历史路线图与演进记录见
> [`history/`](history/README.md)，不属于当前架构规范。项目的 AI First 根定位、
> Agent First 转换层边界与「地天泰」落地方法论见 [PRINCIPLES.md](PRINCIPLES.md) §9–§10。

## 1. 设计中心：一个 World

libliui 让屏幕、离屏、无障碍和 Agent 指向同一个 **World**：

- **Canvas** 是像：对象、几何、图像、文字、图层、材质及其合成；
- **Agency** 是义：对象身份、语义、动作、命令、输入、事件与授权；
- **Time** 是脉：World 的连续时间，可暂停、步进和恢复；
- **Grant** 是礼：决定哪个 Profile、哪些能力可以进入 World。

World 不是第三层 API，不出现在具体的窗口、控件或渲染对象里。它是可选的
语义内核模块 `libliui_agency`，由 UI、Canvas 和 AT-SPI 通过投影模块接入。
World 不是应用内部状态的复制品：应用/UI/Canvas 持有焦点、文本、选区与
Canvas 细节状态并作为唯一所有者同步公共语义；World 保存带 `seq` 的语义
视图、会话、时间、授权并路由动作/命令/输入。只有被所有者投影的对象才属于
这个公共世界。

## 2. 模块拓扑

### 2.1 公共层

| 模块 | 职责 | 依赖 |
|---|---|---|
| `libliui_core` | 平台、运行时、Wayland、Vulkan、文本、Canvas | Linux 平台库、Vulkan、文本库 |
| `libliui_ui` | 即时模式 UI、布局、主题、测量与绘制、无障碍节点 | `libliui_core` |

依赖只能自上而下：`libliui_ui` 使用 `libliui_core` 的公共接口，`libliui_core`
不依赖 `libliui_ui` 或任何可选模块。

### 2.2 World 内核

| 模块 | 职责 | 依赖 |
|---|---|---|
| `libliui_agency` | World / Node / Event / Command / Session / Grant / Time / JSON-RPC / handler 路由；固定网格文本表面投影（`text_surface.h`） | 仅内部 JSON |

`libliui_agency` 不依赖 core 或 ui，因此 World 可用于无头、离屏、测试、AT 和
Agent 场景；它也可以独立于具体窗口或渲染后端运行。

固定网格文本表面投影（G10）是 `libliui_agency` 的通用语义能力：输入可见行的
cell 簇与窗口几何，输出 terminal 节点的 `value`、逐码点 `text.rects`、
`caret`/`anchor` 与 cell ↔ 字节偏移映射；不绘制、不改 World，由宿主经既有
`world_set_node` 发布，LAP 与 AT-SPI 因此共享同一份文本语义。

### 2.3 World 投影模块

投影模块是正式的可选模块。它们把具体领域的对象和状态翻译成 World 中的
身份、属性、动作和事件，不建立第二套语义模型：

| 模块 | 职责 | 依赖 |
|---|---|---|
| `libliui_ui_agency` | UI 无障碍快照 → World 节点；World action → UI 请求 | `libliui_agency`、`libliui_ui` |
| `libliui_canvas_agency` | Canvas 状态与语义对象 → World；对象 action → 宿主回调 | `libliui_agency`、`libliui_core` |
| `libliui_agency_atspi` | World → AT-SPI 树与动作；AT 写回 → World action；公告转发 | `libliui_agency`、`libliui_ui` |

```text
                    libliui_agency（World）
                  ▲          ▲            ▲
      libliui_ui_agency  libliui_canvas_agency  libliui_agency_atspi
            │                │                  │
        libliui_ui       libliui_core          libliui_ui
            │
        libliui_core
```

`libliui_agency_atspi` 复用 UI 层内已有的 AT-SPI D-Bus 实现，因此当前依赖
`libliui_ui`；Agency 内核本身仍不依赖 UI 或 core。投影模块不拥有 World，也不
安放宿主私有状态；宿主创建、持有并同步它们。

### 2.4 Agency Host 组合根

`libliui_agency_host` 是可选的 GUI 应用组合模块，不是新的语义层：

- 创建并拥有 World；
- 根据描述创建可选的 Unix-socket server；
- 根据描述创建可选的 AT-SPI 投影；
- 提供 UI 线程调用的一次 `tick`：推进 World 时间、轮询 server、同步并处理
  AT-SPI；
- 不拥有 UI/Canvas 状态，不安装 action/command/input handler，也不替代各投影
  模块的同步与回写语义。

Notepad、UI preview、Qimen 与 Canvas acceptance 均使用它作为组合根。Ui 的
无障碍投影可通过 `AutoProjection` 在每帧 `Ui::end()` 自动同步；Canvas 语义
对象、Qimen/Jing 自定义 World 节点仍由应用声明并同步。

### 2.5 可选系统能力与 Agent 应用

`libliui_unix` 是独立于公共层和 Agency 的可选系统能力模块。它不依赖
`libliui_core`、`libliui_ui` 或 `libliui_agency`，提供原生 UNIX 环境探测、
系统工具能力清单和受权后的直接执行；系统能力不进入 World。

本地持久 PTY 会话（`libliui_unix_pty_session_*` / `native::PtySession`）面向交互式终端：
master fd 非阻塞，可由调用方接入自己的事件循环；会话只管理进程与终端生命周期，
不依赖 `libliui_core`。

`libliui_jing`（[JING.md](https://github.com/wrz1911/jing/blob/main/docs/JING.md)）是可选的景应用：它在客户端进程中组合
`libliui_ui`、可选的 `libliui_unix` 与自己的 Agent Loop。景的 Agent 可以
通过 `libliui_agency` 观察/控制应用，反向也可以通过 `libliui_unix` 使用
原生系统能力；两条路径在 Agent 层组合，不互相依赖。景和 `libliui_unix`
都不是 GUI 核心的必需部分。

## 3. 公共接口与内部实现

公共 C ABI 和 C++26 封装是库的公共边界（当前 ABI 为实验性）：

- `libliui_core` 导出窗口、Canvas、输入、文本、图像、图层与材质接口，
  内部由 `src/core/detail` 的 Wayland、Vulkan、文本和绘制实现提供；
- `libliui_ui` 导出测量、绘制、主题、公共 TextEdit 控制器和公共无障碍节点
  接口；公共 core 提供字素边界，内部即时模式 UI 提供布局、焦点、文本编辑、
  输入与控件语义；
- 公共头不出现 Wayland、Vulkan、systemd 或编译器专属类型；
- 仓库内应用可以直接使用内部即时模式 UI 构建交互式界面；公共 UI 边界提供
  可复用的绘制/测量子集和公共无障碍快照类型。

UI 与 Canvas 的语义通过公共节点和公共对象结构进入 World。投影模块不读取
应用私有字段，也不要求应用把内部对象布局暴露给 World。

## 4. 运行时模型

```text
Application / Window / frame
        │
        ├─ Ui / Canvas / 参考应用状态
        │        │ sync
        │        ▼
        │      World ────────────── Agent / AT-SPI
        │        │ action / command / input
        │        ▼
        └─ 宿主路由 → Ui 请求 / Canvas 回写 / 输入注入
```

- 窗口、输入、UI 和渲染回调默认在事件循环线程执行；
- 应用可注册公开事件源（fd 可读/可写、一次性/周期定时器）；回调在事件循环线程执行，
  可在回调内取消；线程与生命周期规则见 `core/application.h`；
- 帧节奏按需调度，动画显式请求新帧；
- World handler 在调用它的线程运行，宿主负责 UI 线程亲和性；
- 时间控制、服务器轮询和 AT-SPI 请求处理由宿主的事件循环驱动；
- **Agency server 与主循环原生集成**：多客户端 server（`libliui-agency/0.3`）的监听与连接 fd
  通过 `set_fd_listener` + `application->watch_fd` 挂入主循环 `sd_event`（景已删除旧的 16ms `agency_pump_`
  与 `scroll_pump_` 线程）。景侧 fd 回调内只做原子合并并 `post` 一个 `agency_poll_task`，由主循环任务
  先执行 `if (world_dirty_) sync_world()` 再 `host_tick()`（单轮 `process_posts` 上限 512，防饿死 Wayland IO），
  避免在 fd source 回调栈内同步做复杂重入或销毁宿主包装上下文。
  底层 C API `libliui_core_event_source_cancel` 按 `application.h` 契约可在自身回调内调用；但对捕获了
  C++ 对象生命周期的宿主 lambda，把取消与重活放到 `post` 任务里执行最稳（R11 实测经验）；
- **LAP 0.2 队列、背压与租约**：每连接分离响应队列 `resp_q` 与通知队列 `note_q`（偏移读替代 `erase(0,n)`）；
  订阅游标只在通知进入发送队列后 `commit`；单条响应超 4MiB 只把该条替换为 `-32002` 错误响应不断连；
  未确认/待发送积压到 16MiB 高水位暂停该 fd `POLLIN`、降到 4MiB 低水位恢复（内核背压）；订阅 journal 溢出必发
  `events.dropped`（`snapshot_required: true`）。写租约 `lease_token` 与可选 `expected_seq` 协调多写者；
  `observe.desktop` 异步化通过 `AsyncMailbox` 投递回主循环，不触碰已析构连接；消息投影采用视口窗口窗口化
  （`world_remove_nodes_batch` 批量压缩索引），使长会话投影节点数不随历史总长线性膨胀；
- **内部异步日志**：`src/core/detail/core/log.{hpp,cpp}`（内部 C++ 接口，非公共导出 C ABI）使用
  8192 槽 Vyukov MPMC 有界环 + 后台单消费者写 journald（满足 socket 判定或显式开启时）或批量 stderr，
  未达级别零格式化、ERROR 不限流不丢。详见 [JING-OBSERVABILITY.md](https://github.com/wrz1911/jing/blob/main/docs/JING-OBSERVABILITY.md)。
- 窗口输入注入与真实 Wayland 输入汇入同一窗口回调路径；
- AT-SPI 与 Agent 对同一 World action 使用相同验证和路由。

### 4.1 状态归属

- UI 维持输入、焦点、文本编辑、滚动和控件即时状态；公共 `TextEdit` 可托管
  文本/选区/撤销/IME 状态；视觉换行和滚动仍属于调用方，可选的可选
  `handle_key` 只映射调用方转发的键，不取焦点/事件路由；
- Canvas 维持绘制状态栈、图层、路径、图像、文字和材质资源；
- 应用维持产品状态与业务规则；
- World 维持稳定节点、语义动作、命令、事件、逻辑时间、会话和授权；
- 投影模块把状态映射到 World，并在动作写回时把请求交给宿主。
- 公开 UI 的事件分发只转发应用选定的目标与顺序；全局焦点、键盘遍历、默认
  取消和浮层焦点陷阱仍由应用/UI 持有，不进入 World 的强制状态；
  可选的 header-only `ui::InteractionContext`把同一组交互法封装成
  调用方持有的对象（稳定 Id、命中、焦点/focus-visible、Tab 遍历、Enter/Space、
  默认/取消、模态/浮层陷阱、roving）；它不绘制、不布局、不依赖 World，
  不用它时由应用自行实现；

世界身份来自稳定节点 ID：UI 节点使用 UI id 或确定性匿名 key，Canvas 对象
使用声明 ID；Text、Layer、Path、Image 可携带内建元数据，由投影模块生成
bounds、角色和状态描述。

### 4.2 多会话并发与视图焦点（已落地机制与剩余边界）

多个 LLM 会话并行执行与单一人类界面焦点分离：执行槽位按 sid（`session_id`）固定（`SessionRuntime`、唯一历史真源、
每会话唯一 `SessionInbox`、审批/提问按 `request_id` 分槽并带 TTL 与 `actor` 留痕）；GUI 已废除 detach/reattach，
槽位不因切换视图而搬迁。景 RPC 为 `libliui-jing-rpc/2`，每个连接持有独立 `viewing_sid`（省略 `session_id` 默认
回退本连接视图，`session.open`/`session.new` 的 `target` 默认为 self 只切本连接，显式传 host_ui 才切共享视图）。
详细契约见 [PRINCIPLES.md](PRINCIPLES.md) §10 与 [JING.md](https://github.com/wrz1911/jing/blob/main/docs/JING.md)。

**保留边界**：宿主 GUI 的共享显示视图仍以 `store.current_id_` 为显示真源（多窗口默认同步的投屏语义）；
跨客户端对同一 LAP World 的并发写由写租约 `lease_token`/`lease_epoch` fencing 与 `expected_seq` 协调（见
[AGENCY-PROTOCOL.md](AGENCY-PROTOCOL.md)）；`SessionStore` 跨进程单写者由 `jing-writer.lock` 保证。

## 5. 参考应用与验收

- **Notepad**：即时模式文本应用，支持选区、IME、文本写回、命令、时间和输入注入；
- **UI preview**：控件与主题预览，验证 UI 快照、焦点、文本、数值和时间；
- **Qimen**：复杂领域 UI，验证应用状态、历史、笔记、时间、焦点和动作；
- **Canvas acceptance**：只使用公开头文件的 Canvas/UI 场景，验证绘制、对象
  身份、Agent 操作、窗口捕获与 AT-SPI 写回。

这些应用不是核心的身份中心；它们验证同一组公共机制和投影语义。

## 6. 应用分层与模块边界

> 本节规定基于 libliui 的应用如何拆分领域库、框架库与应用层（原 APP-LAYERING 规范并入）。

### 6.1 三层与依赖方向

```text
领域库 libqimen          libliui 框架库
排盘/规则/数据/持久化      Canvas/UI/World/Agency/UNIX
        ▲                        ▲
        └──────── 应用层 ────────┘
         yinpanqimen 等 GUI 应用
```

- **领域库（domain lib）**：算法、规则、数据模型、查询/持久化接口。不得依赖 libliui、
  窗口、字体、Canvas 或任何 UI 类型；可以 headless 编译与测试，也能被多个应用复用。
- **框架库（libliui 各公共模块）**：通用图像、交互、文本、World/Agency、系统能力。
  不包含某个领域（例如奇门、历法、笔记）的规则；不为单一应用的界面而扩公共 API。
- **应用层（app/frontend）**：唯一同时链接领域库与框架库的一层；负责组合、输入翻译、
  视图状态与展示。业务状态不在这里另存一份真源。

依赖必须单向：**应用 → 框架，应用 → 领域；领域不依赖框架，框架不依赖领域。** 需要第三
个应用时（如 Qt 版与 libliui 版），只替换应用层，领域库不变。

### 6.2 接口与状态边界

- 领域库暴露**值、数据结构、枚举和意图接口**（如 `ChartSource`、`TermSource`、
  `HistorySource`、`IntentSink`），不传 `Widget*`、`Scene*`、`Window*` 或回调到控件；
  数据交付可同步或异步，但返回类型和错误必须与 UI 无关。
- 应用层的 `ViewState` 是显式输入；`build_scene(view, data)` 是纯函数，只产作者值，
  不读全局 UI、不发事件、不写持久化。
- 领域规则、业务状态与持久化在后端；应用只持有临时 UI 状态（hover、selected、
  scroll、focus、动画进度等）。输入只生产意图，意图由应用/后端分发。
- 节点 id ↔ 意图的映射只在应用层一个位置定义；鼠标/键盘、AT-SPI 与 LAP/World 的
  action 走同一条意图路径，不各自复制一份分支。
- 会话/记录/账本等跨重启数据由领域库或宿主服务拥有；不要把业务真源写进绘制回调、
  控件描述符或 World 快照。
- 错误和诊断带对象、字段、原因与可执行建议；领域错误由应用翻译成界面提示，不静默
  回退，不把内部异常当成功结果返回。

### 6.3 测试与升级

- **领域库**：headless 单测/属性测试/固定数据集；不依赖显示服务器、GPU 或 libliui。
- **应用层**：headless 布局探针与 golden、输入注入自测（selftest）；真实 Wayland 会话
  下做截图与关键 smoke；使用 LAP/AT-SPI 时由应用层 smoke 覆盖意图路径。
- **框架库**：按 TESTING 预设跑全量 ctest、ABI/API 索引与头文件一致性；头文件中
  多个翻译单元会包含的顶层函数必须是 `inline` 或模板（用多 TU 链接测试守住）。
- **升级主线**：记录编译时使用的 libliui 版本/构建目录；升级后重新构建两端，先跑
  领域库测试，再跑应用 golden/selftest 与真实会话 smoke；只在应用适配层处理 API
  变化，不把业务逻辑搬进框架，也不把框架临时特性写进领域库。

### 6.4 仓库与目录组织

- 领域库被多个应用复用、或有独立发布/维护节奏时，拆成独立仓库/独立构建目标；否则
  同一仓库内的 `lib/` 与 `app/` 目录也能保持同一依赖方向，不必为拆而拆。
- 参考实现：`~/jing/libqimen`（领域库）、`~/jing/yinpanqimen`（基于主线 libliui 的
  完整应用；分层与接口说明见该仓库 `README.md` 与 `docs/BACKEND-HANDOFF.md`）。
  两者与 libliui 的依赖只在应用层汇合。
- 公共库不反向依赖应用；不要为了一个页面的便利在 libliui 增加领域专用类型。
- 一个模块需要独立边界时，必须能说清责任、数据所有权与 headless 测试方式；否则先
  保持为应用内模块，避免过度拆分。

### 6.5 Agent 友好

- 领域动作（意图）应能映射成 World action/LAP 入口与稳定的 UI 节点 id；Agent 无需读
  渲染代码即可发现、触发、观察和纠错。
- 重要操作要有 typed JSON 面、错误码与 suggestions；状态快照来自同一份语义模型，
  界面与外部 Agent 不各自解释一遍。
- 新增能力优先暴露语义操作、观察手段与诊断，而不是只多画几个像素；应用层不要用
  绘制副作用充当业务 API。

### 6.6 反模式

- 领域库 `#include "libliui/..."`，或在领域 API 里出现 `Scene`/`Window`/控件回调。
- 框架库引入领域类型或为单一应用定制公共接口；应用层绕过领域库直接改持久化/规则。
- 把业务状态藏进 UI 绘制回调、控件描述符或 World 节点 JSON，导致 Agent 只看到像素
  或与真实状态不一致。
- 同一动作在鼠标路径、键盘路径、LAP/AT-SPI 路径分别实现一遍。
- 用一个带全局可变状态的“公共助手”跨越三层；循环依赖；把领域算法做成 UI 的私有
  实现导致其他应用无法复用。

### 6.7 最小模板

```text
libdomain/            # 不 include libliui；值类型 + 规则 + 数据源接口 + 意图接口
  include/domain/...
  src/...
  tests/              # headless 单测/属性/golden

libliui/              # 框架：通用 Canvas/UI/World/UNIX，无领域规则

app/                  # 只链接 libdomain + libliui
  src/view_state.hpp  # hover/selected/scroll/focus 等临时态
  src/scene.cpp       # build_scene(view, snapshot) 纯函数
  src/intent.cpp      # 节点 id → Intent → 领域接口
  tools/probe.cpp     # headless golden
  tests/              # selftest、golden、截图与 smoke
```

本规范的目标不是增加形式，而是让**算法能独立验证、界面能独立替换、框架升级不牵动
业务**；与项目“法由框架，形由应用”的定位一致。

## 7. 公共 API 风格

> 实验性 C / C++26 公共 API 设计约定；公共符号清单以公共头、ABI 快照与自动生成的 [LLM-API-INDEX.md](LLM-API-INDEX.md) 为准。

### 7.1 总体原则

- **显式**：资源由谁创建、谁销毁、在哪个线程使用，必须能从 API 和文档看出；
- **简单**：不做 Qt 式元对象、信号槽、深层继承或全局单例；
- **两层**：core 提供机制，ui 提供即时模式控件和主题；
- **可扩展**：字段尾部追加是默认首选风格（非硬禁令）；实验期允许直接破坏性重构，
  破坏性 C ABI 变更只升对应库 `SOVERSION`（不改 `project(VERSION)` major）并全仓重编，
  同步 ABI 快照、测试、示例、文档与变更说明，不留旧符号 shim；
- **C++26 优先**：C++ 侧使用现代类型，但经过公共 C ABI 边界（当前实验性）；
- **不自作主张**：库不隐藏全局状态、不自动创建窗口、不偷偷改变主题。

### 7.2 命名

```text
项目                 libliui
C++ 命名空间         libliui::core / libliui::ui
CMake 目标           libliui_core / libliui_ui
CMake 导入名         libliui::core / libliui::ui
公共头目录           include/libliui/core/、include/libliui/ui/
C ABI 函数前缀       libliui_core_*、libliui_ui_*
共享 C 类型前缀      libliui_*
宏                   LIBLIUI_* / LIBLIUI_UI_*
```

- C 函数用小写蛇形命名；
- C++ 类型使用 PascalCase；
- C ABI 对象统一使用不透明句柄类型；
- 立即模式控件使用显式 `Id`（64 位、调用方分配）标识，不使用指针地址作为
  持久 ID。

### 7.3 对象与生命周期

- `Application` 拥有事件循环与全局服务；
- `Window` 拥有表面、帧调度和该窗口的 UI 上下文；
- `Ui` 是即时模式框架在窗口中的上下文，不是 Qt 式对象树；
- `Canvas` 是一次绘制帧内的绘制入口，不在帧外长期保存；
- 字体、图像、选项等可跨帧持有，由明确的创建/销毁或引用计数管理；
- 没有全局隐式单例；如果库需要平台服务，由 `Application` 拥有并显式传递。

C++ 封装提供 RAII；C ABI 提供成对的创建/销毁函数。错误时输出句柄保持空值，
不返回半初始化对象。

### 7.4 函数与参数

- 创建函数接收一个版本化描述结构，返回状态并通过出参交出句柄；
- 不把多个布尔参数塞进一个函数；使用 flags 或选项结构，保留扩展空间；
- 返回值与错误分离：C ABI 返回状态码，结果通过出参；C++ 封装返回
  `std::expected` 或结果对象；
- 输入字符串使用 UTF-8；输出字符串遵守 ABI 文档里的所有权和有效期；
- 所有坐标、尺寸和 DPI 语义必须写明单位（逻辑像素/物理像素、缩放前/后）；
- 不提供依赖隐式 locale 的接口；算法和格式化固定使用显式参数；
- 不提供“自动猜主题/布局”的隐式行为；需要系统查询时用明确的能力/服务调用。

### 7.5 事件与即时模式

- 输入事件由运行时收集，按帧交给 UI；
- 控件是即时模式函数，不创建对象；状态由 `Ui`/调用方按 `Id` 保存；
- 不采用 Qt 的信号槽或 `QObject` 风格的回调注册；窗口生命周期回调和
  输入事件使用明确的 C 回调；
- 不把应用专属事件（如音乐播放、奇门盘型）放进 core/ui 事件枚举；
- 文本输入事件保留预编辑/提交/删除/候选位置等 IME 语义，不压缩成普通键盘
  事件；
- 公开 UI 的通用事件分发只按调用方给定的目标顺序转发；公共层不拥有焦点、
  键盘遍历、指针捕获或浮层焦点陷阱，组件适配器只处理被显式转发的事件；
  可选的 `ui::InteractionContext`是调用方持有的交互法对象，提供
  这些状态的显式状态机，但不取代分发、不接 World、不绘制；
- 文本编辑键位由可选的 `TextEdit::handle_key`按调用方选定的
  `KeyEvent` 映射；COPY/CUT/PASTE 以动作返回，焦点、剪贴板、IME 状态和
  重绘仍由调用方持有；不隐藏全局快捷键或 Tab 焦点遍历；
- 快捷键/命令绑定不在 core 中硬编码，也不提供统一的全局键盘和弦机制；
  具体动作由应用定义，文本编辑键位可选用 `TextEdit::handle_key` 的显式映射。

### 7.6 职责归属

| 内容 | 归 core | 归 ui | 归应用/模块 |
|---|---|---|---|
| 窗口、表面、显示器、DPI、事件循环 | 是 | 否 | 否 |
| Vulkan、Canvas、字体、文本排版 | 是 | 否 | 否 |
| 指针/键盘/IME/剪贴板原始事件 | 是 | 否 | 否 |
| 按钮、输入框、标签页、菜单、模态、滚动 | 否 | 是 | 否 |
| 布局、焦点、控件状态、文本编辑交互 | 否 | 是 | 否 |
| 主题 token、Light/Dark 内置主题 | 否 | 是 | 否 |
| 用户自定义主题/应用视觉 | 否 | 提供接口 | 是 |
| 播放器、歌单、歌词、音频/网络、奇门排盘 | 否 | 否 | 是 |
| 文件选择（自绘可选组件）/portal 集成 | 提供能力 | 可选组件 | 可组装 |

### 7.7 错误与诊断

- C ABI 的错误必须可区分“参数错误、未支持、状态错误、资源不足、内部错误”；
- 错误信息是辅助诊断，不作为程序分支依据；
- 无法满足当前平台基线时直接报告错误，不静默降级到 X11 或旧框架；
- C++ 封装提供便于调试的异常信息时，不得让异常穿过 C ABI；
- 库不能吞掉初始化和销毁错误；资源创建失败必须返回明确结果。

### 7.8 文档约定

- 每个公共符号至少有用途、参数单位/范围、所有权、线程和错误条件说明；
- 公共结构体字段必须注明默认值、0 值语义和版本；
- C ABI 与 C++ 封装同步维护；修改公共头时同步修改 ABI 文档与测试；
- 重大方向性取舍在对应契约文档或提交说明（变更说明）中写明理由；涉及尚未拍板的
  产品/原则边界时记入 [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)；
  历史决策档案 [`history/DECISIONS.md`](history/DECISIONS.md) 仅供追溯，不作当前规范；
- 文档里的示例必须能按声明编译，不能演示不存在的 API。

## 8. 开发方式：事件驱动与需求型

# 开发方式：事件驱动、需求型

`libliui` 不追求预先做完全部可能用到的功能。项目保持可扩展的基础能力，剩余
功能由真实需求驱动：用户 issue、PR、下游应用（景、奇门等）在使用中发现的
缺口，都可以成为下一步开发的输入。

**AI First 的需求来源**：本项目定位 **AI First**（人与 LLM 共同协作的世界），
因此「需求」不只来自人类用户提 issue 或 PR——**Agent 在真实使用应用（操作 World/LAP）和维护项目代码
过程中遇到的「不够直接、要猜参数/状态、接口易误用、问题难复现、新旧口径矛盾」，本身就是一等需求信号**。
框架的本职是做让 Agent 觉得「够直接」的转换层，具体上层交互形态如 Qt/GTK 一样留给应用与使用者自由发挥。
详见 [PRINCIPLES.md](PRINCIPLES.md) §9。

> **当前阶段**：Canvas 既定功能路线（P0–P4）已全部完成
> （历史路线归档于 `history/` 归档），
> 项目整体按本文“事件驱动、需求型”方式演进。公共 ABI/API 为实验性：采用
> ABI 方法论，不设冻结目标，0.1.0 不构成兼容承诺。旧的 B-448/B-449 稳定维护
> 清单已作为历史记录归档（`history/` 归档），
> 不再以此拒绝必要的接口修正。实验期接口调整必须同步头文件、ABI 快照、
> 索引、契约、测试、示例和文档。

### 8.1 原则

1. **基础先完整、可扩展**：事件循环、窗口、输入、Vulkan/文本绘制、即时模式
   UI、主题、布局和控件状态等基础能力要稳定、通用，不能绑死某个应用；
2. **按需求扩展**：没有真实使用场景的专用功能不提前塞进核心；
3. **应用先画、库后补**：景、奇门等真实应用先完成绘制和交互，发现缺少的控件、绘制
   原语或主题 token 后，再把可复用的部分做回 `libliui`；
4. **通用性优先**：来自某个应用的需求，进入库时先抽象成与音乐、棋局、账号
   无关的通用 API；应用专属内容留在应用或可选模块中；
5. **扩展不只是改代码**：公共 API/ABI、文档、测试、来源记录和许可证也同时
   更新；字段尾部追加是默认首选风格（非硬禁令），架构需要时直接破坏性重构，
   升对应库 `SOVERSION` 并同步快照与变更说明（非 SQL 迁移）。

### 8.2 需求流转

```text
user issue / PR / 景、奇门 App 使用
        │
        ▼
明确使用场景、最小复现和期望行为
        │
        ├─ 应用专属 ──→ 留在应用层
        ├─ 某种媒体/平台专属 ──→ 可选模块
        └─ 通用 GUI 能力 ──→ core 或 ui 的增量扩展
                              │
                              ▼
                 公共 API/ABI 草案 + 测试 + 文档/来源
                              │
                              ▼
                        下一个版本
```

### 8.3 归类规则

- 窗口、输入、IME、剪贴板、Vulkan、字体/文本、Canvas、事件循环：`libliui_core`；
- 布局、滚动、焦点、按钮/输入框/菜单/模态/提示、主题 token、动画状态：
  `libliui_ui`；
- 图片编解码、图标、媒体解码/输出、播放器、网络/provider：可选模块；
- 景的对话/工具业务、播放器页面、奇门盘面、音轨/歌单/歌词：应用层。

## 早期 Lyren 基础能力迁移（已并入基线）

早期已从 Lyren 迁入并自研扩展的基础能力（现已融入 `libliui_ui`，现行能力以
[`MODULES.md`](MODULES.md)、[`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)
与 [`PROVENANCE.md`](PROVENANCE.md) 为准）：

- 即时模式 UI 上下文、布局/裁剪/滚动、焦点与控件状态；
- 按钮、输入框、标签页、滑块、开关、菜单、模态、提示、tooltip、toast 等；
- cubic-bezier/spring 动画、悬停/按压反馈、出现/消失与滚动动效；
- 单行/多行文本编辑、文本框、IME 预编辑与光标状态；
- 帧调度/按需重绘状态；
- 通用主题系统（只保留 Light=Paper、Dark=Obsidian 两套内置主题）；
- 通用图标栅格化基础（只带通用图标集，应用可另行补齐自己的图标）。

音乐播放器专属的歌词、歌单、账号、在线服务 provider、托盘等不进入 GUI 核心。

### 8.4 验证入口与增量纪律

本地开发遵循增量优先纪律（完整硬规则与命令示例见根目录 [`AGENTS.md`](../AGENTS.md) §5 与 [`TESTING.md`](TESTING.md)，本文不重复维护第二份命令清单）：

- 纯文档/注释改动不跑构建或测试套件，只跑 `scripts/check_docs_links.py`、`scripts/check-docs-hygiene.py` 与 `git diff --check`；
- 代码改动只增量构建受影响库/应用 target 及**对应测试 target**，再用 `ctest -R` 精确点名跑定点测试；
- 跨模块公共 ABI 大改重编全部受影响目标并跑全部 ABI 快照/库存/索引检查；全量 workflow 与 `scripts/ci.sh` 矩阵由 CI 执行。

### 8.5 公开 UI ABI 的开放节奏

当前 `libliui_ui` 已开放一批公共 C ABI 与 C++26 封装（交互与无障碍边界见
[`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)，公共符号以
[`LLM-API-INDEX.md`](LLM-API-INDEX.md) 与 ABI 快照为准），签名不设冻结目标。
内部实现仍先在参考应用与真实场景中验证，等景、奇门等应用或外部 issue/PR 给出
真实使用场景后再按当前 ABI 方法论逐项公开，避免在没有消费者时一次性承诺大量
UI 接口。

## 9. 平台、ABI 与源目录

- 平台硬基线见 [PLATFORMS.md](PLATFORMS.md)（Linux / Wayland / systemd / Vulkan，无 X11 或 OpenGL 回退）；
- 公共 ABI 政策与操作步骤唯一真源见 [ABI-POLICY.md](ABI-POLICY.md)（本文不重复维护规则全文）；
- 模块目标、构建开关与各可选模块边界见 [MODULES.md](MODULES.md)。

### 9.1 源目录布局

```text
include/libliui/
  core/           库层公共 C ABI 与 C++ 封装
  ui/             UI 层公共 C ABI 与 C++ 封装
  agency/         World、协议、传输与 AT-SPI C ABI
  ui_agency/      UI → World 投影
  canvas_agency/  Canvas → World 投影
src/
  core/detail/    Wayland、Vulkan、文本、Canvas 实现
  ui/detail/      即时模式 UI、布局、文本编辑、无障碍
  agency/         Agency C ABI、传输、AT-SPI
  ui_agency/      UI → World 投影实现
  canvas_agency/  Canvas → World 投影实现
tests/            公共 ABI、离屏、Wayland、投影、AT-SPI 与应用验收
examples/         参考应用与公开契约验收
```

## 工程易错点：线程、fd 与生命周期补充细则（自原 AGENTS 迁入）

- **条件变量改标志必须配 `notify`**：`std::condition_variable::wait_until` 谓词只在 notify 或超时时评估（如退避取消 `cancel_backoff()` 必须锁内置标志后 `notify_all`）；
  RPC join worker 前先释放悬挂的审批/提问等待（否则 worker 卡在审批 CV、主线程卡在 join 互等死锁）。

- **worker 起跑与收尾窗口**：spawn worker 前在主循环同步 `mark_turn_loop_starting`（防 `reap_if_turn_loop_finished` 把尚未起跑的新 worker 误 join）；
  `turn_loop_active_` 在 `emit(turn_finished)` 第一行（早于广播）置 false，`running.store(false)` 在 worker 函数体完全收尾后执行——
  测试客户端收到 `turn_finished` 后判断可发新请求应以 `get_state` 的 `busy == false` 为准。

- **跨线程回调 post 回主循环时捕获固定目标**：如 `respond_to(捕获的 client, reply_id, ...)`，不要在 post lambda 里读可变的 `current_client`。

- **资源所有权与析构顺序**：`StorageActor` 必须先于 `SessionStore` 停止/析构（成员声明顺序靠后利用逆序析构）；后台 lambda 只捕获 `SessionStore*` 不捕获 UI `App`；
  后台容器回调不碰已析构对象（用 `lifetime_token_` weak_ptr）；用 `weak_ptr` 打破引用环（`ShellJob → control → lambda → job` 曾导致 LSan 泄漏与 jthread 未析构 terminate）；
  `thread_local` 持有的 C 库裸资源（如 `ZSTD_CCtx*`）用 RAII holder 包装析构自动 free（裸指针 LSan 报泄漏）。

- **fd、锁与 `sd_event` 细节**：`pipe2`/`fcntl` 统一 `O_CLOEXEC` 防 exec 泄漏 fd；`FlockGuard` 进程内注册表必须核对 `owner_pid == getpid()`
  （否则 fork 子进程继承缓存误判已持锁绕过跨进程 flock）；`flock` 先于 `sqlite3_open_v2` 与删库重建获取；`ServerWake` 写 `wake_fd` 与关闭 fd 用同一把锁同步防 fd 复用误写；
  `application->watch_fd` 的 fd 回调里只做原子合并并 `post` 轻量任务，把重活与宿主资源变更放 post 任务执行（C API `libliui_core_event_source_cancel` 契约虽允许回调内调，
  但避免在回调栈内同步析构包装它的 C++ 上下文）；`add_timer` 把 `unique_ptr` move 进 map 后必须访问 map 内裸指针，不能再用原 `unique_ptr` 变量。
