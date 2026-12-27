# 模块

> 状态：模块按独立增量开发；`libliui_image` 已提供 PNG 子集，媒体、网络等
> 模块按各自能力实现。模块名称和 CMake 选项保持“核心/独立模块”的边界。

## 1. 公共层、World 内核与 World 投影

公共机制由两层组成：

| 目标 | 类型 | 依赖 | 说明 |
|---|---|---|---|
| `libliui_core` | 默认必需 | Linux 平台库、Vulkan、文本库 | 平台、Canvas、文本与渲染机制；可选静态归档 |
| `libliui_ui` | 默认构建 | `libliui_core` | 即时模式 UI、布局、主题、测量与无障碍节点 |

World 与投影是独立模块，core/ui 不反向依赖它们：

| 目标 | 角色 | 依赖 | 说明 |
|---|---|---|---|
| `libliui_agency` | World 语义内核 | 内部 JSON | World / Node / Event / Command / Session / Grant / Time / JSON-RPC / 固定网格文本表面投影 |
| `libliui_ui_agency` | UI → World 投影 | `libliui_agency`、`libliui_ui` | 公共 UI 无障碍快照与动作进入 World |
| `libliui_canvas_agency` | Canvas → World 投影 | `libliui_agency`、`libliui_core` | Canvas 状态、语义对象与对象 action 进入 World |
| `libliui_agency_atspi` | World → AT-SPI 投影 | `libliui_agency`、`libliui_ui` | World 与系统无障碍树的双向语义映射（含公告转发与合并窗口） |
| `libliui_agency_host` | 应用组合根 | `libliui_agency`、`libliui_agency_atspi` | 拥有 World、可选 server 与 AT-SPI，提供 UI 线程 tick 与公告转发 |

这些投影模块不是临时接入层：它们定义 UI、Canvas 与 AT-SPI 如何参与同一个
World。宿主创建投影并负责同步、动作路由和生命周期。

## 2. 领域与可选模块

| 目标 | 内容 | 依赖/说明 |
|---|---|---|
| `libliui_image` | 图片解码/编码（当前 PNG；JPEG/WebP/GIF 待后续） | 独立 libpng 依赖；core/ui 不依赖；支持静态归档 |
| `libliui_net` | 同步 HTTP(S) 基础（当前 libcurl easy API） | 独立 libcurl 依赖；core/ui 不依赖；支持静态归档 |
| `libliui_unix` | 原生 UNIX 环境探测、能力清单、shell 执行、PTY 命令执行与持久 PTY 会话 | 首版可选模块；不依赖核心、UI、Agent；不要求 systemd；独立 C ABI |
| `libliui_unixd` | 本地 UDS 能力服务：环境探测、shell 执行、SO_PEERCRED 认证 | 可选共享服务；不依赖 UI/Agent；远程通过 SSH/PAM 转发；见 [`UNIXD.md`](UNIXD.md) |
| `libliui_desktop` | Wayland 桌面控制可选壳层：XDG portal 权限会话、PipeWire 帧捕获与 PNG/JPEG 预览、Tesseract OCR、KWin 窗口枚举/激活、libei/EIS 键鼠与触摸输入 | 依赖 systemd/sd-bus；Agent-first、portal-first；DMA-BUF/音频归入未来原生多模态方向，当前不承诺；见 [`DESKTOP.md`](DESKTOP.md) |
| `libliui_tray` | StatusNotifierItem/DBusMenu 系统托盘可选模块 | 依赖 systemd/sd-bus；不依赖 GLib/Qt；不负责窗口隐藏；见 [`TRAY.md`](TRAY.md) |
| `libliui_icons` | SVG 图标栅格化（当前 nanosvg） | 复用 vendored nanosvg；core/ui 不依赖；支持静态归档 |
| `libliui_ui_file_picker` | 自绘文件选择器（打开/保存/选择目录、路径/过滤/文件名输入、目录树、多选、键盘/IME、后台目录扫描） | 依赖 `libliui_ui` 与 XKB；不使用 XDG portal/GTK；支持静态归档 |
| `libliui_media_core` | 单曲目元数据、播放状态基础（无解码/输出/队列） | 独立 target；core/ui 不依赖；支持静态归档 |
| `libliui_media_audio_decode` | 音频文件解码（整文件 + 流式分块，当前 libsndfile） | 独立 libsndfile 依赖；core/ui 不依赖；支持静态归档 |
| `libliui_media_audio_output` | 拉取回调式 float32 音频输出 | 依赖系统 PipeWire；支持静态归档 |
| `libliui_media_player` | 队列/当前项/进度/repeat 状态机（无音频输出） | 依赖 media_core；支持静态归档 |
| `libliui_media_net` | 远端 provider JSON 搜索（基于 libcurl/net） | 依赖 media_core/net；可选；不进入 core；支持静态归档 |
| `libliui_media_accounts` | 内存账号注册表（provider/id/label/token） | 依赖 media_core；可选；不进入 core；支持静态归档 |
| `libliui_media_accounts_keyring` | 基于 libsecret 的账号 keyring 持久化 | 依赖 media_core、media_accounts 与 libsecret-1；可选；支持静态归档 |
| `libliui_media_oauth` | OAuth 2.0 PKCE S256 辅助（URL/换码/刷新） | 依赖 media_core 与 net；可选；支持静态归档 |
| `libliui_media_oauth_accounts` | OAuth token JSON 与账号注册表绑定 | 依赖 media_core、media_oauth 与 media_accounts；可选；支持静态归档 |
| `libliui_media_lyrics` | LRC 歌词解析与按时间定位 | 依赖 media_core；可选；支持静态归档 |
| `libliui_media_playlist` | M3U/M3U8 播放列表解析/格式化 | 依赖 media_core；可选；支持静态归档 |
| `libliui_media_cover` | 内嵌封面提取（TagLib PICTURE） | 依赖 media_core 与 TagLib；可选；支持静态归档 |
| `libliui_media_library` | 内存媒体库（uri 增改删查与搜索） | 依赖 media_core；可选；支持静态归档 |
| `libliui_media_metadata` | TagLib 媒体元数据读取 | 依赖 media_core 与 TagLib；可选；支持静态归档 |
| `libliui_media_providers` | 本地 provider 搜索（基于 media_local） | 依赖 media_core/media_local；保留在可选模块；支持静态归档 |
| `libliui_media_local` | 本地音频文件扫描 + TagLib 元数据 | 依赖 media_core 与系统 TagLib；支持静态归档 |
| `libliui_media_ui` | NowPlaying 卡片（公开 UI Label/Progress/Canvas） | 依赖 `libliui_ui`；不进入 GUI 核心；支持静态归档 |
| `libliui_ui_calendar` | 传统历法/黄历集成（tyme）：农历、四柱/五柱、先天候选、黄历数据与卡片 | 依赖 `libliui_ui` 与 tyme；不进入 GUI 核心；支持静态归档 |

