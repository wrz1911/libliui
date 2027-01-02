# 路线图

> 状态：阶段 0 完成；阶段 1 退出条件已满足；阶段 2 内部 UI 层已迁移并编译，
> 公开输入/IME、cursor 和剪贴板接口、首批布局/碰撞/HiDPI 基础已补齐；
> 后续基础项和公开 UI API 待补齐。
> 开发方式为
> 事件驱动、需求型（见 [`DEVELOPMENT.md`](../ARCHITECTURE.md)）。按依赖关系推进，
> 不设时间表。
> 剩余基础 UI 长期目标汇总见 [`LONG-TERM-GOALS-2026.md`](LONG-TERM-GOALS-2026.md)。

## 阶段 0：设计与归属（完成）

- 写清目标、非目标、决策和 Lyren 原作者决定的引用；
- 冻结公共 API/ABI 的基线、命名、模块边界和平台约束；
- 补齐 [`OPEN-QUESTIONS.md`](../OPEN-QUESTIONS.md) 中启动实现前必须确认的项。

## 阶段 1：库层骨架（退出条件已满足）

- [x] 建立 CMake/Clang 23/C++26 构建，强制 Linux/x86-64-v3/libstdc++；
- [x] 实现 `libliui_core` 的版本/错误 C ABI、sd-event 运行时、headless 后端、
  C++26 RAII 封装、符号白名单、C ABI/C++ 测试与安装导出；
- [x] 可选静态链接：`LIBLIUI_BUILD_STATIC=ON` 构建自包含
  `liblibliui_core.a`，安装 `libliui::core_static` 与静态 pkg-config 元数据；
  系统依赖保持动态；
- [x] 内部实现从 Lyren 固定提交提取 Wayland 窗口、Vulkan 1.3 渲染、
  HarfBuzz/FreeType/Fontconfig 文本和 Painter，并用自研 sd-event Loop 驱动；
- [x] 原生窗口演示在 KWin 虚拟 Wayland 会话中显示并渲染中文文本（见截图）；
- [x] 将窗口与 Canvas 基础封装为公共 `libliui_core` C ABI，并补 C++26
  `Application`/`Window`/`Canvas` 封装；
- [x] 提供只链接公开 `libliui::core` 的 C 演示和 C++ 演示，在 KWin 虚拟会话中
  验证窗口显示和中文文本；
- [x] 公开指针/键盘/焦点/text-input-v3 IME 事件和文本输入状态；
- [x] 公开 cursor、剪贴板写入与异步 paste 事件；
- [x] 完整 Canvas 绘制接口：公开描边圆角矩形、纵向渐变、单物理像素
  hairline、圆弧、文本测量与可嵌套裁剪栈；
- [x] 自动图形回归：离屏 Vulkan 固定 UI 场景 + 32×18 分块 RGB 签名容差 3 基线。

**退出条件**：Linux Wayland 会话中能显示窗口并渲染中文文本；headless 与 ABI
检查通过；不引入 X11、旧框架或未登记依赖。

## 阶段 2：UI 层（进行中）

- 基于 core 公共接口实现 `libliui_ui`；
- [x] 迁移 Lyren 可复用的即时模式 `Ui`、控件、cubic-bezier/spring 动画、
  单行/多行文本编辑、`Frames` 帧调度、Paper/Obsidian 通用主题和通用图标；
- [x] 公开 core 的指针/键盘/焦点/text-input-v3 IME 事件与文本输入状态；
- [x] 公开 core 的 cursor 与剪贴板接口；
- [x] 公开通用图标注册/注销与 Canvas 图标绘制；
- [x] 原生 UI 基础首批：`layout::flow` 非重叠流式布局、约束/换行/伸缩/溢出、
  碰撞检测、物理像素吸附，1x–2x 吸附测试、KWin 真实 1.5x 分数缩放验证；
- [x] 自适应网格 `layout::grid`（按容器宽度选择列数）与交叉轴对齐；
- [x] 内部预览的自适应面板：窄窗口自动切为上下两行，窗口高度同步调整；
- [x] 布局层最小命中目标辅助 `with_min_hit_target`（28 逻辑像素）；
- [x] `with_hit_target` 标记交互项，`flow`/`grid` 自动强制最小命中目标；
- [x] 焦点导航几何辅助 `layout::focus_move` 与 CJK 编辑边界测试；
- [x] 第一批基础焦点系统：焦点登记、Tab/方向导航、Enter/Space 激活、
  指针聚焦、通用焦点环；
- [x] 焦点系统收尾：模态焦点保存/恢复、完全裁剪停靠点过滤；
- [x] 聚焦控件不再登记时在帧结束清理焦点与 focus-visible；
- [x] tabs/segmented roving focus：组内单一 Tab 停靠点，方向键/Home/End 移动
  选中与焦点，鼠标点击仍聚焦；
