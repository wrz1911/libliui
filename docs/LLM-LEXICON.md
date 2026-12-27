# LLM 词表：把自然语言落到规范入口

> 这是给模型读的规范词表，不是第二份 API 文档。行为与 ABI 仍以
> [Canvas Contract](CANVAS-CONTRACT.md)、[Canvas Usage](CANVAS-USAGE.md)、
> [Public UI Contract](PUBLIC-UI-CONTRACT.md) 和
> [Agency Protocol](AGENCY-PROTOCOL.md) 为准。
> 全部公开 C ABI 符号与公开头文件的自动清单见
> [LLM-API-INDEX.md](LLM-API-INDEX.md)；它只做入口索引，不替代本词表或契约。
> 当前公共 ABI/API 是实验性的：采用 ABI 方法论（快照、验证、索引、差异），
> 不设冻结目标；0.1.0 不是兼容承诺。这里的“ABI 相容性”指人与 LLM 依据
> 公开材料可编译、可运行、可测试的公共契约相容性；ABI 快照与 ASan/UBSan
> 测试继续保留。

## 1. 世界与观察

| 用户可能说 | 规范词 | 说明 |
|---|---|---|
| 程序的世界、对外可见的状态 | `World` | 公共语义的唯一真源；应用/UI/Canvas 持有私有状态 |
| 这个对象是什么 | `Node` | 稳定 id、role、name、value、bounds、actions |
| 应用自己的动词 | `Command` | 由 `describe` 暴露，参数是 JSON Schema |
| 一个观察者/操作者连接 | `Session` | 经过 Profile + Grant 的授权；不是每个动作都弹窗 |
| 这是谁在操作 | `Profile` | `agent` 或 `at` |
| 允许看到/做什么 | `Grant` | Profile + capability 的限制 |
| 外部观察与操作入口 | **LAP** | Agency Protocol；不是另一套协议 |

规范方法（先 `describe`，再使用）：

| 意图 | LAP 方法 | 备注 |
|---|---|---|
| 看接口、角色、命令、schema | `describe` | 应用自描述 manifest |
| 看 World 的语义状态 | `observe.snapshot` | 节点、命令、焦点、时间 |
| 看窗口图像 | `render.snapshot` | BGRA8 或宿主支持的 PNG |
| 做语义动作 | `act` | 节点 `set_value`、`click` 等 |
| 注入原始输入 | `input.inject` | 需要 input 能力 |
| 暂停、步进、调速 | `time.control` | 需要 time 能力 |
| 调用应用命令 | `command` | 参数必须符合 `describe` |
| 读取大帧的 artifact | `blob.read` | 需 render 能力 |

本地客户端：`scripts/lap probe`、`call`、`run`、`session`、`capture`、`stop`。
`run` 保留应用/World；`session` 在同一条 LAP 连接中执行 JSONL 方法（可含
`{"capture":"path.png"}`）；`call`/`capture` 每次新建 Session 但仍操作同一个
World。它只做客户端连接，不改变 LAP 的服务端语义。

## 2. Canvas：图像层的词

