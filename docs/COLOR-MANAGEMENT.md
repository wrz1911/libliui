# HDR 与宽色域窗口图像描述

## 1. 当前范围

`libliui_core` 提供一个最小的 Wayland color-management 公开子集：为窗口内容
设置 **图像描述（image description）**，让 compositor 知道 surface 像素的
颜色编码。当前支持：

| `libliui_core_color_mode` | 像素含义 |
|---|---|
| `LIBLIUI_CORE_COLOR_MODE_DEFAULT` | 清除显式图像描述，由 compositor 按默认 sRGB 语义处理 |
| `LIBLIUI_CORE_COLOR_MODE_SCRGB_LINEAR` | Windows-scRGB：sRGB primaries/white、extended-linear；1.0 约对应 80 cd/m²，最大 125 约对应 10k cd/m² |
| `LIBLIUI_CORE_COLOR_MODE_BT2100_PQ` | Windows-BT.2100：BT.2020 primaries/white、ST.2084 PQ |
| `LIBLIUI_CORE_COLOR_MODE_DISPLAY_P3` | Display P3 primaries/white、gamma 2.2（parametric image description） |

公开入口：

```c
libliui_result libliui_core_window_set_color_mode(
    libliui_core_window *window,
    libliui_core_color_mode mode);
```

C++26 封装为 `libliui::core::Window::set_color_mode(ColorMode)`，颜色状态通过
`Window::Callbacks::color` 的 `ColorEvent` 回报；C ABI 通过追加的
`color`/`color_userdata` 回调字段回报
`libliui_core_color_event{struct_size, mode, type, cause}`。

自定义参数化描述通过
`libliui_core_window_set_color_description(window, desc)` 设置：
`desc` 使用 named primaries + named transfer，可选通过
`LIBLIUI_CORE_COLOR_DESCRIPTION_FLAG_LUMINANCES` 附加 primary color volume
的 min/max/reference luminance；异步结果回报
`ColorEvent.mode == LIBLIUI_CORE_COLOR_MODE_CUSTOM`。C++26 封装为
`Window::set_color_description(ColorDescription)`。

## 2. 协议与异步语义

- 依赖 `wp_color_manager_v1` v3；SCRGB/BT.2100 需要 compositor 广告的
  `windows_scrgb`/`windows_bt2100` 特性；Display P3 需要 `parametric` 特性、
  `display_p3` named primaries 与 `gamma22` named transfer。缺少 manager 或
  所需特性时 `set_color_mode` 返回 `LIBLIUI_RESULT_UNSUPPORTED`，不创建非法
  协议对象；
- 通过 `create_windows_scrgb` / `create_windows_bt2100` 或
  `create_parametric_creator`（Display P3，set_primaries_named 与
  set_tf_named）创建 `wp_image_description_v1`；监听 `ready2` 与 `failed`，
  ready 后调用
  `wp_color_management_surface_v1.set_image_description(..., perceptual)`；
- 自定义描述同样使用 parametric creator，额外检查 named primaries/transfer
  支持位，以及 `set_luminances` feature 后才发送 luminance 请求；
- ICC 描述通过 `libliui_core_window_set_color_icc` 请求：检查
  `icc_v2_v4` feature 后，把 profile 写入 memfd，使用
  `create_icc_creator`/`set_icc_file` 创建 image description；成功路径
  依赖 compositor 的 ICC 支持与 profile 合法性；
- `set_image_description` 与 render intent 是双缓冲状态，下一次 surface commit
  （窗口呈现）生效；core 在 `APPLIED` 事件时安排一次窗口呈现；
- 公开回调只报告图像描述已经 ready 并提交给 surface，不声称 compositor 已完成
  tone mapping、色调变换或显示器实际输出；
- `DEFAULT` 清除图像描述并同步回报 `APPLIED`；HDR 模式为异步回报。
  `FAILED` 的 `cause` 来自 `wp_image_description_v1.failed`。

## 3. 输出图像描述查询

`libliui_core_application_output_count` / `output_name` 提供输出枚举；
`libliui_core_application_query_output_color` 异步查询指定索引输出的当前
`wp_color_management_output_v1` image description：

- 获取 image description 后监听 `ready2`/`failed`，ready 时调用
  `wp_image_description_v1.get_information`，收集 `primaries`/
  `primaries_named`/`tf_power`/`tf_named`/`luminances`/`target_*`/`icc_file`
  并回调 `libliui_core_output_color_event`；
- `fields` 位标明可用字段；`primaries`/`target_primaries` 为 R/G/B/W 的
  CIE 1931 xy ×1e6；transfer/luminance 单位按字段名记录；
- 每个 application 同一时间只允许一个 pending output color query；
  `output_name` 仅在对应 callback 期间有效；callback 在事件循环线程执行；
- C++26 封装为 `Application::output_count`/`output_name`/
  `query_output_color`，`OutputColorEvent` 的 `output_name` 为拥有字符串。

## 4. Preferred color feedback

`libliui_core_window_query_preferred_color` 查询窗口 surface 的 compositor
preferred image description：

