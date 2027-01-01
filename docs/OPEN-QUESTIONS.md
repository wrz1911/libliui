# 待决定事项

本文件只保留**尚未决定**、但会影响当前实现或未来平台工作的事项。
**已定调、不再作为开放问题**的根定位与原则：AI First（人与 LLM 共同协作的世界，人提供愿望、
Agent 实现，框架做「够直接」的转换层且不规定上层用法）、「地天泰」落地四判据、Grant 是礼而非对抗防御
（框架自带三层授权原语，剩余制度交给时间验证）、实验期零兼容直接重构与「删库是迭代脚手架而非轻视数据安全」。
以上见 [`PRINCIPLES.md`](PRINCIPLES.md) §4/§9/§10 与 [`ABI-POLICY.md`](ABI-POLICY.md)；
历史决策档案见 [`history/DECISIONS.md`](history/DECISIONS.md)。

## 1. 当前仍需决定

- Agency Host / 应用组合层：`libliui_agency_host` 已统一 World、可选
  server/AT-SPI、时间推进与 UI 线程 tick（B-407/B-408）；B-464 已确认 Host
  不拥有应用事件循环、handler 安装或状态路由，应用侧状态/命令路由的进一步
  收敛仍待后续设计；
- 原生 Wayland 桌面捕获/输入：`libliui_desktop` 已落地 portal 权限会话、
  PipeWire 帧捕获、PNG/JPEG 预览、OCR、KWin 窗口与 EIS 输入，并接入
  Agency `observe.desktop`/`input.desktop`；见 [`DESKTOP.md`](DESKTOP.md)。
  其他 source 选择形状与更细粒度的运行期授权仍待定；
- 桌面免干扰：已确定不采用 root/uinput（B-489）；window source、
  `source_type`/`mapping_id` 与 EIS ready 校验已落地（B-767）；portal
  不暴露被选窗口 UUID，因此不做 KWin active-window 身份比对；
- 公共 UI 交互 API：文本编辑状态与离屏视觉布局/光标/选区几何已分别由
  `ui::TextEdit` 与 `ui::TextLayout` 覆盖（见 B-419、B-460）；多条目文档
  流的缓存、滚动、pointer hit 和跨条目选择状态已由 `ui::DocumentFlow`
  覆盖（见 B-461）；通用事件分发首版已实现（`libliui_ui_event_*`，B-464），
  B-749 已提供可选 header-only `ui::InteractionContext`（稳定 Id、指针命中、
  焦点/focus-visible、Tab 遍历、Enter/Space、默认/取消、模态/浮层焦点陷阱、
  roving）；应用/UI 仍是状态所有者，World 仍只保存快照/路由动作。特殊键位
  映射已由 B-750 的 `TextEdit::handle_key` 提供（逻辑行；软换行视觉移动
  仍由 `TextLayout`/应用负责），这个层的 C ABI 封装仍待后续决定；
  text-input-v3 的内容目的/提示、`text_change_cause`、v2 action/language/
  preedit_hint 已由 B-756 接入公共事件/状态；真实 IME 端到端（尤其
  action/cause 与 OSK）以及 P2 边界仍需验证，见
  `history/IME-RESEARCH.md` §9。当前已在 KWin 手测确认的只有基础回归、
  字段切换、preedit 范围；cause、action/language、available actions 和
  输入面板只是实现，KWin 环境下未实际测到，未验证；
- 文件选择器已决定采用公共 UI 自绘方案（B-463），不接入 XDG portal；flatpak/Document portal 授权不在当前范围；
- 默认字体、CJK 回退、字体打包和可访问性范围；
- 若未来评估 Windows：ABI 路线如何组合 Clang + libstdc++ 与 Windows SDK 26H2；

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

- **原生多模态**（含 IMP-29 桌面 DMA-BUF 捕获/传输、IMP-38 桌面音频捕获源）：
  归入未来实现，当前不承诺；见 [`MULTIMODAL.md`](MULTIMODAL.md)；
