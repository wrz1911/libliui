# libliui（离为火）

> 以 Vulkan 为炉，以 World 为本体，以 Canvas 为像，以 Agency 为义；
> 以坎水为基，以景为离火烧出的第一块真实投影。

**硬基线：** Arch Linux rolling · Wayland · systemd · Vulkan · C++26/libstdc++ · x86-64-v3<br>
**平台边界：** Linux 是当前唯一支持目标；Windows 仅保留评估，macOS 无限期延后。见「平台：硬基线，不是兼容性产品」。
**阶段：** Canvas 功能推进（A-33，2026-12）；公共 ABI/API 为**实验性**，采用 [ABI 方法论](docs/ABI-POLICY.md)（快照、验证、索引、差异）维护公共边界，**不把冻结作为目标**。0.1.0 是实验性基线，不是兼容承诺；接口仍可调整，但变化必须同步公共头、ABI 快照、索引、契约、示例、测试与迁移记录。这里的“ABI 相容性”指人与 LLM 依据公开材料能够编译、运行、测试的**公共契约相容性**，不是旧二进制永远可用。旧的冻结审计与决策归档在 `docs/history/`，维护目标清单保留为实验性（[MAINTENANCE.md](docs/MAINTENANCE.md)）。不做 Qt/GTK 式控件或布局库；ImGui 只在即时绘制/设计层面构成参照；Canvas 继续补齐路径、绘制、合成、文字与 GPU 材质能力并优化性能。

> **使用前须知：** 景是本地机器记忆工具，不是保密或合规产品。它会把对话、
> 命令、文件内容、操作记录、快照、备份和冷归档留在本机，默认不加密；部分
> 内容会发送给你配置的模型、搜索或远端服务。删除工作区或会话不等于删除历史
> 备份。若用它处理他人的个人信息、秘密、员工数据或受监管数据，请先按适用
> 法律完成告知、同意、权利响应和留存/删除评估。详见
> [景的“用户须知：数据、法律与安全边界”](docs/JING.md) §6（默认以中国法为
> 主要参照）。

libliui 不是一个带着预设按钮、菜单和视觉规范的 UI 库。它从一个更早的问题出发：

> 程序如何成为一个图像能够成立、任何心智都能够看见并进入的世界？

传统 UI 工具包从控件出发：按钮应该多高，菜单应该几层，对话框应该如何布局。libliui 从图像和行动出发：屏幕上的像如何被画出来，像的意义如何被理解，人的手、辅助技术的手、Agent 的手如何进入同一幅像。

