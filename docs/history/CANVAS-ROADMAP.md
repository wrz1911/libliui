# Canvas 功能推进路线

> **归档说明（2027-01-01）**：Canvas 既定路线 P0–P4 当前范围已于 2026-12-25 确认全部完成；P5 LLM 语言层已有独立现行文档体系。本路线文件归档保存能力审计、ImGui/Canvas-2D 对照结论、批次完成记录与“当前不做”后置项（如 Path 布尔/变形）的重开触发条件。现行绘图契约见 [`../CANVAS-CONTRACT.md`](../CANVAS-CONTRACT.md)，公开使用导航见 [`../CANVAS-USAGE.md`](../CANVAS-USAGE.md)，后续功能演进按 [`../DEVELOPMENT.md`](../ARCHITECTURE.md) 由真实需求驱动。

> 状态：工作路线（2026-12-19；2026-12-25 确认 P0–P4 当前范围均已完成，
> 剩余项按触发条件重开）。上级定位决定为 A-33；对象语义与边界仍以
> [`CANVAS-CONTRACT.md`](../CANVAS-CONTRACT.md) 和
> [`PRINCIPLES.md`](../PRINCIPLES.md) 为准。本文记录能力审计、对照结论与下一批
> 优先级，不是新增公共契约。

## 1. 定位

libliui 不做 Qt/GTK 式的控件库、布局库或应用框架。与 ImGui 的交集只在“每帧
直接提交绘制”的组织方式：它说明绘图 API 可以如何服务即时模式应用，而不是
说明 libliui 要复刻它的窗口、控件、停靠或对象树。

Canvas 的身份仍由三件事决定：

- **表达闭包**：Path/Paint/Layer/Image/Text/Material 能组合出目标图像；
- **扩展闭包**：应用能通过 Material 定义框架没有预想的 GPU 效果；
- **Agent 可学习闭包**：只凭公开文档、示例与测试即可生成并验证绘图程序。

Canvas 已经拥有比 ImGui 的 draw list 更完整的对象模型：Path 的曲线/填充规则、
GPU stencil 掩码、离屏 Layer、颜色空间和 Material 自定义管线都不是 ImGui
draw list 的内建能力。下一阶段的重点不是改成另一个 UI 工具包，而是补齐
Canvas 自身的功能缺口、降低即时使用的样板，并用真实帧数据决定性能优化。

## 2. 当前能力审计（2026-12-19）

