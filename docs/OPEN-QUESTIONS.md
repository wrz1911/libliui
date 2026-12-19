# 待决定事项

本文件只保留尚未决定、但会影响当前实现或未来平台工作的事项。已经确定的约束
见 [`DECISIONS.md`](DECISIONS.md)，当前模块和契约见
[`ARCHITECTURE.md`](ARCHITECTURE.md)。

## 1. 当前仍需决定

- Agency Host / 应用组合层：`libliui_agency_host` 已统一 World、可选
  server/AT-SPI、时间推进与 UI 线程 tick（B-407/B-408）；B-464 已确认 Host
  不拥有应用事件循环、handler 安装或状态路由，应用侧状态/命令路由的进一步
  收敛仍待后续设计；
- 授权粒度：连接级 allow/deny 之外，`session.hello` 已可按请求 capability
  裁剪（B-484）；hello 级 pending 授权队列/`next_authorization`/
  `decide_authorization` 已提供（B-558）；Notepad 用设置开关提供了最小运行期
  入口（B-559），入口现在是三档颗粒度选择（B-565），关闭会断开已有 Session
  （B-560），审批面板已做 host-only
  过滤（B-561）；Notepad 设置面板列出活跃连接并可逐个断开（B-562），逐连接
  审批与可缩减能力开关也已作为 demo 实现（B-563），并可用“记住设置”持久化
  入口选择（B-564）。其余参考应用是否接线、是否做逐连接授权持久化，由应用
  自己决定；不纳入框架标准。Host-only 只过滤 World 的 observe/act/event；
  设置/审批面板打开时 Agent 的 `input.inject` 被忽略。更强的物理输入隔离
  属于具体宿主的选择，框架不要求独立窗口、进程或 portal，也不为此定义统一
  标准。Grant 是礼，礼依靠自觉；这些技术隔离不是把 Agent 当恶意对象的
  前提，也不作为项目待办；
- 原生 Wayland 桌面捕获/输入：`libliui_desktop` 已落地 portal 权限会话、
  PipeWire 帧捕获、PNG/JPEG 预览、OCR、KWin 窗口与 EIS 输入，并接入
  Agency `observe.desktop`/`input.desktop`；见 [`DESKTOP.md`](DESKTOP.md)。
  DMA-BUF、其他 source 选择形状与更细粒度的运行期授权仍待定；
- 托盘模式：`libliui_tray` 与景关闭到托盘已落地（B-488），首版用
  xdg-shell 最小化 + 激活恢复，不保证从任务栏彻底移除；若要彻底移除，
  需要后续评估窗口重建或合成器特定路径，见 [`TRAY.md`](TRAY.md)；
- 桌面免干扰：已确定不采用 root/uinput（B-489）；window source 选择与
  焦点/`mapping_id` 校验仍待实现；
- 公共 UI 交互 API：文本编辑状态与离屏视觉布局/光标/选区几何已分别由
  `ui::TextEdit` 与 `ui::TextLayout` 覆盖（见 B-419、B-460）；多条目文档
  流的缓存、滚动、pointer hit 和跨条目选择状态已由 `ui::DocumentFlow`
  覆盖（见 B-461）；通用事件分发首版已实现（`libliui_ui_event_*`，B-464），
  但全局焦点、特殊键位映射、键盘遍历与浮层语义继续由应用/World 持有；
  后续若要把这些语义公开，需另立设计与公共 ABI 阶段；
- 文件选择器已决定采用公共 UI 自绘方案（B-463），不接入 XDG portal；flatpak/Document portal 授权不在当前范围；
- 默认字体、CJK 回退、字体打包和可访问性范围；
- B2 大项剩余：真实显示器亮度/色彩测量与
  tone mapping 和 color-representation 扩展仍待
  决定；应用级滚动锚定/深度视口局部重排（B-466）、HDR 输出编码/格式
  （B-467）、内置 HDR/宽色域窗口的线性工作空间/最终合成（B-468）、
  非 sRGB Texture/Image 源颜色空间入口（B-469）和软件层 HDR 原始输出/
  名义亮度验证（B-470）、默认 SDR 线性工作空间（B-471）与应用级重新
  栅格化策略（B-472）已完成；
- 若未来评估 Windows：ABI 路线如何组合 Clang + libstdc++ 与 Windows SDK 26H2；
- GPU stencil、Paint 的 shadow/color-matrix/glow filter、自定义顶点/UBO 的
  更多一致性和验证。

## 2. 未来平台工作（不阻塞 Linux）

### Windows

- 仅保留评估，不承诺支持、时间表、二进制或功能等价；
- 未来即使尝试移植，也可能只覆盖部分 Canvas/UI 功能，系统集成可能残缺；
- 若立项，再确定 Windows 11 26H2、Windows SDK 26H2、Clang + libstdc++ 的具体
  target/ABI 与 Win32/TSF/DirectWrite 后端路线。

### macOS

- 无限期延后，不进入当前范围；
- 当前硬基线是 libstdc++ / GNU C++26 与 Linux ABI；macOS 默认生态是 libc++，
  未来若重新评估，必须先解决工具链、ABI 与 Cocoa/MoltenVK 等系统集成问题；
- 不承诺时间表，也不改变公共 API/ABI 的基本模型。

### 延后能力

- 动态插件 ABI；
- 跨平台可访问性/屏幕阅读器；
- 用户自定义主题文件格式与主题编辑器；
- 外部事件循环嵌入；
- 更高级的图形、文本与媒体扩展。

## 3. 已明确不再讨论

Linux 唯一支持、Arch Linux rolling 基线、Wayland only、无 X11、systemd、
C++26/Clang、libstdc++、Vulkan 1.3、x86-64-v3、Light/Dark 两主题、MIT 许可、
不使用 Qt/GTK/SDL/GLFW/GLib/ImGui。这些都是已确定约束，不再列为开放问题。

## 4. 需要用户明确决定的延后项

以下事项涉及原则取舍、公共 ABI 或产品边界，当前不自动推进：

- **运行期 Grant**：为一般应用建立用户可见的 Agent/AT 授权流程，而不只是
  C ABI、开发期 grant 或 socket 权限；
- **Time replay**：`time.control` 是否仍以 replay/确定性回放为 v0 目标；
  当前实现只有 pause/step/resume/set_rate；
- **公共 ABI 增量**：Canvas 契约已有的 `arcTo`、Paint 的
  shadow/glow/color-matrix、Image wrap/mipmap、显式离屏颜色空间和 GPU
  stencil，若需要新增公共 API，必须先获得明确的 ABI 变更许可；
- **公共 C++ API 一致性**：`Path` 构造失败不可观察、`Paint` blend/filter
  flags 只能手工按位打包、Layer 的部分 C++ 接口暴露 C 枚举/结构；若补充
  工厂或类型安全 helper，也属于公共 ABI/API 追加；
- **自动投影 / 运行时覆盖**：当前由应用手工接线，B-551 只做静态清单检查；
  是否增加自动投影或运行时快照对照，仍需设计决定；
- **原生多模态**：DeepSeek 视觉/视频/音频接入和 Agent Media adapter 的
  产品范围与验证方式；
- **Agent 可学习性验收标准**：Fresh-Agent 验收是否作为发布门槛、允许的
  公开材料范围和失败处理方式。
