# libliui Canvas Core 契约 v0

> 状态：设计契约 0.1（2026-12-19；2027-01-01 复核）。Path/Paint/Layer/
> Image/Text/Material 既定路线 P0–P4 已完成，后续按真实需求增量演进；历史
> 路线与对照审计见 [history/CANVAS-ROADMAP.md](history/CANVAS-ROADMAP.md)。
> 总纲见 [PRINCIPLES.md](PRINCIPLES.md)。Canvas 是 World 的像之门；它与
> Agency 同级，不是控件库，也不是一组固定图元函数的集合。
>
> 公开 C++ 使用顺序、坐标/文字差异、Material shader 最小接口和 Fresh-Agent
> 验收缺口见 [CANVAS-USAGE.md](CANVAS-USAGE.md)。

## 实现状态（2026-12-17）

- 内部 `libliui::geom::Path`（`src/core/detail/geom/path.{hpp,cpp}`）与公共
  `libliui_core_path` C ABI、C++26 `libliui::core::Path` 已落地；
- 支持 `move_to / line_to / quad_to / cubic_to / close`、`clear`、填充规则设为
  `non-zero` / `even-odd`、精确曲线边界、按曲线展平容差做填充命中测试；
- 提供 `rect` / `ellipse` / `circle` / `rounded_rect` / `arc` 便捷构造
  （B-589）：闭形追加新的闭合 subpath，`arc` 在已有开 subpath 时连接并在
  无 subpath 时新建、保持开放；全部仍生成普通 Path 命令，不新增渲染图元；
- 路径填充：`libliui_core_canvas_fill_path` / C++26 `fill_path` 已接入窗口
  Canvas；填充掩码使用 GPU stencil-then-cover（4x MSAA），失败时回退到
  缓存式 CPU 覆盖率掩码（4x 垂直超采样 + 水平解析覆盖）；按几何内容/
  fill-rule/scale/变换缓存，不同 Path 对象的相同 authored 几何共享掩码；
- Paint v0：`libliui_core_paint` / C++26 `Paint`，支持 solid、linear-gradient、
  radial-gradient、conic-gradient 与 image；渐变端点/中心/半径与 image 矩形在 path-local 坐标，
  随 Canvas 变换；mask texture 提供覆盖率，shader 在同一 pass 中组合颜色与 mask
  alpha；radial 用逆线性矩阵在 path-local 空间求半径；image 使用第二个
  texture slot（`info.w`）与逆仿射 UV，矩形外透明；新 Image 对象与旧
  `libliui_core_texture` 都可用，`fill_path_paint` / `stroke_path_paint` 已接入；
  `Paint` 末尾追加 `gradient_object` 引用 Gradient 资源，用于任意数量 stop 的
  线性/径向渐变；未包含该字段的旧 `struct_size` 继续按 `color`/`color2` 两色
  渐变工作；
- Gradient v0：公开 `libliui_core_gradient` / C++ `Gradient`，由活动 Canvas
  创建不可变资源，复制并稳定排序 stop，支持 linear/radial/conic Paint 的多
  stop 渐变；stop offset 限制在 [0, 1]，首 stop 之前和末 stop 之后保持端点
  颜色。conic 使用 `x0`/`y0` 为中心、`start_angle` 为 path-local 中从 +x
  顺时针的弧度；两色 conic 也受支持。多 stop 由内部 RGBA16F LUT 采样，仍使用
  path-local 几何，不建立第二套坐标系；
- Image v0：公开 `libliui_core_image` / C++ `Image`，由活动 Canvas 创建不可变
  预乘 RGBA8/RGBA16F 图像，支持 nearest/linear、clamp/repeat/mirror 与可选
  mipmap 链；`Paint` 末尾追加 `image_object` 字段并保留旧 `image` texture 字段；
  旧 struct_size 仍按 texture 路径工作，新 struct_size 优先使用 Image 对象；
  `Paint.flags` bit 5（`LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE`）使 Image Paint
  忽略 image 矩形的裁剪，按 Image 的 wrap 模式在矩形外采样：repeat/mirror
  形成重复图案，clamp 延伸边缘（B-590）；bit 8/9（`..._IMAGE_TILE_X/Y`）
  按轴选择 tile，未选择轴保持矩形裁剪并在外侧透明（B-597）；
