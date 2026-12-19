# 原生 UI 基础（历史记录）

> 归档说明（2026-12-20）：本文是原生 UI 基础阶段的实现记录，已归档为历史
> 材料；当前公开 UI 边界以 [`../PUBLIC-UI-CONTRACT.md`](../PUBLIC-UI-CONTRACT.md)
> 为准。作者已在 2026-12-20 推翻 v0.1 ABI 冻结并认定其错误决策；文中“已冻结/
> 当前”等表述仅作为当时记录，不代表当前 ABI 承诺。ABI 快照与 ASan/UBSan
> 等方法继续作为测试保留。

按用户 2026-12-16 的要求，在公开 UI API 变复杂之前，先把原生 GUI 基础做稳：
HiDPI/分数缩放、非重叠布局与碰撞检测、自适应/响应式布局，并保证控件不会
随意挤在一起。下面同时列出 Agent 补充的工程基础项。

## 1. 原生基线

- Wayland 客户端协议、xdg-shell、fractional-scale（缺失时回退 1x）、
  viewporter、text-input-v3；
- Vulkan 1.3 渲染、HarfBuzz + FreeType + Fontconfig 文本；
- systemd `sd-event` 事件循环；
- 不引入 Qt、GTK、SDL、GLFW、GLib、ImGui 或旧渲染回退。

## 2. 内容测量与排列（第一批）

已实现内部测量基础：

- `ui::Size`（逻辑像素）与 `ui::measure::line_box`、`text`、`wrapped_text`、
  `button`、`chip`、`icon_button`、`toggle`、`slider`、`tabs`、`segmented`、
  `text_box`；
- `Ui::measure_text`、`measure_wrapped_text`、`measure_button`、`measure_chip`、
  `measure_icon_button`、`measure_text_area`、`measure_toggle`、`measure_slider`、
  `measure_tabs`、`measure_segmented`、`measure_text_box` 可在 `begin()` 后调用；
  `Ui::button_width`/`chip_width` 已改为复用同一测量公式；
- 交互控件均有测量入口和默认高度（toggle/slider 用 `control::small`，segmented
  用 `control::medium`，tabs/text_box 默认 `control::large`，text_area 按内容
  高度测量）；标签/链接复用 `measure_text`；文本框测量覆盖图标、清空按钮、
  快捷键徽标与 secret 遮蔽；
- Theme 新增 `field_line_ratio`、`area_line_ratio`、`field_pad_x`、`area_pad`，
  单行文本框/多行文本域的绘制与测量共用这些 token；
- 文本宽度和单行行盒来自 HarfBuzz/FreeType 查询；Painter 换行使用系统
  libunibreak 的 UAX #14 断行机会（保留 TextStyle face 透传和平衡换行），
  断点限制在 grapheme cluster 边界；
- `layout::MeasuredItem`、`flow_measured`、`grid_measured`：测量回调接收内容盒
  或网格 cell 可用宽度/高度后返回 `Size`，再由现有布局分配；无回调时回退到
  静态 `Item` 尺寸；
- `flow_measured` 在 grow/shrink/换行分配后把最终主轴尺寸再次传给测量回调
  （行方向传最终宽度，列方向传最终高度），用返回的交叉轴尺寸重新排列；
  测量回调须为纯函数，可能被调用两次；
- `grid_measured` 先按 cell 宽度与内容高度测量并定位，再把最终 cell 宽度
  与行高传给测量回调二次测量，用更新的高度重新排版；测量回调须为纯函数，
  可能被调用两次；
- 预览按钮行改用 `flow_measured`，由 `ui.measure_button` 生成宽度，并用
  `with_hit_target` 标记交互项；`ui.measure` 测试覆盖空文本、字号缩放、CJK
  可测量、换行尺寸、显式换行和按钮 padding。
- `layout::Item` 新增 `hit_target` 与 `with_hit_target()`；`flow`/`grid` 及
  测量版本把该目标并入最小宽高，交互项标记后即使 preferred size 或 shrink
  分配较小也保持至少 28×28；网格测量使用提升后的 cell 宽度；非交互文本不受
  影响。预览中开关/滑块尺寸也按 28 目标调整。

## 3. 焦点与键盘激活（第一批）

已实现：

- `Ui::interact(id, r, focusable, activatable, ring)` 可在绘制控件时登记基础
  图层（base layer）的焦点停靠点；旧的两参数调用保持原语义；
- 每帧登记焦点列表；下一帧处理 Tab/Shift-Tab（按登记顺序循环），方向键用
  `layout::focus_move` 在 activatable 停靠点间按几何移动；
- 焦点在 activatable 停靠点且按下 Enter/Space 时，交互结果的 `clicked` 会被
  合成为 true，并由控件消费；焦点在文本框时方向键/Enter/Space 留给文本编辑；
- 指针按下焦点停靠点会设置焦点但隐藏焦点环；键盘导航显示焦点环；文本控件
  使用自身的焦点环，通用环由 Ui 绘制；
- 已接入 button、icon_button、chip、link、toggle、tabs、segmented、text_box、
  text_area、slider；`ui.focus` 测试覆盖 Tab/Shift-Tab、方向键、Enter/Space、
  静态不可激活停靠点、指针聚焦、slider 键盘增减与 Home/End。
- 模态打开时保存 base 焦点，关闭模态时恢复；默认 `dismiss_overlays()` 清除
  焦点而不恢复；不在滚动容器内且完全被 clip 裁剪的停靠点不会登记；
- 滚动容器内的焦点项即使当前在视口外也进入焦点链；获得焦点时把该焦点项
  沿完整滚动链逐层滚动到各层可见区（支持嵌套滚动容器）。
- slider 可通过 Tab 聚焦；方向键按 5% 调整、Shift 细调 1%、Home/End 到端点。
- 自定义绘制控件可通过 `Ui::focus_visible()` / `focus_visible(id)` 查询键盘
  焦点可见性；通用焦点环颜色、宽度和偏移进入 `Theme::focus_ring`、
  `focus_ring_width`、`focus_ring_offset`，不再硬编码。
- 焦点停靠点登记时保存当前裁剪区；通用焦点环按该裁剪区绘制，部分被裁剪的
  控件不会在裁剪区外画出焦点环；完全裁剪的滚动内容仍保留停靠点以便聚焦
  后滚动到可见区。
- 帧结束时若当前 `focus` 不在本帧登记的焦点停靠点中（页面切换、控件隐藏等），
  清除 `focus` 与 `focus-visible`，避免焦点滞留在失效控件上。
- tabs/segmented 采用 roving focus：整组只占一个 Tab 停靠点，方向键移动选中项
  和焦点，Home/End 到首尾；鼠标点击后焦点落在被点击项并隐藏焦点环。
- base 层可用 `Ui::default_button` / `cancel_button` 指定默认/取消控件：
  Enter 在无焦点激活性控件或文本编辑消费时激活默认按钮；Escape 在无菜单/模态
  接管时激活取消按钮；默认/取消激活仍经过普通控件的 `clicked` 路径。