### 计划中的可选模块

以下模块基于
[`JING.md`](JING.md) 的项目边界，尚未交付；它们都不进入 `libliui_core`：

| 目标 | 内容 | 说明 |
|---|---|---|
| `libliui_unix_plugins` | 需要结构化句柄、桌面会话等能力的原生插件 | 后续可选 |

Lyren 的音频、解码、网络和 provider 代码可以作为这些模块的来源；Lyren 的
完整播放器应用外壳仍保持独立，不用公共库的“核心”身份强行吸收。

## 3. 构建开关

常用构建开关：

```cmake
option(LIBLIUI_BUILD_UI "Build the immediate-mode UI layer" ON)
option(LIBLIUI_BUILD_STATIC "Build optional static libliui_core archive" OFF)

option(LIBLIUI_BUILD_IMAGE "Build optional PNG image module" OFF)
option(LIBLIUI_BUILD_NET "Build optional HTTP network module" OFF)
option(LIBLIUI_BUILD_UNIX "Build optional native UNIX capability module" OFF)
option(LIBLIUI_BUILD_UNIXD "Build optional libliui-unixd service" OFF)
option(LIBLIUI_BUILD_DESKTOP "Build optional Wayland desktop control module" OFF)
option(LIBLIUI_BUILD_TRAY "Build optional StatusNotifierItem tray module" OFF)
option(LIBLIUI_BUILD_ICONS "Build optional icon support" OFF)
option(LIBLIUI_BUILD_UI_FILE_PICKER "Build optional self-drawn file picker UI module" OFF)
option(LIBLIUI_BUILD_MEDIA "Build optional media core module" OFF)
option(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE "Build optional libsndfile audio decoder module" OFF)
option(LIBLIUI_BUILD_MEDIA_PLAYER "Build optional media queue/player module" OFF)
option(LIBLIUI_BUILD_MEDIA_LOCAL "Build optional TagLib local media scanner module" OFF)
option(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT "Build optional PipeWire audio output module" OFF)
option(LIBLIUI_BUILD_MEDIA_UI "Build optional media UI components module" OFF)
option(LIBLIUI_BUILD_MEDIA_PROVIDERS "Build optional local media provider module" OFF)
option(LIBLIUI_BUILD_MEDIA_NET "Build optional remote media provider module" OFF)
option(LIBLIUI_BUILD_MEDIA_ACCOUNTS "Build optional media account registry module" OFF)
option(LIBLIUI_BUILD_UI_CALENDAR "Build optional traditional calendar module (requires tyme)" OFF)
```

更细的媒体模块可以用子开关或在同一大模块下单独控制。建议预设：

