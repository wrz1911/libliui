# 功能待改善清单（2026-12-22 原始快照，已归档）

> 状态：**历史归档（2026-12-23 整理）**。这是 2026-12-22 创建的活跃工单
> 原始快照；其中大多数条目已完成，相关结论、B 编号、提交 hash 与验证记录
> 保留在本文供追溯。当前仍需处理的事项已迁到
> [`../IMPROVEMENTS.md`](../IMPROVEMENTS.md)，不要再以本文件作为当前待办清单。
>
> 本文件不改变 README/PRINCIPLES 的定位。原文的完成勾选和 B 编号均按当时
> 记录保留，新增结论以 [`DECISIONS.md`](DECISIONS.md) 和
> [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md) 为准。
>
> 优先级：**P0** 正确性/流程止血；**P1** 公共能力闭包；**P2** 增强或后置。
> 同组内先做不依赖决策的项。P0（IMP-01..IMP-04）已完成（B-745..B-748）；
> IMP-05 已完成（B-749，公开 header-only 交互法层）；IMP-06 已完成
> （B-750，公开 TextEdit 键位助手）；IMP-07..11 已完成（B-757，斜体、
> 行高、字距、字体族/字重、装饰颜色/厚度）；IMP-12 的 P0 与 IMP-43 的
> 常见 Markdown 编辑辅助已完成（B-758）；IMP-13 的彩色/位图字形能力
> 查询与回退已完成（B-759）；IMP-14 手动压缩完成（B-760）；IMP-17 定时器
> 持久化完成（B-761）；IMP-18 自由文本询问完成（B-762）；IMP-15 的 RPC
> 远端 unixd shell（默认主机 shell/fs）核对与测试完成（B-763）；Canvas
> D 组 P1（IMP-20..25）完成（B-764，提交 `6c8d4d2`）；IMP-26 Material
> v0 盘点与公开示例/边界验收完成（B-765）；IMP-27/28 桌面 window source/
> mapping 校验与 EIS text 输入完成（B-767，提交 `28d40c3`）；IMP-29/38
> 归入未来原生多模态方向，当前不承诺；IMP-30 的 mock EIS CI 自动化
> 已完成（B-769），真实 KWin 半自动 smoke 仍待后期；IMP-19 景 PNG-only
> snapshot 完成（B-771），IMP-31 多格式解码暂缓；IMP-32 流式解码与参考
> 播放管线完成（B-772）；IMP-33 文件选择器后台扫描完成（B-773）；IMP-35
> 无头 Wayland/软 Vulkan CI 子集完成（B-774）；IMP-36 的 CI 预设口径已
> 核实并统一（B-775）；IMP-34 静态 target 补齐完成（B-777）；IMP-12 的
> P1 扩展仍待做；IMP-37 巽为风未接入能力的文档口径与 limitations 已完成
> （B-778）；IMP-39 托盘隐藏只声明 KWin（B-779）；IMP-40 AT-SPI 多动作与
> Text 字符几何完成（B-780）。
>
> 依据：2026-12-22 的只读审计。当时 `build-jing-release` 的 160 项测试全过，
> 但其中 49 项因没有 Wayland 会话而 SKIP（IMP-03 完成后 CTest 显式列出
> 52 项 Skipped，含其他前置条件）；且直接 ctest 前若未构建全部测试目标，
> 会产生过期的测试二进制/`libliui-unixd` 假失败。

## A. P0 — 先止血（正确性、流程、文档）

> 已全部完成，提交 `0e91f65`（B-745..B-748）。

- [x] **IMP-01（P0）景：摘要调用必须把截断判为失败**
  - 现状：`compact_context` 的默认摘要调用只检查响应结构和非空内容；
    `ChatCompletionStream` 已把 `finish_reason` 放进响应（`../examples/jing/agent.cpp#L2519-L2520`），
    但摘要处没有使用（`../examples/jing/agent.cpp#L5347-L5368`）。模型因
    `max_tokens=2048` 截断时，非空且变小的摘要会被提交。
  - 验收：摘要响应出现 `finish_reason == "length"`（及其他截断标识）时
    返回失败、`history_` 不变；补 `jing.agent` 用例（截断、空内容、正常摘要）；
    更新 `JING.md` 的摘要语义。
  - 参考：`history/JING-RESEARCH.md` 第 8.3 节“max-tokens 截断算失败”。
  - 已完成（B-745）：`summary_response_text()` 覆盖 length/content_filter；
    验证 `ctest --test-dir build-jing-release -R '^jing\.agent$'`。

- [x] **IMP-02（P0）测试入口必须构建全部测试目标**
  - 现状：在只构建过 `libliui_jing` 的构建目录直接 ctest，出现 4 个假失败
    （`ui.canvas_cpp`、`unixd.protocol`、`jing.remote_fs_edit`、`jing.markdown`），
    根因是测试二进制/`libliui-unixd` 停留在旧日期（12-20/12-21），
    而源码/库已更新；重建后全部通过。
  - 验收：提供一个不会漏的验收入口，推荐 CMakePresets workflow preset
    （如 `verify-jing` / `verify-jing-release`）或 `scripts/` 下脚本：
    “构建该预设的全部目标 → ctest”。在“只构建过 `libliui_jing`”的构建
    目录上运行该入口必须全绿；更新 `DEVELOPMENT.md` / `TESTING.md`；
    若采用 workflow preset，`cmake --workflow --list-presets` 可见。
  - 已完成（B-746）：`cmake --workflow --preset verify-jing-release` 在测试
    目标不完整的 `build-jing-release` 上构建全部目标后测试通过。

- [x] **IMP-03（P0）SKIP 不得计入 Passed**
  - 现状：无 Wayland 的测试打印 `SKIP: no Wayland session` 后返回 0，CTest
    计为 Passed（本次 160/160 中 49 项实际 SKIP）。
  - 验收：为依赖 Wayland/GPU/AT-SPI 的测试统一定义 skip 退出码，并在
    CMake 中设置 `SKIP_RETURN_CODE`（如 77），或由测试 wrapper 让 CTest
    输出 `***Skipped`；ctest 汇总能区分 Passed/Failed/Skipped，并在
    TESTING/CI 文档说明 skip 判定。
  - 备注：先清点 `tests/` 中哪些脚本打印 SKIP 后 `exit 0`，避免只改
    CTest 属性而脚本语义不匹配。
  - 已完成（B-747）：根 `CMakeLists.txt` 定义 `libliui_mark_skippable_tests()`，
    对调用目录的所有测试设置 `SKIP_REGULAR_EXPRESSION "SKIP:"`；各测试目录
    末尾调用。CTest 输出 52 项 `(Skipped)`，不再计入 Passed。

