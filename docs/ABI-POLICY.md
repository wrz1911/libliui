# ABI 策略

> 状态：**实验性**（作者：wrz，2026-12-21）。
> 作者明确推翻 2026-12-18 的 v0.1 ABI 冻结（B-465），以及将稳定维护建立在
> ABI 冻结前提上的部分（B-448/B-449 相关表述），并认定当时过早冻结是错误
> 决策。当前没有其他应用依赖 0.1 API；0.1.0 / SOVERSION 0 只是实验性基线，
> 不构成兼容承诺，接口、结构、符号仍可调整。当前不设 ABI 冻结目标：保留
> 快照、验证、索引、差异等 ABI 方法论，把变化变成可见、可复核、可迁移的
> 事实。本文件中的“ABI 相容性”指人与 LLM 依据公开头、文档、索引与示例能够
> 编译、运行、测试的公共契约相容性，不指旧二进制永不变化。ABI 符号/头快照、
> CI 默认预设矩阵、安装消费者 smoke 与 ASan/UBSan 方法继续保留并照常作为测试
> 门禁，不因取消冻结而删减。

`libliui` 用 Clang 作为唯一编译器基线，但这不等于可以使用 C++ 二进制 ABI 作为
长期契约：Linux 使用 Itanium C++ ABI，Windows 使用 Microsoft C++ ABI，二者不是同一
个平台 ABI，且 C++ 标准库类型、内联代码和编译器版本都会影响二进制稳定性。

因此：

> **实现和主要调用方式是 C++26；公共二进制边界是 C ABI；C++26 封装是源码级 API。**

适用对象包括 `libliui_core`、`libliui_ui`，以及所有公开的可选模块。

## 0. ABI 方法论，不冻结

`libliui` 当前使用 ABI 方法论维护公共边界，不把冻结当作阶段目标：

- **快照**：公共符号、头文件、结构字段和安装入口有可比对基线，记录“现在
  是什么”；
- **验证**：公共 C 头同时能被 C11 与 C++26 编译，共享/静态链接、安装后
  消费者 smoke、ASan/UBSan 与 CI 默认预设矩阵（`calendar`/`calendar-static`
  需外部 tyme，默认不纳入）给出可复核的事实；
- **索引**：`llms.txt`、[LLM-API-INDEX.md](LLM-API-INDEX.md)、契约、词表和
  示例让人类与 LLM 能查到当前公开入口；
- **差异**：有意改变接口时同步更新快照、文档、示例、测试、索引与迁移/决策
  记录，让变化显形，而不是静默漂移。

冻结是一种可以由作者另行选择的版本政策，不是上述方法论的目的或终点。
**快照不是封印，测试不是枷锁，索引不是历史兼容承诺。**

本文件说的“相容性”首先是**公共契约相容性**：人与 LLM 只依据公开材料，能
编译、链接、运行并通过测试。它是当前协作体验的相容性，不是“旧二进制永远
不用重编译”的保证；只有作者另行宣布版本承诺时，才形成那样的约束。

## 1. 公共界面

每个公开库提供两类头文件：

```text
include/libliui/core/*.h      C ABI（实验性，可被 C/C++ 引用）
include/libliui/core/*.hpp    C++26 封装
include/libliui/ui/*.h        UI 层 C ABI（实验性）
include/libliui/ui/*.hpp      UI 层 C++26 封装
include/libliui/image/*.h     可选 image 模块 C ABI（实验性）
include/libliui/image/*.hpp   可选 image 模块 C++26 封装
include/libliui/net/*.h       可选 net 模块 C ABI（实验性）
include/libliui/net/*.hpp     可选 net 模块 C++26 封装
include/libliui/icons/*.h     可选 icons 模块 C ABI（实验性）
include/libliui/icons/*.hpp   可选 icons 模块 C++26 封装
include/libliui/agency/*.h    Agency World/协议/AT-SPI 投影 C ABI（实验性）
include/libliui/agency/*.hpp  Agency C++26 封装
include/libliui/agency_host/*.h   Agency Host 组合层 C ABI（实验性）
include/libliui/agency_host/*.hpp Agency Host C++26 封装
include/libliui/ui_agency/*.h    UI → World 投影 C ABI（实验性）
include/libliui/canvas_agency/*.h Canvas → World 投影 C ABI（实验性）
include/libliui/unix/*.h     可选 unix 能力模块 C ABI（实验性）
include/libliui/unix/*.hpp   可选 unix 能力模块 C++26 封装
include/libliui/desktop/*.h  可选 desktop 能力模块 C ABI（实验性）
include/libliui/desktop/*.hpp 可选 desktop 能力模块 C++26 封装
include/libliui/tray/*.h     可选 tray 能力模块 C ABI（实验性）
include/libliui/tray/*.hpp   可选 tray 能力模块 C++26 封装
include/libliui/media/*.h     可选 media_core/audio_decode/player/local/audio_output/media_ui/providers/media_net/media_accounts/media_accounts_keyring/media_oauth/media_oauth_accounts/media_lyrics/media_playlist/media_cover/media_library/media_metadata 模块 C ABI（实验性）
include/libliui/media/*.hpp   可选 media_core/audio_decode/player/local/audio_output/media_ui/providers/media_net/media_accounts/media_accounts_keyring/media_oauth/media_oauth_accounts/media_lyrics/media_playlist/media_cover/media_library/media_metadata 模块 C++26 封装
```

`libliui_core`、`libliui_ui` 与可选 `libliui_image`/`libliui_net`/
`libliui_icons`/`libliui_agency`/`libliui_agency_atspi`/`libliui_agency_host`/`libliui_ui_agency`/`libliui_canvas_agency`/`libliui_unix`/`libliui_desktop`/`libliui_tray`/`libliui_media_core`/`libliui_media_audio_decode`/`libliui_media_player`/`libliui_media_local`/`libliui_media_audio_output`/`libliui_media_ui`/`libliui_media_providers`/`libliui_media_net`/`libliui_media_accounts`/`libliui_media_accounts_keyring`/`libliui_media_oauth`/`libliui_media_oauth_accounts`/`libliui_media_lyrics`/`libliui_media_playlist`/`libliui_media_cover`/`libliui_media_library`/`libliui_media_metadata` 的 C ABI
前缀分别为 `libliui_core_`、`libliui_ui_`、`libliui_image_`、
`libliui_agency_`、`libliui_agency_atspi_`、`libliui_agency_host_`、
`libliui_ui_agency_`、`libliui_canvas_agency_`、`libliui_unix_`、
`libliui_net_`、`libliui_icons_`、`libliui_desktop_`、`libliui_tray_`、`libliui_media_core_`、
`libliui_media_audio_decode_`、`libliui_media_player_` 和
`libliui_media_local_`、`libliui_media_audio_output_` 和
`libliui_media_ui_`、`libliui_media_providers_`、`libliui_media_net_` 和
`libliui_media_accounts_`、`libliui_media_accounts_keyring_`、`libliui_media_oauth_`、`libliui_media_oauth_accounts_`、`libliui_media_lyrics_`、`libliui_media_playlist_`、`libliui_media_cover_`、`libliui_media_library_`、`libliui_media_metadata_`；共享基础类型使用
`libliui_` 前缀。C ABI 函数使用 `extern "C"` 和明确的导出宏。
可选 `ui_calendar` 与 `ui_file_picker` 的头文件位于 `include/libliui/ui/`
下，前缀分别为 `libliui_ui_calendar_` 与 `libliui_ui_file_picker_`。

## 2. C ABI 对象与调用方式

- 对象使用不透明句柄，例如 `libliui_core_window*`；调用方不依赖其布局或大小；
- 对象由成对的创建/销毁函数管理，不在库间转移隐藏的所有权；
- 选项、回调和结果结构通过指针传入，避免按值传递可变大小的结构；
- 结构体使用 `struct_size` 进行版本化；需要版本语义时同时带
  `abi_version`，调用方先零初始化再填字段；
- 新字段只能追加到末尾；库必须根据调用方传入的 `struct_size` 只读取存在的
  字段；不重排、不改类型、不改变既有字段语义；
- 数值类型使用固定宽度整数（`uint32_t`、`int64_t` 等）；不使用依赖平台布局的
  位域；枚举使用固定宽度底层类型；
- 字符串统一为 UTF-8 的 `(pointer, length)`，不要求以 NUL 结尾，不传
  `std::string`；
- 数组统一为 `(pointer, count)`，不传 `std::vector`；
- 公开 ABI 不出现 `std::expected`、`std::function`、异常、虚表或内联 C++
  类型。

示例形态（尚未最终定稿）：

```c
typedef struct libliui_core_window libliui_core_window;

typedef struct libliui_core_window_desc {
    uint32_t struct_size;   /* 调用方填 sizeof(...) */
    uint32_t flags;
    const char *title;      /* UTF-8；可为 nullptr */
    uint32_t title_length;
    uint32_t width;
    uint32_t height;
} libliui_core_window_desc;

LIBLIUI_API libliui_result
libliui_core_window_create(libliui_core_app *app,
                           const libliui_core_window_desc *desc,
                           libliui_core_window **out);
```

## 3. 错误、回调和线程

- 失败通过返回码/结果结构报告；C++ 封装可转换为 `std::expected`；
- 不抛异常跨越 C ABI；库内部若使用异常，必须在边界前捕获并转换；
- 回调使用函数指针 + `void *user_data`，必须明确回调线程、调用次数和存活期；
- 回调内的异常同样不能穿过 C ABI；
- 窗口、UI、输入和渲染默认绑定事件循环线程（Linux 上为 `sd-event` 线程）；
- 跨线程调用默认禁止；以后需要时通过显式 `post` 接口投递到主线程，不隐式加锁；
- 对象销毁后，未完成的回调不得再访问该对象；调用方必须在销毁前移除依赖。

错误码、错误信息的生命周期和具体命名在接口完整前仍可调整；不设冻结时点，
变更必须同步快照、测试、文档、索引与迁移/决策记录。

## 4. 版本与公共契约相容性

- 0.y.z 是实验阶段；当前 0.1.0 / SOVERSION 0 不是兼容性承诺。当前不设
  ABI 冻结目标；
- 实验期允许删除、重命名、重排或修改已有符号/结构体，但每次变更必须同步
  更新公共头、ABI 符号/头快照、契约、示例、测试与迁移/决策记录；不得用旧
  的“已冻结”文档阻止必要修正；
- 实验期仍优先采用 `struct_size`、字段追加、不透明句柄等可演化模式；这些
  是设计选择，不是冻结承诺；
- 行为修复若会改变既有输入的结果/错误语义，必须记录；若未来作者另行宣布
  版本兼容承诺，则按届时约束处理，破坏性变更进入新的 ABI major；当前没有
  这种承诺；
- `libliui_ui` 依赖同批发布的 `libliui_core`，包配置用 CMake
  `SameMajorVersion` 校验项目 major；在 C ABI major 与项目 major 分离前，
  该检查同时覆盖 ABI major；若未来分离，必须在包配置中增加显式 ABI major
  校验并重新审计（当前审计发现项）；
- 同一个发布批次中的 core/ui 版本对齐；可选模块可以有不同的构建开关，但使用
  同一套 ABI 规则（当前仍处于实验阶段）；
- 已有枚举值不重复使用；未知枚举值必须能被安全地拒绝或忽略，调用方不应依赖
  库内部枚举穷尽性。

## 5. 扩展机制