| 用户可能说 | 规范入口 | 关键语义 |
|---|---|---|
| 程序、事件循环 | `Application::create(Backend::Wayland)`、`run`/`stop`、`watch_fd`/`add_timer`/`EventSource` | 宿主入口；窗口与 Canvas 由应用拥有；事件源在事件循环线程注册并回调，可在回调内取消 |
| 窗口、帧回调、捕获 | `Window::create`、`callbacks.frame`、`request_frame`、`capture_next`/`capture_next_async`、`inject_pointer` | 帧回调内 Canvas 有效；捕获为预乘 BGRA8；异步变体不阻塞请求帧；注入走真实窗口回调 |
| 窗口背景模糊（毛玻璃） | `Window::set_background_blur` / `background_blur_active`；C：`libliui_core_window_set_background_blur` / `libliui_core_window_background_blur_active`（B-829） | 走 `ext-background-effect-v1` blur capability；需同时 `set_transparent(true)`；模糊区域是窗口内容（不含 CSD 阴影边距），随 resize/maximize/restore 重发；无协议/能力时静默无效果且返回 OK；能力变化自动请求重绘；不透明窗口不请求模糊 |
| 字体族 | `libliui_core_font_desc`、`Application::set_fonts`、`libliui_core_text_context_create_with_fonts`、`Style::font_family` | 五族字体名；同名 descriptor 供窗口与 headless 测量复用；可按节点选 alternate |
| 画布、窗口内容 | `libliui::core::Canvas` | 帧内有效；逻辑窗口坐标；`Canvas::from_native` 可在 custom leaf 内桥接原始画布 |
| 路径、形状 | `Path::create()` + `rect`/`rounded_rect`/`ellipse`/`circle`/`arc`/`move_to`/`line_to`/`quad_to`/`cubic_to`/`arc_to`/`close` | Path 可提前构造；几何是逻辑坐标 |
| 填充路径 | `fill_path(canvas, path, color)`、`fill_path_paint(canvas, path, paint)` | `path.hpp` 中自由函数 |
| 描边路径 | `stroke_path`、`stroke_path_style`、`stroke_path_paint` | 支持 cap/join/miter/虚线 |
| 画纯色 | `Paint::solid(color)` | 通用 Paint |
| 线性渐变 | `Paint::linear_gradient(...)` + `Gradient::create(canvas, stops)` | 方向端点 path-local；stop 按预乘 alpha 插值（libliui 既定语义，有意偏离 Canvas 2D 非预乘规范） |
| 径向渐变 | `Paint::radial_gradient(...)` | 中心/半径 path-local |
| 锥形渐变 | `Paint::conic_gradient(...)` | `start_angle` 从 +x 顺时针，path-local |
| 贴图 | `Paint::from_image(image, rect, tint)` | 默认裁剪到 rect |
| 贴图平铺 | `Paint::set_image_tile()`；`set_image_tile_x()`/`set_image_tile_y()` | tile 轴用 Image wrap；非 tile 轴裁剪/透明 |
| 图案/CanvasPattern | `Paint::image_pattern(image, matrix, repeat)`；C 端 `LIBLIUI_CORE_PAINT_FLAG_PATTERN` | 锚定 Canvas 逻辑原点，不随当前变换缩放/平移；独立 2×3 矩阵与 repeat/repeat-x/repeat-y/no-repeat |
| 分组、透明度、模糊 | `Layer::create`、`begin_layer`/`end_layer`、`set_alpha`/`set_blur`/`set_mask`/`set_blend` | 离屏合成；Layer 不是控件容器 |
| 混色 | `PaintBlend` / `LayerBlend` | 13 个值；Paint 8..12 自动全画布 Layer |
| 旧 draw* 投影到 World | `libliui_canvas_agency_begin_legacy_draw` / `end_legacy_draw` + `sync` | 所有者声明的范围；发布 `<object>:draw` 计数子节点，不推断私有状态 |
| 阴影/发光 | `Shadow` + `Paint::set_shadow` / `set_glow` | 视觉派生效果，不改变布局 |
| 裁剪 | `Canvas::push_clip` / `pop_clip`；自由函数 `push_clip_path(canvas, path)` / `pop_clip_path(canvas)` | 矩形裁剪 vs 路径裁剪；路径裁剪入口在 `path.hpp` |
| 自定义着色 | `Material::create(canvas, fragment_spirv)` / `create_with_vertex`，`Paint` material | 需要 SPIR-V；公开验收已覆盖 filter/Paint/custom vertex/UBO/额外纹理；v0 限制见 `MATERIAL.md`；最后一次绘制后可销毁句柄，复用中的 Layer 要先清除/替换材质 |
| 旧式纹理句柄 | `Canvas::create_texture` / `draw_texture` | 现成像素句柄；新程序优先 `Image` + Paint |
| 变换 | `save`/`restore`、`translate`/`scale`/`rotate` | 在 Canvas 状态栈上生效 |

不要把这个表当成全部 API；它列出最常用的规范词和容易混淆的边界。

## 3. Text：文字层的词

