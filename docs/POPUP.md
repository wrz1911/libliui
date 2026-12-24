# 弹层窗口（xdg-popup）

状态：B-806 已落地基础协议与 C ABI，实验性公共边界。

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

## 当前边界（B-807）

- C++ `Window::create_popup` 便捷包装尚未交付。
- 菜单/InteractionContext 的外部点击关闭、Escape、焦点返回和 roving 键盘导航
  尚未接入；应用目前仍需在自己的 close/input 回调中管理这些语义。
- 本轮仅运行纯 C 参数验证和 core ABI 符号/头检查；真实 KWin/compositor 的
  翻转、层级、输入与焦点 smoke 未伪报通过，待 B-807 增加可重复验收。
