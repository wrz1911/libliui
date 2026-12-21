# Theme 自定义 token 与主题文件（B-727）

## 1. 自定义颜色 token

22 个固定语义色之外，Theme 可以保存命名的自定义颜色：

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

## 2. Theme 文件

`include/libliui/ui/theme_file.hpp` 提供纯文本覆盖文件：

```ini
# 注释行以 # 开头
accent = #ff7a1a
radius = 12
custom.brand = #ff7a1a
```

- 左侧是 22 个颜色 token 名、10 个度量 token 名，或 `custom.<name>`；
- 颜色是 `#rgb` / `#rrggbb` / `#rrggbbaa`；
- 度量是有限非负数；
- 空白行和以 `#` 开头的行忽略；其他未知 key、无效值返回带行号的错误；
- 入口：
  - `apply_theme_text(const Theme &base, std::string_view text)`
  - `load_theme_file(const Theme &base, std::string_view path)`
  - `theme_to_text(const Theme &theme)`

错误类型是 `ThemeFileError{code, line, message}`；文件只表达覆盖，不创建
新语义 token。

## 3. xun Style 使用自定义色

`Style` 增加：

- `custom_text_color`
- `custom_fill`
- `custom_border`

解析顺序为 **custom 名称 > ColorMix > 固定 ThemeColor**；找不到名称时报告
`custom_color_missing` warning 并回退到后面的来源。JSON/schema/cache/diff
同步；xun catalog 增加 feature `theme_custom_color`（58）。

## 4. 多套命名主题（B-733）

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

## 5. 验证

```sh
ctest --test-dir build -R '^(ui\.theme_c|ui\.theme_cpp|ui\.abi_symbols|ui\.abi_headers|core\.xun(_json)?)$' --output-on-failure
```

- C/C++ 测试覆盖 with_custom_color、读取、枚举、clone、独立句柄；
- C++ `theme_to_text` / `apply_theme_text` 覆盖颜色、度量、自定义色和未知 key
  行号；
- `core.xun` 覆盖 custom text/fill 解析与缺失诊断，JSON 覆盖字段往返；
- yinpanqimen 用 `--brand` 设置 `brand`，选择宫边框和导航指示条使用该 custom
  色；`--theme-file` 加载同样的覆盖。
