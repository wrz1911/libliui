# 输入法接入地基：缺口与实现边界

> 状态：部分已落地。P0 layer-shell 窗口角色已实现，正式契约见 [`LAYER-SHELL.md`](LAYER-SHELL.md)；其余按本文推进，落地后迁入相应正式契约。
>
> 首个验证消费者：第三方输入法。其窗口由 libliui 承担，Fcitx5 继续承担输入核心、候选窗和输入法协议服务；Fcitx5 自身的 Qt 配置工具、Qt 前端与候选窗不在本文范围内。

## 0. 结论

输入法接入 libliui 需要补的**公共平台能力只有一项（现已实现）**：

- **layer-shell 窗口角色**：原状 libliui 只 bind 了 `zwlr_layer_shell_v1` 协议，没有公开的窗口创建入口；
  现已通过 `libliui_core_window_create_layer` / `Window::create_layer` 提供公共窗口角色，契约见 [`LAYER-SHELL.md`](LAYER-SHELL.md)。

其余输入法窗口所需的能力已经可以从现有公共接口组合，或者属于输入法应用自己的业务层：

- 窗口、事件循环、输入与 IME、文本编辑：core / ui 已有公共入口；
- 设置、列表、表单、菜单、对话框、滚动、文件选择、进度与图片：ui 已有原语；
- 图像与图标：`libliui_image`（PNG）与 `libliui_icons`（SVG）；
- 进程、socket 与事件通知：`libliui_unix` 与 `Application` 的 timer/fd watch；
- D-Bus、systemd 服务查询：走 systemd 库；不把输入法专用协议塞进 core/ui。

**输入法接入不等于把 Qt 的对象模型搬进 libliui。** 设计不引入 QObject、信号槽、QWidget 对象树、嵌套事件循环、QSS/QML/WebEngine 或 Qt 兼容层。窗口由 core 拥有，界面由 ui 的即时模式原语和调用方状态组成，业务规则由输入法应用自己拥有。

## 1. 已具备的能力

以下能力已经存在于 libliui 的公共接口，输入法迁移不需要为它们新增一套框架层 API：

| 输入法需要 | libliui 已有路径 |
|---|---|
| 窗口、显示器、缩放、事件循环 | `libliui_core` 的 Application / Window；Wayland、fractional scale、输出与帧调度见 [PLATFORMS.md](PLATFORMS.md) |
| 指针、键盘、触摸、焦点、文本输入 | `libliui_core_window_callbacks`；text-input-v3 的 preedit/commit/光标矩形见 [INPUT-STATE.md](INPUT-STATE.md) |
| 设置页的即时模式控件 | TextField、TextEdit、TextArea、Select、NumberInput、Slider、Checkbox、Radio、Tabs、List、Table、TreeView、Progress、ScrollArea、Menu、Dialog、Tooltip、Toast 等，见 `include/libliui/ui/` |
| 输入框、IME、文本编辑 | `ui::TextEdit`、文本输入状态与 `InteractionContext`；具体边界见 [PUBLIC-UI-CONTRACT.md](PUBLIC-UI-CONTRACT.md) |
| 文件与文件夹选择 | `ui::FilePicker`，支持打开文件、保存与选择文件夹 |
| 图像与图标 | `libliui_image` 解码/编码 PNG；`libliui_icons` 使用 nanosvg 栅格化 SVG |
| 字体、CJK、HiDPI、无障碍 | Fontconfig/CJK 回退、分数缩放、AT-SPI 投影已有实现，见 [FONTS.md](FONTS.md)、[PLATFORMS.md](PLATFORMS.md) |
| 事件循环、子进程、本地 socket | `libliui_unix` 与 `libliui_core_application` 的 timer/watch_fd；不引入 Qt 的事件循环模型 |
| 系统集成 | systemd-libs / sd-bus、sd-event；D-Bus 协议适配属于输入法应用或系统模块，不是 UI core 的职责 |

当前 GUI 资产只使用 PNG 与 SVG；传输窗口需要的二维码由输入法主机的业务服务返回 PNG 数据，**不需要 libliui 生成二维码**。`libliui_image` 的 PNG-only 边界已足以支撑当前迁移；JPEG/WebP/GIF 仍属于暂缓项，不作为这次地基的阻塞。

## 2. P0 缺口：layer-shell 窗口角色（已落地）

> 落地状态（2027-01-02）：`libliui_core` 已提供 `libliui_core_layer_window_desc`、`libliui_core_layer_window_desc_init`
> 和 `libliui_core_window_create_layer`（C++26 封装 `Window::LayerOptions` / `Window::create_layer`），
> 支持层角色、锚点、边距、独占区、键盘交互模式、namespace 与按显示器名称选择输出；测试 `core.layer_shell_wayland`
> 与 `core.c_abi` 通过。完整参数、尺寸配置、不支持操作与错误码以 [`LAYER-SHELL.md`](LAYER-SHELL.md) 为准，下面保留当初的需求分析。