- [x] **IMP-04（P0）修正已知文档漂移**
  - 现状：三处已核实：
    1. `AGENCY-PROTOCOL.md#L82` 写“景尚未接入自己的 render provider”，
       但 `../examples/jing/main.cpp#L7908` 已 `frame_snapshot.attach(world_)`，
       `WORLD-COVERAGE.md#L96-L97` 也写明景使用共享 provider；
    2. `IMPLEMENTATION-STATUS.md#L20` 写 735 个 C 符号/234 个头文件，
       `check_llm_api_index.py --check` 实际为 736/235；
    3. `MODULES.md#L103-L117` 列出的 `minimal`/`gui`/`everything` 预设不在
       `../CMakePresets.json`；要么改成“建议方案、当前未提供”，要么实际
       提供预设。
  - 验收：三处修正；`python3 scripts/check_docs_links.py`、
    `python3 tests/core/check_llm_api_index.py --check`、`git diff --check`
    通过。
  - 已完成（B-748）：三处已修正，另修正 `TESTING.md` B-634 历史计数口径和
    `LLM-NATIVE.md` 的当前计数；文档链接、API 索引、World 覆盖检查与
    `git diff --check` 通过。

## B. P1 — 公共 UI 与文本

- [x] **IMP-05（P1，先决策）公开 UI 交互层：方向与落地**
  - 现状：公开控件是描述符 + `measure_*` + `draw_*`
    （`../include/libliui/ui/button.h#L34-L56`）；可点击、带焦点状态的
    即时模式 `Ui` 在内部 `ui/ui.hpp`，参考应用
    `../examples/notepad/main.cpp#L41`、`../examples/ui-preview/main.cpp#L41`
    直接 include 内部头。公开层明确不拥有全局焦点/键盘遍历/浮层焦点陷阱
    （`OPEN-QUESTIONS.md#L22-L27`、`PUBLIC-UI-CONTRACT.md#L24-L37`）。
  - 验收（二选一定稿并写进 `PUBLIC-UI-CONTRACT.md` / README）：
    - A：新增可选公开交互模块（如 `libliui_ui_widgets`）：Id、hit test、
      hover/pressed/disabled、焦点可见、键盘遍历、默认 Enter/Escape、
      模态/浮层焦点陷阱与 roving focus；`core`/`ui` 不反向依赖，World
      仍只是快照/动作投影；
    - B：确认公开层只提供原语：把 Notepad/UI preview 迁移到公开 API，
      或明确标注为内部实现/不可作为外部示例，并给出外部应用自建交互层的
      最小模板。
  - 落地后有一个只用公开头文件的最小可交互示例（点击按钮、Tab 焦点、
    键盘触发），ABI 符号/头快照/索引/测试同步。
  - 已完成（B-749）：采用 A 方案的克制版，公开 header-only
    `ui::InteractionContext`（`include/libliui/ui/interaction.hpp`）：可选、
    调用方持有、无全局状态、不绘制/不布局/不持有控件值、不依赖 World；
    提供 Id、指针 hover/press/release/click/drag、focus/focus-visible、
    Tab/Shift+Tab、Enter/Space、默认/取消、模态/浮层焦点陷阱与 roving。
    新 C ABI 符号为 0（C++26 header-only），API 索引头数更新为 236；
    测试 `ui.interaction` 覆盖全部交互分支；最小示例
    `examples/ui-interaction`（只使用公开头文件）。契约 4.1、
    ARCHITECTURE/API-STYLE/LLM-LEXICON/LLM-RECIPES/llms.txt 已同步。
    验证：`ctest --test-dir build-jing-release -R '^ui\.interaction$'` 通过；
    `cmake --workflow --preset verify-jing-release` 全量通过；虚拟 KWin 下
    示例 `--quit-after-ms 500` 退出 0。

- [x] **IMP-06（P1）TextEdit 可复用键位映射**
  - 现状：公开 `ui::TextEdit` 提供编辑操作（如 select_all），但事件适配器
    只处理 TEXT_INPUT 和可打印文本 KEY，不映射方向、Home/End、
    Backspace/Delete、撤销/重做、Shift 选区（`PUBLIC-UI-CONTRACT.md`
    第 4 节）；参考应用各自实现。
  - 验收：提供可选、调用方驱动的键位映射助手（`core::KeyEvent` + mods →
    TextEdit 动作），不接管全局焦点或事件路由；覆盖方向键、Home/End、
    Backspace/Delete、Ctrl/Cmd+A、撤销/重做、Shift 扩展选区、插入/删除词
    （若平台约定）；补单测；若 IMP-05 选 A，本项可并入其键盘层。
  - 已完成（B-750）：新增 C ABI `libliui_ui_text_edit_key` 与 C++
    `TextEdit::handle_key`，返回 HANDLED/COPY/CUT/PASTE/SUBMIT/CANCEL/
    IGNORED 动作和编辑状态是否变化；方向键/Home/End 按逻辑行（软换行视觉
    移动仍由 `TextLayout`/应用负责），Up/Down 单行忽略，Tab 交给焦点路由，
    Ctrl+Z/Y/Shift+Z 撤销重做，Ctrl+Backspace/Delete 删词，可打印文本走
    `insert_key_text`；COPY/CUT 保留选区，剪贴板由调用方处理，不取焦点、
    不接事件路由、不请求重绘。同时修正 IME `apply_text_input`：删除长度
    按 UTF-8 字节并在有选区时覆盖选区，按键文本回退在光标处移除（B-751
    另修 Wayland 端）。测试 `ui.text_edit` 覆盖；完整验收见
    `docs/history/TESTING-ROUNDS-2026.md` §330。

- [x] **IMP-07（P1）文本斜体**
  - 现状：core 文本样式 flags 只有 BOLD/UNDERLINE/STRIKETHROUGH/OVERLINE/
    MONO/ALTERNATE（`../include/libliui/core/canvas.h#L80-L86`）；document
    run 只有 BOLD/UNDERLINE/MONO（`../include/libliui/ui/document.h#L14-L16`）；
    Markdown 明确无 italic（`../include/libliui/ui/markdown.hpp#L12-L15`）。
  - 验收：core 增加 italic（C ABI 追加；符号/头快照、API 索引、文档同步）；
    UI document 与控件可传 italic；Markdown 支持 `*`/`_` 斜体；不破坏旧
    `struct_size` 与既有文本测量；补布局/像素测试；xun 若暴露对应样式则
    同步。字体无斜体字形时采用合成倾斜需写明策略并测试。
  - 已完成（B-757，提交 `8747f25`）：`LIBLIUI_TEXT_STYLE_ITALIC`、Fontconfig 斜体面选择
    （无合成倾斜，缺失时按 Fontconfig 回退并在文档写明）、公开 UI
    document italic 与 Markdown `*em*`/`_em_`；核心布局测试与
    `jing.markdown` 通过。

