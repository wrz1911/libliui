# v0.1 ABI/API 兼容性审计（B3）

> 归档说明（2026-12-20）：本文是 2026-12-18 的审计证据。作者（wrz）已于
> 2026-12-20 明确推翻 B-465 的 v0.1 ABI 冻结，并认定当时过早冻结是错误
> 决策；当前 ABI 为实验性，0.1.0 不构成兼容承诺。本文保留审计证据与验证
> 方法，尤其 ASan/UBSan、ABI 符号/头快照、共享/静态链接与安装消费者 smoke；
> 这些方法继续作为测试门禁保留，不因取消冻结而删减。

历史状态（2026-12-18）：审计完成；当时的 v0.1 ABI 冻结（B-465）已由作者于
2026-12-20 推翻并认定为错误决策。B-464 选择
先完成完整兼容性审计，再单独确认冻结；公共 UI 通用事件分发随后按用户确认
实现并完成增量审计。冻结后 B2 追加 DocumentFlow 滚动锚定 API 及景接入，
见第 9 节。本报告记录基线证据、发现、修复与兼容追加。

## 1. 范围与基线

- 审计对象：当前 `0.1.0` 的公共 C ABI、公共 C++26 封装、可选模块、共享/
  静态构建、安装前缀和外部消费者；
- 基线：A6 提交 `5bd7513`、B3 首轮审计提交 `ae470e6`；随后追加公共 UI 通用
  事件分发 ABI 并执行增量审计，冻结后又追加 B2 的 DocumentFlow 滚动锚定
  API。B3/B2 均未改变已有公共 C ABI 符号或结构体布局，
  `include/libliui/agency/agency.h` 仅补充输出指针所有权注释；
- 仓库当前没有历史 release tag，因此这是首个冻结前基线，不是与旧发布的
  二进制差异审计；
- 不在范围：内部 `libliui_ui_internal`/`libliui_ui_atspi`、不安装的 internal
  target、C++ 二进制 ABI、Windows/macOS；
- 交互与无障碍边界按 [PUBLIC-UI-CONTRACT.md](../PUBLIC-UI-CONTRACT.md) 和 B-464
  执行；通用事件分发首版已实现并纳入本次增量审计。

## 2. 结论

当前 `0.1.0` 公共 ABI 的兼容性审计通过：

- 119 个公共 C 头全部由 11 份头快照覆盖（事件分发加入后；首轮为 118）；
- 30 个公共共享库 target 全部有同名 `expected_*_abi.txt` 符号基线；
- 全部公共预设构建与测试通过，安装前缀上的共享/静态外部消费者通过，
  ASan/UBSan 回归通过；事件分发加入后的全矩阵与增量 ABI 测试再次通过；
- 审计发现并修复了测试预设、CMake 包组件标记、静态 pkg-config、CI/安装覆盖
  和测试泄漏等缺口（见第 6 节）；
- **未发现需要修改已有公共 C ABI 符号或结构体布局的兼容性问题**；

公共 UI 通用事件分发作为冻结前最终追加已通过增量审计；v0.1 ABI 于
2026-12-18 冻结（B-465），后续只允许追加。

## 3. 公共表面清单

- 公共 C 头：`include/libliui/*/*.h` 共 119 个，分布在 11 份
  `expected_*_abi_headers.txt` 中；新增的 `core.abi_inventory` 自动检查
  “每个公共头恰好属于一个头快照”和“每个共享库 target 都有符号基线”；
- 公共共享库：30 个 target 与 30 份时点符号清单匹配；
- 公共 C++26 头：102 个 `.hpp` 均被仓库测试/示例直接或间接包含编译；C++
  封装仍是源码级 API，不承诺跨编译器二进制 ABI（见 ABI-POLICY 第 6 节）；
- 公共 ABI 头快照与实际 C11 编译检查包括函数签名、typedef、枚举值、结构体
  大小/对齐/字段偏移和版本宏。

## 4. 构建与测试矩阵

执行命令（无 Wayland）：

```sh
env -u WAYLAND_DISPLAY -u XDG_RUNTIME_DIR \
  LIBLIUI_CI_PRESETS='dev static image image-static net net-static icons icons-static media media-static jing calendar calendar-static file-picker file-picker-static' \
  bash scripts/ci.sh
```

`calendar`/`calendar-static` 需要外部 tyme CMake 包；本轮用带 PIC 的 tyme
安装前缀重新配置后补跑。结果：

