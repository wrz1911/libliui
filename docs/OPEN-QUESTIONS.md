# 待补充与待确认

本文件记录“目标已定，但实现前仍需要补齐或确认”的事项。回答后应把结果写入
[`DECISIONS.md`](DECISIONS.md)，不要只留在讨论记录里。

## A. 开始写实现前必须补齐

1. **公共 API 清单**
   - `libliui_core` / `libliui_ui` 的最小公共函数、句柄和结构体清单；
   - C++26 封装类名和方法名；
   - 是否确认命名前缀 `libliui_core_*` / `libliui_ui_*` 以及
     `libliui::core` / `libliui::ui` 命名空间。

2. **ABI 具体规则**
   - 错误码清单、错误字符串的生命周期和所有权；
   - 字符串/数组返回值的生命周期；
   - 回调注册/注销方式、回调执行线程、窗口销毁时的回调保证；
   - 跨线程任务投递 API；
   - 是否在 ABI 中携带 `abi_version` 或仅用 `struct_size`。

3. **Vulkan 最低版本**
   - 采用 Lyren 已使用的 Vulkan 1.3 现代特性集，还是把最低 API 要求提高到 1.4；
   - 相应的功能探测、错误信息和 Windows 驱动验收方式。

4. **Linux 协议与版本基线**
   - 确认 systemd 262+、Wayland client 1.26+、wayland-protocols 1.50+；
   - 明确哪些 Wayland 协议是硬要求，哪些是可选扩展；
   - 确认 `text-input-v3`、`fractional-scale`、`xdg-decoration` 等缺失时的行为。

5. **事件循环**
   - Linux 是否由 libliui 独占 `sd-event`，还是支持调用方注入已有事件循环；
   - 是否从一开始提供 `post_to_main_thread` 之类的跨线程接口。

6. **主题最终取值**
   - 完整语义 token 列表；
   - Light/Dark 各取哪些 Lyren 现有色板作为初稿；
   - 哪些视觉项（阴影、圆角、字号基准）也属于内置主题。

7. **首个模块集合和开关**
   - 确认 `libliui_core` / `libliui_ui` 的默认构建关系；
   - 确认第 1 批可选模块的顺序（image/icons、portal、媒体核心、播放器、网络等）；
   - 模块的 CMake target、开关与预设命名。

8. **Lyren 提取基线**
   - 固定一个上游或本地 fork 提交作为提取基线；
   - 列出首批要导入的文件、需要删除的应用耦合和保留的版权头；
   - 确认哪些模块先不移植。

9. **Windows 的运行时最低版本**
   - SDK 26H2 已定；确认运行时是 Windows 11 26H2+，还是仅 Windows 11+；
   - 确认 Windows 实现延后的明确触发条件。

10. **Windows C++ 标准库实现**
    - `clang-cl` 默认仍需 MSVC STL/UCRT；确认是采用这条路线，还是要求
      Clang + libc++；后者需要单独验证构建、第三方库兼容和分发；
    - 该选择不得影响 C ABI，但在实现前必须确定工具链。

11. **许可**
    - 当前文档按 MIT 写入 `LICENSE`；
    - 若新库不打算继续使用 MIT，需要在导入任何 Lyren 或第三方代码前确认。

## B. 可以在实现过程中确定

- 单窗口还是多窗口的 v0.1 行为；模态框始终用窗口内覆盖层还是另开窗口；
- Linux 自有 CSD 与 `xdg-decoration` 服务的默认/覆盖策略；
- 文件选择器优先使用 XDG portal 还是自绘文件选择器；
- 默认字体族、CJK 回退策略和字体打包方式；
- 图像格式默认集合与图标栅格化依赖；
- 可访问性（AT-SPI 等）是否进入 1.0，以及即时模式语义树如何建立；
- 触摸/数位板/触控笔的优先级；
- 是否提供外部事件循环嵌入、截图/录像等工具接口；
- 发行包、symbol visibility、static/shared 库策略；
- 是否建立 CI、ABI 对比工具和截图基准存储方式。

## C. 明确延后

- Windows 11 / Clang-cl / SDK 26H2 后端实现与验证；
- macOS Cocoa + MoltenVK；
- X11（永久不支持）；
- 动态插件 ABI；
- 第三方 provider 接口的正式稳定性和账号/密钥托管方案。