- 启动时读取 XDG portal Settings 的 `org.freedesktop.appearance`
  `reduced-motion` / `contrast`（ReadOne，Read 回退，1s 超时）；前者把主题
  `motion` 置 0，后者用 `high_contrast_theme` 增强次级文字、边框、焦点环、
  hover/press 与细线 alpha；读取失败保持默认；内部预览已应用。
- `system::AppearanceWatcher` 在现有 sd-event Loop 上附加 sd-bus，匹配
  `org.freedesktop.portal.Settings.SettingChanged`，只对
  `org.freedesktop.appearance` 的 `reduced-motion` / `contrast` 变化回调；
  值未变化或其它 key/namespace 被忽略；用户总线不可用时 `create()` 返回空；
  预览把回调映射为重建明暗主题并请求重绘。
- popover 可开启焦点陷阱（`set_popover` / 锚点重载的 `focus_trap=true`）：
  浮层内的可聚焦控件登记为 popup layer 停靠点；打开时保存并移到首个停靠点，
  Tab/Shift-Tab 与方向键只在浮层内导航，Enter/Space 可激活，关闭时恢复打开
  前的焦点与焦点可见性；打开/关闭状态仍由调用方决定。
- 菜单项接入 Ui 的 popup 焦点停靠点（`menu_focus_scope_`）：打开时聚焦
  首个可聚焦菜单项，Up/Down 线性循环（跳过 label-only 项），Home/End
  到首尾，Enter/Space 走统一激活路径；Tab 关闭菜单并把焦点交回 base 的
  Tab 导航，Escape/外部点击/动作选择关闭；关闭恢复打开前焦点与可见性；
  `MenuItem::disabled` 项仍在焦点链内但不可激活；无 action 且未标 disabled
  的 label-only 项不进入焦点链；文本键优先按 label 前缀循环移动焦点
  （ASCII 大小写不敏感，UTF-8 字节前缀精确）；`MenuItem::children` 递归
  定义子菜单，Ui 用 `MenuLevel` 栈保存每层子菜单指针，Right/Enter 打开
  当前项的子菜单，Left 关闭最深子菜单并返回父菜单项，Tab 关闭整层；每个
  菜单层有独立滚动 id、无障碍菜单节点与焦点 `menu_level`，焦点导航、
  typeahead 与滚动只作用于最深菜单；指针点击父项打开子菜单、点击叶子
  执行动作；子菜单无障碍节点以父菜单项为 parent，并带父项名称。指针悬停
  可激活的父项时自动打开子菜单，并复用同一焦点/滚动路径；重复悬停已打开
  父项不重复压栈。
- 模态焦点作用域：modal 层可聚焦控件登记为停靠点；打开时聚焦首个 body
  控制（没有 body 控制时聚焦关闭按钮），confirm 初始聚焦默认 OK；Tab/
  Shift-Tab 在模态停靠点内循环，方向键几何导航、Enter/Space 走统一激活，
  通用焦点环按 focus-visible 在 modal 内绘制；Escape、背景点击或关闭按钮
  关闭并恢复打开前焦点与可见性。

## 4. 输入状态（第一批）

已实现：

- Ui 在平台/应用未显式提供 `double_click` 时，根据帧时间与左键按下位置检测
  双击：间隔 ≤ 0.4s、位置偏差 ≤ 6 逻辑像素；
- 平台提供的 `double_click` 标记保留；右键不自动判为双击；
- `PointerAction.click_count`/`Interaction.click_count` 记录连续左键点击数
  （1–4，超时/位移后重置），`double_clicked` 在计数 ≥2 时为 true；平台提供的
  click count 保留；
- 公开 `libliui_core_pointer_event` 与 C++ `PointerEvent` 追加
  `click_count`/`double_click`：左键 press 的连续点击按 0.4s/6 逻辑像素判定，
  上限 4；非 press 或非左键 press 为 0/false；
- 文本框已有的双击选词路径因此变为可达，无需每个控件自己维护时间戳；
- 单行文本框三击全选；多行文本域三击选择当前显示行，四击及以上选择逻辑段落
  （以换行边界划分，不含行尾换行）；
- 左键按下后记录按下位置与最大位移；超过 6 逻辑像素时 `Interaction::dragged`
  为 true，释放即使回到起点附近也不再合成 `clicked`；小位移仍可点击；
- 焦点丢失取消：`wl::Input` 跟踪按下按钮；收到 `pointer_leave` 时先为每个
  仍按下的按钮合成 release，公共 C/C++ 指针事件带 `cancelled=true`，随后
  发送 leave；调用方应清除按下状态并取消拖拽，避免活动状态滞留；
- 指针约束：绑定 `zwp_pointer_constraints_v1` 与
  `zwp_relative_pointer_manager_v1`；窗口可请求持久化 CONFINED/LOCKED、
  NONE 清除，compositor 激活/去激活经公开 C/C++ 回调报告；relative-pointer
  的 `relative_motion` 交付为独立公共指针事件类型和 `relative_x/y` 增量；
- 渲染层不修改鼠标位置；锁定时 `wl_pointer.motion` 停止、相对运动继续，
  应用可通过 `pointer_constraint` 回调与相对运动事件实现自定义拖拽；
  普通 KWin 虚拟 seat 默认没有 pointer capability，只验证参数/状态错误
  路径与事件转换；带 fake-input 注入器的 KWin 虚拟会话可建立 fake
  pointer capability 并验证 lock/confine（`TESTING.md` §25）；物理设备/
  真实 compositor 的端到端仍待；
- 模态/菜单打开（以及关闭）时取消当前活动指针按压，覆盖层关闭后不会把
  残留按压释放为底层控件点击；状态转换表见
  [`INPUT-STATE.md`](../INPUT-STATE.md)；
- 主选区：绑定 `zwp_primary_selection_device_manager_v1`，公开
  `copy_text_primary` / `request_paste_text_primary`；paste 事件追加 source
  区分 regular/primary；Clipboard 独立维护主选区 offer、source 和异步读取；
- 触控：绑定 `wl_touch` 与 seat touch capability，按触点 id 跟踪焦点与最后
  坐标；down/move/up 以及 compositor cancel（为每个活动触点发出 CANCEL）
  路由到公开 `libliui_core_window_callbacks.touch` 与 C++ `Callbacks::touch`；
  `libliui_core_touch_event` 使用窗口内容逻辑坐标，取消事件带最后坐标和
  serial 0；surface 销毁或 seat 失去 touch capability 时清理活动触点；
- 内部 `Ui::text_area` 支持可切换的 `TextStyle` 阴影（`set_text_area_shadow`），
  由 Notepad 的“格式 → 阴影...”面板开关控制；只影响编辑器正文；
- UI 触控映射：`ui::TouchPointer` 消费窗口内容坐标的 `wl::TouchEvent`；
  单指 down/move/up 转为左键按压/拖动/释放（沿用 Ui 的 6 像素拖拽阈值），
  cancel 清除未生效按压且不合成 release；第二指按下时撤销尚未生效的指针
  按压、切换为双指滚动（以质心位移产生相反方向的 scroll_x/scroll_y），
  全部手指抬起后发出 scroll_stop 并恢复指针；预览已通过
  `wl::Window::Callbacks::touch` 接入，并处理 CSD 边距；