- 能力查询：运行时查询当前平台/编译配置支持哪些能力；
- 扩展接口：通过带 `struct_size`/版本号的接口表加入新功能；
- 新功能以新函数、新结构体字段或新扩展接口交付，修改旧接口不算新功能；
- 可选模块初期使用编译期链接，不做动态插件 ABI；需要运行时插件时另行设计，
  不能偷偷改变核心 ABI；
- 原生平台/Vulkan 互操作只通过扩展接口暴露，不进入基础句柄和结构体。

## 6. 持久化与 C++ 封装

- C++26 头文件提供 RAII、`std::span`、`std::string_view`、`std::expected` 等
  便利接口，内部调用 C ABI；
- C++ 封装可以随版本做源码级改进，但不承诺 C++ 二进制跨编译器稳定；
- 二进制兼容以 C ABI 为准；C++ 调用方应在同一编译基线下重新编译封装；
- 公共 C 头必须同时能被 C 和 C++ 编译（作为头文件兼容性测试）。

## 7. ABI 基线管理

- 公共 C 头是接口唯一真源；文档由头文件或人工同步维护；
- ABI 快照已建立：32 个公共共享库 target 均有 `expected_*_abi.txt` 符号
  快照，126 个公共 C 头由 13 份头快照覆盖，`core.abi_inventory` 防止遗漏；
  这些快照是实验阶段的可见性/回归工具，不是冻结承诺；有意修改时同步更新；
- 每次公开接口改动都要在决策/迁移记录中说明影响；
- 可选用 `abi-compliance-checker`、`libabigail` 或自定义符号/布局检查工具，
  但工具不是唯一依据；本机当前未安装前两者，未来发布后保留旧安装前缀再做
  跨版本对比；当前以符号/头快照和构建/安装矩阵作为可复核基线；
- 若未来评估 Windows 并加入后端，仍遵循同一 C ABI 规则；平台差异只影响后端
  实现和平台导出约定，不改变公共接口语义。macOS 无限期延后，不进入当前 ABI
  支持承诺。

## 7.1 静态链接

- 静态链接支持是 `libliui_core` 的可选构建产物：`LIBLIUI_BUILD_STATIC=ON`
  额外生成 `liblibliui_core.a`，安装 target 为 `libliui::core_static`；
- 静态归档自包含项目自身对象，但系统依赖（libsystemd、Wayland、xkbcommon、
  FreeType、HarfBuzz、Fontconfig、libunibreak、Vulkan loader、libstdc++/glibc）
  保持动态；不承诺完全静态可执行文件；
- 静态版本仍遵守同一套 C ABI 字段追加和 `struct_size` 规则；内部符号用
  hidden visibility 编译，公共封装由 `LIBLIUI_API` 标记。静态链接不经过共享库
  版本脚本，也不提供共享库 SONAME 的自动升级；
- 同一进程不得混用静态版与共享版的 `libliui_core`（图标注册表、缓存和 Vulkan
  状态为进程级）；可选模块必须使用宿主实际链接的核心实例；
- 静态支持只给适合的 target；带 GPL/专有编解码器或系统服务依赖的可选模块
  保持独立共享库或可选构建，不把其许可证义务扩散到 MIT 核心归档；
- 完整政策、许可证判断和消费方式见 [`STATIC-LINKING.md`](STATIC-LINKING.md)。

## 8. 与 Lyren 的关系

Lyren 是 GUI 实现的来源，不是一个已冻结的公共 ABI。`libliui` 的 C ABI、
版本化策略和接口组织是本项目的新设计，不继承 Lyren 的内部 C++ 签名。

## 9. 当前实现基线（0.1.0）

截至 2026-12-16，`libliui_core` 的已导出 C ABI：

```text
libliui_core_get_version
libliui_core_result_message
libliui_core_application_create
libliui_core_application_destroy
libliui_core_application_run
libliui_core_application_stop
libliui_core_application_post
libliui_core_window_create
libliui_core_window_destroy
libliui_core_window_request_frame
libliui_core_window_set_title
libliui_core_window_set_app_id
libliui_core_window_set_icon_name
libliui_core_window_set_icon_pixels
libliui_core_window_request_activation
libliui_core_window_set_text_input
libliui_core_window_set_cursor
libliui_core_window_set_decoration_mode
libliui_core_window_set_shadow
libliui_core_window_copy_text
libliui_core_window_copy_text_primary
libliui_core_window_request_paste_text
libliui_core_window_request_paste_text_primary
libliui_core_window_get_state
libliui_core_window_set_min_size
libliui_core_window_set_size
libliui_core_window_resize
libliui_core_window_minimize
libliui_core_window_toggle_maximize
libliui_core_window_set_fullscreen
libliui_core_register_icon
libliui_core_unregister_icon
libliui_core_canvas_get_size
libliui_core_canvas_fill_rect
libliui_core_canvas_stroke_rect
libliui_core_canvas_fill_rect_gradient
libliui_core_canvas_draw_hairline
libliui_core_canvas_draw_arc
libliui_core_canvas_draw_shadow
libliui_core_canvas_push_clip
libliui_core_canvas_pop_clip
libliui_core_canvas_draw_text
libliui_core_canvas_measure_text
libliui_core_canvas_text_metrics
libliui_core_canvas_draw_icon
```

- Linux 共享库使用版本脚本只导出各自前缀符号
  （`libliui_core_*`/`libliui_ui_*`/`libliui_image_*`/`libliui_net_*`/`libliui_icons_*`/`libliui_media_core_*`/`libliui_media_audio_decode_*`/`libliui_media_player_*`/`libliui_media_local_*`/`libliui_media_audio_output_*`/`libliui_media_ui_*`/`libliui_media_providers_*`）；
- `core.abi_symbols` 将共享库动态导出符号与
  [`tests/core/expected_core_abi.txt`](../tests/core/expected_core_abi.txt)
  排序基线精确比较；增删公共符号必须同步更新该基线并在本文件登记；
- `core.abi_headers` 通过 Python libclang 解析全部 `include/libliui/core/*.h`，
  生成函数签名、typedef、枚举值与结构体 size/align/字段偏移的排序清单，
  与 [`tests/core/expected_core_abi_headers.txt`](../tests/core/expected_core_abi_headers.txt)
  逐行比较；C++ 封装头不在此二进制 ABI 基线内；
- `libliui_ui` 使用版本脚本只导出 `libliui_ui_*` 符号；`ui.abi_symbols` 与
  [`tests/ui/expected_ui_abi.txt`](../tests/ui/expected_ui_abi.txt) 精确比较，
  `ui.abi_headers` 用同一 libclang 工具对 `include/libliui/ui/*.h` 生成清单，
  与 [`tests/ui/expected_ui_abi_headers.txt`](../tests/ui/expected_ui_abi_headers.txt)
  比较；当前公开内容为 C ABI 本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea 接口与
  `C++26` 封装；
- `libliui_ui_calendar` 使用版本脚本只导出 `libliui_ui_calendar_*` 符号；
  `ui_calendar.abi_symbols` 比较
  [`tests/ui_calendar/expected_ui_calendar_abi.txt`](../tests/ui_calendar/expected_ui_calendar_abi.txt)，
  `ui_calendar.abi_headers` 复用 `include/libliui/ui/*.h` 头快照
  [`tests/ui/expected_ui_abi_headers.txt`](../tests/ui/expected_ui_abi_headers.txt)；
  日历头文件在模块关闭时仍安装，但对应 target 不构建、不保证符号；
- `libliui_ui_file_picker` 使用版本脚本只导出
  `libliui_ui_file_picker_*` 符号；`ui_file_picker.abi_symbols`/`.abi_headers`
  比较 `tests/ui_file_picker/expected_ui_file_picker_abi.txt` 与公共 UI
  头快照；模块关闭时头文件仍安装，但 target 不构建、不保证符号；
- `libliui_image` 使用同样的版本脚本规则只导出 `libliui_image_*`；
  `image.abi_symbols`/`image.abi_headers` 分别比较
  [`tests/image/expected_image_abi.txt`](../tests/image/expected_image_abi.txt)
  与 [`tests/image/expected_image_abi_headers.txt`](../tests/image/expected_image_abi_headers.txt)；
- `libliui_net` 使用同样的版本脚本规则只导出 `libliui_net_*`；
  `net.abi_symbols`/`net.abi_headers` 分别比较
  [`tests/net/expected_net_abi.txt`](../tests/net/expected_net_abi.txt)
  与 [`tests/net/expected_net_abi_headers.txt`](../tests/net/expected_net_abi_headers.txt)；
- `libliui_icons` 使用同样的版本脚本规则只导出 `libliui_icons_*`；
  `icons.abi_symbols`/`icons.abi_headers` 分别比较
  [`tests/icons/expected_icons_abi.txt`](../tests/icons/expected_icons_abi.txt)
  与 [`tests/icons/expected_icons_abi_headers.txt`](../tests/icons/expected_icons_abi_headers.txt)；
