# 主题

> 状态：设计草案。

## 1. 仅两套内置主题

`libliui_ui` 启动时只提供两套内置主题：

- **Light**
- **Dark**

两套主题各自提供完全一致的语义 token 集合。它们不是两套不同布局或两套控件
实现，只改变颜色、边框、阴影、透明度和必要的视觉常量。

Lyren 现有配色中较完善的亮色和暗色可以作为初始取值来源（例如 Paper / Ivory
一类亮色，Obsidian / Mocha 一类暗色），但核心只选取并固定一套 Light 和一套
Dark；六套色板、TOML 主题文件、封面取色和歌词/舞台专用颜色不进入核心。

## 2. Auto 不是第三套主题

- “跟随系统明暗模式”只是运行时在 Light 与 Dark 之间选择；
- 初始实现可以由应用显式选择 Light/Dark；
- 后续 Linux 可以通过 XDG Desktop Portal 的 appearance 设置读取系统偏好，
  只是切换这两套主题；
- 不新增“系统主题”作为第三套配色。

## 3. 语义 token

主题不是给控件命名颜色，而是给语义命名 token。初始草案包括：

| 类别 | token 示例 |
|---|---|
| 背景 | `window_background`、`surface`、`surface_raised`、`overlay` |
| 边框/分隔 | `border`、`border_strong`、`focus_ring` |
| 文本 | `text`、`text_muted`、`text_disabled`、`text_on_accent` |
| 强调 | `accent`、`accent_hover`、`accent_pressed`、`selection` |
| 状态 | `danger`、`success`、`warning` |
| 控件 | `control_fill`、`control_hover`、`control_pressed`、`control_disabled` |
| 浮层 | `scrim`、`shadow` |

具体 token 名、初始颜色值和灰阶/透明度在实现前冻结，并集中记录在主题头文件
和文档中。控件只能通过语义 token 取色，不直接写死十六进制颜色。

## 4. 自定义主题

核心只随附 Light/Dark；用户以后可以基于公共 token API 定义自己的主题：

- 主题是一个不透明对象，从内置主题复制或从空主题开始；
- 颜色通过 token 设置接口赋值；不要求把所有 token 暴露为可写公共结构体；
- 新增 token 以追加方式加入，不改变已有 token 的值和含义；
- 主题文件格式、主题编辑器、主题市场不进入核心；
- 播放器模块可以在其自身范围内提供额外配色，但不能迫使 GUI 核心内置多套主题。

## 5. ABI 规则

- 主题对象使用不透明句柄；
- 颜色值类型和 token 枚举有固定宽度表示；
- 内置 Light/Dark 的标识在 ABI major 内保持稳定；
- 不通过修改已有主题结构体布局来增加新 token；
- 主题的视觉取值可以在版本中优化，但必须记录，不能悄悄改变 Light/Dark 的语义。

## 6. 与 Lyren 的关系

Lyren 的 `ui/theme` 中与音乐播放器相关的字段（封面取色、歌词/桌面歌词配色、
TOML 配置、多套命名主题）不进入 `libliui` 核心。Lyren 的原配色可作为
Light/Dark 的初始色值来源；具体采用哪些颜色见
[`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)。