| 预设 | 测试结果 |
|---|---|
| `dev` | 99/99 |
| `static` | 87/87 |
| `image` | 76/76 |
| `image-static` | 93/93 |
| `net` | 75/75 |
| `net-static` | 91/91 |
| `icons` | 75/75 |
| `icons-static` | 91/91 |
| `media` | 128/128 |
| `media-static` | 161/161 |
| `jing` | 99/99 |
| `calendar` | 76/76 |
| `calendar-static` | 93/93 |
| `file-picker` | 75/75 |
| `file-picker-static` | 90/90 |

Sanitizer 回归（`asan`/`media-asan`，含 ASan、UBSan、LeakSanitizer）：

```sh
env -u WAYLAND_DISPLAY -u XDG_RUNTIME_DIR \
  LIBLIUI_CI_PRESETS='asan media-asan' bash scripts/ci.sh
```

| 预设 | 测试结果 |
|---|---|
| `asan` | 72/72 |
| `media-asan` | 128/128 |

另将 `LIBLIUI_BUILD_UI_FILE_PICKER=ON` 加入本地 `asan` 配置后，
`ui.event`、`ui.file_picker` 与文件选择器 ABI 测试 4/4 通过；该额外模块不
改变默认 `asan` 预设。

## 5. 安装、包配置与 pkg-config

安装烟测：

```sh
bash scripts/install_smoke.sh static media-static file-picker-static
```

三个前缀的共享/静态外部 CMake 消费者全部通过：`static` 为 3/3（shared）和
5/5（static），`media-static` 为 4/4 和 7/7，`file-picker-static` 为 4/4
和 7/7。`tests/install` 现在包含 `libliui::ui_file_picker` 的共享/静态
消费者，并断言 `libliui_ui_file_picker(_static)_FOUND` 由包配置设置。

`pkg-config` 直接消费也通过：共享和静态 `libliui_ui_file_picker` 消费者均
编译运行成功，静态消费者不依赖 `liblibliui_ui_file_picker.so` 等 libliui
共享库。

## 6. 审计发现与修复

| 发现 | 影响 | 修复 |
|---|---|---|
| `file-picker`/`file-picker-static` 缺少 `testPresets` | `ctest --preset file-picker` 不可用 | 在 `CMakePresets.json` 补齐测试预设 |
| `libliui_ui_file_picker(_static)_FOUND`、`libliui_unixd_FOUND` 未设置 | CMake 组件查询/组合消费缺少一致的 FOUND 标记 | 在 `cmake/libliuiConfig.cmake.in` 补上，并在安装消费者中断言文件选择器标记 |
| `libliui_ui_file_picker_static.pc` 使用 `-llibliui_ui_file_picker` | `pkg-config --libs` 会优先选择共享库，静态消费失败 | 改为静态归档路径，补 `-pthread -lstdc++ -lm`；手工共享/静态消费验证通过 |
| 没有跨模块的公共头/符号基线库存检查 | 新增公共头或共享目标可能漏出 ABI 快照 | 新增 `tests/core/check_abi_inventory.py` 与 `core.abi_inventory` 测试 |
| CI/安装烟测未覆盖文件选择器 | 新可选模块的测试预设和包消费没有持续回归 | 加入 `scripts/ci.sh`、`scripts/install_smoke.sh` 和 `tests/install` 消费者 |
| ASan 发现 `agency.c_abi` 在订阅后复用的 `notifications` 输出泄漏 | 测试基线在 LeakSanitizer 下失败 | 测试在每个 JSON-RPC 调用后释放并清空 `notifications`；`agency.h` 明确调用方必须将输出指针初始化为 NULL 并在复用前释放；ASan 复测通过 |
| 文档仍称公开 UI 为 draw-only、World 先拥有焦点等 | 与 A4/A7/A6 和 B-464 决策矛盾 | 更新 `PUBLIC-UI-CONTRACT.md`、`ABI-POLICY.md`、`UI-FOUNDATION.md`、`OPEN-QUESTIONS.md`、`IMPLEMENTATION-STATUS.md`、`AGENTS.md` 等 |
| ABI major 与项目 major 的包检查表述过度承诺 | 当前两者均为 0，`SameMajorVersion` 实际校验项目 major | 改为准确描述；明确未来分离 ABI major 时必须增加显式检查并重新审计 |

审计后新增的 `core.abi_inventory` 报告：

```text
ABI header inventory matches: 119 headers covered by 11 snapshots; 30 shared targets have symbol baselines
```

## 7. 剩余风险与冻结后约束