- [x] **IMP-08（P1）行高（line-height）控制**
  - 现状：只有字体度量 `line_height`；`libliui_text_style` 只有
    flags/size/color（`../include/libliui/core/canvas.h#L100-L104`），布局
    输出只有 width/height/line_count（`../include/libliui/core/text_layout.h#L29-L34`）。
  - 验收：文本样式/布局提供行高设置（倍数或像素，二选一并写清语义）；
    measure、行盒基线、hit/position/caret/selection、ellipsis/shrink 与 UI
    控件一致；默认值保持现有行为；测试与 ABI/索引/文档同步。
  - 已完成（B-757，提交 `8747f25`）：`libliui_text_style.line_height` 为逻辑像素、0=字体
    度量、正值是最小行盒高度（不压过字体升降部）；核心布局/基线/caret/
    选中/hit/度量与 Painter text_in 一致；默认 0 行为不变。

- [x] **IMP-09（P1）字距（letter-spacing）控制**
  - 现状：无 letter-spacing。
  - 验收：公开文本样式可设置字距；测量/绘制/hit/选区/caret 使用同一度量；
    0 值保持现有行为；测试、ABI/索引/文档同步。
  - 已完成（B-757，提交 `8747f25`）：`letter_spacing` 为字素簇之间的额外逻辑像素，进入
    Shaper 缓存键（含 em 量化位），布局/绘制/hit/选区/caret/换行/省略号
    共用；0 保持原行为。

- [x] **IMP-10（P1）字体族/字重选择扩展**
  - 现状：全局只有 5 个字体槽（`../include/libliui/core/font.h#L17-L29`），
    xun 节点级只有 default/alternate（`../include/libliui/xun.hpp#L252`），
    字重只有 bold 位。
  - 验收：先定 API 形态（run 级 family？字重档位？fallback 策略、布局缓存键
    与 Atlas 缓存键如何包含新字段）；实现并测试；
    `libliui_core_list_system_fonts` 枚举的 family 至少可用于设置面板与
    一个真实文本样例；ABI/索引/文档同步。
  - 已完成（B-757，提交 `8747f25`）：`libliui_text_style` 追加 run 级 `family` 与 `weight`
    （0 沿用 BOLD；100..900 映射到现有 regular/medium/semibold 最近档）；
    family 经 Fontconfig 懒解析，缺失字形回退全局配置链；解析后的 face 进入
    Shaper/Atlas/布局缓存键。`family_face` 与真实文本布局测试通过，UI
    设计器/设置面板可直接使用 `libliui_core_list_system_fonts` 的 family。

- [x] **IMP-11（P1）文本装饰颜色/厚度**
  - 现状：装饰只按字体度量绘制，颜色/厚度不可配置
    （`CANVAS-ROADMAP.md#L129-L135`）。
  - 验收：公开样式增加装饰颜色/厚度字段（可选，默认沿用当前字体度量）；
    draw 与测量保持解耦；测试；ABI/索引/文档同步。
  - 已完成（B-757，提交 `8747f25`）：`decoration_color`（alpha 0 用文字色）与
    `decoration_thickness`（0 用字体度量，逻辑像素）；Painter 装饰线、
    布局 run 分组/哈希已包含字段，测量不受装饰影响。

- [x] **IMP-12（P1）Markdown 补齐：CommonMark + GFM 日常语法（范围见 MARKDOWN-RESEARCH）**
  - 现状：约 700 行行级/递归解析器只覆盖 ATX 标题、围栏代码、引用、简单
    列表、分隔线、简单表格、粗体/斜体/代码/内联链接；缺 Setext、缩进
    代码、完整引用/列表、转义、实体、引用式/折叠式/快捷链接、图片、
    自动链接、删除线、任务列表、规范强调/代码 span 规则等。斜体已由
    B-757 补上；景只有助手最终消息用 Markdown。
  - **范围决定**：采用 vendor 的 md4c 0.6.x（MIT、无依赖、CommonMark
    0.31.2 合规、GFM 扩展）作为解析内核，目标方言为 CommonMark 0.31.2 +
    GFM 核心（表格/任务列表/删除线/裸 URL 与邮箱自动链接），详见
    `history/MARKDOWN-RESEARCH.md` §3；不再继续扩展现有自研递归解析器
    追完整规范。
  - P0 验收：
    - 块级：ATX/Setext 标题、段落、硬/软换行、缩进/围栏代码、引用（嵌套/
      惰性续行）、无序/有序/嵌套/混合/续行/紧松列表、任务列表、分隔线、
      GFM 表格（对齐、转义竖线、单元格内行内样式）；
    - 行内：反斜杠转义、HTML 实体、代码 span（可变反引号/空格规则）、
      粗体/斜体/粗斜体/删除线、内联/引用式/折叠式/快捷链接与链接标题、
      图片（alt + 链接回退，不加载网络资源）、自动链接；
    - 安全：禁用原始 HTML（按字面文本），不联网、不读文件、不执行 HTML；
    - Document：新增删除线 flag 等所需 run 语义；表格先用等宽块并保留
      对齐/单元格 run；任务列表只读 `☐`/`☑`；保留 code copy 回调；
    - 测试：`jing.markdown` + 新增 CommonMark/GFM 代表性与回归用例；
      `ui.document` 渲染/命中/复制；ABI/索引/文档同步。
  - P1（可后置）：inline code 底色/圆角、脚注/admonition 等 md4c 扩展
    （默认关闭）、专门表格布局、真实图片渲染。
  - 明确不做：原始 HTML 渲染、网络图片代理、数学/wiki/spoiler 等非基础
    扩展、“源字节范围/编辑映射”（md4c 不提供完整块级源位置，需独立
    编辑器模型）；若“富文本范围”指嵌套样式 run，已由 md4c 事件 +
    DocumentRun 覆盖。
  - Jing 展示：建议助手最终消息和推理/过程使用同一 Markdown、shell 输出
    保持等宽纯文本；用户消息是否渲染写进 `JING.md`（研究文档建议渲染，
    但这是产品决定）。
  - 输入框里的 Markdown 编辑快捷键/列表续行/围栏自动缩进属于独立的
    TextEdit 编辑辅助，不与解析器混做；见 `MARKDOWN-RESEARCH.md` §8。
  - 已完成 P0（B-758，提交 `653662a`）：vendor md4c 0.6.0（MIT）并编译进 `libliui_ui`；
    新增 `libliui_ui_markdown_render`/`code_blocks` C ABI 与
    `include/libliui/ui/markdown.h`；CommonMark+GFM 核心、转义/实体/
    链接引用/图片 alt+link/自动链接/任务列表/删除线/表格对齐、HTML 字面；
    `jing.markdown` 新增覆盖并全量通过；P1（inline code 底色、脚注/
    admonition、专门表格布局、真实图片）未做。

- [x] **IMP-43（P1）Markdown 输入编辑辅助（常见子集）**
  - 范围：只做最常见的输入辅助，不做完整 Markdown 编辑器，也不做所有
    语法快捷键。
  - 验收：公开 header-only `ui::markdown_edit` 提供 Ctrl+B/I 的选区强调
    包裹/解除与光标处空标记插入；Enter 续行无序/有序/任务列表与引用块；
    空列表项 Enter 退出；应用（景会话输入框）接入 Ctrl+B/I 与
    Shift+Enter 续行；测试覆盖并保持 TextEdit 撤销/选区语义。
  - 已完成（B-758，提交 `653662a`）：`include/libliui/ui/markdown_edit.hpp`；
    景输入框接入 Ctrl+B/I 与 Shift+Enter 续行；`ui.text_edit` 新增用例
    通过；代码围栏自动缩进/更多快捷键未做。

