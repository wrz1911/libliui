# 基础 UI 长期目标

> 状态：主清单已完成；硬件手动验证、Windows 与公开 UI 交互/无障碍等
> 延后项见文末 TODO。这些能力属于现有 UI 实现，不因新方向而废弃；它们会
> 继续作为 World/Canvas/Agency 语义的真实应用与验收载体。每轮完成一项后
> 更新本文件、跑构建/测试、提交并推送。

本清单对应 A-22（先做稳基础 UI，再冻结公开 UI ABI）与 B-17；核心与内部
`libliui_ui` 已有能力见 [`UI-FOUNDATION.md`](../UI-FOUNDATION.md)，阶段计划见
[`ROADMAP-2026.md`](ROADMAP-2026.md)。公开 `libliui_ui` 已建立并先冻结本地化/主题/布局/
Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集；当前内部控件均已提供 draw-only 公开子集，交互/无障碍语义列为延后 TODO。

## 1. 测量、布局与控件尺寸

- [x] 完整约束传播与 remeasure：flow 在 grow/shrink/换行分配后把最终主轴尺寸
  再次传给测量回调，重算交叉轴尺寸（单行压缩文本高度）；行/列方向均覆盖；
- [x] 所有交互控件提供统一测量与默认尺寸：button/chip/icon button/toggle/
  slider/tabs/segmented/text_box/text_area；label/link 复用 measure_text；
- [x] 行高进入 theme token：`field_line_ratio` / `area_line_ratio` 统一用于
  文本框与文本域测量/绘制，控件内不再散落 1.4/1.55 系数；
- [x] 交互项通过布局约束自动强制最小命中目标：`Item::hit_target` /
  `with_hit_target` 标记后由 flow/grid 及测量版本并入 28×28 最小约束，
  非交互内容不受影响；
- [x] 主轴 `justify`/`space-between`（行/列，逐行处理，溢出时不分配剩余空间）；
- [x] 断点/容器宽度分类：`layout::Breakpoints` + `width_class` 按容器内容
  宽度分 compact/medium/expanded，阈值可配置；grid 自适应列数与预览堆叠
  判断使用该语义；
- [x] 文本省略与多行高度：`Ui::label_block` 按 rect 可用宽度/高度与
  `max_lines` 决定可见行，溢出时在最后一行追加省略号并返回可见行数/截断
  标志；确认模态详情使用它并按行数调整高度；
- [x] 布局调试覆盖层与黄金测试：`Ui::debug_layout` 绘制项矩形、重叠交集、
  被裁剪/越界项、当前 clip 与溢出 bounds；`ui.layout` 对 flow/grid 比较
  完整矩形/内容尺寸/overflow 黄金快照；flow 的 `content_*` 计入 cross gap；

## 2. 焦点、键盘与无障碍

- [x] focus-trapped popover：`set_popover(..., focus_trap=true)` 让浮层内
  可聚焦控件进入键盘焦点链，Tab/Shift-Tab 在浮层内循环，Enter/Space 激活，
  打开时聚焦首个停靠点，关闭后恢复原焦点与焦点可见性；
- [x] 菜单、popover、模态关闭后的焦点恢复语义：打开时保存焦点与可见性，
  关闭时恢复；
- [x] 菜单焦点模型接入 Ui popup 焦点停靠点：打开时聚焦首个可聚焦菜单项，
  Up/Down 线性循环（跳过无 action 且未标 disabled 的 label-only 项），
  Home/End 到首尾，
  Enter/Space 走统一激活路径；Tab 关闭菜单并把焦点交回 base 继续，
  Escape/外部点击/动作选择关闭并恢复打开前的焦点与可见性；
- [x] 模态焦点作用域：modal 层焦点停靠点形成作用域，打开聚焦首个 body
  控制（无 body 控制时回落关闭按钮），confirm 初始聚焦默认 OK；Tab/
  Shift-Tab 在模态停靠点内循环，方向键几何导航、Enter/Space 走统一激活，
  通用焦点环按 focus-visible 绘制；Escape、背景点击或关闭按钮关闭并恢复
  打开前焦点与可见性；
- [x] 菜单 ARIA 细节：`MenuItem::disabled` 项进入焦点链但不可激活，label-only
  项不进入焦点链；可打印文本键按 label 前缀循环匹配（ASCII 大小写不敏感，
  UTF-8 字节前缀精确）；
- [x] 菜单子菜单 Left/Right 与嵌套菜单：`MenuItem::children` 递归定义子菜单，
  Ui 维护 `MenuLevel` 栈；每层有独立滚动/无障碍节点与焦点层级，焦点作用域
  只包含当前最深菜单；Right/Enter 打开、Left 返回父项、Tab 关闭整层，
  Up/Down/Home/End/typeahead 只作用于当前层；指针点击父项打开子菜单、
  点击叶子执行动作；关闭恢复打开前焦点；
- [x] radiogroup/roving focus：tabs/segmented 单一 Tab 停靠点、方向键/Home/End、
  鼠标点击聚焦；
- [x] 默认按钮、取消语义与 Enter/Escape：base 层 `default_button` / `cancel_button`；
  焦点激活动作优先，文本框内 Enter 留给编辑，Escape 在无菜单/模态接管时触发取消；
- [x] 嵌套滚动容器逐层自动滚动（焦点进入时按完整滚动链调整各层偏移）；
- [x] 已失效焦点停靠点的持久清理：聚焦控件不再登记时，帧结束清除
  focus/focus-visible；
- [x] 自定义绘制控件读取 `focus-visible` 状态与焦点环样式 token；
- [x] 系统减弱动效、高对比度：启动时读取 XDG portal Settings 的
  `reduced-motion` / `contrast`（ReadOne，回退 Read），映射为
  `Theme::motion=0` 与 `high_contrast_theme`；
- [x] portal SettingChanged 运行时订阅与主题热切换：`AppearanceWatcher` 把
  sd-bus 连接到现有 Loop，匹配 portal 的 `SettingChanged`（ssv），仅对
  `org.freedesktop.appearance` 的 reduced-motion/contrast 变化回调；预览回调
  重建明暗主题并请求重绘；重复值与无关 key 被忽略；
- [x] 无障碍语义节点基础：`Ui::set_accessibility_enabled` 启用逐帧
  `AccessibleNode`（id、角色、名称、值、矩形、focused/focus-visible、
  disabled、focusable、checked/selected），角色名按 AT-SPI 风格映射；
  覆盖 button/icon_button/label/label_block/chip/link/toggle/slider/
  text_box/text_area/tabs（tab list + tab）/menu 容器与菜单项，secret
  文本不暴露 value；
