# Markdown 基础能力范围调研（2026-12-22）

目标：评估 `ui::markdown` 作为可复用 Markdown 基础组件下一轮应该做到什么
范围。这里讨论的是 **Markdown → DocumentBuilder/DocumentDesc 的解析与渲染**
（IMP-12），不是输入框的 Markdown 编辑快捷键（后者见文末“编辑辅助”）。

## 1. 现状

当前 [markdown.hpp](../../include/libliui/ui/markdown.hpp) 是约 700 行的
行级/递归解析器，支持：

- ATX 标题、` ``` ` / `~~~` 围栏代码块、引用块、嵌套两空格缩进的无序/
  有序列表、分隔线、简单 GFM 表格；
- 行内 `**粗体**`、`*斜体*`/`_斜体_`（B-757 补）、`` `代码` ``、
  `[label]` 后跟 `(url)`；
- `code_copy_link` 回调与 `code_blocks()` 辅助。

主要缺口：

- 块级：Setext 标题、缩进代码块、真正的块引用嵌套/惰性续行、完整的列表
  续行与松/紧列表、HTML 块/行内 HTML；表格是“等宽文本行”而不是单元格
  对齐，也没有单元格行内样式；
- 行内：反斜杠转义、HTML 实体/数字字符引用、可变反引号长度的代码 span、
  CommonMark 强调分隔符规则（嵌套 `***`、词内 `_` 等）、引用式/折叠式/
  快捷链接和链接标题、图片、自动链接、删除线、硬/软换行；
- 安全/规模：没有 HTML 禁用策略、没有针对恶意输入/深层嵌套的明确边界；
- 测试覆盖偏“应用需要的最小示例”，不是 CommonMark/GFM 合规测试。

现有 `ui::DocumentRun` 已能表达粗体/斜体/下划线/等宽/链接/角色/颜色；
但还不能表达删除线、图片、任务列表交互、逐单元格表格语义等。

## 2. 标准与同行经验

- [CommonMark 0.31.2](https://spec.commonmark.org/0.31.2/) 定义了完整的
  块级/行内语法，包括转义、实体、代码 span、强调分隔符、链接/引用定义、
  图片、自动链接、硬/软换行和原始 HTML。CommonMark 官方 test suite 覆盖
  这些规则，实现时应以它作为兼容性目标。
- [GitHub Flavored Markdown 0.29-gfm](https://github.github.com/gfm/)
  在 CommonMark 基础上增加表格、任务列表、删除线、自动链接扩展和
  disallowed raw HTML 规则；这些是日常 README/issue/聊天消息里最常见的
  附加语法。
- [md4c](https://github.com/mity/md4c) 是 MIT、无第三方依赖的单文件 C
  解析器；README 声明通过 CommonMark 0.31.2 合规测试，支持 GFM 表格/
  任务列表/删除线/自动链接，且采用恶意输入优化设计、持续 fuzz。它被
  Qt、Blender、LibreOffice、ONLYOFFICE 等使用。系统已安装 0.6.0，但
  本项目若要长期复用，建议像 `third_party/nanosvg` 一样固定版本 vendor，
  而不是依赖系统版本。
- md4c 的回调 API 直接给 block/span/text 事件，不需要构造 DOM；这正好
  映射到现有 `DocumentBuilder`。它不是 HTML renderer，只负责解析；实体
  解码由渲染器负责（md4c 的 README 明确说明）。

## 3. 建议范围

### P0：下一轮真正要补的“日常 Markdown”

采用 md4c 作为解析内核，目标方言是 **CommonMark 0.31.2 + GFM 核心扩展**：

- 块级：ATX/Setext 标题、段落与硬/软换行、缩进与围栏代码块、引用块
  （含嵌套/惰性续行）、完整列表（无序/有序、嵌套、混合、续行、紧/松）、
  任务列表、分隔线、GFM 表格（含对齐、转义 `|`、单元格内行内样式）。
- 行内：转义、实体、代码 span（可变反引号、首尾空格规则）、粗体/斜体/
  粗斜体/删除线、内联/引用式/折叠式/快捷链接与链接标题、图片、
  `<https://…>`/`<mailto:…>` 与 GFM 裸 URL/邮箱/WWW 自动链接、硬换行、
  软换行。
- 安全策略：**不渲染原始 HTML**（解析时禁用 `NOHTMLBLOCKS/NOHTMLSPANS`，
  HTML 按字面文本处理）；不联网抓取图片；链接交给宿主决定是否打开。
- 图片：先支持解析并渲染为 **alt 文本 + 链接**（无图片资产加载），避免
  在纯文本 Document 模型里硬塞网络图片；真正的 inline image 渲染作为
  后续独立 UI 能力。