- [x] base 层默认/取消按钮：Enter/Escape 路由，焦点激活与文本编辑优先；
- [x] 自定义绘制控件可查询 `focus-visible`；焦点环颜色/宽度/偏移进入 Theme
  token；
- [x] 部分裁剪控件的焦点环按绘制时 clip 裁剪；
- [x] 系统减弱动效/高对比度：XDG portal Settings 读取并映射到主题，
  预览启动时应用；
- [x] portal SettingChanged 运行时订阅：AppearanceWatcher 挂接 sd-event，
  只对 appearance 两键的变化回调；预览重建主题并重绘；
- [x] slider 键盘操作：Tab 聚焦、方向键/Shift 细调/Home/End；
- [x] 滚动焦点联动：滚动区内容进入焦点链，聚焦时自动滚入视口（含嵌套滚动
  逐层）；
- [x] 输入状态第一批：Ui 左键双击检测，文本框双击选词可达；
- [x] 多击状态：click count 1–4、三击全选/当前显示行、四击逻辑段落；
- [x] 公共指针事件暴露 click_count 与 double_click（左键 press，1–4）；
- [x] 指针焦点丢失取消：leave 时合成带 cancelled 标记的 release，清理按下
  状态；
- [x] 主选区：公开 copy/request primary API，paste 事件 source 区分；
  Clipboard 独立维护 primary selection source/offer；
- [x] 拖拽阈值：记录按下位置与最大位移，超过阈值时 `dragged` 且不合成点击；
- [x] 嵌套滚动滚轮/触控板路由：按层与深度选目标，边界向父容器冒泡；
- [x] 浮层定位辅助与 tooltip/popover 视口约束：翻转、平移、clamp、收缩；
- [x] popover 焦点陷阱与关闭焦点恢复：focus_trap 选项、popup layer 焦点
  停靠点、首焦点/循环导航/Enter 激活/恢复原焦点；
- [x] 菜单焦点保存/恢复：打开保存当前焦点与可见性，ESC/外部点击/动作关闭
  后恢复；
- [x] 文本语义第一批：libunibreak UAX #29 grapheme 边界接入 TextEdit 移动/删除；
- [x] grapheme 命中与选择：鼠标命中吸附最近边界，选词扩展到完整 grapheme；
- [x] grapheme 边界缓存：≤64 KiB 精确内容缓存，大文本 128 位指纹 + 边界
  上限，内容变化自动失效；
- [x] UAX #14 行断：libunibreak 断行机会替换 Painter 的启发式，按 grapheme
  cluster 边界取断点；
- [x] bidi 级别/run 分析：FriBidi 基方向、level runs 与视觉 run 顺序；
- [x] bidi 显示 shaping：Shaper 按 level/face 分段、HarfBuzz 定向 shaping、
  视觉 run 顺序组装；
- [x] bidi 编辑映射：光标视觉 x、最近 grapheme 命中、跨 run 选区高亮；
- [x] 复杂 shaping cluster 内光标基础插值；合成 LTR/RTL ligature、组合
  音标与 ZWJ grapheme 测试；
- [x] 内容测量第一批：text/multi-line/button 尺寸，预览按钮接入；
- [x] 测量回调接入布局：`layout::MeasuredItem`、`flow_measured`、
  `grid_measured`，预览按钮行已改用；
- [x] flow 二次测量：grow/shrink/换行分配后按最终主轴尺寸重算交叉轴，行/列
  方向均覆盖压缩后的文本高度/宽度；
- [x] 主轴 `Justify`：start/center/end/space_between，支持行/列逐行分配剩余
  空间；
- [x] 控件测量扩展：按钮/芯片/图标按钮/文本域、主题行高与 padding token；
- [x] 交互控件测量补齐 toggle/slider/tabs/segmented/text_box，并提供默认尺寸；
- [x] 公共 Window 生命周期：state 回调、get_state、set_min_size/set_size、
  最小化/最大化/全屏；KWin 1x/1.5x 验证；
- [x] 窗口状态恢复测试：maximize/fullscreen 恢复 420×260，KWin 快捷键触发
  tiled 并验证；
- [x] 窗口标识与激活：公开 set_app_id 与 request_activation，KWin
  WAYLAND_DEBUG 确认 xdg-shell/xdg-activation 请求；
- [x] 窗口图标名称：公开 set_icon_name，KWin 确认 xdg-toplevel-icon 请求；
- [x] 像素窗口图标：公开 set_icon_pixels，wl_shm ARGB8888 缓冲 +
  xdg-toplevel-icon add_buffer；
- [x] CSD 外观控制：decoration mode + 有效模式状态位、set_shadow 边距/
  缩放带、Canvas draw_shadow；
