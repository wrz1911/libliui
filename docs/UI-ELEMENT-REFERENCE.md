# 快速创建 UI 元素的外部参考：HeroUI v3

> 状态：调研参考（2026-12-17）。用户所说的“hero3”指 HeroUI v3；这里的结论
> 只用于参考它**如何用少量概念快速组合 UI 元素**，不移植代码、组件树、
> CSS/Tailwind 方案或 React 运行时。HeroUI 是 Web/React 组件库，libliui 是
> 原生 Vulkan 即时模式框架，两者架构不同。

## 1. 目的

现有 `libliui_ui` 控件、Notepad、奇门和控件预览是第一批真实应用，会原地
改造成 World/Canvas/Agency 语义。这个调研回答两个问题：

1. 一个组件库怎样让“随手创建一个按钮/输入框/卡片”足够简单？
2. 这些经验中哪些适合 libliui，哪些会破坏我们“法由框架、形由应用”的架构？

## 2. HeroUI v3 的公开设计做法

- **组合优于配置（compound components）**：v3 把 v2 的黑盒组件拆成真实
  子部件，例如 `Card.Header`、`Card.Body`、`Card.Footer`；每个子部件都可以
  单独设置样式、移动、替换或移除，而不是靠不断增加顶层配置项。
- **渐进式披露**：同一个组件既支持一行式简单用法，也支持带图标、加载态和
  完整参数的结构化用法。简单场景不被复杂配置拖累，复杂场景也不必换一套
  组件。
- **样式与实现分离 / 可 headless**：样式是独立的 CSS 包，行为由组件实现负责；
  不引入样式包时仍保留功能和可访问性。主题通过语义 token 切换，而不是重新
  生成每个组件的样式。
- **语义意图优先**：变体使用 `primary`、`secondary`、`tertiary`、`danger`、
  `ghost`、`outline` 这类意图名，而不是 `solid`、`flat`、`bordered` 这类
  视觉描述；语义 token 负责跨主题一致性。
- **可访问性内置**：键盘导航、焦点管理、屏幕阅读器语义在组件行为层提供，
  不要求每个应用重复实现。
- **面向 Agent 的文档**：提供 `llms.txt`、MCP server、Agent Skills、
  `AGENTS.md`/`DESIGN.md` 等机器可读或 Agent 友好的文档入口。
- **默认性能**：动画尽量交给原生 CSS 过渡，而不是把每个动画都变成运行时
  逻辑。

## 3. 对 libliui 的对应关系

| HeroUI v3 经验 | libliui 应借鉴的部分 | 不应照搬的部分 |
|---|---|---|
| 一行式简单用法 + 复杂时展开子部件 | 现有 `libliui_ui` 控件增加“快速元素”便捷入口，同时保留描述符/绘制原语作为逃逸口 | React context / 组件树 / JSX |
| 子部件可替换、可移动 | `libliui_ui` 的快速元素可提供可组合的 header/body/footer 等 part，但样式最终交给 Canvas | 把每个 UI 元素变成隐藏状态机或控件对象树 |
| 行为和样式分离，可 headless | 继续强化现有 `libliui_ui` 的 draw-only 边界；World/Agency 管语义、焦点、文本和 a11y，Canvas 管像 | CSS、BEM、Tailwind、样式包 |
| 语义变体与 token | 沿用现有 Paper/Obsidian 主题与语义 token；快速入口只提供意图参数 | 大面积颜色 palette 或动态 JS 主题对象 |
| 可访问性内置 | 现有 a11y bridge 继续作为投影运输层；语义来源最终是 Agency World | 依赖浏览器 ARIA/React Aria |
| Agent 友好文档 | 公开契约之外，后续可追加 machine-readable 控件清单/DESIGN 文档 | MCP server、Agent Skills 不是当前必须项 |
| 渐进式使用 | 常见元素要“一行能画”，但简单路径不能剥夺用户对 Canvas/Layer/Material 的控制 | 用便利层锁死底层对象 |

## 4. 第一版快速入口（已落地）

本轮先只改现有 C++ 封装，不新增 C ABI、不建立组件实例或状态树：

- `draw_button(canvas, rect, label, kind = primary, state = none)`
- `draw_label(canvas, rect, text, role = label, color = text, align = left)`
- `draw_card(canvas, rect, title, message = {}, footer = {})`
- `draw_toggle(canvas, rect, on, state = none)`
- `draw_checkbox(canvas, rect, label, checked = false, state = none)`
- `draw_badge(canvas, rect, label, tone = neutral)`
- `draw_avatar(canvas, rect, label, tone = neutral)`
- `draw_chip(canvas, rect, label, selected = false, state = none)`
- `draw_link(canvas, rect, label, role = body, color = accent, state = none)`
- `draw_progress(canvas, rect, value, state = none)`

这些重载只是既有 `*Desc` 描述符 + `draw_*` API 的便捷形式；需要图标、自定义高度、
组合 parts 时继续传完整描述符。底层仍调用原来的 `libliui_ui_*` 绘制、主题和
无障碍边界。真实窗口测试覆盖快速入口调用。

### 语义变体

本轮把内部已有的按钮语义补到公开层：

- `ButtonKind::tonal`：`libliui_ui_button_kind` 的 `TONAL`，强调色着色背景，
  用于列表内重复的主要动作；
- `ButtonKind::danger`：`libliui_ui_button_kind` 的 `DANGER`，用于不可撤销动作。

`Primary` / `Secondary` / `Ghost` 保留；`SplitButton` / `MenuButton` 使用同一
kind 校验并同步绘制。

## 5. 建议的落点（后续实现方向）

1. **快速元素层**：在现有 `libliui_ui` 上提供简洁的“一行创建”绘制入口；复杂
   用法通过显式的 part/descriptor 展开，底层仍是 Canvas/World 对象。
2. **语义与外观分离**：快速元素只描述 `primary/secondary/tertiary/danger`
   等意图与内容，不把颜色/圆角/阴影作为语义真源；主题和 Canvas 状态负责像。
3. **真实应用驱动**：先用 Notepad、奇门、控件预览验证快速元素层能否明显
   降低创建门槛，再把通用能力收进 `libliui_ui`；不写 Notepad 专用 API。
4. **Agent 可读文档**：在公开 C/C++ 契约之外，后续可为 UI 元素补一份
   `DESIGN.md` 风格的场景/用法图谱，避免 Agent 只靠枚举组件名猜用法。
5. **不引入第二套状态**：快速元素的交互、焦点、文本、无障碍状态仍走现有
   World/Agency/Canvas 语义；不新建组件私有的平行状态树。

## 6. 来源

- [Introducing HeroUI v3](https://heroui.com/en/docs/react/releases/v3-0-0)：
  compound components、渐进式披露、样式/实现分离、headless、可访问性和
  Agent 工具。
- [Introducing HeroUI v3（GitHub 原文）](https://github.com/heroui-inc/heroui/blob/c3373a1557c469dc823d78e56d53f0abaad89135/apps/docs/content/docs/en/react/releases/v3-0-0.mdx#L1)：
  原始发布说明与示例。
- [HeroUI Design Principles](https://heroui.com/en/docs/react/getting-started/design-principles)：
  语义意图优先、主/次/第三级/危险等语义变体、token 与设计原则。
- [HeroUI Composition](https://heroui.com/en/docs/react/getting-started/composition)：
  组合与子部件模式。