### 2.1 现状

- [PLATFORMS.md](PLATFORMS.md) 把 `wlr-layer-shell` 列为可选扩展；
- `src/core/detail/wl/display.cpp` 已经 bind `zwlr_layer_shell_v1`；
- 但公共头只有 xdg-toplevel 与 xdg-popup 的窗口创建入口，没有 layer surface 的公开创建函数、描述结构或窗口角色；
- 现有协议绑定没有被任何可调用的窗口路径使用。

### 2.2 输入法需要的能力

输入法的 V 模式/浮动工具栏需要：

- layer：至少覆盖 `overlay`，并保留 background/bottom/top/overlay 的通用表达；
- anchors：top/bottom/left/right 的组合；
- margins：上/下/左/右逻辑像素边距；
- exclusive zone：输入法浮动层通常需要 `-1`；
- keyboard interactivity：none/exclusive/on-demand，供不同浮层层选择；
- namespace/scope：用于合成器识别窗口来源；
- 输出选择：窗口落在哪一个 `wl_output`；
- 状态与生命周期：layer configure/ack、尺寸与缩放变化、关闭与销毁；
- 输入与渲染：复用现有的 Window 回调、绘图目标与帧调度；不支持的能力必须明确返回 unsupported，而不是伪装成 xdg-toplevel。

### 2.3 设计边界

- 能力归 **core**，不归 ui；应用不拥有协议状态机。
- 公共 C ABI 使用版本化描述结构和现有窗口回调；C++26 封装提供 RAII，不新增 QObject 式生命周期。
- 窗口创建在协议缺失时返回明确的 `UNSUPPORTED`，不退回 X11、不伪造定位，也不偷偷把 layer 窗口当作普通 xdg 窗口。
- layer 窗口没有 xdg-toplevel 的标题栏、装饰、最小化/最大化/全屏语义；这些入口应明确不支持或为 no-op，并在契约中写清，不继承 xdg 窗口的行为猜测。
- 不需要在 libliui 中加入输入法专属字段；输入法业务（例如 V 模式、设置页的字段与账户状态）留在输入法应用里。
- 实现必须按 [ABI-POLICY.md](ABI-POLICY.md) 同步公共 C 头、C++26 封装、ABI 快照、索引、文档与测试。

## 3. 需要验证与迁移的能力

这些不是新的公共 API，但会影响能否让输入法脱离 Qt：

- **KWin + Fcitx5 的真实文本输入**：libliui 的 text-input-v3 已有基础实现，但设置窗口中的中文输入、preedit、光标矩形与焦点切换仍需在真实 KWin + Fcitx5 下验证；发现缺陷按 core/ui 的语义修复，不加入 Qt 式输入法适配层。
- **窗口与对话框的行为**：输入法的设置、配对、编辑常用语等操作需要模态/浮层状态机。使用 `ui::Dialog`、`Popup`、`Popover` 与调用方持有的焦点状态，不嵌套运行事件循环。
- **系统服务与 D-Bus**：Fcitx5 控制、systemd 服务状态等通过 sd-bus/systemd 接口完成；libliui 当前不提供通用 D-Bus 公共模块，本文不要求为单个消费者增加通用封装。
- **输入法辅助进程**：同步、账户、输入后端等进程去 Qt 后，使用 libliui 事件循环、`libliui_unix`、`libliui_image` 和现有系统库；不改造成 Qt 的进程/网络 API。
- **编译基线**：输入法适配层跟随 libliui 的 C++26 + Clang 23+ 基线，不再把 GCC 双构建作为接入前提。
- **输入法界面重新设计（简洁优先，不照搬原输入法界面）**：设置、传输与 V 模式等窗口在迁移时，不逐页复刻原 Qt 界面，也不翻译原 QWidget 对象树、嵌套弹窗或布局公式。按业务的用户目标重新组织信息层级与操作流程，使用 libliui 的即时模式原语与单一帧渲染路径设计更简洁、清晰、少步骤的界面。框架只提供法，视觉风格与取舍属于输入法应用层。

## 4. 实施顺序

1. ✅ 已在 `libliui_core` 实现公共 layer-shell 窗口角色并完成 Wayland 测试、ABI 快照与索引同步（见 [`LAYER-SHELL.md`](LAYER-SHELL.md)）。
2. 用输入法的 V 模式作为第一个真实消费者（工具栏本身按简洁交互重新设计），验证在 KWin 下的 overlay、无键盘交互与多输出/缩放行为。
3. 按业务目标重新设计并迁移设置与传输窗口（不复刻原 Qt 页面）；只在出现真实重复需求时，把新的通用能力抽象回 ui，不把输入法业务放进框架。
4. 迁移辅助进程并删除输入法自己的 Qt 依赖；删除 Fcitx5 配置工具中的 Qt 配置页插件。Fcitx5 自身的 Qt 依赖不在本项目处理范围。

