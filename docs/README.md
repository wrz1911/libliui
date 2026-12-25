# libliui 文档

这里是当前设计、契约与实现的地图。libliui 由公共机制层
`libliui_core` / `libliui_ui`、可选 World 内核 `libliui_agency`、World
投影模块与 `libliui_agency_host` 组合根组成；Agent、AT-SPI、Canvas 与 UI 共享
同一个 World。Canvas 当前处于功能推进阶段（A-33）。公共 ABI/API 现为
**实验性**：采用方法论（快照、验证、索引、差异）维护公共边界，不设冻结
目标；0.1.0 不构成兼容承诺，变化必须同步公共头、ABI 快照、索引、契约、
示例、测试与迁移记录。
景（jing）是
libliui 当前持续维护、可验证的真实应用段，也是
离火烧出的第一块真实投影；它不是框架核心的一部分。

文档状态：`canonical` 是当前口径，`contract` 是技术契约，`experimental`
是当前仍可调整的实验性边界（尤其公共 ABI/API），`research` 是历史调研与
证据，`history` 是已归档材料。景的当前叙事与法律边界以
[`JING.md`](JING.md) 为准，当前实现状态以
[`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md) 为准；调研、对比与
阶段结论归档在 [`history/JING-RESEARCH.md`](history/JING-RESEARCH.md)，
不替代当前契约。

## 先读什么

1. [`PRINCIPLES.md`](PRINCIPLES.md)：离为火，坎为水；一个 World，两扇门；法由
   框架，形由应用；Agent 友好就是无障碍；Canvas 完备性；景与地基的关系。
2. [`ARCHITECTURE.md`](ARCHITECTURE.md)：当前模块拓扑、公共接口、运行时与
   状态归属。
3. [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)：World / Node / Command /
   Profile / Session / Time / Grant / 投影协议。
4. [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)：Canvas Core 完备性契约；
   Path / Paint / Layer / Image / Text / Material 与对象模型。
5. [`CANVAS-USAGE.md`](CANVAS-USAGE.md)：公开 Canvas 入口、生命周期、
   坐标/文字、Material shader 最小接口与 Fresh-Agent 验收缺口。
6. [`CANVAS-ROADMAP.md`](CANVAS-ROADMAP.md)：Canvas 能力审计、ImGui/Canvas-2D
   对照、下一批功能优先级与调研来源。
7. [`MODULES.md`](MODULES.md)：公共层、语义内核、World 投影模块和可选模块。
8. [`WORLD-COVERAGE.md`](WORLD-COVERAGE.md)：参考应用的 World 投影、动作、命令、输入、时间、render 覆盖清单与缺口。
9. [`JING.md`](JING.md)：景的完整主书——定位、运行、机器记忆、备份、
   用户须知与法律边界；先读 §6 的“用户须知：数据、法律与安全边界”。
10. [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)：当前代码基线、
    构建/测试命令、模块与示例入口；逐模块历史明细见
    [`history/IMPLEMENTATION-DETAIL-2026.md`](history/IMPLEMENTATION-DETAIL-2026.md)。

## 契约与实现文档

- [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)：**实验性**公开 UI 测量、
  绘制、有状态控制器、事件分发实现与无障碍边界；
- [`ABI-POLICY.md`](ABI-POLICY.md)：**实验性**公共 ABI 策略；保留快照、验证、
  索引、差异等 ABI 方法论，不冻结；旧冻结审计和逐项 ABI 附录分别归档在
  [`history/ABI-COMPATIBILITY-AUDIT.md`](history/ABI-COMPATIBILITY-AUDIT.md)、
  [`history/ABI-APPENDICES-2026.md`](history/ABI-APPENDICES-2026.md)；
- [`API-STYLE.md`](API-STYLE.md)：**实验性**调用风格草案；
- [`PLATFORMS.md`](PLATFORMS.md)：Linux 硬基线、Wayland/systemd/Vulkan/C++26，
  Windows 仅评估，macOS 无限期延后；
- [`THEMING.md`](THEMING.md)：主题 token；
- [`THEME-FILE.md`](THEME-FILE.md)：主题文件格式与 `apply_theme_text`/
  `load_theme_file` 用法；
- [`FONTS.md`](FONTS.md)：五族字体公开入口、`set_fonts` 与运行期切换；
- [`XUN-WEI-FENG-STYLE.md`](XUN-WEI-FENG-STYLE.md)：**实验性设计文档与实现**；
  纯 LLM 使用的样式与排版求解器“巽为风”；header-only 实现见
  [xun.hpp](../include/libliui/xun.hpp)，并持续扩展；
- [`XUN-JSON.md`](XUN-JSON.md)：巽为风的可选 JSON 投影；无外部
  JSON 依赖；提供 `run_tool` 与 `xun.catalog/solve/inspect/validate/patch/
  diff/measure/hit/caret/selection` 及 why/where 工具分发，C ABI 会话见
  [ui/xun.h](../include/libliui/ui/xun.h)；
- [`INPUT-STATE.md`](INPUT-STATE.md)：输入、焦点、IME 与覆盖层状态；
- [`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)：宽色域/HDR 图像描述、输出编码、线性工作空间与纹理颜色空间；
- [`MATERIAL.md`](MATERIAL.md)：**IMP-26 盘点**；Material v0 能力、缺口、明确不做的边界与下一批建议；
- [`MATERIAL-C-DECISIONS.md`](MATERIAL-C-DECISIONS.md)：Material Batch C 范围决策（backdrop、颜色空间、几何/管线、per-draw 参数）；
- [`MEDIA-PIPELINE.md`](MEDIA-PIPELINE.md)：媒体音频流式解码、PipeWire 输出与 player 参考管线；
- [`DESKTOP.md`](DESKTOP.md)：原生 Wayland 桌面捕获与输入控制可选模块（portal、PipeWire 捕获、OCR、KWin 窗口与 EIS 输入已落地；DMA-BUF/音频归入未来原生多模态方向，当前不承诺）；
- [`TRAY.md`](TRAY.md)：`libliui_tray` 托盘模块、景关闭到托盘、动态菜单与品牌
  像素图标设计；当前只声明/验证 KWin（B-779），其他合成器未评估；
