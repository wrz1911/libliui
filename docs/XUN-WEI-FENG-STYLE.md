# 巽为风（Xun Wei Feng）Style 引擎

> 状态：实验性设计文档 + header-only 实现（当前范围已验收并持续扩展）；
> 尚不构成稳定 ABI、
> 已承诺 API 或新的 LAP 协议。实现见
> [include/libliui/xun.hpp](../include/libliui/xun.hpp)、
> [xun_json.hpp](../include/libliui/xun_json.hpp)、
> [xun_interaction.hpp](../include/libliui/xun_interaction.hpp) 与
> [xun_accessibility.hpp](../include/libliui/xun_accessibility.hpp)，仍有意保留的切口
> 见下文“实现现状”。名字同时是项目代号和实现约束（见下文“为什么叫巽为风”）。
>
> 相关文档：[LLM-NATIVE.md](LLM-NATIVE.md)、[THEMING.md](THEMING.md)、
> [PUBLIC-UI-CONTRACT.md](PUBLIC-UI-CONTRACT.md)、
> [layout.hpp](../include/libliui/ui/layout.hpp)、
> [text_layout.hpp](../include/libliui/ui/text_layout.hpp)、
> [document_flow.hpp](../include/libliui/ui/document_flow.hpp)。

## 为什么叫巽为风

巽为风：风无处不在，却通常看不见；木生火，火要借风势。这个引擎也应当如此：
它不是用户能看到的界面层，也不是必须常驻的运行时；它不持有窗口、不持有
World、不创建后台服务、不要求注册。它只是一套 headless、纯值、可选的求解
能力，嵌在任何入口、任何帧、任何测试里。调用时，它把 Scene、主题和显式
状态求解成布局、样式、行盒和诊断，让 Canvas/UI/应用把界面立起来；不调用
时，它不存在。

- **风看不见**：默认没有可见 UI、没有独立进程、没有第二协议、没有隐藏真源；
- **风无处不在**：任何语言、模块、测试或工具只要能传 Scene 值就能接入；
- **风助火势**：只负责求解和诊断，不替真实 UI/应用决定语义；
- **木生火**：现有 Canvas、控件、Document 和应用代码是木；巽为风不重写它们，
  只让它们更容易被 LLM 点着。

因此“巽为风”不是品牌化前缀，而是实现约束：隐形、轻、headless、无状态、
可注入、可退出。

## 0. 一句话

**巽为风是给 LLM 用的、纯函数式的样式与布局求解器，不是 CSS，也不是 QML，
更不是一种需要另外解析的 UI 语言。**

它接收显式的场景值、主题 token、显式状态和可用区域，返回：

- 解析后的样式（StylePlan）；
- 计算后的布局（LayoutSnapshot：box、行盒、裁剪、滚动、命中映射）；
- 结构化诊断（为什么溢出、为什么换行、哪个 token 来源、哪个约束冲突）。

LLM 用 C++ 值 API 或等价 JSON 工具写过一次，之后可以在不渲染、不开窗口的
情况下 `measure`、`solve`、`inspect`、`validate`、`diff`，最后才交给现有
Painter/Canvas 画。**引擎不解析自然语言，不执行表达式，不持有界面真源。**

## 1. 为什么需要它

当前已经有“砖和材料”：

- Canvas/Painter 提供 Path/Paint/Layer/Image/Text 等绘制原语；
- [theme.hpp](../include/libliui/ui/theme.hpp) 提供颜色、度量 token 与
  `TextRole`；`text_style(theme, role, color)` 已经说明“按角色取样式”；
- [layout.hpp](../include/libliui/ui/layout.hpp) 提供 flow/grid、宽度类、
  浮层放置、像素对齐、重叠检测；
- [text_layout.hpp](../include/libliui/ui/text_layout.hpp) 提供多行文本
  测量/光标/选区；[document_flow.hpp](../include/libliui/ui/document_flow.hpp)
  提供文档条目的缓存布局、滚动、命中与选区；[document.hpp](../include/libliui/ui/document.hpp)
  提供富文本块；
- 公开控件是 recipe/reference，不强制所有作品使用。

但“水电工”还缺工具：

