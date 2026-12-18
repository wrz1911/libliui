# libliui 文档

这里是当前设计、契约与实现的地图。libliui 由公共机制层
`libliui_core` / `libliui_ui`、可选 World 内核 `libliui_agency`、World
投影模块与 `libliui_agency_host` 组合根组成；Agent、AT-SPI、Canvas 与 UI 共享
同一个 World。景（jing）是 libliui 当前持续开发、可验证的真实应用段，也是
离火烧出的第一块真实投影；它不是框架核心的一部分。

## 先读什么

1. [`PRINCIPLES.md`](PRINCIPLES.md)：离为火，坎为水；一个 World，两扇门；法由
   框架，形由应用；Agent 友好就是无障碍；Canvas 完备性；景与地基的关系。
2. [`ARCHITECTURE.md`](ARCHITECTURE.md)：当前模块拓扑、公共接口、运行时与
   状态归属。
3. [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)：World / Node / Command /
   Profile / Session / Time / Grant / 投影协议。
4. [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)：Canvas Core 完备性契约；
   Path / Paint / Layer / Image / Text / Material 与对象模型。
5. [`MODULES.md`](MODULES.md)：公共层、语义内核、World 投影模块和可选模块。
6. [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)：当前代码基线、
   构建/测试命令、模块与示例入口。

## 契约与实现文档

- [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)：公开 UI 的测量、绘制与
  无障碍边界；
- [`ABI-POLICY.md`](ABI-POLICY.md)、[`API-STYLE.md`](API-STYLE.md)：公共 ABI
  与调用风格；
- [`PLATFORMS.md`](PLATFORMS.md)：Linux 硬基线、Wayland/systemd/Vulkan/C++26，
  Windows 仅评估，macOS 无限期延后；
- [`THEMING.md`](THEMING.md)：主题 token；
- [`INPUT-STATE.md`](INPUT-STATE.md)：输入、焦点、IME 与覆盖层状态；
- [`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)：宽色域/HDR 图像描述；
- [`STATIC-LINKING.md`](STATIC-LINKING.md)：静态归档边界；
- [`TESTING.md`](TESTING.md)、[`CI.md`](CI.md)、[`PERFORMANCE.md`](PERFORMANCE.md)：
  验证、回归门禁与性能基线；
- [`AGENT-ACCEPTANCE.md`](AGENT-ACCEPTANCE.md)：只读公开契约的 Canvas/UI
  验收场景与真实帧检查；
- [`DEVELOPMENT.md`](DEVELOPMENT.md)：事件驱动、需求型开发流程；
- [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)：尚未决定的平台与实现事项。

## 应用与域文档

> 景文档的当前口径以 [`JING.md`](JING.md) 与
> [`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md) 为准；
> [`DECISIONS.md`](DECISIONS.md) 是历史决策记录，后出的 B 条目会更新前面的
> 口径；研究、对比和巩固清单保留阶段性背景，不替代当前实现说明。

- [`JING.md`](JING.md)：景（jing）——实现愿望的原生 Agent 窗口、libliui 的真实
  应用段与所需模块；
- [`JING-MEMORY-SYSTEM-RESEARCH.md`](JING-MEMORY-SYSTEM-RESEARCH.md)：
  景的备份/操作账本/回溯打通、性能与长期数据增长研究；
- [`JING-MEMORY-COMPARISON.md`](JING-MEMORY-COMPARISON.md)：
  景与 Agent checkpoint、长期记忆、审计、快照/备份实现的对照；
- [`JING-CONSOLIDATION.md`](JING-CONSOLIDATION.md)：
  景现有备份/记忆/恢复目标的完成、未完成、加固与不足清单；
- [`JING-JOB-CONTROL-RESEARCH.md`](JING-JOB-CONTROL-RESEARCH.md)：
  异步 job 并发、进度与取消的调研及项目结论；
- [`JING-HELPER-AUTH-RESEARCH.md`](JING-HELPER-AUTH-RESEARCH.md)：
  备份 helper 常驻授权、Polkit 与本地 socket 的调研及结论；
- [`JING-REMOTE-ATTRIBUTION-RESEARCH.md`](JING-REMOTE-ATTRIBUTION-RESEARCH.md)：
  远端 unixd 的 host/boot_id/PID 与 journal 归因调研；
- [`UNIXD.md`](UNIXD.md)：`libliui-unixd` 本地能力服务、协议、systemd 与
  SSH/PAM 远程接入边界；
- [`TRADITIONAL-CALENDAR.md`](TRADITIONAL-CALENDAR.md)：农历/四柱/刻柱与
  黄历数据；
- [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)：奇门原生切片；
- [`QIMEN-NATIVE-APP.md`](QIMEN-NATIVE-APP.md)：奇门原生 App 的长期目标；
- [`NOTEPAD.md`](NOTEPAD.md)：Notepad 参考 App；
- [`UI-FOUNDATION.md`](UI-FOUNDATION.md)：即时模式 UI 基础与布局记录。

## 历史与来源

- [`DECISIONS.md`](DECISIONS.md)：用户与 Agent 的决定记录；其中包含项目早期的
  背景信息，当前架构以 [`ARCHITECTURE.md`](ARCHITECTURE.md) 为准。
- [`PROVENANCE.md`](PROVENANCE.md)：来源、作者决定与许可；
- [`history/README.md`](history/README.md)：已归档的路线图、长期清单、外部
  设计调研和逐轮实现记录。归档内容不是当前架构或契约的权威来源。

仓库根目录的 [`README.md`](../README.md) 是项目入口。