| 能力 | 现状 | 主要缺口 |
|---|---|---|
| Canvas 状态 | save/restore 覆盖变换、clip、全局 alpha；legacy draw* 经临时 Layer 跟随变换 | 没有全局 blend/Paint/文字样式状态；当前风格由每次调用给出 |
| Path | 直线/二次/三次 Bézier/arcTo、rect/ellipse/circle/rounded_rect/arc 便捷构造、closed、nonzero/even-odd、精确 bounds/contains | 虚线描边与便捷形状已补；布尔运算、路径变形仍未提供（B-781 评估后暂不做）；文本轮廓由 Text outline Path 提供 |
| Stroke | 宽度、butt/round/square cap、miter/round/bevel join、miter limit | 虚线/offset 已补；几何级描边仍在 CPU 展平后生成掩码 |
| Paint | solid、两色/多 stop linear·radial·conic、image、CanvasPattern 模式（B-764）、Material；blur、color-matrix、shadow/glow；完整 Porter-Duff 13 模式（B-591、B-596；8..12 自动全画布 Layer） | 布尔/路径变形、Paint 更多滤镜；stop 插值采用既定预乘语义（有意偏离 Canvas 2D） |
| Layer | 全画布/局部离屏、嵌套、alpha、mask、blur、blend、color space、Material；blend 支持 source-in/out、destination-in/atop、copy（B-595） | 无独立 layer tree；符合不引入布局/控件树的边界；后五种只在层合成区域生效 |
| Image | RGBA8/RGBA16F、源颜色空间、wrap、mipmap、采样；Image Paint tile 与按轴 tile X/Y（B-590、B-597）；CanvasPattern 隐式原点/不缩放/独立 transform（B-764） | 无独立 pattern 资源；Pattern 复用 Image 对象与 shader 重复 |
| Text | 不可变 paragraph/runs、measure/draw/hit/selection/caret；bold/italic/underline/strikethrough/overline、run 级 family/weight、行高/字距、装饰颜色/厚度（B-592/B-598/B-757）；Text outline Path（B-593）与 outline_supported 能力查询（B-759）；BuiltLayout 缓存（B-594）；颜色/位图字形真实 BGRA 纹理回退与多颜色离屏像素验证（B-808） | 颜色/位图字形没有矢量轮廓，outline 保持 UNSUPPORTED；装饰/阴影不在轮廓内 |
| Material | 自定义 vertex/fragment、UBO、纹理槽、pipeline 缓存、Material Paint/filter | v0 缺口与下一批候选见 [`MATERIAL.md`](../MATERIAL.md)；无 ImGui 式任意用户 draw callback，以 Material/Layer 为受控扩展入口 |
| World | Canvas 状态/对象与 Agency 投影；B-764 所有者作用域关联既有 draw* 并发布 `:draw` 子节点 | 关联仍要求调用方显式 begin/end；不做自动推断 |
| 性能 | GPU fill mask、内容键缓存、LRU、微基准、真实窗口 CPU record/draw GPU/stencil GPU/present/interval median+p95（B-811） | 真正新几何的掩码仍同步生成；各阶段不能相加伪装总帧时间，高分段/复杂消费者触发重新评估 |

## 3. 对照结论

### ImGui 值得借鉴的部分

- **即时提交**：每帧按键鼠/窗口状态直接提交绘制，不要求应用维护控件树；
- **低样板原语**：draw list 提供 line/rect/ellipse/circle/bezier/image/text 等
  常用入口，并直接支持裁剪栈；
- **批处理意识**：ImGui 的 draw list 是命令/顶点批的抽象，官方注释明确提醒
  primitives 不自动做高层面裁剪，调用方要为大量图元做粗裁剪；一 command
  在无 callback 时通常对应一个 GPU draw call；
- **扩展出口**：提供 custom draw callback，但其语义是用户接管某段命令的
  GPU 渲染，不能直接成为 libliui 的公共 ABI（那会泄漏渲染后端与命令顺序）。

### Canvas 2D 值得补齐的能力

- 多 stop 线性/径向渐变与 conic 渐变；
- 虚线模式和 dash offset（本次 B-586 已落地）；
- 重复图像 pattern、更多合成/混合模式；
- 文本的完整布局、轮廓与更多样式。

### libliui 不照搬的部分

- 不做 Qt/GTK 式控件、布局、停靠、菜单树和应用框架；
- 不把 ImGui 作为依赖或模板，不公开原始 Vulkan draw callback；
- 不为每一个便捷形状增加独立的底层对象类别；Path 仍是几何的唯一来源。

## 4. 下一批优先级

### P0：路径虚线描边（已完成，B-586）

- `libliui_core_stroke_style` 追加 `dashes` / `dash_count` / `dash_offset`；
- 支持奇数模式重复、逐 subpath 重置、闭合轮廓接缝合并/闭合；
- 复用现有 caps/joins、CPU 掩码回退和路径缓存键；
- 旧 `struct_size` 保持实线行为。

### P1：渐变完备（linear/radial/conic 多 stop 已完成，B-587/B-588）

- 已落地的 linear/radial/conic 多 stop：新增不可变
  `libliui_core_gradient` / C++ `Gradient` 资源，stop 在创建时复制并稳定
  排序，首个/末个 stop 之外保持端点颜色；`Paint` 末尾追加
  `gradient_object`，旧 struct_size 继续走两色渐变；内部 2049×2 RGBA16F
  LUT 分别覆盖工作空间和 sRGB 非工作路径；