- [x] 自动 ABI 符号基线：`core.abi_symbols` 精确比对共享核心导出符号；
- [x] 公共 C 头 ABI 快照：`core.abi_headers` 比较函数签名、typedef、枚举值、
  版本宏与结构体字段布局；
- [x] 断点与容器宽度分类：`Breakpoints`/`width_class` 与自适应网格、
  预览堆叠布局联动；
- [x] 布局调试覆盖层与黄金布局快照：项/重叠/裁剪/溢出可视化，flow/grid
  完整结果快照；
- [x] 物理像素 hairline：Painter::hairline 1x–2x 单物理像素，菜单分隔器接入；
- [x] 滚动调试覆盖层：debug_scroll 绘制可见区/当前与目标偏移/滚轮目标；
- [x] 公开 core 的 UI Canvas 能力：shape/gradient/arc/text/clip 组合绘制；
- [x] 公开 Canvas 纹理：预乘 RGBA8 创建、圆角/着色/旋转绘制与销毁；
- [x] 菜单焦点模型接入 Ui popup 焦点停靠点：打开聚焦首个可聚焦项、
  Up/Down 线性循环、Home/End、Enter/Space 激活、Tab 关闭并移出焦点；
- [x] 模态焦点作用域：打开聚焦首个 body 控制、confirm 默认聚焦 OK、
  Tab/方向键/Enter/Space 在同层停靠点内、通用模态焦点环、关闭恢复；
- [x] 菜单 ARIA 细节：disabled 项可聚焦不可激活、label-only 项不进入焦点
  链、文本键 label 前缀循环 typeahead；
- [x] 菜单子菜单 Left/Right 与嵌套菜单：`MenuItem::children` 与
  `MenuLevel` 栈，Right/Enter 打开、Left 返回父项，子菜单独立滚动/无障碍/
  typeahead，指针点击父子菜单项，关闭恢复焦点；
- [x] 无障碍语义节点：opt-in 逐帧节点表，AT-SPI 风格角色、名称、值、
  焦点/禁用/checked/selected 状态，覆盖按钮、标签、输入、开关、滑块、
  chip、link、tabs 与菜单；
- [x] 无障碍语义层级：node.parent；dialog 名称与子控件、menu 容器与
  菜单项、tab list 与 page tab/溢出按钮的父子关系；
- [x] 无障碍语义补全：segmented grouping + radio_button，scroll_pane
  容器与滚动内容 parent；
- [x] AT-SPI D-Bus 桥接基础：内部 `libliui_ui_atspi` 连接 accessibility
  bus、Embed 到 registry、导出根与语义节点（Accessible/Application 查询与
  角色/状态、Socket 握手方法），预览 `--atspi` 启用，
  `tests/integration/atspi_bridge.sh`
  验证；
- [x] AT-SPI 稳定对象路径与事件：非零 id 使用 `i<hex>` 路径，id 0 节点
  使用内容派生的 `l<hex>` 路径；快照变化产生 `ChildrenChanged`（add/remove）、
  `StateChanged` 与 `Focus` 事件，集成测试验证接口、参数、子节点引用与
  标签路径稳定性；
- [x] AT-SPI Component 接口：节点声明 Component，支持 GetExtents/
  GetPosition/GetSize/Contains/GetLayer/GetAccessibleAtPoint；窗口与父坐标
  换算，屏幕坐标暂无全局窗口偏移；写入、GrabFocus 与 ScrollTo 返回 false；
- [x] AT-SPI Action 接口：可操作角色声明 Action，GetName click/toggle，
  GetActions 返回本地化名/描述/键绑定，DoAction 经 activation_fd 队列到
  Ui::request_activate；预览监听 activation_fd 并在下一帧激活；
- [x] AT-SPI 属性变更事件：稳定路径节点产生 PropertyChange，
  accessible-name 使用 string variant、accessible-role 使用 uint32
  variant、accessible-parent 使用 `(so)` variant；
- [x] AT-SPI Value 接口：滑块声明 Value，读取范围/步长/当前值/Text；
  CurrentValue 写入经 value_fd 队列归一化到 Ui 值请求，下一帧应用；
  accessible-value 使用 double PropertyChange；
- [x] AT-SPI Description/HelpText：节点字段、Description/HelpText 属性、
  accessible-description/help-text string PropertyChange；带 label+tooltip
  的按钮将 tooltip 作为描述，文本框将 shortcut 作为 help text；
- [x] AT-SPI Text 只读查询接口：Text 属性与文本/字符/选区查询，空属性；
  初版 Scroll 方法返回 false（后续接入滚动请求；几何后由 text_rects 精确化）；
  补充标签、文本域 UTF-8 选区测试；