- [x] 无障碍语义层级：`AccessibleNode` 增加 parent；draw_modal 注册可命名的
  dialog 节点（open_modal/confirm 传入名称），关闭按钮与 body 子节点归入
  dialog；菜单容器包裹菜单项；tab list 包裹 page tab 与其溢出按钮；
- [x] 无障碍语义补全：segmented 暴露 grouping 容器与 radio_button
  （selected）；begin_scroll/end_scroll 注册 scroll_pane，滚动内容归入其
  parent；
- [x] AT-SPI D-Bus 桥接基础：内部 `libliui_ui_atspi` 用 sd-bus 连接
  accessibility bus，`org.a11y.atspi.Socket.Embed` 注册到 registry，导出
  根与语义节点的 `org.a11y.atspi.Accessible` 查询（根另有 Application 与
  Socket 握手方法），覆盖名称/角色/状态与父子关系；预览 `--atspi` 逐帧发布
  `Ui::accessibility()`；`tests/integration/atspi_bridge.sh` 在
  `dbus-run-session` 下验证注册、树、属性与角色/状态；
- [x] AT-SPI 稳定对象路径与结构/焦点/状态事件：非零 id 的节点稳定为
  `i<hex>`，id 0 节点按角色、父、名称和值派生 `l<hex>` 路径；`update` 对比
  前后快照并发出 `ChildrenChanged`（add/remove）、`StateChanged` 与
  `Focus` 事件；集成测试验证事件接口、参数、子节点引用与标签路径稳定性；
- [x] AT-SPI Component 接口：节点声明 Component，支持 GetExtents、
  GetPosition、GetSize、Contains、GetLayer 与 GetAccessibleAtPoint；
  窗口与父坐标换算，屏幕坐标暂按窗口原点处理；`GrabFocus`、写入方法与
  `ScrollTo*` 返回 false；
- [x] AT-SPI Action 接口：button/link/radio/page_tab/menu_item 暴露 click，
  toggle/check_box/switch 暴露 toggle；NActions/GetActions/DoAction 可用，
  DoAction 校验后把 Ui 控件 id 写入 activation_fd 队列，预览监听该 fd 并
  通过 `Ui::request_activate` 在下一帧激活；根与非可操作节点不声明 Action；
- [x] AT-SPI 属性变更事件：稳定路径节点产生 `org.a11y.atspi.Event.Object` /
  `PropertyChange`，`accessible-name` 为 string variant、`accessible-role`
  为新角色编号的 uint32 variant、`accessible-parent` 为新父路径的 `(so)`
  variant；测试覆盖 name/role/reparent 与结构事件组合；
- [x] AT-SPI Value 接口：滑块语义节点带 numeric 值（0–100、步长 1，文本
  为百分比字符串）；节点 GetInterfaces 声明 Value，提供 MinimumValue/
  MaximumValue/MinimumIncrement/CurrentValue/Text；CurrentValue 写入经
  value_fd 队列归一化到 [0,1] 并交给 `Ui::request_value`，下一帧滑块消费；
  numeric 变化产生 accessible-value（double）PropertyChange；
- [x] AT-SPI Description/HelpText：`AccessibleNode` 增加 description/help_text；
  `Description`/`HelpText` 属性返回节点文本；变更产生
  accessible-description / accessible-help-text（string）PropertyChange；
  同时有 label 与 tooltip 的按钮把 tooltip 作为描述，文本框把 shortcut 作为
  help text；
- [x] AT-SPI Text 只读查询接口：标签、非 secret 文本框/文本域声明 Text；
  提供 CharacterCount/CaretOffset、GetText、GetCharacterAtOffset、
  GetStringAtOffset、GetTextBefore/At/AfterOffset、GetNSelections/
  GetSelection 与空属性查询；初版 ScrollSubstring* 返回 false（后续已接入
  滚动请求）；初版几何按节点矩形和字符数近似，未反映多行布局；
- [x] AT-SPI Text 编辑请求：SetCaretOffset/SetSelection/AddSelection/
  RemoveSelection 校验可编辑性与单选区状态后，经 text_selection_fd 队列
  进入 `Ui::request_text_selection`，下一帧写入文本框/文本域的 caret/anchor；
  遵循 GTK 式单选区语义（AddSelection 需无选区，SetSelection 需已有选区，
  RemoveSelection 折叠到选区末端）；
- [x] AT-SPI Cache 与状态编码：应用导出 `/org/a11y/atspi/cache`，version=2；
  GetItems 批量返回节点引用、索引、子节点数、接口、名称、角色、描述和状态；
  节点增删发 AddAccessible/RemoveAccessible，首次快照发 Ready；
  Accessible.GetState 与 Cache 项状态改为两个 uint32 位掩码字（修正原先的
  状态 ID 列表编码）；libatspi GObject 客户端可枚举 desktop/应用并遍历树；
- [x] AT-SPI Text 字符/范围/点几何：`AccessibleNode` 增加 `text_rects`
  （每个码点的窗口坐标盒）；label/label_block/text_box/text_area 从实际
  shaping、换行与滚动位置写入；`text_caret::x_positions` 批量求每行码点
  边界 x；GetCharacterExtents/GetRangeExtents/GetOffsetAtPoint 使用精确
  盒子，节点没有几何时回退到节点矩形近似；
- [x] AT-SPI Text GetBoundedRanges：基于 `text_rects` 与
  NONE/MIN/MAX/BOTH 裁剪类型返回连续的 (start,end,content,variant=0)
  范围；无几何或空盒时跳过字符；
- [x] AT-SPI Text 隐藏/截断几何：label 超宽时按 text_shaped 的省略号
  预留与 cluster 截断点清空隐藏码点盒；label_block 只写可见行，截断末行
  计入其追加省略号宽度后再裁剪；几何存在但字符盒为空时，
  GetCharacterExtents/GetRangeExtents 返回空盒而不是回退到整块近似；
- [x] AT-SPI Text 预编辑几何：节点文本保持应用文本；text_box/text_area
  以含 IME preedit 的 rendered text 排版，把 rendered 码点映射回节点码点，
  preedit-only 码点无节点盒，从而让节点字符位置反映 preedit 插入/换行；
