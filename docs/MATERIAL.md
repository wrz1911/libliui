# Material v0 能力盘点与下一批计划（IMP-26）

状态：盘点完成；Batch A/B 已落地（2026-12-22，基线 `0660b6b` 之后），
C0 范围决策已记录于 [`history/MATERIAL-C-DECISIONS.md`](history/MATERIAL-C-DECISIONS.md)，
D0 基准已补（见 `PERFORMANCE.md`）。
本文记录 Material v0 已经具备的能力、硬限制与缺口；**文中未落地的“建议”
都不是已承诺的公共能力**。Batch A 已补公开示例与 Material Paint/自定义
顶点/UBO/额外纹理的固定验收；Batch B 已补公开限制文档与非法 SPIR-V、
非线性 Layer、设备丢失等失败边界测试。C1–C3 已接受为当前边界，C4 暂缓；
D0 已给出 filter/Paint/churn 数据，后续只在真实需求和基准支持下重开。

## B-810：限制收尾决定（2026-12-25）

- 离屏边界测试覆盖额外纹理槽 4、legacy uniform 槽 4、65 floats（超过
  256B UBO）被拒绝，合法纹理/uniform/UBO 能到达 shader；
  `core.canvas_core_offscreen` 通过。
- 真实窗口 `material-create` 64 项、60 帧通过：record median 0.0122 ms、
  p95 0.0459 ms，GPU draw median 0.6202 ms，present latency median
  8.5395 ms。该数据只描述当前 64 项负载，不声称 256 槽压力测试通过。
- **维持现有限制**：4 个额外纹理、112B push constant、256B UBO、每 Renderer
  256 个动态 uniform slots、RGBA16F 单输出、受控 4 顶点 strip。C4 per-draw
  参数继续暂缓，也不为文档新增 capability ABI。
- **重新评估触发条件**：真实消费者提交可复现场景，证明上述限制导致功能缺失或
  帧预算不达标，并同时给出资源生命周期/设备恢复测试。当前没有这种证据。
- `scripts/bench-window-canvas.sh` 支持 `LIBLIUI_WINDOW_BENCH_MODES` 选择
  `material-create`、`material-filter`、`material-paint` 和 capture 模式。

## 1. 结论

Material v0 的定位是**受控的离屏着色器滤镜 + Paint 材质**，不是任意 GPU
绘制系统：

- 自定义 SPIR-V fragment shader，可配合自定义 4 顶点 triangle-strip 顶点
  shader；
- 作为 Layer filter，或通过 Material Paint 填充/描边 Path；
- 参数通道为 push constant（112 字节）、每材质 256 字节动态 UBO、最多 4 个
  额外 Image 纹理槽；
- 管线按顶点/片元 SPIR-V 字节在进程内缓存。

它已经覆盖“自定义成像法则”的垂直路径，但离“完整 Material”还缺公开闭环、
可诊断性、部分资源所有权保障和若干明确的表达边界。补齐前应先决定这些
边界哪些属于 v1 承诺，避免把任意几何/计算管线等大能力提前写进 ABI。

## 2. 已实现（v0 的事实）

| 能力 | 现状 |
|---|---|
| Shader | fragment SPIR-V；`create_with_vertex` 可替换为 4 顶点 triangle strip；入口固定 `main` |
| Push constant | 112 字节：`params`、`source_index`、`extra0..2`、4 个额外纹理索引、4 个 `vec4` uniform |
| UBO | set 1 / binding 0，动态 UBO arena，每材质 256 字节 std140 槽；vertex 与 fragment 可读 |
| 纹理 | set 0 / binding 0 的全局 `sampler2D textures[]`；额外纹理槽 0..3，由 shader 从 push constant 取索引 |
| 输出 | 单一 RGBA16F attachment，输出预乘 RGBA |
| 使用位置 | Layer filter；Material Paint 的 Path fill/stroke（经临时 Layer + 路径 mask） |
| 组合 | 可位于已有 Layer 内；嵌套 Layer 的 Material job 顺序有测试 |
| 生命周期 | Material 可在最后一次绘制后销毁；uniform slot 延迟回收；Layer 保存 MaterialId，复用前必须清除/替换材质 |
| 失败/恢复 | 无效 SPIR-V/pipeline 创建失败；设备丢失后旧句柄的 setter 返回 `INVALID_STATE`，destroy 仍安全 |