- [x] AT-SPI Text 编辑请求：SetCaretOffset/SetSelection/AddSelection/
  RemoveSelection 经 text_selection_fd → `Ui::request_text_selection`
  在下一帧应用到文本框/文本域；单选区语义对齐 GTK entry；
- [x] AT-SPI Cache 与状态编码：应用导出 `/org/a11y/atspi/cache`，GetItems、
  AddAccessible/RemoveAccessible、Ready（version 2）；GetState 与 Cache
  状态使用两个 uint32 位掩码字；libatspi GObject 客户端可枚举并遍历树；
- [x] AT-SPI Text 字符/范围/点几何：`text_rects` 按码点记录窗口坐标盒，
  label/label_block/text_box/text_area 写入实际排版几何；
  GetCharacterExtents/GetRangeExtents/GetOffsetAtPoint 使用精确盒子；
- [x] AT-SPI Text GetBoundedRanges：基于 text_rects 与
  NONE/MIN/MAX/BOTH 裁剪返回连续范围，variant 使用 dummy int 0；
- [x] AT-SPI Text 隐藏/截断几何：label 跟随 text_shaped 的省略号与
  cluster 截断点清除隐藏字符盒；label_block 只写可见行并计入末行省略号；
  隐藏字符的 extents 返回空盒，不回退整块近似；
- [x] AT-SPI Text 预编辑几何：text_box/text_area 用含 preedit 的 rendered
  文本排版并把 rendered 码点映射回节点文本，preedit-only 码点无盒；
- [x] AT-SPI Text ScrollSubstringTo/ToPoint：text_scroll_fd 队列到
  `Ui::request_text_scroll`，text_box 水平、text_area 垂直滚动；ToPoint
  换算目标点，仅滚文本控件内部；
- [x] 真实屏幕阅读器端到端：Orca 51.2 识别 active window 并经 AT-SPI
  `PresentTitle`/flat-review `SayAll` 读取 libliui 语义树内容；
- [x] 触控核心事件：wl_touch、seat capability、触点跟踪、逐点 cancel、
  公开 C/C++ 回调与内容坐标转换；
- [x] 数位板 tool 输入（tablet-v2）：绑定 manager/seat，跟踪 tablet/tool，
  事件按 tool frame 缓冲并共享时间戳，公开 C/C++ 回调携带压力/距离/倾斜/
  旋转/slider/wheel/button 与 tool id/type；
- [x] 数位板 pad 输入（tablet-v2）：pad/group/ring/strip/dial 生命周期与
  公开 C/C++ 回调，ring/strip/dial frame 缓冲，pad removed 清理子对象；
- [x] UI 触控映射：`ui::TouchPointer` 单指指针按压/拖拽/释放与取消不点击，
  第二指切换双指滚动并在全部抬起后恢复指针；`ui.input` 覆盖 tap/drag/
  cancel/双指滚动；
- [x] UI 指针/数位板适配器：`ui::PointerInput` 与 `ui::TabletPointer` 填充
  FrameInput 的 hover/press/release/scroll/tip/pressure 字段，取消 release
  不点击；预览接入鼠标与数位板；
- [x] 指针/焦点模态状态表：active 按压、拖拽、点击、焦点与覆盖层转换，
  模态/菜单打开取消活动按压；docs/INPUT-STATE.md；
- [x] 显式指针约束：pointer-constraints-v1 lock/confine、
  relative-pointer-v1 相对运动与公开回调；
- [x] KWin 虚拟 compositor pointer lock/confine 端到端（test-only fake
  input pointer 注入，locked/confined 与 relative/bounded motion）；
- [x] KWin 虚拟 compositor 跨窗口/越界普通拖拽端到端：A 内按下、拖到
  全屏 B 上方，A 持续收到越界 motion 与 release，随后 B 收到 enter；
- [x] KWin 虚拟 compositor 触控端到端（`org_kde_kwin_fake_input` 注入
  down/motion/up，公开 core 窗口接收）；物理触控设备手动验证仍待；
- [x] 拖放接收：data_device 拖放目标路由到窗口，公开 drag 回调提供
  enter/motion/leave/drop、坐标、serial、MIME 与原始 payload；
- [x] 拖放源：start_drag 使用当前指针按压 serial，单 MIME 数据源，
  send/cancelled/drop_performed/finished 与公开 drag_source 回调；
- [x] bidi 光标亲和：previous/next run 映射、命中双亲和、TextEdit 端点
  亲和保存；
- [x] bidi 方向键视觉移动：`step_visual` 按视觉 grapheme 序列步进并携带
  亲和，Shift 扩展；
- [x] 视觉行边沿跨行：`visual_edge` 给出行视觉左右边沿字节/亲和，多行
  Right/Left 在行边沿跨到相邻行视觉对边，文本首尾停止；