- [x] AT-SPI Text ScrollSubstringTo/ToPoint：经 `text_scroll_fd` 队列进入
  `Ui::request_text_scroll`；text_box 按 start/end 字符范围调整内部水平
  滚动，text_area 调整内部垂直滚动；ToPoint 使用窗口/父节点坐标换算后的
  目标点（screen 坐标返回 false）；只滚动文本控件内部，不滚外层容器；
- [x] 真实屏幕阅读器端到端：Orca 51.2 在 KWin 虚拟会话中识别
  `libliui preview` 应用；语义树提供 `role=window` + ACTIVE/SHOWING 状态，
  application root 的父引用为 `org.a11y.atspi.Registry` 桌面根；Orca
  `PresentTitle` 与 flat-review `SayAll` 生成窗口标题、按钮、输入框值和正文
  文本的 `SPEECH OUTPUT`；入口 `tests/integration/orca_screen_reader.sh`；

## 3. 输入状态

- [x] 拖拽阈值：按下后最大位移超过 6 逻辑像素视为拖拽，释放不合成 clicked；
- [x] 指针焦点丢失取消：Input 跟踪按下按钮，`pointer_leave` 时为每个仍按下的
  按钮合成 release 并标记 `cancelled`；公开 C/C++ 指针事件透传；
- [x] 显式指针约束基础：绑定 `zwp_pointer_constraints_v1` 与
  `zwp_relative_pointer_manager_v1`；公开 `set_pointer_constraint`
  （NONE/CONFINED/LOCKED）、locked/unlocked/confined/unconfined 回调和
  `relative_motion` 指针事件；跨窗口数据拖拽由 DnD 源/目标覆盖；
- [x] KWin 虚拟 compositor pointer lock/confine 端到端：test-only
  `org_kde_kwin_fake_input` 建立 pointer capability，注入 initial absolute
  与 locked relative motion / confine 边界外与内点，验证 locked/confined
  回调、relative_motion 与 confined 范围内 pointer motion；
- [x] KWin 虚拟 compositor 跨窗口/越界普通拖拽端到端：test-only fake
  input 在窗口 A 内按下后拖到窗口外并覆盖全屏窗口 B，A 通过隐式 grab
  持续收到越界 motion、release 后 leave，随后 B 收到 enter；拖拽期间 B
  不接收 pointer 事件；
- [x] 主选区：绑定 `zwp_primary_selection_device_manager_v1`，提供
  `copy_text_primary` / `request_paste_text_primary`；paste 事件追加 source
  区分 regular/primary；剪贴板独立维护主选区 offer/source；
- [x] 触控核心事件：绑定 `wl_touch`/seat capability，按触点 id 跟踪焦点，
  down/move/up 与逐点 cancel 路由到公开 C/C++ 回调，窗口内容坐标转换；
  注入测试覆盖序列与 cancel；
- [x] UI 层触控映射：`ui::TouchPointer` 将单指触摸转换为左键
  press/move/release（取消不合成点击），第二指中断指针按压并进入双指滚动，
  全部手指抬起后恢复指针；窗口坐标转换由调用方完成；`ui.input` 覆盖
  tap/drag/cancel、同帧 tap 与双指滚动；
- [x] UI 指针/数位板适配器：`ui::PointerInput` 消费指针事件填入
  enter/leave、press/release、滚轮与动作；被取消的 release 不合成点击并
  清除待处理按压；`ui::TabletPointer` 把 proximity、tip、motion、pressure
  映射到同一 FrameInput 字段；预览通过 C++ 回调接入鼠标与数位板；
- [x] KWin 虚拟 compositor 触控路径端到端：测试专用
  `org_kde_kwin_fake_input` 注入 touch down/motion/up，公开 core 窗口接收
  `wl_touch` 序列；
- [x] 数位板 tool 输入（tablet-v2）：绑定 manager/seat，跟踪 tablet/tool，
  tool 事件按 frame 缓冲并统一时间戳，公开 C/C++ 回调携带 tool id/type、
  serial、内容坐标、压力/距离/倾斜/旋转/slider/wheel/button 与鼠标按钮代码；
  对非标准 proximity_in 先向旧 focus 合成 proximity_out；
- [x] 数位板 pad（tablet-v2）：绑定 pad/group/ring/strip/dial，按 pad
  enter/leave 路由到窗口；ring/strip/dial 按 frame 缓冲并共享时间戳，
  公开 C/C++ 回调携带 pad/group/control 索引、按钮、mode、source、ring
  角度、strip 归一位置、dial delta 与 stop；pad removed 时按协议先销毁
  子对象；
- [x] 拖放接收：Clipboard 的 data_device 拖放目标路由到窗口，公开 C/C++
  `drag` 回调提供 enter/motion/leave/drop、窗口内容坐标、enter serial、
  接受的 MIME 与 drop 原始 payload；注册回调即接受 text/uri-list 或文本
  类型，异步读取完成后交付；surface 销毁会取消未完成的交付；
- [x] 拖放源：窗口 `start_drag` 使用当前指针按压的 implicit-grab serial，
  创建单 MIME 数据源；`send` 提供 payload，`cancelled`/`drop_performed`/
  `finished` 经公开 C/C++ `drag_source` 回调；窗口销毁或源取消时清理；
- [x] click count 暴露到公共输入事件：`libliui_core_pointer_event` 与 C++
  `PointerEvent` 追加 `click_count`（左键连续按下 1–4）和 `double_click`；
  仅 press 事件填充，其它事件为 0/false；
- [x] click count 1–4：三击选当前显示行、四击及以上选逻辑段落（以换行分隔，
  不含行尾换行）；单行文本框多击仍全选；
- [x] 点击/焦点/指针模态状态表：整理 active 按压、拖拽、点击、焦点、
  modal/menu/popover 的转换边界；模态/菜单打开及关闭取消当前活动按压，
  避免覆盖层关闭后残留按压命中底层；表见 docs/INPUT-STATE.md；

## 4. 文本语义

- [x] UAX #14 行断：Painter 换行使用 libunibreak 的断行机会，替换旧的
  空白/CJK/开闭标点启发式，断点仍落在 grapheme cluster 边界；
- [x] bidi 级别分析：FriBidi 计算段落基方向、按 level 的 UTF-8 字节 run
  与视觉 run 顺序（无强字符默认 LTR）；混合拉丁/希伯来/数字测试；
- [x] bidi shaping：Shaper 按 level/face 分段，使用 HB 方向 shaping，并按
  视觉 run 顺序组装；同一 level run 内多 face 段按方向排列；
- [x] bidi 编辑映射：按 bidi run 计算光标视觉 x、最近 grapheme 命中与跨 run
  选区高亮；插入光标、上下行 preferred x、鼠标点击与 preedit 下划线均改用
  视觉 run 映射；