- Text v0：`libliui_core_text_*` / C++ `Text` 是不依赖 Canvas 的不可变段落对象，
  创建时复制 runs、样式、tag 与 max_width；measure/draw/hit_test/position/
  selection 委托现有 text-runs 内核。布局和 shaping 仍由调用时的 Canvas 字体/
  shaping 环境决定；BuiltLayout 以 Fonts 实例、完整文本/run 样式/max_width
  为键做线程局部 LRU 复用（B-594），布局只存 glyph 身份/位置而不存 atlas
  UV；run 视觉样式支持 bold、italic、run 级 family/weight、line-height、
  letter-spacing、underline/strikethrough/overline 与装饰颜色/厚度
  （B-592/B-757）；装饰只影响绘制，不改变布局、命中、选区或光标；
  `libliui_core_text_outline` / `Text::outline`
  可把布局后的字形轮廓替换写入 Path（B-593），只包含矢量 glyph，不含
  装饰/阴影，颜色字形返回 UNSUPPORTED；UAX #14 无断点的超长词/URL 会按
  扩展字素边界回退折行（仅单个字素宽于 max_width 时才允许溢出，B-755），
  caret/hit/selection 都使用同一布局结果；
- 文本样式扩展（B-757）：`LIBLIUI_TEXT_STYLE_ITALIC` 由 Fontconfig 选择
  斜体字面，字体族无斜体时按 Fontconfig 回退（不做合成倾斜）；run 级
  `family` 经 Fontconfig 懒解析，缺失字形回退全局配置链；`weight` 0 沿用
  BOLD，100..900 映射到现有 regular/medium/semibold 最近档；`line_height`
  以逻辑像素给出最小行盒高度（0=字体度量，不压过字体升降部，额外空间居中
  分配）；`letter_spacing` 为字素簇之间额外逻辑像素（>=0），进入 shaping
  缓存与 wrap/caret/hit/selection；`decoration_color`（alpha 0=文字色）和
  `decoration_thickness`（0=字体度量）只影响装饰绘制，不影响布局/测量；
  旧 `libliui_text_style.struct_size`（不含新字段）继续接受；
- 路径描边：`libliui_core_canvas_stroke_path` / C++26 `stroke_path` 以及
  styled `stroke_path_style`；支持 butt/round/square cap、miter/round/bevel
  join、miter limit、虚线模式与 dash offset（B-586：`dashes`/`dash_count`/
  `dash_offset`；奇数列表重复为偶数，逐 subpath 重置，闭合轮廓跨接缝合并/保持
  闭合）；用局部坐标的“线段四边形 + cap/join 多边形”并集再按
  non-zero 填充，闭合轮廓保持内部镂空，仿射变换作为整体作用于描边几何；
- Layer v0：`libliui_core_layer_*` / C++ `Layer`；`begin_layer`/`begin_layer_bounds`/
  `end_layer` 将后续绘制捕获到离屏 render texture，再以 image/masked-layer/
  filtered-layer 合成回父 Canvas；full-content 或局部 bounds；bounds 以当前 Canvas
  局部坐标给出，按当前 transform 变成窗口 AABB 并复用该区域的子 Painter 原点；
  `layer_set_alpha` 为组透明度；`layer_set_mask` 绑定路径 alpha mask（begin 时坐标，
  复制几何）；`layer_set_blur` 在合成时施加 Gaussian blur（逻辑像素，9×9 2D 近似，
  不改层内容）；`layer_set_blend` 支持 normal/additive/multiply/screen、
  destination-over/destination-out/source-atop/xor（B-591），以及
  source-in/source-out/destination-in/destination-atop/copy（B-595）；
  后五种为 full-content Porter-Duff，只在层的合成区域生效，需要 Canvas 级
  “清源外目标”语义时必须使用 full-content Layer（Renderer 按连续图元段
  切换混合 pipeline）；空层会触发清屏；父 Canvas 的 clip/alpha 在合成时生效，父 transform
  在层内继承并在 end 恢复；Layer 支持嵌套（Canvas 用 Layer 状态栈恢复父 painter/
  transform/clip）；Renderer 按每帧层结束的顺序执行 render-texture job 与
  material job，因此嵌套子层 Material filter 也保持依赖顺序；Layer 句柄必须在
  其 begin/end 使用期间存活，GPU texture 的实际释放延迟到合成帧边界，且创建
  前需已有 Active Canvas。
- Canvas 状态可观察并可由 Agent/AT 两扇门操作：公开验收同时验证 UDS Agent
  与 AT-SPI 客户端通过同一 World 读取/写回语义对象；