- 样式逻辑分散在控件和调用方里，没有统一的 role/state/token 解析结果；
- `layout::*` 需要调用者先给每个 item 的 width/height，只返回 rect，不是
  场景求解；
- 文本测量、文档流和控件绘制之间没有同一份可查询的行盒/命中映射；
- 没有“为什么这里被裁掉/为什么换行/哪个约束把它压成零宽”的结构化诊断；
- 没有 revision、patch、diff、inspect 这类 LLM 自纠错需要的工具。

因此巽为风要补的是**可求解、可检查、可增量的中间层**，不是再实现一个
渲染器或 shaper。

## 2. LLM-first 的设计约束

因为目标读者是 LLM，以下约束优先于“手写方便”：

1. **机器可读优先**：稳定 id、枚举、类型化值、显式单位、结构化诊断；
   不为简写/类 CSS 语法牺牲可解析性。
2. **纯求解**：同样的 Scene + token + state + viewport + scale + solver
   version 必须得到同样的 StylePlan/LayoutSnapshot。求解不读全局状态、不
   依赖窗口、不偷偷修改输入。
3. **不猜默认值**：每个默认都来自有限、可见、可查询的 token/recipe；
   未知 token、未知 role、未知字段是错误，不做“看起来差不多”的静默修正。
4. **局部可推理**：一个节点的样式只取决于节点显式输入、所属 role 和当前
   主题；没有远距离选择器、级联或隐式绑定。字体/颜色的局部继承只在明确
   的文本 run 内发生。
5. **作者值与计算值分离**：LLM 只写 author 值；box、换行、baseline、裁剪
   等 computed 值只读，不能作为输入反过来修改。
6. **headless**：measure/solve/inspect/validate 不需要窗口、GPU 或像素；
   `render` 是最后一步。
7. **可修订**：Scene 是值；patch 返回新 revision；diff 说明哪些节点、
   样式或布局失效；缓存和增量是优化，不是第二套真源。
8. **可失败**：任何失败要带节点 id、期望/实际数值和可执行修正建议；不能
   只有 `INTERNAL` 或布尔 `overflow=true`。
9. **可选且不夺权**：低层 Canvas 永远可用；现有控件/recipe 继续有效；
   World 仍是公共语义的唯一真源；LAP 不增加第二协议。
10. **可计数地逃逸**：核心词汇闭合；视觉自由通过显式 token、typed
    override、注册的 custom leaf 或直接使用 Canvas 获得，不通过一个任意
    `className`/style 字符串。

## 3. 非目标

- 不实现 CSS 解析器、选择器、级联、specificity、全局样式表或媒体查询；
- 不实现 QML 的绑定、表达式、JS、对象生命周期或回调运行时；
- 不重做 HarfBuzz/FreeType，不新建文本 shaper；
- 不接管焦点、输入、滚动惯性、选区状态机；这些仍由应用/现有控制器拥有；
- 不成为强制控件库或强制视觉主题；不要求所有 UI 都迁移进来；
- 不做通用约束求解器、任意锚点图、完整 CSS Grid/Flexbox 兼容；
- 不新增 LAP 方法/传输，不把布局树写回 World；
- 不要求每帧全量 solve；提供调用方拥有的 `LayoutCache`，按节点子树签名
  和环境约束复用未变化子树，不承诺完整 dirty-tree/UI 级增量。

## 4. 已有工作的结论

调研结论只取与本项目直接相关的部分，详见文末来源：

- **Design Tokens Format Module**（W3C DTCG 2025.10）把 token 定义为有名字、
  类型、值和别名的设计决策；别名解析与循环引用检测很重要。它是交换格式，
  不是运行时布局或 LLM 工具。巽为风借用它的 token 元数据/类型思路，不要求
  核心必须读写完整 DTCG 文件。
- **Agent-native / generative UI 的调研**（2026-08-25）观察到：A2UI v1.0
  的基础 catalog 只有 18 个组件、没有颜色/padding/width/className 等样式
  属性，使用闭合 schema 和命名空间 extensions；同时，模型写代码时默认会
  回到 Tailwind/CSS，且没有自动化视觉 oracle，模型自述不能作为验收依据。
  这支持“闭合核心 + 明确逃逸”和“确定性 validator”，但不支持把巽为风做成
  零样式词汇的聊天组件 catalog：libliui 的 LLM 是程序作者，需要保存视觉
  自由。