- [x] bidi 光标亲和：`CaretAffinity::previous/next` 在 run 边界选择前一或
  后一字符所在 run 的视觉位置，端点回退可用侧；点击命中同时考虑两种亲和，
  `TextEdit` 保存 cursor/anchor 亲和，插入/选区/上下行移动同步；
- [x] bidi 方向键视觉移动：无 Ctrl 的 Left/Right 在视觉 grapheme 序列上
  前进/后退并携带命中侧亲和，Shift 扩展选区；多行在视觉边沿按方向跨到
  相邻行的视觉对边，文本首尾视觉边沿停止；Ctrl 单词移动与无 Shift 的选区
  折叠保持逻辑语义；
- [x] 视觉行边沿跨行移动：当前行视觉边沿按方向跨到相邻行的视觉对边，
  `visual_edge` 对纯 LTR/RTL/混合 bidi 给出边沿字节与亲和；文本首尾视觉
  边沿停止；
- [x] grapheme 边界缓存：≤64 KiB 使用精确内容缓存；超过 64 KiB 时用
  128 位内容指纹 + 长度缓存边界（单线程边界上限 256K）；文本更大或边界
  超限时退化为重新分段；内容变化自动失效；
- [x] 复杂 shaping cluster 内光标基础插值：当多个逻辑边界落在同一个
  HarfBuzz glyph cluster 内时，在其字形跨度内按逻辑字节比例插值；覆盖
  合成 LTR/RTL ligature、真实组合音标和 ZWJ 家庭 grapheme 边界；
- [x] 使用字体 ligature caret 数据精确放置复杂 grapheme 内光标：单字形
  cluster 中有多个 grapheme 边界时，通过 `text::Fonts` 查询 GDEF ligature
  carets（数量与 grapheme 边界一致、位置排序且落在字形跨度内才采用）；
  LTR 按边界升序对应 caret，RTL 按视觉 caret 列表反向对应；缺失或数量
  不符时回退比例插值。`ui.measure` 以 Noto Sans `ffi` 与指定
  Noto Sans Arabic UI 的 RTL 连字覆盖字体 caret 和命中测试。

## 5. 滚动、裁剪与浮层

- [x] 嵌套滚动对滚轮/触控板的逐层传播：按层与深度选择最内层可滚动容器，
  到达边界后向父容器冒泡（双指触控滚动映射见输入状态）；
- [x] 部分被裁剪焦点环：登记焦点停靠点时保存绘制裁剪区，通用焦点环
  按该裁剪区绘制，裁剪区外的环不再显示；
- [x] popover/tooltip 的视口约束与定位：共享 `layout::place_floating`
  （preferred flip、跨轴平移、边界 clamp、超出时收缩）；tooltip 与
  `Ui::set_popover(anchor, desired, ...)` 使用；
- [x] popover 关闭后的焦点恢复：保存打开前焦点与可见性，关闭/取消焦点陷阱
  时恢复；菜单与模态沿用相同的保存/恢复约定，导航选择仍各自实现；
- [x] 滚动调试工具：`Ui::debug_scroll` 对当前帧滚动容器绘制可见区、
  当前/目标偏移线与滚轮目标高亮；不消费输入并遵守当前裁剪；`ui.focus`
  覆盖滚动容器绘制路径；

## 6. 窗口与 HiDPI

- [x] 运行时 scale 动态变化集成测试：KWin 虚拟输出外部切换
  1.0→1.5，验证窗口逻辑宽度 1200→800、宽度分类与网格列 2→1、字形图集
  栅格高度 14→21；入口 tests/integration/runtime_scale.sh；
- [x] 多输出不同 DPI：KWin 虚拟会话创建两个输出并设置 1.0x/1.5x，用
  KWin 脚本把全屏窗口从 Virtual-0 移到 Virtual-1；验证窗口 scale、
  逻辑宽度、布局列数与图集栅格高度随之变化；入口
  tests/integration/multi_output_dpi.sh；
- [x] 1 物理像素 hairline：`Painter::hairline` 按矩形方向取横/竖线，短轴
  约束为恰好 1 个物理像素；菜单分隔线使用，1x/1.25x/1.5x/2x 测试覆盖；
- [x] HDR/宽色域窗口图像描述子集：公开
  `libliui_core_window_set_color_mode` 与异步 color 回调，支持 DEFAULT、
  Windows-scRGB 线性、Windows-BT.2100 PQ 与 Display P3（parametric
  primaries + gamma22）；基于 `wp_color_manager_v1` v3、
  `windows_scrgb`/`windows_bt2100` 特性、`wp_image_description_v1` ready2/
  failed 与 surface image description；KWin 虚拟输出三种内容图像描述模式
  均 applied；
- [x] 输出颜色描述查询：公开 `libliui_core_application_output_count`/
  `output_name`/`query_output_color` 与 C++26 `Application` 封装；解析
  primaries/transfer/luminances/target/ICC 字段并回调；KWin 虚拟输出
  `Virtual-0` ready 且 fields=0x1f7；
- [x] 窗口 preferred color feedback：公开
  `libliui_core_window_query_preferred_color` 与 C++26
  `Window::query_preferred_color`；解析 surface feedback 的 image
  description；KWin 窗口 ready 且 fields=0x1f7；
- [x] 自定义参数化 image description：公开
  `libliui_core_window_set_color_description` 与 C++26
  `Window::set_color_description`；named primaries/transfer + 可选
  primary luminances，KWin custom mode=4 applied；
- [x] ICC image description 创建 API：`libliui_core_window_set_color_icc` 与
  C++26 `Window::set_color_icc`；当前 KWin 6.8.4 未广告 `icc_v2_v4`，返回
  UNSUPPORTED；Weston 15.0.1 已验证成功路径；
- [x] 真实 HDR/宽色域显示器端到端验证：AOC DP-3（10bpc/BT.2020/HDR
  static metadata）在真实 Plasma/KWin 6.8.4 会话启用 HDR/WCG 后，
  scrgb/bt2100/display-p3/custom 四种描述均 applied，输出与 preferred
  查询 fields=0x1f7、primaries=6、transfer=2；测试后恢复 SDR/WCG 关闭；
- [x] 支持 `icc_v2_v4` 的 compositor 上 ICC image description 成功路径
  端到端验证：Weston 15.0.1（Wayland backend 嵌套、GL/lcms、
  `[core] color-management=true`）接受有效 sRGB ICC profile，
  `color mode=5 type=0 cause=0` 回报 applied；KWin 6.8.4 仍不广告该协议；
