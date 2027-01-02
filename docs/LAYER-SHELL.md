# Layer-shell 窗口契约

> 状态：现行契约（core 窗口角色，基于 `wlr-layer-shell`）。
>
> 本文只定义窗口角色机制，不规定浮层、工具栏或桌面歌词的具体视觉形态；样式由应用持有。

## 1. 定位与模型

- layer-shell 窗口是与 xdg-toplevel、xdg-popup 并列的第三种 `libliui_core_window` 窗口角色：
  创建后得到的是普通 `libliui_core_window` 句柄，共享现有窗口的帧回调、渲染目标、指针/键盘/焦点、
  文本输入与生命周期机制。
- 协议由 `Application` 在 Wayland 显示初始化时绑定（版本上限 4）；不创建 Qt/GTK 或 X11 回退窗口。
- 窗口内部无 xdg_surface / xdg_toplevel / xdg_popup 角色对象，无 CSD 装饰与阴影边距（`margin() == 0`）。
- 应用拥有的状态负责决定窗口语义；框架不自动创建 layer 窗口、不猜测输入法或桌面组件配置。
- 显示器枚举与几何：`libliui_core_application_output_count`、`output_name`（原声明于 `color.h`）
  与 `libliui_core_application_get_output_info`（`application.h`）提供公开输出列表、名称与逻辑几何
  （`x`/`y` 为全局逻辑坐标，`width`/`height` 为逻辑宽高）；C++ 封装对应 `Application::output_count()`、
  `output_name(index)`、`output_geometry(index)`。调用方可按 `output_geometry` 选择包含全局锚点的输出，
  把 `output_name` 与该输出的局部边距（全局坐标减去该输出 `x`/`y`）一起传给 layer 窗口，实现多显示器下的精确定位。
  layer margin 是相对于所属输出的逻辑像素坐标，不是全局桌面坐标。

## 2. 公共入口

C ABI（`libliui/core/window.h`）：

- 枚举 `libliui_core_layer_role`：`BACKGROUND = 0`、`BOTTOM = 1`、`TOP = 2`、`OVERLAY = 3`（与协议枚举值一致）。
- 枚举 `libliui_core_layer_anchor` 位掩码：`TOP = 1`、`BOTTOM = 2`、`LEFT = 4`、`RIGHT = 8`。
- 枚举 `libliui_core_layer_keyboard_interactivity`：`NONE = 0`、`EXCLUSIVE = 1`、`ON_DEMAND = 2`。
- 结构 `libliui_core_layer_window_desc`：
  - `struct_size`：调用方填 `sizeof(libliui_core_layer_window_desc)`；
  - `layer`：层角色；
  - `anchors`：锚点位掩码，0 表示交给合成器定位；
  - `margin_top`、`margin_right`、`margin_bottom`、`margin_left`：逻辑像素边距，按 top/right/bottom/left 顺序传给协议；
  - `exclusive_zone`：逻辑像素独占区；`-1` 表示既不保留也不避让空间；
  - `keyboard_interactivity`：键盘交互模式；
  - `name_space` / `name_space_length`：layer-shell 的 namespace/scope，UTF-8，NULL 或长度 0 默认 `"libliui"`；
  - `output_name` / `output_name_length`：目标 `wl_output` 的 name（如 `"DP-1"`），NULL 或长度 0 由合成器选择。
- `libliui_core_layer_window_desc_init`：默认 `layer = TOP`、`keyboard_interactivity = NONE`，其余字段 0/NULL。
- `libliui_core_window_create_layer(application, layer_desc, desc, callbacks, out)`：
  - `desc` 为普通 `libliui_core_window_desc`：`width`/`height` 指定初始请求逻辑尺寸（必须均大于 0）；
    `desc->title` 被忽略（layer surface 没有窗口标题概念）。
  - 创建成功后行为与 `libliui_core_window_create` 一致：返回后 `raw->ready` 已置位并调度首帧渲染。

C++26 封装（`libliui/core/window.hpp`）：`Window::LayerOptions` 与
`Window::create_layer(application, layer, options, callbacks)`，返回 `std::expected<Window, Error>`，RAII 拥有句柄。

## 3. 生命周期、线程与尺寸语义

- 线程与所有权规则与 `libliui_core_window_create` 完全一致：必须在 Application 的 owner（事件循环）线程、
  应用运行期且不在该窗口自身的回调内部销毁；不支持跨线程创建。Headless `Application` 返回 `UNSUPPORTED`。
- 配置确认：收到 layer `configure` 时，core 立即调用 `zwlr_layer_surface_v1_ack_configure`，
  再按协议宽高（参数为 0 的轴保持当前请求尺寸）更新内部逻辑尺寸、置 `geometry_dirty_` 并触发 state/绘制；
  首帧在 configure 完成后才提交 buffer，保证 buffer 尺寸与已 ack 的配置一致。