- 该调研还指出 MCP Apps 的标准 host palette 缺少 spacing/gap/density/
  hit-target 轴，且作者要自己报告 intrinsic height；这些正好应由本引擎的
  约束布局、measure 和 validate 提供，而不是交给作品手算。
- **Yoga** 证明一个嵌入式的 Flexbox 子集足以支撑大量界面；**Flutter** 的
  “constraints 向下、size 向上”约束模型也适合可预测的求解。巽为风不需要
  兼容 CSS 全部行为，只需要一套小、稳定、可诊断的布局协议。

## 5. 术语和数据流

```text
Theme token set + app role recipes
                 │
Scene value ────┼── StyleResolver ──→ StylePlan
  (author)       │
                 └── Measure + LayoutSolver ──→ LayoutSnapshot
                                                   │
                                            Inspect / Validate / Diff
                                                   │
                                            Paint/Canvas adapter
```

术语：

| 名称 | 含义 | 所有者 |
|---|---|---|
| `XunScene` | 作者写的值树：id、kind、role、内容、constraints、显式 state/style | 应用 |
| `XunNode` | Scene 的一个节点 | 应用 |
| `TokenSet` | 主题 token 的类型化值和元数据 | 应用/主题 |
| `RoleRecipe` | role + state → typed style 的命名映射 | 应用；核心给最小参考集 |
| `XunStylePlan` | 每个节点解析后的具体颜色/字号/间距/半径等 | 求解器派生 |
| `XunLayoutSnapshot` | box、内容盒、clip、行盒、命中映射、滚动指标 | 求解器派生 |
| `XunPlan` | StylePlan + LayoutSnapshot + diagnostics + revisions | 求解器派生 |
| `Revision` | Scene 被 patch 后的整数代次；不是布局缓存键的全部 | 应用/场景 |

Scene、StylePlan、LayoutSnapshot 都是**值**；没有任何隐藏的回调注册表或
“活的 UI 对象”需要 LLM 维护。

## 6. Scene 模型

### 6.1 节点

第一版只做少数节点；不足时通过 `custom` leaf 或低层 Canvas 扩展，不急着
堆控件：

| kind | 用途 |
|---|---|
| `row` | 横向排列、可选 wrap |
| `column` | 纵向排列 |
| `grid` | 简化网格（列数或最小列宽） |
| `overlay` | 同一区域叠放，用于徽标/遮罩/浮层占位 |
| `scroll` | 带 viewport 的滚动容器；滚动 offset 是显式输入 |
| `text` | 纯文本或 rich runs；使用现有文本 shaping/layout |
| `image` | 图片/intrinsic size/aspect |
| `rule` | 分隔线等简单叶子 |
| `custom` | 引用 catalog 中注册的 leaf（比如现有 button/card 组合）；参数是 typed data，不是任意回调字符串 |

`kind` 决定布局行为，`role` 决定语义/样式。不要用 `class` 或字符串包住
所有样式。

节点字段可以概括为：

```text
id       唯一、稳定、机器可追踪
kind     row/column/grid/overlay/scroll/text/image/rule/custom
role     语义/样式角色（应用命名空间也可）
layout   尺寸、padding、gap、对齐、wrap、overflow 等
style    显式 typed override；可省略，由 role recipe 解析
state    显式状态集合：hover/pressed/focused/selected/disabled/loading/invalid
content  text/image/custom 的参数；text 可含 rich runs
children 有序子节点
```

节点不包含 `box`、`lines`、`resolved_style`、`clipped` 这类 computed 字段。
如果工具结果需要它们，放进 LayoutSnapshot，不写回 Scene。

### 6.2 身份与修订

- id 在 Scene 内唯一；重名是 error。
- id 属于场景，不是进程地址，不依赖 vector 路径或内存位置。
- `patch` 接受 `expected_revision`（乐观并发）；成功后 `revision+1`，失败
  不产生半修改。
- id 可映射到 World node id 或应用对象 id，但映射是应用数据，引擎不负责
  创建/删除 World 状态。