- 通过 `wp_color_manager_v1.get_surface_feedback` 创建
  `wp_color_management_surface_feedback_v1`，调用 `get_preferred`，监听
  image description `ready2`/`failed` 并解析 `get_information` 字段；
- 回调 `libliui_core_preferred_color_event`（字段与 output color event
  相同，但不含 output_index/output_name）；每个窗口同时只允许一个 pending
  query；window 销毁时取消，不交付回调；
- C++26 封装为 `Window::query_preferred_color` 与
  `PreferredColorEvent`；回调在事件循环线程执行，事件对象只在回调期间有效。

## 5. 验证

`tests/integration/color_wayland.sh build` 在 KWin 6.8.4 虚拟会话中依次运行
`--mode scrgb`、`--mode bt2100`、`--mode display-p3` 与 `--mode custom`：

- 观察结果：`color mode=1 type=0 cause=0`、`color mode=2 type=0 cause=0`、
  `color mode=3 type=0 cause=0`、`color mode=4 type=0 cause=0`，即 Windows-scRGB、
  Windows-BT.2100、Display P3 与 custom image description 都 ready 并回报
  `APPLIED`；
- KWin 虚拟会话的 `wp_color_manager_v1` 版本为 3，广告特性包括
  parametric、set_primaries、set_luminances、windows_scrgb、windows_bt2100；
- KWin 6.8.4 的 named primaries 为 1..10、named transfer 为 2/11/5/1/13/14；
  Display P3 使用 named primaries 9 + gamma22 (2)，没有使用未广告的 sRGB
  transfer；
- 该测试不注册进 CTest，也不会改变 CTest 计数。

`tests/integration/color_output_wayland.sh build` 验证输出查询：KWin 虚拟
输出 `Virtual-0` 返回 `output color ready=1 cause=0 fields=0x1f7
primaries=1 transfer=2`，即 READY 且含 named primaries、xy primaries、
transfer named、luminances 与 target 字段。

`tests/integration/color_preferred_wayland.sh build` 验证 preferred
feedback：KWin 窗口返回 `preferred color ready=1 cause=0 fields=0x1f7
primaries=1 transfer=2`。

`tests/integration/color_icc_wayland.sh build` 验证 ICC API 在当前 KWin
6.8.4 的行为：KWin 未广告 `icc_v2_v4`，`set_color_icc` 返回
`UNSUPPORTED`，测试输出
`SKIP: compositor does not advertise icc_v2_v4 (ICC success path unverified)`。
成功创建/失败回调路径标记为未验证，待支持 ICC 的 compositor。

真实 Plasma/KWin 6.8.4 会话验证（2026-12-17）：AOC DP-3 支持 10bpc、
BT.2020 与 HDR static metadata。临时执行
`kscreen-doctor output.DP-3.wcg.enable output.DP-3.hdr.enable` 后，
`libliui_color_e2e_test --mode scrgb|bt2100|display-p3|custom
--require-wayland` 四种描述均输出 `color mode=1..4 type=0 cause=0` 并返回
applied；`libliui_color_output_e2e_test` 与
`libliui_preferred_color_e2e_test` 返回 `fields=0x1f7 primaries=6 transfer=2`。
测试后执行 `output.DP-3.hdr.disable output.DP-3.wcg.disable` 恢复
SDR/WCG 关闭。真实 KWin 仍不广告 `icc_v2_v4`。

ICC 成功路径在 Weston 15.0.1 上验证（2026-12-17）：Weston 以 Wayland backend
嵌套在真实 KWin 会话上，使用 GL renderer、lcms color manager 与
`weston.ini` 的 `[core] color-management=true`；客户端提供有效的 588 字节
sRGB ICC profile，调用公开 `Window::set_color_icc` 后回调
`color mode=5 type=0 cause=0`，测试输出 `ICC e2e: applied`。为兼容严格
compositor，Vulkan 交换链在支持时使用 `VK_COLOR_SPACE_PASS_THROUGH_EXT`，
由 Wayland 图像描述独占表面颜色管理，避免 Mesa WSI 重复创建
`wp_color_management_surface_v1`。Weston 的 color manager v1 通过已兼容的
`ready` 事件回报。

## 6. GPU 输出色彩空间与统一线性工作空间（B2 阶段一/二A/二C，2026-12-18）

此前 `set_color_mode` 只提交图像描述，GPU 交换链固定为 8-bit UNORM 且
shader 始终输出 sRGB 编码，HDR/宽色域模式的像素含义与图像描述不一致。
B2 阶段一补齐了 sRGB 工作空间下的输出编码；阶段二A 先为内置
HDR/宽色域窗口启用线性 BT.2020 工作空间；阶段二C 再把默认 SDR
窗口统一到同一线性工作空间。当前行为：

- 所有窗口使用 **线性 BT.2020 工作空间**（预乘 alpha，
  1.0 = 203 cd/m² 参考白），为每个交换链槽位准备 RGBA16F 中间帧目标；
  `ui.frag` 把图元颜色和带源颜色空间的图像/纹理样本转换到工作空间，
  图层与 material 中间结果保持工作空间，最后通过最终合成分支输出；