已有离屏测试覆盖：fragment swap、额外参数、额外纹理、Image wrap、mipmap、
uniform 槽、UBO、自定义顶点镜像、vertex UBO、Material Paint fill/stroke、
嵌套 Material filter。公开 `examples/canvas-acceptance` 在真实窗口中覆盖了
一个 fragment Material Layer filter。

## 3. 缺口（按优先级）

### P0：公开教学与 Fresh-Agent 闭环（Batch A 已补）

- `examples/canvas-acceptance` 现在只使用公开头文件，并在真实窗口中覆盖
  Material filter、Material Paint（fill + 额外 Image 纹理槽）、自定义
  4 顶点 Material + vertex/fragment 共享 UBO；这些区域都有真实捕获像素断言。
  `docs/CANVAS-USAGE.md` §7.1 给出最小组合方式，`AGENT-ACCEPTANCE.md`
  同步了场景覆盖。
- 这证明公开示例验收可覆盖这些能力；它不等于已经完成一次新的独立外部
  Fresh-Agent 生成记录，后者仍应沿用 `AGENT-ACCEPTANCE.md` 的验收方法重复。

### P1：可诊断性与公开能力边界

- `Material` 创建只返回 `libliui_result`；没有公开的 SPIR-V 编译错误、
  反射检查或“push constant/描述符布局不匹配”诊断。Agent 写错接口时只能
  得到 `INVALID_ARGUMENT`/`INVALID_STATE`。
- 当前硬限制已写入 `material.h`：最多 256 个 Material uniform slot、最多
  4 个额外纹理、112 字节 push constant、256 字节 UBO、全局纹理数组 1024；
  但还没有公开的只读查询 API。
- **下一步**：错误诊断先以文档和边界测试补齐（非法 SPIR-V、null 自定义
  顶点、非线性 Layer、设备丢失后的旧 Material）；是否增加更细的错误详情/
  capability 查询 API 再决定。当前没有为了文档而新增 ABI。

### P1：资源所有权与恢复

- 额外纹理槽保存的是裸 `TextureId`；`libliui_core_material_set_texture` 的
  注释要求 Image 在所有使用该 Material 的 pass 存活。Image 被销毁后继续
  复用 Material，公开契约依赖调用方而不是引用计数/代际校验。
- Layer 保存 MaterialId；Layer 之后还要绘制时，调用方必须先清除/替换材质
  再销毁 Material。设备丢失后旧 Material 句柄失效，需要重新创建；没有自动
  重建。
- **下一批建议**：先决定“借用资源、调用方负责”是否作为永久边界；若要加强，
  再考虑引用/代际校验和 device-loss 后的重建策略。不要在盘点阶段先扩张
  所有权语义。

### P1：颜色空间与输入

- Layer 带 Material 时只接受 `LINEAR_BT2020`；`layer_set_color_space` 和
  `layer_set_material` 都会拒绝其他颜色空间（见 [layer.cpp](../src/core/layer.cpp)）。
  因此 sRGB/P3/其他离屏编码不能直接作为 Material filter 输入，Material
  Paint 的临时层也走默认线性工作空间。
- Material filter 的 source 是当前 Layer 的内容；shader 没有 Canvas
  backdrop/destination 输入。Material Paint 的 source 是白色 Path 覆盖，
  shader 不能直接读取路径 mask 或路径外背景。
- **下一批建议**：先明确 v1 是否支持“材质读取 backdrop/其他 Layer/路径
  mask”。若不支持，在契约和 LLM 词表中写成明确边界，避免 Agent 用额外
  纹理槽拼出不安全的替代方案。

### P1/P2：几何与自定义管线范围

- 当前管线固定：4 顶点 triangle strip、无 vertex buffer/属性/index buffer/
  instancing、无自定义 blend/depth/cull/viewport/MSAA/MRT。
- 自定义顶点 shader 只能从 `gl_VertexIndex` 派生几何；纹理描述符只对
  fragment 阶段可见，vertex 可读 UBO/push constant 但不能采样纹理。
