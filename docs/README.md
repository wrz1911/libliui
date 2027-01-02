# libliui 文档地图

这里是当前设计、哲学、契约与实现文档的导航。libliui 由公共机制层
`libliui_core` / `libliui_ui`、可选 World 语义内核 `libliui_agency`、World
投影模块与可选组合根 `libliui_agency_host` 组成；Canvas、UI、Agent 与 Linux
AT-SPI 共享同一个 `World`。

**当前口径（2027-01-02 统一整理）：**
- **AI First 根定位**：libliui 面向人与 LLM 共同协作的世界——人提供愿望（许愿即编程），
  Agent 负责实现且自身用得顺手；框架本职是原生 Agent First **转换层**（让 Agent 觉得「够直接」），
  像 Qt/GTK 一样**不规定上层用户怎么用**（小白自然体验闭环与工程纪律回归闭环并存，共用同一动作原语）。
- **地天泰（实现方法论）**：「哲学只是指导，怎么实现、怎么实现不打架才是落地」——意图带显式参数下达、
  实情与缺口如实上达、交接只走唯一窄门、能划所有权就不合租加锁。多会话机制（固定执行槽位、单收件箱、
  审批按 id 分槽、连接级视图隔离）**均已落地**；宿主 GUI 显示视图共享边界见 [`PRINCIPLES.md`](PRINCIPLES.md) §10.3。
- Canvas 既定功能路线（P0–P4）已完成；景后端审计 **R1~R12 十二批已全部完成并推送**（2027-01-02），
  审计与交接文档已归档至 `history/`。
- 公共 ABI/API 为**实验性，零兼容直接重构**：不设冻结目标，0.1.0 不构成二进制兼容承诺；需要时直接
  破坏性重构，不留旧符号 shim、双协议栈或 SQL 迁移；破坏性 C ABI **只升对应库 `SOVERSION`**（严禁改
  `project(VERSION)` major）并全仓重编，同步快照、索引与变更说明。约束的本质是维护 Agent 正确性、
  把静默错位变显式报错、减少猜测与算力浪费。
- 景（jing）是持续维护、持续验证的真实应用段（离火烧出的第一块真实投影），
  不是框架核心的一部分。

**文档状态词：** `canonical`（当前总纲/口径）、`contract`（技术契约）、
`experimental`（仍可调整的实验性边界）、`research`（历史调研证据）、
`history`（已归档材料，不是当前契约的权威来源）。

## 1. 先读什么（哲学与核心契约）

1. [`AI-FIRST-ALIGNMENT.md`](AI-FIRST-ALIGNMENT.md)：**AI First 改进已完成批次总表（§3）与当前生效决策（§4）**——
   全部批次（F1~P3-T 及追加 R1/R2/M5）已完成并推送；原差距盘点与逐批施工实测原件已归档至
   [`history/AI-FIRST-ALIGNMENT-2027-01-02.md`](history/AI-FIRST-ALIGNMENT-2027-01-02.md)。
2. [`PRINCIPLES.md`](PRINCIPLES.md)：总纲——离为火，坎为水；一个 World，
   两扇门；法由框架，形由应用；Agent 友好就是无障碍（Grant 三层审核原语与「礼」）；
   Canvas 完备性；**AI First 与转换层边界（§9）**、**地天泰落地判据与多会话现状边界（§10）**。
3. [`ARCHITECTURE.md`](ARCHITECTURE.md)：当前模块拓扑、公共接口、运行时与
   状态归属。
4. [`APP-LAYERING.md`](APP-LAYERING.md)：领域库 / 框架库 / 应用层分层规范
   （以 `libqimen` 与外部 `yinpanqimen` 为参照）。
5. [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)：World / Node / Command /
   Profile / Session / Time / Grant 与 LAP 协议。
6. [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)：Canvas Core 完备性契约
   （Path / Paint / Layer / Image / Text / Material 对象模型）。
7. [`CANVAS-USAGE.md`](CANVAS-USAGE.md)：公开 Canvas 入口、生命周期、坐标/
   文字、Material shader 最小接口与 Fresh-Agent 验收说明。
8. [`WORLD-COVERAGE.md`](WORLD-COVERAGE.md)：参考应用的 World 投影、命令、
   输入、时间与 render 覆盖清单。
9. [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)：当前代码基线的
   版本/协议/Schema 基线、多会话与时间已落地边界、构建与增量测试入口（旧快照已归档）。

## 2. LLM / Agent 入口

- [`LLM-NATIVE.md`](LLM-NATIVE.md)：LLM-native 设计原则与 Agent 自纠错闭环标准；
- [`LLM-LEXICON.md`](LLM-LEXICON.md)：自然语言到规范 API/概念的 LLM 词表；
- [`LLM-API-INDEX.md`](LLM-API-INDEX.md)：自动生成的公开 C ABI 符号全量索引；
- [`LLM-RECIPES.md`](LLM-RECIPES.md)：从意图到最小程序的可执行 recipe 索引；
- [`AGENT-ACCEPTANCE.md`](AGENT-ACCEPTANCE.md)：只读公开头与文档的 Fresh-Agent
  契约验收场景；
