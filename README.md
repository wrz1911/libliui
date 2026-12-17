# libliui（离为火）

> **以 Vulkan 为炉，以 World 为本体，以 Canvas 为像，以 Agency 为义的原生图像与交互框架。**

libliui 不是一个带着预设按钮、菜单和视觉规范的 UI 库。它从一个更早的问题出发：

> 程序如何成为一个图像能够成立、任何心智都能够看见并进入的世界？

传统 UI 工具包从控件出发：按钮应该多高，菜单应该几层，对话框应该如何布局。libliui 从图像和行动出发：屏幕上的像如何被画出来，像的意义如何被理解，人的手、辅助技术的手、Agent 的手如何进入同一幅像。

## 离为火

“离”不是离开，而是**附丽**。《彖传》说：“离，丽也。日月丽乎天，百谷草木丽乎土。”火没有自己的形体，它依附于薪柴而明；光没有自己的形体，它依附于物而成像。离卦 ☲ 外阳内阴，是外明而中虚：能照万物，是因为中心不自满。

“离为火”对 libliui 有几层含义：

- **离为文明**：界面不是装饰，是有纹样的光。
- **离为图像**：框架的对象是“像”；奇门里离宫配景门，对应文书、影像、屏幕、电脑与影视。
- **离为电、为光**：GPU 原本为图像而生，后来承担 AI 计算。Vulkan 之名来自火神，libliui 从一开始就立在这团火上。
- **离中虚**：大模型没有固定的身体，它的中心是空的；Agent 必须借一个世界来获得形体，程序就是它暂时的身体。

因此 libliui 不规定火应烧成什么器形。它只建立让火足够纯、足够自由、足够可扩展的炉膛。

## 一个世界，两扇门

libliui 的核心是一个 **World**：程序真实存在的世界，包含对象、语义、状态、文本、焦点、输入、动作、事件、时间与授权。

World 有两扇同级的门：

```text
                    ┌── Canvas  像：World 如何被看见
World ──────────────┼── Agency  义：World 如何被理解、操作、进入
                    └── Time    脉：World 如何连续地变化
```

- **Canvas Core**：图像之门。目标是让任何图像都能被表达、被操作，并且应用可以定义框架没有预想过的 GPU 材质与效果。
- **Agency Core**：语义与行动之门。人、键盘、屏幕阅读器、Agent、未来的其他心智，都通过这里观察和行动。
- **Time**：世界的时间轴。状态变化默认连续，Agent 和测试可以暂停、步进、回放。
- **Grant**：用户授权。开发期由开发者全开；运行期由使用者决定谁能进入这个世界。

Canvas 和 Agency 不是上下级。它们共同指向同一个 World：一个是像，一个是义；文字、输入、IME、焦点、无障碍与 Agent 都是这个世界的同级能力。

## 法由框架，形由应用

libliui 预设的是**法**，不预设**形**。

- **法**：身份、语义、时间、焦点、文本与 IME、输入仲裁、无障碍、连续过渡、质量的按角色分层；
- **形**：按钮长什么样、菜单如何展开、布局如何、产品如何说话。

框架提供法，应用生成形。框架不该规定所有应用都要长成同一种界面；也不该让每个应用重新发明文字编辑、输入法、焦点、无障碍和 GPU 合成。

现有的 `Button`、`Select`、`List`、`DateTimePicker` 等公开控件，是框架的参考控件集，与核心语义共用同一个 World。它们不是 libliui 的身份中心，也不规定应用必须采用的视觉语言。框架投资集中在两个内核：

- **Agency Core**：让 Agent 与无障碍使用同一个原生 World；
- **Canvas Core**：把可扩展的绘图能力做到真正完备。

Notepad、奇门、UI preview 是仓库内的参考应用，用于验证同一组公共机制如何被使用；通用能力进入内核后，再在这些应用中验证。

## Agent 友好就是无障碍

Agent 与无障碍共享同一组基本条件：稳定身份、语义状态、可观察性、可执行性、文本与焦点、时间、授权。它们的区别只是 Profile：