- 表格：先映射为现有等宽块并保留表头/对齐/单元格内行内 run；专门的可
  交互表格布局（列宽拖拽、选择单元格）另行决策。
- 任务列表：渲染为只读的 `☐`/`☑` 前缀；不伪造交互 checkbox。
- 保留 `code_copy_link`/`code_blocks()` 行为；新增方言开关（至少 GFM
  扩展与严格 CommonMark 可切换，默认 GFM）。

### P1：有明确用途、可在 P0 后追加

- 行内代码的视觉底色/圆角（需要 DocumentRun 新 flag 和 UI document
  渲染支持；P0 先用 mono 样式）；
- 脚注、admonition 等 md4c 的 GFM 兼容扩展（不是 GFM 0.29 核心，建议
  显式开关，默认关闭）；
- 逐单元格的表格块模型/列宽对齐；
- 图片真实渲染（需要 Document 图片块、纹理加载与资源生命周期）；
- `*`/`_` 编辑快捷键、列表续行、围栏自动缩进等 **Markdown 输入辅助**
  （见下节）。

### 不做 / 主动排除

- 原始 HTML 渲染、`<script>`/`<style>`、任意 URL 自动加载、图片代理；
  安全边界优先。
- 为“做全”引入 DOM/JavaScript/HTML 输出；本组件只产出 DocumentBuilder。
- 数学公式、wiki link、spoiler、上下标、deflist、自定义扩展等；
  可作为以后的方言开关，不是基础 Markdown。
- 源级“富文本范围”（若指源字节区间/编辑映射）：md4c 的回调不提供完整
  块级源位置，当前 Document 模型也不保存源位置；需要单独的编辑器模型和
  自己的位置跟踪，不与本次渲染合规混做。若“富文本范围”指嵌套样式 run，
  则 md4c 事件 + DocumentRun 已覆盖。

## 4. 接入方式建议

推荐 **vendor md4c 0.6.x**（固定 commit/tag），登记 `NOTICE.md`/`PROVENANCE.md`/
许可证（MIT），编译进 `libliui_ui` 的一个解析桥：

1. 在 `third_party/md4c` 放 `md4c.c`/`md4c.h`（实体解码可用其
   `entity` 辅助或等价的 MIT 兼容实现）；
2. 在 `src/ui/public/markdown.cpp` 实现 md4c 回调 → `DocumentBuilder`
   （或新的 C ABI 回调桥），保留公开 `ui::markdown::render`/`Options`/
   `code_blocks` 的源码兼容；
3. md4c 调用时显式配置 flag：`TABLES | STRIKETHROUGH | TASKLISTS |
   PERMISSIVE* AUTOLINKS` 与 `NOHTML`；不要直接使用包含脚注/admonition
   的 `MD_DIALECT_GITHUB` 默认组合，除非产品明确选择；
4. 若要保持现有 header-only `markdown.hpp`，可让 header 只调用导出的 C++/
   C 桥；若接受一个公开链接依赖，也可直接调用系统 libmd4c。本项目已有的
   `libliui_ui` C ABI/快照流程更适合“vendor + 编译桥”，避免用户同时
   安装 md4c 头文件。

不建议继续扩展现有自研递归解析器来追 CommonMark：强调分隔符、链接定义、
引用、列表紧松和 HTML 边界的组合规则正是 md4c 这类成熟实现的价值所在；
自研要达到 652 个规范示例全部一致会耗时且引入大量兼容性边缘 bug。

## 5. Document 模型需要补的字段

- `LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH`（直接引用
  `LIBLIUI_TEXT_STYLE_STRIKETHROUGH`），`DocumentRun::strikethrough`；
- 可选 `LIBLIUI_UI_DOCUMENT_RUN_CODE`（给 inline code 一个可绘制底色/
  内边距的语义；P0 仍可先用 mono）；
- 表格对齐/单元格边界如果需要专门渲染，应在 DocumentBlock 层新增语义，
  而不是把对齐信息编码进字符串；
- 任务列表前缀/checkbox 的语义（只读）与无障碍文本；
- 图片：P0 以 alt/link run 表达；若以后做真图，增加 block/run 图片语义和
  资源所有权，不在本轮混入。

## 6. Jing 展示策略建议

当前景只对助手最终消息做 Markdown，用户消息、推理和 shell 输出纯文本。
建议下一轮明确为：

- 助手最终消息与模型生成的推理/过程：Markdown（同一安全方言）；
- 用户消息：建议同样 Markdown（用户可以用代码块/列表表达内容；保留原文
  供复制），但这是一个产品决定；若希望用户输入严格按字面显示，则保持
  纯文本并写入 `JING.md`；