### 6.3 文本内容

- 简单文本：UTF-8 string；
- rich runs：`text + role/color/emphasis/link` 的小型 run 数组，语义与
  `DocumentBuilder`/`Document` 对齐；
- 文本内容、换行、裁剪、行盒、命中、选区都由文本布局结果给出，不在 Scene
  中写 hand-computed line break。
- 第一版排版能力以现有 shaping/bidi/fallback 为基线；垂直书写、复杂基线
  对齐等如果是后续能力，必须显式标注而不静默降级。

### 6.4 状态

state 是显式输入值，不是 CSS `:hover`，也不是 QML 绑定。应用/World 决定
当前状态；StyleResolver 只把 state 映射到具体样式。状态集合和 role 的
支持情况由 catalog 公布，未知状态返回 suggestion。

## 7. 样式模型

### 7.1 Token

Token 是带类型、名称、值、可选别名/描述/弃用信息的语义值。建议最小类型：

- `color`
- `dimension`（逻辑像素、间距、半径、字距等）
- `fontFamily` / `fontWeight` / `fontSize`
- `typography`（type role 的组合；也可由 role recipe 组合）
- `shadow`/`elevation`
- `duration`（仅当后续需要状态过渡时）

Token 解析应在主题装载时完成一次：

- 别名可以解析，但必须检测循环；
- 未知类型/缺失值/类型不匹配是 error；
- `Theme` 对外仍是不透明对象；求解器接收的是已解析的 `TokenSet` 快照。
- 不提供 CSS 字符串、表达式或 `var()`；别名是结构化引用。

当前 `ThemeColor`/`ThemeMetric` 是起点。计划补充的语义轴至少包括：
`space.*`、`type.*`（字号/行高/字重）、`radius.*`、`border.*`、
`control.height`、`elevation.*`、状态叠色、`hit_target.min`。间距和密度
必须是一级 token，而不是散落在各个控件里。

### 7.2 Role recipe

`RoleRecipe` 是 `(role, state?) → typed style` 的命名解析表。它不是 CSS
类，也不是全局选择器：

- 一个 role 对应一个明确的 recipe；
- state 只是在声明过的键上选择值；
- 应用可以注册/覆盖 role（建议 `app_name.role` 命名空间）；
- 核心只给最小参考 recipe；现有控件/recipe 仍是可替换的；
- catalog 列出当前实际可用的 role、state、token 和 fallback。

### 7.3 StyleSpec

样式字段按语义分组，保持有限且 typed：

```text
typography: type_role/color_role/align/wrap/max_lines/overflow
surface:    fill/border/border_width/radius/elevation/opacity
spacing:    padding/gap（容器侧；具体布局规则在 LayoutSpec）
accent:     accent_role（可选）
```

每个字段只有明确的值形态：

```text
TokenRef("space.md")      # 主题内引用
Literal(value)            # 显式逃逸，值类型仍受 schema 限制
```

没有自由键值 map、没有 `style="..."`、没有 `className`。显式 literal
允许视觉自由，但在 `validate`/`diff` 中标记为 escapes；建议报告 literal
比例而不是把它们藏起来。

### 7.4 固定优先级，不做级联

解析顺序是固定的局部顺序：

1. 节点显式 StyleSpec（typed override）；
2. role recipe 对当前 state 的结果；
3. 主题给 role 的默认 token；
4. 缺失则 error（或由 catalog 明确声明的默认）。

没有祖先样式级联；只有显式的文本 run 继承文本上下文字段。布局容器不
偷偷把颜色、字体传给后代。

### 7.5 逃逸路径

视觉自由必须保留，但逃逸不能是一个无结构的洞：

- 应用注册 `custom` leaf / 现有控件 recipe；参数由它的 schema 约束；
- 节点可用 typed literal override；
- 需要完全自由时直接使用低层 Canvas/Paint，不要求经过巽为风；
- 若未来允许 extensions，使用一个命名空间化的有限对象，并把它计入
  diagnostics；**不允许任意 CSS/Tailwind 字符串**。

## 8. 布局与排版

### 8.1 尺寸与约束

第一版采用少而确定的尺寸模式：