- [x] **IMP-13（P2）彩色/位图字形轮廓替代**
  - 现状：Text outline 对颜色/位图字形返回 UNSUPPORTED
    （`CANVAS-ROADMAP.md#L129-L135`），emoji 等无法参与轮廓 Path 组合。
  - 验收：明确策略并落地其一：提供轮廓化替代（如纹理蒙版/位图轮廓）或
    给调用方查询能力并给出可靠回退；文档与测试；不破坏现有 outline 语义。
  - 已完成（B-759，提交 `806566c`）：采用“能力查询 + 回退”，不把位图硬转 Path。新增
    `libliui_core_text_outline_supported` 与 C++ `Text::outline_supported`；
    查询不构造 Path，和 `outline` 共用 glyph face/加载/outline format/
    decompose 检查；`outline` 原有 `UNSUPPORTED` 与 Path 不变语义保持。
    含彩色/位图字形时查询返回 false，调用方回退到 `text_draw`（它仍走
    彩色 atlas）；位图轮廓/纹理掩码不在本轮，后续如需真实 emoji 描边/
    阴影应另设 texture/mask API。

## C. P1 — 景（Jing）

- [x] **IMP-14（P1）手动压缩入口**
  - 现状：`compact_context` 只有自动路径（阈值
    `../examples/jing/agent.cpp#L7312`、截断重建 `#L7329`、溢出 `#L7418`）；
    未见 `/compact` 或 UI/RPC 手动触发。
  - 验收：GUI（命令/按钮）与 RPC（消息类型）提供手动压缩；空闲可执行；
    回合进行中返回 busy 或排队（二选一并文档化）；成功/失败产生可见事件；
    测试。
  - 已完成（B-760，提交 `d78fe9e`）：输入框 `/compact`（清空输入并提示，回合中拒绝且不排队）；
    新增 RPC `{"type":"compact"}` 返回 `compacted:true` 或 busy/失败错误；
    远端窗口走异步 `compact` 并在响应/状态栏显示结果；本地 GUI 用专属
    worker 压缩、事件/失败可见并持久化历史。`Agent::compact_now()` 支持
    手动压缩且不受 `compaction_enabled` 自动开关限制；`jing.agent` 与
    `jing.rpc` 增加用例。

- [x] **IMP-15（P1）RPC/无窗口模式支持远端 unixd shell**
  - 现状：`--mode rpc` 复用本地 shell（`JING.md#L712-L715`）；远端 shell
    只在带 `--unix-socket` 的 GUI/远程会话路径。
  - 验收：无界面 RPC/服务端在配置远程主机时与 GUI 一致地走 unixd
    （至少 shell/fs）；或明确声明不支持并提供替代方案（写入 JING）；
    测试 `jing.rpc` / `jing.remote_session`。
  - 已完成（B-763，提交 `0f6bb7d`）：核对主程序启动路径确认 RPC 模式已读取
    `remote_host_default`/`--unix-host`/`--unix-socket` 并建立
    unixd `environment`、`RemoteFileProvider` 与远端 shell runner；本次补
    `jing.remote_hosts` 的默认主机 `fs_edit` 断言，并修正 JING 中“RPC
    只用本地 shell”的旧描述；真实 unixd 测试覆盖默认主机 shell/fs 与
    远端执行归因。

- [ ] **IMP-16（P2）远端 fs_watch / process_* 边界**
  - 现状：远端模式不支持 `fs_watch`（inotify 本机机制），`process_*` 只观测
    本机（`JING.md#L1878-L1881`）。
  - 验收：决定支持（unixd 侧 inotify/轮询事件、远端进程观测）或不做；
    若不做的结论与工具描述/文档一致并给出替代；若做，补 unixd 协议与回归
    测试。
  - 加固（B-770，提交 `f3ce075`）：远端 provider 下 `process_list`/`process_inspect`/
    `process_tree` 明确拒绝，不再回传本机 `/proc`；`fs_watch` 错误补充
    `fs_list`/`fs_stat`/远端 shell 替代提示；测试覆盖远端 process 拒绝。
    远端 fs_watch/process 协议实现仍保持未做，后续按真实需求决定。

- [x] **IMP-17（P1）定时器持久化**
  - 现状：`schedule_timer` 只存内存（项目记忆与工具实现），重启丢失。
  - 验收：定时器写入 `SessionStore`（含会话、prompt、due_unix_ms、状态），
    启动时恢复并处理已过期项；GUI 与 RPC 行为一致；测试覆盖重启恢复与取消。
  - 已完成（B-761，提交 `e529cdb`）：Agent 定时器支持 `timer_load`/`timer_save` 钩子，
    JSON 记录 next_id、timer_id、prompt、due_unix_ms、status=pending；GUI
    按 `SessionTag`、RPC 按当前会话接入 SessionStore 的
    `session_timers:<session_id>`，创建/切换会话恢复，调度/取消/取走时写回；
    RPC 启用 `timer_tool` 并新增按最近到期时间的等待与 `timer_fired` 事件；
    `jing.agent` 覆盖恢复/过期/取消不恢复，`jing.timer_persist` 覆盖真实
    RPC 进程重启恢复。

- [x] **IMP-18（P1）ask_user_question 支持自由文本回答**
  - 现状：只支持 1–8 个选项，答案是 `selected`/`skipped`
    （`JING.md#L1114-L1118`）。
  - 验收：增加可选自由文本/单项“其他”输入（GUI 模态、RPC、远程会话一致）；
    保持旧答案形状兼容；工具 schema、文档与测试。
  - 已完成（B-762，提交 `e1491ca`）：工具 schema 增加可选 `allow_free_text`；GUI 模态增加
    “其他回答”输入框/提交按钮（输入后 Enter 提交，Esc 跳过），仍可点选项；
    RPC 询问请求带 `allow_free_text`、回答可带 `text`；远程会话沿用同一
    模态与消息字段。工具结果保持 `selected`/`skipped`，自由文本非空时追加
    `text`；`jing.agent`、`jing.rpc` 与 `jing.ask` 覆盖。

- [x] **IMP-19（P2）景 render.snapshot 可选 PNG**
  - 现状：景不链接 `libliui_image`，render.snapshot 无 PNG 路径
    （`WORLD-COVERAGE.md#L96-L98`）。
  - 验收：构建启用 image 时景 provider 支持 `format:"png"`；未启用时保持
    明确错误；测试与文档。
  - 已完成（B-771，提交 `1200575`）：景在 `LIBLIUI_BUILD_IMAGE=ON` 时链接
    `libliui_image` 并定义 `LIBLIUI_EXAMPLE_IMAGE_PNG=1`，只开放 PNG
    snapshot（`format:"png"` + artifact/inline）；未启用时继续明确
    unsupported；不增加 JPEG/WebP/GIF。`jing.agency` 覆盖 PNG 与无 image
    构建拒绝路径。