- [x] app id 与激活 token 的公开接口：`set_app_id` 更新 xdg_toplevel app id
  （反向 DNS 约定），`request_activation` 支持传入 token 或用最近输入 serial
  请求 token，缺少 xdg_activation 时返回 UNSUPPORTED；
- [x] 窗口图标名称：`xdg_toplevel_icon_v1` 按 XDG 图标主题名设置，空字符串
  清除并恢复 compositor 默认图标；缺少协议返回 UNSUPPORTED；
- [x] 像素窗口图标：`set_icon_pixels` 接收方形预乘 ARGB8888 像素，经 wl_shm
  缓冲和 `xdg_toplevel_icon_v1.add_buffer` 设置；icon/buffer 保持到替换或
  窗口销毁；缺少 icon manager 或 wl_shm 时返回 UNSUPPORTED；
- [x] CSD 外观控制：公开 `set_decoration_mode` 请求客户端/服务端装饰，state
  回调/flags 报告有效模式；`set_shadow` 控制 CSD 阴影边距与缩放带；公开
  Canvas `draw_shadow` 供应用在边距内绘制阴影；标题栏内容仍由应用绘制；
- [x] tiled、最大化/全屏恢复测试：`window_state` 验证 maximize→restore
  返回 420×260、fullscreen→restore 返回 420×260；`--wait-tiled` 配合 KWin
  “Window Quick Tile Left”验证 tiled 状态；

## 7. 公开边界、可选模块与工程基础

- [x] 建立公开 `libliui_ui` 共享库、安装导出与 pkg-config；首批提供 C ABI
  与 C++26 本地化封装（locale/catalog、ICU MessageFormat、数字/日期格式），
  使用不透明句柄、结果码与 `libliui_ui_free` 释放约定；
- [x] 公开 `libliui_ui` 主题与公开 Wayland demo：主题 C ABI（light/dark、
  high_contrast、颜色/度量 token）与 C++26 `Theme` 封装；新增
  `libliui_ui_public_demo`，只用公开 core Canvas 与公开 UI Theme/Locale
  绘制并支持点击切换主题；
- [x] 公开 UI 纯几何布局 API：C ABI 与 C++26 适配
  `flow`/`grid`/宽度分类/浮层定位/像素吸附/重叠判定与最小命中目标；
  item/options/result 使用 `struct_size`，flow/grid 结果由调用方数组承载，
  不依赖 GPU 或字体测量；
- [x] 公开 UI Button 控件子集：C ABI `libliui_ui_button_*` 与 C++26
  `ButtonDesc`/`measure_button`/`draw_button`，支持 primary/secondary/ghost、
  hover/pressed/focus/disabled 状态、图标与按钮文本垂直度量；
- [x] 公开 UI Toggle 控件子集：C ABI `libliui_ui_toggle_*` 与 C++26
  `ToggleDesc`/`measure_toggle`/`draw_toggle`，支持 on/off、hover/pressed/
  focus/disabled、28px 默认高度与 1.75 倍宽度；
- [x] 公开 UI Slider 控件子集：C ABI `libliui_ui_slider_*` 与 C++26
  `SliderDesc`/`measure_slider`/`draw_slider`，value 归一化，支持 hover/
  pressed/focus/disabled、accent/非 accent、默认 160×28 与轨道/填充/旋钮；
- [x] 公开 UI Chip 控件子集：C ABI `libliui_ui_chip_*` 与 C++26
  `ChipDesc`/`measure_chip`/`draw_chip`，支持 label/lead/trail 图标、
  selected、hover/pressed/focus/disabled、34px 默认高度与主题色 tint；
- [x] 公开 UI Checkbox 控件子集：C ABI `libliui_ui_checkbox_*` 与 C++26
  `CheckboxDesc`/`measure_checkbox`/`draw_checkbox`，18px box、check 图标、
  可选 label、checked 与 hover/pressed/focus/disabled；
- [x] 公开 UI TextField 控件子集：C ABI `libliui_ui_text_field_*` 与 C++26
  `TextFieldDesc`/`measure_text_field`/`draw_text_field`，value/placeholder/
  icon/shortcut/secret、focus/hover/disabled、文本裁剪与焦点环；
- [x] 公开 UI Link 控件子集：C ABI `libliui_ui_link_*` 与 C++26
  `LinkDesc`/`measure_link`/`draw_link`，label、text role/color token、
  hover 下划线、focus/disabled 与文本行高度；
- [x] 公开 UI Tabs 控件子集：C ABI `libliui_ui_tabs_*` 与 C++26
  `TabsDesc`/`measure_tabs`/`draw_tabs`，label 数组、selected/hovered、
  focus/disabled、选中下划线与焦点环、固定 tab gap；
- [x] 公开 UI Segmented 控件子集：C ABI `libliui_ui_segmented_*` 与 C++26
  `SegmentedDesc`/`measure_segmented`/`draw_segmented`，label 数组、
  equal/proportional 布局、selected/hovered、focus/disabled、选中滑块与
  焦点环；
- [x] 公开 UI Spinner/Skeleton 绘制子集：C ABI
  `libliui_ui_spinner_draw`/`libliui_ui_skeleton_draw`、C++26
  `SpinnerDesc`/`draw_spinner`、`SkeletonDesc`/`draw_skeleton`；UI Canvas
  增加主题色圆弧绘制，Spinner 使用 phase 驱动圆弧，Skeleton 为静态占位填充；
- [x] 公开 UI Menu 绘制子集：C ABI `libliui_ui_menu_measure`/`draw` 与
  C++26 `MenuDesc`/`MenuItem`/`measure_menu`/`draw_menu`；label/icon 并行
  数组、disabled/checked/danger/separator、hover/focused 行高亮、焦点环与
  clip；不含弹出/键盘/子菜单语义；
- [x] 公开 UI Tooltip/Toast 绘制子集：C ABI
  `libliui_ui_tooltip_measure`/`draw` 与 `libliui_ui_toast_measure`/`draw`，
  支持提示气泡、通知卡片、图标/error 色；不含计时、动画、动作按钮、
  堆叠/焦点语义；
- [x] 公开 UI Dialog 绘制子集：C ABI `libliui_ui_dialog_measure`/`draw` 与
  C++26 `DialogDesc`；标题、显式换行 detail、primary action/ghost cancel
  按钮、两层阴影与 clip；不含自动换行、事件或焦点语义；
