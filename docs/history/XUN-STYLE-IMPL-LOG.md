# XUN Style 原始落地阶段与验收记录（归档）

> 归档说明（2027-01-02）：本文保存原 XUN 样式文档中的落地阶段计划与原 15.1~15.3 实现及验收批次记录。当前样式契约以原位文档第 0 至 13 节为准，本文仅作历史追溯。

---
## 14. 建议的落地顺序

### Phase 0：冻结词汇（只写设计/测试）

- 本文件的 v0 词汇表：kinds、roles、tokens、layout modes、diagnostics、
  limits；
- 画清与 World/LAP/既有控件的边界；
- 建一个 320/600/900 宽卡片的书面例子。

### Phase 1：最窄垂直切片

- `row`/`column`/`box`/`text`/`custom` 或最小集合；
- `Hug`/`Fixed`/`Fill`、min/max、gap/padding、wrap、clip；
- 用现有 Theme token + 文本测量实现 StyleResolver/LayoutSolver；
- `xun.measure`、`xun.solve`、`xun.inspect`、`xun.validate` 的 C++ API；
- 只输出 headless Snapshot，不先改 renderer。

### Phase 2：渲染适配与现有控件

- 把 Snapshot 映射到现有 Painter/Canvas；
- 先让现有 button/card 等成为 `custom` leaf 或 recipe；不重写它们；
- 用真实窗口 + 像素回归验证。

### Phase 3：LLM 工具面

- JSON schema、catalog、patch/diff/hit、detail 过滤和 limits；
- 由应用 command 提供给 agent，LAP 不变；
- 生成一个小场景的 inspect 输出作为 LLM 自纠错例子。

### Phase 4：增量与更多节点

- 节点级 measure/line cache、diff 精确失效；
- grid/overlay/scroll/rich text 完整化；
- 根据基准决定是否需要增量布局，不提前做复杂运行时。


## 15.1 实现现状（header-only，持续扩展）

以下保留 Phase 1 最初切片的清单，随后按 B 编号持续扩展；当前能力以
`xun.hpp`、`xun_json.hpp`、`xun_interaction.hpp`、`xun_accessibility.hpp`、
公开测试与 `catalog()` 为准。B-791..B-820 进一步补齐最小/最大尺寸、换行、
grid 跨格、文本样式覆盖、虚拟化、交互绑定、C ABI 会话、World/AT-SPI 投影、
why/where、`set_interaction` patch 与 itemized 控件几何契约。实现是单头文件、
无窗口/GPU/World/LAP 依赖的
[xun.hpp](../../include/libliui/xun.hpp)：

- `row` / `column` / `text`；
- `Hug` / `Fixed`，以及在父级对应轴有界时的**加权 Fill**（主轴与跨轴）；
- `padding` / `gap` 的 `SpaceToken` 或 literal；
- `Role` 到 `Theme` 语义色/文本 role 的解析，支持节点显式 override；
- 通过公开 headless `libliui_core_text_context` 做真实文本测量；
- 通过新增的公开行盒查询取得每行 rect、baseline 与 UTF-8 字节范围，
  `TextBlock::lines` 直接保存；硬换行不计入前行范围；
- 结构化诊断：重复/空 id、文本子节点、无界 Fill、内容/文本溢出、样式解析
  失败等；
- C++ `Engine::create` / `Engine::solve` 与 `SolvedNode` 查询；
- `catalog()` 公布当前 kind/role/size/diagnostic 编码、features 与 limitations；
  B-665 又公开 22 个 ThemeColor、9 个 TextRole、6 个 spacing token 名称；
  B-680 允许 `catalog_to_json`/`xun.catalog` 附带 Engine 的 spacing token
  数值；
  `inspect(plan, id)` 返回节点副本和该节点诊断；`validate(plan, min_contrast)`
  复制布局诊断并追加 sRGB 文本对比度检查（`contrast_low`）；