```text
Hug              贴合内容
Fixed(length)    固定逻辑像素或维度 token
Fill(weight)     在父容器有界的主轴上分配剩余空间
Min/Max(length)  对 Hug/Fixed/Fill 结果做钳制
```

不提供 `%`、`calc()`、绝对定位、任意 anchor 图或 z-index。这样求解不
需要图论循环检测；Overflow 是明确策略而不是隐式行为。

容器选项：

- `row`/`column`：direction、wrap、gap、padding、主/交叉轴 align/justify、
  cross-gap；
- `grid`：列数 `columns` 或 `min_cell_width`、row/column gap、padding；
- `overlay`：子节点共享区域，显式 align/offset（offset 只是有界 typed
  值，不做自由定位）；
- `scroll`：axis、viewport；scroll offset 是应用传入的显式值；
- 共同的 `overflow`: `clip` / `ellipsis`（文本）/`scroll`（滚动容器）；
  不允许静默裁掉而不发诊断。

### 8.2 文本排版

文本节点返回：

- 行盒（每行 x/y/width/height、baseline）；
- 每个 style run 的范围内几何；
- 换行/断点、省略号位置、clip 范围；
- 文本偏移 ↔ 行/像素的命中映射；选区矩形由命中映射导出；
- 最小/最大/可用宽度下的内在尺寸。

实现上复用现有文本 shaping、`TextLayout`、`DocumentBuilder`/`DocumentFlow`
思路；不要在巽为风里另写一套 bidi/断行/字体回退。`DocumentFlow` 的缓存
测量、滚动、命中和跨条目选区是很好的先例，可把相同能力提升为场景
布局结果，而不是每个应用自己维护一套。

### 8.3 求解顺序

求解是纯 CPU、无窗口、没有隐含状态：

1. 校验 Scene、id、kind、role、token、state、limits；
2. StyleResolver 生成 StylePlan（不布局）；
3. 内在测量：文本/leaf 在给定宽度约束下的内容尺寸；
4. 自顶向下在 `row/column/grid/overlay` 中分配有界空间；
5. 得到最终宽度后测量文本行盒与高度，回填父尺寸；
6. 解析滚动、clip、overflow、行/基线位置、命中映射；
7. 生成 LayoutSnapshot + diagnostics。

初始版本的规则必须写清楚，不能靠“像 CSS 一样”的默契：

- `Fill` 必须有有界可用尺寸，否则 `unbounded_fill`；
- 多个 `Fill` 可按 weight 分配；最小/最大钳制后再按稳定顺序分配余数；
- 顺序只依赖 children 顺序和权重，不依赖哈希/内存地址；
- 布局坐标是逻辑像素；`scale` 作为输入，像素对齐发生在明确的最终步骤；
- 文本换行在最终可用宽度确定后发生，不能先按一个宽度折行再缩放；
- 不引入 `min-content`/`max-content` 全 CSS 语义；若后续需要，作为新
  constraint 明确加入并写测试。

### 8.4 增量与缓存

求解器本身是无状态的；缓存放在 Scene 的所有者或求解器外的 cache：

- 节点可缓存自己的 measure/line boxes；
- 键至少包含节点内容/约束/样式/主题 revision/scale；
- 修改一个节点不应重测无关子树；
- `diff` 报告变化的 style、box、行盒、诊断和失效集合；
- 不能把缓存结果当 author 值，也不能让缓存改变求解语义。

第一版先做正确、可复现的全量 solve，再根据基准引入增量。

## 9. 输出：Snapshot、Inspect、Diagnostics

`XunLayoutSnapshot` 至少包含：

```text
revision / theme_revision / solver_version
root
nodes[id] {
  parent, children, box, content_box, clip, visible,
  style (detail 可选), lines (detail 可选),
  scroll content/viewport, overflow, hit mapping
}
diagnostics[]
```

### 9.1 Detail 级别

为避免大场景返回几 MB JSON，`solve` 支持：

- `summary`：根尺寸、可见节点 box、诊断、溢出；
- `layout`：默认，含全部 box/行盒摘要；
- `full`：含解析后的 style/token provenance 与完整行盒；
- `nodes: [id...]` 或 `include: [...]` 过滤。

