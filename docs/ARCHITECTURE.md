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

`libliui_jing`（[JING.md](JING.md)）是可选的景应用：它在客户端进程中组合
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
- **Agency server 与主循环原生集成（R11 后现状）**：多客户端 server（`libliui-agency/0.3`）的监听与连接 fd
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
- **内部异步日志（R12）**：`src/core/detail/core/log.{hpp,cpp}`（内部 C++ 接口，非公共导出 C ABI）使用
  8192 槽 Vyukov MPMC 有界环 + 后台单消费者写 journald（满足 socket 判定或显式开启时）或批量 stderr，
  未达级别零格式化、ERROR 不限流不丢。详见 [JING-OBSERVABILITY.md](JING-OBSERVABILITY.md)。
- 窗口输入注入与真实 Wayland 输入汇入同一窗口回调路径；
- AT-SPI 与 Agent 对同一 World action 使用相同验证和路由。

### 4.1 状态归属

- UI 维持输入、焦点、文本编辑、滚动和控件即时状态；公共 `TextEdit` 可托管
  文本/选区/撤销/IME 状态；视觉换行和滚动仍属于调用方，B-750 的可选
  `handle_key` 只映射调用方转发的键，不取焦点/事件路由；
- Canvas 维持绘制状态栈、图层、路径、图像、文字和材质资源；
- 应用维持产品状态与业务规则；
- World 维持稳定节点、语义动作、命令、事件、虚拟时间、会话和授权；
- 投影模块把状态映射到 World，并在动作写回时把请求交给宿主。
- 公开 UI 的事件分发只转发应用选定的目标与顺序；全局焦点、键盘遍历、默认
  取消和浮层焦点陷阱仍由应用/UI 持有，不进入 World 的强制状态（B-464）；
  可选的 header-only `ui::InteractionContext`（B-749）把同一组交互法封装成
  调用方持有的对象（稳定 Id、命中、焦点/focus-visible、Tab 遍历、Enter/Space、
  默认/取消、模态/浮层陷阱、roving）；它不绘制、不布局、不依赖 World，
  不用它时由应用自行实现；

世界身份来自稳定节点 ID：UI 节点使用 UI id 或确定性匿名 key，Canvas 对象
使用声明 ID；Text、Layer、Path、Image 可携带内建元数据，由投影模块生成
bounds、角色和状态描述。

### 4.2 多会话并发与视图焦点（AI First 演进边界）

AI First 下，多个 LLM 会话并行干活是常态，而人类查看界面的焦点是串行的。架构演进方向是
**执行槽位（按 `session_id` 固定 `SessionRuntime`、唯一模型历史真源、单一收件箱）与视图焦点（`viewing_sid`）分离**，
审批与提问按 `approval_id` 分槽；完整目标与四条「地天泰」判据见 [PRINCIPLES.md](PRINCIPLES.md) §10。

**当前实现边界（勿把演进方向当成已实现）**：景 RPC 目前仍为单一主 `worker` 线程配合全局 `running` /
`owner_generation` 会话锁，后台会话回合依赖 detach/reattach 容器，RPC 审批仍存在进程级单槽状态，
`SessionStore` 仍保留 `current_id_` 视图缓存（但已提供显式 sid 写接口与跨进程单写者 `jing-writer.lock`）。
多自动化客户端对同一窗口 UI 的并发写已由 LAP 0.2 写租约与 `expected_seq` 协调。

## 5. 参考应用与验收

- **Notepad**：即时模式文本应用，支持选区、IME、文本写回、命令、时间和输入注入；
- **UI preview**：控件与主题预览，验证 UI 快照、焦点、文本、数值和时间；
- **Qimen**：复杂领域 UI，验证应用状态、历史、笔记、时间、焦点和动作；
- **Canvas acceptance**：只使用公开头文件的 Canvas/UI 场景，验证绘制、对象
  身份、Agent 操作、窗口捕获与 AT-SPI 写回。

这些应用不是核心的身份中心；它们验证同一组公共机制和投影语义。

## 6. 平台与 ABI

- Linux 唯一支持目标与硬基线：Wayland、systemd `sd-event`/`sd-bus`、Vulkan 1.3；
- Arch Linux rolling、Clang、C++26、libstdc++、x86-64-v3；
- 公共边界使用 C ABI，C++26 封装是主要调用方式；详细规则见
  [ABI-POLICY.md](ABI-POLICY.md) 和 [API-STYLE.md](API-STYLE.md)；
- 当前公共 ABI/API 为实验性，采用 ABI 方法论（快照、验证、索引、差异），
  不设冻结目标；0.1.0 不是兼容承诺。实验期零兼容包袱：架构需要时允许直接
  破坏性重构，不留旧符号 shim 或双协议栈；破坏性 C ABI **只升对应库自身的
  `SOVERSION`**（严禁改 `project(VERSION)` major）并全仓重编，同步更新 ABI 快照、
  索引、契约、示例、测试与变更说明（文档/提交记录说明，非 SQL 迁移）。这里的
  相容性指人与 LLM 从公开材料出发的公共契约相容性，不是旧二进制永不变化；
- 平台细节见 [PLATFORMS.md](PLATFORMS.md)。

## 7. 源目录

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
