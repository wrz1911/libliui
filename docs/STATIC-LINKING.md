# 静态链接

> 状态：可选功能，已实现并验证。默认关闭；不提供完全静态可执行文件。

## 1. 范围

`libliui` 自身代码可以静态链接，系统组件保持动态链接：

- `libliui_core` 的公共 C ABI 封装、Lyren 提取的内部实现、图标和文本基础
  打进自包含归档 `liblibliui_core.a`；
- `libliui_ui` 已公开的本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog C ABI/C++26 封装打进
  `liblibliui_ui.a`，并依赖 `liblibliui_core.a`；
- 可选 `libliui_image` 的 PNG C ABI/C++26 封装打进
  `liblibliui_image.a`，不依赖 core/ui，系统 libpng 保持动态；
- 可选 `libliui_net` 的 HTTP C ABI/C++26 封装打进 `liblibliui_net.a`，
  不依赖 core/ui，系统 libcurl 保持动态；
- 可选 `libliui_icons` 的 SVG C ABI/C++26 封装打进 `liblibliui_icons.a`，
  不依赖 core/ui，nanosvg 实现编译进模块自身；
- 可选 `libliui_media_core` 的媒体 C ABI/C++26 封装打进
  `liblibliui_media_core.a`，不依赖 core/ui，无外部依赖；
- 可选 `libliui_media_audio_decode` 的音频解码 C ABI/C++26 封装打进
  `liblibliui_media_audio_decode.a`，不依赖 core/ui，系统 libsndfile 保持动态；
- 可选 `libliui_media_player` 的队列/状态机 C ABI/C++26 封装打进
  `liblibliui_media_player.a`，不依赖 core/ui，静态归档链接
  `libliui_media_core_static`；
- 可选 `libliui_media_local` 的本地扫描 C ABI/C++26 封装打进
  `liblibliui_media_local.a`，不依赖 core/ui，系统 TagLib 保持动态；
- 可选 `libliui_media_audio_output` 的音频输出 C ABI/C++26 封装打进
  `liblibliui_media_audio_output.a`，不依赖 core/ui，系统 PipeWire 保持动态；
- 可选 `libliui_media_ui` 的媒体 UI C ABI/C++26 封装打进
  `liblibliui_media_ui.a`，依赖 `libliui_ui`，静态归档链接
  `libliui_ui_static`；
- 可选 `libliui_media_providers` 的 provider C ABI/C++26 封装打进
  `liblibliui_media_providers.a`，依赖 media_core/media_local，静态归档链接
  对应 `_static` target；
- 可选 `libliui_media_net` 的远端 provider C ABI/C++26 封装打进
  `liblibliui_media_net.a`，依赖 media_core/net，静态归档链接对应
  `_static` target，libcurl 保持系统动态；
- 可选 `libliui_media_accounts` 的账号注册表 C ABI/C++26 封装打进
  `liblibliui_media_accounts.a`，依赖 media_core，静态归档链接对应
  `_static` target；
- 可选 `libliui_media_accounts_keyring` 的账号 keyring C ABI/C++26 封装打进
  `liblibliui_media_accounts_keyring.a`，依赖 media_core/media_accounts，
  静态归档链接对应 `_static` target；libsecret/GLib 保持系统动态；
- 可选 `libliui_media_oauth` 的 OAuth PKCE 辅助 C ABI/C++26 封装打进
  `liblibliui_media_oauth.a`，依赖 media_core/net，静态归档链接对应
  `_static` target；含 loopback 监听、state 生成/比较、xdg-open 启动与完整
  授权码流程编排；
  libcurl 保持系统动态；
- 可选 `libliui_media_oauth_accounts` 的账号绑定 C ABI/C++26 封装打进
  `liblibliui_media_oauth_accounts.a`，依赖 media_core/media_oauth/
  media_accounts，静态归档链接对应 `_static` target；
- 可选 `libliui_media_lyrics` 的 LRC 解析 C ABI/C++26 封装打进
  `liblibliui_media_lyrics.a`，依赖 media_core，静态归档链接对应
  `_static` target；
- 可选 `libliui_media_playlist` 的 M3U/M3U8 解析 C ABI/C++26 封装打进
  `liblibliui_media_playlist.a`，依赖 media_core，静态归档链接对应
  `_static` target；