- conic 使用 `x0`/`y0` 作为 path-local 中心、`start_angle`（追加到 Paint
  末尾）作为从 +x 顺时针的弧度；两色 conic 与 Gradient 多 stop conic 都支持；
- 选择资源对象而不是内联借用数组，是为了让 GPU 纹理生命周期、引用关系和
  ABI 与 Image/Material 一致；Gradient 不自动投影到 World，应用需要时在
  语义对象上显式绑定；
- 渐变仍使用 path-local 几何，不变成另一套坐标系；
- 既定语义：渐变 stop 在引擎工作空间内按预乘 alpha 插值；这是 libliui 的
  明确选择（与预乘图元/合成管线一致），有意偏离 Canvas 2D 的非预乘规范；
  真实帧上的 LUT 采样成本仍是性能观察项，不是语义缺口。

### P2：即时绘制便利性（已完成，B-589）

- 已提供 `libliui_core_path_rect` / `ellipse` / `circle` /
  `rounded_rect` / `arc` 与 C++ `Path` 同名方法；
- `rect` / `ellipse` / `circle` / `rounded_rect` 追加新的闭合 subpath，
  不依赖当前点；`rounded_rect` 半径 clamp 到短边的一半；`arc` 在已有开
  subpath 时连接、否则新建，保持开放；正值 sweep 顺时针，幅值 clamp 到
  2π；
- 保持“法由框架，形由应用”：便利构造仍生成普通 Path 命令，不新增独立的
  椭圆/矩形底层渲染类别，继续共享填充、描边、clip、命中与内容键缓存；
- 公共 API 追加已同步 C ABI 头/符号快照和 C++ 封装，旧调用不受影响；
- 本轮未包含 per-corner 圆角、旋转椭圆参数或椭圆弧部分；可用
  `arc_to` 与 Canvas 变换组合，等真实需求再决定是否扩展签名。

### P3：合成、图像与文字（已完成，B-590..597、B-757..764）

- Image Paint 已通过 `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE`（C++
  `Paint::set_image_tile()`）支持 tile：忽略 image 矩形裁剪，按 Image 的
  wrap 模式在外部采样；repeat/mirror 形成重复图案，clamp 延伸边缘。tile
  矩形仍由 Paint 的 path-local 矩形显式给出；B-597 追加
  `IMAGE_TILE_X/Y` 按轴 tile，未选择轴保持裁剪并在外侧透明；
- CanvasPattern 模式已补（B-764）：`LIBLIUI_CORE_PAINT_FLAG_PATTERN`/
  `Paint::image_pattern()` 将图案锚定在 Canvas 逻辑原点，不随当前 Canvas
  变换缩放/平移；独立 `pattern_matrix` 与 `pattern_repeat` 控制像素映射和
  repeat/repeat-x/repeat-y/no-repeat；
- 组合模式已新增 destination-over、destination-out、source-atop、xor
  （B-591）：它们可在单个图元 quad 内用固定混合管线正确表达，且源 alpha 为
  0 时保留目标；Paint 的 4..7 模式通过 `paint.flags` bit 6 编码，C++
  `PaintBlend::destination_over/destination_out/source_atop/xor_mode`；
  Layer 使用相同 8 个值（B-595 再追加 source-in/out 等五种）；
- Layer 进一步支持 source-in/source-out/destination-in/destination-atop/copy
  （B-595）：Renderer 用对应 Porter-Duff 固定混合因子；这些模式只在层的合成
  区域生效，full-content Layer 才能覆盖整张 Canvas 的“清理源外目标”语义；
- Paint 也支持全部 13 个模式（B-596）：Paint 的 8..12 自动通过临时全画布
  Layer 合成，0..7 仍直接走逐图元固定混合；C ABI 用 `paint.flags` bit 7 作为
  第二扩展 blend 位；