## D. P1 — Canvas

- [x] **IMP-20（P1）CanvasPattern：隐式原点/不缩放/独立 transform**
  - 现状：CanvasPattern 能力未实现（`CANVAS-CONTRACT.md#L316`、
    `CANVAS-ROADMAP.md#L112`、`#L125`）。
  - 验收：新增 pattern 资源或扩展 Image Paint 语义，实现隐式坐标空间原点、
    不随当前变换缩放、独立 pattern transform 与 Canvas 2D 对齐；补离屏
    像素测试与公开文档/LLM 词表；ABI 实验性同步。
  - 已完成（B-764，提交 `6c8d4d2`）：扩展 Image Paint（`LIBLIUI_CORE_PAINT_FLAG_PATTERN`、
    `pattern_matrix[6]`、`pattern_repeat`；C++ `Paint::image_pattern`）。
    pattern 锚定 Canvas 逻辑原点、不随当前变换；2×3 矩阵从图像像素映射到
    Canvas 逻辑坐标；repeat/repeat-x/repeat-y/no-repeat 由 shader 直接处理。
    离屏像素测试覆盖原点、当前变换忽略、独立矩阵平移、重复；文档/LLM 词表/
    ABI 快照同步。

- [x] **IMP-21（P1）渐变非预乘插值：对齐或明确记录偏离**
  - 现状：stop 插值仍按引擎预乘语义（`CANVAS-ROADMAP.md#L88-L89`），与
    Canvas 2D 非预乘规范不一致。
  - 验收：二选一：实现非预乘插值（更新 shader/LUT/测试与性能数据），或
    正式在 CANVAS-CONTRACT/LLM 词表声明预乘是 libliui 的既定语义并解释
    偏离；不得保持“未完成”悬置。
  - 已完成（B-764，提交 `6c8d4d2`，选择声明语义）：CANVAS-CONTRACT/USAGE/ROADMAP 与
    LLM 词表明确预乘 alpha 插值为 libliui 既定语义，解释与 Canvas 2D
    非预乘规范有意偏离；移除“后续对齐项”措辞，不改变着色器/LUT。

- [x] **IMP-22（P1）save/restore 覆盖全局绘制状态**
  - 现状：Canvas 状态栈只覆盖 transform、clip、alpha
    （`CANVAS-ROADMAP.md#L29`、`../src/core/canvas_state.cpp#L20-L55`）；
    无全局 Paint/文字样式/混合状态。
  - 验收：定义状态对象范围并实现 save/restore 一致恢复；老调用不改变默认
    行为；测试、契约与 ABI 同步；若决定保持无全局样式，则明确写入契约并
    移除“缺口”表述。
  - 已完成（B-764，提交 `6c8d4d2`，选择保持无全局样式）：明确 Canvas 没有全局 Paint/
    文字样式/混合状态，save/restore 只覆盖 transform、clip、global alpha；
    每次绘制显式传入样式。契约与 `canvas.h` 注释同步，移除“缺口”含义。

- [x] **IMP-23（P1）既有 draw* 与 Agency 对象身份关联**
  - 现状：契约明示“尚未实现”（`CANVAS-CONTRACT.md#L163`）。
  - 验收：在所有者声明的对象范围内，把既有 draw* 产生的绘制与语义对象关联
    并可观察（不推断私有状态）；示例/测试/契约；World/CanvasAgency 投影
    同步。
  - 已完成（B-764，提交 `6c8d4d2`）：新增公开 Canvas 绘制观察钩子与
    `libliui_canvas_agency_begin_legacy_draw`/`end_legacy_draw`；所有者
    显式包住既有 draw*，Canvas 只计数实际原语；sync 发布
    `<object>:draw` 子节点（`{"draws":N}`），不读取私有状态。离屏测试覆盖
    变换路径下的 `fill_rect` 关联与投影。

- [x] **IMP-24（P1）路径掩码异步化 / 降低每帧新几何成本**
  - 现状：新几何的路径掩码在 draw 前同步生成；64 条新路径约 20ms
    （`CANVAS-ROADMAP.md#L146-L149`、`CANVAS-ROADMAP.md#L38`）。
  - 验收：在真实窗口基准下降低新几何每帧回调/帧时间；优先评估异步/批量/
    临时资源复用；保持像素结果一致与公开语义不变；更新 CANVAS-ROADMAP/
    PERFORMANCE 的数字。
  - 已完成（B-764，提交 `6c8d4d2`；复核 B-641 实现）：真实窗口基准复测 64 条新几何
    frame callback 约 1.25ms（reuse 0.036ms、recreate 0.058ms），GPU
    mask batch 约 2.43ms、主 draw 约 1.84ms；掩码仍是同步批量生成，但
    生产路径已 queue+flush，不再每个掩码一次 submit/wait。数字写入
    PERFORMANCE/CANVAS-ROADMAP。

- [x] **IMP-25（P1）capture_next 读回成本降低**
  - 现状：逐帧 capture/readback 本机约 323ms/帧，不能当成本口径
    （`CANVAS-ROADMAP.md#L146-L149`）。
  - 验收：受控测量并优化（或提供明确的异步/分帧读回路径）；保持“下一帧
    一次性 BGRA8”公开语义；测量结果写入 PERFORMANCE/CANVAS-ROADMAP。
  - 已完成（B-764，提交 `6c8d4d2`，选择异步路径）：新增
    `libliui_core_window_capture_next_async`/C++ `capture_next_async`，
    产生帧不等待读回，在后续拥有者帧递送同一份一次性预乘 BGRA8；
    `capture_next` 语义不变。新增受控 0 路径 capture 基准：sync 回调
    中位约 2.78ms、async 回调中位约 4.85ms（async 多一帧调度），并记录
    请求/帧间隔；数字见 PERFORMANCE。

- [x] **IMP-26（P2）Material v0 差距盘点与补齐计划**
  - 现状：`IMPLEMENTATION-STATUS.md#L344` 明确“完整 Material 仍未完成”；
    `AGENT-ACCEPTANCE.md#L249` 记录验收尚未覆盖 Material Paint/自定义
    顶点/UBO 等。
  - 验收：列出 v0 与完整目标的差距清单（能力、限制、优先级、是否进入
    公共 ABI），并决定下一批实现；至少补一个 Fresh-Agent 级别的公开
    材料/示例验收；不把未定能力提前写进承诺。
  - 已完成（B-765，提交 `f9ceb25`）：盘点与 Batch A/B 已落地，结果见
    [`MATERIAL.md`](../MATERIAL.md)。公开 `examples/canvas-acceptance` 增加
    Material Paint + 额外纹理、自定义顶点 + UBO 镜像与像素断言；
    `material.h` 记录 v0 硬限制；离屏测试补非法 SPIR-V、null 顶点、非线性
    Layer、设备丢失后旧 Material。Batch C（backdrop/颜色空间/几何范围/
    参数粒度）仍待设计决定，不提前承诺。独立外部 Fresh-Agent 重跑未作为
    本项交付，后续按 AGENT-ACCEPTANCE 方法持续执行。后续 C0 边界决定与
    D0 基准见 [`MATERIAL-C-DECISIONS.md`](../MATERIAL-C-DECISIONS.md) 和
    [`PERFORMANCE.md`](../PERFORMANCE.md)（B-766，提交 `ca0856d`）。