- [x] 公开 UI TextArea 绘制子集：C ABI `libliui_ui_text_area_measure`/`draw`
  与 C++26 `TextAreaDesc`；显式换行多行文本、placeholder、hover/focus/
  disabled、固定测量宽度、行数高度与文本 clip；不含自动换行/编辑语义；
- [x] 公开 UI Select 触发按钮绘制子集：C ABI
  `libliui_ui_select_measure`/`draw` 与 C++26 `SelectDesc`；value/
  placeholder、hover/focus/disabled、chevron-down、焦点环与 clip；不含弹出
  列表/选择事件；
- [x] 公开 UI Label 多行绘制子集：C ABI `libliui_ui_label_measure`/`draw`
  与 C++26 `LabelDesc`；text role/theme color/对齐、显式换行、测量、clip；
  不含自动换行/截断；
- [x] 公开 UI Scrollbar 绘制子集：C ABI
  `libliui_ui_scrollbar_measure`/`draw` 与 C++26 `ScrollbarDesc`；垂直/
  水平、value/extent、hover/dragging/disabled、轨道/滑块几何；不含交互；
- [x] 公开 UI Progress 绘制子集：C ABI `libliui_ui_progress_measure`/`draw`
  与 C++26 `ProgressDesc`；value 钳制、默认尺寸、轨道/填充、disabled；
  不含不确定动画；
- [x] 公开 UI Badge 绘制子集：C ABI `libliui_ui_badge_measure`/`draw` 与
  C++26 `BadgeDesc`；neutral/accent/danger tone、20px 高、居中 label、
  胶囊背景；不含图标/交互；
- [x] 公开 UI Radio 绘制子集：C ABI `libliui_ui_radio_measure`/`draw` 与
  C++26 `RadioDesc`；18px 圆形、checked 内点、hover/pressed/focus/
  disabled、标签与焦点环；不含组选中逻辑；
- [x] 公开 UI Avatar 绘制子集：C ABI `libliui_ui_avatar_measure`/`draw`
  与 C++26 `AvatarDesc`；圆形头像、短 label、neutral/accent/danger tone、
  默认 32px、居中裁剪；不含图片/状态语义；
- [x] 公开 UI Banner 绘制子集：C ABI
  `libliui_ui_banner_measure`/`draw` 与 C++26 `BannerDesc`；可选 title/
  message/icon、tone、显式换行、360px 宽卡片；不含动作/关闭/事件；
- [x] 公开 UI Icon 绘制子集：C ABI `libliui_ui_icon_measure`/`draw` 与
  C++26 `IconDesc`；name/size/theme color，默认 20px；不含状态/交互；
- [x] 公开 UI IconButton 绘制子集：active/hover/pressed/focus/disabled、
  icon_size、默认 36px 尺寸与焦点环；不含事件/无障碍语义；
- [x] 公开 UI NumberInput 绘制子集：减/加按钮、value/min/max/step/
  decimals/suffix、hover/focused/disabled 与边界禁用；不含编辑事件；
- [x] 公开 UI Stepper 绘制子集：已完成/当前/未来节点、check/数字、连接线
  与标签测量；不含事件/无障碍语义；
- [x] 公开 UI ProgressRing 绘制子集：value 钳制、默认 64px/4px、LINE
  轨道、ACCENT/FAINT 前景与 disabled；不含不确定动画；
- [x] 公开 UI Rating 绘制子集：star-fill/star、value/maximum、hover/
  focused/disabled 与焦点环；不含点击/键盘处理；
- [x] 公开 UI ColorSwatch 绘制子集：sRGB 填充、selected/hovered/focused/
  disabled、圆角色块与焦点环；不含取色/点击处理；
- [x] 公开 UI Card 绘制子集：title/message/footer/icon、显式换行、
  width 可设、ELEVATED 内联卡片；不含定位/操作/点击语义；
- [x] 公开 UI Timeline 绘制子集：time/title/body、active/disabled、
  连接线/圆点与标签测量；不含交互/无障碍语义；
- [x] 公开 UI TreeView 绘制子集：depth 0..8、has-children/expanded
  chevron、label/detail/icon、selected/disabled、hover/focused 与 40px
  行高；不含折叠/事件/无障碍语义；
- [x] 公开 UI RangeSlider 绘制子集：low/high、min/max、LINE/ACCENT 轨道、
  双滑块、hover/focused/disabled 与焦点环；不含拖拽/键盘处理；
- [x] 公开 UI MenuButton 绘制子集：Button + 尾部 chevron、label/icon、
  kind/state、hover/pressed/focus/disabled；不含菜单打开/选择事件；
- [x] 公开 UI ColorPalette 绘制子集：sRGB 色块网格、columns、selected/
  hovered/focused 与焦点环；不含取色/点击处理；
- [x] 公开 UI MenuBar 绘制子集：条目、selected/open、hovered/focused、
  disabled、SURFACE 顶栏与焦点环；不含菜单打开/选择事件；
- [x] 公开 UI SplitButton 绘制子集：主操作区/箭头区独立 state、主按钮 +
  分隔线 + chevron、primary/secondary/ghost 与 focus/disabled；不含事件；
- [x] 公开 UI StatusBar 绘制子集：左右可选文本、SURFACE 条、底部分隔线
  与内容测量；不含进度/交互语义；
- [x] 公开 UI AppBar 绘制子集：title/subtitle、leading/trailing icon、
  可设高度、底部边框与内容测量；不含动作/事件；
- [x] 公开 UI SearchField 绘制子集：搜索图标、value/placeholder、清除
  图标、hover/focused/disabled 与焦点描边；不含编辑/清除事件；
- [x] 公开 UI ScrollArea 绘制子集：内容回调、viewport 裁切、纵横
  scrollbar 与偏移钳制；不含滚轮/拖拽/焦点事件；
- [x] 公开 UI Image 绘制子集：公开 core 纹理、默认尺寸、圆角与着色；
- [x] 公开 UI CalendarGrid/PillarStrip/DateTimePicker 绘制子集：月网格、
  四/五柱条与年-月-日 时:分 选择器；不含交互/无障碍语义；
- [x] 公开 UI List 绘制子集：label/detail/icon、selected/disabled、
  hovered/focused、48px 行高与卡片测量；不含事件/无障碍语义；
- [x] 公开 UI Table 绘制子集：headers/column widths/row-major cells、
  hovered/focused/selected 行、32px 表头 + 36px 行高与列内 clip；