- 已实现 CanvasPattern 式的隐式原点锚定/不缩放与独立 pattern transform
  （B-764）；仍使用 Image 对象而非独立 pattern 资源；
- Text run 视觉样式已补齐 bold/underline/strikethrough/overline（B-592）；
  装饰线位置优先使用 glyph 字体度量（FreeType underline、HarfBuzz strikeout、
  字体 ascender），缺失时回退近似公式（B-598）；不影响测量/命中/选区/光标；
- Text 轮廓 Path 已新增（B-593）：`libliui_core_text_outline` / C++
  `Text::outline` 复用 layout/shaping/fonts，输出 non-zero 填充规则的矢量
  glyph 轮廓；颜色/位图字形返回 UNSUPPORTED，装饰/阴影不在轮廓内；
- 文本轮廓能力查询已补（B-759）：`libliui_core_text_outline_supported` /
  C++ `Text::outline_supported` 只读扫描字形，不构造 Path；与 outline 共用
  face/颜色位图/加载/outline format/decompose 判定；返回 false 时调用方
  使用 `text_draw` 回退（彩色 atlas 保持原样），不改变 outline 语义；
  位图轮廓或纹理掩码仍不在当前 scope；
- Text 布局缓存已补（B-594）：`text_layout.cpp` 的 BuiltLayout 以 Fonts
  实例 ID、完整文本、run 样式/装饰/tag、fallback 与 max_width 为键做线程
  局部 16 项 LRU；跨 Painter/帧复用，布局不存 atlas UV；无公共 ABI 变化；
- 文本样式扩展已补（B-757）：斜体字面、run 级 family/weight、line_height、
  letter_spacing、decoration_color/decoration_thickness；
  颜色位图保持真实纹理回退且无矢量轮廓（B-808 已做多颜色像素验证）；
- 旧式 draw* 与 World/Agency 对象身份的关联已补（B-764）：所有者用
  `begin_legacy_draw`/`end_legacy_draw` 声明范围，Canvas 公开观察钩子计数，
  `sync` 发布 `:draw` 子节点；不自动推断私有状态。

### P4：性能（B-811 已收尾）

- 真实窗口已覆盖持久复用、每帧重建相同几何和每帧新几何，并输出 CPU record、
  draw GPU、stencil GPU、present 与 interval 的 median/p95；
- 当前 64 新几何 p95 未给出异步化依据，保持同步掩码与既有批量 flush；
- 真实消费者若证明同步生成主导帧预算，再重开临时资源复用、批量/异步生成；
- 不因微基准单独扩大公共 ABI 或重写渲染架构，数据见 `PERFORMANCE.md`。

### 后置评估：Path 布尔运算/变形（B-781，当前不做）

- **已有替代**：Canvas 状态栈的 `translate`/`scale`/`rotate`/`set_transform`
  已经作用于 Path 填充、描边和 `push_clip_path`；Path 提供直线、二次/三次
  Bézier、`arcTo`、rect/ellipse/circle/rounded_rect/arc、nonzero/even-odd、
  bounds/contains，以及 Text outline Path。现有示例和应用没有布尔结果或
  Path morph 的真实消费者。
- **不做的原因**：真正的路径布尔运算需要 Bézier/圆弧求交、fill-rule 合并、
  自交与退化几何、数值稳定性、结果缓存和新的公共 ABI；这是一套独立几何
  子系统，不是 Canvas 当前绘制管线的必要补丁。路径级非仿射变形同样没有
  当前需求，Canvas 的仿射变换已覆盖绘制和裁剪语义。
- **重新评估触发条件**：出现需要布尔裁剪/布尔掩码的 SVG 式图标或图形编辑
  能力、需要对 Text outline 做集合运算、需要把 Path 变换烘焙到
  bounds/contains 结果，或已有真实应用明确要求 union/intersect/difference/
  xor/morph 时，再单独设计并补齐测试；在此之前不新增 API。

