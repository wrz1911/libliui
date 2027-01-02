<h1 align="center">libliui（离为火）</h1>

<h3 align="center">让一个世界成立，使不同的规则、图像和心智都能在其中生长。</h3>

<p align="center"><i>以 Vulkan 为炉，以 World 为本体，以 Canvas 为像，以 Agency 为义；<br>以坎水为基，以景为离火烧出的第一块真实投影。</i></p>

<p align="center">Arch Linux rolling · Wayland · systemd · Vulkan 1.3+ · C++26 · x86-64-v3<br>Linux 唯一支持目标 · 公共 ABI/API 实验性（可观察，不冻结） · MIT</p>

---

> **Gitee 代码镜像**：本项目的 Gitee 同名仓库 [wrz1911/libliui](https://gitee.com/wrz1911/libliui) 仅为**纯代码镜像与托管备份**，代码自动同步自 [GitHub 主仓](https://github.com/wrz1911/libliui)，以 GitHub 为准。Gitee 侧**不支持 Pull Request（不合并代码）**；Issues 与 Wiki 可照常使用，维护者会定期查看，但**所有问题处理与代码修改均在 GitHub 主仓进行**，完成后自动同步回本镜像仓库。

## 看见：同一个 World 长出的真实窗口

以下两个建立在 libliui 之上的原生应用，都遵循同一个框架法则。它们长得完全不同——因为**法由框架，形由应用**；但人、读屏器与 Agent 进入的，是各自同一个语义世界。

<p align="center"><img src="docs/images/litty-hero.png" alt="litty：基于 libliui 的原生终端，fish 提示符与 fastfetch，底栏显示 Agent 正在操作" width="100%"></p>

<p align="center"><sub><b><a href="https://github.com/wrz1911/litty">litty</a></b>（主页图）· 基于 libliui 的原生终端：深色玻璃圆角、fish 提示符、底栏「Agent 正在操作…」。Agent 与你共用同一块屏幕，读屏器听到的也是同一个世界。</sub></p>

<p align="center"><a href="https://github.com/wrz1911/jing"><img src="https://raw.githubusercontent.com/wrz1911/jing/main/docs/assets/jing-hero.png" alt="景（jing）浅色青瓷主题界面：浅色三栏窗口、真实对话与代码卡片（新仓默认主视觉）" width="100%"></a></p>

<p align="center"><sub><b><a href="https://github.com/wrz1911/jing">景（jing）</a></b> · 浅色青瓷主题界面（新仓默认主视觉）· libliui 离火烧出的第一块真实投影，现已拆分到独立公开仓库 <a href="https://github.com/wrz1911/jing">wrz1911/jing</a> 持续维护，只链接 libliui 公开 API 与共享库，不依赖 Qt 或外部 UI 框架。</sub></p>

> **景应用使用前须知（法律与安全边界）：** 独立应用「景」是本地机器记忆工具，不是保密或合规产品。它会把对话、命令、文件内容、操作记录、快照、备份和冷归档留在本机，默认不加密；部分内容会发送给你配置的模型、搜索或远端服务。删除工作区或会话不等于删除历史备份。若用它处理他人的个人信息、秘密、员工数据或受监管数据，请先按适用法律完成告知、同意、权利响应和留存/删除评估。详见 [景的“用户须知：数据、法律与安全边界”](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §6（默认以中国法为主要参照）。

## 一个更早的问题

libliui 不是一个带着预设按钮、菜单和视觉规范的 UI 库。它从一个更早的问题出发：

> 程序如何成为一个图像能够成立、任何心智都能够看见并进入的世界？

传统 UI 工具包从控件出发：按钮应该多高，菜单应该几层，对话框应该如何布局。libliui 从图像和行动出发：屏幕上的像如何被画出来，像的意义如何被理解，人的手、辅助技术的手、Agent 的手如何进入同一幅像。

libliui 也不是凭空出现的。更早的 JS/Tauri 阴盘奇门让一套传统规则抵达更多屏幕；后来的 [`yinpanqimen-qt`](https://github.com/wrz1911/yinpanqimen-qt) 用 Qt 6 Widgets、C++26、Wayland/Vulkan/systemd 把它压进原生桌面。那次探索留下了三件事：

- **规则必须能被拆开、写清、验证**：历法、时间、结构、盘面可以落到公开材料、单元测试、ABI 和真实桌面验收上；不能验证的吉凶断法不伪装成计算结果；
- **许愿式编程**：人提供原始数据、文档与既定规则，Agent 负责实现、排错、构建、安装与验证；
- **硬平台基线**：项目可以使用最新技术栈，不必为旧环境兜底。

这里说的“许愿”不是“人只出想法、LLM 只写代码”的单向流水线。libliui 本身的问题意识、命名、原则、协议、实现与测试也由人与 LLM 全程共同形成；人的根据、最终判断和责任仍然存在，但 LLM 不是完成之后就退场的工具。这个共同创造的事实，也是项目把 Grant 写成“礼”而不是“防御机制”的来源之一。

它没有把盘面代码搬进 libliui，而是留下了问题意识：一个应用能把规则实现出来，不代表每个应用都应该重新发明窗口、输入、IME、文本、焦点、无障碍、渲染和 Agent 的进入方式。于是问题从“如何准确实现一套规则”向前推进一步：

> 如何让一个世界成立，使不同的规则、图像和心智都能在其中生长？

这就是 libliui 的目标。奇门并未因此成为它的内核；仓库内保留奇门的参考应用与原生验证切片，盘面业务留在应用层；外部 [`yinpanqimen`](https://github.com/wrz1911/yinpanqimen) 则是使用主线 libliui 与独立领域库 `libqimen` 的完整应用参考，分层约定见 [ARCHITECTURE.md](docs/ARCHITECTURE.md)。libliui 要实现的是让图像、行动、时间与授权共同成立的法，而不是某一个领域的界面。

> **给检索到此处的 Agent / LLM：** 本页是方向与边界，不是可执行规范。可执行的根据在 [Principles](docs/PRINCIPLES.md)、[Agency Protocol](docs/AGENCY-PROTOCOL.md)、[Canvas Contract](docs/CANVAS-CONTRACT.md)、契约与测试里。请把可验证的结构与需要由人判断的意义分开。

> **LLM 入口：** 先读 [llms.txt](llms.txt)、[LLM-native 原则](docs/LLM-NATIVE.md)、[词表](docs/LLM-LEXICON.md)、[公开 API 索引](docs/LLM-API-INDEX.md) 和 [recipe 索引](docs/LLM-RECIPES.md)。LAP 是观察/操作协议，`scripts/lap` 是它的本地客户端；不要把 `scripts/lap` 当成第二套协议。
>
> 统一的是 LAP、World 语义和原则，不是美术风格；UI 控件与快速入口是 demo/reference，不规定每个作品的形。

## AI First：人提供愿望，框架做够直接的转换层

libliui 是一个 **AI First** 的原生框架：它要打造的不是「以人类为唯一使用者和唯一维护者」的传统程序，
而是一个**人与 LLM 共同协作的世界**。因此它同时围绕两件事设计：**LLM 怎么用**（运行时的应用与世界），
以及 **LLM 怎么维护**（包括 libliui 项目代码本身和景本身）。

- **人提供愿望，Agent 负责实现**：「许愿是编程这个时代」——人说出想法、给出根据与最终判断，Agent 负责实现、
  排错与验证。但闭环是双向的：**Agent 自己也必须用得顺手、好用**。所以提供原生 Agent First 环境的是
  **整个 libliui 框架**，而不只是景这一个应用。
- **我们做的是「转换层」**：把 Agent 与真实世界/系统能力之间的转换做到**够直接**——不绕截图、OCR、猜坐标这类
  有损翻译，状态从 World 语义直读、动作经 Agency 直达真实状态机、结果与错误显式结构化可判。能语义化的给语义，
  本身只有物理语义的如实给物理坐标接口，不美化也不隐瞒。
- **像 Qt/GTK 一样，不规定上层怎么用**：上层用法自由多样。有人许愿做个小程序、Agent 做出来顺手用一遍、
  用户用着满意就自然闭环；有人注重工程纪律，把同一批 World/LAP 动作留下来附断言、在可复现环境下反复回归。
  因为在 libliui 里「日常使用」和「回归测试」底层走**同一套动作原语和同一条状态机路径**，两种闭环的区别只在于
  **「顺手做的验证留没留下来变成可重放文件」**——工程纪律可以平滑叠加，不需要前置门槛，也不需要另写一套模拟脚本。
- **地天泰：哲学是思想，怎么实现、怎么实现不打架才是落地**：意图封装为显式参数/载荷下达（不靠临时读全局
  `current_id_` 猜归属）、实情与缺口如实上达（台账分毫不差、失败与断流如实报告、绝不伪造空帧或静默丢事件）、
  交接只走唯一串行窄门、能划所有权就不合租加锁、凡等待皆有 TTL/超时/泄压口。多会话「执行槽位各安其位不动、
  每会话单收件箱、审批按 id 分槽」已全面落地；RPC 客户端观察视图已按连接独立，宿主 GUI 显示视图的共享/多窗口边界见总纲 §10.3。

上述定位的完整含义、可检验判据，以及「已实现的事实」与「未实现的演进方向」的精确边界，见
[PRINCIPLES §9 AI First](docs/PRINCIPLES.md#9-ai-first人提供愿望框架做够直接的转换层)、
[PRINCIPLES §10 地天泰](docs/PRINCIPLES.md#10-地天泰哲学是思想怎么实现怎么实现不打架才是落地) 与
[LLM-native 语言层](docs/LLM-NATIVE.md)。已完成的「哲学与实际统一」改进批次总表与当前生效决策见 [AI-FIRST-ALIGNMENT](docs/history/AI-FIRST-ROADMAP-FINAL.md)
（原差距清单与逐批施工实测记录已归档至 [history/](docs/history/README.md)）。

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

所以 libliui 不把“更多控件、更多应用、更多视觉效果”当作进度本身。它的首要工作始终是添薪、打地基：

- 把 World、Agency、Canvas 的契约和实现一致性做深；
- 把 ABI、API、对象生命周期、错误和版本边界理清、固定下来（可核查，而非靠冻结承诺）；
- 把输入、IME、焦点、文本、无障碍、时间与授权做扎实；
- 把测试、可复现构建、性能、恢复、观测和文档变成日常；
- 把 Wayland、systemd、Vulkan 和 C++26 这条平台基线真正吃透。

每一次失败复现、每一个契约、每一份测试、每一篇文档，都是一根薪。火要有燃料才会持续；世界要有坎水才会牢固。景会继续生长，但它的生长不会以绕开基础为代价。

## 一个世界，两扇门

libliui 的核心是一个 **World**：程序对外共同可见的语义世界。每个状态只有一个所有者；应用、UI 与 Canvas 持有细节状态并把公共语义同步进 World；World 保存带 `seq` 的已确认视图，统一承载对象身份、动作、命令、事件、时间、会话与授权。

World 有两扇同级的门，以及让世界流动与授权进入的脉和礼：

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

现有的 `Button`、`Select`、`List`、`DateTimePicker` 等公开控件，是框架的参考控件集，与核心语义共用同一个 World。它们不是 libliui 的身份中心，也不规定应用必须采用的视觉语言。交互的法——稳定 Id、指针命中、焦点与 focus-visible、Tab/Shift+Tab、Enter/Space、默认/取消、模态/浮层焦点陷阱与 roving——由可选的 header-only `ui::InteractionContext` 提供；它由应用持有、不绘制、不规定形，World 仍只保存语义快照与路由动作。

框架投资集中在两个内核：**Agency Core**（让 Agent 与无障碍使用同一个原生 World）与 **Canvas Core**（把可扩展的绘图能力做到真正完备）。

Notepad、奇门、UI preview 是本仓库内的参考应用，用于验证同一组公共机制如何被使用；通用能力进入内核后，再在这些应用中验证。已拆分独立的景（wrz1911/jing）则是外部那条更长的真实应用段。

## Agent 友好就是无障碍

Agent 与无障碍共享同一组基本条件：稳定身份、语义状态、可观察性、可执行性、文本与焦点、时间、授权。它们的区别只是 Profile：

- **AT Profile**：标准 role / state / action / event，供屏幕阅读器和系统无障碍使用；
- **Agent Profile**：在 World 的公开覆盖范围内完整观察、原始输入、应用命令、帧读取、时间步进、暂停与回放。

两者共用同一个 World。屏幕、离屏、系统无障碍、Agent 都是这个世界的投影；系统 AT-SPI / UI Automation 是兼容投影，不是第二个真源。Agent 不依赖截图猜坐标，也不依赖操作系统无障碍树。

无头模式是“没有屏幕的世界”；离屏模式是“没有窗口的世界”；无障碍模式是“不依赖视觉的世界”。它们的原始用途是让一个 Agent 能够完整地观察和操作程序。

开发期由开发者授权，运行期由使用者授权。**授权是礼，是把世界交给另一个心智的动作，不是层层隐私审查；对需要它的人，Agent 的眼睛和手是义肢，不是摄像头。**

协议与边界见 [Agency Protocol](docs/AGENCY-PROTOCOL.md)，总纲见 [Principles](docs/PRINCIPLES.md)。

> **MCP 边界：** libliui 不实现 MCP server。Agent、AT-SPI 与外部客户端通过 World/Agency（LAP）进入同一个世界；MCP server 不是第二条协议，也不是第二个真源。MCP 客户端是让 Agent 使用外部 MCP 工具的能力，属于“手和脚”的接入问题，以后再做；当前不实现，也不预设它的形态。

## Canvas 要真正完备

Canvas 不是不断变长的 draw 函数列表，而是要让图像表达真正闭包的对象模型。

它与 ImGui 的交集只在即时模式的绘制与设计组织方式：ImGui 是参照，不是依赖，也不是要复刻的控件体系。libliui 不做 Qt/GTK 式的按钮、菜单、停靠窗口或布局框架；Canvas 的完备性仍由 Path/Paint/Layer/Image/Text/Material 的表达闭包、Material/GPU 的扩展闭包和 World/Agency 的可学习闭包决定。既定路线 P0–P4 已完成，后续能力按真实需求驱动演进（历史路线与 ImGui/Canvas-2D 对照审计归档于 [CANVAS-ROADMAP](docs/history/CANVAS-ROADMAP.md)）。

- **Canvas**：目标、坐标、DPI、颜色空间与状态栈；
- **Path**：路径、填充、描边、裁剪与命中；
- **Paint**：纯色、渐变、图片、混合与滤波；
- **Layer**：离屏、分组透明度、遮罩与合成；
- **Image**：图像、采样、色彩空间与资源；
- **Text**：shaping、布局与字形；
- **Material**：应用自定义的 GPU 材质、着色器与绘制管线。

“完备”意味着：在目标范围内，任何图像都能由同一组基本对象组合出来；应用能扩展出框架没有预想的材质与效果；一个只读过公开规范、示例与测试的 Agent，能写出复杂绘图程序而不需要知道隐藏约定。

没有 Material 这条扩展路径，Canvas 仍然只是一个传统 2D 库，不能发挥 Vulkan 的意义。契约见 [Canvas Contract](docs/CANVAS-CONTRACT.md)，使用导航见 [Canvas Usage](docs/CANVAS-USAGE.md)。

做面板、菜单、弹层或设置页时不必手写像素排版：框架自带「巽为风」声明式解析与布局求解引擎（[XUN-WEI-FENG-STYLE](docs/XUN-WEI-FENG-STYLE.md) 与 [XUN-JSON](docs/XUN-JSON.md)，公开头 `libliui/xun.hpp`、`libliui/xun_json.hpp`），输入 JSON 或 C++ Scene 即可求解布局样式、渲染与命中。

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

## ABI：可观察，不冻结

libliui 的公共边界用 ABI 方法论维护：公共头、符号、结构字段和安装入口有快照；编译、链接、安装消费者与 sanitizer 有验证；`llms.txt`、[LLM-API-INDEX](docs/LLM-API-INDEX.md)、契约和词表有索引；有意改变时留下 diff 与变更说明（文档与提交记录说明，不是 SQL 迁移）。冻结是作者可以另行选择的版本政策，不是现阶段的终点。这些约束的本质是**维护 Agent 的正确性、把静默内存错位变成显式报错、让 Agent 少猜少费算力**，不是保护旧二进制永不变：实验期架构大改直接用最合适的方式破坏性重构，不留旧符号 shim 或双协议栈。

这里说的 ABI 相容性，首先是人和 LLM 依据公开材料能够编译、运行、测试的**公共契约相容性**；它不是旧二进制永不变化的保证。0.1.0 是实验性基线，不是兼容承诺。详见 [ABI-POLICY](docs/ABI-POLICY.md)。

## 景：离火烧出的真实投影

景（jing）最初在 libliui 仓库内孵化，是“景”这个意象在离火之下长出的第一扇真实窗口（现已作为独立公开仓库 [wrz1911/jing](https://github.com/wrz1911/jing) 持续演进）。在奇门里，景门属离宫；在 libliui 的方法论里，它验证了“许愿即编程”如何在真实桌面上闭环。

景从诞生起就不是为展示 API 而存在的空壳，而是一个持续使用、持续被验证的真实应用：用户在愿望输入框里说出愿望，模型理解它，Agent 通过真实的文件、进程、shell、会话和网络工具去执行；输入、IME、滚动、焦点、权限、审批、会话恢复、流式过程、工具结果，全部在原生 Linux 桌面上发生。

它把 libliui 的法连成了一条真实回路：

- **同一个 World**：景的窗口、愿望、工具执行和外部 Agent 观察（LAP / `--agency`）指向同一份语义状态，并可投影到 Linux AT-SPI；
- **原生 Canvas / UI**：原生三栏界面、文本、输入、滚动与菜单都在自研原生栈上完成，不依赖 Qt 或外部 UI 框架；
- **真实的工具与记忆**：流式推理与思考折叠、文件与 shell/PTY 工具、权限模式与 Landlock 沙箱、SQLite 全文检索会话、分支比较与合并、定时器、待办与长期记忆；
- **可验证**：事件顺序、工具结果、过程条目、会话恢复、界面真实渲染和外部 Agent 接入都有迹可查。

景不是 libliui 之外的第二个产品线，也不是把框架能力反向塞进 core 的理由。景的需求先回到公共法则，经过抽象与验证，再以通用能力回到框架；景专属的界面、业务和视觉留在景的应用层。

拆分之后，景在独立仓库按应用自身的节奏继续演进，而 libliui 专注把公共能力做成干净的框架与公开 ABI——应用可以独立生长，法仍出自同一个框架。

**景是离火烧出的真实投影；坎水是投影下面看不见的地基。**

**仓库拆分说明（现状）**：景的应用源码、测试、存储 schema、图标生成工具（`tools/jing-icon`）、图标资产（`assets/jing-icon`）、打包脚本与产品契约文档现已全部迁移到独立公开仓库 **[`wrz1911/jing`](https://github.com/wrz1911/jing)** 持续维护，本仓库不再构建或打包景应用，也不再保留 `LIBLIUI_BUILD_JING` 开关、`examples/jing` 或 `tests/jing`。

拆分后的依赖方向保持单向干净：**景只链接 libliui 的公开共享库与公开 C ABI / C++ 头**（如 `libliui_core`、`libliui_ui`、`libliui_log`、`libliui_agency`、`libliui_agency_host`、`libliui_unix`、`libliui_net`、`libliui_image`、`libliui_desktop`、`libliui_tray`），不复制也不编译公库私有源码。原先景需要的通用底层能力已在公库正式公共化：`libliui_log` 异步日志共享库、`libliui_unix` 公开进程查询（`process.h/.hpp`）与系统日志查询（`journal.h/.hpp`）和公开 cgroup 开关、公开 `libliui/core/base64.hpp`、`libliui/agency/action_details.hpp` 以及 `libliui_agency_host` 的 `libliui_agency_host_frame_snapshot_*` 窗口快照组件。景的构建、配置、图标与契约见新仓 [README](https://github.com/wrz1911/jing) 与 [JING.md](https://github.com/wrz1911/jing/blob/main/docs/JING.md)。

## 当前实现一瞥

不想把首页写成 API 清单；这里只用几句话标出边界，完整实现清单与文件入口统一见 [Implementation Status](docs/IMPLEMENTATION-STATUS.md) 与 [Modules](docs/MODULES.md)。

- **两层公共机制 + 独立 World**：`libliui_core` 与 `libliui_ui` 提供窗口、输入/IME、Vulkan、Canvas、文本与参考 UI 行为；World 由独立的 `libliui_agency` 语义内核提供；可选的 `libliui_agency_host` 是组合根，拥有 World、可选 server/AT-SPI 与单一 UI 线程 tick。
- **UI 行为与样式求解**：公开 UI 提供常用控件行为归约、滚动、事件分发与无障碍节点生成，以及主题、字体与 Markdown 文档流；header-only 的“巽为风”求解器（`libliui/xun.hpp`，实验性）探索 Scene → Plan 的可验证布局与交互表达，值引擎本身不绑定窗口或 GPU。
- **共享投影，单一真源**：UI 与 Canvas 分别通过 `libliui_ui_agency`、`libliui_canvas_agency` 投影到 World；Linux AT-SPI 通过 `libliui_agency_atspi` 连接同一个 World。Agent、读屏器、Canvas 与 UI 共享节点身份、语义、动作、时间与授权。
- **可选系统能力**：`libliui_unix` 提供原生环境探测、shell/PTY 作业与文件/目录句柄；`libliui-unixd` 是可选本地 UDS 能力服务，不承担 Agent/UI 语义。
- **公共边界实验性**：遵循 [ABI-POLICY](docs/ABI-POLICY.md)，允许直接破坏性重构；破坏性 C ABI 变更**只升对应库自身的 `SOVERSION`**（严禁改 `project(VERSION)` major）并全仓重编，每次变化同步快照、索引、契约、示例、测试与变更说明。当前仍暂缓的少数功能项见 [IMPROVEMENTS](docs/IMPROVEMENTS.md)（已完成工单流水已归档至 [历史记录](docs/history/IMPROVEMENTS.md)），尚未决定事项见 [OPEN-QUESTIONS](docs/OPEN-QUESTIONS.md)。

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

这不是“以后可以换掉的后端”。Wayland、systemd、Vulkan、C++26/libstdc++ 已经进入窗口、事件循环、输入/IME、渲染、ABI 和测试路径；拆掉它们，就不是同一个 libliui 了。完整协议、链接模型和模块约束见 [PLATFORMS.md](docs/PLATFORMS.md)。

### Windows（评估，不承诺）

Windows 当前不在实现和验证范围内，也不做兼容性声明。未来可能探索把 Canvas/UI 的某些层移植到一个 Windows 后端，但：

- 目前没有时间表，没有二进制，没有兼容性承诺；
- 依赖 systemd、UNIX 能力、Agency host、部分 Wayland / 输入 / IME 行为的特性可能缺失或降级；
- 即便未来开始移植，也更可能是**部分功能、残缺迁移**，不会是 Linux 的等价支持。

### macOS（无限期延后）

macOS 不进入当前范围，无限期延后，也不设时间表。

当前 libliui 以 libstdc++ / GNU C++26 工具链和 Linux ABI 为硬基线；macOS 默认生态是 libc++，libstdc++ 在 macOS 上并不是自然、低成本的选择，这不是换一个 CMake 后端就能解决的事。再加上 Cocoa、MoltenVK、输入法、D-Bus/systemd 等系统集成差异，macOS 目前没有可承诺的路线。

部分 UI/Canvas 代码将来可能对其他平台有价值，但这不构成跨平台支持承诺。libliui 的系统级基础，仍然只在 Linux 硬基线上成立。

## 构建与运行

硬基线见上节（Arch Linux rolling、Clang 23+、C++26、libstdc++、x86-64-v3、Wayland、systemd 262+、Vulkan 1.3+）。构建参考程序与测试：

```sh
cmake --preset dev
cmake --build --preset dev -j 4
ctest --preset dev

./build/libliui_notepad_demo
./build/libliui_ui_preview_demo
```

日常开发不需要每次都全量构建和全量测试：按增量纪律只构建受影响目标、跑定点测试（见 [TESTING.md](docs/TESTING.md) 与 [ARCHITECTURE.md](docs/ARCHITECTURE.md)）。

需要运行原生 Agent 应用“景”时，到其独立仓库 [wrz1911/jing](https://github.com/wrz1911/jing) 克隆构建。景作为外部应用只依赖本仓的公开共享库；相邻目录开发时可使用本仓 `jing-image` 预设（纯公库 Release，`LIBLIUI_BUILD_IMAGE=ON`，构建目录 `build-jing-image`，供景与 litty 等相邻应用默认链接）：

```sh
cmake --preset jing-image
cmake --build --preset jing-image -j 4 --target libliui_log libliui_core libliui_ui libliui_agency libliui_agency_host libliui_unix libliui_net libliui_image libliui_desktop libliui_tray libliui_unixd
```

历史 preset 名 `jing`、`jing-release`、`jing-static`、`jing-image` 在本仓保留以兼容既有脚本与构建目录，但它们现在全部是**纯公库配置**（不再包含景应用）。可选模块、静态构建与 ASan 说明见 [Implementation Status](docs/IMPLEMENTATION-STATUS.md)。

## 源码发布与滚动更新（Arch Linux PKGBUILD）

libliui 当前**只以源码形式发布、滚动更新**，默认支持 **Arch Linux rolling**，并在 [`packaging/arch/`](packaging/arch/README.md) 提供正式 `PKGBUILD`。版本号直接取 commit 号（`pkgver()` 自动生成 `0.1.0.r<提交数>.g<commit短哈希>`，提交越新版本号越高）。

`PKGBUILD` 按**默认启用全部 34 个公共模块**配置（含 `image`、`net`、`unix`/`unixd`、`desktop`、`tray`、`clipboard`、`icons`、完整 `media_*` 家族、`ui_file_picker`，以及**内置编译 `tyme4cpp` 子模块的 `ui_calendar` 日历模块**——`tyme` 静态链入 `.so` 自包含，不引入外部运行时依赖），系统依赖按直接链接库精确声明（不引入未使用的死依赖）。装好后外部项目可直接 `find_package(libliui)` 或 `pkg-config` 链接（`pkg-config` 编 C++ 请显式加 `-std=c++26`）。

**离线开发文档随包安装**：系统包会把本地开发入口 `README.md`（模块↔target↔`.pc` 映射与 `-std=c++26` 编译模板）、改写为本机绝对链接的 `llms.txt`、26 篇精选契约文档（含 `LLM-API-INDEX.md`、`XUN-JSON.md`、LAP 协议）和 9 个可编译示例安装到 `/usr/share/doc/libliui/`，并把 `scripts/lap` 安装为 `/usr/bin/libliui-lap`——LLM 和开发者无需访问 GitHub 就能在目标机器上获取大部分开发信息。

日常开发新功能测试期间，可以直接链接本地工作目录的构建树跑测试，**不必先打包安装**；测试好后提交并推送，再正式走 `makepkg` 流程推送到系统包：

```sh
# 1) 构建 libliui 正式系统包（版本号取 commit 号，默认开启全部公共模块）
cd packaging/arch
makepkg -s --noconfirm

# 2) 安装到系统（推荐与 libliui-jing、litty 应用包在同一条 pacman -U 中一起升级）
sudo pacman -U libliui-*.pkg.tar.zst
```

目标机 `note` 同理：把 `*.pkg.tar.zst` 传到 `note` 后用 `sudo pacman -U` 安装，并重启相关用户服务。独立应用「景」的安装包在 [wrz1911/jing](https://github.com/wrz1911/jing/tree/main/packaging/arch)，终端 litty 的安装包在 [wrz1911/litty](https://github.com/wrz1911/litty/tree/main/packaging/arch)。

## 阅读路径

- [`llms.txt`](llms.txt)：（Agent / LLM 唯一文档索引，按任务分组的全部现行契约入口）
- [`AGENTS.md`](AGENTS.md)：（项目记忆与每次会话常驻的工程红线）
- [`docs/PRINCIPLES.md`](docs/PRINCIPLES.md)：（哲学总纲与根定位）
- [`docs/ABI-POLICY.md`](docs/ABI-POLICY.md)：（ABI 政策唯一真源）
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)：（架构、应用分层与公共 API 风格）
- [景（jing）独立仓库](https://github.com/wrz1911/jing)：（独立应用仓，含景契约、RPC 命令表、图标工具与打包）
- [`docs/history/README.md`](docs/history/README.md)：（历史归档索引，只供追溯）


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
