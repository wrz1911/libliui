# 模块

> 状态：设计草案。模块名称和 CMake 选项在实现前可以调整，但“核心/可选分离”
> 的边界不变。

## 1. 必需层与可选模块

只有两层是公共框架本体：

| 目标 | 类型 | 依赖 | 说明 |
|---|---|---|---|
| `libliui_core` | 必需 | Linux 平台库、Vulkan、文本库 | 库层；可选静态归档 |
| `libliui_ui` | 默认构建 | `libliui_core` | UI 层 |

其他全部是可选模块。核心和 UI 层不能依赖这些模块，也不能因为关闭模块而改变
公共 ABI。

## 2. 可选模块草案

| 目标 | 内容 | 依赖/说明 |
|---|---|---|
| `libliui_image` | 图片解码（PNG/JPEG/WebP/GIF 等） | 独立编解码依赖；core/ui 不依赖 |
| `libliui_icons` | SVG 图标栅格化 | 需要 nanosvg 或替代实现；可关闭 |
| `libliui_portal` | 文件选择器、桌面 portal 集成 | Linux：sd-bus / XDG portal；不强制 GTK |
| `libliui_media_core` | 媒体数据类型、播放状态基础 | 可选媒体模块的公共底层 |
| `libliui_media_audio_decode` | 音频解码器 | 编解码库按需引入；许可证待逐项核对 |
| `libliui_media_audio_output` | 音频输出 | Linux 第一版使用 PipeWire |
| `libliui_media_player` | 播放引擎、队列、进度控制 | 依赖 media_core 与解码/输出模块 |
| `libliui_media_net` | HTTP、账号和网络基础 | 可选；不进入 core |
| `libliui_media_providers` | 音乐平台 provider 适配 | 依赖 media_net/media_core；保留在可选模块 |
| `libliui_media_local` | 本地媒体库、TagLib、扫描 | 可选 |
| `libliui_media_ui` | 播放器专用 UI 组件/页面 | 依赖 `libliui_ui` + 媒体模块；不进入 GUI 核心 |

Lyren 的音频、解码、网络和 provider 代码可以作为这些模块的来源；Lyren 的
完整播放器应用外壳仍保持独立，不用公共库的“核心”身份强行吸收。

## 3. 构建开关

建议的核心开关：

```cmake
option(LIBLIUI_BUILD_UI "Build the immediate-mode UI layer" ON)
option(LIBLIUI_BUILD_STATIC "Build optional static libliui_core archive" OFF)

option(LIBLIUI_BUILD_IMAGE "Build optional image support" OFF)
option(LIBLIUI_BUILD_ICONS "Build optional icon support" OFF)
option(LIBLIUI_BUILD_PORTAL "Build optional Linux portal integration" OFF)
option(LIBLIUI_BUILD_MEDIA "Build optional media modules" OFF)
```

更细的媒体模块可以用子开关或在同一大模块下单独控制。建议预设：

| 预设 | 构建内容 |
|---|---|
| `minimal` | `libliui_core` |
| `gui` | `libliui_core` + `libliui_ui` |
| `gui-image` | 加 image/icons/portal |
| `media` | 加媒体核心、解码、输出、播放器 |
| `everything` | 全部可选模块 |

规则：

- 默认最小构建不拉入媒体/网络/解码器依赖；
- 关闭的模块不导出 target，也不在 core/ui 中留下 stub 符号；
- 模块依赖缺失时，只有该模块无法配置，错误信息指出缺少的依赖；
- `libliui_ui` 可关闭，只使用 `libliui_core` 的应用仍然成立；
- 可选模块之间只通过公共头连接，不能绕过接口去访问其他模块的内部实现。
- 静态链接是每个 target 的可选属性：目前只提供 `libliui_core` 的静态归档；
  可选模块分别声明是否支持静态，不要求全部支持；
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
