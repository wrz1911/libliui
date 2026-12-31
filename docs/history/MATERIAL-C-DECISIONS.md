# Material Batch C 范围决策（2026-12-22）

> **归档说明（2027-01-01）**：本文件为 Material v1 Batch C 一次性范围决策（C0）记录。C1–C4 结论（不直接读取 backdrop、保持 `LINEAR_BT2020`、维持受控 4 顶点 strip、per-draw 参数暂缓）已完整并入现行 [`../MATERIAL.md`](../MATERIAL.md) 与 [`../CANVAS-CONTRACT.md`](../CANVAS-CONTRACT.md)，本文件归档作原始决策记录备查。

状态：**C0 决策记录**。本文件只约束 Material v1 的范围；C1–C3 接受为当前
边界，C4 暂缓。没有为这些决定新增公共 ABI 或实现新功能。

依据：[`MATERIAL.md`](../MATERIAL.md) 的盘点和 Batch D 的基准数据（见
[`PERFORMANCE.md`](../PERFORMANCE.md)）。原则是保持 Material 作为受控的
离屏着色器滤镜/Paint 材质，不把 Canvas 扩成通用 GPU 场景引擎。

## C1：backdrop / 其他 Layer / 路径 mask 输入

**决定：不直接支持。**

- Material filter 的 source 是当前 Layer 的内容；Material Paint 的 source
  是路径覆盖纹理（白色覆盖）。shader 不能读取 Canvas backdrop、其他 Layer
  或路径 mask。
- 额外输入必须由调用方显式绑定为 `libliui_core_image` 额外纹理槽，并承担
  其生命周期；不从当前渲染目标隐式反馈。
- 原因：当前目标反馈需要处理读写 hazard、快照语义、嵌套 Layer、裁剪顺序和
  颜色空间；这不是单纯增加一个纹理索引。现有显式额外纹理已经覆盖可控的
  后处理组合。
- 未新增 ABI。此边界写入 `CANVAS-CONTRACT.md` 与 `material.h` 文档。

## C2：非 `LINEAR_BT2020` Layer 的颜色空间

**决定：保持 `LINEAR_BT2020` only。**

- Layer 带 Material filter 时只接受 `LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020`；
  Material Paint 的临时层也使用默认线性工作空间。
- 原因：Material 输出是工作空间预乘颜色；允许 sRGB/P3 等离屏编码需要先明确
  shader 输入/输出颜色空间转换契约，而不是只放宽一个检查。需求未证明前
  不扩展。
- 已有行为保持不变；测试继续覆盖拒绝非线性的路径。

## C3：任意顶点/管线状态

**决定：维持受控后处理边界。**

- 保持 4 顶点 triangle strip；不提供 vertex buffer、顶点属性、index buffer、
  instancing、任意拓扑、自定义 blend/depth/cull/MSAA/MRT。
- 自定义 vertex shader 从 `gl_VertexIndex` 派生几何，可读 push constant 与
  256 字节 UBO；纹理描述符只属于 fragment 阶段。
- 原因：完整网格管线会扩大公共 ABI 和渲染器职责，且当前 Canvas 2D 场景
  没有证据要求它。若将来需要真实网格，另设计独立几何 API，不改变 Material
  的滤镜语义。

## C4：per-draw / per-layer 参数覆盖

**决定：暂缓。**

- 公开参数仍由每个 Material 句柄自身持有；同帧不同参数需要多个 Material。
  Layer/Material Paint 不增加 per-draw 覆盖。
- Batch D 数据（见 `PERFORMANCE.md`）显示 64/128 个 Material 的创建/销毁
  churn 可运行，但 129/200/255/256 个每帧创建销毁会失败于当前跨帧延迟销毁
  与 256 uniform slot 边界；per-draw 参数会进一步放大这个资源压力。
- 在真实应用或基准证明多 Material 实例不足之前，不增加该 ABI。

## 结论

Material v1 继续保持“受控后处理 + 显式输入”的边界。后续只有在真实需求、
基准和公开验收同时证明时，才重新打开 C1–C4；不应为了能力表完整而增加
没有使用路径的功能。