2026-12-20（B-612，B-641/B-643/B-644/B-645 后续补齐）：真实窗口 Path 回调
记录基准已落地；当前 B-764 复测 64 条新几何约 1.25ms（B-641 queue+flush），
GPU 分项、present timing 与受控 capture 基准见 `PERFORMANCE.md`。早期
`capture_next` 逐帧读回约 323ms/帧不能用作路径成本口径；B-764 另提供
`capture_next_async` 异步读回路径。

### P5：LLM 语言层（跨阶段）

- 已落首批基础：`llms.txt`、`LLM-NATIVE`（原则与验收清单）、`LLM-LEXICON`
  （词表）、`LLM-RECIPES`（recipe 索引）和 `scripts/lap`（LAP 本地客户端，
  `probe`/`call`）；LAP 继续是唯一观察/操作协议；
- 可执行 recipe 示例已落地：`examples/llm-recipes/main.cpp`（target
  `libliui_llm_recipes_demo`），由 `core.lap_recipe` 验证；
- 可选 debug sidecar 已落地：`scripts/lap debug --pid ...`（可选 LAP
  observe/capture + `/proc` + GDB 全线程回溯，不进入核心 ABI）；
- 下一批：更多“自然语言意图 → 最小公共程序”的真实应用 recipe、recipe
  参数化/组合与更深层的可选仪器；
- 验收：每个新能力按 LLM-first checklist 检查可说性、正交性、可组合性、
  可观察性、可纠错性与 ABI/World 边界。

## 5. 调研来源