- 数位板工具：绑定 `zwp_tablet_manager_v2`/`zwp_tablet_seat_v2`，跟踪
  tablet/tool 生命周期；tool 轴与按钮事件先按 tool 缓冲、在
  `zwp_tablet_tool_v2.frame` 统一时间戳后按到达顺序路由到公开
  `libliui_core_window_callbacks.tablet` 与 C++ `Callbacks::tablet`；事件含
  tool id/type、serial、窗口内容坐标、压力/距离/倾斜/旋转/slider/wheel/
  button；若 compositor 在已有 focus 时直接发 proximity_in，先向旧 focus
  补 proximity_out；
- 数位板 pad：绑定 pad/group/ring/strip/dial；pad enter/leave 决定事件
  路由的 surface；ring/strip/dial 的轴与 stop 事件在各自 frame 统一时间
  戳后分发，mode_switch 携带 mode/serial，button 找所属 group；公开
  `libliui_core_window_callbacks.tablet_pad` 与 C++ `Callbacks::tablet_pad`
  暴露 pad/group/control 索引与各控制值；pad removed 按协议先销毁
  ring/strip/dial/group 再销毁 pad；
- 拖放接收：`Clipboard` 的 data_device 监听把 drag enter/motion/leave/drop
  路由到目标 surface 的 `SurfaceSink`；窗口注册 drag 回调后接受
  `text/uri-list`（优先）或文本类型，enter/motion 带接受 MIME 与坐标，
  drop 异步读取原始 payload 后交付；surface 销毁时清除目标并取消未完成
  交付；
- 拖放源：窗口 `start_drag` 使用当前指针按压的 implicit-grab serial（无
  指针焦点、无按压或已有源时拒绝），创建单 MIME 数据源；send 发送
  payload，cancelled/drop_performed/finished 经公开 `drag_source` 回调；
  窗口 origin surface 销毁时销毁数据源并取消会话；
- UI 指针/数位板适配器：`ui::PointerInput` 将 enter/leave、按放、滚轮与
  动作为 `FrameInput` 字段/动作；取消的 release 会放弃待处理 press 并
  清除 left_down，不合成点击；`ui::TabletPointer` 将 proximity、tip、
  motion、pressure 映射为 hover、左键按压/释放和 `FrameInput::pressure`；
  预览的 `Callbacks::pointer`/`tablet` 已减去 CSD 边距并接入适配器；
- 嵌套滚动容器的滚轮/触控板输入按层优先、深度优先选择最内层，内层到达
  滚动边界时冒泡给父容器；弹层/模态下的底层滚动不会被误选；
- `Ui::debug_scroll` 对当前帧有布局的滚动容器绘制 view 轮廓、当前偏移线、
  目标偏移线和滚轮目标高亮；不消费输入，遵守当前裁剪；
- `ui.input` 测试覆盖首次点击、近距离及时双击、超时、远距离、右键、平台
  显式标记、拖拽阈值、嵌套滚动滚轮路由，以及 `TouchPointer` 的单指
  tap/drag/cancel、同帧 tap 与双指滚动。