- [`AGENCY-AT-MAPPING.md`](AGENCY-AT-MAPPING.md)：Agency AT Profile 到 Linux
  AT-SPI 的字段与动作映射；
- 根目录 [`llms.txt`](../llms.txt) 与本地 LAP 客户端 [`scripts/lap`](../scripts/lap)。

## 3. 公共机制、ABI 与工程治理

- [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)：**实验性**公开 UI 测量、
  绘制、行为归约、事件分发与无障碍边界；
- [`ABI-POLICY.md`](ABI-POLICY.md)：**实验性**公共 ABI 策略（零兼容直接重构、
  单库 `SOVERSION` 规则与快照/验证/索引/变更说明方法论）；
- [`API-STYLE.md`](API-STYLE.md)：**实验性** C / C++26 调用风格草案；
- [`PLATFORMS.md`](PLATFORMS.md)：Linux 硬基线（Wayland/systemd/Vulkan/C++26），
  Windows 仅评估，macOS 无限期延后；
- [`MODULES.md`](MODULES.md)：公共模块、语义内核、投影模块与可选模块清单；
- [`DEVELOPMENT.md`](DEVELOPMENT.md)：事件驱动、需求型开发流程与增量验证入口；
- [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)：尚未决定、影响当前或未来实现的
  开放问题；
- [`IMPROVEMENTS.md`](IMPROVEMENTS.md)：当前**暂缓**的功能改善项（IMP-30/31/45
  等）与“当前不做”边界；已完成工单的完整验收流水已归档至
  [`history/IMPROVEMENTS.md`](history/IMPROVEMENTS.md)。

## 4. UI、Canvas 扩展、字体与主题

- [`THEMING.md`](THEMING.md)：两套内置主题（Light=Paper、Dark=Obsidian）与
  语义 token；