| 用户可能说 | 规范入口 | 关键语义 |
|---|---|---|
| 一段文字 | `Text::create(runs, max_width)` 或 `Text::create(text, style, max_width)` | 不可变段落；创建无需 Canvas |
| 固定网格文本 | `libliui_core_canvas_draw_text_cells`、`core::draw_text_cells`、`core::TextCell`（B-825/B-826） | 每格给定 column/row/span/style；簇在跨格内水平居中、在 cell_height 内垂直居中；装饰线覆盖整 span；字形不缩放；度量用 `measure_text`/`text_metrics`；过程绘制 light/heavy 框线与块元素，双线/虚线/圆弧/对角线回退字体 |
| 把终端屏幕变成 World/AT 文本 | `libliui_agency_text_surface_measure/_project/_offset/_position`（`agency/text_surface.h`，G10） | cell 簇（列/跨列）↔ 码点 ↔ 像素矩形；value 以 `\n` 连接、逐码点 rects、caret/anchor 为 UTF-8 字节偏移；`role="terminal"`、默认只读；只投影可见窗口 |
| 文字样式 | `TextStyle` | size、color、bold、italic、run 级 family/weight、line_height、letter_spacing、underline/strikethrough/overline、decoration_color/decoration_thickness、underline_style、shadow |
| 文本装饰 | 同上 | 位置优先用字体度量；无度量时回退；`underline_style` 选单线/双线/波浪/点线/虚线（SGR 4:1–4:5）；只影响绘制 |
| 合成粗体/斜体 | 自动（字体面缺字面时） | 缺斜体约 12° 剪切、缺粗体 FreeType embolden；不改变 shaping/布局/命中/光标；颜色字形不合成；真实字面不受影响；B-830 |
| 测量 | `Text::measure(canvas)` | 需要活动 Canvas；布局缓存按 Fonts 实例和完整输入复用 |
| 画文字 | `Text::draw(canvas, x, y)` | `(x, y)` 是段落 top-left |
| 命中/位置/选区/光标 | `hit_test`/`position_at`/`selection_rects`/`caret` | 使用同一布局和 shaping |
| 行盒/基线 | `libliui_core_canvas_text_runs_lines`、`libliui_core_text_context_text_runs_lines`、C++ `core::text_lines` | 每行 rect、baseline、UTF-8 字节范围；硬换行不属于前行范围，空段落也有一行 |
| 把文字变成形状 | `Text::outline(canvas, x, y)` | 矢量 glyph 轮廓；颜色/位图字形返回 UNSUPPORTED |

## 4. UI：比 Canvas 更高一层的词

UI 的快速元素不是 Canvas 的替代品；它们是主题和语义默认值之上的一层
`draw_*` 便捷入口，不拥有布局树或隐式焦点状态；需要交互法时另选由调用方
持有的 `InteractionContext`。