- [Dear ImGui `imgui.h`：ImDrawList primitives、clipping 与 draw callback 声明](https://skia.googlesource.com/external/github.com/ocornut/imgui/+/ae3e2406ec9aab04dfddce80ebf5672e0a0b1486/imgui.h#12)
  （“primitives are always added and not culled”；draw command 与 callback 的
  说明）；
- [Dear ImGui Issue #9098：drawing interface / temporal coherence 讨论](https://github.com/ocornut/imgui/issues/9098#1)
  （高层 batch 缓存、局部更新和 MultiDrawElements 的可能性；尚未成为 ImGui
  内建保证）；
- [HTML Canvas 2D 规范：context/state/styles/paths/images/compositing 入口](https://html.spec.whatwg.org/multipage/canvas.html#2)
  （linear/radial/conic gradient、CanvasPattern、dash、text 等标准形状）；
  B-590 的 tile 是显式 image 矩形 + Image wrap，不采用 CanvasPattern 的
  坐标空间原点隐式锚定与不缩放规则；
- [WHATWG Canvas 2D gradient 插值说明](https://html.spec.whatwg.org/multipage/canvas.html#8)
  （stop 之间在 context 颜色空间内插值；规范要求不预乘 alpha；libliui 有意
  采用预乘插值，不声称与浏览器逐像素一致）；
- [Chromium `createConicGradient`](https://chromium.googlesource.com/chromium/src/+/f1dfcc81678e50c8cb80df91e08fc20a7ac9ab70/third_party/blink/renderer/modules/canvas/canvas2d/base_rendering_context_2d.cc#5)
  与 [WebRender conic gradient shader](https://searchfox.org/firefox-main/rev/dfb3c31222bd60c925efb62a6f568e2d9f9112b2/gfx/wr/webrender/res/brush_conic_gradient.glsl#1)
  （startAngle 0 从 +x 轴起；shader 用 atan(y,x) 求角并转为 [0,1) 参数；
  对应 B-588 的 path-local atan 方案与方向测试）；
- [HTML Canvas 2D `setLineDash` 与 line dash offset](https://html.spec.whatwg.org/multipage/canvas.html#dom-context-2d-setlinedash)
  （奇数 dash 列表规范化、subpath 级 dashing 语义）；
- [CSS Text Decoration Level 3](https://drafts.csswg.org/css-text-decor-3/#line-decoration)
  （line-through 位置由 UA 决定，可参考字体度量；B-592 因而先采用近似公式，
  B-598 改为优先使用字体度量）；
- [Android Skia Canvas 装饰常量](https://android.googlesource.com/platform/frameworks/base.git/+/c57fc4787f5aadb129686e904b86d343c8ae3541/libs/hwui/Canvas.cpp#1)
  （strike-through 偏移使用 -6/21 em；B-592 把它作为回退常量，B-598 在
  字体提供 OS/2 strikeout 度量时改用真实值）；
- [FreeType Outline Processing](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html)
  与 [FreeType Base Interface `FT_LOAD_NO_SCALE`](https://freetype.org/freetype2/docs/reference/ft2-base_interface.html#ft_load_no_scale)
  （B-593 使用 FT_Outline_Decompose 读取 unscaled 矢量轮廓，并把 y-up 字体
  坐标映射到 path-local y-down；颜色/位图字形没有可用的矢量轮廓）；
- [Skia skparagraph：FontCollection 变化时重置字体解析缓存](https://chromium.googlesource.com/experimental/external/gob/skia/skia/+/b95e6a06b37a8e82833cf11720b997bdb8b26141)
  （ParagraphCache 存的 shaped runs 依赖字体管理器/回退设置；B-594 因此把
  Fonts 实例 ID 放进布局缓存键，而不是只按文本缓存）；
- [OpenJDK JDK-8398570：PrismLayout 布局缓存失效](https://bugs.openjdk.org/browse/JDK-8398570)
  （缓存只比较 font/text、遗漏 wrap width/direction 等键会返回错误布局；
  B-594 的键包含 max_width、run 样式、装饰、tag、features、face、fallback）；
- [ADR 0143：Text Layout Cache Boundary and Glyph Residency](https://raw.githubusercontent.com/Latias94/fret/535093be3fc6a14d58958270670e1aac3a955341/docs/adr/0143-text-layout-cache-boundary-and-glyph-residency.md)
  （布局缓存保存 glyph 实例/位置与查询状态，不嵌入 atlas UV；B-594 的
  BuiltLayout 只存 Shaped 身份/位置，atlas UV 在 draw 时解析）；
- [W3C Compositing and Blending Level 1：Porter-Duff operators](https://www.w3.org/TR/compositing-1/#porterduffcompositingoperators)
  与 [Java `AlphaComposite` 的源/目标系数公式](https://docs.oracle.com/en/java/javase/21/docs/api/java.desktop/java/awt/AlphaComposite.html)
  （B-595 的 source-in/out、destination-in/atop、copy 固定混合因子依据；
  B-591 的 destination-over/out、source-atop、xor 也采用同一组公式）；
- [Vulkan spec：Framebuffer Blending](https://registry.khronos.org/vulkan/specs/latest/html/vkspec.html#framebuffer-blending)
  （固定管线 blend factor 的源/目标因子按通道定义；B-595 的 Layer 高位
  blend 位扩展和 13 个模式共享同一 pipeline）；
- [HTML Canvas 2D Context `createPattern`](https://html.spec.whatwg.org/multipage/canvas.html#dom-context-2d-createpattern)
  与 [Chromium `ImagePattern`](https://chromium.googlesource.com/chromium/src/+/ff6a026519f18379d30dab0cb289c71257eea1bc/third_party/blink/renderer/platform/graphics/image_pattern.cc)
  （repeat-x/repeat-y 只在一个轴重复，未被图案覆盖的像素为透明；B-597 的
  按轴 `IMAGE_TILE_X/Y` 因此让未选择轴裁剪并透明，但仍保留显式 image 矩形）；
- [FreeType `FT_FaceRec`](https://freetype.org/freetype2/docs/reference/ft2-base_interface.html#ft_facerec)
  与 [HarfBuzz OT metrics](https://harfbuzz.github.io/harfbuzz-hb-ot-metrics.html)
  （B-598 读取字体 underline_position/thickness 和 OS/2 strikeout offset/size，
  在字体无度量时保留 B-592 的近似公式）。