## 5. 验收与 LAP 自动化

LAP 是 libliui 唯一的观察/操作协议，`scripts/lap` 只是本地客户端；不为输入法另建第二套自动化接口。

- 公开的 Notepad demo 作为基线：在独立虚拟 KWin 下以 `--agency` 启动，使用 `describe`、`observe.snapshot`、`input.inject`、`render.snapshot`、`capture` 验证窗口、焦点、输入与渲染；动作后等待新的帧，不把缓存快照当作实时结果。
- layer-shell 窗口实现应让应用把需要的窗口语义（例如窗口可见性、当前层/锚点配置）投影到自己的 World 节点，再由 LAP 观察和操作；core 不为测试捏造节点。
- 输入法迁移完成后，设置、传输与 V 模式窗口同样通过 `--agency` 暴露可观察的应用状态，并验证人工操作与 Agent 操作共用同一条动作路径；AT-SPI 继续从同一 World 投影。
- 视觉截图只作为必要补充。功能正确性优先由 LAP 语义观察、动作和结果断言验证；不采用截图坐标猜测作为主要测试方式。
- LAP 在隔离的虚拟显示与临时状态目录中进行，不操作正式用户桌面，也不写入真实账号凭据。

## 6. 可下沉到 libliui 的公共能力候选

只有能被多个应用复用的机制才考虑下沉；输入法自身的业务协议与策略留在输入法应用。

### 6.1 优先评估：后台剪贴板访问与 selection 持有

> 状态（2027-01-02）：已落地为可选模块 `libliui_clipboard`（`ext-data-control-v1`，授权显式传入、默认拒绝，无窗口/无 Vulkan 依赖），契约见 [CLIPBOARD.md](CLIPBOARD.md)。

- libliui 目前公开的剪贴板入口是活动窗口通过 data device 的文本/主选区读写，没有后台 `ext-data-control-v1` / `zwlr_data_control_v1` 访问，也没有进程退出后继续持有 selection 的公共机制。
- 输入法实现中可下沉的是通用部分：后台读取当前选择、写入并持有 selection、文本 UTF-8 与 PNG 数据、协议可用性探测、来源/自身跳过与资源限额。这些能力对剪贴板工具、文本工具、跨设备粘贴服务都有价值。
- 不下沉的是同步策略：设备组与版本、过期时间、COS 上传和加密、账号/设备身份、WeChat 剪贴板消息格式、词库/常用语同步等，全部留在输入法应用。
- 后台剪贴板是敏感能力：必须有明确的用户/宿主授权，可撤销，不默认开启，不记录或上传内容。libliui 可以先定义能力、授权和选择集持有语义，具体权限界面由应用或宿主决定。
- 验收必须覆盖 KWin 下后台读取/写入文本与 PNG、自身来源跳过、限额/畸形数据、selection owner 生命周期、协议缺失和进程重启，并通过 LAP/AT-SPI 驱动真实应用；不能只靠截图。
- 公共入口放在 core 还是可选系统模块，应按 [MODULES.md](MODULES.md) 的模块边界再评估；先立公共契约，不为单个输入法塞入专用接口。

### 6.2 暂不下沉：systemd 用户服务监督封装

输入法的账户/同步服务使用 systemd 的 notify/watchdog 与 sd-varlink；生命周期和状态观察本身是通用问题。但 libliui 已有 systemd-libs，以及 `libliui_unix` / `libliui-unixd` 的进程与本地服务能力。当前只有一个消费者，先用 systemd/sd-bus 标准接口即可；等到多个应用出现相同需求，再评估通用模块，不把输入法的账户业务下沉。

### 6.3 不下沉的内容

- 原版输入核心、Darwin ABI 宿主、候选回调、输入状态机与 Fcitx5 插件；
- 账户、设备组、云候选、个人词库/常用语同步、表情数据和隔空传送协议；
- QR 编码（输入法主机的业务服务已经返回 PNG）；
- 输入法设置页、V 模式布局与业务逻辑；通用 layer-shell 窗口能力已经在第 2 节列出；
- 自定义调试状态 socket：迁移后应使用 World/Agency 与 LAP 观察/动作，而不是把输入法的调试协议做成通用接口。

## 7. 明确不做

- 不在 libliui 中引入 Qt、QObject/信号槽、QWidget 对象树、QSS/QML/WebEngine 或 Qt 兼容层；
- 不把输入法引擎、候选窗、IME 协议服务或输入法业务状态搬进 libliui；
- 不为输入法在 core/ui 中添加专用控件或专用窗口类型；
- 不对缺失的 layer-shell 协议提供 X11 或普通窗口伪定位回退；
- 不为了让某个应用少写几行代码而提前增加通用 D-Bus/进程/二维码模块；先由真实消费者证明需要。
