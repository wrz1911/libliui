# 历史归档

本目录保存 libliui 曾经使用过的路线图、长期清单、外部 UI 调研、阶段决策、
ABI 冻结审计、调研附录和 UI 基础记录。它们不是当前架构、当前契约或当前
实现状态的权威来源；当前文档请从
[`llms.txt`](../../llms.txt) 开始阅读。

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
  命令和 IMP-41/42 的评估结论；当前仍暂缓项见
  [`../IMPROVEMENTS.md`](../IMPROVEMENTS.md)，全量完成流水见
  [IMPROVEMENTS](IMPROVEMENTS.md)；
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
  早期里程碑验收流水与后续阶段原始记录；当前规范与契约在 [`../JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)，
  当前状态摘要在 [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)。
- [JING-DEEPSEEK-TODO](JING-DEEPSEEK-TODO.md)：2026-12-31 至 2027-01-01 的景
  DeepSeek 协议/多模态适配（`DS-*`）、架构拆分与沙箱（`ARCH-*`）、前端组件化升级
  （`FE-00`–`FE-12`）详细待办与逐步验收记录；全部完成并在 `note` 终验后于
  2027-01-01 归档，现行说明在 [`../JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)；
- [MAINTENANCE](MAINTENANCE.md)：原 `docs/MAINTENANCE.md`（B-448/B-449）维护
  目标清单；其 ABI 冻结前提已被作者推翻，现行政策见
  [`../ABI-POLICY.md`](../ABI-POLICY.md)；
- [CANVAS-ROADMAP](CANVAS-ROADMAP.md)：原 `docs/CANVAS-ROADMAP.md` Canvas
  功能推进路线（P0–P4 已完成），含 ImGui/Canvas-2D 对照审计与后置项触发条件；
  现行契约见 [`../CANVAS-CONTRACT.md`](../CANVAS-CONTRACT.md)；
- [MATERIAL-C-DECISIONS](MATERIAL-C-DECISIONS.md)：Material Batch C 的 C0
  范围决策原件；结论已并入 [`../MATERIAL.md`](../MATERIAL.md) 与
  [`../CANVAS-CONTRACT.md`](../CANVAS-CONTRACT.md)；
- [QIMEN-NATIVE-APP](QIMEN-NATIVE-APP.md)：早期“把 `examples/qimen` 做成完整
  应用”的长期目标记录；现行定位为验证 Demo（见
  [`../QIMEN-NATIVE-SLICE.md`](../QIMEN-NATIVE-SLICE.md)），完整应用参考为外部
  `yinpanqimen`；
- [IMPROVEMENTS](IMPROVEMENTS.md)：IMP-01..63 完整盘点与验收流水全量存档
  （2027-01-01 归档）；当前暂缓项保留在原位精简页
  [`../IMPROVEMENTS.md`](../IMPROVEMENTS.md)；
- [JING-BACKEND-AUDIT](JING-BACKEND-AUDIT.md)：景与 libliui 后端问题审计与 R1~R12
  重构路线图（63 个编号问题、12 批全部 ✅ 完成，含 commit hash 与实测数字；2027-01-02 归档）；
- [JING-BACKEND-HANDOFF](JING-BACKEND-HANDOFF.md)：后端审计 R1 开工至 R12 收官的跨会话交接报告、
  施工细节与踩坑全集（使命完成，2027-01-02 归档）；
- [AGENTS-FULL-LOG-2027-01-02](AGENTS-FULL-LOG-2027-01-02.md)：2027-01-02 文档大整理前
  711,873 字节版根 `AGENTS.md` 的完整原件备份（含 R1~R12 与 B 轮全部历史批次记录；当前生效契约见
  根目录 [`../../AGENTS.md`](../../AGENTS.md)）。

- [AI-FIRST-ALIGNMENT-2027-01-02](AI-FIRST-ALIGNMENT-2027-01-02.md)：路线图全部批次完成时 `AI-FIRST-ALIGNMENT.md`
  的全量原件快照（含差距清单、分批施工图与逐批实测记录；当前生效 §3 总表与 §4 决策见原位
  [`../AI-FIRST-ALIGNMENT.md`](AI-FIRST-ROADMAP-FINAL.md)）；
- [DEFERRED-ROADMAP-REVIEW](DEFERRED-ROADMAP-REVIEW.md)：保留/演进决策项复盘与建议原件（建议均已在 R1/R2/M5 落地，2027-01-02 归档）；
- [IMPLEMENTATION-STATUS-2026-12](IMPLEMENTATION-STATUS-2026-12.md)：旧《实现现状》按日期累积的复核快照存档
  （当前实现现状见原位 [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)，2027-01-02 归档）。

归档文件正文的叙述与判断保留其记录时的历史原貌；相对链接已按归档后的位置重算并通过 `scripts/check_docs_links.py` 校验。当前口径请以 [`llms.txt`](../../llms.txt) 文档地图为准。

> 原活跃目录去向注记（后续文档合并整理）：原 `docs/README.md`（文档地图）已并入根 `llms.txt`；原 `DEVELOPMENT.md`、`APP-LAYERING.md`、`API-STYLE.md` 已并入 [../ARCHITECTURE.md](../ARCHITECTURE.md)；原 `THEME-FILE.md` 已并入 [../THEMING.md](../THEMING.md)。上方归档条目中的相对链接已同步重算指向现行位置。

- [AI-FIRST-ROADMAP-FINAL.md](AI-FIRST-ROADMAP-FINAL.md)：原 AI-FIRST-ALIGNMENT 收官快照（全部完成，现行决策已并入各契约）；