- [x] 字体 ligature caret：单字形多 grapheme cluster 使用 GDEF caret
  位置，LTR 顺序、RTL 视觉列表反向映射，`text::Fonts` 可选传入；数量/
  范围不符时回退比例插值；覆盖 LTR `ffi` 与 RTL 阿拉伯连字测试；
- [ ] 逐行视觉重排剩余细节；
- [x] 运行时 scale 动态变化集成测试：1.0→1.5 后验证逻辑宽度、布局列数
  与字形图集栅格高度变化；
- [x] 多输出 DPI：KWin 双虚拟输出不同 scale，KWin 脚本移动跨输出窗口并
  验证 scale/逻辑尺寸/布局列数/图集高度变化；
- [x] HDR/宽色域窗口图像描述子集：公开 `set_color_mode`，支持 DEFAULT、
  Windows-scRGB 线性、Windows-BT.2100 PQ 与 Display P3；wp_color_manager_v1 v3、
  ready2/failed 异步状态与 KWin 虚拟输出 applied 验证；
- [x] 输出颜色描述查询：`Application::output_count`/`output_name`/
  `query_output_color`，解析 image description info；
- [x] preferred color feedback：`Window::query_preferred_color` 解析
  surface feedback；
- [x] 自定义参数化 image description：`set_color_description`，named
  primaries/transfer + 可选 primary luminances；
- [x] ICC image description API：`set_color_icc`、ICC creator/failed/ready
  路径；当前 KWin 未广告 ICC feature，成功路径未验证；真实 HDR 输出仍待；
- [ ] grid 行高约束传播与更完整的安排链路；
- [x] 公开 UI 纯几何布局 API：flow/grid/宽度分类/浮层定位/像素吸附/
  重叠判定，C ABI + C++26 封装及共享/静态测试；
- [x] 公开 UI Canvas API：`libliui_ui::Canvas`/`libliui_ui_canvas_*` 提供主题
  文本角色、颜色 token、填充/描边、焦点环、分隔线、图标、阴影、渐变、
  圆弧与文本测量；
- [x] 公开 UI Button 子集：`libliui_ui_button_*`/`ButtonDesc` 绘制测量，
  支持 kind/state/icon/disabled/focus；core Canvas 增加文本度量；
- [x] 公开 UI Toggle 子集：`libliui_ui_toggle_*`/`ToggleDesc` 测量绘制，
  支持 on/off 与 hover/pressed/focus/disabled；
- [x] 公开 UI Slider 子集：`libliui_ui_slider_*`/`SliderDesc` 测量绘制，
  支持归一化 value、accent/普通填充、状态与轨道/旋钮；
- [x] 公开 UI Chip 子集：`libliui_ui_chip_*`/`ChipDesc` 测量绘制，支持
  label/lead/trail 图标、selected 与状态/焦点环；
- [x] 公开 UI Checkbox 子集：`libliui_ui_checkbox_*`/`CheckboxDesc` 测量
  绘制，支持 label、checked、check 图标与状态/焦点环；
- [x] 公开 UI TextField 子集：`libliui_ui_text_field_*`/`TextFieldDesc`
  测量绘制，支持 value/placeholder/icon/shortcut/secret 与焦点状态；
- [x] 公开 UI Link 子集：`libliui_ui_link_*`/`LinkDesc` 测量绘制，支持
  hover 下划线、focus/disabled 与 text role/color；
- [x] 公开 UI Tabs 子集：`libliui_ui_tabs_*`/`TabsDesc` 测量绘制，支持
  label 数组、selected/hovered、focus/disabled 与选中下划线；
- [x] 公开 UI Segmented 子集：`libliui_ui_segmented_*`/`SegmentedDesc`
  测量绘制，支持 equal/proportional、selected/hovered、focus/disabled；
- [x] 公开 UI Spinner/Skeleton 绘制：UI Canvas 主题色 arc、Spinner phase
  圆弧、Skeleton 静态占位填充与 C++26 封装；
- [x] 公开 UI Menu 绘制子集：label/icon/flag 数组、hover/focused 行高亮、
  check/danger/disabled/separator 与焦点环；
- [x] 公开 UI Tooltip/Toast 绘制子集：提示气泡与通知卡片测量/绘制、图标与
  error 色；
- [x] 公开 UI Dialog 绘制子集：标题/显式换行 detail/action/cancel 按钮、
  阴影与 clip；不含自动换行与事件/焦点；
- [x] 公开 UI TextArea 绘制子集：显式换行多行文本、placeholder、状态、
  固定测量宽度与焦点环；不含自动换行/编辑；
- [x] 公开 UI Select 绘制子集：value/placeholder、状态、chevron-down、
  测量/焦点环；不含弹出列表/选择；