工具返回大小同样受公开的 limits 约束。

### 9.2 诊断

诊断是结构化的，不只是字符串：

```json
{
  "severity": "warning",
  "code": "text_overflow",
  "node": "body",
  "message": "body needs 312px but only 280px is available",
  "required_width": 312,
  "available_width": 280,
  "lines": 4,
  "suggestions": ["increase width", "allow ellipsis", "reduce type role"]
}
```

建议的诊断类别：

| code 类 | 例子 |
|---|---|
| schema/token | `unknown_kind`、`unknown_role`、`unknown_token`、`duplicate_id`、`type_mismatch` |
| layout | `unbounded_fill`、`constraint_conflict`、`zero_size`、`overlap`、`limit_exceeded` |
| text | `text_overflow`、`text_clipped`、`ellipsis_truncated`、`missing_glyph` |
| style | `contrast_low`、`hit_target_small`、`literal_escape`、`unsupported_state` |

`error` 表示不能形成可用 plan（无效输入、不可满足约束）；`warning` 表示
plan 可用但违反规则（裁剪、低对比、过小点击区）；`info` 记录钳制/回退/
逃逸。`validate` 可按严格度筛选，不允许把 warning 都升级成静默失败。

## 10. 工具契约

工具是 LLM 的“卷尺、墨斗、水平仪、验电笔、接线端子”。它们是同一套求解
器的两个入口：C++ 值 API（LLM 写程序）和 JSON schema（LLM 调工具）。

### 10.1 工具清单

| 工具 | 性质 | 作用 |
|---|---|---|
| `xun.catalog` | 只读 | schema、kinds、roles、states、tokens、layout 选项、limits、examples；可由类型/头文件生成 |
| `xun.patch` | 修改 | 以稳定 id 原子增删改 Scene；返回新 revision；支持 `expected_revision`；B-812 新增 `set_interaction` 对象设置/null 清除，无需删节点重建 |
| `xun.measure` | 纯查询 | 不建 Scene 也能测文本/leaf 的内在尺寸、最小/最大、行盒 |
| `xun.solve` | 纯查询 | Scene + theme + viewport + scale + state → StylePlan/LayoutSnapshot/diagnostics；B-813 在 parse/solve/patch 校验 InteractionBinding，item_count=0 自动取直接子项数 |
| `xun.inspect` | 纯查询 | 单节点副本与诊断（computed box、换行/溢出/冲突）；B-805 新增 `xun.why`，返回祖先链、相关诊断、裁剪者与重叠者 |
| `xun.diff` | 纯查询 | 两个 revision 的语义、style、layout、诊断差异和失效集合 |
| `xun.validate` | 纯查询 | 聚合 Plan 布局诊断、sRGB 对比度，以及 B-805 的交互命中区、完全裁剪与重叠规则 |
| `xun.hit` | 纯查询 | 点 → 最深层命中节点、命中链、文本行/字节范围；B-805 新增 `xun.where`，把矩形反向映射为可见节点、可见交集和深度顺序 |
| `render.snapshot` + GPU/present 基准 | 已有 | 验证真实渲染与呈现；巽为风不提供第二套渲染观察路径 |

当前实际 dispatcher 只接受完整 `scene`/`viewport` 求解（没有 `detail`/`nodes`
过滤）；`xun.patch` 返回新 revision，不允许隐式局部修改。工具可以批量接收
operation，避免一节点一次请求。

### 10.2 C++ 和 JSON 的关系

- C++ 侧用强类型 struct 和 `std::expected`，方便 LLM 生成的代码；
- JSON 侧是同一模型的机器投影，用于 agent 工具、LAP 应用 command 或外部
  checker；不引入第二套语义；
- 接口演进：第一版先完成 C++ 值 API + JSON schema；B-803 已追加独立通用
  C ABI 会话（`ui/xun.h/.hpp`），直接复用现有 JSON 工具语义，不复制求解逻辑；
  C ABI 仍属实验性公共边界，后续变化按 ABI-POLICY 直接重构（破坏性变更升对应库 SOVERSION），
  同步快照、测试与变更说明。
- 错误码/结构化诊断和 catalog 的命名应稳定、可版本化；工具结果带
  `schema_version`/`solver_version`。