| 用户可能说 | 规范入口（`libliui::ui`） |
|---|---|
| 画一个按钮 | `draw_button(ui_canvas, rect, label, kind, state)` |
| 画一个卡片 | `measure_card` + `draw_card` |
| 画标签/进度/开关/选中等 | `draw_label`、`draw_progress`、`draw_toggle`、`draw_checkbox`、`draw_chip` 等 |
| 使用主题颜色和字体角色 | `Theme`、`ThemeColor`、`TextRole` |
| 交互、焦点与键盘 | `ui::InteractionContext`（`interaction.hpp`，header-only） | 稳定 Id、指针 hover/press/release/click/drag、focus/focus-visible、Tab/Shift+Tab、Enter/Space、默认/取消、模态/浮层焦点陷阱与 roving；不绘制、不布局、不持有控件值、无全局状态、不接 World；调用方每帧 begin_frame/interact/end_frame；文本/IME/滚轮仍由应用或专门控制器负责 |
| 主动播报给屏幕阅读器 | `libliui_ui_a11y_announce`、`libliui_agency_atspi_announce`、`libliui_agency_host_announce`（B-828） | AT-SPI `Announcement` 信号，politeness 1/2；polite 按目标对象在固定时间窗（desc.announce_window_ms，缺省 100 ms）内合并，最后一条胜出、窗口结束发一次；assertive 立即；消息非空合法 UTF-8 ≤4096 字节；不改变 World |
| 公开控件行为归约 | `libliui_ui_behavior_reduce` / `ui::reduce_behavior`（`behavior.h`/`behavior.hpp`） | button/toggle/slider/select/tabs/segmented 返回 clicked/value_changed/open_changed/selection_changed 等；状态由调用方持有，不绘制、不建控件树；itemized 控件需真实 `item_rects`（与 bounds 同坐标空间）或显式 `item_index`/`EQUAL_WIDTH`；激活键 repeat 已过滤 |
| 设计稿坐标缩放绘制 | `ui::ScaledSurface`（`scaled_surface.hpp`，B-822） | 页面坐标按 `offset + page×scale` 映射到窗口坐标；`fill`/`text_top`/`text_row`/`text_baseline` 复用 core Canvas 绘制与度量，`measure_width` 返回页面宽度，`text_style` 按页面字号缩放；锚点 start/center/end；header-only、无新 C 符号、非拥有无状态；不做布局/裁切/输入 |
| 民用日期时间解析/格式化/平移 | `libliui_ui_civil_datetime_*` / `ui::parse_civil_datetime`、`format_civil_datetime`、`shift_civil_hours`、`current_local_civil`（`civil_datetime.h`/`civil_datetime.hpp`） | 1582-10-15 起格里历、此前儒略历，1582-10-05..14 不存在；解析只做语法（`T`/`t`/空格，秒可带小数），平移校验输入与年份 1..9999；不做 UTC/UT1/TT/TDB、闰秒或 ΔT，不绘制；字符串由库分配并 `_text_destroy` |
| 滚动行为 | `libliui_ui_scroll_behavior_refduce` / `advance`（`scroll_behavior.h`） | 调用方持有的单轴状态（2D 用两个实例）；滚轮、键盘、滚动条、触控拖动/惯性；偏移 clamp，无自带 overscroll/bounce；布局和绘制仍归应用 |
| 文本编辑键位 | `ui::TextEdit::handle_key` / `libliui_ui_text_edit_key`（B-750） | 调用方只转发自己拥有的 `KeyEvent`；逻辑行方向/Home/End、Ctrl 词移动、Backspace/Delete、Ctrl+A、撤销/重做、Enter/Escape、可打印文本；COPY/CUT/PASTE 是动作，剪贴板/焦点/重绘仍归调用方；软换行视觉移动用 `TextLayout`/应用逻辑 |
| IME 文本批次 | `ui::TextEdit::apply_text_input` + `libliui_core_window_set_text_input`（B-751） | 每个 window 自己持有状态；preedit 与 commit/delete 按 done 批次应用，delete 长度按字节并覆盖选区；leave 会送空 preedit 批次；v2 光标矩形随下一帧 surface commit 生效 |
| 选择字体族（窗口 / 测量一致） | `Application::set_fonts` + `xun::Engine::create_with_fonts` / `Engine::set_fonts` | 五族可选（latin/cjk/numeric/lyrics/alternate）；可在运行中设置（下一帧生效，需请求一帧）；未设置沿用默认 |
| 枚举系统字体族 | `libliui_core_list_system_fonts` / `core::list_system_fonts` | 回调式枚举；返回 family/path/index 与 CJK/MONO/SERIF 标记；用于设置面板的字体选择 |
| 按节点切换字体族 | `Style::font_family`（`default`/`alternate`） | 只影响该节点文本；alternate 族为空时回退默认链 |
| 节点级缩放 | `Style::scale` / `scale_channel` | 绘制围绕 box 中心缩放；布局、命中与 World 不变；回退 1 并报 scale_invalid |
| 使用自定义主题色 | `Style::custom_text_color` / `custom_fill` / `custom_border` | 引用 Theme 的命名自定义色；custom > mix > 固定 token |
| 派生自定义主题 | `Theme::with_color` / `with_metric` / `with_custom_color` | 复制内置主题并覆盖颜色/度量/命名自定义色，返回新句柄 |
| 多套命名主题 | `ThemeSet`（`set` / `find` / `clone` / `names` / `standard`） | 调用方拥有的命名主题集合；内置 contrast/dark/light；无全局注册表 |
| 主题文件 | `apply_theme_text` / `load_theme_file` / `theme_to_text` | 逐行覆盖颜色、度量、`custom.<name>`；错误带行号 |
| Scene 动画通道 | `Scene::animations[name]` + `Style::opacity_channel` / `ColorMix::amount_channel` / `Layout::scroll_*_channel` | 宿主可用 `Scene::advance(dt)` 统一推进，或 B-741 起用 `Scene::advance_to(now)` / `Engine::solve_animated(..., now)` 由 Scene 计算帧差；solve 时按名字读取；缺失回退并诊断 |
| 动画曲线、弹簧与节奏常量的纯值原语 | `libliui::ui::Bezier`、`Spring`、`AnimatedValue`、`ease`（header-only） | 不持有全局状态；`AnimatedValue` 保存 target/当前值/response/bounce，宿主每帧 `advance(dt)` 或显式参数，Scene/leaf 只读 `value()` |

