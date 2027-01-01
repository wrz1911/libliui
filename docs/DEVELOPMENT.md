# 开发方式：事件驱动、需求型

`libliui` 不追求预先做完全部可能用到的功能。项目保持可扩展的基础能力，剩余
功能由真实需求驱动：用户 issue、PR、下游应用（景、奇门等）在使用中发现的
缺口，都可以成为下一步开发的输入。

**AI First 的需求来源（2027-01-02 明确）**：本项目定位 **AI First**（人与 LLM 共同协作的世界），
因此「需求」不只来自人类用户提 issue 或 PR——**Agent 在真实使用应用（操作 World/LAP）和维护项目代码
过程中遇到的「不够直接、要猜参数/状态、接口易误用、问题难复现、新旧口径矛盾」，本身就是一等需求信号**。
框架的本职是做让 Agent 觉得「够直接」的转换层，具体上层交互形态如 Qt/GTK 一样留给应用与使用者自由发挥。
详见 [PRINCIPLES.md](PRINCIPLES.md) §9。

> **当前阶段（2027-01-01 复核）**：Canvas 既定功能路线（P0–P4）已全部完成
> （历史路线归档于 [`history/CANVAS-ROADMAP.md`](history/CANVAS-ROADMAP.md)），
> 项目整体按本文“事件驱动、需求型”方式演进。公共 ABI/API 为实验性：采用
> ABI 方法论，不设冻结目标，0.1.0 不构成兼容承诺。旧的 B-448/B-449 稳定维护
> 清单已作为历史记录归档（[`history/MAINTENANCE.md`](history/MAINTENANCE.md)），
> 不再以此拒绝必要的接口修正。实验期接口调整必须同步头文件、ABI 快照、
> 索引、契约、测试、示例和文档。

## 日常维护与需求驱动

- 优先修复真实缺陷、回归、性能退化、安全问题和工具链兼容问题；
- 新功能与新模块默认由真实需求驱动（下游应用缺口、用户 issue/PR 或作者明确
  开启），不做没有消费者的提前扩张，不顺手做大范围无关重构；
- 公共 ABI/API 当前是实验性的；实验期允许必要的不兼容调整，但必须同步
  更新 ABI 快照、索引、契约、示例、测试和文档；若未来有版本承诺，再按
  届时规则处理；
- 涉及新功能时按本文“需求流转”流程先归类归属，再增量落地与验证。

## 原则

1. **基础先完整、可扩展**：事件循环、窗口、输入、Vulkan/文本绘制、即时模式
   UI、主题、布局和控件状态等基础能力要稳定、通用，不能绑死某个应用；
2. **按需求扩展**：没有真实使用场景的专用功能不提前塞进核心；
3. **应用先画、库后补**：景、奇门等真实应用先完成绘制和交互，发现缺少的控件、绘制
   原语或主题 token 后，再把可复用的部分做回 `libliui`；
4. **通用性优先**：来自某个应用的需求，进入库时先抽象成与音乐、棋局、账号
   无关的通用 API；应用专属内容留在应用或可选模块中；
5. **扩展不只是改代码**：公共 API/ABI、文档、测试、来源记录和许可证也同时
   更新；字段尾部追加是默认首选风格（非硬禁令），架构需要时直接破坏性重构，
   升对应库 `SOVERSION` 并同步快照与变更说明（非 SQL 迁移）。

## 需求流转

```text
user issue / PR / 景、奇门 App 使用
        │
        ▼
明确使用场景、最小复现和期望行为
        │
        ├─ 应用专属 ──→ 留在应用层
        ├─ 某种媒体/平台专属 ──→ 可选模块
        └─ 通用 GUI 能力 ──→ core 或 ui 的增量扩展
                              │
                              ▼
                 公共 API/ABI 草案 + 测试 + 文档/来源
                              │
                              ▼
                        下一个版本
```

## 归类规则