| 预设 | 构建内容 |
|---|---|
| `minimal` | `libliui_core` |
| `gui` | `libliui_core` + `libliui_ui` |
| `image` | `libliui_core` + `libliui_ui` + `libliui_image`（共享） |
| `image-static` | `image` 预设并同时构建共享/静态 `core`、`ui`、`image` |
| `net` | `libliui_core` + `libliui_ui` + `libliui_net`（共享） |
| `net-static` | `net` 预设并同时构建共享/静态 `core`、`ui`、`net` |
| `icons` | `libliui_core` + `libliui_ui` + `libliui_icons`（共享） |
| `icons-static` | `icons` 预设并同时构建共享/静态 `core`、`ui`、`icons` |
| `media` | `libliui_core` + `libliui_ui` + `libliui_net` + `libliui_media_core` + `libliui_media_audio_decode` + `libliui_media_player` + `libliui_media_local` + `libliui_media_audio_output` + `libliui_media_ui` + `libliui_media_providers` + `libliui_media_net` + `libliui_media_accounts` + `libliui_media_accounts_keyring` + `libliui_media_oauth` + `libliui_media_oauth_accounts` + `libliui_media_lyrics` + `libliui_media_playlist` + `libliui_media_cover` + `libliui_media_library` + `libliui_media_metadata`（共享） |
| `media-static` | `media` 预设并同时构建共享/静态 `core`、`ui`、`net`、`media_core`、`media_audio_decode`、`media_player`、`media_local`、`media_audio_output`、`media_ui`、`media_providers`、`media_net`、`media_accounts`、`media_accounts_keyring`、`media_oauth`、`media_oauth_accounts`、`media_lyrics`、`media_playlist`、`media_cover`、`media_library`、`media_metadata` |
| `calendar` | `libliui_core` + `libliui_ui` + `libliui_ui_calendar`（共享；需要 tyme CMake 包） |
| `calendar-static` | `calendar` 预设并同时构建共享/静态 `core`、`ui`、`ui_calendar` |
| `file-picker` | `libliui_core` + `libliui_ui` + `libliui_ui_file_picker`（共享） |
| `file-picker-static` | `file-picker` 预设并同时构建共享/静态 `core`、`ui`、`ui_file_picker` |
| `everything` | 全部可选模块 |

注意：`minimal`、`gui`、`everything` 是建议形态，当前 `CMakePresets.json`
没有提供这三个预设；可用的配置预设以该文件（如 `dev`、`jing`、
`jing-release`）为准。

规则：

- 默认最小构建不拉入媒体/网络/解码器依赖；
- 关闭的模块不导出 target，也不在 core/ui 中留下 stub 符号；
- 模块依赖缺失时，只有该模块无法配置，错误信息指出缺少的依赖；
- `libliui_ui` 可关闭，只使用 `libliui_core` 的应用仍然成立；
- 可选模块之间只通过公共头连接，不能绕过接口去访问其他模块的内部实现。
- 静态链接是每个 target 的可选属性：`libliui_core`/`libliui_ui` 已有静态
  归档，`libliui_image` 也声明支持静态；其余可选模块分别声明是否支持静态，
  不要求全部支持；
- 静态归档只包含自身对象，系统依赖保持动态；带 GPL/专有编解码器或系统服务
  依赖的模块不合入 MIT 核心静态归档；
- 任何模块都不能自带一份 `libliui_core` 实现；同一进程不能混用核心的静态版
  与共享版。完整规则见 [`STATIC-LINKING.md`](STATIC-LINKING.md)。

## 4. 模块 ABI

- 所有公开模块遵循 [`ABI-POLICY.md`](ABI-POLICY.md)：C ABI + C++26 封装；
- 模块有自己的公共头目录和版本化接口；
- 模块的依赖关系写在 CMake package component 里；
- 未构建的模块不保证存在任何 ABI 符号或能力；
- 运行时可查询能力，但必须区分“编译时未包含”和“运行时环境暂时不可用”；
- 初期不做动态插件 ABI；如以后需要，必须作为独立扩展机制设计。

## 5. 许可与依赖

每个模块必须在接入前登记：

- 依赖的第三方库、版本、许可证和分发义务；
- 是否由 Lyren 源码派生、来源提交和修改内容；
- 是否随二进制分发编解码器或字体；
- 是否能安全关闭而不影响 core/ui。

媒体 provider 模块涉及第三方服务和账号接口，按各服务的授权/许可单独审计，
不把其依赖或义务扩散到 GUI 核心。

### 5.1 `libliui_image`（PNG 子集）

- 构建开关：`LIBLIUI_BUILD_IMAGE`（默认 `OFF`）；目标 `libliui_image`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_image_static`；
- 公共边界：`include/libliui/image/image.h`/`image.hpp`，C ABI 与 C++26
  `Image` 封装；支持创建/销毁、PNG 解码、PNG 编码、尺寸与预乘 RGBA8 像素访问；
- 限制：仅 PNG；单边不超过 8192、总像素不超过 32Mi；输出为预乘 RGBA8，
  编码时转回直通 alpha；不依赖 `libliui_core`/`libliui_ui`，可独立链接；
- 依赖：系统 `libpng >= 1.6`（动态链接），许可证 `libpng-2.0`，副本见
  [`licenses/libpng-2.0.txt`](../licenses/libpng-2.0.txt)；
- 源码来源：PNG 编解码与 alpha 预乘/反预乘沿用 Lyren `src/gfx/image.cpp`
  的语义，改用 libpng 简化内存 API；详见
  [`src/core/detail/LYREN-EXTRACT.md`](../src/core/detail/LYREN-EXTRACT.md)；
- 测试：`image.c`/`image.cpp`、静态链接对应测试、`image.abi_symbols`/
  `image.abi_headers`；预设 `image` 与 `image-static`；
- JPEG/WebP/GIF、裁剪/缩放/调色板与 GPU 纹理上传不在当前子集内。

### 5.2 `libliui_net`（同步 HTTP(S)）

- 构建开关：`LIBLIUI_BUILD_NET`（默认 `OFF`）；目标 `libliui_net`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_net_static`；
- 公共边界：`include/libliui/net/http.h`/`http.hpp`，C ABI
  `libliui_net_http_perform` 与 C++26 `Request`/`Response`/`perform`/`get`/
  `post`；