- 动态插件 ABI；
- 跨平台可访问性/屏幕阅读器；
- 图形化主题编辑器（主题文件格式、加载/保存和 token 覆盖已由
  [`THEME-FILE.md`](THEME-FILE.md) 与 B-727 落地，编辑器仍待决定）；
- 外部事件循环嵌入；
- MCP 客户端（让 Agent 使用外部 MCP 工具，作为手和脚；以后再做）；
- 更高级的图形、文本与媒体扩展。

## 3. 已明确不再讨论

Linux 唯一支持、Arch Linux rolling 基线、Wayland only、无 X11、systemd、
C++26/Clang、libstdc++、Vulkan 1.3、x86-64-v3、Light/Dark 两主题、MIT 许可、
不使用 Qt/GTK/SDL/GLFW/GLib/ImGui、不实现 MCP server、不做真实显示器
亮度/色彩仪器测量。这些都是已确定约束，不再列为开放问题。

B2 颜色管理大项已收口：tone mapping 与 color-representation 由 B-809 决定
（tone mapping 归 compositor；无 YUV 消费者时不接入 color-representation），
ICC 协议已接入但没有本轮正向 applied 证据；Material 限制由 B-810 定案
（4 纹理、256B UBO、256 slots、RGBA16F 单输出；C4 per-draw 参数暂缓）。
应用级滚动锚定、HDR 输出编码/线性工作空间、非 sRGB 源颜色空间、默认 SDR
线性工作空间与重新栅格化（B-466..B-472）已完成。详见
[`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)、
[`MATERIAL.md`](MATERIAL.md) 与 [`history/DECISIONS.md`](history/DECISIONS.md)。

托盘隐藏也已定边界：当前只声明/验证 KWin（KDE Plasma 6），其他合成器
尚未评估；接受 xdg-shell 最小化 + 激活恢复的现状（B-779），见
[`TRAY.md`](TRAY.md)。

## 4. 需要用户明确决定的延后项

以下事项涉及原则取舍、公共 ABI 或产品边界，当前不自动推进：

- **Agent 可学习性 / 转换层直接度验收标准**：是否把 Fresh-Agent 验收设为发布门槛、
  允许使用的公开材料范围、失败处理方式仍待定。讨论中形成的候选度量方法（尚未拍板为门槛）：
  让未读源码的新 Agent 只凭公开入口（`describe` + `observe.snapshot`）完成组合任务，统计其调用轨迹中
  **猜测参数、试错往返、误读状态的次数**，作为「转换层损耗」的直接指标（见 [`PRINCIPLES.md`](PRINCIPLES.md) §9.3）；
- **多会话收件箱的仲裁策略细节**：在「地天泰」多会话目标结构下（每会话固定执行槽位 + 单一收件箱），
  人在模型回合中途发新消息时默认采用「下一 step 注入（steer）」还是「立即取消当前回合并开启新回合」，
  以及定时器、外部 Agent 消息是否允许插队，属于尚未拍板的交互策略（槽位与 inbox 架构方向本身见
  [`PRINCIPLES.md`](PRINCIPLES.md) §10.3，该架构本身亦尚未实施完成）；
- **写租约的时间维度围栏（fencing）**：R11 写租约已有 `lease_epoch` 字段，但门禁主要核对 `token` 与 TTL。
  「超时只代表不再等待，不代表旧持有者已死」，是否在租约易主后对所有写请求强校验请求携带的 `epoch` ==
  当前最新 `lease_epoch`（以及人类真实输入是否递增 `lease_epoch` 使旧租约立即失效），留待实践验证后决定；
- **存储达到足够稳定后的 Schema 演进政策**：实验期「版本不符直接删库重建、不写 SQL 迁移」是架构未收敛期的
  脚手架（针对测试数据）；未来当存储系统足够稳定、开始承载需长期保留的真实用户记忆时，按何种触发条件
  正式退出「删库自由」，尚未设定时间或版本节点（见 [`PRINCIPLES.md`](PRINCIPLES.md) §10.4）。