- **AT Profile**：标准 role / state / action / event，供屏幕阅读器和系统无障碍使用；
- **Agent Profile**：完整观察、原始输入、应用命令、帧读取、时间步进、暂停与回放。

两者共用同一个 World。屏幕、离屏、系统无障碍、Agent 都是这个世界的投影；系统 AT-SPI/UI Automation 是兼容投影，不是第二个真源。Agent 不依赖截图猜坐标，也不依赖操作系统无障碍树。

无头模式是“没有屏幕的世界”；离屏模式是“没有窗口的世界”；无障碍模式是“不依赖视觉的世界”。它们的原始用途是让一个 Agent 能够完整地观察和操作程序。

开发期由开发者授权，运行期由使用者授权。授权是礼，是把世界交给另一个心智的动作，不是层层隐私审查；对需要它的人，Agent 的眼睛和手是义肢，不是摄像头。

协议与边界见 **[Agency Protocol](docs/AGENCY-PROTOCOL.md)**，总纲见 **[Principles](docs/PRINCIPLES.md)**。

## Canvas 要真正完备

Canvas 不是不断变长的 draw 函数列表，而是要让图像表达真正闭包的对象模型：

- Canvas：目标、坐标、DPI、颜色空间与状态栈；
- Path：路径、填充、描边、裁剪与命中；
- Paint：纯色、渐变、图片、混合与滤波；
- Layer：离屏、分组透明度、遮罩与合成；
- Image：图像、采样、色彩空间与资源；
- Text：shaping、布局与字形；
- Material：应用自定义的 GPU 材质、着色器与绘制管线。

“完备”意味着：在目标范围内，任何图像都能由同一组基本对象组合出来；应用能扩展出框架没有预想的材质与效果；一个只读过公开规范、示例与测试的 Agent，能写出复杂绘图程序而不需要知道隐藏约定。

没有 Material 这条扩展路径，Canvas 仍然只是一个传统 2D 库，不能发挥 Vulkan 的意义。契约见 **[Canvas Contract](docs/CANVAS-CONTRACT.md)**。

## 当前状态

libliui 当前处于开发期；架构以 World、Canvas Core、Agency Core 和 World 投影模块为中心。

- 公共机制层是 `libliui_core` 与 `libliui_ui`；World 由独立语义内核 `libliui_agency` 提供。
- `libliui_agency_host` 是可选的组合根，拥有 World、可选 server 与 AT-SPI，并提供单一的 UI 线程 tick；Notepad、UI preview、Qimen 与 Canvas acceptance 均已使用。
- `libliui_unix` 是可选的系统能力模块，首版提供原生 UNIX 环境探测、工具能力清单、shell 作业流与原生文件句柄；它不进入 `libliui_core` / `libliui_ui`。
- `libliui-unixd` 是可选本地 UDS 能力服务，使用 `SO_PEERCRED` 认证，支持环境、shell 与流式输出；景可用 `--unix-socket` 切换到服务端能力，远程通过 SSH/PAM 转发同一个 socket。它不承担 Agent/UI 语义。
- UI 与 Canvas 通过 `libliui_ui_agency`、`libliui_canvas_agency` 投影到 World；AT-SPI 通过 `libliui_agency_atspi` 连接同一个 World。
- Agent、AT-SPI、Canvas 与 UI 共享节点身份、语义、动作、时间与授权；Notepad、奇门、UI preview 和 Canvas acceptance 是公开机制与投影的参考应用。
- 公共接口遵循 ABI-POLICY；开发期允许调整边界，但每次变更同时更新 ABI 快照、契约和文档。

首版原生 Agent 应用“景（jing）”——实现愿望的窗口——已经可以运行：它以
`libliui_ui`、可选的 `libliui_unix` 和 Agency World 为基础，提供愿望输入、
Light 三栏界面、会话恢复、模型对话、shell 工具审批与实时系统 I/O，并允许
外部 Agent 通过 `--agency` 观察和控制。项目定义、首版边界和运行方式见
[docs/JING.md](docs/JING.md)。