- `docs/history/CANVAS-ROADMAP.md`（原路线文档）明确不提供 ImGui 式任意用户 draw callback；但
  “完整 Material”也不等于任意顶点格式/网格/管线状态——Batch C3 已定案维持受控
  后处理边界（另见 `CANVAS-CONTRACT.md`）；若将来确需真实网格，另设计独立几何 API。
- **下一批建议**：先做范围决定。若目标是受控后处理，则把“无任意顶点缓冲/
  任意管线状态”写入契约；只有真实应用需要任意网格时，再设计独立的网格/
  几何 API，不把 2D 滤镜 API 悄然扩张成通用引擎。

### P2：参数粒度、容量与性能

- 公开 setter 修改的是 Material 句柄自身；没有 per-draw/per-layer 的参数
  覆盖。相同 shader 的不同效果在同一帧内需要创建多个 Material；Material
  Paint 在临时 Layer 上共享同一组参数。
- MaterialId 创建后不复用；销毁只清空槽对象，容器条目保留。对每次新建再
  销毁的调用方，ID/容器增长是长期运行观察项。
- 管线缓存只有进程内 SPIR-V 字节比较，没有持久化 `VkPipelineCache`，也没有
  cache 淘汰；Material Paint 每次经过临时 Layer/filter texture。
- **D0 数据（2026-12-22，`window_canvas_bench`）**：64 条路径/960x600 一次
  运行中，Material filter 的 frame callback 记录中位约 0.0017 ms、draw GPU
  约 3.19 ms；Material Paint 记录约 0.0367 ms、draw GPU 约 4.41 ms；
  每帧创建/销毁 64 个 Material 约 0.0106 ms，128 个可运行，129/200/255/256
  个在该基准下失败（受 256 uniform slot 与跨帧延迟销毁边界影响）。详见
  `PERFORMANCE.md`。
- **决定**：C4 per-draw 参数继续暂缓；没有证据证明有必要增加 ABI。ID 复用/
  持久化缓存同样留待真实 churn 数据；不把基准观察误写成功能承诺。

### P2：World/Agency 可观察性

- `libliui_canvas_agency_object` 只有 text/layer/path/image 载体；
  `libliui_core_layer_state` 只报告 `HAS_MATERIAL`，没有 Material id、
  shader 身份或参数。
- **下一批建议**：先确定 Material 是否需要成为 World 资源。若需要，优先
  补只读 state/标识，不把内部 SPIR-V/UBO 布局直接暴露到协议。

## 4. 明确不是缺口（当前设计边界）

- **任意 ImGui 式 draw callback**：Canvas 明确选择 Material/Layer 作为受控
  扩展入口。
- **运行时 GLSL/Slang 编译**：v0 的公开约定是调用方提供 SPIR-V；是否增加
  编译/关卡工具是开发者体验问题，不是当前 Material 功能缺失。
- **3D 深度、计算管线、存储缓冲区/图像**：超出当前 Canvas 2D 的对象语义；
  若要进入，应先扩展 Canvas 契约，而不是把它们算作 Material v0 的遗漏。

## 5. 推荐的下一批实现顺序

1. **Batch A（P0，无新 ABI，已完成）**：公开 Material 示例 + Fresh-Agent 验收场景，
   覆盖 Material Paint、自定义顶点/UBO、额外纹理；同步
   `CANVAS-USAGE`、`AGENT-ACCEPTANCE`、`TESTING`。
2. **Batch B（P1，先文档后 ABI，已完成）**：公开限制/capability；补齐错误与边界测试
   （非法 SPIR-V、布局不匹配、设备丢失、非线性 Layer）。
3. **Batch C（P1/P2，C0 已完成）**：C1 不直接支持 backdrop、C2 仅
   LINEAR_BT2020、C3 维持受控 4 顶点 strip、C4 暂缓；详见
   [`history/MATERIAL-C-DECISIONS.md`](history/MATERIAL-C-DECISIONS.md)。
4. **Batch D（P2，D0 已完成）**：Material filter/Paint/churn 基准已补；
   ID 复用、持久化缓存和 C4 仍只在真实需求/长期数据出现时重开。

Batch A 已经补齐固定公开验收；在完成新的独立 Fresh-Agent 运行前，仍只
声称“公开示例验收已覆盖”，不声称“任意新 Agent 已验证”。