- Canvas 状态可观察：`libliui_core_canvas_get_layer_depth` /
  `get_clip_depth` 返回当前层与裁切深度；可选模块 `libliui_canvas_agency`
  将 Canvas 尺寸、缩放、alpha、变换、层深和 clip 深投影为稳定 World 节点
  （`<prefix>:canvas*`），供 Agent 调试和 AT 投影复用；应用还可用
  `libliui_canvas_agency_set_objects` 声明语义对象（本地 bounds、role/name/value、
  actor/numeric 状态），桥按当前 Canvas 变换投影为 `<prefix>:object:*` 节点，
  并通过 `dispatch_action*` 把已声明 action 路由回宿主；对象可直接带
  `libliui_core_text`，同步时自动测量布局、提取 UTF-8 value 并以 text 语义
  发布；对象也可直接带 `libliui_core_layer`（与 text 互斥），同步时自动读取
  layer state，发布 role=layer、变换后 bounds 与 alpha/blur/blend/flags 的
  value JSON；Path 用精确路径 bounds 发布 role=path；Image 用显式 bounds 或
  内在尺寸发布 role=image 与宽高 JSON；text/layer/path/image 最多设置一个；
  桥不改变绘制语义；
- Canvas 状态栈：`save/restore` 保存仿射变换、clip 与 Painter 全局 alpha；
  `translate/scale/rotate/set_alpha/get_transform`；Path 填充/描边使用当前
  变换与 alpha；既有 `fill_rect*`/`stroke_rect*`/gradient/shimmer/wave/arc/
  shadow/texture/icon/text 绘制函数统一通过临时 Layer + 内置仿射 Material
  跟随同一 Canvas 变换（非单位变换时），并继续跟随 alpha/clip；旧
  `push_clip` 矩形在非单位变换下转为 Path clip 层，`pop_clip` 按 clip 类型
  栈匹配，单位变换仍走 Painter 快路径；
  路径裁剪 v0：`libliui_core_canvas_push_clip_path` / `pop_clip_path`（C++26
  `push_clip_path` / `pop_clip_path`），用临时全画布 Layer + Path mask；可放在
  已有 Layer 内，也支持路径裁剪嵌套；必须成对调用，且 pop 时当前活跃层必须是
  栈顶的路径裁剪层；
  掩码缓存仅在帧开始时淘汰，避免当前帧已发出的 texture 引用被销毁；