如果需要图标、自定义高度、complete parts 或自己的绘制逻辑，下降到 Canvas
原语和描述符；不要把 recipe 变成强制控件树。

### 4.1 巽为风 Style 引擎（可选 header-only 求解器）

巽为风是纯 LLM 的 headless 样式/布局求解器；不强制任何作品使用。

| 用户可能说 | 规范入口 | 关键语义 |
|---|---|---|
| 按角色/约束排一个界面 | `xun::Scene`、`xun::Engine::solve(theme, scene, viewport)` | 值树 → `Plan`；无 Window/GPU/World/LAP 依赖 |
| 查支持的词表 | `xun::catalog()` / `catalog_to_json(..., &engine.tokens())` | kind/role/size mode/state/align/color/text-role/spacing/诊断编码、features、limitations；JSON 可带 space_values |
| 看一个节点 | `xun::inspect(plan, id)` | 返回节点副本和该节点诊断；未知 id 为空 |
| 校验布局 | `xun::validate(plan, min_contrast=4.5f)` | 现有诊断 + sRGB 文本对比度；`ok()` 只看 error |
| 原子修改场景 | `xun::patch(scene, ops, expected_revision)` | 按 id 改文本/role/尺寸/padding/gap/style/layout/state_style/leaf/state 或整体替换 Scene roles；失败不产生部分修改 |
| 比较两个 Plan | `xun::diff(before, after)` | 按 id 报告节点增删、kind/box/style/text 变化和诊断增删 |
| 查布局、文本行盒和诊断 | `xun::Plan`、`SolvedNode`、`TextBlock::lines`、`find_node` | 稳定 id；行盒/基线来自同一份布局 |
| 把求解结果画出来 | `xun::draw_plan(canvas, plan)` | 只调用公开 Canvas 原语，不另建渲染路径 |
| 嵌入现有控件 | `Kind::custom` + `Node::leaf` + `LeafRegistry` / `draw_plan(..., leaf_draw)` | 显式尺寸；回调可用 `Canvas::from_native` + `ui::Canvas` 调用 ui 控件绘制；未登记/缺回调返回 UNSUPPORTED |
| UI 控件节点 | `Kind::ui` + `Node::ui` + `UiRegistry` | 节点拥有 id/box/命中/World；`button`/`chip` 可自动测量 hug 轴，其他控件需显式尺寸；回调收到 theme-aware `ui::Canvas` |
| leaf 绘制错误 | `DrawReport` + `draw_plan(..., &report)` | leaf 失败只跳过该节点；报告节点 id、结果码和消息；无报告时仍返回首个错误 |
| 不参与布局的浮层/背景 | `Node::layout_exempt` | 不占父级流、gap、溢出预算；父级定尺寸后按父内容盒测量，仍保留 child 顺序 |
| 叠放子节点 | `Kind::overlay` + `align_x`/`align_y` | 子节点共享内容区；start/center/end 对齐 |
| 行列对齐 | `Kind::row`/`Kind::column` + `align_x`/`align_y` | row: x 主轴组、y 交叉轴；column: y 主轴组、x 交叉轴；start/center/end |
| 网格排列 | `Kind::grid` + `Layout::columns` | 固定列数、`gap` 行列间距；宽度 Fixed/Fill 等分；高度 exact 时行高 Fill 按行权重分配（宽度可 Hug） |
| 滚动视口 | `Kind::scroll` + `scroll_axis` / `scroll_x` / `scroll_y` | 滚动轴无界测量；内容区 clip；偏移 clamp 并报告 `scroll_extent_*` |
| 图像节点 | `Kind::image` + `Node::image` + `ImageRegistry` | image 是资源名，尺寸由布局给定；纹理由应用拥有，缺失返回 UNSUPPORTED |
| 显式状态样式 | `Node::state` + `Node::state_style` | 单一逻辑状态；hover/pressed/focused/selected/disabled/loading/invalid；没有 CSS 式 `:hover` 伪类或全局注册表；交互事件绑定见下一行 |
| 交互绑定与归约 | `Node::interaction`（`InteractionBinding`）+ `xun_interaction.hpp`：`reduce_node_interaction` / `sync_interaction_state` / `dispatch_interaction` | 绑定 kind/event/item_count；宿主持有 `BehaviorState`，经公开 behavior reducer 得到 clicked/value_changed/open_changed/selection_changed 等；支持 `InteractionContext` 状态同步与多目标事件分发；不创建保留控件树 |
| 自定义 role | `Scene::roles` + `Node::role_name` | role recipe 是 Scene 值；缺失产生 `unknown_role`；引擎不持有全局 registry |
| 给 LLM 的 JSON 投影 | `xun_json.hpp`：`scene_from_json` / `plan_to_json` / `run_tool` | 无第三方依赖；未知字段严格报错；catalog 自描述 tools/scene_schema/result_schemas/tool_envelopes（含错误码）/patch_ops 及 diagnostic suggestions |
| 单节点测量 | `Engine::measure(theme, node, viewport)` | 返回 box、文本行盒和诊断；不创建 Window |
| 点命中 | `hit_test(plan, x, y)` / `Engine::hit_test` | 返回最深层节点和命中链（深层→祖先→根）；文本节点附命中行、字节范围；Engine 版本附精确 `byte_offset` |
| 为什么/在哪里 | `xun::why(plan, id)` / `xun::where(plan, rect)` | why 返回祖先链、诊断、裁剪者与重叠者；where 返回矩形命中的可见节点及可见区域；与 validate 共享可见区域计算 |
| 虚拟化与原始索引 | `Layout::virtual_item_extent` / `virtual_overscan` + `SolvedNode::source_index` / `source_child_count` | 只生成可见节点；交互、无障碍与绘制使用同一原始 source index；offscreen 节点不伪造 |
| 最小/最大、换行与跨格 | `Layout::min_width`/`max_width`/`min_height`/`max_height`、`wrap`、`row_span`/`column_span` | min/max 参与测量；row/column 可换行；grid 可跨格；JSON `row_span > 1024` 返回 `grid_span_invalid`；itemized 绑定禁止 `layout_exempt` 子项 |
| 文本光标/选区 | `Engine::text_caret` / `Engine::text_selection` | 返回绝对坐标 caret 与选区矩形；复用 headless text context |
| 圆角/裁剪 | `Style::radius`、`Layout::clip` | radius 用于现有 fill/stroke；clip 使用公开 Canvas clip 栈，Plan 可查 |
| 阻止装饰层拦截命中 | `Node::hit_transparent` | 该节点及其子树不参与 `hit_test`；只影响命中，不影响布局/绘制 |
| 文本截断 | `Layout::max_lines` + `Layout::overflow` | `clip` 裁显示区；`ellipsis` 用候选前缀测量最后一行；原文本保留在 `text_content` |
| 文字对齐 | `Style::text_align`（start/center/end） | 文本块在内容盒内整块对齐；content/hit/caret/selection 同坐标，多行仍块级 |
| 同节点富文本 runs | `Node::spans`（`text` + 可选 `text_color`/`text_role`） | 每个 span 可独立解析 role 和颜色并参与排版/命中；省略号与 shrink_text 也保留 span 样式 |
| 宽高比 | `Layout::aspect` | 一轴明确时推导另一轴；两轴固定则不改；无效值报告 `aspect_invalid` |
| 字号缩放 | `Style::text_scale` | 缩放解析后的 TextRole 字号；无效值报告 `text_scale_invalid`；不自动按容器收缩 |
| 文本自动缩小 | `Layout::shrink_text` + `min_text_scale` | 高度确定时按 5% 步进缩小字号，直到文本高度不超过内容盒；下限受控 |
| 颜色插值 | `Style::text_mix` / `fill_mix` / `border_mix`（`ColorMix`） | 在 from/to 两个主题色之间做线性 sRGB 插值；amount ∈ [0,1]；优先于对应 token |
| 分配剩余空间 | `xun::SizeSpec::fill(weight)` | `row` 宽度 / `column` 高度；父轴必须有界 |
| 增量布局 | `xun::LayoutCache` + `Engine::solve(..., &cache)` | 调用方持有；节点子树签名 + 环境 + roles/theme 身份；命中时复用测量和诊断 |

