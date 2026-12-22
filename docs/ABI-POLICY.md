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

## 9. 历史 ABI 基线与逐项附录

原 0.1.0 公共 C ABI 符号基线、逐项追加记录和各模块详细 ABI 附录已归档到
[`history/ABI-APPENDICES-2026.md`](history/ABI-APPENDICES-2026.md)。
当前公共符号/头文件清单以 [`LLM-API-INDEX.md`](LLM-API-INDEX.md)、当前公共
头和 ABI 快照为准；本文件保留 ABI 方法论、边界和政策。