- [x] 公开 UI Label 绘制子集：role/color/对齐、显式换行、测量与 clip；
  不含自动换行/截断；
- [x] 公开 UI Scrollbar 绘制子集：垂直/水平、value/extent、状态与轨道/
  滑块几何；不含交互事件；
- [x] 公开 UI Progress 绘制子集：确定值进度、轨道/填充、disabled；不含
  不确定动画；
- [x] 公开 UI Badge 绘制子集：neutral/accent/danger、居中 label、胶囊
  背景与测量；不含图标/交互；
- [x] 公开 UI Radio 绘制子集：圆形按钮、checked 内点、状态、标签与焦点
  环；不含组选择逻辑；
- [x] 公开 UI Avatar 绘制子集：圆形头像、短 label、tone、默认 32px 与
  居中裁剪；不含图片/状态语义；
- [x] 公开 UI Banner 绘制子集：title/message/icon、tone、换行与卡片测量；
  不含动作/关闭/事件；
- [x] 公开 UI Icon 绘制子集：name/size/theme color、默认 20px；不含状态/
  交互；
- [x] 公开 UI IconButton 子集：active/hover/pressed/focus/disabled、
  icon_size 与默认 36px 尺寸；不含事件；
- [x] 公开 UI NumberInput 子集：数值格式化、减/加按钮、单位后缀与边界
  禁用；不含编辑事件；
- [x] 公开 UI Stepper 子集：节点/连接线/check/标签与测量；不含事件；
- [x] 公开 UI ProgressRing 子集：确定值环形进度、轨道/前景与 disabled；
- [x] 公开 UI Rating 子集：star-fill/star、value/maximum、hover/focus/
  disabled；不含事件；
- [x] 公开 UI ColorSwatch 子集：sRGB 色块、selected/hover/focus/disabled；
  不含取色/事件；
- [x] 公开 UI Card 子集：title/message/footer/icon 内联卡片与测量；
  不含定位/操作/事件；
- [x] 公开 UI Timeline 子集：time/title/body、active/disabled、连接线/
  圆点与测量；不含事件；
- [x] 公开 UI TreeView 子集：depth 缩进、chevron、detail/icon、状态行与
  测量；不含折叠/事件；
- [x] 公开 UI RangeSlider 子集：双滑块、区间高亮、hover/focus/disabled；
  不含拖拽/事件；
- [x] 公开 UI MenuButton 子集：Button + 尾部 chevron、状态与测量；
  不含菜单事件；
- [x] 公开 UI ColorPalette 子集：色块网格、selected/hover/focus 与测量；
  不含取色/事件；
- [x] 公开 UI MenuBar 子集：条目状态、SURFACE 顶栏、测量与焦点；
  不含菜单事件；
- [x] 公开 UI SplitButton 子集：主/箭头独立状态、分隔线与测量；
  不含菜单事件；
- [x] 公开 UI StatusBar 子集：左右文本、SURFACE 条与测量；不含交互；
- [x] 公开 UI AppBar 子集：title/subtitle、两侧图标、底边与测量；
  不含动作/事件；
- [x] 公开 UI SearchField 子集：搜索/清除图标、value/placeholder 与状态；
  不含编辑/事件；
- [x] 公开 UI ScrollArea 子集：内容回调、裁切、scrollbar 与偏移；
- [x] 公开 UI Image 子集：core 纹理、默认尺寸、圆角与着色；
- [x] 公开 UI 控件画廊示例 `examples/ui-gallery`：组合展示公开控件；
- [x] 公开 UI CalendarGrid/PillarStrip/DateTimePicker 子集：月网格、四/五柱
  与五段日期时间选择器；不含交互；
- [x] 公开 UI List 子集：label/detail/icon、selected/disabled、hovered/
  focused 与卡片测量；不含事件；
- [x] 公开 UI Table 子集：表头/列宽/行主文本、hovered/focused/selected 行
  与列内 clip；不含排序/编辑/滚动；
- [x] 公开 UI Breadcrumb/Pagination 子集：路径显示与页导航绘制；不含事件；
- [x] 公开 UI Accordion 子集：折叠分组、展开/禁用、hover/focus 与正文
  测量；不含事件；
- [x] 公开 UI Popover 子集：title/message/icon 浮层卡片；不含定位/箭头/
  关闭事件；
- [x] 可选 `libliui_ui_calendar`：tyme 桥接、农历/四柱/刻柱/先天候选、
  公历/独立农历月网格、黄历日数据与卡片、九宫八卦扩展计算钩子；
  `calendar`/`calendar-static` 预设（需要 tyme）；
- [x] 公开主题五行文字色 token（wood/fire/earth/metal/water）与 PillarStrip
  逐字颜色；