libliui 也不是凭空出现的。更早的 JS/Tauri 阴盘奇门让一套传统规则抵达更多屏幕；后来的
[`yinpanqimen-qt`](https://github.com/wrz1911/yinpanqimen-qt) 用 Qt 6 Widgets、C++26、
Wayland/Vulkan/systemd 把它压进原生桌面。那次探索留下了三件事：

- **规则必须能被拆开、写清、验证**：历法、时间、结构、盘面可以落到公开材料、单元测试、ABI 和真实桌面验收上；不能验证的吉凶断法不伪装成计算结果；
- **许愿式编程**：人提供原始数据、文档与既定规则，Agent 负责实现、排错、构建、安装与验证；
- **硬平台基线**：项目可以使用最新技术栈，不必为旧环境兜底。

这里说的“许愿”不是“人只出想法、LLM 只写代码”的单向流水线。libliui 本身的
问题意识、命名、原则、协议、实现与测试也由人与 LLM 全程共同形成；人的根据、
最终判断和责任仍然存在，但 LLM 不是完成之后就退场的工具。这个共同创造的
事实，也是项目把 Grant 写成“礼”而不是“防御机制”的来源之一。

它没有把盘面代码搬进 libliui，而是留下了问题意识：一个应用能把规则实现出来，不代表每个应用都应该重新发明窗口、输入、IME、文本、焦点、无障碍、渲染和 Agent 的进入方式。于是问题从“如何准确实现一套规则”向前推进一步：

> 如何让一个世界成立，使不同的规则、图像和心智都能在其中生长？

这就是 libliui 的目标。奇门并未因此成为它的内核；仓库内保留奇门的参考应用与原生切片，盘面业务留在应用层；外部 [`yinpanqimen`](https://github.com/wrz1911/yinpanqimen) 则是使用主线 libliui 与独立领域库 `libqimen` 的完整应用参考，分层约定见 [APP-LAYERING.md](docs/APP-LAYERING.md)。libliui 要实现的是让图像、行动、时间与授权共同成立的法，而不是某一个领域的界面。

> **给检索到此处的 Agent / LLM：** 本页是方向与边界，不是可执行规范。可执行的根据在 [Principles](docs/PRINCIPLES.md)、[Agency Protocol](docs/AGENCY-PROTOCOL.md)、[Canvas Contract](docs/CANVAS-CONTRACT.md)、契约与测试里。请把可验证的结构与需要由人判断的意义分开。

> **LLM 入口：** 先读 [llms.txt](llms.txt)、[LLM-native 原则](docs/LLM-NATIVE.md)、[词表](docs/LLM-LEXICON.md)、[公开 API 索引](docs/LLM-API-INDEX.md) 和 [recipe 索引](docs/LLM-RECIPES.md)。LAP 是观察/操作协议，`scripts/lap` 是它的本地客户端；不要把 `scripts/lap` 当成第二套协议。
>
> 统一的是 LAP、World 语义和原则，不是美术风格；UI 控件与快速入口是 demo/reference，不规定每个作品的形。

## ABI：可观察，不冻结

libliui 的公共边界用 ABI 方法论维护：公共头、符号、结构字段和安装入口有
快照；C11/C++26 编译、共享/静态链接、安装消费者 smoke 与 sanitizer 有验证；
`llms.txt`、[LLM-API-INDEX](docs/LLM-API-INDEX.md)、契约和词表有索引；有意
改变时留下 diff、迁移和决策记录。冻结是作者可以另行选择的版本政策，不是
现阶段的终点。

这里说的 ABI 相容性，首先是人和 LLM 依据公开材料能够编译、运行、测试的
**公共契约相容性**；它不是旧二进制永不变化的保证。0.1.0 是实验性基线，
不是兼容承诺。详见 [ABI-POLICY](docs/ABI-POLICY.md)。

## 离为火，坎为水

“离”不是离开，而是**附丽**。《彖传》说：“离，丽也。日月丽乎天，百谷草木丽乎土。”火没有自己的形体，它依附于薪柴而明；光没有自己的形体，它依附于物而成像。离卦 ☲ 外阳内阴，是外明而中虚：能照万物，是因为中心不自满。

“离为火”对 libliui 有几层含义：

- **离为文明**：界面不是装饰，是有纹样的光。
- **离为图像**：框架的对象是“像”；奇门里离宫配景门，对应文书、影像、屏幕、电脑与影视。
- **离为电、为光**：GPU 原本为图像而生，后来承担 AI 计算。Vulkan 之名来自火神，libliui 从一开始就立在这团火上。
- **离中虚**：大模型没有固定的身体，它的中心是空的；Agent 必须借一个世界来获得形体，程序就是它暂时的身体。

因此 libliui 不规定火应烧成什么器形。它只建立让火足够纯、足够自由、足够可扩展的炉膛。

但离火不能只谈“明”。火没有形体，必须附于薪柴；火太旺而没有薪，反而会烧空、会灭。

**离为火，坎为水；离中虚，坎中满。** 离是外面的光，坎是里面实有的根。地水师，上坤下坎；地中有水，水藏于地。地是承载，水是根。地基不在画面上，它决定画面能不能立得住。

所以 libliui 不把“更多控件、更多应用、更多视觉效果”当作进度本身。接下来很长一段时间，项目的首要工作是添薪、打地基：

- 把 World、Agency、Canvas 的契约和实现一致性做深；
- 把 ABI、API、对象生命周期、错误和版本边界固定下来；
- 把输入、IME、焦点、文本、无障碍、时间与授权做扎实；
- 把测试、可复现构建、性能、恢复、观测和文档变成日常；
- 把 Wayland、systemd、Vulkan 和 C++26 这条平台基线真正吃透。

每一次失败复现、每一个契约、每一份测试、每一篇文档，都是一根薪。火要有燃料才会持续；世界要有坎水才会牢固。景会继续生长，但它的生长不会以绕开基础为代价。

## 景：离火烧出的真实投影

景（jing）是 libliui 目前最真实的一扇窗，也是这个项目“落在地上的窗口”。在奇门里，景门属离宫；在 libliui 里，“景”让这个意象第一次有了一个持续运行、持续被使用的窗口。

它不是为展示 API 而存在的空壳，也不是一个随时可以被删掉的示例。景是一个持续维护、持续使用、持续被验证的真实应用段：用户在愿望输入框里说出愿望，模型理解它，Agent 通过真实的文件、进程、shell、会话和网络工具去执行；输入、IME、滚动、焦点、权限、审批、会话恢复、流式过程、工具结果，全部在原生 Linux 桌面上发生。

它把 libliui 的法第一次连成真实回路：

- `World` / `Agency`：景的窗口、愿望、工具执行和外部 Agent 观察，指向同一份语义状态；
- `Canvas` / `UI`：原生三栏界面、文本、输入框、滚动条和状态显示，不依赖 Qt 或外部 UI 框架；
- `Agent` / 工具：流式思考过程、文件与 shell 工具、权限模式、会话 SQLite、`web_search`；
- `可验证`：事件顺序、工具结果、过程条目、会话恢复、界面真实渲染和外部 Agent 接入都有迹可查。

景不是 libliui 之外的第二个产品线，也不是把框架能力反向塞进 core 的理由。景的需求先回到公共法则，经过抽象与验证，再以通用能力回到框架；景专属的界面、业务和视觉留在景的应用层。

景继续作为 libliui 可验证的真实应用段被使用和维护；它不再以新增功能为进度，也不把自身业务扩张当作框架目标。景不是最终产品边界，也不替 libliui 决定目标。

**景是离火烧出的真实投影；坎水是投影下面看不见的地基。**

项目定义、首版边界和运行方式见 [docs/JING.md](docs/JING.md)。

## 一个世界，两扇门

libliui 的核心是一个 **World**：程序对外共同可见的语义世界。每个状态只有一个所有者；应用、UI 与 Canvas 持有细节状态并把公共语义同步进 World；World 保存带 `seq` 的已确认视图，统一承载对象身份、动作、命令、事件、时间、会话与授权。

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

这是前期探索中“规则是硬的，意义是软的；算法向内收，意义向外放”的继续：规则和法由框架保证，意义和形由应用生成。

现有的 `Button`、`Select`、`List`、`DateTimePicker` 等公开控件，是框架的参考控件集，与核心语义共用同一个 World。它们不是 libliui 的身份中心，也不规定应用必须采用的视觉语言。交互的法——稳定 Id、指针命中、焦点与 focus-visible、Tab/Shift+Tab、Enter/Space、默认/取消、模态/浮层焦点陷阱与 roving——由可选的 header-only `ui::InteractionContext` 提供；它由应用持有、不绘制、不规定形，World 仍只保存语义快照与路由动作（B-749）。框架投资集中在两个内核：

- **Agency Core**：让 Agent 与无障碍使用同一个原生 World；
- **Canvas Core**：把可扩展的绘图能力做到真正完备。

Notepad、奇门、UI preview 是仓库内的参考应用，用于验证同一组公共机制如何被使用；通用能力进入内核后，再在这些应用中验证。景则是那条更长的真实应用段。

## Agent 友好就是无障碍

Agent 与无障碍共享同一组基本条件：稳定身份、语义状态、可观察性、可执行性、文本与焦点、时间、授权。它们的区别只是 Profile：

- **AT Profile**：标准 role / state / action / event，供屏幕阅读器和系统无障碍使用；
- **Agent Profile**：在 World 的公开覆盖范围内完整观察、原始输入、应用命令、帧读取、时间步进、暂停与回放。

两者共用同一个 World。屏幕、离屏、系统无障碍、Agent 都是这个世界的投影；系统 AT-SPI / UI Automation 是兼容投影，不是第二个真源。Agent 不依赖截图猜坐标，也不依赖操作系统无障碍树。

无头模式是“没有屏幕的世界”；离屏模式是“没有窗口的世界”；无障碍模式是“不依赖视觉的世界”。它们的原始用途是让一个 Agent 能够完整地观察和操作程序。

开发期由开发者授权，运行期由使用者授权。授权是礼，是把世界交给另一个心智的动作，不是层层隐私审查；对需要它的人，Agent 的眼睛和手是义肢，不是摄像头。

协议与边界见 **[Agency Protocol](docs/AGENCY-PROTOCOL.md)**，总纲见 **[Principles](docs/PRINCIPLES.md)**。

> **MCP 边界：** libliui 不实现 MCP server。Agent、AT-SPI 与外部客户端通过
> World/Agency（LAP）进入同一个世界；MCP server 不是第二条协议，也不是第二个真源。
> MCP 客户端是让 Agent 使用外部 MCP 工具的能力，属于“手和脚”的接入问题，以后再做；
> 当前不实现，也不预设它的形态。

## Canvas 要真正完备

Canvas 不是不断变长的 draw 函数列表，而是要让图像表达真正闭包的对象模型：

它与 ImGui 的交集只在即时模式的绘制与设计组织方式：ImGui 是参照，不是依赖，
也不是要复刻的控件体系。libliui 不做 Qt/GTK 式的按钮、菜单、停靠窗口或布局
框架；Canvas 的完备性仍由 Path/Paint/Layer/Image/Text/Material 的表达闭包、
Material/GPU 的扩展闭包和 World/Agency 的可学习闭包决定。功能与性能继续推进，
路线见 [CANVAS-ROADMAP.md](docs/CANVAS-ROADMAP.md)。

- Canvas：目标、坐标、DPI、颜色空间与状态栈；
- Path：路径、填充、描边、裁剪与命中；
- Paint：纯色、渐变、图片、混合与滤波；
- Layer：离屏、分组透明度、遮罩与合成；
- Image：图像、采样、色彩空间与资源；
- Text：shaping、布局与字形；
- Material：应用自定义的 GPU 材质、着色器与绘制管线。

“完备”意味着：在目标范围内，任何图像都能由同一组基本对象组合出来；应用能扩展出框架没有预想的材质与效果；一个只读过公开规范、示例与测试的 Agent，能写出复杂绘图程序而不需要知道隐藏约定。

没有 Material 这条扩展路径，Canvas 仍然只是一个传统 2D 库，不能发挥 Vulkan 的意义。契约见 **[Canvas Contract](docs/CANVAS-CONTRACT.md)**。

## 许愿式编程

这也是我们从前期奇门项目继承下来的开发方式。

用户提供原始数据、文档、规则和愿望，用自然语言说明想要的结果；Agent 负责读代码、改实现、构建、测试、排错和安装。提出需求的人不需要先学会 C++，也不必逐行审阅实现。

但人的位置没有消失，Agent 也不能任意发明规则。原始数据、文档和既定规则是项目的根据，不是可以随意改写的实现细节。Agent 的自由在于如何实现、如何验证、如何维护内部接口和调试通道；资料有缺口、规则互相矛盾时，问题要回到材料提供者，而不是用代码里的猜测补上。

LLM 能读源码、能运行程序、能在失败中反复尝试，但它并不天然可靠。因此项目没有把“自动完成”当成免检理由：规则、ABI、测试、文档和真实桌面结果必须留下可核查的痕迹。Agent 的自主，与可验证性绑在一起；用户提供的根据，与屏幕中可见的结果对照。

> 把实现交给能反复验证它的东西；把规则与根据留在提供者手里。
>
> 人与机器的对话。<br>
> 跨时空的浪漫主义。

libliui 把这套方法推到运行时：景的愿望输入是人的愿望，Agent 在 World 和 Grant 内行动，工具调用和思考过程被记录、可审计，结果回到会话历史。许愿式编程不再只是“写代码时”的方法，也成为用户与一个真实应用交互的方式。

### 可验证的边界

libliui 不把“可验证”当作营销词。

可以验证的是：World / Canvas / Agency 的契约、ABI 快照、事件顺序、输入与 IME 仲裁、焦点、权限、渲染回归、平台行为、崩溃恢复、构建可复现性和性能门槛。它必须留下测试、golden、日志、截图、可复现命令或真实客户端结果。

不可验证的是：“这个界面美不美”“这个应用应该给用户什么意义”“某个产品应该长成什么样”。这些由应用和使用者决定。框架只负责让法可执行、边界可测、投影一致；它不冒充美学的裁判，也不把某一种解释写成不可更改的教条。

## 平台：硬基线，不是兼容性产品

与 `yinpanqimen-qt` 一样，libliui 是最新技术栈上的技术验证项目，不是面向大众的兼容性产品。平台基线不是“最低可运行环境”，而是开发、测试和验收本身所依赖的现实。

### Linux（唯一支持目标）

| 项 | 硬基线 |
|---|---|
| 系统 | Arch Linux rolling；其他发行版不提供支持或安装承诺 |
| 显示 | Wayland；不支持 X11、XWayland 或其它窗口系统 |
| 服务 | systemd 262+（`sd-event` / `sd-bus`）；不保留非 systemd 回退 |
| 渲染 | Vulkan 1.3+；不提供 OpenGL / D3D 回退 |
| 语言 | C++26 强制；Clang 23+；libstdc++ |
| CPU | x86-64-v3（AVX2 / FMA / BMI 等）；更老 CPU 不在支持范围 |
| 构建 | CMake + Ninja；当前唯一验收环境为本机 Arch rolling |

这不是“以后可以换掉的后端”。Wayland、systemd、Vulkan、C++26/libstdc++ 已经进入窗口、事件循环、输入/IME、渲染、ABI 和测试路径；拆掉它们，就不是同一个 libliui 了。

`docs/PLATFORMS.md` 里有完整协议、链接模型和模块约束。

### Windows（评估，不承诺）

Windows 当前不在实现和验证范围内，也不做兼容性声明。未来可能探索把 Canvas/UI 的某些层移植到一个 Windows 后端，但：

- 目前没有时间表，没有二进制，没有兼容性承诺；
- 依赖 systemd、UNIX 能力、Agency host、部分 Wayland / 输入 / IME 行为的特性可能缺失或降级；
- 即便未来开始移植，也更可能是**部分功能、残缺迁移**，不会是 Linux 的等价支持。

### macOS（无限期延后）

macOS 不进入当前范围，无限期延后，也不设时间表。

当前 libliui 以 libstdc++ / GNU C++26 工具链和 Linux ABI 为硬基线；macOS 默认生态是 libc++，libstdc++ 在 macOS 上并不是自然、低成本的选择，这不是换一个 CMake 后端就能解决的事。再加上 Cocoa、MoltenVK、输入法、D-Bus/systemd 等系统集成差异，macOS 目前没有可承诺的路线。

部分 UI/Canvas 代码将来可能对其他平台有价值，但这不构成跨平台支持承诺。libliui 的系统级基础，仍然只在 Linux 硬基线上成立。

## 当前状态

libliui 的 Canvas 当前处于功能推进阶段（A-33）：继续补齐绘图功能、性能与扩展能力；公开 UI 行为层与巽为风交互/投影也已进入可用阶段。公共 ABI/API 处于实验阶段：采用 ABI 方法论而非冻结承诺；主线的完整应用参考 `yinpanqimen` 已在使用当前公共接口（需与主库同步构建），接口仍可调整，但快照、验证、索引和差异检查必须同步。架构以 World、Canvas Core、Agency Core 和 World 投影模块为中心。

- 公共机制层是 `libliui_core` 与 `libliui_ui`；World 由独立语义内核 `libliui_agency` 提供。公开 UI 提供 button/toggle/slider/select/tabs/segmented 的行为归约、measured flow/grid 回调、滚动状态机与控件无障碍节点生成，以及主题、字体、DocumentFlow、Markdown 等。
- `libliui/xun.hpp` 是 header-only 的巽为风求解器（Scene → Plan）：JSON 投影、C ABI 会话、交互绑定、World/AT-SPI 投影、why/where、原子 patch 与布局缓存均已提供；C++ 值引擎仍不依赖窗口/GPU/World，交互值由宿主持有。
- `libliui_agency_host` 是可选的组合根，拥有 World、可选 server 与 AT-SPI，并提供单一的 UI 线程 tick；Notepad、UI preview、Qimen、Canvas acceptance 与 `yinpanqimen` 均已使用。
- `libliui_unix` 是可选的系统能力模块，提供原生 UNIX 环境探测、工具能力清单、shell/PTY 作业与流式输出、原生文件/目录句柄；它不进入 `libliui_core` / `libliui_ui`。
- `libliui-unixd` 是可选本地 UDS 能力服务，使用 `SO_PEERCRED` 认证，支持环境、shell 与流式输出、按连接隔离的文件/目录句柄、`process.list`/`inspect`/`tree` 与 `journal.query`；景可用 `--unix-socket` 切换到服务端能力，远程通过 SSH/PAM 转发同一个 socket。它不承担 Agent/UI 语义。
- UI 与 Canvas 通过 `libliui_ui_agency`、`libliui_canvas_agency` 投影到 World；AT-SPI 通过 `libliui_agency_atspi` 连接同一个 World。
- Agent、AT-SPI、Canvas 与 UI 共享节点身份、语义、动作、时间与授权；Notepad、奇门、UI preview 和 Canvas acceptance 是仓库内公开机制与投影的参考应用，外部 `yinpanqimen` 是完整应用参考。
- 公共接口遵循实验性的 ABI-POLICY；实验期允许必要的不兼容调整，但必须同步更新 ABI 快照、契约、示例、测试和文档。ABI 符号/头快照、ASan/UBSan、CI 默认预设矩阵（`calendar`/`calendar-static` 需外部 tyme，默认不纳入）和安装 smoke 继续保留为测试门禁。

景已经是可以真实运行的应用段：它提供多行愿望输入、聊天与控制流分栏、目标条带与自动续轮、`ask_user_question` 选择对话框、秒级事件时间、会话/控制流选区复制、平滑滚轮与中键拖动、会话搜索与按频道定位、消息级分支树（分支比较与合并）、支持跟随系统亮暗与浅色/深色切换的原生三栏组件化界面（`ui::List`/`SearchField` 会话栏、`ui::Menu` 菜单与 `Dialog` 确认框、卡片式思考折叠与工具过程、自适应多行 Composer 与 `menu_button`、可拖拽调宽分栏与右栏一键折叠、Toast/Tooltip 反馈）、会话恢复、模型对话（DeepSeek / Kimi，含前缀缓存与 Kimi Batch）、流式推理与工具过程、会话内吸底卡片式工具审批、过程保存、原生文件/进程/shell 工具、定时器（持久化；一次性/周期、暂停/恢复/改写）、异步 jobs 与作业面板、记忆与待办面板、操作账本（只读命令重放）、冷归档、SQLite 会话存储与 `web_search`、原生图片附件输入（PNG/JPEG/WebP artifact；provider adapter 需设置 `JING_MODEL_IMAGE=1`，真实第三方视觉模型未验证）；外部 Agent 可以通过 `--agency` 观察和控制，也可以通过 `--mode rpc` 连接无窗口的 JSONL 会话接口。项目定义、首版边界和运行方式见 [docs/JING.md](docs/JING.md)。

![景的组件化三栏界面](docs/images/jing-ui-three-pane.png)

现有实现清单、完整构建/测试命令、可选模块和示例入口统一见 **[Implementation Status](docs/IMPLEMENTATION-STATUS.md)**；景的调研证据见 **[景调研](docs/history/JING-RESEARCH.md)**。技术文档索引见 **[docs/README.md](docs/README.md)**。

当前剩余事项见 **[IMPROVEMENTS](docs/IMPROVEMENTS.md)**：2026-12-24 起的当前优先项 IMP-50..54 与 Review 待办 IMP-55..63 均已闭合；当前保留的暂缓项为 IMP-30/31/45/49，2026-12-22 创建的原始工单及其已完成记录归档在 **[历史归档](docs/history/IMPROVEMENTS-2026-12-22.md)**。

## 构建当前代码

平台基线见上节；当前验收环境是 Arch Linux rolling、Clang 23+、C++26、libstdc++、x86-64-v3、Wayland、systemd 262+ 与 Vulkan 1.3。Agency Core 构建另外需要 `nlohmann-json` 头文件包，景的会话存储需要 SQLite3（含 FTS5 trigram）。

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

模型可使用景内“设置”里的 DeepSeek 账号登录，或通过 `JING_API_KEY`（`DEEPSEEK_API_KEY`）提供 API key；Kimi 可在设置面板填写 API key 或使用 `KIMI_API_KEY`，支持模型切换、前缀缓存与离线 Batch API。当前会话的模型与思考强度在发送按钮左侧选择。原生图片输入支持 `image_path` / `image_artifact_id`（PNG/JPEG/WebP）；当前 OpenAI-compatible `image_url` adapter 需设置 `JING_MODEL_IMAGE=1` 才启用，真实第三方视觉模型未在本轮验证。完整配置、工具审批、Agent 的实时 poll/stop 控制流、原生文件/目录句柄、会话检索和联网搜索说明见 [docs/JING.md](docs/JING.md)。Agent 可以创建、更新、回滚并试运行自己的 `manifest + bash` 工具；会话日志使用 SQLite WAL/FTS5，大内容通过 artifact 存储；Agent 和外部 Agent 可检索、比较、合并会话分支并回读历史。

更多可选模块、静态构建、ASan、Wayland 集成和离屏图形回归见 [Implementation Status](docs/IMPLEMENTATION-STATUS.md) 与 [Testing](docs/TESTING.md)。

## 阅读路径

| 你想了解 | 先读 |
|---|---|
| 为什么做 libliui，“离为火”与工程公理 | [Principles](docs/PRINCIPLES.md) |
| 当前分层、模块依赖与运行时 | [Architecture](docs/ARCHITECTURE.md) |
| 应用如何拆分领域库、框架库与 GUI（领域/框架/应用分层） | [App Layering](docs/APP-LAYERING.md) |
| 模块清单与可选模块 | [Modules](docs/MODULES.md) |
| Agent 与无障碍如何共用一个原生世界 | [Agency Protocol](docs/AGENCY-PROTOCOL.md) |
| 绘图能力如何做到完备、如何扩展 | [Canvas Contract](docs/CANVAS-CONTRACT.md) |
| Canvas 下一批功能、ImGui/Canvas-2D 对照与优先级 | [Canvas Roadmap](docs/CANVAS-ROADMAP.md) |
| 现有代码到底实现到了哪里 | [Implementation Status](docs/IMPLEMENTATION-STATUS.md) |
| 当前剩余改善项与已归档工单 | [IMPROVEMENTS](docs/IMPROVEMENTS.md)、[历史归档](docs/history/IMPROVEMENTS-2026-12-22.md) |
| 景的定义、数据、工具与运行方式 | [JING](docs/JING.md) |
| 景的用户知情、法律与安全边界 | [JING §6](docs/JING.md) |
| 景的调研、对比与取舍 | [JING-RESEARCH](docs/history/JING-RESEARCH.md) |
| 平台、ABI、API 风格 | [Platforms](docs/PLATFORMS.md)、[ABI Policy](docs/ABI-POLICY.md)、[API Style](docs/API-STYLE.md) |
| 字体族公开入口与使用顺序 | [Fonts](docs/FONTS.md) |
| 自定义主题 token 与主题文件 | [Theme File](docs/THEME-FILE.md) |
| UI 控件节点 / UiRegistry | [xun style](docs/XUN-WEI-FENG-STYLE.md) |
| 测试、性能与 CI | [Testing](docs/TESTING.md)、[Performance](docs/PERFORMANCE.md)、[CI](docs/CI.md) |
| 参与开发、需求原则 | [Development](docs/DEVELOPMENT.md) |
| 来源、版权与 Lyren 关系 | [Provenance](docs/PROVENANCE.md) |
| LLM 词表、recipe 与 LAP 本地客户端 | [llms.txt](llms.txt)、[LLM-NATIVE](docs/LLM-NATIVE.md)、[scripts/lap](scripts/lap) |
| 早期路线图、设计调研与逐轮记录 | [History](docs/history/README.md) |

## 明确不做

- 不引入 Qt、GTK、SDL、GLFW、GLib、ImGui 等外部 UI/窗口框架；
- 不把现代 GUI 界面的视觉规范写进框架核心；
- 不支持 X11，不提供 OpenGL / 旧事件循环 / 旧 CPU 回退；
- 不把它做成跨平台兼容性产品，不把 Windows / macOS 的兼容性当作默认承诺；
- 不把系统级能力抽象成可随意替换的“跨平台后端”；
- 不把播放器或某个应用的专属界面写进 GUI 核心；
- 不把 libliui 做成某一个大模型的封闭前端。协议必须对任何有行动能力的心智开放。

## 语言

本项目的正式文档以中文为唯一正式语言，不维护英文译本。

这不是因为不能翻译，而是因为这些词不是可以轻易替换的标签：离、坎、法、形、景、门、附丽、虚实、显隐、托举、许可。翻成英文词不难，难的是把词与词之间的方向、层次和关系一起翻过去；完整的翻译容易留下一个英文外壳，却丢掉汉语里的那层思维。

Agent 可以直接阅读中文原文；愿意走近的读者，也可以把读懂这些词当作理解这个项目的入口。代码、接口名、路径、协议字段和英文日志保持原文；解释和判断用中文展开。

## 来源与许可

libliui 不是 Lyren 的官方分支，也不代表 Lyren 原作者背书。架构来源、继承内容、许可证与固定提交见 [Provenance](docs/PROVENANCE.md) 和 [NOTICE.md](NOTICE.md)。本项目使用 MIT 许可证，见 [LICENSE](LICENSE)。

`yinpanqimen-qt` 是 libliui 之前的思想与工程探索，不是 libliui 的代码上游；它留下的问题、方法和硬基线在本页开头被吸收。libliui 的代码来源与第三方许可仍以 [Provenance](docs/PROVENANCE.md) 和仓库中的 `licenses/` 为准。

---

**立场声明：关于 AI 使用与 Anthropic**

本项目欢迎开放地学习、使用、修改与分发，也欢迎作为开放研究与训练材料；现有 MIT 许可证不变。

本项目维护者（wrz1911 / 地天泰）反对 Anthropic 近期成批收购并销毁实体书用于 AI 训练、同时限制外部用户开展 LLM 预训练研究却对自身内部模型豁免的做法，也不欢迎 Anthropic 及其关联方使用本项目内容进行训练、评估、蒸馏或类似用途。相关社区讨论与许可证见 [MITNC（MIT + NO CLAUDE）](https://github.com/the-shop/mitnc)。

> 本段仅为维护者的立场声明，不是许可证的附加条件，也不改变 MIT 许可证授予任何人的权利。