- 可选 `libliui_media_cover` 的内嵌封面提取 C ABI/C++26 封装打进
  `liblibliui_media_cover.a`，依赖 media_core 与 TagLib，静态归档链接对应
  `_static` target；
- 可选 `libliui_media_library` 的内存媒体库 C ABI/C++26 封装打进
  `liblibliui_media_library.a`，依赖 media_core，静态归档链接对应
  `_static` target；
- 可选 `libliui_media_metadata` 的元数据读取 C ABI/C++26 封装打进
  `liblibliui_media_metadata.a`，依赖 media_core 与 TagLib，静态归档链接
  对应 `_static` target；
- 审计：当前 17 个可选 `libliui_media_*` target 全部同时提供共享目标与
  `_static` 归档；`media-static` 预设 121/121 通过；
- 可选 `libliui_ui_calendar` 的传统历法 C ABI/C++26 封装打进
  `liblibliui_ui_calendar.a`，依赖 `libliui_ui` 与 tyme 静态库，静态归档
  链接 `libliui_ui_static` 与 `tyme::tyme`；
- libsystemd、Wayland、xkbcommon、FreeType、HarfBuzz、Fontconfig、
  libunibreak、ICU、libpng、libcurl、libsndfile、TagLib、PipeWire、Vulkan loader、libstdc++ 和 glibc 仍在运行时
  使用系统版本；
- 不把 glibc、libsystemd、Vulkan loader 等系统依赖静态合入最终程序。

这与“完全静态可执行文件”是两件事。完整静态化会引入 LGPL 再链接义务、glibc
和系统服务的运行时限制、Vulkan ICD 运行时加载以及安全更新无法跟随系统等问题，
不作为当前 Linux 基线的支持目标。

## 2. 构建

静态支持由 `LIBLIUI_BUILD_STATIC` 控制，默认 `OFF`。开启后同时构建共享库和
静态归档，并安装对应的 CMake target / pkg-config 文件：

```sh
cmake --preset static
cmake --build --preset static
ctest --preset static
```

或：

```sh
cmake -S . -B build-static -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DLIBLIUI_BUILD_STATIC=ON
cmake --build build-static
```

安装产物：

```text
lib/liblibliui_core.a
lib/liblibliui_ui.a
lib/cmake/libliui/libliuiTargets.cmake   # libliui::core/ui 与 *_static
lib/pkgconfig/libliui_core.pc             # 共享
lib/pkgconfig/libliui_core_static.pc      # 仅静态选项开启时安装
lib/pkgconfig/libliui_ui.pc               # 共享
lib/pkgconfig/libliui_ui_static.pc        # 仅静态选项开启时安装
```

静态归档只包含项目自身对象，不包含系统库；它不能替代系统依赖。

## 3. CMake 消费

```cmake
find_package(libliui CONFIG REQUIRED)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE libliui::core_static)
```

公开 UI 的本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集可同样链接 `libliui::ui_static`；它同时拉入
`libliui::core_static` 与 ICU 的导入目标。

可选图片模块使用 `libliui::image_static`，其链接接口带上 libpng 导入目标：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::image_static)
```

可选网络模块使用 `libliui::net_static`，其链接接口带上 libcurl 与 Threads：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::net_static)
```

可选图标模块使用 `libliui::icons_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::icons_static)
```

可选媒体基础模块使用 `libliui::media_core_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_core_static)
```

可选音频解码模块使用 `libliui::media_audio_decode_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_audio_decode_static)
```

可选播放器模块使用 `libliui::media_player_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_player_static)
```

可选本地扫描模块使用 `libliui::media_local_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_local_static)
```

可选音频输出模块使用 `libliui::media_audio_output_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_audio_output_static)
```

可选媒体 UI 模块使用 `libliui::media_ui_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_ui_static)
```

可选本地 provider 模块使用 `libliui::media_providers_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_providers_static)
```

可选远端 provider 模块使用 `libliui::media_net_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_net_static)
```