## E. P1 — 桌面控制

- [x] **IMP-27（P1）window source 选择 + 焦点/`mapping_id` 校验**
  - 现状：当前默认请求 monitor；window source 选择、焦点校验、`mapping_id`
    关联仍待实现（`DESKTOP.md#L105-L115`、`OPEN-QUESTIONS.md#L13-L21`）。
  - 验收：`source_types` 选定 window 后可捕获该窗口；输入前确认目标窗口/
    stream 映射仍在前台，否则返回错误不静默改用其他目标；文档与测试
    （真实 KWin 或虚拟会话）。
  - 已完成（B-767，提交 `28d40c3`）：解析 portal stream 的 `source_type`/`mapping_id`；
    请求 window 时拒绝 monitor stream；新增
    `libliui_desktop_session_streams_json` 只读查询；`mapping_id` 与 EIS
    绝对设备 region 绑定，输入前检查 EIS ready/mapping 仍存在，缺失则返回
    `INVALID_STATE`，不静默改用其它 stream/设备。测试覆盖 window 成功、
    source_type 不匹配失败和 streams JSON。portal 不暴露被选窗口的 UUID，
    因此不额外声称 KWin active-window 身份校验，只校验 source_type、
    mapping/EIS 映射。本项按这一明确边界完成：window source 只隔离捕获，
    输入仍是 seat 级；不承诺窗口级输入焦点隔离。

- [x] **IMP-28（P1）文本注入走 IME/输入协议，避免剪贴板覆盖**
  - 现状：`input.desktop` 的文本通过 Klipper 剪贴板粘贴，不是 IME
    composition，会覆盖用户剪贴板（`DESKTOP.md#L294`）。
  - 验收：为桌面文本输入定义不破坏用户剪贴板的路径（IME commit 或等价
    机制），或明确限制并警告；测试剪贴板不被改写；更新 DESKTOP/AGENT 文档。
  - 已完成（B-767，提交 `28d40c3`，选择 EIS text 等价路径）：`LIBLIUI_DESKTOP_TEXT_MODE_TEXT`
    通过 EIS text-capable 设备发送 UTF-8 文本事件（等价文本 commit，非完整
    IME composition）；`CLIPBOARD` 旧值保留 ABI 兼容但固定返回
    `UNSUPPORTED` 并删除 Klipper 调用；`mode=0` 对 ASCII 用 keyboard、非
    ASCII 用 text，不支持 text 时返回 `UNSUPPORTED`，不回退剪贴板。Agent
    `input.desktop` schema 改为 `keyboard`/`text`，提示同步；测试验证
    clipboard 模式被拒绝且不触发剪贴板路径。真实 KWin 是否暴露 EIS text
    设备取决于后端，文档不宣称完整 IME 组合状态。

- [ ] **IMP-30（P2）真实 KWin/EIS 验收脚本化**
  - 现状：真实 KWin portal 帧验收、真实 EIS 触摸验收仍待
    （`IMPLEMENTATION-STATUS.md#L749`、`#L754`）。
  - 验收：可重复脚本/虚拟会话覆盖至少真实帧捕获与一次输入注入，失败时
    有诊断输出；文档写明前置条件与执行命令。
  - CI 自动化部分（B-769，提交 `33b1ff7`）：新增 mock portal + libeis
    fixture，覆盖 pointer/button/keyboard/UTF-8 text/touch 注入和 EIS
    ready/mapping 校验；`desktop.portal_eis` 进入 CTest，可无人值守重复运行。
  - 仍未做（后期）：真实 KWin portal 授权后的半自动 smoke（操作员确认
    portal 对话框后自动捕获/注入/收集诊断）；不进入 CI，继续列为待办。

## F. P2 — 可选模块与治理

- [ ] **IMP-31（P2）libliui_image：JPEG/WebP/GIF**
  - 状态：**当前暂缓/不承诺**，保持 PNG-only；只有出现真实消费需求时才按
    格式增加，不提前建设多格式解码（B-771）。
  - 验收：至少 JPEG/WebP 解码（含错误处理、颜色空间、尺寸限制），按需补
    编码；测试、ABI/索引/文档；不引入非必要依赖。

- [x] **IMP-32（P2）media：流式解码 + 播放管线**
  - 现状：整文件解码进内存（`../include/libliui/media/audio_decode.h#L17-L40`）；
    player 仅是状态机、无音频输出接线（`MODULES.md#L43`）。
  - 验收：提供流式/分块解码与一个把 decode/output/player 接起来的参考管线
    或示例（含 seek/stop 资源生命周期）；性能/内存测试；文档说明各模块
    职责。
  - 已完成（B-772，提交 `9f1f026`）：`audio_decode` 增加 `libliui_media_audio_decode_stream_*`
    （open/read/seek/destroy，调用方 buffer、分块解码、EOF/seek 语义）与
    C++26 `AudioStream`；`examples/media-pipeline` 用流式解码、PipeWire
    output 和 player 组成参考管线，含 seek/stop/finish 生命周期；
    `media.audio_decode` 覆盖流式 API，`media.audio_stream_bench` 覆盖
    480000 帧/4096 帧块；职责与限制见 `MEDIA-PIPELINE.md`。

- [x] **IMP-33（P2）文件选择器后台扫描**
  - 现状：同步扫描目录（`IMPLEMENTATION-STATUS.md#L906-L909`），大目录
    阻塞 UI；不接 XDG portal/flatpak 是既定决策。
  - 验收：扫描异步化，UI 可持续绘制/取消，错误可见；保持键盘/IME 与选择
    语义；测试大目录；portal 适配另行决策。
  - 已完成（B-773，提交 `d7c0831`）：单个后台 worker 串行处理目录/目录树扫描，新的目录
    请求通过 generation 取消旧扫描；`libliui_ui_file_picker_poll` 交付
    changed/scanning，`draw`/事件入口也应用已完成结果；扫描中显示
    `Scanning...`，错误继续走现有错误区域；`ui.file_picker` 增加 2000 文件
    大目录、异步等待、过滤/目录切换和选择回归。

