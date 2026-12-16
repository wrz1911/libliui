# 待补充与实现清单
本文件只保留**尚未冻结、但属于实现阶段或未来平台工作**的事项。已经确定的
用户约束和 Agent 决定见 [`DECISIONS.md`](DECISIONS.md)，不再在这里重复询问。

## 1. Agent 在实现中补齐（已授权）

这些事项不需要用户逐项回答，由 Agent 按“清晰、可读、可维护、可扩展”的原则
决定，并在对应头文件、设计文档和提交里记录：

- 第一批公共函数/结构体/句柄的完整清单和头文件命名（版本、错误、Application、
  Window、Canvas、输入事件和文本输入状态已有初版；公开剪贴板回调、完整
  Canvas 接口和 `libliui_ui` 公共 API/ABI 仍待实现）；
- C ABI 错误码、错误字符串生命周期、回调注册/注销语义和线程约束；
- 公共结构体字段的最终大小、版本宏和兼容性测试方式；
- 由 Paper/Obsidian 基础色派生出的交互态、焦点、选中、阴影、scrim 和
  disabled token；
- v0.1 的窗口模型（单窗口/多窗口）、装饰模式和模态框的具体策略；
- 文件选择器采用 XDG portal 还是自绘方案；
- 默认字体、CJK 回退、字体打包和可访问性范围；
- 可选模块的实现顺序、CMake target/选项/预设；首批内部提取提交已固定在
  `LYREN-EXTRACT.md`，后续导入继续按模块登记；
- OSS 许可清单、第三方依赖清单、ABI baseline、离屏/真实 Wayland 测试和发布流程。
- 公开剪贴板/cursor 回调、完整 Canvas 绘制接口；渲染器初始化路径中仍有部分
  `gfx::check` 会中止进程，后续逐步显式返回 Vulkan 错误。
- `libliui_ui` 公共 API 的具体固化程度、通用 shortcut/本地化、图标注册 API
  与 UI 层 Wayland 运行时测试。

## 2. 未来平台工作（不阻塞 Linux）

### Windows

- 最低支持已定义为 Windows 11 26H2、Windows SDK 26H2；低于 26H2 不支持、
  不测试；
- 编译器要求 Clang，标准库要求 libstdc++；
- 仍待确定的是具体 Windows target/ABI 路线，特别是如何把 **Clang + libstdc++**
  与 **Windows SDK 26H2** 组合（通常意味着 MinGW-w64/GNU ABI 路线而非
  `clang-cl` + MSVC STL）；必须在开始 Windows 后端前解决；
- Windows 后端、Win32/TSF/DirectWrite 接入和验证，都等 Linux 核心/UI 完成后
  再开始；在此之前只保留平台接口和设计基线。

### macOS

- 未来评估 Cocoa + MoltenVK；
- 当前不实现、不承诺时间表，也不改变公共 API/ABI 的基本模型。

### 延后能力

- 动态插件 ABI；
- 跨平台可访问性/屏幕阅读器；
- 用户自定义主题文件格式与主题编辑器；
- 外部事件循环嵌入；
- 更高级的图形/文本/媒体扩展。

## 3. 已明确不再讨论

以下已经决定，不进入待办清单：Linux 第一、Arch rolling 基线、Wayland only/
无 X11、systemd 优先、C++26/Clang 强制、libstdc++、Vulkan 1.3、x86-64-v3、
Light/Dark 两主题、模块化、MIT 许可、Windows 26H2 最低支持和不使用
Qt/GTK/SDL/GLFW/GLib/ImGui。