- `Engine::measure(theme, node, viewport)` 返回单节点 box/文本/诊断；
  `hit_test(plan, x, y)` 返回最深层命中节点及文本节点内的行范围和 UTF-8
  字节范围；B-705 起 `HitResult::chain` 还给出“最深层 → 祖先 → 根”的
  命中链，应用可选第一个可交互祖先；`Engine::hit_test` 额外通过 headless
  text context 返回精确
  `byte_offset`；B-703 起 `Node::hit_transparent` 可让节点及其子树不参与
  hit-test（只影响命中，不影响布局/绘制）；`Engine::text_caret`/
  `text_selection` 返回绝对坐标的 caret 与选区矩形；
- `patch(scene, ops, expected_revision)` 是不可变场景的原子编辑：按稳定 id
  执行 `SetText`/`SetRole`/`SetSize`/`SetPadding`/`SetGap`/`SetStyle`/
  `SetLayout`/`SetStateStyle`/`SetLeaf`/`SetRoles`/`SetState`、
  `InsertChild`/`RemoveNode`；失败返回结构化诊断，不产生部分修改，
  成功后 revision+1；
- `diff(before, after)` 按稳定 id 比较两个 Plan，报告节点增删、kind/box/
  style/text 变化及新增/消失的诊断；
- `Kind::custom` 叶子：`Node::leaf` 保存调用方定义的叶子名；布局要求显式
  Fixed/Fill 尺寸，`draw_plan(canvas, plan, leaf_draw)` 把实际绘制委托给
  调用方回调；也可用调用方拥有的 `LeafRegistry` 按 leaf 名登记回调；
  回调拿到原始 `libliui_core_canvas*`，可在帧内用
  `core::Canvas::from_native` 转成 `ui::Canvas` 后调用 `ui::*` 控件绘制
  （B-721）；
  未提供回调时返回 `UNSUPPORTED`，不静默丢弃；
- `Kind::overlay`：所有子节点共享同一内容区并从内容原点开始叠放；尺寸由
  子节点最大值（Hug）或自身 Fixed/Fill 决定；`align_x`/`align_y` 支持
  start/center/end；
- `row`/`column` 也使用同一对齐字段：row 的 `align_x` 是主轴组对齐、
  `align_y` 是交叉轴子项对齐；column 的 `align_y` 是主轴组对齐、`align_x`
  是交叉轴子项对齐；只做 start/center/end，不含 space-between；
- `Kind::grid`：按固定 `Layout::columns` 和 `gap` 行主序排列；宽度为
  Fixed/Fill 时等分单元格，宽度 Hug 时按列内子节点最大宽度；子节点宽度
  Fill 可占满单元格；grid 高度 exact 时，子节点高度 Fill 按所在行
  fill 权重和分配剩余行高（宽度 Hug 时先探测列宽）；高度 Hug 时仍触发
  `fill_not_supported`；
- B-724 起 grid 的 `Style::fill` 只覆盖内容盒，不包含 grid padding；其他
  容器（card / column 等）仍覆盖整 box；
- `Kind::scroll`：`scroll_axis` 为 vertical/horizontal 的视口；滚动轴子节点
  按无界约束测量，`scroll_x`/`scroll_y` 显式偏移并按内容范围 clamp；Plan
  输出 `scroll_extent_width/height` 与 clamp 后的偏移，绘制和 hit-test 都在
  内容区 clip 内；
- `Kind::image`：节点只保存 `image` 资源名和显式/有界尺寸，headless solve
  不需要 GPU；`ImageRegistry` 由应用拥有，`DrawResources` 把 image 与
  custom leaf registry 一起交给 `draw_plan`；缺少纹理返回 `UNSUPPORTED`；
- 显式 `State`（hover/pressed/focused/selected/disabled/loading/invalid）与
  `StateStyle`：节点只接受调用方给的单一状态；状态覆盖在 role→node.style
  之后按其对应字段合并，无 `:hover`、绑定或全局状态注册表；
- `Scene` 可携带 `RoleRecipe`（name/style/state_style）；节点可用
  `Node::role_name` 引用，缺失时产生 `unknown_role` diagnostic；解析顺序
  为 role base/recipe state → node.style → node state_style；B-698 起重复
  或空的 recipe 名会产生 `duplicate_role_recipe`/
  `empty_role_recipe_name` warning；