### 10.3 与 LAP 的边界

LAP 已有 `describe`、`observe`、`render`、`act`、`command`；巽为风不是
第二个协议。若应用要让 agent 在运行时读取布局事实，由应用把
`xun.solve`/`inspect` 的结果作为自己的 command 响应或 World 投影暴露。
布局不进 World 真源，私有视图 id 不升级成公共协议字段。

### 10.4 最小示例

作者值只包含语义角色、约束和显式覆盖；没有 CSS 属性字符串：

```json
{
  "schema_version": 0,
  "revision": 7,
  "root": {
    "id": "root",
    "kind": "column",
    "role": "surface.panel",
    "layout": {
      "width": {"fill": 1},
      "padding": "space.lg",
      "gap": "space.md"
    },
    "children": [
      {
        "id": "title",
        "kind": "text",
        "role": "text.title",
        "text": "Deploy"
      },
      {
        "id": "body",
        "kind": "text",
        "role": "text.body",
        "text": "The new build will be published to the stable channel.",
        "layout": {"width": {"fill": 1}, "max_lines": 3, "overflow": "ellipsis"}
      },
      {
        "id": "actions",
        "kind": "row",
        "layout": {"justify": "end", "gap": "space.sm"},
        "children": [
          {
            "id": "cancel",
            "kind": "custom",
            "role": "action.secondary",
            "leaf": "app.button",
            "params": {"label": "Cancel", "state": "normal"}
          },
          {
            "id": "publish",
            "kind": "custom",
            "role": "action.primary",
            "leaf": "app.button",
            "params": {"label": "Publish", "state": "normal"}
          }
        ]
      }
    ]
  }
}
```

典型工具调用与结果：

```json
{"tool":"xun.solve","args":{
  "scene":"<上面的 Scene>",
  "theme":"dark",
  "viewport":{"width":360,"height":480},
  "scale":1.0,
  "detail":"layout"
}}
```

```json
{
  "revision": 7,
  "nodes": {
    "root": {"box": {"x": 0, "y": 0, "width": 360, "height": 184}},
    "title": {"box": {"x": 16, "y": 16, "width": 328, "height": 28}},
    "body": {"box": {"x": 16, "y": 52, "width": 328, "height": 60},
             "lines": 3}
  },
  "diagnostics": []
}
```

若 body 在更窄的 viewport 中超过 3 行，solve 仍返回 plan，但加入：

```json
{
  "severity": "warning",
  "code": "ellipsis_truncated",
  "node": "body",
  "available_lines": 3,
  "required_lines": 4,
  "suggestions": ["allow scroll", "increase max_lines", "reduce type role"]
}
```

## 11. LLM 工作流

推荐的闭环：

```text
xun.catalog
  → 建/改 Scene（通常由 LLM 写 C++，或 patch JSON）
  → xun.measure / xun.solve（headless）
  → xun.inspect / xun.validate
  → 通过现有 Canvas/Painter 渲染
  → LAP observe/render/GPU/present 观察
  → 按 diagnostics + diff 修正
```

关键点：

- “不好看”不是唯一反馈；先看确定性诊断（溢出、裁剪、对比度、点击区）。
- LLM 可以在不提交/不渲染的情况下试不同 viewport、theme、state、宽度类；
  这比在浏览器里截屏试错便宜且可比较。
- 模型自述不能作为验收；validator、golden snapshot 和真实帧才是证据。
- 界面不是唯一真源：World 语义、Scene 呈现、LayoutSnapshot 派生，各自
  职责清楚；应用决定把哪些语义映射到 Scene。

## 12. 性能、ABI 与视觉自由

- 全量求解必须可测量；对树做 measure/layout 基准，不以像素读回作为成本
  指标；
- 以 revision + 节点相关输入作为缓存键，后续再做精确增量；
- 工具返回大小有 limits，错误不返回无限递归或整棵树；
- 不改变 `libliui_core` 现有 ABI/World/LAP；新模块可选择 build option；
- 不强制显示任何主题；应用可注册自己的 token/role/recipe，核心只提供
  可读的参考实现；