- [`THEME-FILE.md`](THEME-FILE.md)：自定义颜色 token 与主题文件加载；
- [`FONTS.md`](FONTS.md)：五族字体公开入口、`set_fonts` 与运行期切换；
- [`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)：宽色域/HDR、线性工作空间与
  输出编码；
- [`MATERIAL.md`](MATERIAL.md)：Material v1 受控后处理边界、Batch A/B/C 结论
  与扩展条件（原始 C0 决策单记录归档于
  [`history/MATERIAL-C-DECISIONS.md`](history/MATERIAL-C-DECISIONS.md)）；
- [`POPUP.md`](POPUP.md)：`xdg-popup` 弹层窗口协议、C/C++ API 与关闭策略；
- [`INPUT-STATE.md`](INPUT-STATE.md)：内部帧模型的输入、焦点与覆盖层状态表
  （公开边界另见 `PUBLIC-UI-CONTRACT.md`）；
- [`XUN-WEI-FENG-STYLE.md`](XUN-WEI-FENG-STYLE.md)：**实验性**“巽为风”样式与
  布局求解器（Scene → Plan，header-only 实现见
  [xun.hpp](../include/libliui/xun.hpp)）；
- [`XUN-JSON.md`](XUN-JSON.md)：巽为风 JSON 投影与 C ABI 会话
  （[ui/xun.h](../include/libliui/ui/xun.h)）；
- [`STATIC-LINKING.md`](STATIC-LINKING.md)：可选静态归档链接边界。

## 5. 测试、性能与 CI

- [`TESTING.md`](TESTING.md)：测试指南（本地增量优先、CI 全量矩阵兜底）；
- [`CI.md`](CI.md)：GitHub Actions 预设矩阵、文档/World 覆盖检查、安装 smoke
  与 sanitizer；
- [`PERFORMANCE.md`](PERFORMANCE.md)：可复现性能基线与退化方向参考（不作跨机器
  绝对常数门槛）。

## 6. 桌面、系统能力与多模态

- [`DESKTOP.md`](DESKTOP.md)：`libliui_desktop` Wayland 桌面捕获与输入控制
  （portal、PipeWire、OCR、KWin 窗口与 EIS 输入）；
- [`TRAY.md`](TRAY.md)：`libliui_tray` 托盘模块与景的后台驻留；
- [`MEDIA-PIPELINE.md`](MEDIA-PIPELINE.md)：流式文件解码、PipeWire 输出与参考
  播放管线；
- [`MULTIMODAL.md`](MULTIMODAL.md)：原生多模态现状——DeepSeek 图片视觉（按模型
  `input_modalities` 自动开启、像素预算与 offload、Files API `file_id` 复用）
  与 PDF/Office 文档解析问答（`document_parse`）已实现并真机实测通过；原生
  视频/音频为未来方向；
- [`UNIXD.md`](UNIXD.md)：`libliui-unixd` 本地 UDS 能力服务、`SO_PEERCRED`
  认证与 SSH/PAM 远程转发。

## 7. 应用与领域文档

> 景的当前规范、数据/法律/安全边界以 [`JING.md`](JING.md)（尤其 §6“用户须知”）
> 与 [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md) 为准；历史调研
> 与早期巩固记录不替代当前契约。

- [`JING.md`](JING.md)：景（jing）主书——定位、运行、模型与工具、机器记忆、
  备份与冷归档、World/LAP 接口与法律安全边界；
- [`JING-OBSERVABILITY.md`](JING-OBSERVABILITY.md)：异步结构化日志、用量台账
  汇总/导出、备份与存储完整性自动对账、后端压测（quick/soak）使用指南；
- 根目录 [`../AGENTS.md`](../AGENTS.md)：当前生效的项目记忆、硬约束、测试/桌面/Git 纪律
  与跨批次工程踩坑精要（精炼版，保证 LLM 上下文完整注入；历史全量日志见 `history/`）；
- [`TRADITIONAL-CALENDAR.md`](TRADITIONAL-CALENDAR.md)：农历/四柱/刻柱与
  传统历法数据子集；
- [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)：仓库内奇门验证 Demo
  （时盘/刻盘切片）的构建与说明；完整应用参考为外部 `yinpanqimen`；
- [`NOTEPAD.md`](NOTEPAD.md)：Notepad 参考应用说明。

## 8. 来源与历史归档

- [`PROVENANCE.md`](PROVENANCE.md)：代码来源、Lyren 关系、作者决定与许可；
- [`history/README.md`](history/README.md)：全部历史归档索引。

2027-01-02 文档口径整理与已完成专题归档（正文保留历史原貌，相对链接已重算）：

- [`history/AI-FIRST-ALIGNMENT-2027-01-02.md`](history/AI-FIRST-ALIGNMENT-2027-01-02.md)：路线图全量原件快照
  （含差距清单、逐批施工图与实测记录；当前 §3 总表与 §4 生效决策保留在原位）；
- [`history/DEFERRED-ROADMAP-REVIEW.md`](history/DEFERRED-ROADMAP-REVIEW.md)：保留/演进决策项复盘与建议原件
  （其中 R1、R2 与 M5 薄 worktree 建议均已落地）；
- [`history/IMPLEMENTATION-STATUS-2026-12.md`](history/IMPLEMENTATION-STATUS-2026-12.md)：旧《实现现状》按日期累积快照存档
  （含 2026-12-25 盘点与历史复核记录；原位已重写为当前精炼基线）；
2027-01-01 本轮整理新归档（完整记录保留，正文叙述保留历史原貌，相对链接已重算）：

- [`history/JING-DEEPSEEK-TODO.md`](history/JING-DEEPSEEK-TODO.md)：`DS-*`/
  `ARCH-*`/`FE-*` 全部批次已完成并通过目标机 `note` 终验后的实施与验收全记录；
- [`history/MAINTENANCE.md`](history/MAINTENANCE.md)：建立在已被推翻的 ABI
  冻结前提上的旧维护目标清单；
- [`history/CANVAS-ROADMAP.md`](history/CANVAS-ROADMAP.md)：P0–P4 已完成的
  Canvas 路线、ImGui/Canvas-2D 对照与后置评估触发条件；
- [`history/MATERIAL-C-DECISIONS.md`](history/MATERIAL-C-DECISIONS.md)：
  Material Batch C 一次性 C0 范围决策原件（结论已并入 `MATERIAL.md`）；
- [`history/QIMEN-NATIVE-APP.md`](history/QIMEN-NATIVE-APP.md)：早期“把
  `examples/qimen` 做成完整 App”目标记录（现行定位为验证 Demo）；
- [`history/IMPROVEMENTS.md`](history/IMPROVEMENTS.md)：IMP-01..63 完整盘点与
  验收流水全量存档（原位 `IMPROVEMENTS.md` 只保留暂缓项）。

2027-01-02 文档大整理新归档（后端审计 R1~R12 全部收官；保留原件与全部历史细节，当前生效规则已提炼至顶层契约与 `AGENTS.md`）：

- [`history/JING-BACKEND-AUDIT.md`](history/JING-BACKEND-AUDIT.md)：景与 libliui 后端审计
  63 个问题与 R1~R12 十二批重构路线图原件（全部 ✅ 已完成，含逐批 commit hash 与实测数据）；
- [`history/JING-BACKEND-HANDOFF.md`](history/JING-BACKEND-HANDOFF.md)：R1 开工至 R12 的
  跨会话交接报告、施工细节与环境踩坑全集（使命已完成归档）；
- [`history/AGENTS-FULL-LOG-2027-01-02.md`](history/AGENTS-FULL-LOG-2027-01-02.md)：整理前
  711 KB 版 `AGENTS.md` 的完整原件备份（含 B-465~B-820 与 R1~R12 全部批次历史流水，非当前契约）。

仓库根目录的 [`README.md`](../README.md) 是项目总入口。