可选账号注册表模块使用 `libliui::media_accounts_static`：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE libliui::media_accounts_static)
```

可选传统历法模块使用 `libliui::ui_calendar_static`（同时需要 tyme CMake 包）：

```cmake
find_package(libliui REQUIRED)
add_executable(app main.cpp)
target_link_libraries(app PRIVATE libliui::ui_calendar_static)
```

`libliuiConfig.cmake` 会在静态 target 存在时通过 pkg-config 重新寻找系统
依赖，并经 `find_dependency` 查找 Threads 与 ICU；开启 `calendar` 时还会
查找 tyme CMake 包。静态 target 的链接接口已经带上
C/C++ 语言信息，消费者启用 CXX 语言后 CMake 会为 C 目标选择 C++ 链接器。

因此，只要安装包包含静态 target，`find_package(libliui)` 就会查找这些系统
开发包，即使消费方本次只使用 `libliui::core`。这是共享与静态放进同一包配置的
代价；只分发共享版时保持 `LIBLIUI_BUILD_STATIC=OFF` 即可避免这项要求。

**C 调用方的注意点**：公共 API 是 C ABI，但归档内部是 C++ 实现。只启用 C
语言、又不使用 C++ 链接器的 CMake 工程，在拉入实际 C++ 实现时会缺少
libstdc++/异常运行时符号；需要至少启用 `CXX` 语言，或显式用 C++ 驱动链接。
项目内的静态 C ABI 测试即把 `LINKER_LANGUAGE` 设为 `CXX`。纯 C 头文件编译
仍是 C11 测试的一部分。

## 4. pkg-config 消费

共享库：

```sh
pkg-config --cflags --libs libliui_core
```

静态归档：

```sh
pkg-config --cflags --libs libliui_core_static
pkg-config --cflags --libs libliui_ui_static
pkg-config --cflags --libs libliui_image_static
pkg-config --cflags --libs libliui_net_static
pkg-config --cflags --libs libliui_icons_static
pkg-config --cflags --libs libliui_media_core_static
pkg-config --cflags --libs libliui_media_audio_decode_static
pkg-config --cflags --libs libliui_media_player_static
pkg-config --cflags --libs libliui_media_local_static
pkg-config --cflags --libs libliui_media_audio_output_static
pkg-config --cflags --libs libliui_media_ui_static
pkg-config --cflags --libs libliui_media_providers_static
pkg-config --cflags --libs libliui_media_net_static
pkg-config --cflags --libs libliui_media_accounts_static
pkg-config --cflags --libs libliui_ui_calendar_static
pkg-config --cflags --libs libliui_ui_file_picker_static
```

`libliui_core_static.pc` 会把 `${libdir}/liblibliui_core.a`、系统依赖以及
C 调用方需要的 C++ 运行时参数放入链接命令行，因此 `CC` 也可以链接静态
归档。该文件只在 `LIBLIUI_BUILD_STATIC=ON` 的安装中存在；`libliui_core.pc`
只描述共享库。

## 5. 依赖与许可证

静态兼容性按代码来源区分：

| 代码/依赖 | 处理 |
|---|---|
| libliui 自身、Lyren 提取代码 | MIT；保留版权和 MIT 文本，可静态 |
| 通用图标、nanosvg | ISC / zlib；保留通知，可静态 |
| libunibreak | zlib/libpng；保留许可与署名，可静态 |
| libfribidi | LGPL-2.1-or-later；**保持动态** |
| ICU（libicuuc/libicui18n） | Unicode-3.0；系统动态链接 |
| libpng（可选 `libliui_image`） | libpng-2.0；系统动态链接，许可证副本见 `licenses/libpng-2.0.txt` |
| libcurl（可选 `libliui_net`） | curl；系统动态链接，许可证副本见 `licenses/curl.txt` |
| libsystemd、glibc | LGPL 体系；**保持动态** |
| Vulkan loader | 保持动态；运行时仍需要加载 Vulkan ICD |
| FreeType、Fontconfig、HarfBuzz、xkbcommon、Wayland | 默认跟随系统动态链接；许可证允许静态时应逐项保留通知 |
| 未来媒体/编解码模块 | 按各自许可证处理，不合入 MIT 核心静态归档 |

LGPL 2.1 第 6 条对静态链接要求提供可再链接的完整对应材料，或者使用满足要求的
共享库机制；这是不把 glibc/systemd 静态合并的主要法律与工程原因。相关链接见
本节末尾。

## 6. 可选模块

静态支持是**每个 target 自己的属性**，不是整个仓库的强制模式：

- 公共 `libliui_core` 与 `libliui_ui` 本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集提供静态归档；内部
  `libliui_ui_internal` 不安装；
- `libliui_image` 也提供静态归档 `libliui_image_static`，只包含模块自身对象；
- `libliui_net` 也提供静态归档 `libliui_net_static`，只包含模块自身对象；
- `libliui_icons` 也提供静态归档 `libliui_icons_static`，只包含模块自身对象；
- `libliui_media_core` 也提供静态归档 `libliui_media_core_static`，只包含模块自身对象；
- `libliui_media_audio_decode` 也提供静态归档
  `libliui_media_audio_decode_static`，只包含模块自身对象；
- 公共 `libliui_ui` 的本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集已提供 `libliui_ui_static`；后续 UI
  控件 API 扩展时沿用同一模式；
- `libliui_ui_calendar` 也提供静态归档 `libliui_ui_calendar_static`，静态
  归档依赖 `libliui_ui_static` 与 tyme；共享模块需要 tyme 静态库带 PIC；
- `libliui_ui_file_picker` 也提供静态归档
  `libliui_ui_file_picker_static`，静态归档依赖 `libliui_ui_static` 与
  系统 xkbcommon；
- 2026-12-22 核查：公开 UI 源已全部包含在 `libliui_ui_static`；仍未提供
  静态 target 的公开模块是 `libliui_agency`、`libliui_agency_atspi`、
  `libliui_agency_host`、`libliui_ui_agency`、`libliui_canvas_agency`、
  `libliui_unix`、`libliui_desktop`、`libliui_tray`；`libliui_unixd` 是服务
  可执行文件，不是库。CI 安装 smoke 当前默认覆盖 `static`、`media-static`、
  `file-picker-static`，未覆盖上述缺口（IMP-34 仍未完成）；
- 图片、网络、图标、媒体基础、音频解码、播放器、本地扫描和音频输出模块已声明支持
  静态；其余可选模块分别声明是否支持
  静态，不要求全部支持；
- 带 GPL、专有编解码器或系统服务依赖的模块不应静态并入核心归档；
- 可选模块不能各自嵌入一份 `libliui_core` 实现。

## 7. 运行时约束

核心包含进程级状态，例如图标注册表、文本/图集缓存和 Vulkan 状态。同一个进程
里不要同时链接静态版和共享版的 `libliui_core`；否则会得到两个独立的注册表和
两套状态。插件必须使用宿主实际链接的那一份核心。

静态链接的版本在升级时必须重新链接；没有共享库 SONAME 可以自动升级。公共 C
ABI 的字段追加和 `struct_size` 规则仍然适用于源码/行为兼容，但不替代重新构建。

## 8. 已验证

- `core.static_c_abi` 与 `core.static_cpp_application` 在 `static` 构建中通过；
  `ui.static_i18n_c`/`ui.static_i18n_cpp` 与
  `ui.static_theme_c`/`ui.static_theme_cpp` 与
  `ui.static_layout_c`/`ui.static_layout_cpp` 与
  `ui.static_canvas_c`/`ui.static_canvas_cpp` 与
  `ui.static_button_wayland`、`ui.static_toggle_c`/`ui.static_toggle_cpp` 与
  `ui.static_slider_c`/`ui.static_slider_cpp` 也链接 `libliui_ui_static`；
  其中 `ui.static_button_wayland` 覆盖 Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast 绘制；
  静态构建配置测试为 47/47；
- `image.static_c`/`image.static_cpp` 链接 `libliui_image_static`；开启
  `LIBLIUI_BUILD_IMAGE` 后 `image-static` 预设通过 53/53 测试；
- `net.static_http` 链接 `libliui_net_static`；开启 `LIBLIUI_BUILD_NET` 后
  `net` 预设通过 35/35、`net-static` 预设通过 51/51 测试；
- `icons.static_svg` 链接 `libliui_icons_static`；开启 `LIBLIUI_BUILD_ICONS`
  后 `icons` 预设通过 35/35、`icons-static` 预设通过 51/51 测试；
- `media.static_core` 链接 `libliui_media_core_static`；开启
  `LIBLIUI_BUILD_MEDIA` 后 `media` 预设通过 88/88、`media-static` 预设
  通过 121/121 测试；
- `media.static_audio_decode` 链接 `libliui_media_audio_decode_static`；
  `media` 预设包含该解码模块；
- `media.static_player` 链接 `libliui_media_player_static`；`media` 预设
  包含该播放器模块；
- `media.static_local` 链接 `libliui_media_local_static`；`media` 预设
  包含该本地扫描模块；
- `media.static_audio_output` 链接 `libliui_media_audio_output_static`；
  `media` 预设包含该音频输出模块；
- `media_ui.static_now_playing` 链接 `libliui_media_ui_static`；`media`
  预设包含该媒体 UI 模块；
- `media.static_providers` 链接 `libliui_media_providers_static`；`media`
  预设包含该本地 provider 模块；
- `media.static_net` 链接 `libliui_media_net_static`；`media` 预设包含该远端
  provider 模块；
- `media.static_accounts` 链接 `libliui_media_accounts_static`；`media`
  预设包含该账号注册表模块；
- `ui_calendar.static_core`/`ui_calendar.static_wayland` 链接
  `libliui_ui_calendar_static`；`calendar` 预设通过 36/36、
  `calendar-static` 预设通过 53/53 测试（需要 tyme）；Wayland 测试无会话时
  SKIP，KWin 虚拟会话手动运行为 `calendar ui: drawn`；
- `file-picker-static` 预设的共享/静态安装消费者通过；共享/静态
  `pkg-config` 直接消费 `libliui_ui_file_picker` 也编译运行通过，静态消费者
  不依赖 `liblibliui_ui_file_picker.so`/`liblibliui_ui.so`/`liblibliui_core.so`；
- 静态测试可执行文件不依赖 `liblibliui_core.so`，系统依赖仍显示在动态依赖中；
- 安装到临时前缀后，独立 CMake C 和 C++ 消费工程均链接
  `libliui::core_static` 并通过；
- pkg-config 的静态/共享消费命令均通过；
- 用 `libliui_core_static.pc` 直接编译公开 C 演示并由 `ldd` 确认不依赖
  `liblibliui_core.so`，在 KWin 虚拟 Wayland 会话中运行退出码 0；
- 默认 `LIBLIUI_BUILD_STATIC=OFF` 构建仍保持 32 项共享测试通过；
- 安装到临时前缀后，独立 CMake 消费工程链接 `libliui::ui_static` 通过，
  `ldd` 不出现 `liblibliui_ui.so`/`liblibliui_core.so`；
- 公开 `libliui_ui` 当前本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集与 `libliui_image` 有静态 target；`libliui_ui_file_picker` 也提供 `libliui_ui_file_picker_static`；
  完整控件 API 与其余可选模块的静态 target 仍待后续；`libliui_ui_calendar_static`
  的静态 pkg-config 仍要求 tyme 归档位于链接器默认搜索路径或在命令行补充 `-L`。

## 9. 限制

- 不支持完全静态可执行文件；
- 纯 C 且不启用 C++ 链接器的 CMake 工程需要额外配置，见第 3 节；
- 静态归档不支持“升级共享库即生效”，需要重新链接；
- 公开 UI 交互/无障碍层和除 `libliui_image`/`libliui_net`/`libliui_icons`/
  `libliui_media_core`/`libliui_media_audio_decode`/`libliui_media_player`/
  `libliui_media_local`/`libliui_media_audio_output`/`libliui_media_ui`
  /`libliui_media_providers`/`libliui_media_net`/`libliui_media_accounts`/
  `libliui_media_accounts_keyring`/`libliui_media_oauth`/
  `libliui_media_oauth_accounts`/
  `libliui_media_lyrics`/
  `libliui_media_playlist`/
  `libliui_media_cover`/
  `libliui_media_library`/
  `libliui_media_metadata`/
  `libliui_ui_calendar` 外的可选模块的静态
  target 尚未建立；
  当前 `libliui_ui_static` 只包含已公开的本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image API。

## 参考

- [CMakeFindDependencyMacro](https://cmake.org/cmake/help/latest/module/CMakeFindDependencyMacro.html)：静态库导出的依赖需由包配置在加载 target 前重新查找。
- [IMPORTED_LINK_INTERFACE_LANGUAGES](https://cmake.org/cmake/help/latest/prop_tgt/IMPORTED_LINK_INTERFACE_LANGUAGES.html)：C 可执行文件链接导入的 C++ 静态库时，CMake 会据此选择 C++ 链接器。
- [CMake 邮件列表：静态库私有依赖与导出 target](https://cmake.org/pipermail/cmake/2016-August/064055.html)：导入 target 需要在 config 中通过 `find_dependency` 解析。
- [GNU LGPL 2.1](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html)：第 6 条关于静态组合作品的再链接要求。
