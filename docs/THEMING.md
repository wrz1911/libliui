# 主题

> 状态：两套内置主题和初始配色已确定；派生 token 在实现阶段补齐。

## 1. 仅两套内置主题

`libliui_ui` 启动时只提供两套内置主题：

- **Light**
- **Dark**

两套主题各自提供完全一致的语义 token 集合。它们不是两套不同布局或两套控件
实现，只改变颜色、边框、阴影、透明度和必要的视觉常量。

内置主题直接使用 Lyren 的默认主题配置：Lyren 启动默认暗色方案是
`Obsidian`，默认亮色方案是 `Paper`。因此：

- **Dark = Obsidian**
- **Light = Paper**

只保留这两个名字和两套配色；Lyren 的另外四套色板、TOML 主题文件、封面动态
取色和歌词/舞台专用颜色不进入核心。

### 初始色值

以下原始色值引用自 Lyren 2026 的 MIT 源码（默认配置与 `ui/theme` 内置色板）；
引用来源见 [`PROVENANCE.md`](PROVENANCE.md)。语义 token 名称为 libliui 草案。

| libliui 语义 token（草案） | Lyren `ColorScheme` 字段 | Dark（Obsidian） | Light（Paper） |
|---|---|---|---|
| `window_background` | `bg` | `#08080a` | `#ededf2` |
| `surface` | `surface` | `#111114` | `#fafafc` |
| `surface_raised` | `elevated` | `#1a1a1f` | `#ffffff` |
| `border` | `border` | `#26262e` | `#dfdfe8` |
| `text` | `text` | `#f5f5f7` | `#141419` |
| `text_muted` | `text_dim` | `#8e8e98` | `#666674` |
| `danger` | `danger` | `#ef5b60` | `#d1293d` |
| `accent` | `accent` | `#e4e4ea` | `#c4323b` |

Lyren 默认配置的 accent 为自动跟随封面；`libliui` 核心不包含封面取色逻辑，
内置主题使用色板中的 accent 值。控件交互态（hover、pressed、focus、selection、
disabled）、成功/警告色、scrim 和 shadow 等派生 token，在实现时从这组基础色
确定并记录，不改变 Light/Dark 两种模式的含义。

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

完整 token 名、派生颜色值和透明度在实现前冻结，并集中记录在主题头文件和
文档中。控件只能通过语义 token 取色，不直接写死十六进制颜色。

### 五行色 token（传统历法）

公开主题在通用语义 token 之外追加了五个传统五行文字色：
`wood`/`fire`/`earth`/`metal`/`water`（C ABI
`LIBLIUI_UI_THEME_COLOR_WOOD`...`WATER`）。它们用于四柱、黄历等传统界面的
天干/地支/五行文字，不替代 `text`、`accent` 或 `danger` 等语义色：

| token | Light | Dark |
|---|---|---|
| `wood` | `#2e7d4f` | `#6ee7a0` |
| `fire` | `#b32a20` | `#fca5a5` |
| `earth` | `#7a4420` | `#e8b58e` |
| `metal` | `#8a6a00` | `#fde047` |
| `water` | `#245a9c` | `#93c5fd` |

高对比度主题会把这五个颜色向正文色混合以强化对比；`Theme::mix` 也会混合
它们。取值参考自前身 `yinpanqimen-qt` 的可读文本五行配色；本项目只吸收
通用色值/语义，不吸收应用盘面或主题加载器。

## 4. 自定义主题

核心只随附 Light/Dark；B-716 起可以用 `libliui_ui_theme_with_color` /
`Theme::with_color` 从内置主题派生一份改单个颜色的新主题，B-720 起也可以用
`libliui_ui_theme_with_metric` / `Theme::with_metric` 改单个度量 token：

- 主题是一个不透明对象，从内置主题复制或从空主题开始；
- 颜色通过 token 设置接口赋值；22 个颜色 token 都可写；派生 token
  (`on_accent`、`faint`、`line`、`surface_edge`、`fill`) 一旦写过保持显式值，
  否则仍从基础 token 计算；
- 度量 token 可写：字号、圆角、motion、focus ring、contrast boost、字段比例和
  padding；值为有限非负数；
- 源主题不变，返回的是新句柄；两个句柄分别销毁；
- 颜色必须为四个有限且位于 `[0,1]` 的分量；非法参数返回
  `INVALID_ARGUMENT`；
- 新增 token 以追加方式加入，不改变已有 token 的值和含义；
- 主题文件格式、主题编辑器、主题市场不进入核心；
- 播放器模块可以在其自身范围内提供额外配色，但不能迫使 GUI 核心内置多套主题。

### 4.1 自定义颜色 token 与主题文件

B-727 起 Theme 还可保存命名自定义色（`Theme::with_custom_color` /
`libliui_ui_theme_with_custom_color`），并提供 `Theme::clone`。xun
`Style` 的 `custom_text_color` / `custom_fill` / `custom_border` 可引用这些
名字，优先级为 custom > ColorMix > 固定 token。

主题文件是 `libliui/ui/theme_file.hpp` 的逐行覆盖格式：

```ini
accent = #ff7a1a
radius = 12
custom.brand = #ff7a1a
```

`apply_theme_text` / `load_theme_file` 从已有 Theme 派生新值，`theme_to_text`
写回全部颜色、度量和自定义色；错误包含行号。主题文件只是覆盖输入，不新增
固定语义 token，也不引入全局注册表。详见 [THEME-FILE](THEME-FILE.md)。

## 5. ABI 规则

- 主题对象使用不透明句柄；
- 颜色值类型和 token 枚举有固定宽度表示；
- 内置 Light/Dark 的标识作为当前实验性 ABI 的一部分；若未来宣布版本
  承诺，应在 ABI major 内保持稳定；
- 不通过修改已有主题结构体布局来增加新 token；
- 主题的视觉取值可以在版本中优化，但必须记录，不能悄悄改变 Light/Dark 的语义。

## 6. 与 Lyren 的关系

Lyren 的 `ui/theme` 中与音乐播放器相关的字段（封面取色、歌词/桌面歌词配色、
TOML 配置、多套命名主题）不进入 `libliui` 核心。Dark = Obsidian、Light = Paper
的初始色值来源与许可证归属已记录在 [`PROVENANCE.md`](PROVENANCE.md) 和
[`NOTICE.md`](../NOTICE.md)。