- [x] `examples/ui-calendar` 公开黄历/四柱 Wayland demo（月网格点击、
  上月/下月、四/五柱切换、日期时间选择器与黄历卡片组合）；
- [x] 黄历 JSON 导出：`almanac_json` 输出日级字段、列表与截断标志；
- [x] 黄历日期范围搜索：关键字匹配字段/神煞/宜忌并回调；
- [x] 黄历中文文本导出：多行中文标签覆盖日期/四柱/神煞/宜忌；
- [ ] 封装公开 `libliui_ui` 控件 C ABI 与 C++26 封装；
- [x] 建立公开 `libliui_ui` 目标、安装/pc 文件与 `ui.abi_symbols`/
  `ui.abi_headers`；首批公开本地化 C ABI/C++26 封装；
- [x] 公开 `libliui_ui` 主题 token C ABI/C++26 封装与
  `libliui_ui_public_demo`（公开 core Canvas + 主题/本地化，点击切换主题）；
- [x] `LIBLIUI_BUILD_STATIC=ON` 同时构建 `libliui_ui_static`，安装
  `libliui::ui_static` 与 `libliui_ui_static.pc`，C/C++ 静态 i18n/theme/layout/canvas/button/toggle/slider/chip/checkbox/text_field/link/tabs/segmented/spinner/skeleton/menu/tooltip/toast/dialog 测试通过；
- [x] 通用快捷键解析/录制/匹配；
- [x] UI 文案翻译钩子：`Ui::set_translator`/`translate`，内置 More/Close/
  Cancel 接入，空译与异常回退；
- [x] UI 内部本地化基础：locale 归一/环境优先级、消息目录文件、ICU
  MessageFormat 复数/数字/日期格式化，catalog 可接入 `Ui::translate`；
- [x] 本地化基础随公开 UI API 暴露：`libliui_ui` locale/catalog C ABI 与
  C++26 封装，ICU MessageFormat 复数/数字/日期；
- [x] 内部 UI 预览在 KWin 虚拟 Wayland 会话中验证（两套主题 + 控件/图标）。
- `Ui`、基础布局、按钮、输入框、标签页、文本编辑、滚动、菜单和模态框；
- Light/Dark 两套主题和可扩展 token 模型；
- 确定性离屏 UI 测试、真实 Wayland 输入测试。

**退出条件**：一个不依赖 Qt 的最小控制面板可在 Wayland 中完成输入、绘制和
交互；轻量测试可在 headless 下重复。

## 阶段 3：Linux 完整性与奇门实验

- 补全文本输入法、候选定位、剪贴板、拖放、分数缩放、装饰和协议错误诊断；
- 选择并接入 XDG portal 的可选能力（文件对话框等）；
- 让未来奇门 App 作为第一个实验应用，验证 rich text、宫位交互、表格、历史
  文件等通用需求；
- [x] 核心富文本排版基础：`libliui_text_style` bold/underline flag、run
  段落测量/绘制/链路命中、UAX #9/#14 与 HarfBuzz 复用；
- [x] 公开只读文档绘制子集：block/run 模型、角色/主题色、显式换行与自动
  折行、link 命中查询；无光标/选择/焦点/AT-SPI；
- [x] 公开 Splitter 绘制/布局子集：水平/垂直分栏、ratio、三矩形几何、
  8px 最小命中带、非活动/hover/focus/drag handle；拖动状态由应用负责；
- [x] 公开富文本表格绘制子集：row-major Document cells、显式列宽、
  按内容测行高、selected HOVER 底、行分隔、整格/run link 命中；不含 span、
  编辑、滚动和选择事件；
- [x] 公开文本位置/选择辅助：core run 段落字节命中与 bidi 选择矩形、
  Document block/byte 位置与选择高亮、DocumentTable cell 命中、
  Splitter 拖动 ratio；输入/焦点/AT-SPI 仍由应用层或后续阶段负责；
- [x] 奇门原生只读垂直切片：可选 `LIBLIUI_BUILD_QIMEN_EXAMPLE` 示例，
  接入独立 libqimen/tyme，使用 Nine Palace Canvas、Document、
  DocumentTable、Splitter 和指针拖动，在 KWin/Wayland 实际渲染；
- 所有奇门专属组件留在应用层，只把通用原语回灌到 libliui。

## 阶段 4：可选模块

- 从 Lyren 提取 image/icons、媒体解码、音频输出、播放器、网络/provider 等；
- [x] 首个子模块 `libliui_image`（PNG）独立 target，支持共享/静态、C ABI/
  C++26 封装、ABI 基线与来源/许可证登记；
- [x] 可选网络模块 `libliui_net`：同步 HTTP(S)、C ABI/C++26 封装、共享/
  静态 target、libcurl 依赖与 ABI/本地回环测试；