- [`MULTIMODAL.md`](MULTIMODAL.md)：未来原生视频/音频多模态接口预留（Agent 媒体描述、artifact 传输、DeepSeek adapter 边界）；
- [`STATIC-LINKING.md`](STATIC-LINKING.md)：静态归档边界；
- [`TESTING.md`](TESTING.md)、[`CI.md`](CI.md)、[`PERFORMANCE.md`](PERFORMANCE.md)：
  当前验证入口、回归门禁与性能基线；逐轮测试记录归档在
  [`history/TESTING-ROUNDS-2026.md`](history/TESTING-ROUNDS-2026.md)；
- [`MAINTENANCE.md`](MAINTENANCE.md)：**实验性**旧维护目标清单（B-449）；
  其 ABI 冻结前提已撤销，仅供复核；
- [`AGENT-ACCEPTANCE.md`](AGENT-ACCEPTANCE.md)：只读公开契约的 Canvas/UI
  验收场景与真实帧检查；
- [`DEVELOPMENT.md`](DEVELOPMENT.md)：事件驱动、需求型开发流程；
- [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)：尚未决定的平台与实现事项；
- [`IMPROVEMENTS.md`](IMPROVEMENTS.md)：当前剩余的功能待改善事项
  （活跃工作清单，不是契约）；2026-12-22 原始工单的完成记录与历史评估已
  归档到 [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。

## 应用与域文档

> 景文档的当前口径以 [`JING.md`](JING.md) 与
> [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md) 为准；
> [`DECISIONS.md`](history/DECISIONS.md) 是历史决策记录，后出的 B 条目会更新前面的
> 口径；研究、对比和阶段结论统一收录在
> [`JING-RESEARCH.md`](history/JING-RESEARCH.md)，不替代当前实现说明。

- [`APP-LAYERING.md`](APP-LAYERING.md)：**应用规范**；领域库 / libliui 框架库 /
  应用层的解耦边界、接口与状态所有权、测试与升级约定（参考 `libqimen` 与
  `yinpanqimen` 的分工）；
- [`JING.md`](JING.md)：景（jing）——实现愿望的原生 Agent 窗口、数据与
  机器记忆、备份/恢复、容量/冷归档，以及 §6 的法律/用户知情与安全边界；
- [`UNIXD.md`](UNIXD.md)：`libliui-unixd` 本地能力服务、协议、systemd 与
  SSH/PAM 远程接入边界；
- [`TRADITIONAL-CALENDAR.md`](TRADITIONAL-CALENDAR.md)：农历/四柱/刻柱与
  黄历数据；
- [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)：奇门原生切片；
- [`QIMEN-NATIVE-APP.md`](QIMEN-NATIVE-APP.md)：奇门原生 App 的长期目标；
- [`NOTEPAD.md`](NOTEPAD.md)：Notepad 参考 App；

## 历史与来源

- [`DECISIONS.md`](history/DECISIONS.md)：用户与 Agent 的决定记录；其中包含项目早期的
  背景信息，当前架构以 [`ARCHITECTURE.md`](ARCHITECTURE.md) 为准；
- [`ABI-COMPATIBILITY-AUDIT.md`](history/ABI-COMPATIBILITY-AUDIT.md)：v0.1
  ABI/API 兼容性审计证据；其冻结结论已被作者推翻，ABI 验证方法保留；
- [`JING-RESEARCH.md`](history/JING-RESEARCH.md)：景的历史调研附录——记忆/
  备份/回溯系统、同类实现对照、异步 job、helper 授权、远端 unixd 归因——
  以及法律/用户知情调研；历史证据而非当前规范；
- [`UI-FOUNDATION.md`](history/UI-FOUNDATION.md)：原生 UI 基础阶段的实现
  记录；
- [`history/JING-CONSOLIDATION-2026-12.md`](history/JING-CONSOLIDATION-2026-12.md)：
  旧景巩固清单；当前状态已并入 `IMPLEMENTATION-STATUS.md`；
- [`PROVENANCE.md`](PROVENANCE.md)：来源、作者决定与许可；
- [`history/README.md`](history/README.md)：已归档的路线图、长期清单、外部
  设计调研和逐轮实现记录。归档内容不是当前架构或契约的权威来源。

仓库根目录的 [`README.md`](../README.md) 是项目入口。
