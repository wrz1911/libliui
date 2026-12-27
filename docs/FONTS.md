# 字体族公开入口（B-722）

## 1. 公开类型与函数

`include/libliui/core/font.h` 定义每族可选的字体族名（含 `alternate`）：

```c
typedef struct libliui_core_font_desc {
    uint32_t struct_size;
    const char *latin;
    uint32_t latin_length;
    const char *cjk;
    uint32_t cjk_length;
    const char *numeric;
    uint32_t numeric_length;
    const char *lyrics;
    uint32_t lyrics_length;
    const char *alternate;
    uint32_t alternate_length;
} libliui_core_font_desc;
```

- 空字段（`NULL`/长度 0）沿用内置默认；
- 字符串只在调用期间读取，库内部复制；
- `struct_size` 必须为 `sizeof(libliui_core_font_desc)` 或更大；
- 名字交给 Fontconfig 解析；未知家族按 Fontconfig 回退，不产生结构化错误；
- B-725 追加 `alternate` 字段；旧 `struct_size` 仍被接受，旧调用方不传该字段时等同空。

入口：

| 场景 | 入口 |
|---|---|
| Wayland 应用（窗口与 ui 文本） | `libliui_core_application_set_fonts` / `Application::set_fonts` |
| headless 文本上下文 | `libliui_core_text_context_create_with_fonts` |
| 巽为风求解器 | `xun::Engine::create_with_fonts` |
| 按节点切换字体族 | `Style::font_family`（`default`/`alternate`） |
| 枚举已安装字体族 | `libliui_core_list_system_fonts` / `core::list_system_fonts` |

## 2. 使用顺序

1. 创建 application；
2. 创建任何窗口、启动事件循环之前调用 `set_fonts` 会立即重建 Wayland 字体状态；
3. headless 侧用同一个 descriptor 创建 `xun::Engine`，保证测量和绘制使用同一组字体；
4. 之后不要沿用旧 `LayoutCache`（换字体实例会使缓存失效）。

事件循环启动后也可以调用 `set_fonts`：它把新的字体描述交给下一帧，在窗口帧
开头原地重建 Fonts、清空 Shaper 缓存并重置 Atlas 纹理，不重建窗口/GPU 表面。
调用方必须请求一帧，并同步更新自己持有的测量引擎（`xun::Engine::set_fonts`）
和 `LayoutCache`。headless 应用仍返回 `LIBLIUI_RESULT_UNSUPPORTED`。传 `NULL`
恢复内置默认。

## 3. 边界

- 只有字体族名，不是字体文件、字重轴或每节点 face；
- `TextRole` 仍是 9 档字号，`bold`/mono 仍由现有样式决定；
- xun 的 `Style::font_family` 可按节点在默认族和 alternate 族之间选择；一个 Engine/Window 仍共用一组五族配置，不能按节点使用任意字体名；
- 默认值未改变：不设置时为原有 Noto Sans / Fontconfig 回退。
- 字体族枚举只返回 Fontconfig 匹配到的一个代表 face（含 path/index 与 CJK / MONO / SERIF 标记），
  不枚举同族全部字重或字宽；回调期间字符串由库持有，回调结束后失效。

## 4. 验证

```sh
ctest --test-dir build -R '^(core\.cpp_application|core\.abi_symbols|core\.abi_headers|core\.llm_api_index)$' --output-on-failure
```

- `core.cpp_application` 验证 headless 应用拒绝 `set_fonts`；`core.text_layout`
  覆盖 `Fonts::reconfigure` + `Shaper::clear_cache` 的实例与缓存刷新；
- `core.xun_draw` 与 `core.abi_*` 覆盖 Engine 创建路径和新增符号；
  `core.text_layout` 验证字体族枚举、CJK 标记、path 与空回调拒绝；
- yinpanqimen 的 `--font-cjk` 使用同一个 descriptor 设置窗口 + Engine；
  截图确认中文字体变为 Noto Serif CJK SC，默认字体路径仍为 Noto Sans。


## 5. 按节点 alternate（B-725）

- `TextStyle::alternate` / `LIBLIUI_TEXT_STYLE_ALTERNATE` 选择 alternate 族；
  C++ `core::TextStyle` 和 xun `SolvedTextSpan`/`TextQuery` 同样保留该标志；
- `Style::font_family` 接受 `default` / `alternate`；JSON/schema/LayoutCache/
  diff 同步；xun catalog 新增 feature `font_family`（57）；
- alternate 族只影响带该标志的文本；没有配置 alternate 时按默认链回退；
- yinpanqimen 用 `--font-alt FAM` 配置，并把 `ypq.palace.*` 的盘面角色设为
  alternate；默认视觉不变。

## 6. 缺字面时的合成粗体/斜体（B-830）

- 请求 italic（`LIBLIUI_TEXT_STYLE_ITALIC` / 斜体 feature）或字重 ≥600 时，
  `Fonts` 打开实际选中的 face 后读取 FreeType style flags 与 OS/2
  `usWeightClass`；
- 实际面没有斜体 → 对字形轮廓做约 12° 剪切（0.2126 横向剪切）；
  请求 semibold/bold 而实际面字重 <600 → FreeType embolden；
- 合成只影响字形轮廓、图集栅格与文本轮廓 Path，不改变 shaping advance、
  布局、命中、选区或光标；颜色/位图字形不合成；合成标志计入图集与阴影缓存键；
- 有真实字面的字体不受影响（JetBrains Mono Italic/SemiBold 等）；默认 CJK 回退
  Noto Sans Mono CJK SC 没有斜体，因此在斜体请求下自动合成；
- 不增加用户开关或字重轴；`fcmatch` 仍按 Fontconfig 选真实字面，仅缺字面时合成。