- 尺寸变更：调用 `libliui_core_window_set_size(window, width, height)`（width/height > 0）：
  - core 记录新的请求尺寸、调用协议 `set_size` 并 commit 触发合成器 configure；
  - 在合成器返回 configure 前，`get_state` 与绘制仍使用上一次已配置尺寸；收到 configure 后更新为新尺寸并重绘；
  - 合成器通过 configure 返回非零宽高时以合成器建议为准，否则沿客户端请求尺寸。
- 关闭事件：合成器发送 layer `closed` 时触发 `libliui_core_window_callbacks.close`（与 xdg close 回调相同）；
  若应用未设置 `close` 回调，沿用默认行为请求停止 Application。
- 查询状态：`libliui_core_window_get_state` 返回当前宽高、`scale`，不置 `CLIENT_SIDE_DECORATIONS`、
  `MAXIMIZED`、`FULLSCREEN`、`ACTIVATED`、`TILED` 位。

## 4. 支持与不支持的窗口操作

| 操作 | layer 窗口行为 |
|---|---|
| `request_frame`、`capture_next`、`capture_next_async` | 支持 |
| `set_transparent`、背景模糊与圆角模糊半径 | 支持（无阴影边距，模糊区域即内容区） |
| 颜色模式 / ICC 等色彩管理接口 | 与普通窗口一致 |
| 指针、键盘、焦点、触摸、text-input、剪贴板、拖放、指针约束回调与 `inject_*` | 支持，走与普通窗口相同的回调路径 |
| `set_title` / `set_app_id` | `LIBLIUI_RESULT_UNSUPPORTED`（身份由 `name_space` 表达，无 xdg 标题栏） |
| `set_min_size` / `set_shadow` / `set_decoration_mode` | `LIBLIUI_RESULT_UNSUPPORTED` |
| `minimize` / `toggle_maximize` / `move` / `resize` / `show_menu` / `set_fullscreen` | `LIBLIUI_RESULT_UNSUPPORTED` |
| `request_activation` | `LIBLIUI_RESULT_UNSUPPORTED` |
| 图标设置（`set_icon_name` / `set_icon_pixels`） | `LIBLIUI_RESULT_UNSUPPORTED`（无 xdg_toplevel） |
| `popup_position` | `LIBLIUI_RESULT_INVALID_STATE` |

## 5. 参数校验与错误条件

- `LIBLIUI_RESULT_INVALID_ARGUMENT`：
  - 输出指针 `out`、application、`layer_desc`、`desc` 为 NULL，`struct_size` 小于结构大小；
  - `desc->width == 0` 或 `desc->height == 0` 或超出 `int32_t` 正数范围；
  - `layer` 超出 0..3、`anchors` 含未知位、`keyboard_interactivity` 超出 0..2；
  - `name_space` / `output_name` 在指针为 NULL 时长度非 0、长度超过 256 字节或含内嵌 NUL 字节；
  - `output_name` 非空但当前 `Application` 未枚举到同名 `wl_output`；
  - `callbacks` 非空且 `struct_size` 小于基础回调字段结束偏移。
- `LIBLIUI_RESULT_UNSUPPORTED`：
  - 非 Wayland 后端（如 headless `Application`）或合成器未提供 `wlr-layer-shell`；
  - 请求 `LIBLIUI_CORE_LAYER_KEYBOARD_ON_DEMAND` 且 `wlr-layer-shell` 绑定版本低于 4
    （`ON_DEMAND` 自协议 v4 引入；不静默降级为其它键盘模式）。
- `LIBLIUI_RESULT_INVALID_STATE`：非 owner 线程调用或 Application 已结束。
- 协议缺失时不退回 X11、不创建伪装成 layer 的普通窗口。

## 6. 使用约定（给输入法或浮层类应用）

- 不需要键盘焦点的浮动工具栏（如输入法 V 模式）建议：
  `layer = OVERLAY`、`keyboard_interactivity = NONE`、`exclusive_zone = -1`、
  显式设置 `anchors` 与 `margin_*`，并设置清晰的 `name_space` 便于诊断与合成器规则识别。
- 设置或编辑界面是普通 xdg-toplevel 窗口（`Window::create`），不应使用 layer 角色。

## 7. ABI 与测试

- 本次只新增类型与 2 个导出符号（`libliui_core_layer_window_desc_init`、
  `libliui_core_window_create_layer`），未修改既有公共结构布局或函数签名，因此 `libliui_core` 的
  `SOVERSION` 保持 0；已同步更新 `tests/core/expected_core_abi.txt`、
  `tests/core/expected_core_abi_headers.txt` 与 `docs/LLM-API-INDEX.md`。
- 功能测试：`core.layer_shell_wayland`（在独立虚拟 KWin 沙箱中验证默认描述、参数拒绝、尺寸、
  不支持操作、子实例销毁隔离、指针注入、渲染捕获与 `set_size` 重配置）；`core.c_abi` 覆盖 headless 与空指针分支。
- 公开 Windows 应用程序（Notepad / 输入法窗口）把自身关心的可见性、模式等状态投影到各自的 World 节点后，
  可用 LAP（`scripts/lap`）观察和驱动，不在 core 中为测试伪造节点。