- 语义：同步阻塞执行；method 默认 GET；headers 为换行分隔的
  `Name: value`；timeout_ms 0 取 30000；只允许 `http,https`；
  响应返回状态码、原始 headers 与 body（均以 null 结尾，长度单独给出）；
- 依赖：系统 `libcurl >= 8.0`（动态链接），curl 许可证，副本见
  [`licenses/curl.txt`](../licenses/curl.txt)；
- 实现来源：本项目基于 libcurl easy API 的新实现，不从 Lyren 导入网络
  provider；每个请求使用独立 handle，`curl_global_init` 通过一次初始化保护，
  并设置 `CURLOPT_NOSIGNAL`；
- 限制：不提供异步事件循环、cookie 持久化、账号、重试或媒体 provider；
- 测试：`net.http`/`net.static_http`、`net.abi_symbols`/
  `net.abi_headers`；预设 `net` 与 `net-static`。

### 5.3 `libliui_icons`（SVG 栅格化）

- 构建开关：`LIBLIUI_BUILD_ICONS`（默认 `OFF`）；目标 `libliui_icons`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_icons_static`；
- 公共边界：`include/libliui/icons/svg.h`/`svg.hpp`，C ABI
  `libliui_icons_rasterize_svg`/`raster_destroy`/`result_message` 与
  C++26 `Raster`/`rasterize_svg`；
- 语义：SVG 按比例缩放并居中到调用方给定宽高，输出预乘 RGBA8；单边
  不超过 8192、总像素不超过 32Mi；不解析外部资源；
- 依赖/来源：复用已 vendored 的 `third_party/nanosvg`（zlib 风格许可，
  登记见 [`NOTICE.md`](../NOTICE.md)）；模块不从 Lyren 导入额外源码；
- 限制：当前只做栅格化，不绑定内置图标注册表，不做 SVG 动画/字体/外部
  image 引用；不依赖 `libliui_core`/`libliui_ui`；
- 测试：`icons.svg`/`icons.static_svg`、`icons.abi_symbols`/
  `icons.abi_headers`；预设 `icons` 与 `icons-static`。

### 5.4 `libliui_media_core`（媒体元数据/播放状态）

- 构建开关：`LIBLIUI_BUILD_MEDIA`（默认 `OFF`）；目标
  `libliui_media_core`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_core_static`；
- 公共边界：`include/libliui/media/core.h`/`core.hpp`，C ABI
  `libliui_media_core_session_*` 与 C++26 `Session`/`Track`/
  `PlaybackState`；
- 语义：单曲目 URI/title/artist/duration 拷贝与播放状态机
  STOPPED/PLAYING/PAUSED/ENDED；支持 play/pause/stop/finish/seek、
  position 与 duration 查询；seek 钳制到 duration，ENDED 上 seek 到中间
  位置进入 PAUSED，ENDED 上 play 从头开始；
- 依赖：无外部依赖、无解码器、无音频输出、无队列；已被
  `libliui_media_player` 使用，并为后续输出模块提供基础；
- 测试：`media.core`/`media.static_core`、`media.abi_symbols`/
  `media.abi_headers`；预设 `media` 与 `media-static`。

### 5.5 `libliui_media_audio_decode`（音频文件解码）

- 构建开关：`LIBLIUI_BUILD_MEDIA_AUDIO_DECODE`（默认 `OFF`）；目标
  `libliui_media_audio_decode`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_audio_decode_static`；
- 公共边界：`include/libliui/media/audio_decode.h`/`audio_decode.hpp`，C ABI
  `libliui_media_audio_decode_file`/`buffer_destroy`/`result_message` 与
  `libliui_media_audio_decode_stream_*`；C++26 `AudioBuffer`/
  `decode_audio_file`/`AudioStream`；
- 语义：同步解码音频文件为交错归一化 float32 PCM；输出 channels/
  sample_rate/frames/sample_count；整文件入口最多 64Mi 样本（约 256MiB
  float32）；流式入口按调用方 buffer 分块读取并支持 seek，不预分配整首 PCM；
- 依赖：系统 `libsndfile >= 1.2`（动态链接），LGPL-2.1-or-later，许可证副本
  见 [`licenses/libsndfile-COPYING.txt`](../licenses/libsndfile-COPYING.txt)；
- 限制：只做文件解码，不提供重采样、音频输出或元数据解析；流式入口仍要求
  可 seek 的本地文件，一个 stream 同一时刻只能由一个线程使用；
  `media`/`media-static` 预设同时开启本模块。
- 测试：`media.audio_decode`/`media.audio_stream_bench`/
  `media.static_audio_decode`、
  `media.audio_decode.abi_symbols`/`media.audio_decode.abi_headers`。

### 5.6 `libliui_media_player`（队列/播放状态机）

- 构建开关：`LIBLIUI_BUILD_MEDIA_PLAYER`（默认 `OFF`，要求
  `LIBLIUI_BUILD_MEDIA=ON`）；目标 `libliui_media_player`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_media_player_static`；