当前是实验性 header-only 求解器（当前范围已验收并持续扩展）；明确的未接入
边界见 [`XUN-WEI-FENG-STYLE.md`](XUN-WEI-FENG-STYLE.md) §15.1 与
`xun::catalog().limitations`（当前 4 条：`no_global_role_registry`、
`no_rtl_or_absolute_positioning`、`no_paint_extensions_in_xun`、
`no_interactive_state_machine`）。其中 `no_interactive_state_machine` 指
求解器不持有交互状态真源；交互值由宿主经公开 behavior reducer /
`InteractionContext` 驱动。

## 5. 单位、空间与生命周期

- **Canvas 逻辑坐标**：`Canvas` 绘制调用使用的窗口内容坐标；窗口捕获的
  像素尺寸要乘 scale。
- **path-local**：渐变、Image Paint 的 image rect、conic 中心等在这种局部
  坐标中；Canvas 变换在绘制时作用。
- **文字坐标**：`Text::draw` 是段落 top-left；旧式
  `Canvas::draw_text` 的 `y` 是基线。
- **返回值**：`Text::draw` 成功返回 `expected<TextLayout>`，`Path` 构造和绘制
  函数返回 `expected`；不要默认它们是 `void`，也不要忽略错误。
- **资源生命周期**：`Image`、`Gradient`、`Material`、`Layer`、旧式 `Texture`
  的公开创建需要活动 Canvas；句柄在最后一次绘制调用返回后即可销毁，GPU
  texture/uniform slot 释放延迟到帧完成，但销毁后不能再用句柄。`Layer` 若
  之后还要绘制，必须先清除或替换它保存的 MaterialId。
