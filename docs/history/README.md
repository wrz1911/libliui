# 历史归档

本目录保存 libliui 曾经使用过的路线图、长期清单、外部 UI 调研、阶段决策、
ABI 冻结审计、调研附录和 UI 基础记录。它们不是当前架构、当前契约或当前
实现状态的权威来源；当前文档请从
[`../README.md`](../README.md) 开始阅读。

- [ABI-COMPATIBILITY-AUDIT](ABI-COMPATIBILITY-AUDIT.md)：2026-12-18 的
  v0.1 ABI/API 兼容性审计证据；其冻结结论已被作者 2026-12-20 推翻，审计与
  sanitizer/ABI 快照方法继续保留；
- [DECISIONS](DECISIONS.md)：用户与 Agent 的历史决策记录；包含被作者推翻的
  稳定维护/ABI 冻结前提的实验性历史；
- [JING-RESEARCH](JING-RESEARCH.md)：景的历史调研附录；
- [JING-SECURITY-RESEARCH-2026-12](JING-SECURITY-RESEARCH-2026-12.md)：
  2026-12-23 的景工具、文件原子操作和 unixd 安全审计与修复记录；包含已验证的
  Git 只读自动审批绕过、临时文件/并发风险及其修复状态；
- [IME-RESEARCH](IME-RESEARCH.md)：2026-12-22 的 Wayland
  text-input/input-method 协议族、KWin、Fcitx5、IBus 支持调研与手测清单；
- [UI-FOUNDATION](UI-FOUNDATION.md)：原生 UI 基础阶段的实现记录；
- [ROADMAP-2026](ROADMAP-2026.md)：阶段路线图；
- [LONG-TERM-GOALS-2026](LONG-TERM-GOALS-2026.md)：基础 UI 长期目标和完成清单；
- [UI-ELEMENT-REFERENCE-2026](UI-ELEMENT-REFERENCE-2026.md)：HeroUI v3 设计调研记录；
- [AGENTS-ROUNDS-2026](AGENTS-ROUNDS-2026.md)：2026-12 的逐轮实现记录与调研笔记。
- [IMPROVEMENTS-2026-12-22](IMPROVEMENTS-2026-12-22.md)：2026-12-22 创建的
  原始功能待改善工单快照；IMP-01..43 的完成记录、B 编号、提交 hash、验证
  命令和 IMP-41/42 的评估结论；当前剩余项在
  [`../IMPROVEMENTS.md`](../IMPROVEMENTS.md)；
- [TESTING-ROUNDS-2026](TESTING-ROUNDS-2026.md)：2026-12-16—2026-12-22
  的逐轮测试命令、覆盖范围与现场记录；当前测试指南在
  [`../TESTING.md`](../TESTING.md)；
- [ABI-APPENDICES-2026](ABI-APPENDICES-2026.md)：0.1.0 实验性阶段的公共
  C ABI 基线、逐项追加记录与模块 ABI 附录；当前 ABI 政策在
  [`../ABI-POLICY.md`](../ABI-POLICY.md)，当前符号索引在
  [`../LLM-API-INDEX.md`](../LLM-API-INDEX.md)；
- [IMPLEMENTATION-DETAIL-2026](IMPLEMENTATION-DETAIL-2026.md)：逐模块实现
  明细与各 B 轮验证摘要；当前摘要与入口在
  [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)；
- [JING-CONSOLIDATION-2026-12](JING-CONSOLIDATION-2026-12.md)：景备份/记忆/
  恢复的旧巩固清单；当前状态已并入
  [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)，研究证据在
  [`JING-RESEARCH.md`](JING-RESEARCH.md)。
- [JING-FIRST-SLICE-ACCEPTANCE](JING-FIRST-SLICE-ACCEPTANCE.md)：景首版垂直切片的
  早期里程碑验收流水与后续阶段原始记录；当前规范与契约在 [`../JING.md`](../JING.md)，
  当前状态摘要在 [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)。

归档文件的相对链接仍按历史路径保留；如果目标已经迁移，以当前文档地图为准。