- `SCRGB_LINEAR`、`BT2100_PQ` 和
  `DISPLAY_P3` 选择 `VK_FORMAT_R16G16B16A16_SFLOAT` 交换链格式
  （`VK_COLOR_SPACE_PASS_THROUGH_EXT`，图像描述仍由
  `wp_color_management_surface_v1` 设置），最终合成编码到
  scRGB（线性 sRGB × 2.5375）、BT.2100 PQ（线性 BT.2020 × 203/10000）或
  Display P3（线性 P3 + gamma 2.2）；
- `DEFAULT` 和 `CUSTOM`/`ICC` 仍使用 8-bit sRGB 交换链，最终合成将线性
  BT.2020 编码回 sRGB；`CUSTOM`/`ICC` 仍只设置图像描述，不自动变换
  Canvas 内容；
- 窗口当前已应用的 color mode 在每次渲染时映射到对应路径；`APPLIED`
  回调仍触发一帧重绘；
- 新增公开 `libliui_core_image_create_ex` 与
  `libliui_core_canvas_create_texture_ex`（及 C++
  `Image::create_ex`/`Canvas::create_texture_ex`）：接受预乘 RGBA8/RGBA16F
  以及 SRGB、SCRGB_LINEAR、BT2100_PQ、DISPLAY_P3、LINEAR_BT2020 源颜色
  空间。采样时转换到统一线性 BT.2020 工作空间；最终 sRGB 目标再编码并
  裁剪超出 SDR 的部分，HDR/宽色域目标保留工作空间范围；
  `libliui_core_image_create`/`...create_texture` 保持 sRGB/RGBA8 快捷语义；
- 非默认内置模式的窗口捕获会按同一逆变换转换回 SDR sRGB 的预乘 BGRA8；
  默认/SDR 8-bit 目标的最终输出已经是 sRGB 编码，捕获路径不做逆变换；
  参考白与输出模式相同（HDR 为 203 cd/m²）；
- 阶段限制：切换 color mode 时复用应用持有的
  图层/material 结果需要应用自行失效或重建（其内容属于旧工作空间），
  material 自定义 shader 在所有路径收到线性工作空间数据；
  `libliui_core_material_set_texture` 绑定的 Image 在 material shader 内
  不会自动应用本阶段的新源颜色空间转换，材质 shader 需自行处理；
  `CUSTOM`/`ICC`、tone mapping 和 color-representation 扩展尚未接入。
  若 WSI 不提供
  `R16G16B16A16_SFLOAT` + `PASS_THROUGH_EXT`，renderer 会记录错误并回退
  sRGB 路径；若中间帧目标分配失败，则该帧回退为直接输出编码路径。

验证入口：

- `tests/integration/color_wayland.sh` 在 KWin 虚拟会话中对 scrgb、bt2100、
  display-p3 和 custom 设置颜色描述，并在 `APPLIED` 后捕获 0.25 灰色背景
  上的 0.5 sRGB 灰色纹理，再叠加 0.5 alpha 黑色，检查线性工作空间中的
  纹理转换、线性混合以及最终 sRGB 输出；四种模式的中心期望一致为约
  92（此前 custom 的旧 sRGB 路径为 64）；本轮四种模式均通过；
- `tests/integration/hdr_raw_wayland.sh` 在 KWin 虚拟会话中运行内部验证
  工具，对 scrgb/bt2100/display-p3 的白色与 0.5 灰色读取实际 RGBA16F
  交换链原始像素，校验格式、编码值与名义亮度（白色 203 cd/m²、灰色约
  43.45 cd/m²）；
- `tests/core/test_color_pipeline.cpp` 校验 sRGB/scRGB/BT.2100/Display P3
  的正逆转换、203 cd/m² 参考白，以及 sRGB↔线性 BT.2020 工作空间转换；
  GPU 侧在 `core.canvas_core_offscreen` 的 Wayland 用例中检查 sRGB、线性
  scRGB、PQ 与 P3 的 sRGB 工作/线性工作 shader 输出及预乘 alpha，并校验
  Display P3 Texture/Image 的源颜色空间转换与 RGBA16F 纹理创建。
  默认 SDR 的 offscreen 辅助现在也以线性工作空间混合并在 CPU 侧编码
  sRGB；UI 图形回归基线已按新基线更新。

## 7. 未覆盖

- tone mapping；真实显示器的亮度/色彩测量明确不做（B-585；无测量设备，
  以软件层的原始输出逐像素与名义亮度校验和用户实际观察为准，软件校验由
  `libliui_hdr_raw_verify_test` 覆盖）；
- color-representation 扩展集成；

因此长期目标中的 HDR 项已完成“窗口内容图像描述与 compositor 接受”、
“输出图像描述查询/窗口 preferred feedback/自定义参数化 image
description/ICC 创建 API”、统一线性 BT.2020 工作空间（所有窗口）、
RGBA16F 中间帧和最终合成子集；真实 HDR/宽色域
显示器会话与 Weston ICC 成功路径均已验证，色彩精确/亮度测量、tone
mapping 和 color-representation 扩展仍标记未验证；其中真实显示器亮度/
色彩测量已明确不做（B-585）。