- 公共边界：`include/libliui/media/player.h`/`player.hpp`，C ABI
  `libliui_media_player_*` 与 C++26 `Player`/`RepeatMode`；
- 语义：在 media_core session 之上维护 track 队列拷贝、当前索引与
  repeat(off/all/one)；支持 set_queue/clear/play_index/play/pause/stop/
  finish/seek/next/previous；`finish` 按 repeat 模式推进或重播当前项；
  `next`/`previous` 在边界按 all 环绕，否则 no-op；
- 依赖：只依赖 `libliui_media_core`，无解码/输出/网络外部依赖；不提供真实
  音频输出或自动计时推进；
- 参考接线：`examples/media-pipeline/main.cpp` 把 stream、player 与 PipeWire
  output 接起来，见 [`MEDIA-PIPELINE.md`](MEDIA-PIPELINE.md)；
- 测试：`media.player`/`media.static_player`、
  `media.player.abi_symbols`/`media.player.abi_headers`。

### 5.7 `libliui_media_local`（本地媒体扫描）

- 构建开关：`LIBLIUI_BUILD_MEDIA_LOCAL`（默认 `OFF`，要求
  `LIBLIUI_BUILD_MEDIA=ON`）；目标 `libliui_media_local`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_media_local_static`；
- 公共边界：`include/libliui/media/local.h`/`local.hpp`，C ABI
  `libliui_media_local_scan`/`result_message` 与 C++26 `LocalTrack`/
  `scan_local_media`；
- 语义：按扩展名递归/非递归扫描目录，TagLib 读取 title/artist/时长；标题
  为空时回退到文件 stem；`track.uri` 为 percent-encoded `file://` URI；
  回调期间 path/track 字符串借用；
- 依赖：系统 `taglib >= 2.0`（动态链接，LGPL-2.1-only 与 MPL-1.1）；
  许可证副本见 `licenses/taglib-COPYING.*.txt`；不含解码/播放；
- 测试：`media.local`/`media.static_local`、
  `media.local.abi_symbols`/`media.local.abi_headers`。

### 5.8 `libliui_media_audio_output`（PipeWire 音频输出）

- 构建开关：`LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT`（默认 `OFF`）；目标
  `libliui_media_audio_output`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_audio_output_static`；
- 公共边界：`include/libliui/media/audio_output.h`/`audio_output.hpp`，C ABI
  `libliui_media_audio_output_*` 与 C++26 `AudioOutput`/
  `AudioOutputState`；
- 语义：PipeWire playback stream，sample rate 8000..192000、channels 1..8；
  fill 回调在 PipeWire 线程拉取交错 float32 帧（返回已填帧数，剩余由模块
  补零）；`start`/`stop` 控制 stream active；不做重采样/混音/队列；
- 依赖：系统 `libpipewire-0.3 >= 1.0`（动态链接，MIT）；许可证副本见
  `licenses/pipewire-MIT.txt`；
- 测试：`media.audio_output`/`media.static_audio_output`、
  `media.audio_output.abi_symbols`/`media.audio_output.abi_headers`；无
  PipeWire 会话时测试打印 SKIP，不作为失败。

### 5.9 `libliui_media_ui`（媒体 UI 组件）

- 构建开关：`LIBLIUI_BUILD_MEDIA_UI`（默认 `OFF`）；目标
  `libliui_media_ui`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_ui_static`；
- 公共边界：`include/libliui/media/ui.h`/`ui.hpp`，C ABI
  `libliui_media_ui_now_playing_measure`/`draw`/`result_message` 与
  C++26 `NowPlayingDesc`/`NowPlayingSize`；
- 语义：320px 宽 NowPlaying 卡片，标题 + 可选 artist + 确定进度条；
  使用公开 UI Label/Progress/Canvas；title 非空，artist 可空，progress
  钳制 [0,1]；不改内部播放器状态；
- 依赖：只依赖 `libliui_ui`；不依赖 media_core，不进入 GUI 核心；
- 测试：`media_ui.now_playing`/`media_ui.static_now_playing`、
  `media_ui.abi_symbols`/`media_ui.abi_headers`；无 Wayland 时测试 SKIP。

### 5.10 `libliui_media_providers`（本地 provider 搜索）

- 构建开关：`LIBLIUI_BUILD_MEDIA_PROVIDERS`（默认 `OFF`，要求
  `LIBLIUI_BUILD_MEDIA_LOCAL=ON`）；目标 `libliui_media_providers`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_media_providers_static`；
- 公共边界：`include/libliui/media/providers.h`/`providers.hpp`，C ABI
  `libliui_media_providers_local_search`/`result_message` 与 C++26
  `LocalProviderQuery`/`ProviderTrack`/`search_local_provider`；
- 语义：调用 media_local 扫描后，用 ASCII 大小写不敏感的 query 过滤
  title/artist/path；空 query 匹配全部；回调字符串借用；
- 依赖：`libliui_media_core` + `libliui_media_local`；不含网络、账号或
  远端 provider；
- 测试：`media.providers`/`media.static_providers`、
  `media.providers.abi_symbols`/`media.providers.abi_headers`。

### 5.11 `libliui_media_net`（远端 provider 搜索）

- 构建开关：`LIBLIUI_BUILD_MEDIA_NET`（默认 `OFF`，要求
  `LIBLIUI_BUILD_MEDIA=ON` 且 `LIBLIUI_BUILD_NET=ON`）；目标
  `libliui_media_net`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_net_static`；