- [x] **IMP-34（P2）静态 target 补齐**
  - 现状：静态 target 只覆盖部分模块/UI 控件
    （`STATIC-LINKING.md#L391-L411`）。
  - 验收：盘清缺失的公开控件与可选模块，补建 `*_static` 并在 CI 安装
    smoke 中验证；更新 STATIC-LINKING。
  - 已完成（B-777，提交 `ba0d13a`）：补齐 `libliui_agency`、`libliui_agency_atspi`、
    `libliui_agency_host`、`libliui_ui_agency`、`libliui_canvas_agency`、
    `libliui_unix`、`libliui_desktop`、`libliui_tray` 的静态 target、安装
    导出与静态 pkg-config；新增 `jing-static` 预设及外部 consumer
    `smoke_agency_static`/`smoke_unix_static`/`smoke_desktop_static`/
    `smoke_tray_static`。`jing-static` 安装 smoke 10/10、`static` 安装 smoke
    6/6 通过；静态 UI 的 Theme ODR 冲突用内部 `abi_tag` 修复。

- [x] **IMP-35（P1）CI 无头 Wayland/GPU 集成测试子集**
  - 现状：GitHub 容器无 GPU/Wayland，KWin/Wayland、颜色、AT-SPI、触控、
    拖放等测试不纳入 CI（`CI.md#L44-L46`）。
  - 验收：至少让窗口/Canvas/图形路径的一小批集成测试在无头 Wayland +
    软件 Vulkan（例如 Weston headless + lavapipe）中运行；接不上就记录
    阻塞原因与替代验证；CI 摘要区分 SKIP。
  - 已完成（B-774，提交 `cba4094`）：新增 `scripts/ci_headless_wayland.sh`，
    GitHub 容器安装 `weston` + `vulkan-swrast`，用 Weston headless +
    lavapipe 运行 `core.input_wayland`、`core.canvas_wayland`、
    `ui.button_wayland`；脚本遇到 `SKIP` 或非 3/3 通过即失败。项目 CI
    容器实测 3/3 通过，GPU 为 `llvmpipe`，无需 `/dev/dri`。真实
    KWin/Portal、颜色、AT-SPI、触控、拖放仍不在该子集内。

- [x] **IMP-36（P2）全预设 CI 覆盖**
  - 现状：`calendar`/`calendar-static` 不在默认 CI（`CI.md` 要求外部
    tyme）；media-asan 等矩阵是否持续运行需确认。
  - 验收：决定是否把 tyme 包/路径纳入 CI 并实际跑 calendar 预设；若不做，
    更新文档口径，避免“全预设回归”表述与事实不符。
  - 已验证（B-775，提交 `cba4094`）：决定不把外部 `tyme` 包/`CMAKE_PREFIX_PATH` 纳入默认
    CI；`calendar`/`calendar-static` 继续通过
    `CMAKE_PREFIX_PATH=/path/to/tyme-install` + `LIBLIUI_CI_PRESETS` 手动追加。
    `media-asan` 已在 GitHub workflow 的 sanitizer 步骤运行；默认矩阵实际为
    `scripts/ci.sh` 列出的 presets，不包含 calendar。README/ABI-POLICY/
    MAINTENANCE/STATUS/TESTING 的“全预设回归”措辞已改为“CI 默认预设矩阵”
    并注明 calendar 例外。

- [x] **IMP-37（P2）巽为风：排版属性、grid 跨格、限制清单同步**
  - 现状：catalog 只声明 2 条 limitation
    （`../include/libliui/xun.hpp#L1175-L1178`）；Style 没有
    line-height/letter-spacing/italic/weight，grid 无行列跨格，交互状态由
    宿主显式驱动。
  - 验收：按 IMP-07..10 的公开文本能力接入 xun（或明确不接入）；实现
    grid column/row span（如决定需要）；把实际未覆盖能力同步进 catalog
    limitations 与 XUN 文档，避免“只有 2 条限制”的误导。
  - 已按“明确不接入并写清边界”完成（B-778，提交 `9f3b5b0`）：不扩展文本样式
    覆盖、grid 跨格、flex wrap/min-max、RTL/绝对定位、复杂 paint、交互状态机
    等；`catalog().limitations` 从 2 条扩为 10 条，XUN 文档逐项写明原因与
    替代路径（`Kind::ui`/custom leaf/Canvas/宿主 state/World 投影）。
    `core.xun` 与 `core.xun_json` 通过。

## G. 后置 / 待决策（P2）

- [x] **IMP-39（P2）托盘彻底隐藏** — 当前 xdg-shell 最小化可能仍在任务栏
  （`OPEN-QUESTIONS.md#L17-L19`）；评估合成器特定路径或接受现状。
  - 结论（B-779，提交 `4fcc1d2`）：接受现状；当前只声明/验证 **KWin（KDE
    Plasma 6）**，其他 Wayland 合成器尚未评估；继续使用 xdg-shell
    minimize + activation，不实现 KWin 私有脚本、窗口重建或其他合成器
    路径，任务栏条目是否移除由 KWin/桌面设置决定。
- [x] **IMP-40（P2）AT-SPI 能力增强** — 单节点单动作、无 `text_rects` 时无
  字符矩形（`AGENCY-AT-MAPPING.md#L64-L67`）；评估多动作映射与 Text 几何。
  - 已完成（B-780，提交 `4fcc1d2`）：World 显式 `actions` 按顺序投影为 AT-SPI
    Action 多动作并由 `DoAction` 索引路由回 World；`libliui_ui_a11y` 增加
    显式 action 请求回调（旧角色推导单动作路径保留）。World 节点可携带
    `text.rects`/C descriptor `text_rects`，适配器传给 Text 字符几何；
    `agency.atspi` 端到端测试覆盖多动作和第 1 字符矩形。
- [ ] **IMP-41（P2）Path 布尔运算/变形** — 当前未提供
  （`CANVAS-ROADMAP.md#L30`）；按真实需求决定优先级。
  - 评估结论（B-781，当前不实现）：Canvas 已经通过
    `translate/scale/rotate/set_transform` 对 Path 的绘制、描边和
    `push_clip_path` 生效；Path 本身支持直线/二次/三次 Bézier、arcTo、
    常用形状、nonzero/even-odd、精确 bounds/contains 和 Text outline Path。
    当前没有景、奇门、Canvas acceptance 或公开示例的真实消费者需要
    union/intersect/difference/xor，也没有路径 morph/非仿射变形需求。
    完整曲线布尔运算需要处理 Bézier 求交、填充规则、自交、数值稳定性和
    缓存键，成本高且会扩大公共 ABI；因此不新增 API，待出现具体需求再单独立项。
- [ ] **IMP-42（P2）World 多 Session 写事务/乐观并发** — 多 Session 共享
  World 单线程串行、后写覆盖前写；评估是否需要 `expected seq`/事务语义
  （需要改协议或命令约定）。
  - 评估结论（B-782，当前不实现）：这不是当前缺失，而是 v0 的单一所有者
    串行模型。同一 server 的 poll/连接处理按顺序完整执行，`libliui_agency_host`
    的 tick 也在所有者线程推进 World/AT-SPI；每个快照、事件和动作结果带
    单调 `seq`，客户端可据此判断顺序和快照是否过期。单用户交互下后写覆盖
    前写是可理解的语义；失败动作不回滚已发生副作用，需要原子性的应用应提供
    显式原子命令，而不是假装每个 action 可回滚。多个 server、外部并发写入
    或需要冲突拒绝/回滚的长事务才需要新协议；当前没有该消费者，因此不引入
    `expected_seq`/事务层。若未来需要，最小增量是给 act/command 增加可选
    `expected_seq`，再考虑 copy-on-write/rollback。