- LLM 可随时退回 Canvas 原语和现有 widgets；巽为风失败不应导致“画不出来”。

## 13. 测试与验收

第一等验收是 **headless 的确定性结果**，不是只有一个像素基线：

1. `solve` golden JSON：固定 Scene/theme/viewport 的 box、行盒、诊断；
2. 不变量：同输入同输出；无叠加容器不重叠；Fill/Hug 规则；id 稳定；
   diff 只报告实际失效；
3. 文本：宽/窄/空/超长/缺字/省略号/选择/命中测试；
4. 错误：重复 id、未知 token/role/state、零/无限 viewport、限制超限、
   unbounded fill、约束冲突；
5. 渲染一致性：同一 plan 经 Canvas adapter 渲染后，像素/区域与现有
   `ui.graphics` 基线一致；
6. LLM 验收：cold/warm 两种会话下，给 catalog 能否从零建、patch、
   inspect、修正；统计步骤数和误判，不以模型自述为准；
7. 性能：solve/measure 的节点、文本字节、视口、行数扫描；避免把
   capture/GPU 读回混进纯求解基准。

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

## 15. 未决问题

1. 核心 role/state/token 的最小集合有多大？应用命名空间如何与企业/作品
   主题共存？
2. 是否允许 literal style 逃逸，以及是否把它计入验收告警？建议允许但
   标记、可统计。
3. 现有控件先作为 `custom` leaf，还是逐步抽成 role recipe？建议先
   wrapper，避免同时改控件库和引擎。
4. rich text 的 run 模型与现有 `DocumentBuilder`/`DocumentFlow` 如何
   精确对齐；选区/焦点仍由谁 owning？
5. `custom` leaf 的参数 schema 如何注册、如何进入 catalog、如何防止
   callback 成为第二套隐式状态？
6. 宽度类/密度/主题是 solver 输入还是 token 派生？未决，但必须是显式
   输入并进入缓存键。
7. RTL、垂直书写、基线对齐、表格/虚拟列表何时进入；进入前必须有明确
   goal 和测试。
8. 哪些信息进入 LAP/World，哪些只留在应用；建议布局永远只做投影，不
   进 World。
9. 是否自动“snap”错误 token 到最近合法值？建议默认 fail + suggestions，
   不静默替换；需要单独政策与基准决定 snap。

## 15.1 实现现状（header-only，持续扩展）

以下保留 Phase 1 最初切片的清单，随后按 B 编号持续扩展；当前能力以
`xun.hpp`、`xun_json.hpp`、`xun_interaction.hpp`、`xun_accessibility.hpp`、
公开测试与 `catalog()` 为准。B-791..B-820 进一步补齐最小/最大尺寸、换行、
grid 跨格、文本样式覆盖、虚拟化、交互绑定、C ABI 会话、World/AT-SPI 投影、
why/where、`set_interaction` patch 与 itemized 控件几何契约。实现是单头文件、
无窗口/GPU/World/LAP 依赖的
[xun.hpp](../include/libliui/xun.hpp)：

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
- 可选 JSON 投影 [xun_json.hpp](../include/libliui/xun_json.hpp)：无外部依赖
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

## 16. 来源

- [Design Tokens Format Module 2025.10](https://w3c.github.io/cg-reports/design-tokens/CG-FINAL-format-20251028/)：
  token 名称/值/类型/别名、循环引用与互换格式。
- [Agent-Native and Generative UI — how agents actually emit and reason about UI](https://raw.githubusercontent.com/gkoreli/nisli/ea43f23ad8f1f831f31b1edac8a133466889a53f/docs/research/nextgen/PRIOR-ART/04-AGENT-NATIVE-AND-GENERATIVE-UI.md)：
  A2UI 闭合词汇、机器读取属性、MCP Apps 缺 spacing/density 轴、模型自述
  不等同验收等外部证据（该文是第三方调研，不是 libliui 的实现证据）。
- [Yoga 研究笔记](https://github.com/PetarKirov/sparkles/blob/main/docs/research/ui-layout/yoga.md)：
  嵌入式 Flexbox 子集及其限制。
- [Flutter: Understanding constraints](https://docs.flutter.dev/ui/layout/constraints)：
  constraints 向下、size 向上。