- 文本节点支持 `Layout::max_lines` + `Layout::overflow`（`clip`/`ellipsis`）；
  省略号通过“候选前缀 + …”重新测量、二分选择最后可见行，原文本保留在
  `text_content`，显示替代串在 `text_display`；
- B-706 起 `Style::text_align`（start/center/end）作用于文本块内容盒：布局
  把文本块移入对齐位置并收窄 `SolvedNode.content`，绘制、hit、caret 和
  selection 共用同一坐标；当前是块级对齐，多行文本的各行仍从左端起排；
- B-709 起 `Node::spans` 支持同一文本节点内按 span 着色：span 只覆盖
  `text_color`，不改变字体/字号/排版的文本几何，测量、hit、caret 和选区
  仍使用整段文本；省略号显示模式目前回退为整段基础色，不保留 span 颜色；
- B-717 起 `TextSpan` 可带 `text_role`：每个 span 解析成独立的 `TextStyle`，
  测量、行盒、绘制、hit、caret 和选区使用同一组 runs；`text_scale` 仍按基础
  span 的比例作用于各 run；B-718 起省略号显示与 `shrink_text` 也保留逐
  span 样式，不再回退基础样式；
- B-725 起 `Style::font_family` 可为 `default` 或 `alternate`：alternate 使用
  公开字体描述中的 alternate 族，只有带该标志的文本切换；
- B-719 起 `Style` 增加 `ColorMix` 颜色插值：`text_mix` / `fill_mix` /
  `border_mix` 各自给出 `{from, to, amount}`，解析为线性 sRGB 插值后的
  实际颜色；amount 必须是有限值且位于 `[0,1]`，否则
  `color_mix_invalid` warning；mix 存在时优先于对应 token；
- B-710 起 `Layout::aspect` 在只有一条轴有确定尺寸时推导另一条轴：width
  明确则 height=width/aspect，height 明确则 width=height*aspect；两轴都
  明确时不改动，非正/非有限 aspect 产生 `aspect_invalid` warning；
- B-711 起 `Style::text_scale` 缩放解析后的字号；非正/非有限报告
  `text_scale_invalid` warning。它是显式缩放，不自动按容器做 shrink-to-fit；
- B-713 起 `Layout::shrink_text` 在高度确定时按 5% 步进尝试缩小字号，
  直到文本块不超过内容高度；`min_text_scale` 可设下限（默认 0.5）；它是
  文本专用的单节点 shrink-to-fit，不改变布局树其他节点；
- 可选 JSON 投影 [xun_json.hpp](../../include/libliui/xun_json.hpp)：无外部依赖
  解析 Scene、输出 Catalog/Plan/Validation JSON；未知字段/枚举严格报错；
  `run_tool` 提供 catalog/solve/inspect/validate/patch/diff/measure/hit/
  caret/selection 命令；B-682 起 `xun.catalog` 自描述 tools/fields，且
  每个工具只接受自己的参数；B-683 起 diagnostics 携带 repair suggestions，
  catalog 另列 patch_ops；B-684 起 tools 同时给出 required/optional/types；
  B-685 起 patch_ops 另有 patch_op_schema（每个 op 的 required/types）；
  B-686 起工具失败响应可带诊断 code/suggestions；B-687 起 patch 语义错误
  带 0-based operation 索引和 `patch.ops[i]` 路径；B-688 起 tools 还声明
  returns，未知/缺失工具与 inspect 缺节点也带 code/suggestions；B-689 起
  catalog 另含 scene_schema（Scene/Node/Layout/Style/…）；B-690 起 catalog
  diagnostics 也带 repair suggestions；B-692 起 catalog 另含 result_schemas
  （Plan/SolvedNode/Diagnostic/HitResult/…）；B-693 起含 tool_envelopes
  （success/error/ToolError）；B-696 起 ToolError 带 code_values；
- `draw_plan(canvas, plan)` 薄适配器：只调用公开 Canvas 的矩形填充、描边和
  text-runs 绘制，按节点顺序画 fill/border/text/children；不使用第二渲染路径；
- B-723 起 custom leaf 的尺寸诊断会指明明宽 / 高 / 两轴未定界，不再给出
  容易误读的同值数字；