- `libliui_media_core` 使用同样的版本脚本规则只导出
  `libliui_media_core_*`；`media.abi_symbols`/`media.abi_headers` 分别比较
  [`tests/media/expected_media_core_abi.txt`](../tests/media/expected_media_core_abi.txt)
  与 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_audio_decode` 使用同样的版本脚本规则只导出
  `libliui_media_audio_decode_*`；`media.audio_decode.abi_symbols`/
  `media.audio_decode.abi_headers` 比较
  [`tests/media/expected_media_audio_decode_abi.txt`](../tests/media/expected_media_audio_decode_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_player` 使用同样的版本脚本规则只导出
  `libliui_media_player_*`；`media.player.abi_symbols`/
  `media.player.abi_headers` 比较
  [`tests/media/expected_media_player_abi.txt`](../tests/media/expected_media_player_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_local` 使用同样的版本脚本规则只导出
  `libliui_media_local_*`；`media.local.abi_symbols`/
  `media.local.abi_headers` 比较
  [`tests/media/expected_media_local_abi.txt`](../tests/media/expected_media_local_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_audio_output` 使用同样的版本脚本规则只导出
  `libliui_media_audio_output_*`；`media.audio_output.abi_symbols`/
  `media.audio_output.abi_headers` 比较
  [`tests/media/expected_media_audio_output_abi.txt`](../tests/media/expected_media_audio_output_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_ui` 使用同样的版本脚本规则只导出
  `libliui_media_ui_*`；`media_ui.abi_symbols`/`media_ui.abi_headers` 比较
  [`tests/media_ui/expected_media_ui_abi.txt`](../tests/media_ui/expected_media_ui_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_providers` 使用同样的版本脚本规则只导出
  `libliui_media_providers_*`；`media.providers.abi_symbols`/
  `media.providers.abi_headers` 比较
  [`tests/media/expected_media_providers_abi.txt`](../tests/media/expected_media_providers_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_net` 使用同样的版本脚本规则只导出
  `libliui_media_net_*`；`media.net.abi_symbols`/
  `media.net.abi_headers` 比较
  [`tests/media/expected_media_net_abi.txt`](../tests/media/expected_media_net_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_accounts` 使用同样的版本脚本规则只导出
  `libliui_media_accounts_*`；`media.accounts.abi_symbols`/
  `media.accounts.abi_headers` 比较
  [`tests/media/expected_media_accounts_abi.txt`](../tests/media/expected_media_accounts_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_accounts_keyring` 只导出
  `libliui_media_accounts_keyring_*`；`media.accounts_keyring.abi_symbols`/
  `media.accounts_keyring.abi_headers` 比较
  [`tests/media/expected_media_accounts_keyring_abi.txt`](../tests/media/expected_media_accounts_keyring_abi.txt)
  与共享的 [`tests/media/expected_media_core_abi_headers.txt`](../tests/media/expected_media_core_abi_headers.txt)；
- `libliui_media_oauth` 只导出 `libliui_media_oauth_*`；
  `media.oauth.abi_symbols`/`media.oauth.abi_headers` 比较
  [`tests/media/expected_media_oauth_abi.txt`](../tests/media/expected_media_oauth_abi.txt)
  与共享头快照；
- `libliui_media_oauth_accounts` 只导出
  `libliui_media_oauth_accounts_*`；`media.oauth_accounts.abi_symbols`/
  `.abi_headers` 比较
  [`tests/media/expected_media_oauth_accounts_abi.txt`](../tests/media/expected_media_oauth_accounts_abi.txt)
  与共享头快照；
- `libliui_media_lyrics` 只导出 `libliui_media_lyrics_*`；
  `media.lyrics.abi_symbols`/`.abi_headers` 比较
  [`tests/media/expected_media_lyrics_abi.txt`](../tests/media/expected_media_lyrics_abi.txt)
  与共享头快照；
- `libliui_media_playlist` 只导出 `libliui_media_playlist_*`；
  `media.playlist.abi_symbols`/`.abi_headers` 比较
  [`tests/media/expected_media_playlist_abi.txt`](../tests/media/expected_media_playlist_abi.txt)
  与共享头快照；
- `libliui_media_cover` 只导出 `libliui_media_cover_*`；
  `media.cover.abi_symbols`/`.abi_headers` 比较
  [`tests/media/expected_media_cover_abi.txt`](../tests/media/expected_media_cover_abi.txt)
  与共享头快照；
- `libliui_media_library` 只导出 `libliui_media_library_*`；
  `media.library.abi_symbols`/`.abi_headers` 比较
  [`tests/media/expected_media_library_abi.txt`](../tests/media/expected_media_library_abi.txt)
  与共享头快照；
- `libliui_media_metadata` 只导出 `libliui_media_metadata_*`；
  `media.metadata.abi_symbols`/`.abi_headers` 比较
  [`tests/media/expected_media_metadata_abi.txt`](../tests/media/expected_media_metadata_abi.txt)
  与共享头快照；
- `libliui_core_application_desc` 当前为两个 32 位字段，`struct_size` 必须填写；
- `libliui_core_application_desc` 当前为两个 32 位字段，`struct_size` 必须填写；
- 核心 Canvas 追加旋转填充/描边与横向渐变；旋转角为绕矩形中心顺时针弧度，
  参数必须有限，错误码沿用 Canvas 的 INVALID_STATE/INVALID_ARGUMENT；
- 核心 Canvas 角度渐变与 shimmer：`libliui_core_canvas_fill_rect_gradient_angled`
  使用顺时针弧度，`libliui_core_shimmer` 以 `struct_size` 版本化；
- 核心 Canvas wave：`libliui_core_canvas_draw_wave` 的 filled 为从左起
  逻辑像素并钳制到宽度，amplitude>=0、wavelength>0、phase 为弧度；
- 核心 Canvas 四角独立圆角填充：`libliui_core_canvas_fill_rect_radii` 的
  `radii` 按 TL/TR/BR/BL 顺序，四个值必须有限且 >=0；
- 核心 Canvas 纹理：`libliui_core_canvas_create_texture` 接受预乘 RGBA8
  像素与 pitch（0 表示 width*4），返回不透明纹理句柄；纹理必须在其所属
  core 应用销毁前以 `libliui_core_texture_destroy` 释放；`draw_texture`
  支持 rect、tint、圆角与旋转；
- Canvas P1（B-764）：`libliui_core_paint` 末尾追加 `pattern_matrix[6]` 与
  `pattern_repeat`，仅当 `LIBLIUI_CORE_PAINT_FLAG_PATTERN`（bit 10）置位时
  读取，旧 `struct_size` 保持原 Image Paint 语义；新增
  `libliui_core_canvas_set_draw_observer` 与
  `libliui_core_window_capture_next_async` 符号；CanvasAgency 新增
  `libliui_canvas_agency_begin/end_legacy_draw`；新字段/符号已进入头与
  符号快照及 LLM-API-INDEX；
- 公开 UI Image：`libliui_ui_image_desc` 以 `struct_size` 版本化；
  width/height<=0 使用纹理尺寸，全零 tint 视为不透明白色；只做纹理绘制，
  不含解码/源矩形/命中测试；
- 核心 Canvas 阴影变体：`draw_shadow_rotated` 使用绕中心顺时针弧度，
  `draw_shadow_cutout` 遮罩圆角矩形内部；blur 必须 >0；
- 文本样式（B-757）：`libliui_text_style` 末尾追加 `weight`、`family`/
  `family_length`、`line_height`、`letter_spacing`、`decoration_color`、
  `decoration_thickness`；旧 `struct_size` 只读取已覆盖字段。`family` 是
  调用期间借用的 UTF-8，复制进 `libliui_core_text` 时由对象保存；字形选择、
  line-height、letter-spacing 进入布局与 shaping 缓存键；
- 公开类型 `libliui_rect`、`libliui_color`、`libliui_text_style`、
  `libliui_core_text_metrics`（含 `struct_size`）；Window/Canvas/输入事件的
  C++26 封装为
  `libliui::core::Window`、`Canvas`、`Texture`、`PointerEvent`、`KeyEvent`、
  `TouchEvent`、`TabletEvent`、`TabletPadEvent`、`DragEvent`、
  `DragSourceEvent`、`PointerConstraintEvent`、`TextInputEvent`、
  `PasteEvent`、`Cursor`、`ColorMode`、`ColorDescription`、`ColorEventType`、
  `ColorEvent`、`OutputColorEvent`、`PreferredColorEvent`，以及公开 UI 的 `Locale`、`Catalog`、
  `MessageArgument`、`Theme`，以及布局 `LayoutSize`、`LayoutInsets`、
  `LayoutItem`、`LayoutFlowOptions`、`LayoutGridOptions`、`LayoutBreakpoints`、
  `LayoutResult` 与对应枚举、`Canvas` 与 `TextRole`，以及可选 image 的
  `libliui::image::Image`；还有 `TextMetrics`、`ButtonDesc`、`ButtonKind`、
  `ButtonState`、`ButtonSize`、`ToggleDesc`、`ToggleState`、`ToggleSize`、
  `SliderDesc`、`SliderState`、`SliderSize`、`ChipDesc`、`ChipState` 与
  `ChipSize`、`CheckboxDesc`、`CheckboxState`、`CheckboxSize`、
  `TextFieldDesc`、`TextFieldState`、`TextFieldSize`、`LinkDesc`、
  `LinkState`、`LinkSize`、`TabsDesc`、`TabsState`、`TabsSize`，以及可选
  net 的 `Request`/`Response`，以及 `SegmentedDesc`、`SegmentedState`、
  `SegmentedSize`、`SpinnerDesc`、`SkeletonDesc`、`MenuItem`、
  `MenuItemFlag`、`MenuDesc`、`MenuSize`、`MenuHit`、`TooltipDesc`、`TooltipSize`、
  `ToastDesc`、`ToastSize`、`DialogDesc`、`DialogSize`、`TextAreaDesc`、
  `TextAreaState`、`TextAreaSize`、`SelectDesc`、`SelectState`、
  `SelectSize`、`LabelDesc`、`LabelAlign`、`LabelSize`，以及可选 icons 的
  `Raster`、`ScrollbarDesc`、`ScrollbarOrientation`、`ScrollbarState`、
  `ScrollbarSize`、`ScrollbarPart`、`ScrollbarGeometry`、`ScrollbarHit`、
  `ProgressDesc`、`ProgressState`、`ProgressSize`；
  `BadgeDesc`、`BadgeTone`、`BadgeSize`、`RadioDesc`、`RadioState`、
  `RadioSize`、`AvatarDesc`、`AvatarTone`、`AvatarSize`、`BannerDesc`、
  `BannerTone`、`BannerSize`、`IconDesc`、`IconSize`、`CalendarCell`、
  `CalendarCellFlag`、`CalendarGridDesc`、`CalendarGridSize`、`Pillar`、
  `PillarStripDesc`、`PillarStripSize`、`DateTimePickerDesc`、
  `DateTimePickerSize`、`DateTimePickerState`、`ListItem`、
  `ListItemFlag`、`ListDesc`、`ListSize`、`TableColumn`、`TableRow`、
  `TableDesc`、`TableSize`、`BreadcrumbDesc`、`BreadcrumbSize`、
  `PaginationDesc`、`PaginationSize`、`AccordionSection`、
  `AccordionSectionFlag`、`AccordionDesc`、`AccordionSize`、`PopoverDesc`、
  `PopoverSize`、`IconButtonDesc`、`IconButtonState`、`IconButtonSize`、
  `NumberInputDesc`、`NumberInputState`、`NumberInputSize`，
  `StepperDesc`、`StepperSize`、`ProgressRingDesc`、`ProgressRingState`、
  `ProgressRingSize`、`RatingDesc`、`RatingState`、`RatingSize`、
  `ColorSwatchDesc`、`ColorSwatchState`、`ColorSwatchSize`、`CardDesc`、
  `CardSize`、`TimelineItem`、`TimelineItemFlag`、`TimelineDesc`、
  `TimelineSize`、`TreeItem`、`TreeItemFlag`、`TreeViewDesc`、
  `TreeViewSize`、`RangeSliderDesc`、`RangeSliderState`、
  `RangeSliderSize`、`MenuButtonDesc`、`MenuButtonSize`、
  `ColorPaletteDesc`、`ColorPaletteSize`、`MenuBarItem`、`MenuBarItemFlag`、
  `MenuBarDesc`、`MenuBarSize`、`SplitButtonDesc`、`SplitButtonSize`、
  `StatusBarDesc`、`StatusBarSize`、`AppBarDesc`、`AppBarSize`，
  `SearchFieldDesc`、`SearchFieldState`、`SearchFieldSize`，
  `ScrollAreaDesc`、`ScrollAreaSize`、`ScrollAreaAxis`、
  `ScrollAreaGeometry`，`ImageDesc`、`ImageSize`，
  以及可选
  media_core 的
  `Session`、`Track`、`PlaybackState`，
  可选
  audio_decode 的 `AudioBuffer`、`AudioDecodeError`，可选 player 的
  `Player`、`RepeatMode`，可选 local 的 `LocalTrack`，以及可选
  audio_output 的 `AudioOutput`、`AudioOutputState`，以及可选 media_ui 的
  `NowPlayingDesc`、`NowPlayingSize`，以及可选 providers 的
  `LocalProviderQuery`、`ProviderTrack`，以及可选 media_net 的
  `RemoteProviderQuery`，以及可选 media_accounts 的 `Account`、
  `Accounts`，以及可选 media_accounts_keyring 的
  `save_accounts_keyring`、`load_accounts_keyring`，以及可选 media_oauth 的
  `Pkce`、`OAuthAuthorizationRequest`、`OAuthCodeRequest`、
  `OAuthRefreshRequest`、`OAuthToken`、`generate_pkce`、`pkce_challenge`、
  `authorization_url`、`exchange_code`、`refresh_token`、`OAuthLoopback`、
  `OAuthLoopbackResult`、`generate_state`、`open_browser`、`state_equal`，
  `OAuthOpenBrowserCallback`、`OAuthFlowRequest`、`run_oauth_flow`，
  `token_to_json`、`token_from_json`、
  `refresh_due`、`token_refresh_due`、
  `bind_oauth_account`、`oauth_token_from_account`、
  `OAuthAccountRefreshRequest`、`OAuthAccountRefreshResult`、
  `refresh_account_if_due`、`OAuthMetadata`、`discover`、
  `libliui_media_oauth_metadata`、`metadata_destroy`、
  `Lyrics`, `LyricsLine`, `parse_lyrics`,
  `Playlist`, `PlaylistEntry`, `parse_playlist`, `format_playlist`,
  `CoverArt`, `load_cover`,
  `Library`, `LibraryEntry`,
  `MediaMetadata`, `read_metadata`,
  `to_tracks`,
  以及可选 ui_calendar 的
  `SolarDateTime`、`LunarDate`、`BaziPillar`、`BaziChart`、`AlmanacDay`、
  `AlmanacCardSize`、`ExtraKind`、`ExtraRequest`、`ExtraResult`、
  `ExtraProvider`；
  底层仍调用 C ABI；
- `libliui_image_buffer` 以 `struct_size` 版本化；`libliui_image` 为不透明
  move-only 句柄，编码 buffer 由 `libliui_image_buffer_destroy` 释放；
  解码/编码像素固定为 8 位预乘 RGBA8；
- `libliui_ui_canvas` 是不拥有资源的 `struct_size` 版本化视图，包含
  `libliui_core_canvas *core` 与 `const libliui_ui_theme *theme`；生命周期只到
  当前 frame callback，文本角色按主题 `font_size/14` 缩放；
- 公开 UI Canvas 以主题颜色 token 包装文本、填充/描边、焦点环、分隔线、图标
  、圆弧、阴影与纵向渐变；入口包括 `libliui_ui_canvas_draw_arc`、
  `libliui_ui_canvas_draw_shadow` 与 `libliui_ui_canvas_fill_gradient`；
- `libliui_ui_button_desc` 以 `struct_size` 版本化；label/icon 使用调用方
  持有的 UTF-8 指针与长度，state 为位掩码；Button 只做测量/绘制，不承担
  事件路由或无障碍节点；
- `libliui_ui_toggle_desc` 以 `struct_size` 版本化；`on` 表示当前选中，
  state 为位掩码；Toggle 同样只做测量/绘制，不承担事件路由或无障碍节点；
- `libliui_ui_slider_desc` 以 `struct_size` 版本化；value 在绘制时 clamp 到
  [0,1]，width/height 为 0 时取默认 160/28；state 为位掩码；
- `libliui_ui_chip_desc` 以 `struct_size` 版本化；label/icon/lead 使用调用方
  持有的 UTF-8 指针与长度，selected/state 分开；Chip 只做测量/绘制；
- `libliui_ui_checkbox_desc` 以 `struct_size` 版本化；label 使用调用方持有
  的 UTF-8 指针与长度，checked/state 分开；Checkbox 只做测量/绘制；
- `libliui_ui_text_field_desc` 以 `struct_size` 版本化；value/placeholder/
  icon/shortcut 使用调用方持有的 UTF-8 指针与长度，secret 只在绘制时遮蔽
  值；TextField 只做测量/绘制，不处理编辑；
- `libliui_ui_link_desc` 以 `struct_size` 版本化；label 非空且由调用方持有，
  role/color 使用公开 UI 文本角色与主题颜色 token；Link 只做测量/绘制；
- `libliui_ui_tabs_desc` 以 `struct_size` 版本化；labels/label_lengths 是
  并行调用方数组，selected/hovered 允许 -1；Tabs 只做测量/绘制；
- `libliui_ui_segmented_desc` 以 `struct_size` 版本化；labels/label_lengths
  是并行调用方数组，selected/hovered 允许 -1，proportional 选择布局；
  Segmented 只做测量/绘制；
- `libliui_ui_spinner_desc`/`libliui_ui_skeleton_desc` 以 `struct_size`
  版本化；Spinner 的 phase 由调用方驱动，Skeleton 是静态主题色填充；二者
  只负责绘制；
- `libliui_ui_menu_desc` 以 `struct_size` 版本化；labels/icons/label_lengths/
  icon_lengths/flags 是并行调用方数组，hovered/focused 允许 -1；Menu 只做
  绘制，不处理弹出或键盘语义；`libliui_ui_menu_item_rect`/`item_at`
  提供与绘制一致的扁平条目几何与命中，不保存 open/focus/hover 状态；
- `libliui_ui_tooltip_desc`/`libliui_ui_toast_desc` 以 `struct_size` 版本化；
  Tooltip 文本非空，Toast 文本非空且 icon 可空（默认 info）；二者只做绘制；
- `libliui_ui_dialog_desc` 以 `struct_size` 版本化；title 非空，detail 使用
  显式换行、不自动 wrap，action/cancel 为空时不绘制对应按钮；Dialog 只做
  绘制/测量；
- `libliui_ui_text_area_desc` 以 `struct_size` 版本化；value/placeholder
  使用显式换行、不自动 wrap，state 为 hovered/focused/disabled 位掩码；
  width <= 0 使用 240px 测量宽度；TextArea 只做绘制/测量；
- `libliui_ui_select_desc` 以 `struct_size` 版本化；value/placeholder
  为单行文本，state 为 hovered/focused/disabled 位掩码，width<=0 使用至少
  160px 的内容宽度、固定 40px 高；Select 只做绘制/测量；
- `libliui_ui_label_desc` 以 `struct_size` 版本化；text 使用显式换行、
  不自动 wrap/截断，role/color 为公开文本角色/主题颜色枚举，align 为
  左/中/右；Label 只做绘制/测量；
- `libliui_ui_scrollbar_desc` 以 `struct_size` 版本化；orientation 为
  垂直/水平，state 为 hovered/dragging/disabled 位掩码，value/extent 为
  [0,1] 比例（extent 钳制 [0.05,1]）；Scrollbar 只做绘制/测量，并额外
  提供无状态几何、命中与拖动值换算辅助，不保存滚动或拖拽状态；
- `libliui_ui_progress_desc` 以 `struct_size` 版本化；state 仅含 disabled
  位，value 绘制时钳制 [0,1]，width/height<=0 用 240/8；Progress 只做
  确定值绘制/测量；
- `libliui_ui_badge_desc` 以 `struct_size` 版本化；label 非空单行文本，
  tone 为 neutral/accent/danger，固定 20px 高；Badge 只做绘制/测量；
- `libliui_ui_radio_desc` 以 `struct_size` 版本化；state 为 hovered/
  pressed/focused/disabled 位掩码，checked 布尔，height<=0 用 28px；
  Radio 只做绘制/测量，不含组互斥；
- `libliui_ui_avatar_desc` 以 `struct_size` 版本化；label 非空，tone 为
  neutral/accent/danger，size<=0 用 32px；Avatar 只做绘制/测量；
- `libliui_ui_banner_desc` 以 `struct_size` 版本化；title/message 至少一个
  非空、icon 可空（danger 默认 circle-alert，否则 info）、tone 为
  neutral/accent/danger；Banner 只做绘制/测量；
- `libliui_ui_icon_desc` 以 `struct_size` 版本化；name 非空、size<=0 用
  20px、color 为公开主题色 token；Icon 只做绘制/测量；
- `libliui_ui_calendar_cell` 以 `struct_size` 版本化；flags 为 in_month/
  today/selected/disabled 位掩码，primary[16]/secondary[64] 为固定 UTF-8
  缓冲区；`libliui_ui_calendar_grid_desc` 要求 cell_count 为 7 的正整数倍
  且不超过 42；CalendarGrid 只做绘制/测量；
- `libliui_ui_pillar_strip_desc` 以 `struct_size` 版本化；pillar_count 为
  1..5，每柱 label[16]/characters[32] 为固定 UTF-8 缓冲区；PillarStrip
  只做绘制/测量；
- `libliui_ui_date_time_picker_desc` 以 `struct_size` 版本化；year 1..9999、
  month 1..12、day 1..31、hour<=23、minute<=59；state 为 focused/disabled
  位掩码，focus_field 0..4 或 5；DateTimePicker 只做绘制/测量；
- `libliui_ui_list_desc` 以 `struct_size` 版本化；labels/details/icons 及
  对应长度、flags 为并行调用方数组，label 非空，flags 为 selected/
  disabled 位掩码，hovered/focused 允许 -1；List 只做绘制/测量；
- `libliui_ui_table_desc` 以 `struct_size` 版本化；headers/column_widths/
  cells 及对应长度按列/行优先传入，headers 可空则省略表头，hovered_row/
  focused_row/selected_row 允许 -1；Table 只做绘制/测量；
- `libliui_ui_breadcrumb_desc` 以 `struct_size` 版本化；labels/
  label_lengths 并行，最后一项为当前页，separator 可空（默认“›”），
  hovered 允许 -1；Breadcrumb 只做绘制/测量；
- `libliui_ui_pagination_desc` 以 `struct_size` 版本化；page_count>=1，
  current<page_count，hovered_button/focused_button 为 -1/0/1；
  Pagination 只做绘制/测量；
- `libliui_ui_accordion_desc` 以 `struct_size` 版本化；labels/bodies/
  flags 为并行调用方数组，label 非空、flags 为 expanded/disabled 位掩码，
  hovered/focused 允许 -1，width<=0 用 360px；Accordion 只做绘制/测量；
- `libliui_ui_popover_desc` 以 `struct_size` 版本化；title/message 至少一个
  非空、icon 可空，width<=0 用 320px；Popover 只做绘制/测量，不含定位/
  箭头/关闭；
- `libliui_ui_icon_button_desc` 以 `struct_size` 版本化；icon 非空，
  state 为 hovered/pressed/focused/disabled 位掩码，active 为选中强调，
  size<=0 用 36px、icon_size<=0 用 18px；IconButton 只做绘制/测量；
- `libliui_ui_number_input_desc` 以 `struct_size` 版本化；value/min/max/
  step 有限、min<=value<=max、decimals 0..9、step>0；state 为 hovered/
  focused/disabled 位掩码，hovered_button/focused_button 为 -1/0/1；
  NumberInput 只做绘制/测量；
- `libliui_ui_stepper_desc` 以 `struct_size` 版本化；labels/label_lengths
  并行、step_count>=1、current<step_count；Stepper 只做绘制/测量；
- `libliui_ui_progress_ring_desc` 以 `struct_size` 版本化；value 绘制时
  钳制 [0,1]，size<=0 用 64px、thickness<=0 用 4px 且不超过半径；
  ProgressRing 只做确定值绘制/测量；
- `libliui_ui_rating_desc` 以 `struct_size` 版本化；maximum 1..10、value
  绘制时钳制到 maximum、size<=0 用 24px；state 为 hovered/focused/
  disabled 位掩码；Rating 只做绘制/测量；
- `libliui_ui_color_swatch_desc` 以 `struct_size` 版本化；color 各分量
  绘制时钳制 [0,1]、size<=0 用 32px、selected 加 accent 边；state 为
  hovered/focused/disabled 位掩码；ColorSwatch 只做绘制/测量；
- `libliui_ui_card_desc` 以 `struct_size` 版本化；title/message/footer
  至少一个非空、icon 可空、width<=0 用 320px；Card 只做绘制/测量；
- `libliui_ui_timeline_desc` 以 `struct_size` 版本化；times/titles/bodies
  及长度、flags 为并行调用方数组，title 非空，flags 为 active/disabled
  位掩码，width<=0 用 360px；Timeline 只做绘制/测量；
- `libliui_ui_tree_view_desc` 以 `struct_size` 版本化；labels/details/
  icons/flags/depths 为并行调用方数组，depth 0..8、label 非空，
  flags 为 selected/disabled/has-children/expanded 位掩码；
  hovered/focused 允许 -1；TreeView 只做绘制/测量；
- `libliui_ui_range_slider_desc` 以 `struct_size` 版本化；minimum<maximum、
  minimum<=low<=high<=maximum、width<=0 用 240px；state 为 hovered/
  focused/disabled 位掩码；RangeSlider 只做绘制/测量；
- `libliui_ui_menu_button_desc` 以 `struct_size` 版本化；label 非空、
  kind/state 复用 Button 枚举，height<=0 用 40px；MenuButton 只做绘制/
  测量并追加尾部 chevron；
- `libliui_ui_color_palette_desc` 以 `struct_size` 版本化；colors 为
  调用方 sRGB 数组、columns 为 1..color_count、selected/hovered/focused
  允许 -1、swatch_size<=0 用 24px；ColorPalette 只做绘制/测量；
- `libliui_ui_menu_bar_desc` 以 `struct_size` 版本化；labels/flags 并行、
  label 非空、flags 仅 disabled；selected/hovered/focused 允许 -1；
  MenuBar 只做绘制/测量；
- `libliui_ui_split_button_desc` 以 `struct_size` 版本化；label 非空、
  kind/states 复用 Button 枚举（main_state/arrow_state；任一 disabled
  禁用整体）；measure/draw 含主区域与 28px 箭头区；
- `libliui_ui_status_bar_desc` 以 `struct_size` 版本化；left/right 至少一个
  非空、可单边，测量宽为文本 + 8px 边距与可选 12px 间隔，高 28px；
- `libliui_ui_app_bar_desc` 以 `struct_size` 版本化；title 非空、subtitle
  与两侧图标可空，height<=0 用 56px；AppBar 只做绘制/测量；
- `libliui_ui_search_field_desc` 以 `struct_size` 版本化；value/placeholder
  可空、width<=0 用 240px、高 40px；SearchField 只做绘制/测量；
- `libliui_ui_scroll_area_desc` 以 `struct_size` 版本化；content 回调非空，
  width/height<=0 用 240×160，offset 钳制到 content-viewport；ScrollArea
  只做绘制/测量并绘制主题 scrollbar；`libliui_ui_scroll_area_layout`
  可单独返回 viewport、滚动条轨道、偏移与最大偏移，不需要 content 回调；
- `libliui_ui_calendar_datetime`/`lunar`/`bazi_chart`/`almanac_day` 及
  `extra_*` 以 `struct_size` 版本化；字符串为固定 UTF-8 缓冲区；黄历列表
  固定容量并在超限时置 `lists_truncated`；`compute_extra` 的 provider 为
  调用方回调，缺失返回 UNSUPPORTED，不定义内置九宫八卦算法；
- `libliui_ui_calendar_month_cells` 与
  `libliui_ui_calendar_lunar_month_cells` 固定返回 42 格；
  `libliui_ui_calendar_bazi`/`almanac` 接受 datetime 并返回固定大小的
  字符串/候选结构；所有字符串缓冲区由调用方提供或由模块填充；
- `libliui_ui_calendar_almanac_json` 以 datetime 为输入，返回模块分配的
  UTF-8 JSON 与长度；必须以 `libliui_ui_calendar_almanac_json_destroy` 释放；
- `libliui_ui_calendar_almanac_text` 以 datetime 为输入，返回模块分配的
  多行中文 UTF-8 文本与长度；必须以 `almanac_text_destroy` 释放；
- `libliui_ui_calendar_search_query` 以 `struct_size` 版本化，start/end 日期
  闭区间按 00:00:00 求黄历，query 非空；回调字符串借用，out_matches 可空，
  区间超过 36600 天拒绝；
- 公开 `ThemeColor`/`LIBLIUI_UI_THEME_COLOR_*` 在 `FILL` 后追加
  WOOD/FIRE/EARTH/METAL/WATER 五个 token；`libliui_ui_pillar` 在
  characters 后追加可选 `colors[2]`，旧 struct_size 仍使用默认 text 色；
  头快照随枚举值/布局更新；
- `libliui_net_request`/`libliui_net_response` 以 `struct_size` 版本化；
  响应的 body/headers 由模块分配，必须以
  `libliui_net_response_destroy` 释放；模块只允许 `http,https`；
- `libliui_icons_raster` 以 `struct_size` 版本化；输出预乘 RGBA8，
  `pixels` 由模块分配并必须以 `libliui_icons_raster_destroy` 释放；
- `libliui_media_core_track` 以 `struct_size` 版本化；字符串由调用方持有，
  `set_track` 在模块内拷贝；session 状态机不包含解码/音频输出/队列；
- `libliui_media_audio_decode_buffer` 以 `struct_size` 版本化；samples 为
  模块分配的交错 float32，必须以
  `libliui_media_audio_decode_buffer_destroy` 释放；
- `libliui_media_player` 为不透明队列句柄，track 输入使用
  `libliui_media_core_track` 并在模块内拷贝字符串；player 不拥有解码器或
  音频输出；
- `libliui_media_local_track_fn` 的 path 与 track 字符串只在回调期间借用；
  `track.uri` 为 percent-encoded `file://` URI；local 不拥有解码器或播放器；
- `libliui_media_audio_output_fill_fn` 在 PipeWire 线程执行，必须填充请求的
  交错 float32 帧并返回已填帧数；模块对剩余帧补零，回调不得阻塞；
- `libliui_media_ui_now_playing_desc` 以 `struct_size` 版本化；title 非空，
  artist 可空，progress 钳制 [0,1]；使用公开 UI Canvas 绘制 NowPlaying 卡片；
- `libliui_media_providers_local_query` 以 `struct_size` 版本化；query
  为空匹配全部，非空按 ASCII 大小写不敏感匹配 title/artist/path；
- `libliui_media_net_query` 以 `struct_size` 版本化；endpoint 必填、query
  追加为 percent-encoded `q`、headers 可空；响应 JSON tracks 的
  title/uri 非空、artist/duration_ms 可空，回调字符串只在回调期间借用；
  非 2xx/malformed JSON 返回 `LIBLIUI_RESULT_PLATFORM`；
- `libliui_media_accounts_account` 以 `struct_size` 版本化；id/provider/
  label/token 非空、id 唯一；get/find 返回借用字符串至下一次变更或销毁；
  不做持久化/OAuth，token 在替换/删除/销毁时尽力擦除；
- `libliui_media_oauth_*` 的字符串参数由调用方持有；token 与 loopback 结果
  字符串由模块分配并分别以 `token_destroy`/`loopback_result_destroy` 释放；
  PKCE verifier/challenge/state 写入固定缓冲区；loopback 监听 127.0.0.1:0
  且一次 wait 消费一个回调，超时返回 `LIBLIUI_RESULT_PLATFORM`；
  `open_browser` 通过 `posix_spawnp("xdg-open")` 启动 URL，找不到命令返回
  `LIBLIUI_RESULT_UNSUPPORTED`；`state_equal` 对等长字节做常量时间比较；
  `run_flow` 接收可注入的 open 回调，回调拒绝/授权错误或 state 不匹配返回
  `INVALID_STATE`，等待超时返回 `PLATFORM`；
  `token_to_json` 返回模块分配的 JSON（由 `json_destroy` 释放）；
  `token_from_json` 接受同一形状并拒绝 malformed JSON；
  token 末尾追加 `expires_at`/`has_expires_at`（Unix 秒），JSON 保留该字段；
  `token_refresh_due` 在已知 expires_at 且不超过 now+skew 时返回 true；
- `libliui_media_oauth_accounts_bind` 把 token JSON 写入账号 token 字段，
  identity 的 token 被忽略；`token` 按账号 id 读回并解析，账号缺失/坏 JSON
  返回错误；
  `refresh_if_due` 仅在 expires_at+skew 到期时发起 refresh，未到期不触网，
  刷新后合并缺失的 token_type/refresh_token/scope/id_token 并写回账号；
  `discover` 按 RFC 8414 构造 well-known URL，要求 metadata issuer 与请求
  issuer 完全一致且 authorization/token endpoint 非空；metadata 字符串由
  `metadata_destroy` 释放；
- `libliui_media_lyrics` 的 line 数组与字符串由模块分配并随 `destroy` 释放；
  正 offset 按社区语义提前（time -= offset，下限 0）；`line_at` 返回
  最后一个 time<=查询 的行，无匹配返回 INVALID_STATE；
- `libliui_media_playlist` 的 entries 数组与字符串由模块分配并随 `destroy`
  释放；`format` 返回的文本由 `text_destroy` 释放；EXTINF 秒数换算毫秒，
  duration_ms=-1 表示未知；
- `libliui_media_playlist_load_file`/`save_file` 读写 M3U 文本文件；
  读取失败/不可写返回 PLATFORM，输出结构先清空；
- `libliui_media_playlist_to_tracks`/`libliui_media_playlist_tracks_destroy`
  与 `libliui_media_library_to_tracks`/`tracks_destroy` 生成由模块分配字符串
  的 `libliui_media_core_track` 数组；未知时长转 0，空路径拒绝；
- `libliui_media_cover` 的 data/MIME/描述/图片类型由模块分配并随 `destroy`
  释放；data 为原始图片字节，不做解码/缩放；无封面返回 INVALID_STATE；
- `libliui_media_library` 的 get/find/search 输出借用内部字符串至下一次变更/
  销毁；search 空 query 匹配全部；`remove`/`find` 缺失返回 INVALID_STATE；
- `libliui_media_metadata` 的字符串由模块分配并随 `destroy` 释放；缺失标签
  为空字符串，缺失音频属性为 0；只读，不写标签；
- `libliui_ui_layout_item`、flow/grid options、breakpoints 与 layout result
  使用 `struct_size` 版本化；flow/grid 结果由调用方提供的矩形数组承载，
  非法容量/枚举/指针返回 `LIBLIUI_RESULT_INVALID_ARGUMENT`；
- `libliui_core_window_callbacks` 的帧/关闭回调是最小公共前缀，输入/状态回调
  字段只追加在后；库根据调用方的 `struct_size` 只读取已经存在的字段，旧调用方
  使用原大小仍然有效；触控 `touch`/`touch_userdata` 追加在 state 字段之后；
  数位板 `tablet`/`tablet_userdata` 再追加在触控字段之后；
  数位板 pad `tablet_pad`/`tablet_pad_userdata` 再追加其后；
  拖放 `drag`/`drag_userdata` 再追加其后；
  拖放源 `drag_source`/`drag_source_userdata` 再追加其后；
  指针约束 `pointer_constraint`/`pointer_constraint_userdata` 再追加其后；
  颜色管理 `color`/`color_userdata` 再追加其后；
- `libliui_core_window_state` 以 `struct_size` 版本化；`get_state` 要求调用方
  填写 `struct_size`，state 回调在 configure/scale/有效装饰模式变化时收到
  当前快照；flags 末尾新增 `CLIENT_SIDE_DECORATIONS` 位；
  `set_min_size`/`set_size`/窗口动作只允许在事件循环线程、窗口存活时调用；
- `libliui_core_pointer_event`、`libliui_core_key_event`、
  `libliui_core_text_input_event`、`libliui_core_text_input_state`、
  `libliui_core_paste_event`、`libliui_core_touch_event`、
  `libliui_core_tablet_event`、`libliui_core_tablet_pad_event`、
  `libliui_core_drag_event`、`libliui_core_drag_source_event`、
  `libliui_core_pointer_constraint_event` 均以
  `struct_size` 版本化；输入事件和其字符串只在回调期间有效，指针坐标相对
  窗口内容区；公开指针事件末尾追加 `click_count`/`double_click`，旧调用方
  忽略未知尾部字段即可；指针焦点丢失时的合成 release 在末尾追加
  `cancelled` 标记，正常事件为 false；paste 事件末尾追加 `source` 区分
  regular/primary；指针事件末尾追加 `relative_x`/`relative_y`（仅
  `RELATIVE_MOVE` 非零），旧调用方忽略；
- text-input-v3 version 2（B-756）：`libliui_core_text_input_state` 末尾
  追加 content_hint/content_purpose/change_cause/available_actions/field_id；
  `libliui_core_text_input_event` 末尾追加
  preedit_cursor_end/action/action_serial/preedit_hints；新增
  `libliui_core_window_text_input_language_fn` 回调、
  `libliui_core_window_set_input_panel_visible` 与
  `libliui_core_window_inject_text_input_language`。旧 `struct_size` 只读
  已覆盖的字段；`preedit_hints` 数组及 `language` 字符串只在回调期间有效；
  内容 hint/purpose、preedit style、change cause、action 的值分别使用
  `libliui_core_text_input_*` 中的固定宽度枚举；
- `libliui_core_color_event` 以 `struct_size` 版本化；`mode` 是
  `libliui_core_color_mode`，`type` 是 APPLIED/FAILED，`cause` 在 FAILED 时
  携带协议 cause；`libliui_core_window_set_color_mode` 只接受公开枚举值；
- `libliui_core_color_description` 以 `struct_size` 版本化；primaries/transfer
  为 named 值，可选 `FLAG_LUMINANCES` 携带 min/max/reference luminance；
  `set_color_mode` 不接受 CUSTOM，自定义描述通过 `set_color_description`
  请求并以 `ColorEvent.mode == CUSTOM` 回报；
- `libliui_core_window_set_color_icc` 接受最大 32MiB 的 ICC profile，
  以 `ColorEvent.mode == ICC` 回报；缺少 `icc_v2_v4` feature 时返回
  UNSUPPORTED；Weston 15.0.1 成功路径已验证，KWin 6.8.4 不支持；
- `libliui_core_output_color_event` 以 `struct_size` 版本化；`fields` 标明
  primaries/transfer/luminances/target/ICC 可用字段，`output_name` 只在回调
  期间有效；每个 application 同时只允许一个 pending 输出颜色查询；
- `libliui_core_preferred_color_event` 以 `struct_size` 版本化，字段与输出
  事件相同但不含 output_index/output_name；每个窗口同时只允许一个 pending
  preferred 查询，窗口销毁时取消；
- 剪贴板 paste 结果通过窗口的 `paste` 回调异步交付；窗口销毁后不再交付；
  copy 需要有效的输入 serial 和 Wayland data device；
- 图标注册表是进程级状态，线程安全；注册名覆盖内置通用图标，注销未知名字是
  no-op；注册/替换/注销会推进内部栅格版本，已按尺寸缓存的图标在下次绘制时
  重新栅格化（不新增公共符号）；
- `libliui_result` 在编译期固定为 32 位；`libliui_core_result_message` 以
  32 位无符号值接收，未知值返回 `unknown result` 而不触发越界枚举读取；
- `libliui_ui` 的本地化句柄是不透明指针：locale/catalog 由库分配并通过
  `libliui_ui_locale_destroy`/`libliui_ui_catalog_destroy` 销毁；返回文本由
  `libliui_ui_free` 释放；`libliui_ui_message_argument` 以 `struct_size`
  版本化；C++26 封装以 `std::expected` 返回 `libliui::ui::Error`；
- `libliui_ui_theme` 同样是不透明值对象：light/dark/high_contrast 创建后由
  `libliui_ui_theme_destroy` 销毁；颜色/度量通过 token 枚举访问，C++26
  `Theme` 封装为 move-only RAII；`libliui_ui_theme_create/color/metric` 与
  `libliui_ui_canvas_*` 的 token/role/kind 参数按 32 位无符号 ABI 值接收，
  非法值在进入 C++ 枚举运算前返回 INVALID_ARGUMENT；C++26 仍使用类型化枚举；
- 公开层的 headless 与 Wayland 后端均已接入，`sd-event` 是内部事件循环；
  无 Wayland 会话时创建应用返回 `LIBLIUI_RESULT_PLATFORM`；
- Window 和 Canvas 句柄在对应回调生命期内有效；Canvas 只能在帧回调内使用；
- C++26 封装是头文件，不承诺 C++ 二进制 ABI；
- 当前实验性基线为 0.1.0；实验期允许破坏性调整；若未来公开版本承诺形成，
  删除/重排已有 ABI 需要提升 major 并提供迁移说明。

## 10. v0.1 状态：实验性（作者推翻 2026-12-18 冻结）

作者（wrz）于 2026-12-20 明确推翻 B-465 的 v0.1 ABI 冻结，并认定当时过早
冻结是错误决策；B-448/B-449 中由此引出的稳定维护/兼容提前承诺同样不再作为
当前约束。当前没有其他应用依赖 0.1 API，`0.1.0` / SOVERSION 0 仅作为实验性
基线，不构成冻结或兼容承诺。

原冻结审计作为历史证据归档在
[`history/ABI-COMPATIBILITY-AUDIT.md`](history/ABI-COMPATIBILITY-AUDIT.md)。
其中验证方法仍保留：公共符号/头快照、C11/C++26 头编译、共享/静态链接、
安装后消费者 smoke、独立模块开关、ASan/UBSan/LeakSanitizer 矩阵、运行时压力
与性能基线。它们继续作为测试与回归门禁，不因取消冻结而删减。当前不设
ABI 冻结目标；ABI 方法论与公共契约相容性继续按本文件执行。

研究依据：[Semantic Versioning 2.0.0](https://semver.org/) 明确
`0.y.z` 是初始开发阶段、公共 API 不应视为稳定；[Rust RFC 1105](https://rust-lang.github.io/rfcs/1105-api-evolution.html)
把 1.0.0 作为稳定性承诺的起点；[Gabby ADR 0009](https://github.com/undreamt-oss/GabbyAI/blob/1ba6fa439124b430ab6fca115341cb728722adbd/docs/architecture/adr/0009-pre-1-0-extension-api-policy.md)
记录“过早承诺兼容会冻结不完整的接口”。本项目当前没有其他应用依赖 0.1
API，因此采用作者决定：0.1 仅作实验性基线，测试与 sanitizer 方法保留。

## 11. 文本布局与只读文档（0.1.0 新增）

- `libliui_text_style.flags` 新增 `LIBLIUI_TEXT_STYLE_BOLD` 与
  `LIBLIUI_TEXT_STYLE_UNDERLINE`；未知 flag 位返回 INVALID_ARGUMENT，旧
  调用方传 0 保持兼容；bold 选择 semibold 字重，underline 是绘制属性，不
  改变测量宽度；
- `libliui_core_text_run` 以 `struct_size` 版本化，style 使用公开
  `libliui_text_style`，tag 为不透明应用数据；多个 run 按数组顺序组成一个
  段落，`\n` 为显式换行；`libliui_core_canvas_measure_text_runs`、
  `draw_text_runs` 返回宽度/高度/行数，`hit_test_text_runs` 按字形返回
  run tag；run 范围必须是 UTF-8 字节边界，库按内容复制，不保留调用方字符串
  生命周期；
- 文本矢量轮廓（B-593）的 `libliui_core_text_outline` 保持严格语义：任意
  彩色/位图字形返回 `UNSUPPORTED` 且不修改 Path；B-759 追加只读
  `libliui_core_text_outline_supported`（`bool *out_supported`）与 C++
  `Text::outline_supported`，只做字形能力查询、不构造 Path，不改旧函数；
- 布局复用现有 UAX #9 bidi、HarfBuzz shaping 与 UAX #14 换行；颜色、下划线
  和 tag 不拆 shaping 区间，字体大小/字重变化才拆；`shape_directed` 是内部
  实现，不增加 public ABI；
- `libliui_ui_document_run/block/desc` 提供只读文档绘制模型：run 使用
  `libliui_ui_text_role` 与主题颜色 token，block 提供段落间距/缩进，link
  借用调用方 UTF-8 存储；`measure`/`draw`/`link_at` 均为 draw-only，不含
  光标、选择、焦点或 AT-SPI 语义；
- `libliui_ui_markdown_options`（B-758，`struct_size` 版本化）与
  `libliui_ui_markdown_render`/`libliui_ui_markdown_code_blocks` 提供
  Markdown→DocumentBlock 回调桥；block/runs/link 只在回调期间借用，
  `code_copy_link` 返回的字符串也只在回调期间借用；`flags` 为
  `LIBLIUI_UI_MARKDOWN_*`；md4c 本身编译进 `libliui_ui` 且不导出符号；
- C++26 封装提供 `libliui::core::TextRun/TextLayout/TextHit` 与
  `libliui::ui::DocumentRun/DocumentBlock/DocumentDesc/DocumentLink`，
  仅做描述符转换和 `std::expected` 错误映射；
- 这些新增函数是追加 ABI；ABI 符号/头快照与安装后 C++ 消费者 smoke 同步
  更新。

## 12. 可调分栏（0.1.0 新增）

- `libliui_ui_splitter_desc` 以 `struct_size` 版本化；orientation 为
  HORIZONTAL（左右分栏）或 VERTICAL（上下分栏），ratio 为首栏占去除
  thickness 后空间的 [0,1] 比例，state 为 hovered/focused/dragging 位掩码；
  `thickness <= 0` 使用 8 逻辑像素；
- `libliui_ui_splitter_layout` 返回 first/second/handle 三个矩形，不依赖活动
  canvas，供应用自己的布局和滚动容器复用；
- `libliui_ui_splitter_hit` 把命中区域至少扩展为 8 逻辑像素（细 handle 也
  可抓取）；拖动、焦点和 ratio 持久化由应用负责；
- `libliui_ui_splitter_draw` 只绘制 handle（非活动=surface edge，hover=
  text dim，focus/drag=accent）；不绘制两栏内容、不接收事件，不实现
  键盘调整或 AT-SPI；C++26 封装提供 `SplitterDesc/SplitterGeometry` 与
  `layout/draw/hit`。

## 13. 富文本文档表格（0.1.0 新增）

- `libliui_ui_document_table_desc` 以 `struct_size` 版本化，`cells` 是
  row-major 的 `libliui_ui_document_desc` 数组；列宽显式给出，行高取各单元
  文档按列宽折行后的最大高度 + `pad_y*2`，最小 24 逻辑像素；
- `cell_flags` 可选，仅支持 selected 位；`cell_links`/`cell_link_lengths`
  必须同时提供，整格链接优先于 run 内链接；不提供跨行/跨列、排序、编辑、
  滚动或选择事件；
- `measure`/`draw`/`link_at` 为 draw-only；`draw` 只画 selected 的 HOVER
  底、单元格文档和行分隔线，剪裁到 rect；`link_at` 返回整格或 run link；
- C++26 封装以 `DocumentTableCell`/`DocumentTableDesc` 组装嵌套文档，
  `DocumentTableView` 在调用期间维护 runs/blocks 的稳定指针；不改变 document
  或 core text layout ABI。

## 14. 公开文本位置与交互辅助（0.1.0 新增）

- `libliui_core_canvas_text_runs_position` 以段落左上角为原点返回最近的
  UTF-8 grapheme 边界（拼接后的 run 字节偏移）；点不在已布局行内时 hit=false；
- `libliui_core_canvas_text_runs_selection` 对 `[start_byte, end_byte)` 按
  bidi 视觉段发出选择矩形；回调矩形相对段落左上角，start <= end 且不得超出
  拼接文本长度；
- `libliui_ui_document_position_at` 以 block/byte 返回文档位置；
  `libliui_ui_document_selection` 的起止 block/byte 以同样方式表达，
  `libliui_ui_document_draw_selection` 先绘制 25% accent 选择底再绘制文档；
  跨 block 选择按 block 顺序覆盖，反向端点自动归一化；
- `libliui_ui_document_table_cell_at` 返回相对表格左上角的 row/column 命中；
  `libliui_ui_splitter_drag_ratio` 把指针位置换算为分栏 handle 中心对应的
  clamp 后 ratio；
- 这些是查询/几何/绘制辅助，不拥有输入事件、不维护焦点或选择状态，不提供
  AT-SPI；应用按 pointer/keyboard 事件调用并保存自己的状态。

## 15. List 命中辅助（0.1.0 新增）

- `libliui_ui_list_item_at` 对 draw-only List 的 48px 固定行高与 8px 面板
  内边距做几何命中，返回 item index（miss 为 -1）；不依赖 canvas/theme，
  desc 仍按既有完整校验；
- C++26 `hit_list` 返回 `ListHit{hit,index}`；这是查询辅助，List 仍不拥有
  点击事件或选中状态。

## 16. DocumentTable 跨行跨列（0.1.0 新增）

- `libliui_ui_document_table_desc` 末尾追加 `cell_row_spans` /
  `cell_column_spans`（row-major，0 视作 1，缺省全 1）；旧调用方仍可按
  旧 `struct_size` 构造，新增字段仅在完整 struct_size 时读取；
- merge 后的单元格用合并区域绘制，隐藏单元格不绘制；行高由单行单元格和
  跨行内容需求确定；命中返回合并区域的 origin row/column；
- 无新符号；C++26 `DocumentTableCell` 增加 `row_span`/`column_span`。

## 17. DocumentTable 单元格矩形（0.1.0 新增）

- `libliui_ui_document_table_cell_rect` 将 row/column 解析为合并后的表格内
  坐标矩形，并返回 origin row/column；隐藏单元格解析到所属合并区域；
- C++26 `document_table_cell_rect` 返回 `DocumentTableCellRect`；坐标相对
  表格 top-left；仍是调用方持有的无状态查询。

## 18. DocumentTable 单元格邻居（0.1.0 新增）

- `libliui_ui_document_table_cell_neighbor` 在表格行列上执行无状态
  up/down/left/right 移动，隐藏单元格解析到 span origin，边界 miss 返回
  false；不需要 canvas；
- C++26 `document_table_cell_neighbor` 返回 `DocumentTableCellNeighbor`；
  仅提供导航几何，焦点/事件仍由调用方持有。

## 19. 公开无障碍节点快照（0.1.0 新增）

- `libliui_ui_a11y_create/destroy/start/stop/update`：调用方以扁平
  `libliui_ui_a11y_node` 快照发布角色/名称/值/矩形/状态/文本信息；
  库内部复用现有 AT-SPI 实现，不暴露内部 UI 状态机；
- `libliui_ui_a11y` 是不可复制的 opaque handle；字符串和矩形只在
  update 调用期间借用；错误输入返回 INVALID_ARGUMENT；
- C++26 `AccessibilityBridge` 提供 RAII 封装；测试覆盖 create/update/
  非法角色/未知 flags 和析构。

## 20. 无障碍动作请求消费（0.1.0 新增）

- `libliui_ui_a11y_take_activation_requests` 取出队列中的 AT-SPI DoAction
  node id，并在调用线程逐个回调；回调不得重入投影；
- C++26 `AccessibilityBridge::take_activation_requests` 提供 std::function
  封装；Value/Text 请求仍由内部投影排队，公开消费后续。

## 21. 无障碍 Value 请求消费（0.1.0 新增）

- `libliui_ui_a11y_take_value_requests` 取出队列中的 AT-SPI Value 请求，
  以 node id + 0..1 normalized value 逐个回调；调用方映射到节点的
  numeric_min..numeric_max；
- C++26 `AccessibilityBridge::take_value_requests` 封装；
- App 将 slider id 400 映射为分栏比例，将时间字段 id 130..134 映射为
  年月日时分并重排；Text/TextSelection 请求公开消费后续。

## 22. 无障碍 Text 请求消费（0.1.0 新增）

- `libliui_ui_a11y_take_text_selection_requests` 回调 node id + caret/anchor
  UTF-8 字节偏移；`libliui_ui_a11y_take_text_scroll_requests` 回调
  start/end/type/to_point/x/y；
- 仅追加导出符号与 C++ `AccessibilityBridge` 方法，不改已有节点结构/语义；
- App 在备注编辑时以节点 604 发布 TEXT_FIELD（HAS_TEXT/TEXT_EDITABLE），
  当前消费回调清空队列，未修改备注文本选择状态。

## 23. DateTimePicker 自适应宽度与字段矩形（0.1.0 新增）

- `libliui_ui_date_time_picker_measure` 改为按主题字体度量、select 内边距/
  箭头和分隔符计算最小宽度，保留 `year:field = 1.3125:1` 的比例与 8px
  分隔符；`draw` 按传入 rect 宽度用同一比例布局、`field_at` 使用同一
  布局，避免调用方自行硬编码字段宽度。
- 新增 `libliui_ui_date_time_picker_field_rect` / C++26
  `date_time_picker_field_rect`，按已测量 rect 返回字段定位；这是追加
  符号，不改变已有 desc/struct_size；弹层与选中行为仍由 App 持有。

## 24. 共享文字/纹理阴影（0.1.0 新增）

- 新增 `libliui_shadow` 共享描述：`color`（alpha 为浓度）、`offset_x/offset_y`（逻辑像素位置）、`blur`（逻辑像素扩散/模糊半径，0 为硬阴影）；`struct_size` 追加；
- 新增 `libliui_core_canvas_draw_text_shadow`（单行文字）和 `libliui_core_canvas_draw_texture_shadow`（纹理 alpha mask）符号；`libliui_text_style` 与 `libliui_core_text_run` 的布局**保持不变**，避免内嵌结构体偏移变化；
- 渲染层新增 `mask_shadow` primitive（源 rect 边界裁剪）；**纹理/图片阴影与单色文字 glyph 阴影统一使用预模糊 alpha 副本**：文字走独立 shadow atlas（缓存 glyph+size+blur），纹理在首次 `draw_texture_shadow` 时按 blur 生成并缓存 R8 shadow texture，shader 均一次采样，避免采样矩阵点阵；彩色 glyph 仍保留 mask_shadow fallback；现有 `Kind::shadow` 圆角矩形路径保留；
- 默认关闭：没有调用新 API 时现有 UI/文字没有阴影；Button/Select 仍使用自己的圆角矩形阴影，不改变默认外观；
- C++ `core::TextStyle` 增加 `Shadow` 值成员；`Canvas::draw_text` 在 `shadow.color.a > 0` 时转调新 ABI，measure/text_metrics 不受阴影影响；

## 25. 文本字形超采样（0.1.0 新增）

- 新增 `libliui_core_canvas_set_text_oversample`（C）与 `Canvas::set_text_oversample`（C++ 封装）；每帧 Canvas 设置，默认 1.0，范围 [1, 4]，越界返回 INVALID_ARGUMENT；
- 仅作用于文字 glyph：按 `目标像素 × factor` 生成字形栅格，再缩回目标尺寸；不改变文字 shaping、测量和布局；
- 3×/4× 缩回不再只取单次双线性样本，而是在 shader 中按输出像素覆盖的源 texel 做盒式平均：3× 为 3×3 个双线性 tap，4× 为 2×2 个双线性组（每组覆盖 2×2 texel），等价于完整 3×3/4×4 盒过滤；1×/2× 保持单次采样；atlas 字形边距相应扩大到 2 texel；
- 与系统 DPR 解耦，用户可在 1～4 之间连续选择；阴影预模糊 atlas 同步按超采样分辨率生成，阴影参数语义不变；
- 不修改任何已有结构体或符号，只是追加符号；不改变图片/图标/控件默认渲染。

## 26. libliui_unix PTY 命令执行（0.1.0 新增）

- 新增 `libliui_unix_shell_run_pty` 与回调类型
  `libliui_unix_pty_started_fn`：新 POSIX PTY 运行 shell 命令，stdout/
  stderr 合并为一条流，结果沿用 `libliui_unix_run_result`（`stdout_text`
  存合并捕获，`stderr_text` 为空）；
- started 回调给出子进程 pid 与借用的 master fd；调用方需复制 master
  才能跨调用或从其他线程写入输入；库在返回时关闭自己的 master fd；
- rows/cols 为 0 时取 24×80，超过 500 返回 INVALID_ARGUMENT；timeout 0
  沿用 30000ms；超时/取消沿用终止进程组语义；
- C++ `libliui::native::shell_run_pty` 提供 std::function 封装；已有
  `shell_run*` 与 `libliui_unix_client_*` 接口不变。

## 27. Vulkan 设备丢失后的公开资源语义（0.1.0 新增）

- 设备丢失恢复不改变公共 ABI 形状；核心库内部重建逻辑设备、Renderer 资源
  与窗口交换链，并自动重试触发的帧；
- 恢复前创建的公开 `libliui_core_texture`、`libliui_core_image`、
  `libliui_core_material`、`libliui_core_layer` 句柄失效：销毁仍然安全，
  复用分别返回 INVALID_ARGUMENT/INVALID_STATE；应用如需继续使用必须重建；
- 无法恢复的设备丢失或初始化失败通过现有 `libliui_core_application_run`
  返回 LIBLIUI_RESULT_PLATFORM；不新增错误枚举或公共函数。

## 28. 多行文本 caret 几何与 TextEdit 离屏布局（0.1.0 新增）

- 新增 `libliui_core_text_affinity`（NEXT/PREVIOUS）与
  `libliui_core_text_caret_info`（struct_size、rect、line）；
  `libliui_core_canvas_text_runs_caret`、`libliui_core_text_context_text_runs_caret`
  与 `libliui_core_text_caret` 返回相对段落左上角的 caret 矩形（宽 1 逻辑
  像素、高度为所在行高）和零基行号；字节偏移越界时钳制到文本末尾；
- caret 查询复用公开 core 文本布局的 bidi/grapheme、软换行和显式 `\n`
  语义；在软换行边界，NEXT 选择下一行、PREVIOUS 选择上一行；硬换行前的
  caret 留在上一行；未知 affinity 返回 INVALID_ARGUMENT；
- 新增 `libliui_ui_text_layout_*`：opaque 离屏对象借用主题、持有 shaping
  上下文，读取 `ui::TextEdit` 的当前文本/选区/IME preedit，提供 measure、
  caret、selection rects、position_at；几何相对布局左上角，调用方自行加
  滚动偏移；布局不绘制、不保存滚动/焦点，也不修改编辑状态；
- preedit 按编辑光标插入显示文本并参与 measure/caret；选择矩形不包含
  preedit-only 文本；position_at 返回 base-text 字节偏移，落在 preedit 内的
  点映射到插入光标，并按视觉 caret 距离返回 affinity；
- C++26 封装新增 `ui::TextLayout` 与 `TextLayoutMetrics/TextPosition/
  TextAffinity`；`TextEdit` 增加 `native_handle()` 供跨对象查询。以上均为
  追加接口，同步 ABI 符号/头快照与测试，不改变 `ui::TextEdit` 状态语义。

## 29. 多条目文档流（0.1.0 新增）

- 新增 `libliui_ui_document_flow` 与 `libliui_ui_document_flow_measure_fn` /
  `libliui_ui_document_flow_position_fn` 回调：调用方持有条目文档，按 flow
  entry slot 返回条目高度和命中 block/byte；回调同时收到当前内容宽度；
  位置回调的 x 相对条目内容左侧、y 相对条目顶部；
- `libliui_ui_document_flow` 管理条目高度/偏移、宽度变化后的旧高度估算、
  可见前缀精确重排、`advance_background` 软预算补测、viewport/scroll、
  pointer hit 与跨条目 selection/drag 状态；条目的新增、截断、失效和
  callbacks 更换各自有显式失效/清理语义；
- `libliui_ui_document_flow_position_at` 使用 viewport 顶部/内容左侧坐标，
  内部应用 scroll；`selection_begin/extend/end/clear` 管理跨越多个 flow 槽位
  的选择状态，位置以 flow entry slot 表达；不拥有文档文本、不绘制、不处理
  焦点、键盘、剪贴板或完整输入路由；
- C++26 `ui::DocumentFlow` 封装回调为 `std::function`，并提供
  `DocumentFlowMetrics/EntryMetrics/Position/Selection`；
- 以上均为追加接口，同步 ABI 符号/头快照与 `ui.document_flow` 测试；
  景的 `EntryViewCache` 已改为该公共对象的适配器；应用层滚动动画与跨通道
  `TextSelection` 语义仍由景持有。

## 30. 自绘文件选择器（0.1.0 新增）

- 可选模块 `libliui_ui_file_picker`（`LIBLIUI_BUILD_UI_FILE_PICKER`）新增
  `libliui_ui_file_picker_*` C ABI 与 C++26 `ui::FilePicker`；不支持
  `libliui_portal` 或 `LIBLIUI_BUILD_PORTAL`（原模块文档声明已删除）；
- `libliui_ui_file_picker_desc` 以 `struct_size` 版本化，mode 支持打开多选/
  保存/选择目录；directory、file_name、filters、title、accept_label、
  cancel_label 在 create 时复制或读取；show_hidden 控制隐藏项；
- 控制器在调用方绘制的 rect 内工作，应用在帧内调用 draw 并转发
  pointer/key/text-input；pointer 使用最后一次 draw 的 bounds，事件坐标
  为窗口内容坐标；结果为 accepted/cancelled 与借用路径数组；
- 支持后台目录/目录树扫描、`libliui_ui_file_picker_poll` 的 changed/scanning
  结果、懒加载目录树、路径/过滤/文件名文本输入、键盘与 IME text-input；
  不打开独立窗口、不接入 XDG portal、不处理 flatpak Document
  portal 授权，也不绘制模态背景或接管应用焦点；
- 以上为追加 ABI；模块符号/头快照与 `ui.file_picker` 测试同步，公共
  `libliui_ui` 头快照包含新增的公共 C 头。

## 31. 公共 UI 事件分发（0.1.0 实验性阶段新增）

- 新增 `include/libliui/ui/event.h` / `event.hpp` 与 `libliui_ui_event_*`：
  `libliui_ui_event` 以 `struct_size` 版本化，`type` 选择 pointer/key/
  text-input 并引用相应 core 事件；`libliui_ui_event_target` 是
  `handler + userdata` 回调；`libliui_ui_event_dispatch` 在调用前校验全部
  目标，按调用方顺序转发，首个设置 `handled` 的目标停止分发，非 OK 错误
  立即返回；
- 事件指针、目标列表、焦点与指针捕获都由调用方持有；分发对象不保存焦点、
  不执行 Tab 遍历、不实现浮层/模态焦点陷阱、不默认处理 Escape/Enter；
- `libliui_ui_text_edit_event_target` 处理 TEXT_INPUT 和按下且带可打印文本
  的 KEY（使用 `insert_key_text`）；不新增特殊键映射。可选模块新增
  `libliui_ui_file_picker_event_target` 转发 pointer/key/text-input；
  `DocumentFlow` 继续复用已有 pointer/selection API；
- 事件分发为追加 C ABI；`ui.event`、`ui.file_picker` 与 ABI 头/符号快照
  同步，C++26 `event.hpp`、`TextEdit::event_target()` 和
  `FilePicker::event_target()` 只做源码级封装；
- 本接口加入后执行增量兼容性审计；当时记录了 v0.1 冻结结论，该结论已由作者
  于 2026-12-20 推翻。

## 32. DocumentFlow 滚动锚定与局部重排（0.1.0 实验性阶段追加）

- `libliui_ui_document_flow_update_anchored` 在更新前捕获视口顶部条目及其
  偏移，并按普通 `update` 语义更新条目/宽度；`clear_scroll_anchor` 清除
  显式锚点；
- 锚点激活时，`ensure_visible` 与 `position_at` 从锚点条目开始本地测量，
  不再从条目 0 重测整个前缀；之后后台测量锚点上方条目时按高度差调整
  `scroll`，保持锚点条目的视口偏移；
- `set_scroll`、`scroll_by`、`scroll_to_bottom`、普通 `update`、回调替换和
  `clear` 清除锚点；`set_viewport_height`、`invalidate`、`measure_all` 和
  选择操作保留锚点。模型只按索引保持锚点，调用方不应在锚点前插入/删除条目
  后再使用同一锚点；
- 这是 0.1.0 实验性阶段的追加：未修改已有符号或结构体布局，新增函数进入
  UI 符号/头快照；C++26 `DocumentFlow::update_anchored()` 与
  `clear_scroll_anchor()` 同步；
- 景的 `EntryViewCache` 在宽度变化时调用锚定更新并同步 `DocumentFlow` 的
  scroll；用户滚动和跳到底部仍走显式滚动路径，随后清除锚点。

## 33. Texture/Image 源颜色空间与像素格式（0.1.0 实验性阶段追加）

- `canvas.h` 追加 `libliui_core_color_space`（SRGB、SCRGB_LINEAR、
  BT2100_PQ、DISPLAY_P3、LINEAR_BT2020）与 `libliui_core_pixel_format`
  （RGBA8_UNORM、RGBA16_SFLOAT）；输入像素按声明空间预乘；
- `canvas.h` 追加 `libliui_core_texture_desc` 与
  `libliui_core_canvas_create_texture_ex`；`image.h` 追加
  `libliui_core_image_desc` 与 `libliui_core_image_create_ex`；描述符以
  `struct_size` 起始，pitch 为字节数，0 表示按纹理格式宽度计算；
- 原有 `libliui_core_canvas_create_texture`/`libliui_core_image_create`
  保持 sRGB/RGBA8 语义并委托新实现；RGBA16F 为 IEEE-754 binary16 RGBA，
  行内预乘；
- `ui.frag` 按 Prim 高位的源颜色空间标志在采样时转换：所有窗口转到
  统一线性 BT.2020 工作空间，最终 sRGB 目标再编码并裁剪；RGBA16F
  的 legacy Texture alpha 仍被提取用于既有阴影路径；
- C++26 `Canvas::create_texture_ex` 与 `Image::create_ex` 只做源码级封装；
  新符号进入 core 符号/头快照，未改变已有符号、枚举或结构布局。

## 34. 远端 unixd 文件句柄（0.1.0 实验性阶段追加）

- `file.h` 追加 `libliui_unix_client_file_open/read/write/truncate/
  get_stat/sync/close` 与 `libliui_unix_client_directory_open/next/close`；
  句柄是 `uint64_t`，仅属于打开它的客户端连接，客户端销毁或连接关闭后
  失效；单次远程读写载荷上限 8 MiB，系统错误响应可携带远端 `errno`；
- `libliui-unixd` 追加 `file.*` 与 `directory.*` NDJSON 操作、对应
  `hello` 能力名称和按连接释放的句柄表；`file.open` 的 flags 与本地
  `libliui_unix_file_open_flags` 相同；目录 next 返回 base64 名称与 kind；
- C++26 `file.hpp` 追加 `RemoteFile`/`RemoteDirectory`，`unix.hpp` 追加
  `ServiceClient::native_handle()`；它们只做源码级封装，不进入 C 符号；
- 未修改任何已有 C 符号、结构体布局或枚举值；新增符号/头快照与
  `unixd.protocol` 测试同步。本次只提供 provider，景的 fs_* 远端路由与
  远端工作区语义不在本追加内。

## 35. 公共窗口触摸注入（0.1.0 实验性阶段追加）

- `window.h` 追加 `libliui_core_window_inject_touch`：校验 `struct_size`、
  down/move/up/cancel 类型与有限坐标，经与 compositor 输入相同的窗口
  touch 回调投递并调度 after-input；不新增输入状态机；
- C++26 `Window::inject_touch(const TouchEvent &)` 只做源码级封装；现有
  pointer/key/text 注入签名、结构体布局和枚举未改；
- 该追加使公共窗口注入覆盖触摸；Notepad/UI preview 的 Agency
  `input.inject` 接入触摸，景与奇门仍未接入触摸。行为测试见 core 输入
  Wayland 测试和 `ui_agency.notepad`/`ui_agency.preview`；
- 新增符号进入 core 符号/头快照，公共 C 头数量与共享 target 数量不变。

## 36. 文本 MONO 样式与文档块级样式（0.1.0 实验性阶段追加）

- `libliui_text_style.flags` 追加 `LIBLIUI_TEXT_STYLE_MONO`（bit 4）：选择
  配置的等宽字体面（text engine 的 `mono` feature，用于代码、日志、对齐
  列）；未知 flag 位仍返回 INVALID_ARGUMENT，旧调用方传 0 行为不变；
  `libliui_ui_document_run` 新增别名 `LIBLIUI_UI_DOCUMENT_RUN_MONO`；
- `libliui_ui_document_block` 追加 `style`、`pad_x`、`pad_y`（结构 32→48
  字节，`struct_size` 版本化；只覆盖原有 32 字节的旧块仍接受并按
  style=0、pad=0 处理）：`LIBLIUI_UI_DOCUMENT_BLOCK_CODE`（主题 fill 底色
  + 1px line 描边 + 6px 圆角，文本按 pad_x/pad_y 四边内缩）、`QUOTE`（3px
  左侧竖条，文本右移 pad_x + 3 + 9，pad_y 上下内缩）、`RULE`（1px 水平
  细线，run_count 必须为 0）；未知 style 位、负 pad、RULE 带 runs 返回
  INVALID_ARGUMENT；
- `measure`/`draw`/`position_at`/`link_at`/`draw_selection` 与离屏
  `DocumentHitTester` 使用同一套内缩与高度计算；无样式块的数值与行为不变
  （向上兼容旧调用方）；
- `ui::DocumentBuilder` 追加 `add_runs`、`add_owned_runs`、`add_empty_block`
  与段落 style/pad 字段，`ui::DocumentBlock` 追加 style/pad_x/pad_y，
  `ui::DocumentRun` 追加 `mono`（均为源码级 C++ 封装，不新增 C 符号）；
- 新增 `ui.canvas_cpp` 文档块样式用例与 `jing.markdown` 测试；UI/core ABI
  头快照（结构大小、宏）已同步。