## 2026-12-23 后续修复

- [x] **IMP-44（P0）Notepad AT-SPI / Agent 多动作验收**
  - 实测四项 Notepad 测试在 Release 全套、Release 串行复跑和 Debug 构建中
    均可重复失败。AT-SPI 树显示 Help 的 `do_action(0)` 后没有菜单，而 LAP
    对同一 World 节点显式执行 `click` 能正常生成菜单和 About 节点。
  - 根因不是菜单或 World 动作路由失效，而是多动作支持后 UI 投影声明
    `focus, click`，旧测试仍把索引 0 当作 click，实际只触发了 focus。
  - 已完成（B-783）：四个测试脚本新增 `do_named_action`，通过
    `get_n_actions`/`get_action_name` 查找 click/toggle 的真实索引，动作缺失
    时打印实际列表；World 公共动作顺序和 AT-SPI 显式索引路由均不改变。
    `AGENCY-AT-MAPPING.md` 明确客户端不得假定索引 0 是 click。
  - 验证：Release 与 Debug 的四项 Notepad 测试分别 4/4 通过；完整
    `verify-jing-release` 中四项也通过，166/167 通过，仅剩既有外部环境项
    `core.primary_selection`；排除该项的完整 Release 基线 166/166 通过，
    退出码 0。

- [x] **IMP-12（P1）Markdown P1 扩展全部完成**
  - B-784：Document 新增 draw-only `INLINE_CODE`，Markdown inline code 使用
    主题色圆角背景，不改变 shaping、测量、命中或选区；代码块保持 MONO。
  - B-785：Markdown GFM 表格改为 DocumentTable 结构化块，支持视口自适应
    列宽、单元格换行、表头、对齐、行内样式、链接命中、Builder 深拷贝和
    正常/离屏一致测量；旧等宽文本表格路径删除。
  - B-786：新增默认关闭的 FOOTNOTES/ADMONITIONS/IMAGES；脚注引用/定义和
    admonition 有公共文本/QUOTE 表达。Document IMAGE 通过显式 resolver 提供
    固有尺寸与借用核心 Image，支持真实 Image Paint、图片链接和 alt/link
    回退，不执行隐式文件或网络 I/O。
  - 验证：`jing.markdown`、Document/DocumentTable、ABI 头/符号通过；新增
    `ui.document_image` 使用真实 offscreen Vulkan Image Paint 读回红色像素，
    并验证离屏测量、图片链接和加载失败回退。完整 Release 结果记录于
    `IMPLEMENTATION-STATUS.md`。

- [x] **IMP-16（P2）远端 fs_watch / process_* 边界**
  - 已完成（B-787）：RemoteFileProvider 的 fs_watch 使用持久化目录/文件状态
    快照轮询，支持递归、create/modify/delete、超时和显式 overflow，返回
    `polling=true`；不冒充 inotify。
  - unixd 新增 `process.list`/`process.inspect`/`process.tree`，Agent 与 unixd
    共享内部 `/proc` 解析器，RemoteFileProvider 通过 `request_json` 调用；
    本地与远端进程字段一致，服务不可用时 fail-closed。
  - 验证：`jing.remote_fs_edit` 实际覆盖远端原子编辑、watch create/modify/
    delete/close、进程列表/指定 PID 详情/进程树和不存在 PID；
    `jing.agent`、`unixd.protocol`、`unixd.multiclient` 同时通过。

- [x] **IMP-46（P2）远端 unixd journal 查询与跨主机归因**
  - 已完成（B-788）：unixd 新增 `journal.query`，复用现有 sd-journal 查询器，
    返回 host_id/hostname/boot_id；Agent 的远端 `journal_query` 和
    `operation_context` 通过 RemoteFileProvider 查询执行主机，不再把本机日志
    当作远端回退。
  - `operation_context` 使用 exec_boot_id 与操作时间窗；查询失败显式
    `available=false`。真实 `jing.remote_fs_edit` 覆盖直接 journal 查询和
    `operation_search`→`operation_context` 的远端归因，`jing.remote_attribution`
    与本地 Agent/unixd 回归通过。

- [x] **IMP-47（P3）SQLite CMake imported target 清理**
  - 已完成（B-789）：所有 `SQLite::SQLite3` 改为 `SQLite3::SQLite3`，独立
    `jing.memory` 目标补公共 include；`bench-local` 实测发现 session_store 的
    ZLIB/ZSTD 链接缺口，已补齐真实依赖，而不是忽略链接失败。
  - 验证：完整 Release 167/168 通过，仍只有既有外部主选区环境项；
    `libliui_local_opt_bench` 链接成功，`scripts/install_smoke.sh jing-release`
    的安装与外部 consumer 测试通过。

- [x] **景原生图片输入闭环（B-790）**
  - Agent 新增 `run_turn_with_media`，历史只保存 artifact 元数据；发送请求副本时
    读取图片并经 provider adapter 编码，进程内缓存避免重复读取，实际请求字节
    参与上下文用量校准。未启用能力或读取失败时不调用模型，纯文本不变。
  - RPC prompt 支持 `image_path`/`image_artifact_id`，PNG/JPEG/WebP、单图
    16 MiB，用户 Entry 关联 artifact；`JING_MODEL_IMAGE=1` 显式启用当前
    `image_url` adapter。artifact 读取补齐 `total_bytes`/`media_type`/`eof`。
  - `jing.agent` 覆盖图片编码、历史无 base64、纯文本和错误路径；新增
    `jing.image_input` 通过真实 RPC 验证 PNG 上传、artifact 复用及源图 base64
    一致。真实第三方视觉模型未在本轮调用，视频/音频/DMA-BUF 不在范围内。

### 未来方向（当前不承诺，不与近期待办混排）

- **原生多模态（视觉/视频/音频接入）**：当前不做、不承诺；产品范围与
  验证方式留到未来原生多模态实现时一起决定；
- **IMP-29（DMA-BUF 捕获/传输）**：与原生多模态同批评估，当前不做、
  不承诺；代码/能力报告继续明确未实现，不把 CPU 读回冒充 DMA-BUF；
- **IMP-38（桌面音频捕获源）**：与原生多模态同批评估，当前不做、
  不承诺；能力报告继续保持音频 false；
- MCP 客户端 — 以后再做；
- MCP server / 跨平台 / X11 / 旧 GUI 框架 — 已明确不做；
- 景默认加密、法律告知/数据主体请求/删除工具 — 作者已定边界（B-445），
  不重新列为待办；
- 运行期授权 UI 推广到全部参考应用 — 需另行决定（当前最小入口在
  Notepad/景）。