- B-730 起 `Scene::animations` 保存命名 `ui::AnimatedValue` 通道；
  `Style::opacity_channel` 与 `ColorMix::amount_channel` 引用通道，solve 时读取；
  缺失报 `animation_channel_missing` 并回退到字面量。通道由宿主推进，不是自动时钟；
- B-731 起 `ui::AnimatedValue` 自带 `response`/`bounce`，可 `advance(dt)`；
  `Scene::advance(dt)` 统一推进全部通道；B-741 起 `Scene::advance_to(now)` /
  `Engine::solve_animated(..., now)` 由 Scene 自己按绝对单调秒计算 dt，宿主不再手算帧差；
- B-732 起 `Kind::ui` 的 `ui="chip"` 可用 `ui::measure_chip` 自动测量 hug 轴；
- B-736 起 `Layout::scroll_x_channel` / `scroll_y_channel` 读取 Scene 动画通道，
  在测量阶段 clamp 后写入 Plan；
- B-737 起 `Style::scale` / `scale_channel` 在绘制时围绕节点中心做仿射缩放；
  box / 命中 / World 不变；scale <= 0 或非有限值报 `scale_invalid` 并回退 1；
- B-729 起 `Kind::ui` 的 `ui="button"` 可用 `libliui_core_text_context_canvas` 构造
  临时 `ui::Canvas` 调用 `ui::measure_button`：未定尺寸的轴自动测量；其他
  UI 控件仍需显式尺寸；
- B-728 起新增 `Kind::ui`：`Node::ui` 指向 `UiRegistry` 中注册的 ui 控件；
  节点拥有 id、显式尺寸、命中与 World 投影，绘制回调收到 theme-aware
  `ui::Canvas`；`DrawResources::ui` 携带注册表，注册表由调用方拥有；
- B-704 起 custom/image leaf 绘制失败只影响该节点，并可在 `DrawReport` 中
  查到失败节点、结果码和消息；兄弟与后续子树继续绘制，不再一错全停；
- B-708 起 `Node::layout_exempt` 让节点不参与父级流式布局：不占 row/column/
  grid/scroll 的流、gap 或溢出预算；父级最终尺寸确定后再按父内容盒测量并
  放置，原 child 顺序保留，所以 popup 可画在内容之上、背景可画在内容之下；
  适合浮层与卡片背景，不再需要宿主单独建 Scene；
- `Style::radius` 走现有圆角 fill/stroke；`Layout::clip` 在内容区通过公开
  Canvas `push_clip`/`pop_clip` 显式裁剪（Plan 的 `SolvedNode.clip` 可查）；
- 可选真实窗口示例 `examples/xun-card/main.cpp`（target
  `libliui_xun_card_demo`）：在真实 Wayland frame 回调中 solve 并 draw；
  B-668 起同时展示 Scene role recipe、grid、custom leaf 回调和 radius；
  B-701 起用程序生成的 texture 演示 `Kind::image` + `ImageRegistry` +
  `DrawResources`；
  引擎不因该示例变成常驻/可见层；
- `core.xun` headless 测试。

**尚未实现**：全局 role registry（另有 `no_rtl_or_absolute_positioning`、
`no_paint_extensions_in_xun`、`no_interactive_state_machine`；当前 4 条见
`catalog().limitations`）。求解器仍是有意的轻量实现，不持有 UI 真源，也不
强迫应用迁移；交互状态由宿主经公开 behavior reducer / `InteractionContext`
持有。

## 15.2 验收记录（B-669，2026-12-21）

当前长期目标的验收范围已完成：巽为风可作为 LLM 的纯值、headless 样式/布局
求解层使用，并能通过现有 Canvas 接入真实窗口。

验证命令：

```sh
cmake --build build --target libliui_xun_test libliui_xun_draw_test \
  libliui_xun_json_test libliui_xun_card_demo -j 4
ctest --test-dir build -R \
  '^(core\.xun(_draw|_json)?|core\.cpp_application|core\.abi_symbols|core\.abi_headers|core\.abi_inventory|core\.llm_api_index)$' \
  --output-on-failure
```

- Debug 与 Release 的 8 项相关测试全部通过（`core.xun`、`core.xun_draw`、
  `core.xun_json`、`core.cpp_application`、ABI 符号/头/清单、LLM API 索引）；
