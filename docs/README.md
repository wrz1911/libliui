# libliui 文档

这里是 libliui 的设计与实现地图。项目正在把现有的 `libliui_core` /
`libliui_ui` 原地改造成以 **World** 为中心、以 **Canvas** 和 **Agency**
为两扇门的原生框架；既有实现是当前本体和改造基础，不是并行替换的旧产品。

## 先读什么

1. [`PRINCIPLES.md`](PRINCIPLES.md)：离为火；一个 World，两扇门；法由框架，
   形由应用；Agent 友好就是无障碍；Canvas 完备性。
2. [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)：Agency Protocol（LAP）v0；
   World / Node / Command / Profile / Session / Time / Grant；无头、离屏、
   AT、Agent 的投影关系。
3. [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)：Canvas Core 完备性契约 v0；
   Path / Paint / Layer / Image / Text / Material；ABI 边界与验收。
4. [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)：当前代码基线、
   构建/测试命令、可选模块与示例入口。原 README 的技术盘点已迁到此文。
5. [`ARCHITECTURE.md`](ARCHITECTURE.md)：现有 `libliui_core` / `libliui_ui`
   结构说明与原地改造方向；新方向以总纲和两份契约为准。
6. [`DECISIONS.md`](DECISIONS.md)：决定清单与来源；[`PROVENANCE.md`](PROVENANCE.md)：
   来源、作者决定与许可。

## 技术与实现文档

- [`PLATFORMS.md`](PLATFORMS.md)：Linux 第一平台、Wayland/systemd/Vulkan 基线；
- [`ABI-POLICY.md`](ABI-POLICY.md)、[`API-STYLE.md`](API-STYLE.md)：公共 ABI
  与调用风格；
- [`MODULES.md`](MODULES.md)：核心与可选模块；
- [`THEMING.md`](THEMING.md)：主题 token；
- [`TESTING.md`](TESTING.md)、[`CI.md`](CI.md)、[`PERFORMANCE.md`](PERFORMANCE.md)：
  验证、回归门禁与性能基线；
- [`DEVELOPMENT.md`](DEVELOPMENT.md)：事件驱动、需求型开发流程；
- [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)：仍需补齐的事项；
- [`ROADMAP.md`](ROADMAP.md)：历史路线图；新方向实施顺序以总纲中的近期落地为准；
- [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)：现有公开 UI 控件的交互/
  无障碍边界（真实应用与改造对象）；
- [`UI-ELEMENT-REFERENCE.md`](UI-ELEMENT-REFERENCE.md)：HeroUI v3 快速 UI 元素
  设计参考（只借鉴经验，不移植架构/代码）；
- [`UI-FOUNDATION.md`](UI-FOUNDATION.md)：现有 UI 基础与 HiDPI/布局记录；
- [`STATIC-LINKING.md`](STATIC-LINKING.md)：静态归档边界；
- [`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)：宽色域/HDR 图像描述；
- [`AGENT-ACCEPTANCE.md`](AGENT-ACCEPTANCE.md)：只读公开契约的 Canvas/UI
  复杂场景验收与真实帧检查。
- [`LONG-TERM-GOALS.md`](LONG-TERM-GOALS.md)：现有长期目标清单（继续作为
  应用验收）。

## 应用与域模块

- [`TRADITIONAL-CALENDAR.md`](TRADITIONAL-CALENDAR.md)：农历/四柱/刻柱与
  黄历数据；
- [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)：奇门原生只读切片；
- [`QIMEN-NATIVE-APP.md`](QIMEN-NATIVE-APP.md)：奇门原生 App 的长期目标；
- [`NOTEPAD.md`](NOTEPAD.md)：Notepad 参考 App；
- [`INPUT-STATE.md`](INPUT-STATE.md)：输入、焦点、IME 与覆盖层状态。

## 文风与来源标记

- **用户决定**：用户已经明确的项目约束；
- **Agent 决定**：用户授权 Agent 按清晰、可维护、可扩展的原则决定；
- **继承**：Lyren 原作者已经采用的架构决定，`libliui` 沿用时标注来源。

固定提交、版权与许可证见 [`PROVENANCE.md`](PROVENANCE.md)。仓库根目录的
[`README.md`](../README.md) 是入口，不再承载完整实现明细。