- [x] 公开 UI Breadcrumb/Pagination 绘制子集：路径分隔/hovered/当前项；
  前后翻页按钮、页文本、边界禁用与按钮焦点；不含事件；
- [x] 公开 UI Accordion 绘制子集：折叠分组、expanded/disabled、
  chevron、hover/focused、显式换行正文与测量；不含事件；
- [x] 公开 UI Popover 绘制子集：title/message/icon、显式换行、
  宽度可设、ELEVATED 浮层卡片；不含定位/箭头/关闭事件；
- [x] 可选传统历法模块 `libliui_ui_calendar`：tyme 桥接、公历/农历互转、
  公历 42 格月历与独立农历月网格、四柱/五柱（含刻柱）、年上取月/日上取时/
  时上取刻候选、日级黄历数据与黄历卡片、九宫八卦扩展计算钩子；预设
  `calendar`/`calendar-static`（需要 tyme）；
- [x] 黄历 JSON 导出：`libliui_ui_calendar_almanac_json` 与 C++26
  `almanac_json` 输出 datetime/黄历字段/列表，C ABI 分配并由 destroy 释放；
- [x] 黄历范围搜索：`libliui_ui_calendar_search` 与 C++26 `search_almanac`
  在日期区间内对字段/神煞/宜忌做 ASCII 不区分大小写子串匹配并回调；
- [x] 黄历中文文本导出：`libliui_ui_calendar_almanac_text` 与 C++26
  `almanac_text` 输出多行中文标签，供应用层打印/导出；
- [x] 公开主题五行文字色 token：WOOD/FIRE/EARTH/METAL/WATER 追加在 FILL
  之后；PillarStrip 每柱可选逐字 token（旧 struct_size 回退 text）；
- [x] 公开 `examples/ui-calendar` 黄历/四柱 Wayland demo：月网格点击、
  上月/下月、四/五柱切换、五行色柱条、日期时间选择器与 420px 黄历卡片；
- [x] 公开 `examples/ui-gallery` 控件画廊 Wayland demo：组合展示公开 UI
  控件子集，无交互，用于渲染回归与 API 视觉检查；
- [x] 封装公开 `libliui_ui` 当前内部控件 C ABI 与 C++26 封装（draw-only
  子集；交互/无障碍语义仍为后续边界）；
- [x] 公开 Canvas 完整绘制接口：`libliui_core_canvas` 提供 fill/stroke 圆角
  矩形、旋转填充/描边、四角独立圆角填充、纵/横向/角度渐变、shimmer、
  1 物理像素 hairline、圆弧、wave 波形、旋转/cutout 阴影、文本绘制/测量、
  图标、可嵌套 clip 栈与预乘 RGBA8 纹理创建/绘制/销毁；C++26 `Canvas`
  同步封装；
- [x] 公开 core 文本度量：`libliui_core_canvas_text_metrics` 与
  `Canvas::text_metrics` 返回 ascent/descent/line_height，供按钮文本垂直居中
  等公开绘制使用；
- [x] 公开 UI 层自定义绘制/Canvas API：`libliui_ui::Canvas` 与 C ABI
  `libliui_ui_canvas_*`，主题感知文本角色、颜色 token、填充/描边、焦点环、
  分隔线、图标、阴影、纵向渐变、圆弧与 measure_text；非拥有 frame-lifetime
  视图，公开 demo 已使用；
- [x] 自动 ABI 符号基线：`core.abi_symbols` 精确比较 `libliui_core` 的
  共享库导出符号；
- [x] 公开 UI ABI 基线：`ui.abi_symbols` 精确比较 `libliui_ui` 导出符号，
  `ui.abi_headers` 以 libclang 快照 `include/libliui/ui/*.h`；
- [x] 公共 C 头 ABI 快照：libclang 提取函数签名、typedef、枚举值、版本宏
  以及结构体 size/align/字段类型与偏移；`core.abi_headers` 与
  `expected_core_abi_headers.txt` 逐行比较；
- [x] 自动图形回归：Wayland/Vulkan 后端离屏渲染固定 640×360 UI 场景，
  以 32×18 分块 RGB 签名对比 `expected_graphic_signature.txt`（每通道
  容差 3）；`ui.graphics` 无 Wayland 时跳过，支持 PPM 导出与
  `tests/integration/graphic_regression.sh --update`；
- [x] UI 文案翻译钩子：`Ui::set_translator` / `clear_translator` / `translate`，
  空译与翻译异常回退原键；内置 `More`、`Close`、`Cancel` 文案接入；
- [x] UI 内部本地化基础：`i18n::Locale` 从 `LC_ALL`/`LC_MESSAGES`/`LANG`
  选择并按 BCP 47 归一、回退；`i18n::Catalog` 载入 `[locale]` 段消息目录
  并支持 locale fallback；ICU MessageFormat 格式化复数/文本/数字/日期参数，
  `format_number`/`format_date` 提供直接格式化；`Ui::translate` 可注入
  catalog；
- [x] 本地化基础随公开 UI API 暴露：`libliui_ui` 提供 locale 解析/环境
  选择/fallback、catalog 创建/load/add/translate/MessageFormat/数字/日期
  格式化、结果码与分配字符串释放；C++26 `Locale`/`Catalog`/MessageArgument
  封装以 `std::expected` 返回结果；`Ui` 后续可直接接入同一 catalog；
- [x] 可选图片模块：`libliui_image` 独立 target 提供 PNG 解码/编码、预乘
  RGBA8 像素访问与 C ABI/C++26 封装；`LIBLIUI_BUILD_IMAGE` 默认关闭，
  `image`/`image-static` 预设覆盖共享与静态；
- [x] 可选网络模块：`libliui_net` 独立 target 提供同步 HTTP(S) 请求、
  状态码/响应头/响应体与 C ABI/C++26 封装；libcurl easy API、独立 handle、
  `CURLOPT_NOSIGNAL`；`net`/`net-static` 预设覆盖共享与静态；
- [x] 可选图标模块：`libliui_icons` 独立 target 提供 SVG 栅格化与预乘
  RGBA8 输出、C ABI/C++26 封装；复用已 vendored nanosvg；
  `icons`/`icons-static` 预设覆盖共享与静态；
- [x] 可选媒体基础模块：`libliui_media_core` 独立 target 提供单曲目元数据、
  STOPPED/PLAYING/PAUSED/ENDED 状态机、position/duration/seek 与
  C ABI/C++26 封装；`media`/`media-static` 预设覆盖共享与静态；