- `libliui_xun_card_demo` 在真实 Wayland 会话启动，`spectacle` 截屏确认
  Scene role recipe、grid、custom leaf accent pill、radius、image 渐变
  资源块与文本可见（B-701）；
- 文档链接检查 123 个文件、822 个链接、0 缺失；核心 C ABI 无新增符号
  （仍为 32 共享库、721 符号、230 公开头）。

已具备的闭环：

- 值模型：Scene/Node、grid/overlay/custom/text、Hug/Fixed/weighted Fill、
  padding/gap、radius/clip、align；
- 样式：Theme token、Role/Scene role recipes、state/state_style、
  catalog token 词表；
- 文本：headless text context、行盒/baseline/字节范围、max_lines/ellipsis；
- 查询与修复：solve/measure/inspect/validate/patch/diff/hit；
- 增量：可选 `LayoutCache`（子树签名 + 环境 + role recipe + theme/engine
  身份），命中时跳过重测并恢复诊断；
- 机器工具：JSON Scene 输入、Catalog/Plan/Validation 输出、`run_tool`
  分发 catalog/solve/inspect/validate/patch/diff/measure/hit；
- 真实 UI：draw_plan 与 custom leaf 回调，真实窗口示例通过。

当前 `catalog().limitations` 已明确列出未接入项。这里的“limitation”是
已决定的边界，不是待办承诺：

| limitation | 不接入的原因与替代 |
|---|---|
| `no_global_role_registry` | role recipe 是 Scene 值，不做全局注册表；需要跨场景共享时由应用保存/传入 `roles`。 |
| `no_rtl_or_absolute_positioning` | row/column 保持确定的 LTR 流；overlay 只提供共享原点与 start/center/end，不做任意 inset/z-index。RTL 和绝对定位由应用/UI 容器负责，或在有真实需求后新增明确协议。 |
| `no_paint_extensions_in_xun` | 巽为风负责布局语义和样式解析，不复制 Canvas 绘制模型；渐变、滤镜、blend、box shadow、旋转/平移和图片 object-fit 由 Canvas、`Kind::ui` 或 custom leaf 负责；节点只支持统一 scale。 |
| `no_interactive_state_machine` | state 是调用方显式输入；hover/pressed/focus/键盘、事件绑定和滚动惯性不属于纯值求解器。应用通过 `State`、`AnimatedValue` 和自有事件循环驱动。 |

此外，图像节点的 object-fit/裁剪、任意非主题颜色、滚动条、表格/虚拟列表、
响应式 breakpoint 等相邻能力也不在当前接入范围，原因同“绘制留在 Canvas、
语义和交互留在宿主”的边界；不要把它们误当成已有功能。

## 15.3 收尾回归（B-681，2026-12-21）

- Debug/Release 各 8 项相关测试通过：`core.xun`、`core.xun_draw`、
  `core.xun_json`、`core.cpp_application`、ABI 符号/头/清单、LLM API 索引；
- `libliui_xun_card_demo` 在真实 Wayland 会话启动并截图确认可见；
- 文档链接检查 123 个文件、822 个链接、0 缺失；
- 当前 limitations 的处理决定：
  - `no_global_role_registry`：保留；role recipe 是 Scene 值，不走全局注册；
  - image 资源：B-699 已补；节点只存资源名，纹理所有权仍归应用的
    `ImageRegistry`；
  - 高度 Hug 的 grid 行高 Fill：B-799 已实现；先用 Hug 探针测内容高度，再按
    行/跨行分配高度重测 Fill 子项，不创造额外剩余高度，也不再报告旧
    `fill_not_supported`。
  - scroll 虚拟化：B-800 已接入显式 `virtual_item_extent`/`virtual_overscan`；
    仅求解可见范围并保留完整滚动 extent，未设置统一项尺寸时保持全量测量。
    B-814 追加 `source_index/source_child_count`，交互 item_index、a11y selected
    与绘制坐标都使用原始映射，不为 offscreen 伪造 SolvedNode。
    其余 limitation 仍在 `catalog().limitations` 中声明；不把“未实现”包装成
    后续必做。