- **相机/捕获**：`capture_next` 回调收到整窗口、预乘 BGRA8；
  `capture_next_async` 在后续帧递送同一语义且不阻塞当前帧；LAP
  `render.snapshot` 的帧由宿主提供。
- **状态所有权**：应用/UI 拥有焦点、文本选区、Canvas 状态；World 持公共
  语义快照；不要在两个地方写两份真源。

## 6. 尚未实现，不要对模型承诺

- 桌面 window source 的窗口级输入焦点隔离/UUID 身份比对：window source
  只隔离捕获，输入仍是 seat 级并受当前焦点影响；当前只校验
  source_type、mapping_id 与 EIS ready（见 DESKTOP.md）；
- 颜色/位图字形的矢量轮廓替代；
- 把 Canvas 当作 Qt/GTK 式控件/布局树的用法；
- 任意用户 draw callback 或未受控的 GPU 扩展；
- MCP server（当前不实现；LAP 是 Agent/AT 入口）。

## 7. 选择入口的规则

1. 用户说“画……”：先用 Canvas 的 Path/Paint/Layer/Text；
2. 用户说“做一个按钮/卡片/界面”：优先 UI 快速入口 + Theme；
3. 用户说“让程序可观察/可操作”：用 World + LAP，`describe` 先行；
4. 用户说“看画得对不对”：先 `observe.snapshot`，再
   `render.snapshot`/`lap probe --capture`；
5. 只有结构观察不够时，才考虑可选 debug 模块与 GDB。

## 8. 地基词：错误、重试、时间与成本

