# libliui 文档

本目录是 `libliui` 的设计基线。当前阶段 0 已完成，阶段 1 退出条件已满足，
阶段 2 的内部 UI 栈迁移进行中；
文档中的
“用户决定”“Agent 决定”“继承自 Lyren”分别标明来源，实现阶段仍需补齐的
细节进入 [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)。

建议阅读顺序：

1. [`DECISIONS.md`](DECISIONS.md)：决定清单与来源；
2. [`PROVENANCE.md`](PROVENANCE.md)：Lyren 原作者的决定、引用位置和许可；
3. [`ARCHITECTURE.md`](ARCHITECTURE.md)：两层结构、模块与依赖方向；
4. [`PLATFORMS.md`](PLATFORMS.md)：Linux 第一平台、Wayland/systemd 基线和未来平台；
5. [`ABI-POLICY.md`](ABI-POLICY.md)、[`API-STYLE.md`](API-STYLE.md)：公共 ABI 与调用风格；
   公开 UI 交互/无障碍边界见 [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)；
6. [`MODULES.md`](MODULES.md)：必需层和可选模块；
7. [`THEMING.md`](THEMING.md)：仅 Light / Dark 的主题模型；
8. [`TESTING.md`](TESTING.md)：验证与验收方式；[`CI.md`](CI.md) 与 [`PERFORMANCE.md`](PERFORMANCE.md) 分别记录回归门禁与性能基线；
9. [`ROADMAP.md`](ROADMAP.md)：实施顺序；
10. [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)：实现阶段仍需补齐的事项。
11. [`DEVELOPMENT.md`](DEVELOPMENT.md)：事件驱动、需求型开发原则与扩展现有流程。
12. [`UI-FOUNDATION.md`](UI-FOUNDATION.md)：原生、HiDPI、非重叠布局、碰撞检测
    与自适应 UI 基础。
13. [`TRADITIONAL-CALENDAR.md`](TRADITIONAL-CALENDAR.md)：农历/四柱五柱/刻柱/
    先天候选、黄历数据与黄历卡片，以及九宫八卦扩展计算钩子。
14. [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)：无 Qt 的奇门原生
    只读垂直切片、libqimen 接入与运行验证。
15. [`QIMEN-NATIVE-APP.md`](QIMEN-NATIVE-APP.md)：奇门原生 App 长期综合
    目标、阶段范围与本地优先/集中验证节奏。

当前实现和构建命令见仓库根目录 [`README.md`](../README.md)。

## 文风与来源标记

- **用户决定**：用户已经明确的项目约束；
- **Agent 决定**：用户授权 Agent 按清晰、可维护、可扩展的原则决定；
- **继承**：Lyren 原作者已经采用的架构决定，`libliui` 沿用时必须标注来源。

引用 Lyren 的位置、许可证和“不作为核心继承”的应用专用内容统一放在
[`PROVENANCE.md`](PROVENANCE.md)，避免在各文档里混写归属。
16. [`NOTEPAD.md`](NOTEPAD.md)：经典菜单式 Notepad Demo：文本编辑、IME、
    剪贴板、自动换行、撤销/重做、查找、文件对话框、主题、字影、1–4×
    超采样与 AT-SPI。