- 公共边界：`include/libliui/media/net.h`/`net.hpp`，C ABI
  `libliui_media_net_search`/`result_message` 与 C++26
  `RemoteProviderQuery`/`search_remote_provider`；
- 语义：GET `endpoint`，非空 query 以 percent-encoded `q` 参数追加；可选
  headers 交给 libliui_net；响应为
  `{"tracks":[{"title":"...","artist":"...","uri":"...","duration_ms":123}]}`，
  title/uri 非空、artist 可空、duration_ms 可空；回调字符串借用；HTTP
  非 2xx 或 malformed JSON 返回 `PLATFORM`；不做账号存储/重试/分页；
- 依赖：`libliui_media_core` + `libliui_net`；共享与静态 target；静态归档
  仍要求 libcurl 等系统动态依赖；
- 测试：`media.net`/`media.static_net`、
  `media.net.abi_symbols`/`media.net.abi_headers`；预设
  `media`/`media-static` 同时开启 net 模块。

### 5.12 `libliui_media_accounts`（内存账号注册表）

- 构建开关：`LIBLIUI_BUILD_MEDIA_ACCOUNTS`（默认 `OFF`，要求
  `LIBLIUI_BUILD_MEDIA=ON`）；目标 `libliui_media_accounts`，开启
  `LIBLIUI_BUILD_STATIC` 时同时提供 `libliui_media_accounts_static`；
- 公共边界：`include/libliui/media/accounts.h`/`accounts.hpp`，C ABI
  `libliui_media_accounts_*` 与 C++26 `Account`/`Accounts`；
- 语义：内存表，id 唯一（重复 id 原位替换），provider/id/label/token
  非空；set/remove/count/get/find；get/find 字符串借用至下一次变更/
  销毁；替换/删除/销毁时尽力擦除 token；无持久化、OS keyring、OAuth、
  日志或 token 输出；
- 依赖：`libliui_media_core`；共享与静态 target；
- 测试：`media.accounts`/`media.static_accounts`、
  `media.accounts.abi_symbols`/`media.accounts.abi_headers`；预设
  `media`/`media-static` 同时开启 accounts。

### 5.13 `libliui_ui_calendar`（传统历法/黄历集成）

- 构建开关：`LIBLIUI_BUILD_UI_CALENDAR`（默认 `OFF`）；目标
  `libliui_ui_calendar`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_ui_calendar_static`；
- 公共边界：`include/libliui/ui/calendar.h`/`calendar.hpp`，C ABI
  `libliui_ui_calendar_*` 与 C++26 `SolarDateTime`/`LunarDate`/
  `BaziChart`/`AlmanacDay` 等；
- 语义：tyme4cpp 集成公历/农历、42 格公历月网格与独立农历月网格、
  四柱/五柱（含刻柱）、年上取月/日上取时/时上取刻候选、日级黄历数据与
  420px 黄历卡片；
  `compute_extra` 为九宫八卦等未来算法提供 provider 钩子，无 provider
  返回 UNSUPPORTED；
- 依赖：`libliui_ui` 与 tyme CMake 包；共享模块要求 tyme 静态库带 PIC；
  关闭开关时基础 UI 不依赖 tyme；许可证见 tyme4cpp MIT 与 ERFA
  BSD-3-Clause 副本；
- 测试：`ui_calendar.core`/`ui_calendar.static_core`、
  `ui_calendar.wayland`/`ui_calendar.static_wayland`、
  `ui_calendar.abi_symbols`/`ui_calendar.abi_headers`；预设 `calendar`/
  `calendar-static`。

### 5.14 `libliui_media_accounts_keyring`（账号 keyring 持久化）

- 构建开关：`LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING`（默认 `OFF`，要求
  `LIBLIUI_BUILD_MEDIA_ACCOUNTS=ON`）；目标
  `libliui_media_accounts_keyring`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_accounts_keyring_static`；
- 公共边界：`include/libliui/media/accounts_keyring.h`/`.hpp`，C ABI
  `libliui_media_accounts_keyring_save`/`load` 与 C++26
  `save_accounts_keyring`/`load_accounts_keyring`；
- 语义：libsecret 默认集合、`org.libliui.MediaAccount` schema；save 先清理
  本 schema 条目再写入全部账号，load 按 id 合并并返回条目数；token 作为
  keyring secret；不做 OAuth、刷新、日志或 token 输出；
- 依赖：`libliui_media_core`、`libliui_media_accounts`、libsecret-1 与
  GLib/GIO；共享与静态 target；许可证见系统 libsecret LGPL-2.1+；
- 测试：`media.accounts_keyring`/`media.static_accounts_keyring` 默认跳过，
  `LIBLIUI_TEST_KEYRING=1` 时运行；`media.accounts_keyring.abi_symbols`/
  `.abi_headers`；预设 `media`/`media-static` 同时开启 keyring。

### 5.15 `libliui_media_oauth`（OAuth 2.0 PKCE 辅助）

