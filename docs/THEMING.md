# 主题

> 状态：当前主题契约。内置 Light/Dark、语义 token、五行扩展色、自定义颜色/度量覆盖与主题文件均已实现。
> 公共符号清单以自动生成的 [`LLM-API-INDEX.md`](LLM-API-INDEX.md) 与公共头为准；ABI 规则见 [`ABI-POLICY.md`](ABI-POLICY.md)。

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

核心随附标准 Light/Dark，并可使用 `libliui_ui_theme_with_color` /
`Theme::with_color` 从内置主题派生一份改单个颜色的新主题，也可以用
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
- 主题文件格式见 §4.2（编辑器与市场不进入核心）；
- 播放器模块可以在其自身范围内提供额外配色，但不能迫使 GUI 核心内置多套主题。

### 4.1 自定义颜色 token

固定语义色之外，Theme 可以保存命名的自定义颜色：

```cpp
auto brand = dark->with_custom_color(
    "brand", core::Color{0.25f, 0.50f, 0.75f, 1.0f});
auto color = brand->custom_color("brand");
```

公开入口：

| 层次 | 入口 |
|---|---|
| C | `libliui_ui_theme_with_custom_color`、`libliui_ui_theme_custom_color`、`libliui_ui_theme_custom_color_count`、`libliui_ui_theme_custom_color_name`、`libliui_ui_theme_clone` |
| C++ | `Theme::with_custom_color`、`Theme::custom_color`、`Theme::custom_color_names`、`Theme::clone` |

- 名字是非空字节串，保留原样；
- 主题仍不可变：返回独立新句柄，源主题不增加自定义色；
- 自定义色在 `Theme::mix` 中按名字合并；
- 没有全局注册表，名字只在单个 Theme 值内有效。

### 4.2 主题文件格式

`include/libliui/ui/theme_file.hpp` 提供纯文本覆盖文件：

```ini
# 注释行以 # 开头
accent = #ff7a1a
radius = 12
custom.brand = #ff7a1a
```

- 左侧是 固定颜色 token 名、10 个度量 token 名，或 `custom.<name>`；
- 颜色是 `#rgb` / `#rrggbb` / `#rrggbbaa`；
- 度量是有限非负数；
- 空白行和以 `#` 开头的行忽略；其他未知 key、无效值返回带行号的错误；
- 入口：
  - `apply_theme_text(const Theme &base, std::string_view text)`
  - `load_theme_file(const Theme &base, std::string_view path)`
  - `theme_to_text(const Theme &theme)`

错误类型是 `ThemeFileError{code, line, message}`；文件只表达覆盖，不创建
新语义 token。

### 4.3 xun Style 使用自定义色

`Style` 支持以下字段：

- `custom_text_color`
- `custom_fill`
- `custom_border`

解析顺序为 **custom 名称 > ColorMix > 固定 ThemeColor**；找不到名称时报告
`custom_color_missing` warning 并回退到后面的来源。JSON/schema/cache/diff
同步；xun catalog 增加 feature `theme_custom_color`（58）。

### 4.4 多套命名主题（ThemeSet）

`ThemeSet` 是调用方拥有的只读命名主题集合：

```cpp
auto themes = ThemeSet::standard();   // contrast / dark / light
const Theme *base = themes->find("dark");
auto copy = themes->clone("dark");
```

- `set(name, Theme)`、`remove(name)`、`find(name)`、`clone(name)`、`names()`、`size()`；
- 名字非空、按字典序排列；没有全局注册表；
- `standard()` 提供 `light`、`dark`、`contrast` 三套内置主题；
- C++ only；不改变 Theme 的不可变句柄语义。

## 5. ABI 规则

- 主题对象使用不透明句柄；
- 颜色值类型和 token 枚举有固定宽度表示；
- 遵循项目实验期 ABI 政策（破坏性变更只升本库 `SOVERSION`，不改 `project(VERSION)` major），见 [ABI-POLICY.md](ABI-POLICY.md)；
- 不通过修改已有主题结构体布局来增加新 token；
- 主题的视觉取值可以在版本中优化，但必须记录，不能悄悄改变 Light/Dark 的语义。

## 6. 与 Lyren 的关系

Lyren 的 `ui/theme` 中与音乐播放器相关的字段（封面取色、歌词/桌面歌词配色、
TOML 配置、多套命名主题）不进入 `libliui` 核心。Dark = Obsidian、Light = Paper
的初始色值来源与许可证归属已记录在 [`PROVENANCE.md`](PROVENANCE.md) 和
[`NOTICE.md`](../NOTICE.md)。

## 7. 验证

```sh
ctest --test-dir build-jing-release -R '^(ui\.theme_c|ui\.theme_cpp|ui\.abi_symbols|ui\.abi_headers|core\.xun(_json)?)$' --output-on-failure
```

- C/C++ 测试覆盖 with_custom_color、读取、枚举、clone、独立句柄；
- C++ `theme_to_text` / `apply_theme_text` 覆盖颜色、度量、自定义色和未知 key
  行号；
- `core.xun` 覆盖 custom text/fill 解析与缺失诊断，JSON 覆盖字段往返；
- yinpanqimen 用 `--brand` 设置 `brand`，选择宫边框和导航指示条使用该 custom
  色；`--theme-file` 加载同样的覆盖。