输入阈值系统设置已核实（B2b/B-456）：XDG portal Settings 的
`org.gnome.desktop.peripherals.mouse` 提供 GNOME schema 的 `double-click`/
`drag-threshold`（本机实测 400ms/8px）；X11 走 XSettings 的
`Net/DoubleClickTime`/`Net/DndDragThreshold`，KDE 另有 `kdeglobals`；
Wayland 没有跨桌面统一协议。当前保持 0.4s/6px 默认，不接入阻塞的
D-Bus/GSettings 读取。来源：
[GTK Settings](https://docs.gtk.org/gtk4/class.Settings.html)、
[XSettings registry](https://freedesktop.org/wiki/Specifications/XSettingsRegistry/)、
[GNOME double-click 讨论](https://discourse.gnome.org/t/what-should-i-use-to-get-the-double-click-time/19917)、
[KDE GTK Configurator](https://invent.kde.org/plasma/kde-gtk-config)。

仍缺：

- 物理 pointer lock/confine、真实触控/数位板/拖放硬件端到端验证；
  KWin 虚拟 compositor 的触控、pointer 和跨窗口拖拽端到端已有
  `TESTING.md` §24–26 的 fake-input 测试（不等于物理设备验证）；

## 5. 文本语义（第一批）

已实现：

- 新增 `libliui::text::grapheme::next/prev`，通过 libunibreak 7 的 UAX #29
  扩展 grapheme cluster 分段；
- TextEdit 的左右移动、Backspace、Delete 改为按 grapheme cluster 边界，
  不再按码点拆开组合音标、ZWJ emoji、旗帜或 CRLF；
- 文本命中位置吸附到最近的 grapheme 边界（按 shaping 后的 x 位置选择在簇的
  前端或后端）；双击/`select_word` 的选区也扩展到完整 grapheme；
- `ui.core_state` 测试覆盖组合音标、ZWJ 家庭、区域指示符旗帜、CRLF，以及
  TextEdit 的左右移动/删除、grapheme floor/ceil 与选词扩展、逻辑段落选择；
- 每个线程保留一条最近文本的 grapheme 边界缓存：≤64 KiB 时比较完整
  内容，>64 KiB 时用 128 位内容指纹 + 长度验证且最多缓存 256K 个边界；
  内容变化或超出边界上限会重新分段；
- `text::bidi::analyze_line` 使用系统 FriBidi（LGPL-2.1-or-later，动态链接）
  计算段落基方向、按 embedding level 划分的 UTF-8 字节 run 与视觉 run
  顺序；自动方向取首个强字符，无强字符默认 LTR；换行/段落仍按调用方切分；
- `text::Shaper` 现在按 bidi level 与字体分段，为每个分段设置 HarfBuzz 方向，
  最后按视觉 run 顺序组装 glyph；同一 level run 内的多个 face 段按方向排列；
  `ui.measure` 比较混合/希伯来文本的 glyph run 顺序与 bidi 视觉顺序；
- `text_caret` 将逻辑 UTF-8 边界映射到视觉 x：`CaretAffinity::next`
  （默认）落在包含下一个字符的 bidi run，`previous` 落在前一个字符所在
  run，端点自动回退可用侧；命中测试同时评估两种亲和并选最近 grapheme
  边界，选区按 visual run 返回多个矩形并合并相邻区段；文本框的插入光标、
  上下行 preferred x、点击命中、选区和 preedit 下划线均改用该映射；
  `TextEdit` 保存 cursor/anchor 亲和，插入/选区/上下行移动同步；
  `text_caret::step_visual` 提供视觉 grapheme 步进：无 Ctrl 的 Left/Right
  跨字符按视觉顺序移动并携带命中侧亲和，Shift 扩展选区，文本框拦截该
  路径；多行在视觉边沿按方向跨到相邻行的视觉对边，文本首尾视觉边沿停止；
  Ctrl 单词移动、无 Shift 的选区折叠仍走逻辑语义；
- 当一个 shaping cluster 覆盖多个逻辑 grapheme 边界时，`text_caret` 在
  该字形组的视觉跨度内按逻辑 UTF-8 字节比例插值；LTR 从组左端向右，RTL
  从组右端向左。若调用方传入 shaping 使用的 `text::Fonts`，单字形 cluster
  会优先查询 GDEF ligature caret：caret 数量与 grapheme 边界数一致、位置
  有序且落在字形跨度内时，LTR 按边界升序、RTL 按视觉 caret 列表反向映射；
  缺失、数量不符或多字形 cluster 回退上述比例插值。`ui.measure` 覆盖合成
  LTR/RTL ligature、真实组合音标和 ZWJ grapheme，以及 Noto Sans `ffi` 与
  Noto Sans Arabic UI 的 RTL 连字字体 caret；
- `Ui::label_block` 绘制多行文本时按 rect 宽高或 `max_lines` 限制可见行，
  超过时在最后一行末尾追加省略号，并返回可见行数与是否截断；确认模态的
  详情面板使用它并根据可见行数调整模态高度，单行 `label` 继续沿用原有
  省略规则；
- libunibreak 的版本、Arch 包与 zlib/libpng 许可证已登记到 CMake、NOTICE、
  平台基线文档和 `licenses/unibreak-zlib.txt`。

仍缺：

- 逐行视觉重排剩余细节；

## 6. 窗口状态与运行时缩放（第一批）

公共 `libliui_core` 的 Window 现在暴露原生生命周期信息：

- `libliui_core_window_state` 包含 flags（maximized/fullscreen/activated/tiled）、
  scale、逻辑内容宽度/高度；
- 窗口回调表末尾追加 state 回调，在 compositor configure 和 scale 变化时触发；
- `get_state` 查询当前快照；`set_min_size`、`set_size`、`minimize`、
  `toggle_maximize`、`set_fullscreen` 提供公共操作入口；
- 移除了内部窗口构造时硬编码的 720×480 最小尺寸，默认不设最小尺寸；
- C++26 封装推出 `WindowState`、`Window::Callbacks::state` 和对应方法。
- 公共 C API 与 C++26 封装新增 `set_app_id`：更新 xdg_toplevel 的应用标识，
  建议使用反向 DNS 桌面条目 id；xdg-shell 允许窗口映射后更新；
- 新增 `request_activation`：可传入已有 activation token，或留空由库用最近
  输入 serial 向 compositor 申请 token；compositor 未提供 xdg_activation 时
  返回 `LIBLIUI_RESULT_UNSUPPORTED`；启动时读取 `XDG_ACTIVATION_TOKEN` 的
  行为保留。
- 新增 `set_icon_name`：绑定 `xdg_toplevel_icon_manager_v1` 后按 XDG 图标主题
  名设置窗口图标；空名称清除图标并回退 compositor 默认；图标对象在
  `set_icon` 后立即销毁；manager 的 icon_size/done 事件被接收；缺少协议时
  返回 `LIBLIUI_RESULT_UNSUPPORTED`。
- 新增 `set_icon_pixels`：接受方形预乘 ARGB8888 像素（0xAARRGGBB，
  native byte order），写入 wl_shm ARGB8888 缓冲后通过
  `xdg_toplevel_icon_v1.add_buffer` 设置；图标与 buffer 保持到被替换或窗口
  销毁；缺少 icon manager 或 wl_shm 时返回 UNSUPPORTED。
- 新增 `set_decoration_mode`：通过 xdg-decoration 请求客户端/服务端装饰，
  state flags 追加 `CLIENT_SIDE_DECORATIONS`，有效模式变化时触发状态回调；
  新增 `set_shadow(margin, resize_border)` 控制 CSD 阴影边距/缩放带，下一帧
  更新 surface geometry；公开 Canvas 新增 `draw_shadow`。

实测：KWin 虚拟会话中 `core.window_state --require-wayland` 的 1x 和
`--expect-scale 1.5` 均退出码 0；state 回调收到初始 configure，scale 与
compositor 输出一致，set_size/set_min_size/toggle_maximize 成功，get_state 返回
请求的逻辑尺寸。无 Wayland 的普通 CTest 中该测试打印 SKIP 并成功返回。
同一测试在 KWin 虚拟会话设置 app id 并请求激活；`WAYLAND_DEBUG` 确认出现
`xdg_toplevel.set_app_id("org.libliui.core.window-state-test")` 和
`xdg_activation_v1.activate("kwin-1", wl_surface...)` 请求。
同一会话确认窗口图标请求：`create_icon`、`set_name("org.libliui...")`、
`set_icon(toplevel, icon)`，以及随后 icon 对象的 `destroy`；像素图标测试还
确认 `wl_shm.create_pool`、`create_buffer`、`add_buffer` 与
  `set_icon(toplevel, icon)` 请求。
- `window_state` 在 KWin 中验证最大化恢复、全屏恢复后的 420×260 尺寸，以及
  `--wait-tiled`（外部 KWin `Window Quick Tile Left` 快捷键）后的 tiled 状态；
- 多输出：KWin 虚拟会话使用两个不同 scale 的输出，通过 KWin 脚本
  `workspace.sendClientToScreen` 把全屏窗口从 1.0x 输出移到 1.5x 输出；
  窗口状态、布局和字形图集均按新输出 scale 更新；

应用级栅格缓存与失效策略（B-472）：

- 字形、文本图集、图标、路径 mask 等栅格缓存由 core 持有；物理尺寸进入
  缓存键，scale 变化自然重新栅格化。图标注册/替换/注销推进内部版本，
  下一次 `Atlas::icon` 绘制会丢弃该图集的图标缓存并重新生成；
- 应用持有的布局缓存（如景的 `EntryViewCache`、`DocumentFlow`）使用逻辑
  坐标，scale 变化不使其失效；宽度、会话、通道或条目资源变化仍由既有
  update/invalidate/clear 路径处理；
- 主题颜色与覆盖度栅格分离，light/dark/high-contrast 内置主题的字号与
  文档布局度量一致；景在检测到 `Theme` 对象变化时清空其文档缓存、重建
  借用主题的 `DocumentHitTester` 并丢弃输入布局缓存，避免未来自定义
  主题度量变化时复用陈旧结果；
- 若应用自行缓存栅格化图片/纹理，键必须包含物理 scale、主题/资源版本，
  并在对应变化时重建；景当前没有这类应用级图片缓存。景的条目仍然按帧
  绘制，未引入保留渲染条目的纹理缓存；该能力需要新的公共离屏图像/纹理
  缓存接口与明确的失效契约，留待后续评估。

## 7. HiDPI / 分数缩放

已具备的基础：

- 所有布局坐标使用逻辑像素，渲染缓冲按 compositor 给出的 scale 放大；
- 支持 `wl_surface.preferred_buffer_scale` 与 `wp_fractional_scale_v1`
  （scale 以 1/120 为单位，如 1.5x 对应 `preferred_scale(180)`）；
  缺少 `wp_fractional_scale_manager_v1` 的 compositor 使用 1x 回退；
- 文本、字体图集和图标按物理像素栅格化，`Painter` 在物理坐标下绘制；
- `layout::snap_to_pixel` 可按物理像素网格对齐矩形边缘；布局测试验证相邻
  矩形吸附后不重叠；
- `Painter::hairline` 把横向或竖向细线在短轴方向约束为恰好 1 物理像素
  （`r.w >= r.h` 为横线），在 1x/1.25x/1.5x/2x 下保持 1 像素；菜单分隔线
  使用它，边框描边继续使用 `max(1 物理像素, 逻辑宽度 × scale)` 规则；
- 输入事件统一为窗口内容的逻辑坐标，和布局坐标一致。

本轮实测（KWin 虚拟输出，`Virtual-0` 配置 `scale=1.5`）：

- compositor 下发 `preferred_scale(180)`；
- 逻辑窗口 1120×680，物理窗口 1680×1020；
- 截图 1800×1200，窗口边界实测 1680×1020，字体、图标与圆角清晰，无布局重叠。

2x 实测（同一路径，输出配置 `scale=2`）：逻辑窗口 1120×680，截图 2400×1600，
窗口边界实测 2240×1360，渲染正常；白盒输入测试在 `scale=1.5` 的同一合成器
环境中以 `--require-wayland` 运行退出码 0，注入事件仍按内容逻辑坐标处理。

运行时 scale 变化集成测试（`tests/integration/runtime_scale.sh`）：在 KWin
虚拟输出中启动全屏窗口与 Vulkan 渲染循环，外部 `kscreen-doctor` 将输出从
1x 切到 1.5x；测得窗口逻辑宽度 1200→800、宽度分类 expanded→medium、
网格列 2→1、字形图集栅格高度 14→21 像素。测试程序在重配置后重新执行
布局并绘制，确认布局与图集都按新 scale 重新计算。

多输出 DPI 集成测试（`tests/integration/multi_output_dpi.sh`）：KWin 虚拟
会话用 `--output-count 2` 创建 Virtual-0/Virtual-1，分别设为 1.0x/1.5x；
脚本在测试窗口映射后通过 KWin scripting API 的 `workspace.sendClientToScreen`
移动到 Virtual-1。测试观察到 scale 1.0→1.5、逻辑宽度 1200→800、网格列
2→1、字形图集高度 14→21，说明窗口跨输出时使用目标输出的 DPI 重新布局并
重新栅格化。

颜色管理补充：

- 默认 SDR 与内置 HDR/宽色域窗口已统一到线性 BT.2020 工作空间、最终合成
  与 scRGB/PQ/Display P3 输出（B-468、B-471），非 sRGB Texture/Image
  入口已实现（B-469）；
- 真实显示器亮度/色彩测量明确不做（B-585）；tone mapping 和
  color-representation 扩展仍待补。

## 8. 布局、碰撞检测与溢出

已实现 `src/ui/detail/ui/layout.*`：

- `layout::flow`：行/列方向，支持 padding、gap、cross gap、自动换行；
- 每项支持 preferred size、min/max、grow/shrink、交叉轴 stretch；
- 交叉轴支持 start/center/end 对齐；
- 主轴支持 `Justify` start/center/end/space_between；`space_between` 只改变
  间距，单项与 start 相同；每行/列独立处理，溢出时没有剩余空间可分配；
- `layout::grid`：固定列数或按 `min_cell_width` 自动决定列数，等宽单元、
  行高自适应/固定下限，行内单元不重叠；
- `layout::Breakpoints` / `WidthClass` / `width_class`：按容器内容宽度划分
  compact（< compact_max）、medium、expanded（>= expanded_min），阈值可
  配置；grid 的自动列数与预览的堆叠/并排判断使用该容器宽度语义；
- 排版结果按构造方式保证**不重叠**；单项超过可用空间时仍不重叠，并设置
  `Result::overflow`；
- `layout::overlaps` 和 `layout::find_overlap` 可独立做碰撞检测；
- `layout::snap_to_pixel` 做物理像素边界对齐；
- `layout::with_min_hit_target` 把条目的最小宽高直接提升到逻辑 28px（桌面
  默认）；`layout::with_hit_target` 在交互项上标记目标，由 `flow`/`grid`
  在排版时自动应用；布局测试验证 12×12 条目会提升为 28×28；
- `layout::focus_move` 提供几何焦点导航：next/previous 按结果顺序循环，方向键
  选择方向上最近的矩形并优先交叉轴重叠者；
- `layout::place_floating` 提供浮层定位：优先下方、空间不足时翻到上方、沿
  交叉轴平移并夹在 bounds 内，期望尺寸超过 bounds 时收缩；tooltip 和新的
  锚点式 `Ui::set_popover(anchor, desired, ...)` 使用它，窗口安全边距为 8px；
- `Ui::debug_layout` 提供布局调试覆盖层：绘制每个项矩形、重叠交集、
  被当前 clip 裁剪或超出 bounds 的项，以及当前 clip 与 overflow bounds；
  不消费输入并遵守当前裁剪；`ui.layout` 另有 wrapped flow 与 grid 的完整
  矩形/内容尺寸/overflow 黄金快照；flow 的内容尺寸现包含 cross gap。
- 测试覆盖：换行、窄宽容器、grow/shrink、约束、padding、溢出、列方向、
  grow 后换行、交叉轴对齐、自适应网格/固定列数/行高、碰撞检测和
  1x/1.25x/1.5x/2x 吸附、最小命中目标与焦点导航几何。

后续仍需补：

- 28px 默认命中目标可通过 `with_hit_target(item, target)` 传入 44×44 等更宽
  目标；按输入类型自动切换的触控策略尚未接入；焦点环/键盘导航接入控件层；

## 9. 自适应 / 响应式

当前通过 `wrap` + min/max + grow/shrink 实现容器宽度/高度变化时的自动重排，
测试覆盖多个容器宽度下从单行变为多行、换行后重新分配增长空间，且始终保持
不重叠并给出溢出标志。`layout::Breakpoints`/`width_class` 提供容器宽度
分类，grid 按 `min_cell_width` 自动选列，预览用断点切换堆叠/并排；后续按
奇门/issue 需求扩展更细的容器查询语义，
不预先冻结公开 API 形状。

内部预览已改为自适应布局：窗口宽度足够时两个主题面板并排，`--width 900`
时面板由网格自动变成上下两行，窗口高度同步从 680 增加到 1262；实测退出码
0，窗口物理边界 900×1262，控件与文本无重叠。截图见
[`images/stage2-ui-adaptive-narrow.png`](../images/stage2-ui-adaptive-narrow.png)。

## 10. Agent 补充的基础项

1. **最小命中目标与可达性**：布局提供 `with_min_hit_target` 直接提升下限，
   以及 `with_hit_target` 让 `flow`/`grid` 对标记过的交互项自动应用 28px
   默认约束，也可传入 44×44 等更宽目标；指针 hover/press 仍以逻辑坐标
   命中，和布局矩形一致。
2. **焦点导航**：`layout::focus_move` 提供几何导航，Ui 已接入基础 Tab/方向
   导航、Enter/Space 激活、指针聚焦、焦点环、模态焦点恢复、裁剪项过滤、
   滚动内容自动滚动与 tabs/segmented roving focus；popover 已有可选焦点
   陷阱；菜单已接入同一套 popup 焦点停靠点（打开聚焦首项、Up/Down 线性
   循环、Home/End、Enter/Space 激活、Tab 关闭并移出）；模态已接入同一套
   modal 焦点停靠点（打开聚焦首个 body 控制、confirm 初始聚焦 OK、Tab
   循环、方向键/Enter/Space 统一、通用模态焦点环）；popover/菜单/模态关闭
   均恢复原焦点，剩余菜单 ARIA 细节见当前边界。
3. **输入一致性**：指针、滚轮、键盘、IME、剪贴板事件与布局使用同一套逻辑
   坐标系；scale 变化后无需重写事件路径；双击/多击状态由 Ui 与公共 core
   指针事件按相同阈值派生。
4. **动画与减弱动效**：保留 spring/cubic-bezier；所有自绘元素改变渲染状态
   （阴影、透明度、颜色、缩放、几何/显隐）时默认走 `Ui::appearance` /
   `Ui::appearance_color`：`pace::steady`（175ms）+ `ease::standard`，
   首次调用直接取目标、后续从当前值续接，`theme.motion` 缩放，`motion=0`
   立即完成；不硬切。阴影开关的透明度/模糊/偏移就是按该路径过渡。
   `core/system_appearance` 读取 XDG portal `reduced-motion`，
   `AppearanceWatcher` 订阅 SettingChanged，内部预览启动时和运行时都映射到
   主题。
5. **对比度与状态**：hover/press/focus/disabled 状态在 Paper/Obsidian 两套
   主题中可区分；`high_contrast_theme` 增强次级文字、边框、焦点环和细线
   alpha，portal `contrast=1` 时由预览启动读取与 SettingChanged 热切换应用。
6. **文本与国际化**：CJK 换行、省略号、裁剪与键盘编辑；布局不以假定的
   字符宽度定位；`Ui::set_translator` / `translate` 提供应用注入的文案翻译
   钩子，内置 `More`/`Close`/`Cancel` 接入，空译与异常回退原键；内部
   `i18n::Locale`/`i18n::Catalog` 提供环境 locale 选择、BCP 47 归一与
  子标签回退、`[locale]` 段消息目录、ICU MessageFormat 复数/文本/数字/
  日期参数，以及 `format_number`/`format_date`；catalog 可包装为
   `Ui::Translator`；公开 `libliui_ui` 已通过 C ABI/C++26 封装暴露
   locale/catalog、MessageFormat、数字/日期格式与稳定错误码；
7. **确定性测试**：逻辑布局无 GPU、可在 headless 下运行；真实 Wayland/
   HiDPI/输入测试可重复。
8. **调试能力**：重叠/溢出检测、`Ui::debug_layout`/`Ui::debug_scroll`
   调试覆盖层；公开的渲染统计接口当前未提供。
9. **无障碍语义节点**：`Ui::set_accessibility_enabled(true)` 后每帧生成
   `AccessibleNode` 列表（id、parent、AT-SPI 风格角色名、名称、值、矩形、
   focused/focus-visible、disabled、focusable、checked/selected、numeric、
   description/help_text、has_text/text_editable/text_caret/text_anchor/
   text_rects），`Ui::accessibility_window` 生成窗口节点（role window +
   active 状态）并把本帧控件挂为其子节点；覆盖
  按钮/图标按钮/标签/文本块/chip/link/toggle/slider/text_box/text_area/
   tabs 与菜单；secret 文本不暴露值；dialog（confirm 标题可作名称）包含
   关闭/body 子节点，菜单容器包含菜单项，tab list 包含 page tab；
   segmented 暴露 grouping/radio_button，scroll 容器暴露 scroll_pane 并
  包含滚动内容；内部 `libliui_ui_atspi` 可注册到 accessibility bus 并发布
  该语义树（预览 `--atspi` 启用），支持稳定对象路径、查询以及
   `ChildrenChanged`/`StateChanged`/`Focus` 事件，并提供 Component 的矩形、
   坐标、命中与图层查询、PropertyChange（name/role/parent/value/description/
   help-text）以及
   Action 接口（DoAction 转为 Ui 激活请求）；滑块节点还带 numeric 语义
   （0–100、步长 1）并声明 Value，CurrentValue 写入经 value_fd 队列交给
   `Ui::request_value`；节点 Description/HelpText 可由 helper 写入，按钮在
  label 与 tip 同时存在时把 tip 作为描述，文本框把 shortcut 作为 help text；
   Text 查询接口提供 CharacterCount/CaretOffset、GetText、
  GetCharacterAtOffset、GetStringAtOffset、GetTextBefore/At/AfterOffset、
   GetNSelections/GetSelection 与空属性；Text 光标/选区修改经
  text_selection_fd 队列交给 `Ui::request_text_selection`，下一帧应用到
  文本框/文本域；Text ScrollSubstringTo/ToPoint 经 `text_scroll_fd` 队列到
  `Ui::request_text_scroll`，下一帧由 text_box 调整水平滚动、text_area
  调整垂直滚动；ToPoint 支持窗口与父节点坐标，screen 坐标因缺少全局窗口
  位置返回 false；只作用于文本控件内部，不滚动外层容器；没有 text_rects
  时几何回退到节点矩形近似；
  应用还导出 `/org/a11y/atspi/cache`（version 2）：GetItems 批量返回节点项，
  快照增删发 AddAccessible/RemoveAccessible，首次快照发 Ready；
  Accessible.GetState 与 Cache 项状态使用两个 uint32 位掩码字；libatspi
  GObject 客户端可枚举 desktop/应用并遍历树；label、label_block、text_box
  与 text_area 还会写入 `text_rects`，GetCharacterExtents/GetRangeExtents/
  GetOffsetAtPoint 优先使用实际排版盒；GetBoundedRanges 使用这些盒子和
  NONE/MIN/MAX/BOTH 裁剪类型；label/label_block 的隐藏和截断字符会清空
  对应 text_rects，投影几何查询此时返回空盒而不回退；text_box/text_area
  在有 IME preedit 时用 rendered 文本排版并映射回节点文本码点。真实 Orca
  51.2 已验证：识别 active window，`PresentTitle` 和 flat-review `SayAll`
  读取窗口标题、按钮、输入框值和正文；入口
  `tests/integration/orca_screen_reader.sh`。

## 11. 当前边界

- 这些能力先落在内部通用实现中，并通过测试/预览验证；
- 公开 `libliui_ui` 目标已建立并冻结本地化、主题 token、纯几何布局、Canvas
  与 Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/
  Spinner/Skeleton/Menu/Tooltip/Toast/Dialog 子集（见 DECISIONS A-22、B-17、
  B-112、B-115、B-117、B-119、B-120、B-121、B-122、B-123、B-124、B-125、
  B-126、B-127、B-128、B-129、B-130、B-131、B-132、B-134、B-137、B-138、
  B-143）；
  当前内部控件均已提供 draw-only 公开子集，另有 `TextEdit`、`TextLayout`、
  `DocumentFlow` 和可选 `FilePicker` 等显式有状态控制器；交互/无障碍边界
  见 [`PUBLIC-UI-CONTRACT.md`](../PUBLIC-UI-CONTRACT.md)，v0.1 ABI 已冻结；
  公开 `libliui_ui_public_demo` 使用公开 UI Canvas/Button/Theme/Locale；
- 当前公开稳定边界是 core 的窗口、Canvas、输入/IME、cursor、剪贴板、图标
  接口，以及 `libliui_ui` 的本地化、主题、布局、Canvas 与
  Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/
  Spinner/Skeleton/Menu/Tooltip/Toast/Dialog API，以及 TextEdit/TextLayout/
  DocumentFlow 与可选 UI 模块的公开边界。
- 公开布局子集仅包含不依赖 GPU/文字测量的纯几何算法：flow、grid、宽度
  分类、浮层定位、像素吸附、重叠判定与最小命中目标；`hit_target` 沿用
  28 逻辑像素默认值，带测量回调的 `flow_measured`/`grid_measured` 仍在
  内部，待公开控件 API 时再设计测量边界。
- 公开 UI Canvas 是 `libliui_core_canvas` 的非拥有视图，增加主题文本角色
  （numeral/display/title/heading/lead/body/label/caption/micro，按
  `font_size/14` 缩放）、主题颜色 token、填充/描边、焦点环、分隔线、图标和
  文本测量；其余 core Canvas 原语仍通过 `Canvas::base()` 使用。焦点环复用
  theme 的 focus ring 颜色/宽度/偏移与圆角规则。
- 公开 core Canvas 提供 `text_metrics`（ascent/descent/line_height），公开 UI
  Button 用它做垂直居中；Button 子集只负责绘制/测量，不包含输入状态机或
  无障碍语义，交互与可访问性仍由应用/后续控件层负责。
- 公开 core Canvas 支持从预乘 RGBA8 像素创建持久纹理，并以圆角、着色、
  旋转绘制；纹理必须在所属应用销毁前释放；
- 公开 Toggle 绘制/测量子集使用主题 accent/fill 作为轨道、white/on_accent
  作为旋钮、focus ring 复用主题规则；默认 28 px、宽 1.75 倍；同样不包含
  点击切换或无障碍语义。
- 公开 Slider 绘制/测量子集使用归一化 value、可配置 width/height、轨道
  press/fill、填充 accent/text、白色/tint 旋钮与主题焦点环；同样只负责
  绘制/测量，不包含拖动/键盘状态机或无障碍语义。
- 公开 Chip 绘制/测量子集使用 label/lead/trail SVG 图标、selected 的 accent
  tint、主题 text/text_dim/faint 前景与焦点环；同样只负责绘制/测量。
- 公开 Checkbox 绘制/测量子集使用 18px 方框、check SVG 图标、可选 label、
  checked 的 accent 填充与主题焦点环；同样只负责绘制/测量。
- 公开 TextField 绘制/测量子集使用 value/placeholder/icon/shortcut/secret，
  label 角色文本、faint 占位符/快捷键、focus 时 accent 描边与焦点环，并对
  value 做 clip；仅绘制/测量，不包含文本编辑/光标/输入法语义。
- 公开 Link 绘制/测量子集使用 label + 可选 text role/color token，hover 时
  改用 text 颜色并绘制下划线、focus 时焦点环；高度取文本行高，禁用用 faint。
- 公开 Tabs 绘制/测量子集使用 label 数组、固定 16px gap、selected 下划线和
  hover/disabled 文本颜色；超出 rect 时 clip；不含点击/键盘/溢出菜单语义。
- 公开 Segmented 绘制/测量子集使用 label 数组、equal/proportional 布局、
  selected 滑块、hover/disabled 文本颜色、clip 与 selected cell 焦点环；
  不含点击/roving/动画语义。
- 公开 Spinner/Skeleton 只做绘制：Spinner 使用公开 UI Canvas 主题色 arc 与
  phase 参数，Skeleton 使用主题色静态填充；不公开内部 shader 动画、时间驱动
  或无障碍语义。
- 公开 Menu 只做绘制：label/icon 并行数组与 disabled/checked/danger/
  separator flags，hover/focused 行高亮、check 图标与焦点环；不包含弹出
  定位、键盘/子菜单/溢出或无障碍语义。
- 公开 Tooltip/Toast 只做绘制：提示气泡与通知卡片、图标/error 色、文本
  clip；不含延迟/淡入淡出、动作按钮、堆叠/定时或无障碍语义。
- 公开 Dialog 只做绘制：400px 固定宽度测量、标题、显式换行 detail、primary
  action/ghost cancel 按钮、阴影与 clip；detail 不自动换行，不含事件/焦点。
- 公开 TextArea 只做绘制：显式换行多行文本、placeholder、hover/focus/
  disabled、fixed width/行数高度测量、文本 clip 与焦点环；不含自动换行、
  光标/选择/编辑/IME。
- 公开 Select 只做触发按钮绘制：value/placeholder、hover/focus/disabled、
  chevron-down、测量、文本 clip 与焦点环；不含弹出列表、选择事件或键盘
  roving 语义。
- 公开 Label 只做文本绘制：role/theme color、左/中/右对齐、显式换行、
  测量与 clip；不含自动换行、截断或无障碍语义。
- 公开 Scrollbar 只做绘制：垂直/水平、value/extent、hover/dragging/
  disabled、轨道与滑块几何、最小滑块 24px；不含 wheel/drag 输入或滚动
  行为。
- 公开 Progress 只做确定值绘制：value 钳制 [0,1]、默认 240×8、轨道 LINE、
  填充 ACCENT/disabled FAINT；不含不确定动画、aria 或输入语义。
- 公开 Badge 只做绘制：neutral LINE/text_dim、accent ACCENT/on_accent、
  danger DANGER/on_accent，固定 20px 高、label width+16px、micro 文本居中
  与 clip；不含图标、交互或无障碍语义。
- 公开 Radio 只做绘制：18px 圆形、checked 内点、hover/pressed/focus/
  disabled、label 与 focus ring；不含组互斥/键盘选择或无障碍语义。
- 公开 Avatar 只做绘制：圆形背景、短 label 居中、neutral/accent/danger
  tone、默认 32px；不含图片/在线状态/无障碍语义。
- 公开 Banner 只做绘制：可选 title/message/icon、tone 图标颜色、显式换行、
  360px 宽 ELEVATED/SURFACE_EDGE 卡片；不含动作按钮、关闭或事件语义。
- 公开 Icon 只做绘制：内置图标 name、size（默认 20px）、theme color；
  不含状态/交互或无障碍语义。
- 公开 IconButton 只做绘制：active/hover/pressed/focus/disabled、可设
  size/icon_size（默认 36/18px）、圆角背景与焦点环；不含事件/无障碍语义；
- 公开 NumberInput 只做绘制：减/加按钮、value/min/max/step/decimals/
  suffix、hover/focused/disabled 与边界禁用；不含文本编辑/步进事件；
- 公开 Stepper 只做绘制：已完成/当前/未来节点、check/数字、连接线与标签；
  不含事件/无障碍语义；
- 公开 ProgressRing 只做确定值绘制：value 钳制、默认 64px/4px、LINE
  轨道、ACCENT/FAINT 前景；不含不确定动画；
- 公开 Rating 只做绘制：star-fill/star、value/maximum、ACCENT/TEXT_DIM/
  FAINT、hover/focused/disabled 与焦点环；不含点击/键盘处理；
- 公开 ColorSwatch 只做绘制：sRGB 填充、selected/hovered/focused/disabled
  与焦点环；不含取色/点击处理；
- 公开 Card 只做绘制：title/message/footer/icon、显式换行、width 可设与
  ELEVATED 内联卡片；不含定位/操作/点击语义；
- 公开 Timeline 只做绘制：time/title/body、active/disabled、连接线/圆点；
  不含交互/无障碍语义；
- 公开 TreeView 只做绘制：depth 缩进、has-children/expanded chevron、
  label/detail/icon、selected/disabled、hover/focused 与 40px 行高；
  不含折叠/事件/无障碍语义；
- 公开 RangeSlider 只做绘制：low/high、min/max、区间高亮、双滑块、
  hover/focused/disabled 与焦点环；不含拖拽/键盘处理；
- 公开 MenuButton 只做绘制：Button + 尾部 chevron、label/icon、
  kind/state、hover/pressed/focus/disabled；不含菜单打开/选择事件；
- 公开 ColorPalette 只做绘制：sRGB 色块网格、columns、selected/hovered/
  focused 与焦点环；不含取色/点击处理；
- 公开 MenuBar 只做绘制：条目、selected/open、hovered/focused、disabled、
  SURFACE 顶栏与焦点环；不含菜单打开/选择事件；
- 公开 SplitButton 只做绘制：主操作区/箭头区独立 state、分隔线与 chevron；
  不含菜单/点击事件；
- 公开 StatusBar 只做绘制：左右可选文本、SURFACE 条、底部分隔线与测量；
  不含进度/交互语义；
- 公开 AppBar 只做绘制：title/subtitle、leading/trailing icon、可设高度、
  底部边框与内容测量；不含动作/事件；
- 公开 SearchField 只做绘制：搜索图标、value/placeholder、清除图标、
  hover/focused/disabled 与焦点描边；不含编辑/清除事件；
- 公开 ScrollArea 只做绘制：内容回调、viewport 裁切、纵横 scrollbar 与
  偏移钳制；不含滚轮/拖拽/焦点事件；
- 公开 Image 只做绘制：core 纹理、默认纹理尺寸、圆角与着色；不含解码/
  源矩形/命中测试；
- 公开 CalendarGrid 只做绘制：7 列月网格、公历/农历双行标签、
  today/selected/disabled、周起始日；不含月份切换/选择事件；
- 公开 PillarStrip 只做绘制：1..5 柱标题 + 两字竖排，供四柱/五柱显示；
- 公开主题追加 wood/fire/earth/metal/water 五行文字色 token；PillarStrip
  每柱可选两个字符颜色 token，旧 struct_size 仍回退为 text 色；
- core Canvas 追加文本超采样开关（1..4×）；只作用于文字 glyph，默认关闭/1×；
- `libliui_shadow` 是 core Canvas 的共享阴影描述；文字用 `draw_text_shadow`，纹理用 `draw_texture_shadow`，renderer 共享 mask-shadow primitive；默认关闭；
- 公开 Button 默认外观再加立体层次：轻阴影、上下渐变和内描边；hover/pressed/focus/disabled 语义不变；
- 公开 Button 语义变体追加 `tonal`（强调色着色背景）与 `danger`（危险动作）；
  `SplitButton` / `MenuButton` 的 kind 校验与配色同步；C++ 快速入口直接使用；
- 公开 Select 默认外观同步立体层次：轻阴影、上下渐变和内描边；hover/focused/disabled 语义不变；
- 公开 DateTimePicker 只做绘制：年/月/日/时/分五段 select 样式、单字段
  焦点与 disabled；测量按字体/主题计算字段宽度（自适应、避免截断），并
  提供 `field_rect` 查询供下拉弹层/无障碍定位；弹层编辑与选中事件仍由
  App 持有；
- 公开 List 只做绘制：每行 label/detail/icon、selected/disabled、
  hovered/focused、48px 行高与 ELEVATED 卡片；不含选择/滚动事件；
- 公开 Table 只做绘制：表头/列宽/行主文本、hovered/focused/selected 行、
  32px 表头 + 36px 行高、列内 clip 与 ELEVATED 卡片；不含排序/编辑/滚动；
- 公开 Breadcrumb 只做绘制：标签/分隔符、当前项 accent 与 hovered 项；
- 公开 Pagination 只做绘制：前后按钮、当前页/总页文本、边界禁用与
  hovered/focused 按钮；不含点击事件；
- 公开 Accordion 只做绘制：折叠分组、expanded/disabled、chevron、
  hovered/focused、显式换行正文与 ELEVATED 卡片；不含点击事件；
- 公开 Popover 只做绘制：title/message/icon、显式换行、宽度可设与
  ELEVATED 浮层卡片；定位/箭头/关闭由调用方负责；
- 公开 `ui::TextEdit` 是例外于 draw-only 的有状态控制器：C ABI 管理文本、
  grapheme 选区、撤销/重做、IME preedit 与按键回退，公共 core 字素边界
  API 提供相同的 UAX #29 语义；自身不含视觉换行、滚动、主题、窗口或键位
  映射。视觉布局、光标和选区几何由独立的离屏 `ui::TextLayout` 提供：它
  读取编辑状态与 IME preedit，支持 bidi 亲和，但不绘制、不保存滚动/焦点
  状态；景的多行输入框已改用该控制器；
- 公开 `ui::DocumentFlow` 同样是状态化交互控制器：它管理多条目文档流的
  高度/偏移缓存、viewport/scroll、pointer hit 和跨条目 selection/drag
  状态，文档内容由调用方通过回调提供；不拥有文本、不绘制，也不处理焦点、
  键盘或剪贴板；
- 可选 `libliui_ui_file_picker` 提供公共 UI 内的自绘文件选择器：支持打开
  多选、保存、选择目录、路径/过滤/文件名输入、懒加载目录树和键盘/IME
  文本输入；应用负责绘制矩形和事件转发，不打开独立窗口、不接入 XDG
  portal，也不处理 flatpak Document portal 授权；
- 公开 `libliui_ui_event_*` 提供通用事件信封、目标回调和按调用方顺序分发；
  `TextEdit` 适配器处理 text-input 与可打印键文本回退（不新增特殊键映射），
  可选 `FilePicker` 适配器转发全部三类事件；焦点、目标选择、指针捕获、
  Tab 遍历和浮层仍由应用/World 持有；
- 可选 `libliui_ui_calendar`（tyme 集成）：公历/农历、月网格数据、四柱/
  五柱（含刻柱）、独立农历月网格、年上取月/日上取时/时上取刻候选、
  日级黄历数据、黄历卡片与九宫八卦扩展计算钩子；依赖 tyme，关闭开关时
  基础 UI 不受影响。
  详细设计与未验证项见 [`TRADITIONAL-CALENDAR.md`](../TRADITIONAL-CALENDAR.md)。