- 构建开关：`LIBLIUI_BUILD_MEDIA_OAUTH`（默认 `OFF`，要求 media 与 net）；
  目标 `libliui_media_oauth`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_oauth_static`；
- 公共边界：`include/libliui/media/oauth.h`/`.hpp`，C ABI
  `libliui_media_oauth_*` 与 C++26 `Pkce`/`OAuthAuthorizationRequest`/
  `OAuthCodeRequest`/`OAuthRefreshRequest`/`OAuthToken`/
  `OAuthLoopback`/`OAuthLoopbackResult`/`OAuthFlowRequest`；
- 语义：S256 PKCE verifier/challenge、authorization URL、授权码交换与
  refresh token；使用 `libliui_net` 发送 form POST；提供 127.0.0.1:0
  loopback 回调监听与 state 生成；`open_browser` 通过 `xdg-open` 启动 URL，
  `state_equal` 做常量时间比较；`run_flow` 串起 PKCE/state、loopback、授权
  URL、浏览器回调、state 校验与换码；`token_to_json`/`token_from_json`
  序列化 token；token 保存 `expires_at` 并由 `refresh_due` 判断到期；
  `discover` 按 RFC 8414 获取并校验 metadata；不做账号绑定/自动刷新；
- 安全边界：`run_flow` 校验 state 与回调错误；浏览器行为、令牌存储与刷新
  策略由调用方负责；公共客户端不应嵌入 client_secret；PKCE S256 强制；
- 依赖：`libliui_media_core`、`libliui_net`（libcurl）；共享与静态 target；
- 测试：`media.oauth`/`media.static_oauth`、`media.oauth.abi_symbols`/
  `.abi_headers`；预设 `media`/`media-static` 同时开启 oauth；
- 设计依据：RFC 7636（PKCE）与 RFC 8252（native apps）——原生应用优先
  外部浏览器 + loopback 回调 + PKCE S256，避免嵌入式 webview 与固定回调端口。

### 5.16 `libliui_media_oauth_accounts`（OAuth token 与账号绑定）

- 构建开关：`LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS`（默认 `OFF`，要求
  media_oauth 与 media_accounts）；目标 `libliui_media_oauth_accounts`，
  开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_oauth_accounts_static`；
- 公共边界：`include/libliui/media/oauth_accounts.h`/`.hpp`，C ABI
  `libliui_media_oauth_accounts_bind`/`token` 与 C++26
  `bind_oauth_account`/`oauth_token_from_account`；
- 语义：bind 将完整 token JSON 写入账号注册表的 token 字段（identity 的
  token 忽略）；token 按账号 id 读回并解析；与 accounts_keyring 组合可把
  token JSON 持久化到系统 keyring；`refresh_if_due` 按 expires_at+skew
  判断到期、刷新并回写同一账号；不做 discovery；
- 依赖：`libliui_media_core`、`libliui_media_oauth`、
  `libliui_media_accounts`；共享与静态 target；
- 测试：`media.oauth_accounts`/`media.static_oauth_accounts`、
  `media.oauth_accounts.abi_symbols`/`.abi_headers`；预设 `media`/
  `media-static` 同时开启该模块。

### 5.17 `libliui_media_lyrics`（LRC 歌词解析）

- 构建开关：`LIBLIUI_BUILD_MEDIA_LYRICS`（默认 `OFF`，要求 media）；
  目标 `libliui_media_lyrics`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_lyrics_static`；
- 公共边界：`include/libliui/media/lyrics.h`/`.hpp`，C ABI
  `libliui_media_lyrics_parse`/`destroy`/`line_at` 与 C++26
  `Lyrics`/`LyricsLine`/`parse_lyrics`；
- 语义：解析 `[mm:ss]`、`[mm:ss.xx]`、`[mm:ss.xxx]` 时间标签，一行多个
  时间标签展开为多行；解析 ti/ar/al/offset 元数据；offset 按社区语义
  正值提前（`time -= offset`，钳制到 0）；按时间排序并可二分 `line_at`；
  不做增强型逐字时间戳、翻译或自动下载；
- 依赖：`libliui_media_core`；共享与静态 target；
- 测试：`media.lyrics`/`media.static_lyrics`、
  `media.lyrics.abi_symbols`/`.abi_headers`；预设 `media`/`media-static`
  同时开启 lyrics。

### 5.18 `libliui_media_playlist`（M3U/M3U8 播放列表）

- 构建开关：`LIBLIUI_BUILD_MEDIA_PLAYLIST`（默认 `OFF`，要求 media）；
  目标 `libliui_media_playlist`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_playlist_static`；
- 公共边界：`include/libliui/media/playlist.h`/`.hpp`，C ABI
  `libliui_media_playlist_parse`/`destroy`/`format`/`text_destroy` 与
  C++26 `Playlist`/`PlaylistEntry`/`parse_playlist`/`format_playlist`；
- 语义：解析 `#EXTM3U`、`#EXTINF:<秒>,<标题>` 与路径行；其他 `#` 注释
 跳过；时长支持小数秒并换算毫秒，缺失为 -1；格式化保留 EXTINF 与路径；
  不做相对路径解析、HLS 分段或在线流处理；文件加载/保存只做 M3U 文本读写；
- 依赖：`libliui_media_core`；共享与静态 target；
- 测试：`media.playlist`/`media.static_playlist`、
  `media.playlist.abi_symbols`/`.abi_headers`；预设 `media`/`media-static`
  同时开启 playlist。
