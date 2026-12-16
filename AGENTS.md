# libliui 项目记忆

## 目标与硬约束

- `libliui`（离为火）是独立通用 GUI 库，两个公共层：
  `libliui_core` / `libliui_ui`，依赖只能从 UI 指向 core。
- 当前只做 Linux；Linux 完成后才处理 Windows。Windows 仅定义最低支持：
  Windows 11 26H2、Windows SDK 26H2、Clang + libstdc++。
- Linux：仅滚动发行版，当前验收基线 Arch Linux rolling；Wayland only，无 X11；
  systemd 262+（`sd-event` / `sd-bus`）；Vulkan 最低 1.3；不引入 Qt/GTK/SDL/
  GLFW/GLib/ImGui 或旧渲染回退。
- 编译基线：Clang 23+、C++26、libstdc++、x86-64-v3；公共 ABI 边界是稳定
  C ABI，C++26 封装是主要调用方式。细节以 `docs/DECISIONS.md`、
  `docs/ABI-POLICY.md`、`docs/PLATFORMS.md` 为准。
- 内置主题只有 Light=Paper、Dark=Obsidian。
- 许可证 MIT。Lyren（huxint，MIT）是架构参考和部分源码来源；已按固定提交导入
  的代码及其修改记录在 `src/core/detail/LYREN-EXTRACT.md`。之后再导入代码必须
  同时更新 `NOTICE.md`、`docs/PROVENANCE.md`，并保留版权/许可证。

## 当前实现基线

- 2026-12-16：`libliui_core` 已有可构建的 CMake 工程和第一版 C ABI：
  版本/错误、headless `Application`、sd-event + eventfd 事件循环、C++26
  RAII 封装、C ABI 符号白名单、C11/C++26 测试、安装导出（`libliui::core`）。
  外部 CMake 消费项目已验证；库目前只导出 `libliui_core_*`。
- 2026-12-16：已从本地 Lyren 提交 `f1760fbb8da774f95e0cb39ff081160d7a2abad6`
  提取 wl/gfx/text/painter 到 `src/core/detail`，用本项目自己的 sd-event
  `Loop` 驱动；`libliui_core_internal` + `libliui_wayland_text_demo` 在 KWin
  虚拟 Wayland 会话中验证了 960×600 原生窗口、Obsidian/Paper 面板和中文文本。
  提取清单与版权说明见 `src/core/detail/LYREN-EXTRACT.md`；Lyren 代码不能脱离
  `NOTICE.md`、源文件头和 MIT 许可证单独搬运。
- 尚未实现：把内部 Wayland/Vulkan/文本能力封装成公共 `libliui_core` Window/
  Canvas/Input ABI；`libliui_ui`、可选模块和 Windows 尚未开始。
- 本机检查到：Clang 23.1.7、CMake 4.5.1、systemd 262、Wayland 1.26.0、
  wayland-protocols 1.50、Vulkan 1.4 loader、LLD 23.1.7；
  KWin/glslc/wayland-scanner 可用。
- 当前 agent shell 没有 `WAYLAND_DISPLAY`；后续 Wayland 集成测试可使用
  `kwin_wayland --virtual`，但必须确认它不是 X11 回退。
- KWin 嵌套会话需要显式创建 `XDG_RUNTIME_DIR`；本次验证用
  `dbus-run-session` + `kwin_wayland --virtual --width 1200 --height 900`。
  KWin 虚拟输出不支持 `grim` 的 screencopy，改用会话内 `spectacle -b -n -o`
  截图；演示自带的 `--capture FILE.ppm` 通过 Vulkan 交换链回读，已验证 960×600。
- Clang 23 + `-std=c++26` + libstdc++ + `-march=x86-64-v3` 的本机探针可编译
  并运行 `std::expected`。

## 调研经验（2026-12-16）

### Wayland 事件循环

- 来源：[Weston commit 2ac57773 — clients: make main event loop more robust](https://gitlab.freedesktop.org/pq/weston/-/commit/2ac57773164061128b2addfd2ae8e208c06d60a1)、
  [winit issue #4183 搜索摘要](https://github.com/rust-windowing/winit/issues/4183)。
- 结论：Wayland 主循环必须认真处理 `wl_display_prepare_read()` /
  `wl_display_read_events()` / `wl_display_cancel_read()` 的配对；默认队列非空
  时 prepare_read 会失败，必须先分发 Wayland 事件和其产生的 deferred 任务，否则
  可能死锁或漏事件。准备进入阻塞前再 prepare_read、收到 fd 事件后 read。
- 对本项目：下一步把 `sd-event` 与 Wayland fd 集成时，不能只在 `sd-event` 的
  io 回调里简单 `wl_display_dispatch()`；需要按 canonical 顺序安排
  dispatch_pending → prepare_read → 阻塞 → read/cancel，并在 `sd-event` 回调
  中处理 deferred 任务。当前 headless 实现用 eventfd 仅处理跨线程 post/stop，
  不涉及此路径；Wayland 后端必须单独验证。

### 结构体版本化

- 来源：[Designing Datastructures for Longevity — Microsoft Learn](https://learn.microsoft.com/en-us/archive/blogs/jonwis/desiging-datastructures-for-longevity)
  （2026-12-16 读取；原文标题拼写为 "Desiging"）。
- 结论：跨独立编译单元共享的结构体，如果会在发布后增长，必须从第一版就带
  size/version 或字段有效位；只知道旧结构大小的调用方不能读取新字段。
- 对本项目：`struct_size` 必须放在每个公共选项/描述结构体开头；只读取调用方
  声明大小覆盖的字段；字段只追加、不重排。用 C 和 C++ 分别编译测试公共头，
  并保留 ABI 基线，与 `docs/ABI-POLICY.md` 一致。

## 构建方式（初步）

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

CMake 会拒绝非 Linux、非 x86-64-v3、非 Clang 23+、非 C++26 或非 libstdc++ 的
配置。