- [x] 可选音频解码模块：`libliui_media_audio_decode` 独立 target 使用
  libsndfile 把音频文件同步解码为交错 float32 PCM，C ABI/C++26 封装与
  静态归档；`media`/`media-static` 预设包含该模块；
- [x] 可选播放器模块：`libliui_media_player` 在 media_core 之上维护队列、
  当前索引、repeat(off/all/one)、play_index/play/pause/stop/finish/seek/
  next/previous，C ABI/C++26 封装与静态归档；`media`/`media-static` 预设
  包含该模块；
- [x] 可选本地媒体扫描模块：`libliui_media_local` 使用 TagLib 扫描目录并
  回调 path/URI/title/artist/时长，C ABI/C++26 封装与静态归档；
  `media`/`media-static` 预设包含该模块；
- [x] 可选音频输出模块：`libliui_media_audio_output` 基于 PipeWire 拉取
  float32 交错帧，start/stop/state 与 C ABI/C++26 封装，静态归档；
- [x] 可选媒体 UI 模块：`libliui_media_ui` NowPlaying 卡片，使用公开 UI
  Label/Progress/Canvas，C ABI/C++26 封装与静态归档；
- [x] 可选本地 provider 模块：`libliui_media_providers` 基于 media_local
  做 title/artist/path ASCII 大小写不敏感搜索，C ABI/C++26 封装与静态归档；
- [x] 可选远端 provider 模块：`libliui_media_net` 基于 libliui_net 做远端
  JSON provider 搜索（tracks/query/headers、C ABI/C++26、共享/静态归档），
  `media`/`media-static` 预设包含 net 模块；
- [x] 可选账号注册表模块：`libliui_media_accounts` 管理
  id/provider/label/token 内存表，支持 set/remove/count/get/find、token
  擦除与共享/静态归档；不做持久化/OAuth；
- [x] 可选账号 keyring 持久化模块：`libliui_media_accounts_keyring` 基于
  libsecret 默认集合保存/加载账号，token 作为 secret，共享/静态归档；
  不做 OAuth；
- [x] 可选 OAuth 2.0 PKCE 辅助模块：`libliui_media_oauth` 生成 S256
  verifier/challenge、构造 authorization URL、交换授权码与 refresh token；
  loopback 回调监听、state 生成/比较与 xdg-open 浏览器启动；共享/静态归档；
- [x] OAuth 完整授权码流程编排：`libliui_media_oauth_run_flow` 串起 PKCE/
  state、loopback、授权 URL、浏览器回调、state 校验与换码；可注入打开
  浏览器的回调；
- [x] OAuth token JSON：`token_to_json`/`token_from_json` 序列化
  access/refresh/scope/expiry；
- [x] OAuth token 过期判断：token 增加 `expires_at`，JSON 保留该字段，
  `refresh_due` 按当前时间与 skew 判断是否到期；
- [x] OAuth 账号绑定：`libliui_media_oauth_accounts` 把 token JSON 写入
  accounts 的 token 字段并可按 id 取回；
- [x] OAuth 到期自动刷新：`refresh_account_if_due` 按 expires_at+skew 判断，
  刷新后合并旧字段并把新 token JSON 写回原账号；
- [x] OAuth discovery：`libliui_media_oauth_discover` 按 RFC 8414 请求
  `/.well-known/oauth-authorization-server`，校验 issuer 并解析端点；
- [x] 可选 LRC 歌词模块：`libliui_media_lyrics` 解析时间标签、ti/ar/al/
  offset 元数据、多时间标签、按时间定位当前句；共享/静态归档；
- [x] 可选 M3U/M3U8 播放列表模块：`libliui_media_playlist` 解析/格式化
  `#EXTM3U`、`#EXTINF` 时长/标题与路径；共享/静态归档；
- [x] 播放列表文件加载/保存（`load_file`/`save_file`）；
- [x] playlist/library → `media_core_track` 转换，供 player 队列使用；
- [x] 可选内嵌封面模块：`libliui_media_cover` 经 TagLib 通用 PICTURE
  属性提取首张封面数据/MIME/描述/图片类型；共享/静态归档；
- [x] 可选内存媒体库模块：`libliui_media_library` 按 uri 增改删查、
  标题/艺术家/专辑/uri 搜索；共享/静态归档；
- [x] 可选媒体元数据模块：`libliui_media_metadata` 用 TagLib 读取标签与
  音频属性；共享/静态归档；
- [x] 媒体模块按 target 拆分并声明静态支持：现有 17 个可选
  `libliui_media_*` target（core/audio_decode/player/local/audio_output/
  media_ui/providers/net/accounts/accounts_keyring/oauth/oauth_accounts/
  lyrics/playlist/cover/library/metadata）均提供共享与 `_static` 目标；
  `media-static` 预设 121/121 通过；
- [x] 静态链接扩展到公开 UI target：`LIBLIUI_BUILD_STATIC=ON` 构建
  `libliui_ui_static`（当前本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集），链接 `libliui_core_static`/
  系统 ICU，安装 CMake target 与 `libliui_ui_static.pc`；静态 C/C++ i18n/theme/layout/canvas/button/toggle/slider/chip/checkbox/text_field/link/tabs/segmented/spinner/skeleton/menu/tooltip/toast/dialog/text_area/select/label/scrollbar/progress/badge/radio/avatar/banner/icon 测试
  覆盖；

## 建议顺序

1. 完整测量/约束传播、统一控件默认尺寸与最小命中目标；
2. 模态与 popover 的焦点实现统一；
3. 指针捕获/拖拽；
4. bidi 双向编辑；
5. 运行时 scale 动态变化、多输出 DPI；
6. 公开 `libliui_ui` API 与可选模块。

## 延后事项（TODO，非当前主线）

以下事项不再作为当前长期目标的完成条件，无限期延后；等真实硬件或后续排期
可用时再处理：

- 物理触控设备上的手动端到端验证（本机只有 Sunshine 的
  `libvirtualhid` 虚拟触控设备；KWin 虚拟触控路径已有自动化覆盖）；
- 真实数位板硬件端到端验证（已有 tablet-v2 注入/虚拟测试）；
- 真实桌面拖放端到端验证（已有协议、接收/源路径与注入测试）；
- Windows 支持与公开 UI 交互/无障碍语义（README 标注的后续范围）。

## 每轮收尾

每轮选择一组内聚目标完成实现、测试、文档和必要的许可证记录；
通过后提交到 `main` 并推送到 GitHub `origin`。不要为了赶进度跳过验证，
也不要把应用专属界面塞回核心。