- 转换：`libliui_media_playlist_to_tracks` 生成 media_core track 数组；
  duration_ms<=0 转 0，空路径拒绝；

### 5.19 `libliui_media_cover`（内嵌封面提取）

- 构建开关：`LIBLIUI_BUILD_MEDIA_COVER`（默认 `OFF`，要求 media 与
  TagLib）；目标 `libliui_media_cover`，开启 `LIBLIUI_BUILD_STATIC` 时同时
  提供 `libliui_media_cover_static`；
- 公共边界：`include/libliui/media/cover.h`/`.hpp`，C ABI
  `libliui_media_cover_load`/`destroy` 与 C++26 `CoverArt`/`load_cover`；
- 语义：通过 TagLib `complexProperties("PICTURE")` 取首个内嵌封面，返回
  原始图片字节与 MIME/描述/图片类型；不做目录封面查找、解码或缩放；
  无封面返回 INVALID_STATE，文件不可解析返回 PLATFORM；
- 依赖：`libliui_media_core` 与 TagLib；共享与静态 target；
- 测试：`media.cover`/`media.static_cover`、
  `media.cover.abi_symbols`/`.abi_headers`；预设 `media`/`media-static`
  同时开启 cover。

### 5.20 `libliui_media_library`（内存媒体库）

- 构建开关：`LIBLIUI_BUILD_MEDIA_LIBRARY`（默认 `OFF`，要求 media）；
  目标 `libliui_media_library`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_media_library_static`；
- 公共边界：`include/libliui/media/library.h`/`.hpp`，C ABI
  `libliui_media_library_*` 与 C++26 `Library`/`LibraryEntry`；
- 语义：内存目录，uri 唯一（重复 set 原位替换），title/artist/album 可空；
  get/find/search 字符串借用至下一次变更/销毁；search 对 uri/title/artist/
  album 做 ASCII 大小写不敏感子串匹配，空 query 匹配全部；不做持久化或
  文件系统扫描；
- 依赖：`libliui_media_core`；共享与静态 target；
- 测试：`media.library`/`media.static_library`、
  `media.library.abi_symbols`/`.abi_headers`；预设 `media`/`media-static`
  同时开启 library。
- 转换：`libliui_media_library_to_tracks` 生成 media_core track 数组，
  可直接传给 player 的 set_queue；未知时长原样，空路径拒绝；

### 5.21 `libliui_media_metadata`（TagLib 元数据读取）

- 构建开关：`LIBLIUI_BUILD_MEDIA_METADATA`（默认 `OFF`，要求 media 与
  TagLib）；目标 `libliui_media_metadata`，开启 `LIBLIUI_BUILD_STATIC` 时
  同时提供 `libliui_media_metadata_static`；
- 公共边界：`include/libliui/media/metadata.h`/`.hpp`，C ABI
  `libliui_media_metadata_read`/`destroy` 与 C++26
  `MediaMetadata`/`read_metadata`；
- 语义：TagLib 读取 title/artist/album/genre/year/track 与
  duration/bitrate/sample_rate/channels；缺失标签为空字符串，缺失音频属性
  为 0；不做封面提取/标签写入；
- 依赖：`libliui_media_core` 与 TagLib；共享与静态 target；
- 测试：`media.metadata`/`media.static_metadata`、
  `media.metadata.abi_symbols`/`.abi_headers`；预设 `media`/`media-static`
  同时开启 metadata。

### 5.22 `libliui_ui_file_picker`（自绘文件选择器）

- 构建开关：`LIBLIUI_BUILD_UI_FILE_PICKER`（默认 `OFF`）；目标
  `libliui_ui_file_picker`，开启 `LIBLIUI_BUILD_STATIC` 时同时提供
  `libliui_ui_file_picker_static`；
- 公共边界：`include/libliui/ui/file_picker.h`/`.hpp`，C ABI
  `libliui_ui_file_picker_*` 与 C++26 `FilePicker`/`FilePickerOptions`/
  `FilePickerResult`；并提供 `libliui_ui_file_picker_event_target` 接入公共
  UI 通用事件分发；
- 语义：应用在窗口内提供 bounds 并转发 pointer/key/text-input；支持打开
  多选、保存、选择目录、路径输入、过滤输入、保存文件名、懒加载目录树、
  目录导航、键盘/IME 文本输入和指针选择；目录/树扫描在后台线程执行，
  `libliui_ui_file_picker_poll` 交付完成结果与 scanning 状态；结果是
  accepted/cancelled 及借用路径数组；
- 边界：异步扫描，但每个 picker 同一时刻只有一个后台 worker，旧的目录
  请求会被新请求取消；不打开独立窗口、不接管应用焦点、不提供模态遮罩或
  AT-SPI；不使用 XDG portal，不处理 flatpak Document portal 授权；原
  `libliui_portal` 目标与 `LIBLIUI_BUILD_PORTAL` 声明已删除；
- 依赖：`libliui_ui` 与 xkbcommon；共享与静态 target；测试
  `ui.file_picker`、`ui_file_picker.abi_symbols`/`.abi_headers`；
  预设 `file-picker`/`file-picker-static`。