### 8.1 错误与重试

- JSON-RPC 的 `-32000` 不是“都重试”。`render provider is not ready; retry
  request` 是可等待的瞬时状态；`renderer is not attached to this world`、
  `render handler failed: ...`、非法结果等是永久错误，应先修复能力/provider
  或放弃。`lap` 只对可重试的 `not ready` 自动等待。
- 失败时先看错误文本，不要把“没有 render provider”藏进一个很长的超时重试。
- `observe.snapshot` 的 `seq` 用于判断 World 是否真的前进；`time.control` 的
  `ms` 单位是 World 时间；`render.snapshot` 可能返回上一次缓存帧。状态变化
 先看 `observe`，再用轮询的帧或 `frame_changed` 验证视觉变化。
- LAP 单客户端输入超过 1 MiB 会返回 `INVALID_ARGUMENT` 并关闭服务；响应/
  通知超过 4 MiB 返回 `-32002 response exceeds server output limit` 并保持
  连接。不要据此无限重试大请求，先用 `observe`/artifact 缩小观察范围。
  `scripts/lap` 客户端也使用同样的请求/响应边界，并把超限报告为明确的
  `LapError`。
- `Gradient`/`Image`/`Texture`/`Layer`/`Material` 的 GPU 销毁已经延迟到
  帧完成；仍不能在销毁后继续使用 CPU 句柄。`Layer` 若在下一帧继续绘制，
  必须先清除或替换已销毁 Material 对应的材质；不要用已经失效的句柄做
  LAP/CanvasAgency 同步。

### 8.2 成本与资源

- 区分三类资源：**静态资源**（同一个 Canvas 生命周期内可复用的
  `Gradient`/`Image`/`Text`/`Material`）、**帧内一次性资源**（最后一次
  绘制调用之后即可销毁句柄）和**一次性绘制对象**（`Path` 等）。静态资源
  不要每帧重建；`Gradient`/`Image`/`Texture`/`Layer`/`Material` 的 GPU 销毁
  延迟到帧完成，Material 句柄可在最后一次绘制后丢弃。
- 帧作用域 arena 不是生命周期安全伞，只是组织和复用方式：每帧清空并重建
  渐变等 GPU 资源仍会产生分配成本。能静态缓存的资源跨帧持有，否则先用
  真实帧基准测量。当前 8 面板/92x64 Image 的基准中，Gradient/Image 每帧
  重建约 0.077/0.017ms，低于每帧新路径几何约 20.8ms；更大资源仍需另测。
- `CanvasAgency` 每帧 sync 一次；World 会对相同节点内容去重（不会无故
  bump seq），但 sync 仍会遍历并比较节点。不要在同一个帧中重复 sync。
- 窗口捕获、BGRA→PNG 编码都是 I/O 成本；只在需要时 `render.snapshot`/
  capture。`lap` 对不透明帧有快速路径，透明帧才逐像素反预乘。
- 复杂绘制的成本：Paint 8..12 会建临时整画布 Layer；Paint filter、路径
  掩码、Layer blur/mask 的成本随区域增长，不能假设是免费的。

### 8.3 公共边界与 ABI 方法论

- **ABI 方法论**：用快照、编译/链接验证、公开索引和差异记录维护公共边界；
  快照记录当前事实，测试发现漂移，索引让人类和 LLM 能查到，差异让变化可见。
- **公共契约相容性**：人类或 LLM 只依据公开头、文档、索引和示例，能够编译、
  链接、运行并通过测试；不承诺旧二进制或旧源码无需迁移。
- **冻结**：一种可独立选择的版本政策，不是上述方法论的终点；当前不设 ABI
  冻结目标。不要因为“未冻结”就假设接口不可查，也不要因为“有快照”就假设
  接口永不改变。
- **接口变化**：必须同步公共头、符号/头快照、LLM-API 索引、契约、示例、
  测试与迁移/决策记录；发现漂移时先回到当前公开事实，而不是凭记忆猜。
- 规范细则见 [ABI-POLICY](ABI-POLICY.md) 与
  [PRINCIPLES](PRINCIPLES.md)；本词表只给模型入口。