- [x] 可选图标模块 `libliui_icons`：nanosvg SVG 栅格化、预乘 RGBA8 输出、
  共享/静态 target、ABI 基线；
- [x] 可选媒体基础模块 `libliui_media_core`：单曲目元数据、播放状态机、
  position/duration/seek、共享/静态 target、ABI 基线；解码/音频/播放器/
  provider/local/UI 模块仍待；
- [x] 可选音频解码模块 `libliui_media_audio_decode`：libsndfile 文件解码、
  float32 PCM 输出、共享/静态 target 与 ABI 基线；
- [x] 可选播放器模块 `libliui_media_player`：队列/当前项/repeat 状态机、
  play_index/play/pause/stop/finish/seek/next/previous、共享/静态 target、
  ABI 基线；无音频输出/计时；
- [x] 可选本地扫描模块 `libliui_media_local`：TagLib 扫描目录并回调
  path/URI/title/artist/时长，共享/静态 target 与 ABI 基线；
- [x] 可选音频输出模块 `libliui_media_audio_output`：PipeWire 拉取回调式
  float32 输出、start/stop/state，共享/静态 target 与 ABI 基线；
- [x] 可选媒体 UI 模块 `libliui_media_ui`：NowPlaying 卡片，公开 UI
  Label/Progress/Canvas 绘制，共享/静态 target 与 ABI 基线；
- [x] 可选本地 provider 模块 `libliui_media_providers`：基于 media_local
  的过滤搜索、共享/静态 target 与 ABI 基线；
- [x] 可选远端 provider 模块 `libliui_media_net`：基于 libliui_net 搜索
  JSON tracks，query 编码/headers/回调与共享、静态 target 及 ABI 基线；
- [x] 可选账号注册表模块 `libliui_media_accounts`：内存账号表、token 擦除、
  共享/静态 target 与 ABI 基线；
- [x] 可选账号 keyring 模块 `libliui_media_accounts_keyring`：libsecret
  默认集合保存/加载、token 不入文件/日志、共享/静态归档；
- [x] 可选 OAuth 2.0 PKCE 模块 `libliui_media_oauth`：S256 PKCE、authorization
  URL、授权码交换与 refresh token；本机 loopback 回调监听与 state 生成；
  xdg-open 浏览器启动与常量时间 state 比较；完整授权码流程编排；不做
  自动刷新执行；token JSON 序列化/反序列化；token expires_at 与
  refresh_due；
- [x] 可选 OAuth 账号绑定模块 `libliui_media_oauth_accounts`：token JSON
  写入 accounts token、按 id 取回、到期刷新并写回账号、共享/静态归档；
- [x] OAuth authorization server metadata discovery（RFC 8414）：
  well-known URL、issuer 校验与端点解析；
- [x] 可选 LRC 歌词模块 `libliui_media_lyrics`：时间标签/元数据、多时间
  标签、offset 语义与 line_at；共享/静态归档；
- [x] 可选 M3U/M3U8 播放列表模块 `libliui_media_playlist`：解析/格式化
  EXTINF 时长/标题、路径与往返；
- [x] 播放列表文件加载/保存（`.m3u`/`.m3u8`）；
- [x] playlist/library → `media_core_track` 转换；
- [x] 可选内嵌封面模块 `libliui_media_cover`：TagLib PICTURE 提取封面
  数据/MIME/描述/图片类型；
- [x] 可选内存媒体库模块 `libliui_media_library`：uri 增改删查与
  标题/艺术家/专辑/uri 搜索；
- [x] 可选媒体元数据模块 `libliui_media_metadata`：TagLib 标签与音频属性；
- 从一开始按模块开关构建，核对许可证、第三方依赖和来源；
- 保持 Lyren 作为参考实现或一个消费者；
- 所有媒体模块默认关闭，GUI core/ui 不依赖它们。

## 阶段 5：Windows（后续，当前不承诺）

- 只有 Linux 核心/UI/ABI 稳定后才启动；
- 未来基线：Windows 11 26H2、Windows SDK 26H2、Clang + libstdc++、
  Win32、Vulkan、TSF、DirectWrite；具体 target/ABI 路线在 Windows 立项时确定；
- 只增加 `platform/win32` 等后端，公共 ABI 和两层结构不变；
- 在真实 Windows 11 环境中构建和验证之前，文档不声称支持 Windows。

## 阶段 6：macOS（以后评估）

- Cocoa + MoltenVK 后端；
- 公共 API/ABI 不变；
- 不在本轮范围。

## 持续约束

- 所有公共 ABI 改动走版本化记录；
- 所有从 Lyren 导入的代码登记来源和许可证；
- 奇门、Lyren 等应用不能把应用专属类型反向放入 core/ui；
- 不因为短期功能方便而引入 Qt、SDL、X11 或旧平台回退。
