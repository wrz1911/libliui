# 弹层窗口（xdg-popup）

状态：B-806/B-807 已落地协议、C/C++ API、关闭策略与真实 KWin smoke，实验性公共边界。

## 已实现

- `libliui_core_window_create_popup` 复用现有 Window 的 Vulkan target、frame、
  输入与销毁路径，不复制第二套渲染器。
- `wl::Window` 支持 xdg_toplevel 与 xdg_popup 两种 role。popup 使用同一
  `xdg_wm_base`/`xdg_surface`，父角色可以是 toplevel 或另一个 popup。
- `libliui_core_window_popup_desc` 描述 anchor rectangle、offset 和 constraint
  adjustment。`libliui_core_window_popup_desc_init` 默认启用 X/Y flip、slide 和
  resize；实际约束区域与最终位置由 compositor 按 xdg_positioner 规则计算。
- xdg_popup.configure 保存 compositor 最终尺寸和父 surface 坐标，首帧沿用现有
  xdg_surface ACK/present 路径；`libliui_core_window_popup_position` 查询位置。
- `xdg_popup.popup_done` 进入现有 close 回调。父 Window 销毁会先递归销毁其
  popup 子层；嵌套 popup 使用同一规则。
- toplevel 标题、app-id 和 icon 路径对 popup 不解引用空 toplevel。

## C 使用示例

```c
libliui_core_window_popup_desc popup;
libliui_core_window_popup_desc_init(&popup);
popup.anchor_x = 20;
popup.anchor_y = 40;
popup.anchor_width = 120;
popup.anchor_height = 32;
popup.offset_y = 4;

libliui_core_window_desc desc = {0};
desc.struct_size = sizeof(desc);
desc.width = 240;
desc.height = 180;

libliui_core_window *menu = NULL;
libliui_result result = libliui_core_window_create_popup(
    parent, &popup, &desc, &callbacks, &menu);
```

创建和销毁必须在 application event-loop 线程执行。普通 Window 的标题、
minimize/fullscreen 等 toplevel 操作不是 popup 能力。

- B-818 参数边界：popup anchor width/height 必须严格大于 0，C/C++ 默认
  描述符使用合法 `1x1`；零/负尺寸在 Wayland 协议前返回 `INVALID_ARGUMENT`。
  `core.popup_c` 验证默认值，真实 KWin smoke 验证零宽和负高拒绝。

## B-807：C++、关闭策略与真实验收

- `Window::create_popup` / `Window::popup_position` 复用同一回调绑定 helper。
  C++ State 登记 popup 父子关系：子对象先销毁会解绑；父对象先销毁会使仍存活的
  子对象 handle 失效，避免二次 native destroy。移动构造/赋值保持 owner 正确。
- `ui::PopupController` 是宿主持有的关闭策略：父窗口 anchor 外 press 关闭，
  Escape 关闭，`popup_done` 幂等关闭；每次关闭先调用 `on_close`，再调用
  `on_restore_focus`。anchor press 保留给宿主 toggle，方向键/Home/End/Enter/
  Space 不被吞掉，继续交给 InteractionContext 做菜单导航。
- `core.popup_wayland` 在当前 KWin/Wayland 会话用 `--require-wayland` 实测：
  默认 popup configure 为 `(20,44)`；右下角约束场景为 `(280,184)`，不是未约束的
  `(280,204)`；子先销毁、父先销毁及 C++ 子句柄失效均通过。
- `ui.popup_controller` 覆盖 anchor、外部点击、Escape、popup_done 和焦点恢复
  回调。真实 compositor 的鼠标/键盘注入没有伪报；实际焦点恢复由宿主在
  `on_restore_focus` 中调用 request_activation 或恢复 InteractionContext focus。

复现命令：

```sh
cmake --build --preset jing-release --target \
  libliui_core_popup_wayland_test libliui_ui_popup_controller_test -j 4
./build-jing-release/tests/core/libliui_core_popup_wayland_test --require-wayland
ctest --test-dir build-jing-release --output-on-failure \
  -R '^(core\.popup_c|core\.popup_wayland|ui\.popup_controller)$'
```

B-819 已修正该环境假设：`core.window_state` 在 `set_shadow` 同时读取实际
 decoration，client-side 期望 margin 24、server-side 期望 0，模式未知会失败而
 不是跳过。当前 KWin `--require-wayland` 实测 `client margin=24 expected=24`，
 测试通过；历史失败不再作为 popup 缺陷或全量通过依据。
