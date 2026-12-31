# libliui 文档地图

这里是当前设计、哲学、契约与实现文档的导航。libliui 由公共机制层
`libliui_core` / `libliui_ui`、可选 World 语义内核 `libliui_agency`、World
投影模块与可选组合根 `libliui_agency_host` 组成；Canvas、UI、Agent 与 Linux
AT-SPI 共享同一个 `World`。

**当前口径：**
- Canvas 既定功能路线（P0–P4）已完成，后续按真实需求驱动演进；不做 Qt/GTK 式
  控件或布局框架，ImGui 仅在即时绘制组织层面作为参照。
- 公共 ABI/API 为**实验性**：采用 ABI 方法论（快照、验证、索引、差异）维护
  公共边界，**不设冻结目标**；0.1.0 不构成二进制兼容承诺。这里的“相容性”指
  人与 LLM 依据公开材料能够编译、运行、测试的公共契约相容性。
- 景（jing）是持续维护、持续验证的真实应用段（离火烧出的第一块真实投影），
  不是框架核心的一部分。

**文档状态词：** `canonical`（当前总纲/口径）、`contract`（技术契约）、
`experimental`（仍可调整的实验性边界）、`research`（历史调研证据）、
`history`（已归档材料，不是当前契约的权威来源）。

## 1. 先读什么（哲学与核心契约）

1. [`PRINCIPLES.md`](PRINCIPLES.md)：总纲——离为火，坎为水；一个 World，
   两扇门；法由框架，形由应用；Agent 友好就是无障碍；Canvas 完备性。
2. [`ARCHITECTURE.md`](ARCHITECTURE.md)：当前模块拓扑、公共接口、运行时与
   状态归属。
3. [`APP-LAYERING.md`](APP-LAYERING.md)：领域库 / 框架库 / 应用层分层规范
   （以 `libqimen` 与外部 `yinpanqimen` 为参照）。
4. [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)：World / Node / Command /
   Profile / Session / Time / Grant 与 LAP 协议。
5. [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)：Canvas Core 完备性契约
   （Path / Paint / Layer / Image / Text / Material 对象模型）。
6. [`CANVAS-USAGE.md`](CANVAS-USAGE.md)：公开 Canvas 入口、生命周期、坐标/
   文字、Material shader 最小接口与 Fresh-Agent 验收说明。
7. [`WORLD-COVERAGE.md`](WORLD-COVERAGE.md)：参考应用的 World 投影、命令、
   输入、时间与 render 覆盖清单。
8. [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)：当前代码基线的
   实现范围、构建/测试入口与模块状态总览。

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
- [`ABI-POLICY.md`](ABI-POLICY.md)：**实验性**公共 ABI 策略（快照/验证/索引/
  差异，不冻结）；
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
- [`TRADITIONAL-CALENDAR.md`](TRADITIONAL-CALENDAR.md)：农历/四柱/刻柱与
  传统历法数据子集；
- [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)：仓库内奇门验证 Demo
  （时盘/刻盘切片）的构建与说明；完整应用参考为外部 `yinpanqimen`；
- [`NOTEPAD.md`](NOTEPAD.md)：Notepad 参考应用说明。

## 8. 来源与历史归档

- [`PROVENANCE.md`](PROVENANCE.md)：代码来源、Lyren 关系、作者决定与许可；
- [`history/README.md`](history/README.md)：全部历史归档索引。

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

仓库根目录的 [`README.md`](../README.md) 是项目总入口。