现有实现清单、完整构建/测试命令、可选模块和示例入口统一见 **[Implementation Status](docs/IMPLEMENTATION-STATUS.md)**。技术文档索引见 **[docs/README.md](docs/README.md)**。

## 构建当前代码

当前验收环境是 Arch Linux rolling、Clang 23+、C++26、libstdc++、x86-64-v3、Wayland、systemd 262+ 与 Vulkan 1.3；Agency Core 构建另外需要 `nlohmann-json` 头文件包，景的会话存储需要 SQLite3（含 FTS5 trigram）。

```sh
cmake --preset dev
cmake --build --preset dev -j 4
ctest --preset dev
```

运行现有参考程序：

```sh
./build/libliui_notepad_demo
./build/libliui_ui_preview_demo
```

原生 Agent 应用“景”需要可选网络和 UNIX 能力模块：

```sh
cmake --preset jing
cmake --build --preset jing -j 4
./build-jing/libliui_jing
```

模型可使用景内“设置”里的 DeepSeek 账号登录，或通过
`JING_API_KEY`（`DEEPSEEK_API_KEY`）提供 API key；当前会话的模型与思考强度
在发送按钮左侧选择。完整配置、
工具审批、Agent 的实时 poll/stop 控制流和原生文件/目录句柄说明见
[docs/JING.md](docs/JING.md)。Agent 可以创建、更新并动态加载自己的
`manifest + bash` 工具；会话日志使用 SQLite WAL/FTS5，大内容通过
artifact 存储；Agent 和外部 Agent 可按会话检索并回读历史。

更多可选模块、静态构建、ASan、Wayland 集成和离屏图形回归见 [Implementation Status](docs/IMPLEMENTATION-STATUS.md) 与 [Testing](docs/TESTING.md)。

## 阅读路径

| 你想了解 | 先读 |
|---|---|
| 为什么做 libliui，“离为火”是什么 | [Principles](docs/PRINCIPLES.md) |
| 当前分层、模块依赖与运行时 | [Architecture](docs/ARCHITECTURE.md) |
| 模块清单与可选模块 | [Modules](docs/MODULES.md) |
| Agent 与无障碍如何共用一个原生世界 | [Agency Protocol](docs/AGENCY-PROTOCOL.md) |
| 绘图能力如何做到完备、如何扩展 | [Canvas Contract](docs/CANVAS-CONTRACT.md) |
| 现有代码到底实现到了哪里 | [Implementation Status](docs/IMPLEMENTATION-STATUS.md) |
| 当前架构与模块拓扑 | [Architecture](docs/ARCHITECTURE.md) |
| 平台、ABI、API 风格 | [Platforms](docs/PLATFORMS.md)、[ABI Policy](docs/ABI-POLICY.md)、[API Style](docs/API-STYLE.md) |
| 测试、性能与 CI | [Testing](docs/TESTING.md)、[Performance](docs/PERFORMANCE.md)、[CI](docs/CI.md) |
| 参与开发、需求原则 | [Development](docs/DEVELOPMENT.md) |
| 来源、版权与 Lyren 关系 | [Provenance](docs/PROVENANCE.md) |
| 早期路线图、设计调研与逐轮记录 | [History](docs/history/README.md) |

## 明确不做

- 不引入 Qt、GTK、SDL、GLFW、GLib、ImGui 等外部 UI/窗口框架；
- 不把现代 GUI 界面的视觉规范写进框架核心；
- 不支持 X11，不提供 OpenGL/旧事件循环/旧 CPU 回退；
- 不把播放器或某个应用的专属界面写进 GUI 核心；
- 不把 libliui 做成某一个大模型的封闭前端。协议必须对任何有行动能力的心智开放。

## 来源与许可

libliui 不是 Lyren 的官方分支，也不代表 Lyren 原作者背书。架构来源、继承内容、许可证与固定提交见 [Provenance](docs/PROVENANCE.md) 和 [NOTICE.md](NOTICE.md)。本项目使用 MIT 许可证，见 [LICENSE](LICENSE)。