- Material v0：公开 `libliui_core_material` / C++ `Material`，由活动 Canvas 创建
  自定义 SPIR-V fragment shader；默认使用固定全屏顶点阶段，
  `libliui_core_material_create_with_vertex` / C++ `Material::create_with_vertex`
  可替换为自定义 4 顶点 triangle strip 顶点 shader（无 vertex buffer，可从
  gl_VertexIndex 派生位置/uv，可读 filter push constants；fragment 使用
  `textures[nonuniformEXT(pc.source_index)]`、`{vec4 params; uint source_index;}`
  前导字段，以及
  同一 push block 偏移 20/24/28 的 `extra0/1/2` 标量、偏移 32..44 的
  `extra_texture0..3` 纹理槽、偏移 48..111 的 4 个 `vec4` uniform 槽；set 1
  binding 0 为共享 UBO arena（每材质 256 字节 std140 槽 + dynamic offset，槽
  步长按设备 `minUniformBufferOffsetAlignment` 对齐），经
  `libliui_core_material_set_uniform_buffer` 上传，vertex/fragment 均可见；
  相同顶点/片元 SPIR-V 的 Material 共享缓存的 VkPipeline），
  通过 `libliui_core_layer_set_material` 作为 Layer 合成前的 GPU filter；材质
  Pipeline 固定 RGBA16F；另支持 Material Paint（`LIBLIUI_CORE_PAINT_MATERIAL` /
  `libliui_core_paint.material_object` / C++ `paint_from_material`）在路径填充
  与描边时通过临时 Layer + 路径 mask 施加材质，shader 的 source 是白色路径
  覆盖/描边覆盖；可以在已有 Layer 内使用（临时层成为嵌套 Layer）。Material
  句柄在其最后一次引用它的绘制调用后即可销毁，renderer 按提交完成序号回收
  材质 uniform slot，共享 pipeline 缓存继续由 renderer 持有；如果保存
  MaterialId 的 Layer 之后还要绘制，必须先清除或替换该材质再销毁句柄。已有材质
  pipeline 缓存与动态 UBO offset；设备丢失恢复会保留 `VkInstance`/物理设备，
  重建逻辑设备、Renderer 资源与 Target 交换链，并自动重试触发丢失的帧
  （最多 3 次），恢复前的公开 texture/image/material/layer 句柄失效；
  当前 v0 的硬限制与范围边界见 [MATERIAL.md](MATERIAL.md)（例如每 Renderer
  最多 256 个 Material uniform slot、4 个额外纹理槽、RGBA16F 单一输出、
  Material filter Layer 必须为 `LINEAR_BT2020`）；Batch C0 决定见
  [MATERIAL-C-DECISIONS.md](history/MATERIAL-C-DECISIONS.md)：不直接读取 backdrop/
  其他 Layer/路径 mask，保持 LINEAR_BT2020、受控 4 顶点 strip，per-draw
  参数暂缓；
  依据 Vulkan 规范，丢失状态只属于逻辑设备，物理设备可能仍可用，需重建
  逻辑设备（[Devices and Queues](https://docs.vulkan.org/spec/latest/chapters/devsandqueues.html#10)、
  [device-loss 经验](https://github.com/recursive-ai-oss/onegame/blob/main/docs/device-loss.md)）；
- 像素回归：`core.canvas_core_offscreen` 用真实 Renderer 离屏渲染并读回 RGBA，
  断言 solid / linear / radial / image Paint、Layer alpha+mask、Layer blur
  （中心不透明、路径外扩散）与 Material filter（自定义 shader 交换 R/B，
  params 可倍率着色，extra0/1/2 可独立着色，额外 Image 纹理槽可采样，
  uniform0 vec4 可独立着色，Material Paint 可填充与描边路径，自定义顶点
  shader 可镜像 uv，UBO 可着色且 vertex/fragment 共享；自定义顶点读取 UBO 与
  更新时机已有回归，Layer additive/multiply/screen 与
  source-in/source-out/destination-in/destination-atop/copy、Paint additive
  与 Paint blur filter（fill/stroke 扩散）、旧 fill_rect 旋转缩放与旧
  draw_texture 平移缩放、旧 push_clip 旋转裁切）的像素；
  Wayland 环境下运行，缺少会话时 SKIP；
- 测试 `core.path` 覆盖矩形、二次/三次贝塞尔、反向轮廓孔、同向轮廓的
  non-zero/even-odd 差异、边界、错误、覆盖率掩码、变换与描边；真实
  KWin/Wayland Canvas 测试覆盖状态栈、Path 填充/描边、Paint、Layer 捕获/合成、
  clip 恢复与嵌套 Layer；离屏测试覆盖嵌套路径裁剪交集、嵌套子层 Material filter
  的 job 顺序；
  `core.text_object` 覆盖 Text 对象创建、校验、UTF-8 内容读取和
  路径裁剪内外像素；离屏测试同时覆盖 Layer/临时 Layer 纹理的延迟释放；
  所有权，离屏测试覆盖 measure/draw/hit/position/selection；公开契约验收
  `examples/canvas-acceptance` 只用公开头文件组合 Path/Paint/Image/Layer/
  Material/Text/UI 与 Layer/Paint blend、Paint blur、路径裁剪，并在真实捕获
  缩放下断言关键区域像素；`--agency SOCKET` 允许外部 Agent 设置 Paint blur
  节点并触发捕获；
- Paint 已支持 color-matrix filter：`libliui_core_paint.color_matrix[20]` /
  `Paint::set_color_matrix()`，行主序 4×5，作用于工作空间 straight RGBA，
  clamp 后再乘 alpha；`PaintFilter::color_matrix` 与 C flags 兼容。
- Paint 已支持 shadow/glow filter：`libliui_core_paint.shadow` 提供颜色、偏移、
  模糊半径；`Paint::set_shadow()`/`set_glow()` 走相同的类型化接口。内容先以
  color-matrix 变成阴影色轮廓，再经 Layer blur 合成到内容后方；glow 忽略偏移。
- 既有 `draw*` 与 Agency 对象身份的关联（B-764）：调用方先通过
  `set_objects` 声明对象，再用 `libliui_canvas_agency_begin_legacy_draw`
  / `end_legacy_draw` 包住既有绘制调用；Canvas 的公开绘制观察钩子只计数
  实际发出的原语，不读取私有渲染状态。`sync` 为有绘制的对象发布
  `<prefix>:object:<id>:draw` 子节点（role=draw，value 为 `{"draws":N}`，
  bounds 取声明的对象 bounds 并按 Canvas 矩阵变换），计数在每次 sync 后清零。

Path 已支持 Canvas-2D 风格的 `arcTo` 圆角（`libliui_core_path_arc_to` /
`Path::arc_to`）：它把角弧按不超过 90° 的椭圆弧段近似成三次 Bézier，保留
lineTo 到切点、角弧、后续 lineTo 到终点的语义；负半径和非有限参数被拒绝。
另有即时绘制用便捷构造（B-589）：`libliui_core_path_rect` /
`ellipse` / `circle` / `rounded_rect` 不依赖当前点，追加新的闭合 subpath；
`rounded_rect` 的半径非负并 clamp 到短边的一半；`libliui_core_path_arc`
在已有开 subpath 时从当前点连线到弧起点，否则新建 subpath，弧保持开放；
弧半径必须为正，sweep 非零、弧度制、正方向顺时针（path-local），幅值 clamp
到一周。这些构造复用现有三次 Bézier 弧近似和 Path 缓存/填充/描边管线，
不新增渲染类别。
当前几何/命中是 CPU 内核；填充使用 GPU stencil-then-cover（4x MSAA），
无法使用时回退到 CPU 覆盖率掩码并缓存；缓存以 authored 几何内容为键，
不要求调用方复用同一个 Path 对象。描边用局部几何并集（caps/joins 多边形）
再复用 CPU 掩码。算法上保留原始曲线命令，
按需自适应展平；边界用曲线导数极值精确计算；填充命中与掩码都按 winding /
even-odd 统计，因此支持多轮廓、孔和自交，不要求先做布尔运算。Canvas 状态栈的
save/restore 语义对齐常见 2D Canvas：保存变换、clip 与 alpha；既有绘制函数
已通过临时 Layer + 内置仿射 Material 与 Path/Paint 共享同一变换语义。
GPU 路径使用 stencil-then-cover，不会走“对任意路径直接耳切”的路线（耳切要求
简单多边形，任意自交/孔洞路径需要可靠预处理）；CPU 掩码保留为回退与描边路径。

## 1. 目标

Canvas Core 要让图像表达成为一个**闭包**：

- 应用用少量正交对象组合出图像，不需要不断新增底层形状；
- 应用可以扩展框架没有预想的材质、效果和合成；
- 一个只读过公开文档、示例和测试的 Agent，可以生成复杂绘图程序，不需要
  了解隐藏约定。

“完备”不等于“功能最多”。定义如下。

### 表达闭包

在目标范围内，任何图像都能由同一组基本对象组合出来。目标范围是：

- 2D 矢量几何及填充/描边；
- 光栅图像、纹理与采样；
- 文字 shaping、布局与字形；
- 图层、蒙版、合成、透明度与混合；
- 可由应用定义的 GPU 材质与效果。

### 扩展闭包

应用可以定义框架没有预想过的材质、着色器和绘制管线。没有这条路径，Canvas
仍只是一个固定 2D 库；Vulkan 只是实现细节，而不是可扩展图像能力的基础。

### Agent 可学习闭包

公开文档、示例和测试必须足以让一个新 Agent 生成并验证：

- 矢量绘图/编辑程序；
- 图表；
- 图像合成器；
- 游戏 HUD/可视化；
- 带自定义材质的效果程序。

如果必须阅读内部源码才能完成这些程序，Canvas 就不算完备。

## 2. 对象模型

Canvas Core 的最小模型由以下同级对象组成：

| 对象 | 职责 |
|---|---|
| **Canvas** | 绘制目标、坐标/DPI、颜色空间、状态栈、保存/恢复 |
| **Path** | 几何路径、填充规则、描边、裁剪、命中测试 |
| **Paint** | 纯色、渐变、图片/图案、混合、滤波 |
| **Gradient** | 可复用的多 stop 渐变色标资源，供 Paint 引用 |
| **Layer** | 离屏目标、分组透明度、遮罩、后处理 |
| **Image** | 光栅资源、纹理采样、色彩空间与缓存 |
| **Text** | shaping、布局、字形、文字样式与文本 run |
| **Material** | 应用自定义的 GPU 材质、着色器与绘制管线 |

这些对象不是更多控件的别名。它们只回答“像如何成立”；按钮、图表、图表
编辑器等是应用在这些对象上生成的形。

Gradient 是 Paint 的资源，不自动投影为 World 节点。需要让 Agent/AT 理解
其语义时，应用应在自己声明的语义对象上显式绑定，不能从 GPU 资源或绘制命令
反推第二份状态。

## 3. 状态与语义

### 3.1 坐标与 DPI

- 应用使用逻辑坐标；Canvas 明确记录帧缓冲像素比例和 DPR；
- 测量、布局、命中和绘制使用同一套坐标语义；
- 高 DPI、分数 DPI、多显示器切换不隐式改变应用状态；
- 离屏目标的尺寸、比例、颜色空间必须由调用方显式给出；Layer 的
  `color_space` 默认 LINEAR_BT2020，使用 `set_color_space` 选择；

### 3.2 颜色

- 窗口输出编码由应用通过 `Window::set_color_mode` 选择；所有窗口使用预乘
  线性 BT.2020 工作空间和最终合成（B-468、B-471），默认/SDR 目标最终
  编码到 sRGB；非 sRGB Texture/Image 通过带 color_space 与 pixel_format
  的扩展描述符创建（B-469）；Layer 通过
  `libliui_core_layer_set_color_space` 显式设置离屏目标编码空间，合成时
  解码回工作空间（B-578）；
- sRGB/线性空间、alpha 预乘约定、宽色域/hdr 能力应在公共契约中明确；
- 渐变色带、透明度与低分辨率图层的 banding 允许通过 dither 处理，但必须
  是可见的、可关闭的策略，而不是随机混入像素。

### 3.3 抗锯齿与质量

- 文字 glyph、图像、影子是不同频率的对象；质量参数不能用一个全局倍率
  粗略乘到所有派生效果上；
- 文字超采样、阴影分辨率与分层策略由各自语义决定；
- 抗锯齿变化应平滑过渡，不能造成闪烁或笔画重量跳变；
- 性能不足时优先降低非交互的派生效果成本，不阻塞输入、光标和命中。

### 3.4 状态栈

Canvas 提供保存/恢复：

- 2D 仿射变换；
- 裁剪（矩形或 Path）；
- 全局 alpha；

Canvas 有意不保存全局 Paint、文字样式或混合模式：这些样式由每次
`fill_path`/`stroke_path`/文字/图层调用显式给出，资源由应用持有；因此
不存在“当前 Paint/文字样式”状态栈，`save/restore` 也不会隐式改变它们。
这是既定 API 边界，不是尚未实现的缺口。

状态的压栈/出栈必须成对，资源生命周期独立于状态栈。资源由应用或明确
的 Resource 对象持有，不靠全局单例。

## 4. 几何：Path

Path 是几何的唯一来源。矩形、圆角矩形、椭圆、多边形等便利形状应能由
Path 构成，不应变成互相独立的底层类别。

第一阶段需要：

- `moveTo`、`lineTo`、`quadTo`、`cubicTo`、`arcTo`、`close`；
- 多子路径（contour）；
- 填充规则：非零环绕、奇偶；
- 描边：线宽、连接（miter/round/bevel）、端点（butt/round/square）、
  虚线/偏移（cap/join/dash 的基础形式；虚线/offset 已实现，B-586）；
- 裁剪：以 Path 作为 clip；
- 命中测试：点/区域与填充/描边的命中查询；
- flatten/tessellation 的结果不被应用依赖为 ABI，但测量与命中必须与绘制
  一致。

当前不提供布尔运算或路径级变形（B-781 评估后暂不做，理由与触发条件见
`history/CANVAS-ROADMAP.md`）；未来若增加也不能改变基础模型。文本轮廓已由
Text outline Path 提供。

## 5. 绘制：Paint

Paint 是可复用、可组合的绘制属性：

- 纯色；
- 线性、径向、锥形渐变（通过 Gradient 资源支持任意数量 stop）；
- 图片/纹理图案；Image Paint 默认裁剪到 image 矩形，tile 标志改为按 Image
  wrap 采样（B-590）；`image_tile_x/y` 可只重复一个轴，另一轴在矩形外透明
  （B-597）；Image Paint 另有 `LIBLIUI_CORE_PAINT_FLAG_PATTERN`（B-764）：
  图案锚定在 Canvas 逻辑原点 (0,0)、不随当前 Canvas 变换缩放/平移，
  `pattern_matrix` 提供独立的 2×3 pattern→Canvas 变换，`pattern_repeat`
  选择 repeat/repeat-x/repeat-y/no-repeat；Image 必须是 Image 对象；
- 混合/组合模式：normal、additive、multiply、screen、destination-over、
  destination-out、source-atop、xor，以及 source-in/source-out、
  destination-in/destination-atop、copy（B-595 的 Layer 模式，B-596 的 Paint
  模式）；Paint 的 8..12 会自动用临时全画布 Layer 在合成时执行 Porter-Duff，
  清理源外目标，0..7 仍走逐图元固定混合；
- 滤波/效果（阴影、模糊、颜色矩阵、发光等）；当前已实现 blur、color-matrix、
  shadow/glow；
- 由 Material 表达的自定义效果。

渐变和滤波不得各有一套独立的坐标系；它们附着在 Canvas 当前状态上。
阴影等低频派生效果可以有自己的缓存分辨率，但这必须是 Paint/Material 的
策略，不是全局倍率。

当前 Paint 组合模式覆盖完整 Porter-Duff：0..7 在单个图元 quad 内用固定
混合管线表达；8..12 自动包一层临时全画布 Layer，再用固定 Layer blend factor
完成清源外目标的语义（B-596）。Layer 的 8..12 只作用于其合成区域；不把逐
图元固定混合冒充完整 Canvas 组合语义。

**既定语义**：所有 Paint 渐变（两色与多 stop，linear/radial/conic）在引擎
工作空间内按**预乘 alpha** 插值，与 libliui 的预乘图元/合成管线保持一致。
这与 Canvas 2D 规范要求的“stop 颜色按不预乘 RGBA 插值”有意偏离；libliui
不承诺浏览器级逐像素一致，调用方应在渐变 stop 的 alpha 变化上按预乘语义
设计。该决定不再作为“后续对齐项”。

## 6. 图像与图层

### Image

- 光栅资源的创建、加载、销毁与缓存；
- 明确 UV、重复/钳制采样、mipmap 与滤波器；Image 现已支持
  `CLAMP_TO_EDGE`/`REPEAT`/`MIRROR_REPEAT` 与自动 mipmap 链（B-576）；
- 颜色空间跟随资源/目标语义；
- 大图按需解码与离屏缓存属于上层策略，不进入 ABI 强制行为。

### Layer

Layer 是离屏绘制目标：

- 分组绘制，最后作为图像参与合成；
- 分组透明度/混合；
- 遮罩、裁剪与后处理；
- 可嵌套，但生命周期与资源必须显式；
- 离屏目标可作为 `render.snapshot`/Agent 的观察对象；
- 离屏色彩空间：支持 SRGB/SCRGB_LINEAR/BT2100_PQ/DISPLAY_P3/LINEAR_BT2020；
  blur 与 masked 合成会在工作空间过滤；Material filter 目前要求
  LINEAR_BT2020。

Layer 不是“控件容器”，也不引入树形布局语义。需要保留对象、布局和
命中结构的应用应使用 World 与自有结构。

## 7. 文字

文字是像与义的交叉点：

- Canvas 负责文字 shaping、布局、字形和视觉样式；
- 文本内容、选区、光标、IME、可编辑性属于 World/Agency；
- 同一份文本状态不能为视觉和语义各存一份；
- Canvas 至少需要 shaped run、测量、字形绘制、阴影与超采样；
- 当前 run 样式支持 bold、italic、run 级 family/weight、line-height、
  letter-spacing、underline/strikethrough/overline 与装饰颜色/厚度
  （B-592/B-757）；装饰线位置优先
  取字体自身度量（underline 用 FreeType `underline_position/thickness`，
  strikethrough 用 HarfBuzz OS/2 strikeout offset/size，overline 用字体
  ascender），缺失时回退到 descent*0.45、size*6/21、ascent；装饰只影响绘制，
  不参与测量、命中、选区或光标；
- 下划线样式由 `libliui_text_style.underline_style` 选择（B-830）：
  `libliui_text_underline_style` 为单线（0/默认）、双线、波浪、点线、虚线
  （对应 SGR 4:1–4:5）；只有 underline 使用该样式，strikethrough/overline 仍为
  单实线；双线为两条线（间隔 2×下划线厚度），点/虚线的点长与间隔按厚度取，
  波浪振幅 max(厚度, 0.06×字号)、波长 max(6×厚度, 0.35×字号)；仍只影响绘制，
  不改变布局、命中、选区或光标；
- 缺粗体/斜体字面时自动合成（B-830）：实际选中的字体面没有斜体时对字形轮廓施
  约 12° 剪切（x += 0.2126·y），请求字重 ≥600 而实际面字重 <600 时用 FreeType
  embolden；只作用于字形轮廓/图集和文本轮廓 Path，不改变 shaping advance、
  布局、命中、选区或光标；颜色/位图字形不合成；合成标志计入图集与阴影缓存键；
  有真实字面的字体（如默认 JetBrains Mono Italic/SemiBold）不受影响；
- 文本轮廓 Path 已提供（B-593）：`libliui_core_text_outline` / C++
  `Text::outline` 复用同一 shaping/字体资源，把矢量 glyph 轮廓写入 Path；
  路径设置为 non-zero 填充规则；缺真实粗/斜体时沿用同一合成轮廓变换（B-830）；
  颜色字形、位图字形、装饰与阴影不在轮廓内，
  颜色/位图 glyph 返回 UNSUPPORTED。轮廓坐标与 draw 的段落 top-left 语义
  一致，仍由 Canvas 变换在 Path 绘制时施加；
- BuiltLayout 缓存已提供（B-594）：同一 Fonts 实例内按完整文本、run 样式、
  max_width 与字体环境复用，跨 Painter/帧命中；`Application::set_fonts` 可在
  运行期切换字体族（B-738，下一帧生效），调用方需请求一帧并使旧
  LayoutCache 失效/重建 Fonts 实例；缓存不保存 atlas UV 或 GPU 资源；
- 固定网格文本已提供（B-825）：`libliui_core_canvas_draw_text_cells` / C++
  `core::draw_text_cells` 按 `libliui_core_text_cell`（column/row/span/style）
  定位，簇在 span 内水平居中、在 cell_height 内垂直居中；装饰线覆盖整个 span；
  复用现有 shaping/atlas 与 Canvas 变换、裁剪、透明度和图层；不缩放字形，宽字符
  由调用方以 span 2 提供；cell 度量继续用 `measure_text` / `text_metrics`；
  过程绘制已覆盖 U+2500–U+257F 的 light/heavy 单线组合（80 个）与
  U+2580–U+259F 全部块元素（32 个）；双线、虚线、圆弧和对角线回退为字体字形
  （B-826）；
- 后续富文本/更多装饰/遮罩必须复用同一 shaping、字体资源与布局缓存语义。

## 8. Material：可扩展 GPU 绘制

Material 是 Canvas v1 的正式目标，不是附录：

> 当前 v0 的已实现边界、缺口与下一批建议见
> [MATERIAL.md](MATERIAL.md)；本节以下仍是目标契约，不代表 v0 已全部实现。

- 应用可定义顶点/片元着色器、uniform/纹理参数和自定义绘制管线；
- 自定义绘制参与 Canvas 的状态栈、裁剪、图层和合成；
- 必须与现有资源生命周期、设备丢失/重建、验证/报错体系一致；
- API 必须让 Agent 能根据公开文档生成简单效果，而不直接暴露平台细节
  之外的隐式状态；
- 平台差异、着色器语言和缓存策略要在实现前定好，不能在公共 ABI 中
  泄漏临时选择。

Canvas 的完备性因此不是“再加十种形状”，而是让应用和 Agent 能扩展新的
成像法则。

## 9. ABI 与兼容

- 现有公开 `libliui_core_canvas_*` 固定函数是当前固定入口；
  它们保留并逐步成为新对象模型的薄包装，不是要废弃的另一套渲染器；新对象
  模型通过新的公共 API/版本化头引入；
- 新句柄是不透明对象，生命周期显式；不暴露内部结构体布局；
- 现有函数保留为便利封装/兼容层，并继续服务现有 UI 路径；不能静默移除已有符号；
- 固定函数与对象模型共享同一 Canvas 状态和资源，不建立两套渲染器；
- C ABI 与 C++26 封装保持同一语义；公共头由 ABI 快照和 C11 编译测试约束；
- 任何崩溃安全、线程约束、资源关闭顺序都必须在 API 文档中明确。

本契约优先约束对象语义与边界；当前公共 ABI 为实验性，采用 ABI 方法论
（快照、验证、索引、差异），不设冻结目标；具体符号名和函数签名以当前公共头、
快照与索引为准。

## 10. 最小实现顺序

1. **范式约束**：本文件；Canvas / Path / Paint / Gradient / Layer / Image /
   Text / Material 的对象语义与状态模型。
2. **状态与几何**：状态栈、变换、clip、Path、填充、描边、命中。
3. **绘制与图像**：Paint、渐变、Image、Text、基础滤波。
4. **合成**：Layer、离屏、分组透明度/混合、遮罩。
5. **扩展**：Material/自定义管线；确保 VK 价值不被 2D 固定图元限量。
6. **World 接入**：Canvas 绘制的对象与 Agency 语义共享身份；AT/Agent 可观察
   和操作同一对象。

不先做：Qt 式控件库、布局框架、菜单/按钮预设、应用级视图模型。这些是
应用与后续可选套件，不是 Canvas Core 的前置条件。

## 11. 验收

- **图形编辑**：路径、填充/描边、变换、文字、图片、图层、选择/命中、导出。
- **图表/可视化**：任意坐标变换、渐变、文字、图例、动画可控。
- **图像合成**：离屏、遮罩、混合、滤镜、阴影、可嵌套 Layer。
- **自定义材质**：应用定义的 GPU 效果，不使用内部私有 API 即可工作。
- **Agent 生成**：仅凭本契约、公开示例与测试，Agent 能生成并验证复杂绘图
  程序；缺少任一闭包，验收失败。
- **可访问性**：Canvas 对象有 World 语义，AT/Agent 可通过 Agency 协议找到并
  操作它们，而不需要从像素猜测。

## 12. 明确不做

- 不把“更多预设形状/预设样式”当作完备；
- 不把 Canvas 变成控件容器或 UI 布局引擎；
- 不把 Material 作为内部实验接口而禁止应用扩展；
- 不用“先实现，以后再设计”的方式另建第二套 ABI。

这是 Canvas 的宪法；具体符号、shader 语言、资源生命周期和性能门槛在实现
阶段由小型原型和测试决定。