- 当前没有 v0.1 之前的发布 tag；本轮建立的是首个可对比基线，不能替代将来的
  二进制兼容性回归；
- 本机未安装 `abi-compliance-checker`/`abidiff`（libabigail）。未来发布后应保留
  旧安装前缀和导出符号/头基线，并用这些工具做跨版本对比；当前审计以仓库内
  符号/头快照、全预设构建测试和安装消费者为证据；
- `calendar`/`calendar-static` 依赖外部 tyme 包，未加入 CI 默认预设；本轮已在
  本地带 PIC 的 tyme 前缀上通过，但 CI 覆盖仍需依赖可用时补充；
- 公共 UI 通用事件分发（事件信封、目标回调、有序分发链、TextEdit/
  FilePicker 适配器）已实现并纳入本次增量审计；v0.1 ABI 于 2026-12-18
  冻结（B-465），后续新增接口只允许兼容追加。

## 8. 外部参考

- [llama.cpp PR #28579：API/ABI compatibility check](https://github.com/ggml-org/llama.cpp/pull/28579)
  总结为 API 源兼容用 `abi-compliance-checker`、ELF 二进制兼容用
  abigail-tools；对应本项目的“头快照 + 共享库符号基线 + 未来跨版本工具”分层；
- [libabigail](https://sourceware.org/libabigail/) 提供 ELF/DWARF ABI
  对比工具；本项目当前没有历史发布可对比，故留待后续发布批次。

## 9. 冻结后兼容追加：B2 滚动锚定（2026-12-18）

- 新增 `libliui_ui_document_flow_update_anchored` 与
  `libliui_ui_document_flow_clear_scroll_anchor`；未修改已有符号、结构体布局
  或头文件集合，公共 C 头仍为 119 个，共享 target 仍为 30 个；
- `ui.document_flow` 新增深度视口锚定用例：锚点上方条目保持陈旧、
  `position_at` 不触发上方测量、后台高度变化按差值调整 scroll、显式
  `clear_scroll_anchor` 后不再自动调整；C++ `DocumentFlow::update_anchored()`/
  `clear_scroll_anchor()` 同步；
- 景 `EntryViewCache` 在宽度变化时启用锚定更新，显式滚动和底部跳转清除
  锚点；`jing.ui_smoke`、`jing.agency` 与全预设回归通过（计数与第 4 节相同）；
  ASan/UBSan 仍为 `asan` 72/72、`media-asan` 128/128；
- UI 符号/头快照已追加这两个函数；B2 的 HDR GPU 色彩空间/亮度验证和其余
  重新栅格化策略仍不在本次追加范围。
- 后续 B2 HDR 输出首阶段（B-467）未新增公共符号或公共头；只调整内置
  scRGB/BT.2100 PQ/Display P3 的输出格式/编码与窗口捕获语义，公共头注释
  更新而声明快照不变；非 sRGB 纹理和线性宽色域工作空间仍待后续。
- B2 阶段二A（B-468）同样未新增公共符号或公共头；只把内置 HDR/宽色域
  窗口切换到线性 BT.2020 工作空间、RGBA16F 中间帧和最终合成，默认 SDR
  路径不变；公共头声明快照不变。

## 10. 冻结后兼容追加：B2 非 sRGB Texture/Image（2026-12-18）

- 公共 `canvas.h` 追加 `libliui_core_color_space`、
  `libliui_core_pixel_format`、`libliui_core_texture_desc` 和
  `libliui_core_canvas_create_texture_ex`；`image.h` 追加
  `libliui_core_image_desc` 和 `libliui_core_image_create_ex`；未修改已有
  符号或结构体布局，公共 C 头仍为 119 个，共享 target 仍为 30 个；
- 原有 create 函数保持 sRGB/RGBA8 语义并委托新实现；带 `struct_size`
  的描述符支持 RGBA8_UNORM/RGBA16_SFLOAT 和 SRGB、SCRGB_LINEAR、
  BT2100_PQ、DISPLAY_P3、LINEAR_BT2020；C++26 `Canvas::create_texture_ex`/
  `Image::create_ex` 同步；
- `core.abi_symbols` 与 `core.abi_headers` 已更新并通过；`core.abi_inventory`
  仍报告 119 headers/30 shared targets；GPU 用例覆盖 Display P3 Texture、
  Display P3 Image、RGBA16F 创建与非法描述符；非 sRGB 采样转换不在默认
  SDR 中保留宽色域/亮度，也不改变 `color-representation` 协议覆盖范围；
- 全 15 个公共预设通过（计数与阶段二A 后基线相同）；ASan/UBSan 为
  `asan` 72/72、`media-asan` 128/128；安装消费者烟测与
  `tests/integration/color_wayland.sh` 四模式通过；默认 SDR 的宽色域/亮度
  裁剪仍按本阶段限制记录。
- 后续 B-470 只增加内部 `Renderer::capture_next_raw` 与验证工具目标，未
  新增公共符号或公共头，公共 ABI/库存数量不变。
- 后续 B-471 将默认 SDR 窗口统一到线性 BT.2020 工作空间与最终 sRGB
  编码，只调整内部渲染路径和离屏辅助（新增内部
  `OutputColorSpace::linear_working` 与 CPU readback storage），未新增
  公共符号或公共头；
  公共 C 头仍为 119 个、共享 target 仍为 30 个。默认 8-bit 交换链格式
  与捕获输出编码不变；UI 图形回归基线随线性混合更新。
- 后续 B-472 只增加内部图标注册表版本号、Atlas 图标缓存失效与景的
  `Theme` 变化缓存清理；公共 C 头注释更新为可运行时替换图标，但未新增
  符号或头文件，公共 ABI/库存数量不变。

## 11. 冻结后兼容追加：B4 远端 unixd 文件句柄（B-473）

- `file.h` 追加 10 个 `libliui_unix_client_file_*` /
  `libliui_unix_client_directory_*` 导出函数；句柄为 `uint64_t` 且按连接
  隔离；未修改既有符号、结构体布局或枚举值，公共 C 头仍为 119 个、共享
  target 仍为 30 个；
- C++ `file.hpp` 的 `RemoteFile`/`RemoteDirectory`、`unix.hpp` 的
  `ServiceClient::native_handle()` 是源码级追加，不进入 C 符号基线；
- `unixd.protocol` 覆盖协议、C++ 封装、跨连接句柄隔离与错误映射；
  `unix.abi_symbols`/`unix.abi_headers` 已更新并通过；未改变 v0.1 冻结的
  既有 C ABI。

## 12. 冻结后兼容追加：公共窗口触摸注入（B-476）

- `window.h` 追加 `libliui_core_window_inject_touch`，与既有
  pointer/key/text_input 注入同形：校验 `struct_size`、枚举范围和有限坐标
  后调用窗口 touch 回调；未修改既有符号或结构体布局；
- C++26 `Window::inject_touch` 为源码级封装；Notepad/UI preview 的
  Agency `input.inject` 接入触摸，公共 C 头数量与共享 target 数量不变；
- `core.input_wayland` 验证公共注入的 down/move/up 序列与坐标；Notepad 用
  触摸触发帮助菜单，UI preview 用触摸移动滑块；`core.abi_symbols`/
  `core.abi_headers` 已更新并通过。


## 13. 冻结后兼容追加：Path 虚线样式（B-586）

- `libliui_core_stroke_style` 在原有前缀之后追加 `dashes`、`dash_count` 和
  `dash_offset`；旧调用方按原 `struct_size` 只包含前 20 字节时继续保持实线
  语义，新结构体大小为 40、指针字段位于 byte 24；
- 未新增公共符号或头文件，公共 C 头与共享 target 数量不变；C++ `StrokeStyle`
  追加 `std::vector<float> dashes` 与 `dash_offset` 属于源码级追加；
- `core.abi_headers` 快照更新；`core.path` 覆盖虚线/offset/奇数重复，
  `core.canvas_core_offscreen` 覆盖公共 Canvas 虚线绘制与非法数组拒绝。


## 14. 冻结后兼容追加：多 stop 渐变资源（B-587）

- 新增公共 C 头 `libliui/core/gradient.h`：不透明
  `libliui_core_gradient`、`libliui_core_gradient_stop`、
  `libliui_core_gradient_desc`，以及
  `libliui_core_gradient_create` / `libliui_core_gradient_destroy` 两个新
  符号；现有符号和结构体布局未修改；
- `libliui_core_paint` 末尾追加 `gradient_object`（byte 208，结构体
  208→216）；旧 `struct_size` 不包含该字段时继续按 `color`/`color2` 两色
  渐变工作。`image_object` 的版本判断同步改为字段级，避免追加字段后把
  旧 Image Paint 误判为未提供对象；
- 新增 C++26 `Gradient` / `GradientStop` 与
  `Paint::linear_gradient(const Gradient&, ...)` /
  `Paint::radial_gradient(const Gradient&, ...)`；C++ 源码级追加，不进入
  C 符号基线；
- C ABI 头快照与 `core.abi_symbols` 已更新；公共 C 头从 123 增至 124，
  头快照仍为 13 份、共享 target 仍为 32；`core.canvas_core_offscreen` 覆盖多 stop
  linear/radial、sRGB 非工作路径、全局 alpha、非法 stop，以及旧
  Image Paint 尺寸兼容。


## 15. 冻结后兼容追加：Conic 渐变（B-588）

- `libliui_core_paint_kind` 末尾追加 `LIBLIUI_CORE_PAINT_CONIC_GRADIENT = 6`；
  `libliui_core_paint` 末尾追加 `start_angle`（byte 216，结构体 216→224）；
  旧 `struct_size` 不包含该字段时不会读取，线性/径向和旧两色渐变保持兼容；
- 新增内部 Prim kind `mask_conic_gradient = 13`、Painter
  `mask_conic_gradient` / `mask_conic_gradient_lut` 和 shader 分支；无新增
  公共符号或公共 C 头，公共 C 头仍为 124、头快照 13 份、共享 target 32；
- `core.abi_headers` 快照更新；`core.canvas_core_offscreen` 覆盖 conic 多 stop
  的 +x/+y/-x/-y 方向、start angle 旋转、两色 conic，以及 C++ Wayland 测试中
  的 `Paint::conic_gradient` 构造；`core.abi_symbols` 不变。


## 16. 冻结后兼容追加：Path 便捷构造（B-589）

- `path.h` 追加 5 个符号：`libliui_core_path_rect`、
  `libliui_core_path_ellipse`、`libliui_core_path_circle`、
  `libliui_core_path_rounded_rect`、`libliui_core_path_arc`；没有修改既有
  函数、枚举或结构体布局，公共 C 头仍为 124、头快照 13 份、共享 target 32；
- 五个函数只生成普通 Path 命令，不新增 Prim kind 或渲染资源；C++26 `Path`
  增加同名方法属于源码级追加；
- `core.abi_headers` / `core.abi_symbols` 快照更新；`core.path` 覆盖
  rect/ellipse/circle/rounded_rect/arc 的 bounds、contains、连接/开放语义
  和非法参数；`core.abi_inventory` 仍通过。


## 17. 冻结后兼容追加：Image Paint tile 标志（B-590）

- `path.h` 新增宏 `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE`（flags bit 5），
  不增加符号，不改变 `libliui_core_paint` 的大小/布局；公共 C 头仍为 124、
  头快照 13 份、共享 target 32；
- C++26 增加 `Paint::image_tile` 与 `set_image_tile()`，属于源码级追加；
  该位只对 Image Paint 有意义，旧调用未设置时行为不变；
- `core.abi_headers` 快照更新（包含宏声明）；`core.canvas_core_offscreen`
  覆盖 image 矩形外默认透明、tile 后按 repeat Image 采样，以及
  `core.path` 的 `c_flags()` 位映射；`core.abi_symbols` 不变。


## 18. 冻结后兼容追加：组合模式扩展（B-591）

- `libliui_core_paint_blend` 与 `libliui_core_layer_blend` 末尾追加
  `DESTINATION_OVER=4`、`DESTINATION_OUT=5`、`SOURCE_ATOP=6`、`XOR=7`；
  既有枚举值和结构体布局不变；
- `path.h` 新增宏 `LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH`（flags bit 6）；
  Paint 模式 4..7 用低位 2 位加高位位编码，C++ `Paint::c_flags()` 生成，
  `to_internal_paint` 解码；Layer 直接使用枚举值。无新增 C 符号或公共头，
  公共 C 头仍为 124、头快照 13 份、共享 target 32；
- C++26 `PaintBlend` / `LayerBlend` 追加同名值，`xor` 在 C++ 中命名为
  `xor_mode`；`core.abi_headers` 快照更新；
- `core.canvas_core_offscreen` 覆盖四种 Paint 组合模式和
  destination-over Layer；`core.path` 覆盖高位 blend flag 编码；
  `core.abi_symbols` 不变。


## 19. 冻结后兼容追加：文本装饰 flags（B-592）

- `canvas.h` 追加宏 `LIBLIUI_TEXT_STYLE_STRIKETHROUGH`（bit 2）和
  `LIBLIUI_TEXT_STYLE_OVERLINE`（bit 3）；不新增符号、不改变
  `libliui_text_style`/`libliui_core_text_run` 布局；原有未知位拒绝规则保留；
- C++26 `TextStyle` 追加 `strikethrough`/`overline` 源码级字段，C++ 到 C
  flags 的映射同步更新；`libliui_core_text` 与 text-runs 的验证接受新位；
- 公共 C 头仍为 124、头快照 13 份、共享 target 32；`core.abi_headers`
  快照新增两个宏；`core.abi_symbols` 不变；
- `core.canvas_core_offscreen` 覆盖 legacy 文本与 Text 对象的
  underline/strikethrough/overline 像素；`core.text_object`/`core.path`
  与 `core.canvas_wayland` 覆盖 flags 接受与 C++ 映射。


## 20. 冻结后兼容追加：Text outline Path（B-593）

- `text.h` 追加 `libliui_core_text_outline`；函数以 `libliui_core_path *`
  作为输出参数，依赖 `path.h` 的既有不透明类型；未修改既有函数、结构体
  布局或枚举值，公共 C 头仍为 124、头快照 13 份、共享 target 32；
- C++26 `Text::outline` 为源码级追加；输出 Path 成功时整体替换、失败时
  保持原内容；颜色/位图字形返回 `LIBLIUI_RESULT_UNSUPPORTED`；
- `core.abi_headers` / `core.abi_symbols` 快照更新；`core.canvas_core_offscreen`
  覆盖轮廓几何范围、段落框内位置和可填充像素；`core.canvas_wayland` 覆盖
  C++ `Text::outline`。


## 21. 冻结后兼容追加：Layer Porter-Duff 模式（B-595）

- `layer.h` 的 `libliui_core_layer_blend` 在末尾追加 source-in/source-out、
  destination-in/destination-atop、copy（8..12）；既有枚举值、结构体布局、
  `layer_state` 字段均不变；公共 C 头仍为 124、头快照 13 份、共享 target 32；
- C++26 `LayerBlend` 同步追加源码级枚举值；`libliui_core_layer_set_blend`
  接受 0..12 并对 13 返回 INVALID_ARGUMENT；
- 这些模式只在 Layer 合成区域生效；full-content Layer 才提供 Canvas 级
  清理源外目标语义；Paint 仍只支持逐图元 0..7；
- Renderer 用固定 Vulkan blend factor 实现五种模式，并将 `info[2]` bit 13
  作为 blend 高位；连续图元分组也按完整 4 位 blend 键；
- `core.abi_headers` 快照新增 5 个 enum 值，`core.abi_symbols` 不变；
  `core.canvas_core_offscreen` 覆盖 full-canvas Layer 五个模式的中心/角点
  像素，`core.canvas_wayland` 覆盖 C++ `LayerBlend` 名称与 setter。


## 22. 冻结后兼容追加：Paint 全量 Porter-Duff（B-596）

- `path.h` 的 `libliui_core_paint_blend` 在末尾追加 source-in/source-out、
  destination-in/destination-atop、copy（8..12），并追加
  `LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2`（bit 7）；既有 enum、`libliui_core_paint`
  布局和位 0..6 语义不变；公共 C 头仍为 124、头快照 13 份、共享 target 32；
- C++26 `PaintBlend` 与 `Paint::c_flags()` 同步；C ABI 解码使用 4 位 blend
  并拒绝 >12；无新增符号；
- Paint 8..12 在没有 material 时自动走临时 full-canvas Layer，0..7 继续走
  逐图元固定混合；Layer 的 13 种模式仍只在层合成区域生效；
- `core.abi_headers` 快照新增 enum/宏；`core.path` 覆盖 C++ flags 编码；
  `core.canvas_core_offscreen` 覆盖五个 Paint 模式的中心/角点像素与未知
  blend 值拒绝。


## 23. 冻结后兼容追加：Image Paint 按轴 tile（B-597）

- `path.h` 追加 `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X`（bit 8）和
  `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y`（bit 9）；既有 `IMAGE_TILE`（bit 5）、
  `libliui_core_paint` 布局与其他 flags 语义不变；公共 C 头仍为 124、头快照
  13 份、共享 target 32；
- C++26 `Paint` 追加 `image_tile_x/y` 与 `set_image_tile_x/y()` 源码级字段/
  方法；无新增 C 符号；
- shader 对未选择轴保持裁剪并透明，tile 轴继续按 Image wrap 采样；旧两轴
  tile 行为不变；
- `core.abi_headers` 快照新增两个宏；`core.path` 覆盖 C++ flags 编码；
  `core.canvas_core_offscreen` 覆盖 x-only/y-only 的重复与非重复轴透明像素。