- shell/tool 输出：保持等宽纯文本，不解析 Markdown（避免命令输出被误当
  标题/强调）。

## 7. 测试与验收建议

- 用 md4c 的 CommonMark 0.31.2 合规能力做底层保证，再为
  `DocumentBuilder` 桥写“事件映射”测试：每类 block/span/text（标题、
  嵌套强调、链接引用、图片、表格单元格、任务列表、实体、转义、硬断行）
  断言 block/run 结构；保留 `jing.markdown` 现有断言。
- 引入官方 CommonMark test suite 前先做许可证登记与快照许可证审查；
  至少覆盖所有常见类别和回归样例，避免只测“应用需要的最小示例”。
- 加攻击性输入测试：超长文档、深层嵌套、未闭合围栏/HTML、恶意链接、
  空/无效 UTF-8（md4c 按 GIGO 输出原文，UI 不应崩）；保证不联网、不读
  文件、不执行 HTML。
- 性能/内存：流式构建 Document 时不要做平方级字符串拼接；大消息可设置
  最大块/run 数量或由宿主限制输入长度。
- ABI/索引：若新增 C ABI 桥或 DocumentRun flag，更新头快照、符号基线、
  LLM API 索引与文档。

## 8. 编辑辅助（与本次渲染范围的边界）

如果“Markdown 的基本编辑功能”指的是**在 TextEdit 里输入 Markdown 时**
的辅助，而不是渲染，建议单列为独立条目。候选能力包括：Ctrl+B/I 包裹选区、
`**`/`*`/`` ` `` 成对插入、列表/引用继续与退格取消、围栏代码块自动缩进、
链接插入、粘贴多行保持缩进、与 undo 合并。它属于 TextEdit 的通用可复用
编辑层，不应和 markdown 解析器混在一个改动里。

## 9. 来源

- [CommonMark Spec 0.31.2](https://spec.commonmark.org/0.31.2/)
- [GitHub Flavored Markdown Spec](https://github.github.com/gfm/)
- [md4c README](https://github.com/mity/md4c/blob/master/README.md)
- [md4c parser header](https://github.com/mity/md4c/blob/master/md4c.h)

## 10. B-758 实施结果（2026-12-22）

- 已 vendor md4c `v0.6.0` 到 `third_party/md4c`（`md4c.c/h`、`entity.c/h`、
  MIT LICENSE），编译进 `libliui_ui` 且符号不导出；`NOTICE.md`/
  `PROVENANCE.md`/`licenses/md4c-MIT.txt` 已登记。
- 公开 C ABI：`libliui_ui_markdown_render` 与
  `libliui_ui_markdown_code_blocks`（`include/libliui/ui/markdown.h`）；
  `ui::markdown::render`/`code_blocks` 源码兼容，`Options` 追加 `flags`
  （默认 GFM 核心，`LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY` 关闭表格/任务/
  删除线/自动链接扩展）；`code_copy_link` 继续按 fenced code ordinal 工作。
- 已落地的 P0：Setext/ATX 标题、段落与软/硬换行、缩进/围栏代码、引用
  （嵌套/惰性续行）、无序/有序/嵌套/任务列表、分隔线、GFM 表格（对齐/
  转义竖线/单元格内行内 run）、转义、实体、代码 span、规范粗体/斜体/
  粗斜体、删除线、内联/引用式/折叠式/快捷链接与标题、图片 alt+link、
  `<...>` 与 GFM 裸 URL/邮箱/WWW 自动链接。原始 HTML 禁用并按字面文本，
  不加载图片/网络/文件资源。
- `DocumentRun` 增加 `LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH`/C++
  `strikethrough`；任务列表只读 `☐`/`☑`；表格先沿用等宽块，表头/行内
  run 保留；图片暂不进入图片块/纹理管道。
- 编辑辅助：公开 header-only `include/libliui/ui/markdown_edit.hpp` 只做
  常见子集（Ctrl+B/I 包裹/解除选区、光标空标记、Enter 续行无序/有序/
  任务列表与引用、空项退出）；景会话输入框接入 Ctrl+B/I 与 Shift+Enter
  续行。不是完整 Markdown 编辑器，未做代码围栏自动缩进等。
- 测试：`jing.markdown` 新增 Setext/缩进代码、转义/实体、引用式链接、
  图片、自动链接、任务列表、删除线、表格对齐、HTML 字面断言；
  `ui.text_edit` 新增 Markdown 编辑辅助断言；全量 `verify-jing-release`
  通过。
- 仍留在 P1：inline code 底色/圆角、脚注/admonition、专门表格布局、真实
  图片渲染；原始 HTML/网络图片代理/数学/wiki 等仍明确不做。