- 窗口、输入、IME、剪贴板、Vulkan、字体/文本、Canvas、事件循环：`libliui_core`；
- 布局、滚动、焦点、按钮/输入框/菜单/模态/提示、主题 token、动画状态：
  `libliui_ui`；
- 图片编解码、图标、媒体解码/输出、播放器、网络/provider：可选模块；
- 景的对话/工具业务、播放器页面、奇门盘面、音轨/歌单/歌词：应用层。

## 早期 Lyren 基础能力迁移（已并入基线）

早期已从 Lyren 迁入并自研扩展的基础能力（现已融入 `libliui_ui`，现行能力以
[`MODULES.md`](MODULES.md)、[`IMPLEMENTATION-STATUS.md`](IMPLEMENTATION-STATUS.md)
与 [`PROVENANCE.md`](PROVENANCE.md) 为准）：

- 即时模式 UI 上下文、布局/裁剪/滚动、焦点与控件状态；
- 按钮、输入框、标签页、滑块、开关、菜单、模态、提示、tooltip、toast 等；
- cubic-bezier/spring 动画、悬停/按压反馈、出现/消失与滚动动效；
- 单行/多行文本编辑、文本框、IME 预编辑与光标状态；
- 帧调度/按需重绘状态；
- 通用主题系统（只保留 Light=Paper、Dark=Obsidian 两套内置主题）；
- 通用图标栅格化基础（只带通用图标集，应用可另行补齐自己的图标）。

音乐播放器专属的歌词、歌单、账号、在线服务 provider、托盘等不进入 GUI 核心。

## 验证入口（本地增量优先，CI 全量矩阵兜底）

本地开发与提交前遵循 [`AGENTS.md`](../AGENTS.md) 的**增量验证纪律**：

- **纯文档改动**：直接更新提交，不跑构建或测试套件，最多跑秒级的
  `python3 scripts/check_docs_links.py` 与 `git diff --check`；
- **代码改动**：只增量构建受影响的 target（含对应测试二进制），再跑定点测试：

```sh
# 例：只改了景 Agent 逻辑
cmake --build --preset jing-release --target libliui_jing <对应测试target> -j "$(nproc)"
ctest --preset jing-release -R '^jing\.agent$' --output-on-failure
# 景的 Python 脚本也可直接单跑（需 Wayland 会话）
python3 tests/jing/test_jing_smoke.py ./build-jing-release/libliui_jing
```

  注意：先构建对应测试 target 再跑 `ctest -R`，避免测试二进制停留在旧版本
  造成假失败（B-746）；不要只构建应用 target 就跑无过滤的全量 `ctest`。
- **跨模块公共 ABI 大改**：全仓受影响的库、应用与对应测试 target **一起重编**，
  跑全部 ABI 快照/库存/索引检查（`abi_symbols`/`abi_headers`/`abi_inventory`/`llm_api_index`）
  加上受影响模块的定点功能测试——**仍不需要默认跑无关 GUI 全量回归**；
- **全量验证**：`cmake --workflow --preset verify-jing-release` 全量 workflow
  与 `scripts/ci.sh` 预设矩阵由 GitHub Actions CI 执行；本地仅在用户明确要求
  全量验证时才跑。
- 测试输出 `SKIP:` 的项在 CTest 中显示为 Skipped，不算 Passed（B-747）；
  详见 [TESTING.md](TESTING.md) §0.1。

## 公开 UI ABI 的节奏

当前 `libliui_ui` 已开放一批公共 C ABI 与 C++26 封装（交互与无障碍边界见
[`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)，公共符号以
[`LLM-API-INDEX.md`](LLM-API-INDEX.md) 与 ABI 快照为准），签名不设冻结目标。
内部实现仍先在参考应用与真实场景中验证，等景、奇门等应用或外部 issue/PR 给出
真实使用场景后再按当前 ABI 方法论逐项公开，避免在没有消费者时一次性承诺大量
UI 接口。
