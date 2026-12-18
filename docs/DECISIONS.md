# 决策记录

> 说明：本文是 libliui 的决策记录，包含项目演进过程中的历史表述（如早期的
> “改造期”“桥接层”等）。当前模块拓扑与术语以
> [`ARCHITECTURE.md`](ARCHITECTURE.md) 和 [`README.md`](README.md) 为准。

本文件记录已经确定的高层决定。来源分为：

- **用户**：用户明确给出的项目约束；
- **Agent（用户授权）**：用户授权 Agent 按“清晰、可读、可维护、可扩展”的原则决定；
- **继承**：Lyren 原作者已经采用的架构决定，`libliui` 沿用并保留归属。

Lyren 来源和具体文件依据见 [`PROVENANCE.md`](PROVENANCE.md)；仍需在实现阶段
补齐的细节见 [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)。本文件不再把已确定的
事项列成待确认问题。

## 1. 用户决定

| ID | 决定 | 来源 |
|---|---|---|
| A-01 | 项目名 `libliui`（离为火），是独立的通用 GUI 库，不是某个应用的内部模块 | 用户 |
| A-02 | Linux 是当前唯一的一等平台；Linux 完成前不实现、不验证 Windows 后端；Windows 只先定义最低支持 | 用户 |
| A-03 | Linux 支持范围仅为滚动发行版，当前唯一验收基线为 Arch Linux rolling；非滚动发行版不支持 | 用户 |
| A-04 | Linux 只支持原生 Wayland；完全不要 X11，不提供 X11/XWayland 或其它窗口系统回退 | 用户 |
| A-05 | Linux 直接采用本机当前基线的最新 Wayland、systemd、Vulkan 技术；不回退旧框架、旧系统组件或旧事件循环 | 用户 |
| A-06 | C++26 是强制语言基线；不维护 C++20/23 回退 | 用户 |
| A-07 | 编译器唯一基线为 Clang 23+：Linux 用 `clang++`；Windows 将来也用 Clang；不以 GCC/MSVC 编译器为基线 | 用户 |
| A-08 | C++ 标准库使用 libstdc++（Linux 当前使用；Windows 未来也按 libstdc++ 方向） | 用户 |
| A-09 | Vulkan 最低版本为 1.3，沿用现代特性基线；不保留旧式渲染路径，不要求 1.4 | 用户 |
| A-10 | CPU 基线为 x86-64-v3；低于该微架构的 CPU 直接放弃支持。实现时应充分利用 x86-64-v3 及更高可用特性，不保留旧 CPU 的运行时回退 | 用户 |
| A-11 | Windows 最低支持定义为 Windows 11 26H2、Windows SDK 26H2；低于 26H2 不支持、不测试。Windows 当前不实现，只把最低支持写清楚 | 用户 |
| A-12 | macOS 暂不做，只预留平台后端接口 | 用户 |
| A-13 | 框架分为库层 `libliui_core` 与 UI 层 `libliui_ui`；依赖只能从 UI 指向库 | 用户 |
| A-14 | UI 采用即时模式；只有应用、窗口、事件循环等资源使用保留对象 | 用户 + Lyren 既有方向 |
| A-15 | 内置主题只保留 Light、Dark 两套；Light 取 Lyren 默认亮色 Paper，Dark 取 Lyren 默认暗色 Obsidian；不内置其它配色 | 用户（配色对由 Agent 选取） |
| A-16 | 从开始就模块化：媒体、播放器、网络等作为可选模块，可编译也可不编译 | 用户 |
| A-17 | 不引入 Qt、GTK、SDL、GLFW、GLib、ImGui 等外部 UI/窗口框架；不保留旧框架支持 | 用户 |
| A-18 | 先写文档并写清对 Lyren 原作者决定的引用；后续每次引用/导入都记录来源、版权和许可证，不私下使用。现已按已记录的提交导入部分源码（见 B-11） | 用户 |
| A-19 | 许可证采用 MIT；Lyren 原作者的版权和许可证继续保留 | 用户 |
| A-20 | 未来的奇门原生 App 是该库的第一个实验性应用；Lyren 是架构参考和可选媒体模块来源 | 用户 |
| A-21 | 开发方式采用事件驱动、需求型：保留可扩展基础能力，依据真实 issue/PR 和奇门 App 的使用缺口增量扩展；功能进入核心前必须通用化 | 用户 |
| A-22 | 在公开 UI API 变复杂之前，先把原生 GUI 基础做稳：HiDPI/分数缩放、非重叠布局与碰撞检测、自适应/响应式布局、控件不挤在一起；并补尺寸约束、溢出、最小命中目标、焦点/输入一致性等基础。基础稳定且真实需求明确后再冻结公开 UI ABI | 用户（2026-12-16） |
| A-23 | 静态链接作为可选构建能力：适合的项目核心代码可提供静态归档；系统依赖和许可证/运行时不合适的模块保持动态或独立构建；不承诺完全静态可执行文件，但核心静态支持不能缺失 | 用户（2026-12-16） |
| A-24 | 方向重构：libliui 定位为 Vulkan 原生图像与交互框架，不是 Qt/GTK 式预设控件库；World 为本体，Canvas（像）与 Agency（义）为同级两扇门；现有默认控件降为迁移期参考套件；后续工程重点是 Canvas 可扩展绘图能力 | 用户（2026-12-17） |
| A-25 | Agent 友好与无障碍统一为 Agency：同一 World、AT/Agent 两种 Profile；协议原生、不依赖系统无障碍；系统 AT 是可选兼容投影；开发期完全开放，运行期以用户授权为准 | 用户（2026-12-17） |
| A-26 | Canvas 完备性以三个闭包定义：表达闭包、扩展闭包、Agent 可学习闭包；新对象模型为 Canvas/Path/Paint/Layer/Image/Text/Material；Material/自定义 GPU 管线为正式目标；旧函数保留兼容包装 | 用户（2026-12-17） |
| A-27 | README 只承担项目入口、身份与阅读地图；技术指标、实现盘点与测试命令迁入文档目录 | 用户（2026-12-17） |
| A-28 | 旧核心原地改造，不另起炉灶：现有 `libliui_core` / `libliui_ui` 不抛弃，继续作为工程本体，World/Canvas/Agency 通过原地改造和增量模块落地；现有控件、Notepad、奇门、UI 预览是首批真实应用与验收载体，不是待绕开的兼容包袱；仍不以 Notepad 为唯一设计中心 | 用户（2026-12-17）澄清；补充/修订 A-24 中“旧默认控件降为参考套件”的弃置含义 |
| A-29 | 快速 UI 元素层参考 HeroUI v3 的组合/渐进式披露、语义变体、样式与行为分离、Agent 友好文档经验；只做设计参考，不移植其代码、React/Tailwind/CSS、React context 或组件树；现有 UI 继续作为真实应用与验收载体 | 用户（2026-12-17）要求调研 hero3（HeroUI v3）；详见 docs/history/UI-ELEMENT-REFERENCE-2026.md；A-28 |
| A-30 | 开发期允许为架构自洽进行公共头路径和模块命名的破坏性调整；当前文档统一为现在时的架构 / 契约 / 模块叙事，历史路线图、长期清单、调研与逐轮记录统一归档 | 用户（2026-12-17）确认；B-406 |
| A-31 | 平台定位与 `yinpanqimen-qt` 一致并收紧：Linux（Arch rolling、Wayland、systemd、Vulkan、C++26/libstdc++、x86-64-v3）是唯一支持目标与硬基线；Windows 仅保留评估，不承诺支持、时间表、二进制或功能等价，未来即使探索也可能只有残缺的 UI/Canvas 移植；macOS 无限期延后，当前 libstdc++/GNU C++26 基线与 macOS libc++ 生态不一致 | 用户（2026-12-18）明确；补充/收紧 A-02、A-11、A-12 的对外表述 |
| A-32 | 景定位为随 libliui 共同成长、持续开发、可验证的真实应用段与当前落地窗口，是离火烧出的真实投影；不是 demo 或第二产品线，景专属界面/业务保留在应用层，通用需求回灌 libliui。README 以“离为火，坎为水；景是离火投影”为叙事，吸收前期 `yinpanqimen-qt` 的规则可验证、许愿式编程、硬平台基线与中文文档观，项目长期优先添薪、打地基 | 用户（2026-12-18）；README/PRINCIPLES/JING 同步 |

## 2. Agent 决定（用户已授权）

| ID | 决定 | 说明 |
|---|---|---|
| B-01 | 公共二进制边界采用稳定 C ABI，C++26 封装作为主要调用方式；两个公共层分别导出 `libliui_core_*` / `libliui_ui_*` C ABI，命名空间为 `libliui::core` / `libliui::ui` | 细节见 [`ABI-POLICY.md`](ABI-POLICY.md)、[`API-STYLE.md`](API-STYLE.md) |
| B-02 | 公共 ABI 使用不透明句柄、`struct_size`/版本化结构体、回调 + `user_data`、UTF-8 `(指针, 长度)`、固定宽度类型和只追加扩展；不把 STL 类型或虚表放进 C ABI | 细节见 ABI 策略 |
| B-03 | Linux 事件循环由 libliui 自己持有 systemd `sd-event`，D-Bus 使用 `sd-bus`；v0.1 不提供调用方注入外部事件循环，后续如需嵌入作为扩展接口追加 | 不阻塞扩展性；简单实现优先 |
| B-04 | 主题模型使用语义 token，Light/Dark 的原始色值分别取 Paper/Obsidian；不把封面取色、歌词/舞台配色或 TOML 主题加载放进 core；其余派生 token 在实现时补齐 | 见 [`THEMING.md`](THEMING.md) |
| B-05 | 工具链和构建基线：Clang 23+、C++26、CMake 4.x、Ninja、LLD；默认编译目标为 x86-64-v3 | 仅作为开发基线，不增加旧编译器路径 |
| B-06 | 模块 target/选项/预设采用 [`MODULES.md`](MODULES.md) 中的结构；UI 默认构建，可选模块默认关闭；v0.1 不做动态插件 ABI | 模块边界可扩展 |
| B-07 | Vulkan 1.3 的具体基线沿用 Lyren 已验证的现代特性（dynamic rendering、synchronization2、descriptor indexing、BDA 等）；1.4 特性以后仅作为可选增强 | 对应 A-09 |
| B-08 | 首个实现阶段只用 Linux；Windows 仅在文档中定义基线，等 Linux 完成后再立项实现和测试 | 对应 A-02、A-11 |
| B-09 | 公开 API/ABI 的具体函数清单、错误码、字符串生命周期、回调线程模型等由 Agent 按本文档规则在头文件冻结时决定并记录，不阻塞当前设计 | 用户已授权 |
| B-10 | 第一版已实现公共 API 取 `libliui_core_*`：版本、错误字符串、headless `Application` 的 create/destroy/run/stop/post；C++26 封装为 `libliui::core::Application`；共享库符号白名单只导出 `libliui_core_*`；Wayland 枚举保留但当前返回不支持 | 初版实现，后续按 ABI 规则只追加 |
| B-11 | 阶段 1 内部实现固定从 Lyren 提交 `f1760fbb8da774f95e0cb39ff081160d7a2abad6` 提取 wl/gfx/text/painter；事件循环不沿用原实现，改用本项目 sd-event `Loop`；所有提取文件保留版权/来源头，清单进入 `LYREN-EXTRACT.md` 和 `NOTICE.md` | 公共 Window/Canvas 封装见 B-12 |
| B-12 | 阶段 1 公开 API 加入 Window/Canvas C ABI 和 `libliui::core::Window`/`Canvas` C++26 封装；帧回调内的 Canvas 仅本次回调有效；`close` 为空时关闭请求停止应用；公开输入/IME/剪贴板回调后续追加 | 退出条件已满足；公开输入等仍为后续扩展 |
| B-13 | 阶段 2 先以内部静态目标 `libliui_ui_internal` 迁移 Lyren 可复用的即时模式 UI、控件、动画、文本编辑、帧调度与通用主题；只保留 Paper/Obsidian 两套内置主题和通用图标集；应用 i18n 词库、shortcut 动作表、音乐专属部分不导入；公开 `libliui_ui` API 与 core 输入接口按需求继续补齐 | 需求驱动开发；先恢复完整能力再稳定公共边界 |
| B-14 | 公共 Window 回调表追加指针/键盘/焦点/IME 回调；旧调用方按 `struct_size` 前缀兼容；输入事件使用 `struct_size` 版本化结构，指针坐标为窗口内容逻辑坐标，`set_text_input` 接受内容坐标并复制周围文本 | 阶段 2 前置输入/IME 基础 |
| B-15 | 公共 cursor API 按窗口生效；剪贴板采用窗口级异步 paste 事件，不返回悬空回调；copy 要求有效输入 serial 和 data device；`Clipboard::set_text` 的内部返回值用于公共错误语义 | 将剪贴板纳入输入生命周期管理 |
| B-16 | 图标系统增加进程级、线程安全的运行时注册表；公开 `register_icon`/`unregister_icon` 和 Canvas 图标绘制；注册名覆盖内置通用图标，已栅格化缓存不自动失效 | 为按需求增加应用图标保留扩展点 |
| B-17 | 原作者的 UI 功能先完整迁入内部通用实现并通过预览/输入测试；先完成 HiDPI、非重叠/碰撞检测、自适应布局等基础，之后等奇门 App、issue 或 PR 提出真实需求，再冻结公开 `libliui_ui` C ABI/C++ API。当前公开 C/C++ 边界为 core 的窗口、Canvas、输入/IME、cursor、剪贴板和图标机制 | A-21、A-22；先基础后公共 UI 边界 |
| B-18 | UI 基础第一批：内部 `layout::flow` 提供非重叠行/列流式布局、自动换行、min/max 约束、grow/shrink、padding/gap、溢出标志；测试覆盖碰撞检测、1x–2x 像素吸附，KWin 真实 1.5x 分数缩放验证通过 | A-22；先把基础做稳 |
| B-19 | 新增内容测量基础（`ui::Size`、`measure::text/wrapped_text/button`、`Ui::measure_*`）；布局从调用方硬编码尺寸逐步转向控件测量尺寸。先实现单行/换行文本与按钮的第一批测量，完整约束感知 Measure/Arrange 后续补 | 用户确认只关注最基础能力；测量是自适应/命中目标/文本溢出的根 |
| B-20 | 测量回调接入布局：`layout::MeasuredItem`、`flow_measured`、`grid_measured`；flow 传 padding 后内容盒，grid 传 cell 宽高；无回调时保持静态 `Item` 语义。当前只做一次性测量，remeasure/完整约束传播后续补 | 把内容测量与已有非重叠布局连成一条基础链路 |
| B-21 | 控件测量扩展：芯片/图标按钮/文本域；文本域按宽度换行测高；文本框/文本域的行高比例与 padding 进入 Theme token，绘制与测量共用 | 控件尺寸从硬编码走向内容和主题共同决定 |
| B-22 | 焦点基础第一版：base layer 焦点登记；Tab/Shift-Tab 顺序循环、方向键几何导航、Enter/Space 合成激活、指针聚焦和通用焦点环；文本控件保留自定义焦点环，模态/浮层仍走自己的焦点逻辑 | 先让通用控件可键盘操作，再补焦点陷阱/滑块/离屏清理 |
| B-23 | 输入状态第一版：平台未提供 double_click 时，Ui 以 0.4s 时间窗和 6 逻辑像素位置阈值检测左键双击；保留平台标记，右键不自动双击；不改变输入坐标与控件命中语义 | 让已有双击选词路径可达，并建立多击状态基础 |
| B-24 | 文本 grapheme 第一版：引入系统 libunibreak 7（zlib/libpng）实现 UAX #29 grapheme cluster 边界，TextEdit 移动/删除按 grapheme；鼠标吸附、完整 UAX #14/bidi 和缓存后续补 | 修复组合/emoji 被码点拆开的问题，并保留许可证记录 |
| B-25 | grapheme 命中/选词扩展：点击位置吸附最近 grapheme 边界、select_word 扩展完整 grapheme；未处理 bidi 行断、三击与分段缓存 | 让 grapheme 基础贯穿编辑输入路径 |
| B-26 | 公共 Window 生命周期第一批：state 快照/回调、get_state、set_min_size、set_size、最小化/最大化/全屏；回调表状态字段只追加；移除窗口默认 720×480 最小尺寸 | 让 runtime DPI/窗口变化成为公开契约；具体 UI 重排后续接 |
| B-27 | 焦点系统收尾：模态打开保存/关闭恢复 base 焦点；完全 clip 裁剪的停靠点不进入焦点链；自动滚动到焦点项与浮层陷阱后续补 | 避免焦点落入不可见控件并保持模态关闭后的键盘连续性 |
| B-28 | 多击输入第二批：Ui 生成 1–3 click count，三击在单行全选、多行选当前显示行；保留平台提供计数；指针捕获/触控后续补 | 让文本选择具备桌面常见的多击语义 |
| B-29 | focus/activation 补 slider 键盘：Tab 聚焦、方向键调整、Shift 细调、Home/End 端点；后续补 radiogroup/roving focus 与浮层陷阱 | 补齐通用控件的键盘可达性 |
| B-30 | 焦点与滚动联动：滚动容器内离屏停靠点保留在焦点链，焦点进入时按视口调整滚动偏移；非滚动完全裁剪停靠点仍过滤；嵌套滚动和持久清理后续补 | 让键盘焦点能到达滚动内容并自动可见 |
| B-31 | 核心可选静态链接：`LIBLIUI_BUILD_STATIC` 默认关闭；内部核心改为对象库，共享与静态 core 复用对象；静态归档自包含项目代码，系统库保持动态；安装 `libliui::core_static` 与 `libliui_core_static.pc`，包配置重建 pkg-config 依赖；C 消费方需 C++ 链接器/运行时；同进程禁止混用静态与共享核心 | 对应用户 A-23；详见 [`STATIC-LINKING.md`](STATIC-LINKING.md) |
| B-32 | 嵌套滚动焦点自动滚动：Focusable 记录完整滚动栈；聚焦时从最内层到最外层逐层调整偏移，并同步更新焦点项在祖先滚动容器中的位置；滚轮/触摸在嵌套容器间的传播另行验证 | 让键盘焦点能到达嵌套滚动内容；A-22/B-17 基础项 |
| B-33 | flow 完整二次测量：grow/shrink/换行后的最终主轴尺寸传回纯测量回调重算交叉轴（行传宽度、列传高度）；grid 仍按 cell 宽度测量一次，行高约束传播后续补 | 解决单行压缩文本高度不更新的约束断点；A-22/B-17 基础项 |
| B-34 | 焦点可见性与焦点环 token：Ui 暴露 focus_visible()/focus_visible(id)；Theme 增加 focus_ring、focus_ring_width、focus_ring_offset，通用焦点环使用 token；部分裁剪细节仍留待滚动/浮层处理 | 让自定义绘制控件能响应键盘焦点可见性；A-22/B-17 无障碍基础 |
| B-35 | 失效焦点清理：帧结束时若 focus 不在当前登记的焦点停靠点中则清空 focus/focus-visible；模态/菜单打开期间保留现有逻辑 | 避免页面切换或隐藏控件后焦点指向不存在的停靠点；A-22/B-17 无障碍基础 |
| B-36 | 主轴 Justify：flow 支持 start/center/end/space_between，逐行/列分配剩余主轴空间；space_between 只扩间距，单项等同 start；容器查询/断点后续 | 补布局主轴对齐基础；不改变现有 start 默认行为 |
| B-37 | tabs/segmented roving focus：组内只有选中项是 Tab 停靠点，方向键/Home/End 更新选中和焦点，鼠标点击项也可聚焦；roving_keys 只处理方向键，Tab 仍由通用焦点导航处理 | 补 radiogroup/roving focus 基础与键盘可达性 |
| B-38 | 交互控件测量统一：新增 measure::toggle/slider/tabs/segmented/text_box 与 Ui wrappers；默认高度使用 control::small/medium/large；text_box 测量含图标、清空、快捷键和 secret 遮蔽；label/link 复用 measure_text | 补齐控件默认尺寸与布局测量入口；A-22/B-17 基础项 |
| B-39 | 输入拖拽阈值：按下位置与按住期间最大位移均参与判断，超过 6 逻辑像素时 Interaction::dragged 为 true、释放不合成 clicked，并重置连续点击计数；跨窗口指针捕获与拖拽取消后续 | 区分点击与拖拽；A-22/B-17 输入基础 |
| B-40 | base 默认/取消按钮：Ui 暴露 default_button/cancel_button；Enter 仅在无焦点激活动作、无文本编辑消费时合成默认按钮 clicked，Escape 仅在无菜单/模态接管时合成取消按钮 clicked；模态自身的焦点逻辑保留 | 补 Enter/Escape 基础约定与键盘可达性；A-22/B-17 基础项 |
| B-41 | grapheme 边界缓存：线程局部单条文本缓存，最多 64 KiB，按内容全等失效；容量内复用边界、超过上限不保留副本仍正确分段 | 减少连续编辑/命中时的重复分段；A-22/B-17 文本基础 |
| B-42 | 文本行断改用系统 libunibreak 的 UAX #14 断行机会；断点对齐 grapheme cluster 边界，保留原宽度/平衡算法；bidi 双向编辑仍沿用现有路径并继续作为后续项 | 替换近似断行规则，提升中英文/标点换行正确性；A-22/B-17 文本基础 |
| B-43 | 嵌套滚动滚轮/触控板路由：按上一帧滚动容器的层、深度、父链选择最内层可滚动目标，到达边界后向父容器冒泡；触控屏滚动仍待输入层支持 | 让嵌套滚动输入符合层级，A-22/B-17 输入/滚动基础 |
| B-44 | 多击与段落选择：自动 click count 上限扩至 4；单行三击以上全选；多行三击选当前显示行、四击及以上用 TextEdit::select_paragraph 选逻辑段落（按 '\n' 划分，不含行尾换行） | 补全多击层级与段落选择语义；A-22/B-17 文本/输入基础 |
| B-45 | 最小命中目标：Item::hit_target 与 with_hit_target 标记交互项，flow/grid 及测量版本把目标并入最小宽高；网格测量使用提升后的 cell 宽度；非交互内容不标记 | 让交互项在布局约束下自动保持最小命中目标；A-22/B-17 布局/可达性基础 |
| B-46 | 公开窗口 app id/激活：新增 set_app_id 与 request_activation；app id 经 xdg_toplevel 在映射后也可更新，激活支持已有 token 或按最近输入 serial 申请，缺少协议返回 UNSUPPORTED；不扩展 window desc 结构 | 补齐公共窗口身份/激活入口并保持既有 C ABI 布局；A-22/B-17 窗口基础 |
| B-47 | 浮层定位：新增 place_floating，优先侧放不下时翻到对侧，沿交叉轴平移并夹在 bounds 内，超出 bounds 时收缩；tooltip 与 set_popover(anchor, desired) 使用，安全边距 8px；关闭后的焦点恢复仍随后统一 | 统一视口约束与定位，同时保留已有显式 rect popover；A-22/B-17 浮层基础 |
| B-48 | 窗口图标：绑定 xdg_toplevel_icon_manager_v1，公开 set_icon_name（按 XDG 图标主题名）；空串清除，icon 对象在 set_icon 后销毁；缺少 manager 返回 UNSUPPORTED；像素图标与 CSD 外观控制后续 | 补齐窗口图标名称入口，保留可选协议降级；A-22/B-17 窗口基础 |
| B-49 | 焦点环裁剪：Focusable 保存控件绘制时的 clip，通用焦点环按该 clip 绘制；完全裁剪项在滚动上下文中仍登记以支持滚动到可见区 | 精确处理部分裁剪控件的焦点环显示；A-22/B-17 焦点/裁剪基础 |
| B-50 | 公共指针事件追加 click_count/double_click：左键 press 按 0.4s/6 逻辑像素连续判定、封顶 4，仅 press 填充；C++26 封装透传，旧调用方忽略尾部字段 | 让公共输入层也提供连续点击语义；A-22/B-17 输入基础 |
| B-51 | 系统辅助功能：启动时读取 XDG portal Settings 的 reduced-motion/contrast，ReadOne 优先、Read 回退、1s 超时；reduced-motion 设 Theme::motion=0，contrast 通过 high_contrast_theme 增强 token；运行时 SettingChanged 订阅后续补 | 让预览/内部 UI 尊重系统设置且不强制依赖 portal；A-22/B-17 可访问性基础 |
| B-52 | 自动 ABI 符号回归：以 expected_core_abi.txt 为排序基线，CTest 用 nm -D --defined-only 精确比较 libliui_core 导出符号；增删导出必须更新基线与 ABI 文档；完整结构体/头文件 ABI diff 后续 | 用可重复测试管住共享库符号面；A-22/B-17 工程基础 |
| B-53 | 多行标签省略：Ui::label_block 以 rect 宽高与 max_lines 限制可见行，溢出时末行追加省略号，返回可见行数/截断标志；balanced/line_height/align 可选；confirm 详情据此调整模态高度 | 统一多行省略规则并与自适应高度联动；A-22/B-17 文本/布局基础 |
| B-54 | popover 焦点陷阱：set_popover 新增可选 focus_trap（默认 false）；开启时 popup body 的 focusable 控件进入焦点链，首焦点、Tab/方向循环、Enter/Space 激活、关闭恢复原焦点与 focus-visible；浮层焦点环绘制在 body 之上；打开/关闭仍由调用方决定 | 补浮层键盘可达性与焦点恢复，同时保持旧 popover 行为；A-22/B-17 焦点基础 |
| B-55 | 像素窗口图标：公开 set_icon_pixels（方形预乘 ARGB8888）；wl_shm ARGB8888 缓冲经 add_buffer 设置，icon/buffer 保持到替换或窗口销毁；缺少 icon manager 或 wl_shm 返回 UNSUPPORTED；CSD 外观控制后续 | 完成窗口图标从名称到像素数据的入口；A-22/B-17 窗口基础 |
| B-56 | 菜单焦点恢复：open_menu 保存当前焦点/可见性，close_menu 统一恢复；模态与 focus_trap popover 沿用同一恢复语义，三者内部导航/选择模型仍各自实现 | 统一浮层关闭后的焦点恢复约定；A-22/B-17 焦点基础 |
| B-57 | 断点/容器宽度分类：Breakpoints(compact_max/expanded_min) 与 width_class 返回 compact/medium/expanded；按容器内容宽度而非窗口宽度判断；grid 自动列数、预览堆叠布局使用；更细的声明式容器查询按需扩展 | 为响应式布局提供稳定语义；A-22/B-17 布局基础 |
| B-58 | 布局调试与黄金布局：Ui::debug_layout 高亮项、重叠、裁剪/越界、当前 clip 与 overflow bounds；ui.layout 对典型 flow/grid 结果做完整矩形/内容尺寸/overflow 黄金快照；同时修复 flow content_cross 未计 cross_gap | 提供布局验收与回归工具；A-22/B-17 布局基础 |
| B-59 | 物理像素 hairline：Painter::hairline 按矩形长短边选横/竖线，短轴取 1/max(1, scale) 逻辑像素并经像素吸附得到恰好 1 物理像素；菜单分隔线使用；边框最短 1 物理像素的现有规则保留 | 统一高 DPI 下细线渲染策略；A-22/B-17 渲染基础 |
| B-60 | portal 运行时外观：AppearanceWatcher 用 sd_bus_open_user（已启动连接）+ attach_event + match_signal 挂到 Loop；只回调 appearance namespace 的 reduced-motion/contrast 变化；回调在 loop 线程；预览重建主题并重绘 | 完成启动读取外的 SettingChanged 热切换；A-22/B-17 无障碍基础 |
| B-61 | 滚动调试：Ui::debug_scroll 遍历当前帧滚动容器，绘制 view 轮廓/填充、当前与目标偏移线及滚轮目标高亮；按 frame 过滤，遵守当前 clip，不消费输入 | 提供滚动/嵌套滚动可视化工具；A-22/B-17 滚动基础 |
| B-62 | 公开 Canvas 扩展：libliui_core_canvas 提供描边/渐变/hairline/arc/文本测量与 push_clip/pop_clip；clip 深度由句柄跟踪，额外 pop 返回 INVALID_STATE；C++26 Canvas 同步；ABI 基线更新 | 完成公开 core 的矢量/文本/裁剪绘制接口；B-12 公共边界 |
| B-63 | 指针焦点丢失取消：Input 跟踪按下按钮；pointer_leave 合成每个按下按钮的 release 并标记 cancelled，随后 leave；公共指针事件末尾追加 cancelled；detach 清理；显式指针捕获/跨窗口拖拽仍待 Wayland 平台能力 | 防止活动状态在焦点丢失后滞留；A-22/B-17 输入基础 |
| B-64 | grapheme 大文本缓存：≤64 KiB 精确内容比较；>64 KiB 用 128 位双 FNV 指纹 + 长度验证，边界数上限 256K；更长的文本/边界超限时不缓存；内容变化失效 | 解除 64 KiB 上限同时限制单线程缓存内存；A-22/B-17 文本基础 |
| B-65 | 主选区：绑定 primary-selection-unstable-v1；Clipboard 独立维护 primary source/offer 与异步读取；公开 copy_text_primary/request_paste_text_primary；paste 事件追加 source；copy 需要输入 serial，selection 仅键盘焦点客户端可见 | 补齐 X11 风格 middle-click 主选区；A-22/B-17 输入基础 |
| B-66 | CSD 外观控制：公开 decoration mode 请求与有效模式状态位，mode 变化触发状态回调；公开阴影边距/缩放带，Canvas 提供 draw_shadow；标题栏内容仍由应用绘制 | 完成 CSD 控制与阴影绘制入口；A-22/B-17 窗口基础 |
| B-67 | bidi 分析基础：引入 FriBidi（LGPL-2.1-or-later，系统动态链接）计算段落基方向、UTF-8 字节 level runs 与视觉 run 顺序；自动方向取首个强字符，无强字符默认 LTR；shaping/编辑集成后续 | 为双向文本显示与编辑提供 UAX #9 基础；A-22/B-17 文本基础 |
| B-68 | bidi 显示 shaping：Shaper 按 level/face 分段，显式设置 HarfBuzz direction，并按 bidi 视觉 run 顺序组装 glyph；odd-level run 内多 face 段反向排列；编辑侧光标/命中映射暂未集成 | 让混合方向显示文本按 UBA 视觉顺序绘制；A-22/B-17 文本基础 |
| B-69 | 窗口状态恢复测试：最大化/全屏退出后断言恢复 420×260；装饰模式切换延后避免服务端装饰 reconfigure 改写正常尺寸；tiled 由外部 KWin 快捷键配合 --wait-tiled 验证 | 验证窗口状态转换与恢复语义；A-22/B-17 窗口基础 |
| B-70 | bidi 编辑映射：text_caret 按视觉 run 映射光标、最近 grapheme 命中和多区间选区；run 边界采用“下一字符所在 run”规则，缺少显式 caret affinity；方向键仍按逻辑移动 | 让混合方向文本的光标/命中/选区按视觉顺序呈现；A-22/B-17 文本基础 |
| B-71 | 复杂 shaping cluster 基础光标插值：cluster 内多个逻辑边界按 UTF-8 字节比例在字形视觉跨度内插值（RTL 反向）；没有字体 ligature caret 数据时作为近似方案 | 让连字/组合序列内部的光标和命中不再挤到 cluster 一端；A-22/B-17 文本基础 |
| B-72 | 运行时 scale 集成测试：测试程序用真实 Wayland 窗口/Vulkan/Painter 在 KWin 虚拟输出中全屏渲染，外部 kscreen-doctor 从 1x 切到 1.5x，断言逻辑宽度、宽度分类、网格列数和字形图集栅格高度都改变；不加入 CTest | 验证运行时缩放、重布局和图集重新栅格化的完整路径；A-22/B-17 HiDPI 基础 |
| B-73 | 触控核心事件：绑定 wl_touch，按触点跟踪焦点，公开向下/移动/抬起/逐点 cancel；取消为每个活动触点发出 CANCEL；事件回调追加到公共结构末尾 | 将触控纳入 core 输入状态；真实 touch 设备验证与 UI 手势映射后续；A-22/B-17 输入基础 |
| B-74 | 公共 C 头 ABI 快照：libclang 生成函数签名、typedef、枚举值、版本宏、结构体布局并逐行对比基线；C++ 封装头不纳入；测试依赖 Python3 + Clang Python 绑定 | 补齐 B-52 留下的完整头/结构体 ABI diff；A-22/B-17 工程基础 |
| B-75 | 自动图形回归：Wayland/Vulkan 离屏渲染固定 640×360 UI 场景，32×18 块平均 RGB 签名与基线逐通道容差 3 比较；无 Wayland 时 SKIP，KWin 脚本可运行或更新基线 | 像素级捕获布局/文字/图元回归，替代仅结构快照；A-22/B-17 图形工程基础 |
| B-76 | 指针/焦点/模态状态表：模态与菜单 open/close 取消 active 按压；菜单/模态/弹层/禁用的指针键盘路由与焦点保存恢复集中记录到 docs/INPUT-STATE.md，ui.focus 补取消按压断言 | 关闭“点击、焦点、指针模态状态表”待办，避免覆盖层切换后残留按压；A-22/B-17 输入基础 |
| B-77 | 多输出 DPI 集成测试：KWin `--output-count 2` + 每输出 scale，KWin scripting API 的 `workspace.sendClientToScreen` 把全屏窗口移动到另一 DPI 输出；验证 scale/逻辑宽度/布局列数/图集高度更新 | 验证跨输出 DPI 的窗口状态与重新渲染链路；A-22/B-17 HiDPI 基础 |
| B-78 | UI 文案翻译钩子：Ui 可注入 translator；translate 对无翻译器/空译/异常回退原键；内置 More/Close/Cancel 接入，应用 action/title 不自动翻译；locale/catalog/plural/format 留待公开 UI | 提供不依赖隐式 locale 的本地化基础，同时不提前冻结公开 UI API；A-22/B-17 工程基础 |
| B-79 | bidi 光标亲和：CaretAffinity::previous/next 在 run 边界按前后字符所在 run 定位；命中同时评估两种亲和并返回；TextEdit 保存端点亲和，文本框点击/拖拽/上下行使用；方向键视觉移动仍未实现 | 解决混合方向文本 run 边界的根光标位置歧义，并避免命中跳错视觉位置；A-22/B-17 文本基础 |
| B-80 | bidi 视觉方向键：step_visual 按 visual run 与视觉 grapheme 顺序跨字符，目标取字符左/右缘亲和；文本框无 Ctrl、非 secret/preedit 的 Left/Right 接入，Shift 扩展；纯 LTR 多行边沿回退逻辑换行，混合 bidi 行边沿停止；Ctrl 单词移动与选区折叠保持逻辑 | 用与光标亲和一致的最小模型提供方向键视觉移动，同时不改变单词移动与普通选区折叠；A-22/B-17 文本基础 |
| B-81 | 菜单焦点模型统一：菜单项登记为 Ui popup 焦点停靠点（menu 标记），打开聚焦首个 action 项，Up/Down 线性循环、Home/End、Enter/Space 激活、Tab 关闭移出；菜单滚动改走 focus_scroll_into_view；旧菜单选择/激活状态移除；关闭恢复打开前焦点 | 让菜单与 popover 共用一套焦点停靠点、激活与滚动语义，并移除菜单/模态自定义键盘模型的一部分；模态迁移与禁用项/子菜单细节留待后续；A-22/B-17 焦点基础 |
| B-82 | 模态焦点作用域：modal 层停靠点，打开聚焦首个 body 控制（confirm 默认 OK），focus_keys 处理 modal 作用域，通用 focus ring 绘制 modal，关闭恢复；confirm 自定义导航与手绘环移除 | 完成菜单/popover/模态三类浮层焦点导航、激活、焦点环与关闭恢复的统一；ARIA 禁用项/子菜单细节与 AT-SPI 桥接留待后续；A-22/B-17 焦点与无障碍基础 |
| B-83 | 菜单 ARIA 细节：MenuItem::disabled 可聚焦不可激活，label-only 项不进入焦点链；Enter/Space/鼠标不执行 disabled action；文本键 label 前缀循环 typeahead（ASCII 大小写不敏感，UTF-8 精确）；disabled 降权绘制 | 补齐 WAI-ARIA 菜单模式的禁用项焦点与可打印字符匹配；剩余子菜单 Left/Right 与嵌套菜单；A-22/B-17 焦点与无障碍基础 |
| B-84 | bidi 视觉跨行：build_visual_layout 共享给 step_visual/visual_edge；行视觉边沿按方向跨到相邻行视觉对边，line_end 由目标边沿决定；移除纯 LTR 逻辑换行回退与混合行边沿停止分支 | 完成逐行视觉移动在混合 bidi 下的跨行行为，同时保留纯 LTR 的既有导航；A-22/B-17 文本基础 |
| B-85 | 无障碍语义节点基础：Ui opt-in 逐帧 AccessibleNode 列表（AT-SPI 风格角色名、名称、值、矩形、焦点/禁用/checked/selected 状态）；控件接入按钮/图标按钮/label/text_box/text_area/toggle/slider/chip/link/tabs/menu；secret 文本用 password_text 且不暴露 value；新增 ui.accessibility 测试 | 为屏幕阅读器/AT-SPI 桥接提供控件语义与焦点状态的内部来源；当前仅平坦列表，层级、segmented、对话框容器与 D-Bus 桥接留待后续；A-22/B-17 无障碍基础 |
| B-86 | 无障碍语义层级：AccessibleNode::parent 与 accessible_parent_；dialog 节点可命名（open_modal/confirm）并包含关闭/body 子节点；menu/tab list 容器包含子节点 | 让语义树具备 AT-SPI 结构基础并保留 dialog 标题；AT-SPI 传输层、segmented/滚动容器语义仍待后续；A-22/B-17 无障碍基础 |
| B-87 | 无障碍语义补全：segmented 暴露 grouping 与 radio_button；scroll 容器暴露 scroll_pane 并以父栈把滚动内容归入其 parent；滚动结束先恢复 parent 再画滚动条 | 补齐现有控件的语义与层级，为 AT-SPI 桥接准备完整节点树；segmented 内文字不再重复为 label；A-22/B-17 无障碍基础 |
| B-88 | AT-SPI 桥接基础：新增内部静态目标 `libliui_ui_atspi`（sd-bus + 私有 D-Bus 线程），连接 `org.a11y.Bus` 返回的 accessibility bus，用 `org.a11y.atspi.Socket.Embed` 注册到 registry，导出根与语义节点的 Accessible/Application 查询、父子关系、角色/状态与根 Socket 握手；预览 `--atspi` 由 UI 线程逐帧 `update(ui.accessibility())`；`tests/integration/atspi_bridge.sh` 在 `dbus-run-session` 下验证注册、树、属性与状态 | 让内部语义树首次可被 AT-SPI 查询；D-Bus 线程只服务桥接内部对象，公开 UI ABI 仍不暴露，后续公开 UI 需重新评估线程/回调约定；A-22/B-17、B-87 |
| B-89 | AT-SPI 稳定路径与事件：非零 id 节点用 `i<hex>` 对象路径，id 0 节点按 role/parent/name/value 内容哈希为 `l<hex>`（同键重复加序号）；`update` 对比前后快照，经 eventfd 唤醒 D-Bus 线程发出 Focus、StateChanged（状态名/布尔）和 ChildrenChanged（add/remove、索引与 `(so)` 子引用）；ChildrenChanged 处理增删，纯重排不单独发事件 | 让屏幕阅读器能跨帧保持对象引用并获知焦点、状态和子节点变化；根 Socket 与 Application 查询沿用 B-88，Component/Action、属性变更事件与端到端验证留待后续；A-22/B-17、B-88 |
| B-90 | AT-SPI Component 接口：仅节点导出 Component（根对象暂不导出）；GetExtents/GetPosition/GetSize 使用节点逻辑矩形，窗口坐标直接使用，父坐标扣除父节点原点，屏幕坐标在 Wayland 无全局窗口位置时按窗口原点处理；Contains 按坐标换算后判定，GetAccessibleAtPoint 只在后代中选取深度最大且面积最小的命中节点；GetLayer 按角色映射 dialog=window、menu=popup、scroll_pane=canvas、其余 widget；GetMDIZOrder=0、GetAlpha=1；GrabFocus/Set*/ScrollTo* 返回 false | 让屏幕阅读器获取控件位置、命中与图层信息，为后续 Action/聚焦和端到端验证打基础；A-22/B-17、B-89 |
| B-91 | AT-SPI Action 接口：可操作角色（button/link/radio/page_tab/menu_item → click，toggle/check_box/switch → toggle）按节点声明 Action；GetName 返回机器名，GetActions 返回 `(Click|Toggle, "", "")`，DoAction 校验索引/禁用/id 后把 Ui 控件 id 入 activation_fd 队列；`Ui::request_activate` 收集 id 到下一帧 begin 的 frame_activations_，interact 激活匹配控件；预览用 Loop watch activation_fd 并把取出的 id 交给它 | 让屏幕阅读器能把 DoAction 转成真实 Ui 激活；当前每个节点一个动作、同 id 在一帧内只激活一次，Action 名称尚未接入翻译器；属性变更事件、根 Action 与端到端验证留待后续；A-22/B-17、B-90 |
| B-92 | AT-SPI PropertyChange：仅对稳定路径节点比较前后快照，发出 accessible-name（string variant）、accessible-role（新角色编号 uint32 variant）、accessible-parent（新父路径 `(so)` variant）；id 0 内容派生节点与节点移除/新增不产生属性事件 | 让客户端缓存能处理名称、角色和父级变化；Value/Text、accessible-value/description、纯重排结构与屏幕阅读器端到端验证仍待后续；A-22/B-17、B-91 |
| B-93 | 触控 UI 映射：新增 `ui::TouchPointer`，消费窗口内容坐标的 `wl::TouchEvent`；首指驱动左键 press/move/release，cancel 丢弃未生效按压且不发送 release；第二指取消尚未生效的 pointer press 并切换为双指质心滚动（scroll_x/y 取反质心位移），全部抬起后发 scroll_stop 并恢复指针；预览通过 `Callbacks::touch` 接入并减去 CSD 边距 | 把已有 `wl_touch` 核心事件接到 Ui 的点击/拖拽/滚动输入；真实触控设备/compositor 端到端验证、显式指针捕获、数位板与拖放仍待后续；A-22/B-17 |
| B-94 | 字体 ligature caret：`text_caret` 增加可选 `text::Fonts*`，凭 shaping 所用 Fonts 查询 GDEF carets；仅单字形多 grapheme cluster 且 caret 数量等于内部 grapheme 边界数、位置有序且在字形跨度内时采用，LTR 升序、RTL 视觉列表反向；否则回退比例插值。`Painter::fonts()` 与 text_box 调用传入 Fonts；`ui.measure` 覆盖 Noto Sans `ffi` 与 Noto Sans Arabic UI RTL 连字 | 让复杂 shaping cluster 内光标/命中使用字体 caret 精确定位，同时保留合成与无数据字体的近似路径；A-22/B-17 |
| B-95 | AT-SPI Value：`AccessibleNode` 增加 numeric 语义（滑块 current 0–100、min 0、max 100、increment 1，value 文本保留百分比）；滑块在 GetInterfaces 声明 Value，属性提供 version/MinimumValue/MaximumValue/MinimumIncrement/CurrentValue/Text；CurrentValue 写入按 min/max 归一化后经 value_fd 队列进入 `Ui::request_value`，下一帧滑块消费；numeric 变化发送 accessible-value double PropertyChange | 让屏幕阅读器可读取和设置滑块值，并保持 Ui 线程处理状态；Text 接口、accessible-description 与屏幕阅读器端到端仍待后续；A-22/B-17、B-92 |
| B-96 | 嵌套菜单：`MenuItem` 增加递归 `children`，Ui 以 `MenuLevel` 栈持有每层 items 指针、父菜单项与名称；Focusable 记录 menu_level，焦点键只作用于最深层，Right/Enter 打开子菜单、Left 关闭最深并回到父项；指针点击父项打开/点击叶子执行；每层独立滚动、menu 无障碍节点与父菜单项 parent；关闭时清空子菜单并恢复打开前焦点 | 补齐菜单子菜单 Left/Right 与嵌套交互；不改变单层菜单行为；A-22/B-17、B-91 |
| B-97 | AT-SPI Description/HelpText：AccessibleNode 增加 description/help_text；节点 Description/HelpText 属性返回对应文本；变化分别发 accessible-description / accessible-help-text 的 string PropertyChange；Ui 增加 helper，同时有 label 与 tooltip 的按钮把 tooltip 写入 description，文本框把 shortcut 写入 help_text | 让客户端可读取节点描述并提供属性变化通知；Text 接口与屏幕阅读器端到端仍待后续；A-22/B-17、B-92 |
| B-98 | AT-SPI Text 只读查询：AccessibleNode 增加 has_text/text_caret/text_anchor（字节偏移）；标签、非 secret 文本框/文本域声明 Text；桥接按 UTF-8 字符偏移实现 CharacterCount/CaretOffset、GetText、GetCharacterAtOffset、GetStringAtOffset、GetTextBefore/At/AfterOffset、空属性、GetNSelections/GetSelection 与按节点矩形近似的字符/范围几何；修改与滚动方法返回 false；end 边界类型复用同一逻辑单元 | 让屏幕阅读器可读取标签与文本控件、光标与选区；Text 编辑、精确多行几何、end 边界精确语义与屏幕阅读器端到端仍待后续；A-22/B-17、B-95、B-97 |
| B-99 | AT-SPI Text 编辑请求：SetCaretOffset/SetSelection/AddSelection/RemoveSelection 校验 text_editable 与单选区状态（对齐 GTK entry：Add 需无选区、Set 需已有选区、Remove 折叠到选区末端），把 UTF-8 caret/anchor 经 text_selection_fd 队列交给 `Ui::request_text_selection`，文本框/文本域下帧消费并更新 EditBox；ScrollSubstring* 仍返回 false | 让屏幕阅读器能修改光标与选区并保持 Ui 线程所有权；精确多行几何、end 边界语义与屏幕阅读器端到端仍待后续；A-22/B-17、B-98 |
| B-100 | AT-SPI Cache 与状态编码：应用导出 `/org/a11y/atspi/cache`（version 2）；GetItems 批量返回节点项；快照增删发 AddAccessible/RemoveAccessible，首次快照发 Ready；Accessible.GetState 与 Cache 项状态改为两个 uint32 位掩码字（修正原先的状态 ID 列表编码）；libatspi GObject 客户端枚举/树遍历验证通过 | 让 AT 客户端批量同步树并修正状态协议格式；真实屏幕阅读器（Orca 等）与 Text 精确几何仍待后续；A-22/B-17、B-90、B-98 |
| B-101 | AT-SPI Text 字符几何：`AccessibleNode` 增加 `text_rects`（每个码点的窗口坐标盒）；`text_caret::x_positions` 批量返回每行码点边界 x；label/label_block/text_box/text_area 写入实际 shaping、换行与滚动几何；GetCharacterExtents/GetRangeExtents/GetOffsetAtPoint 优先使用盒子，节点没有几何时回退到矩形近似 | 让 AT 客户端获得实际字符位置；GetBoundedRanges、隐藏/截断文本、预编辑几何与真实屏幕阅读器端到端仍待后续；A-22/B-17、B-98、B-100 |
| B-102 | AT-SPI Text GetBoundedRanges：基于每码点 `text_rects` 与输入窗口矩形求交，按 NONE/MIN/MAX/BOTH 处理 x/y 裁剪，连续字符合并为 (start,end,content,variant) 范围，variant 发送 dummy int 0；无 `text_rects` 时返回空数组 | 补齐 Text 范围几何查询并兼容 atk-adaptor 输出格式；隐藏/截断文本、预编辑几何与真实屏幕阅读器端到端仍待后续；A-22/B-17、B-101 |
| B-103 | AT-SPI Text 隐藏/截断几何：geometry 行增加 truncate/appended_ellipsis；label/label_block 复刻 `text_shaped` 的省略号预留、Glyph cluster 截断点并清空隐藏码点盒；label_block 只写可见行，截断末行把追加省略号计入有效宽度；text_rects 存在但字符盒为空时 GetCharacterExtents/GetRangeExtents/GetOffsetAtPoint 不回退近似 | 让 text_rects 不把省略号遮挡的字符报告为可见；预编辑几何与真实屏幕阅读器端到端仍待后续；A-22/B-17、B-101、B-102 |
| B-104 | AT-SPI Text 预编辑几何：geometry builder 支持 rendered_text 与 rendered→node 码点映射；text_box/text_area 在聚焦 IME preedit 时按 rendered 文本排版，节点文本保持不变，preedit-only 码点无盒；`ui.accessibility` 验证 preedit 插入后节点字符盒右移 | 让节点字符的 text_rects 跟随实际 IME 排版；真实屏幕阅读器（Orca 等）端到端仍待后续；A-22/B-17、B-101、B-103 |
| B-105 | 数位板 tool 输入：绑定 `zwp_tablet_manager_v2` 与 tablet seat，跟踪 tablet/tool 生命周期；tool 事件按 tool 缓存在 `zwp_tablet_tool_v2.frame` 统一时间戳后按序分发；公开 C/C++ `tablet` 回调追加在窗口回调表末尾，携带 tool id/type、压力/距离/倾斜/旋转/slider/wheel/button；新 proximity_in 遇到旧 focus 时合成 proximity_out | 补齐 tablet-v2 工具输入基础；pad、UI 层笔输入映射、真实硬件端到端与拖放仍待后续；A-22/B-17、B-73、B-93 |
| B-106 | UI 输入适配器：新增 `ui::PointerInput` 把指针 enter/leave、左右键按放、滚轮转换为 FrameInput；带 `cancelled` 的 release 不追加释放动作，丢弃同帧待处理 press 并清 `left_down`；新增 `ui::TabletPointer` 把 proximity/tip/motion/pressure 映射为 hover/左键/`FrameInput::pressure`，proximity-out 丢弃待处理 tip press；预览接入两者并同步键盘 mods | 让内部 UI/预览获得可复用平台输入映射并避免焦点丢失误点击；显式跨窗口指针捕获与拖放仍待后续；A-22/B-17、B-93、B-105 |
| B-107 | UI 内部本地化基础：引入系统 ICU（Unicode-3.0，动态）；`i18n::Locale` 从 `LC_ALL/LC_MESSAGES/LANG` 选择、按 BCP 47 归一并生成子标签回退；`i18n::Catalog` 载入 `[locale]` 段消息目录（转义、错误行号、合并），用 ICU MessageFormat 处理文本/复数/数字/日期参数，另提供 `format_number`/`format_date`；catalog 可包装为 `Ui::Translator` | 补齐内部 locale/消息目录/复数/格式化并保留公开 UI 边界；公开 UI API 暴露 locale/catalog 仍待后续；A-22/B-17、B-78 |
| B-108 | AT-SPI Text ScrollSubstringTo/ToPoint：桥接把字符偏移换成 UTF-8 字节范围并经 text_scroll_fd 队列交给 `Ui::request_text_scroll`；text_box 按 selection_ranges 调整水平滚动、text_area 按行调整垂直滚动，ToPoint 目标点支持 window/parent 坐标（parent 经父矩形换算），screen 坐标返回 false；预览接入滚动 eventfd | 补齐 Text 滚动方法并保持 Ui 线程所有权；仅滚文本控件内部、不滚外层容器，真实屏幕阅读器端到端仍待后续；A-22/B-17、B-99、B-104 |
| B-109 | 数位板 pad 输入：绑定 pad/group/ring/strip/dial 生命周期；pad enter/leave 决定 surface，button 按 group 的按钮表归组，group modes/mode_switch 跟踪当前模式，ring/strip/dial 在各自 frame 统一时间戳后分发；公开 C/C++ `tablet_pad` 回调携带 pad/group/control、button、mode、source、ring 角度、strip 归一位置、dial value120 与 stop；pad removed 按协议先销毁子对象再销毁 pad | 补齐 tablet-v2 pad 输入边界；真实 pad 硬件端到端、拖放与真实屏幕阅读器仍待后续；A-22/B-17、B-105 |
| B-110 | 拖放接收：Clipboard 的 data_device 拖放目标按 surface 路由到 `SurfaceSink`；窗口注册 drag 回调时接受 `text/uri-list`（优先）或文本 MIME；enter/motion 带内容坐标、serial、接受 MIME，drop 异步读取原始 payload 后交付并 finish，surface detach 清目标/取消未完成交付；公开 C/C++ `drag` 回调 | 补齐拖放接收基础；拖放源（start_drag/数据源）、真实 DnD 端到端与屏幕阅读器仍待后续；A-22/B-17、B-65 |
| B-111 | 拖放源：Input 单独记录当前指针按压 serial；窗口 `start_drag` 校验指针焦点/按压/已有源与 MIME，创建单 MIME `wl_data_source` 并按 implicit-grab serial 启动；send 复用异步写管道，cancelled/drop_performed/finished 经 SurfaceSink 转公开 C/C++ `drag_source` 回调；origin surface 销毁会销毁数据源并取消会话 | 补齐拖放源基础；真实 DnD 端到端、真实屏幕阅读器与其他长期项仍待后续；A-22/B-17、B-110 |
| B-112 | 公开 `libliui_ui` 初始边界：独立共享库、安装/pc 导出与版本脚本只导出 `libliui_ui_*`；首批只冻结本地化 C ABI（不透明 locale/catalog、结果码、`libliui_ui_free` 与 `struct_size` 参数）和 C++26 `Locale`/`Catalog`/`MessageArgument`（`std::expected`）；新增 `ui.abi_symbols`/`ui.abi_headers` 基线 | 避免过早冻结控件/布局 API；其余公开 UI API、Wayland UI demo 与静态 UI target 仍待后续；A-22/B-17 |
| B-113 | 公开 UI 静态 target：`LIBLIUI_BUILD_STATIC=ON` 同时构建 `libliui_ui_static`，链接 `libliui_core_static` 与 ICU，安装 CMake 导出和 `libliui_ui_static.pc`；包配置静态分支 `find_dependency(ICU)`；新增 `ui.static_i18n_c`/`ui.static_i18n_cpp` | 补齐当前公开 UI 本地化子集的静态链接；完整控件/布局 API 与可选模块静态 target 仍待后续；A-22/B-17、B-112 |
| B-114 | 显式指针约束：绑定 `zwp_pointer_constraints_v1`/`zwp_relative_pointer_manager_v1`；公开 `set_pointer_constraint`（NONE/CONFINED/LOCKED）、locked/unlocked/confined/unconfined 回调与 `RELATIVE_MOVE` 指针事件/`relative_x/y`；窗口保存持久化约束对象并在销毁时清理；KWin 虚拟 seat 无 pointer capability 时返回 INVALID_STATE；跨窗口数据拖拽由 DnD 源/目标覆盖 | 补齐显式指针约束基础；真实 pointer lock/confine、普通越界跨窗口拖拽端到端与屏幕阅读器等仍待后续；A-22/B-17 |
| B-115 | 公开 UI 主题与 demo：`libliui_ui_theme` 不透明值对象（light/dark/high_contrast）+颜色/度量 token 访问器，C++26 move-only `Theme`；新增 `libliui_ui_public_demo`，只用公开 core Canvas 与公开 UI Theme/Locale 绘制，点击切换主题 | 公开 UI 主题子集可复用，demo 验证跨库组合；控件/布局 C ABI、公开 UI Canvas 与内部 UI 完整公开化仍待后续；A-22/B-17、B-112 |
| B-116 | 真实屏幕阅读器端到端：语义树新增 `AccessibleRole::window` + active 状态，`Ui::accessibility_window` 生成窗口节点并作为本帧控件 parent；AT-SPI application root 的 `GetParent` 指向 `org.a11y.atspi.Registry` 的 desktop 根；预览声明窗口节点；Orca 51.2 的 `PresentTitle`/flat-review `SayAll` 验证并新增 `tests/integration/orca_screen_reader.sh` | 补齐真实 Orca 读取链路；headless 会话无 speech-dispatcher 音频输出，验证的是 Orca 生成的语音输出文本与 AT-SPI 读取；A-22/B-17 |
| B-117 | 公开 UI 纯几何布局 API：`include/libliui/ui/layout.h`/`layout.hpp` 暴露 flow/grid、宽度分类、浮层定位、像素吸附、重叠判定与最小命中目标；item/options/breakpoints/result 带 `struct_size`，flow/grid 使用调用方矩形数组输出；C++26 以 `std::expected` 与 `LayoutItem` 等类型适配；公开 UI 目标编入内部纯几何 `layout.cpp`，`Rect` 移到不依赖 Painter 的 `ui/types.hpp`；新增共享/静态布局测试与 ABI 快照 | 公开布局子集可独立使用且不拉入渲染/字体依赖；公开控件 API、公开 UI Canvas 与可选模块仍待后续；A-22/B-17、B-112、B-115 |
| B-118 | 可选图片模块：新增 `LIBLIUI_BUILD_IMAGE`（默认关闭）与独立 `libliui_image`/`libliui_image_static` target，API 提供 PNG 解码/编码、预乘 RGBA8 像素访问、创建/销毁与 buffer 释放；PNG 编解码基于 Lyren `gfx/image.cpp` 的 alpha 语义，改用系统 libpng 简化内存 API；单边 8192、总像素 32Mi 限制；C++26 `Image` move-only 封装；新增 `image`/`image-static` 预设、`image.abi_*` 基线和 PNG 测试 | 建立首个按 target 拆分的可选模块与静态支持；JPEG/WebP/GIF、图标/媒体/网络模块与 GPU 纹理上传仍待后续；A-22/B-17、B-112、B-113 |
| B-119 | 公开 UI Canvas API：`libliui_ui_canvas` 作为 core Canvas + Theme 的 `struct_size` 非拥有 frame-lifetime 视图；C ABI 提供文本角色、主题颜色 token、draw/measure text、fill/stroke、focus ring、separator、icon；C++26 `ui::Canvas` 与自由 `text_style`；core `Canvas` 增加 `native_handle()`；公开 demo 改用 UI Canvas；新增共享/静态 Canvas 测试与 UI ABI 快照 | 完成主题感知自定义绘制子集，不引入内部 Painter/字体依赖；公开控件仍待后续；A-22/B-17、B-112、B-115 |
| B-120 | 公开 core 文本度量与 UI Button 子集：`libliui_core_canvas_text_metrics` / `Canvas::text_metrics` 暴露 ascent/descent/line_height；`libliui_ui_button_*` 与 C++26 `ButtonDesc`/`measure_button`/`draw_button` 支持 primary/secondary/ghost、hover/pressed/focus/disabled、图标与 label，绘制复用公开 UI Canvas 和 core text metrics；公开 demo 使用 Button；新增 Wayland 按钮测试与 ABI 基线 | 建立公开按钮绘制/测量与准确文本垂直度量，不冻结事件/无障碍语义；其余公开控件与交互状态机仍待后续；A-22/B-17、B-119 |
| B-121 | 公开 UI Toggle 子集：`libliui_ui_toggle_measure`/`draw` 与 C++26 `ToggleDesc`/`measure_toggle`/`draw_toggle`，支持 on/off、hover/pressed/focus/disabled；默认高 28、宽 1.75 倍，轨道 accent/fill、旋钮 white/on_accent，绘制复用公开 UI Canvas 与 focus ring；新增无 GPU 测量测试与 Wayland 绘制覆盖 | 完成公开开关绘制/测量，不新增主题 token、不冻结事件/无障碍语义；其余公开控件仍待后续；A-22/B-17、B-120 |
| B-122 | 公开 UI Slider 子集：`libliui_ui_slider_measure`/`draw` 与 C++26 `SliderDesc`/`measure_slider`/`draw_slider`，value 归一化、默认 160×28、accent/普通填充、hover/pressed/focus/disabled；轨道 press/fill、填充 accent/text、旋钮白色/faint、复用公开 UI Canvas 与焦点环；新增无 GPU 测量测试与 Wayland 绘制覆盖 | 完成公开滑块绘制/测量，不引入内部拖动/动画状态机与无障碍语义；其余公开控件仍待后续；A-22/B-17、B-121 |
| B-123 | 公开 UI Chip 子集：`libliui_ui_chip_measure`/`draw` 与 C++26 `ChipDesc`/`measure_chip`/`draw_chip`，支持 label/lead/trail 图标、selected、hover/pressed/focus/disabled、34px 默认高度；selected 用 accent alpha tint，前景复用主题 token；扩展 Wayland 绘制测试与 ABI 基线 | 完成公开 chip 绘制/测量，不新增主题 token、不冻结事件/无障碍语义；其余公开控件仍待后续；A-22/B-17、B-122 |
| B-124 | 公开 UI Checkbox 子集：`libliui_ui_checkbox_measure`/`draw` 与 C++26 `CheckboxDesc`/`measure_checkbox`/`draw_checkbox`，18px box + check SVG + 可选 label，支持 checked、hover/pressed/focus/disabled、28px 默认高度；未选中 fill、选中 accent、禁用 faint；扩展 Wayland 绘制测试与 ABI 基线 | 完成公开 checkbox 绘制/测量，不新增主题 token、不冻结事件/无障碍语义；其余公开控件仍待后续；A-22/B-17、B-123 |
| B-125 | 可选网络模块：`LIBLIUI_BUILD_NET`（默认关闭）与独立 `libliui_net`/`libliui_net_static` target，基于系统 libcurl easy API 的同步 HTTP(S) 请求；C ABI `libliui_net_http_perform`/`response_destroy`/`result_message`，C++26 `Request`/`Response`/`perform`/`get`/`post`；默认 GET、换行分隔 headers、timeout 默认 30s、仅 http/https、响应状态/头/体；每个请求独立 handle，`curl_global_init` 一次初始化、`CURLOPT_NOSIGNAL`；新增 `net`/`net-static` 预设、loopback 测试与 `net.abi_*` 基线 | 建立第二个可选模块与静态支持；异步事件循环集成、cookie 持久化、账号/media provider 与响应大小上限仍待后续；A-22/B-17、B-118 |
| B-126 | 公开 UI TextField 子集：`libliui_ui_text_field_measure`/`draw` 与 C++26 `TextFieldDesc`/`measure_text_field`/`draw_text_field`，支持 value/placeholder/icon/shortcut/secret、focus/hover/disabled、40px 默认高度、label 文本度量、faint 占位符/快捷键、focus accent 描边与焦点环、value clip/secret 遮蔽；扩展 Wayland 控件测试与 ABI 基线 | 完成公开单行文本框绘制/测量；不包含编辑、光标、选区、IME 与无障碍语义，其余公开控件仍待后续；A-22/B-17、B-124 |
| B-127 | 公开 UI Link 子集：`libliui_ui_link_measure`/`draw` 与 C++26 `LinkDesc`/`measure_link`/`draw_link`，label 非空、text role/color token、hover 下划线、focus/disabled、行高作为控件高度；扩展 Wayland 控件测试与 ABI 基线 | 完成公开链接绘制/测量，不包含点击状态机或无障碍语义；其余公开控件仍待后续；A-22/B-17、B-126 |
| B-128 | 公开 UI Tabs 子集：`libliui_ui_tabs_measure`/`draw` 与 C++26 `TabsDesc`/`measure_tabs`/`draw_tabs`，并行 labels/label_lengths 数组、selected/hovered/-1、focus/disabled、固定 gap、选中 accent 下划线、clip 与 selected tab 焦点环；扩展 Wayland 控件测试与 ABI 基线 | 完成公开 tab bar 绘制/测量，不包含溢出菜单/动画/键盘导航与无障碍语义；其余公开控件仍待后续；A-22/B-17、B-127 |
| B-129 | KWin 触控端到端：test-only `protocols/fake-input.xml`（LGPL-2.1-or-later）、`libliui_fake_input_injector`、`libliui_touch_e2e_test` 与 `tests/integration/touch_wayland.sh`；在 KWin 虚拟会话注入 touch down/motion/up，公开 core 窗口接收 wl_touch 序列 | 验证 KWin compositor 触控路径；物理触控设备仍待人工验证；fake-input 协议不进产品库、不计入 CTest；A-22/B-17、B-73 |
| B-130 | KWin pointer lock/confine 端到端：扩展 fake-input 注入器 `pointer-lock`/`pointer-confine`，新增 `libliui_pointer_e2e_test` 与 `tests/integration/pointer_wayland.sh`；pointer enter 设置公开 constraint，验证 locked+relative_motion 与 confined+bounded motion | 验证 KWin 虚拟 compositor 指针约束路径；跨窗口/越界普通拖拽与物理硬件仍待；fake-input 协议不进产品库、不计入 CTest；A-22/B-17、B-68、B-129 |
| B-131 | KWin 跨窗口拖拽端到端：扩展 fake-input 注入器支持 `drag` press/absolute/release，新增 `libliui_drag_e2e_test` 与 `tests/integration/drag_wayland.sh`；A 内 press 后拖到全屏 B 上方，验证 A 的越界 motion/release/leave 与随后 B enter、拖拽期间 B 无 pointer 事件 | 验证 Wayland 隐式 grab 下的跨窗口/越界普通拖拽 compositor 路径；物理硬件仍待；fake-input 协议不进产品库、不计入 CTest；A-22/B-17、B-130 |
| B-132 | 公开 UI Segmented 子集：`libliui_ui_segmented_measure`/`draw` 与 C++26 `SegmentedDesc`/`measure_segmented`/`draw_segmented`，并行 labels/label_lengths、equal/proportional 布局、selected/hovered、focus/disabled、selected 滑块、clip 与 selected cell 焦点环 | 完成公开分段选择器绘制/测量；不包含 roving 键盘/点击/动画与无障碍语义；其余公开控件仍待后续；A-22/B-17、B-128 |
| B-133 | HDR/宽色域窗口图像描述子集：绑定 `wp_color_manager_v1` v3 与 feature 位掩码；公开 `libliui_core_window_set_color_mode`（DEFAULT/scRGB linear/BT.2100 PQ）、`ColorEvent` 回调；预定义 Windows 图像描述 ready2/failed 异步设置 surface image description；KWin 虚拟输出两种模式 applied | 完成窗口内容 HDR/宽色域图像描述基础；输出颜色查询、ICC/参数化创建、preferred feedback、tone mapping 与真实 HDR 显示器验证仍待；A-22/B-17、B-119 |
| B-134 | 公开 UI Spinner/Skeleton 加载指示绘制：新增 UI Canvas 主题色 `draw_arc`、Spinner phase 圆弧与 Skeleton 静态主题色填充，C ABI/C++26 封装；扩展 KWin 控件测试与 UI ABI 基线 | 补全加载指示绘制子集；内部时间/shader 动画、无障碍语义与其余公开控件仍待；A-22/B-17、B-132 |
| B-135 | 可选 icons 模块：`LIBLIUI_BUILD_ICONS`（默认关闭）与独立 `libliui_icons`/`libliui_icons_static` target，复用 vendored nanosvg 做 SVG 按比例居中栅格化、预乘 RGBA8 输出、C ABI/C++26 封装；`icons`/`icons-static` 预设、ABI 基线、安装 pc/CMake target 与测试 | 建立第三个可选模块与静态支持；内置图标注册表/字体/外部 image 引用与媒体模块仍待；A-22/B-17、B-118、B-125 |
| B-136 | 可选媒体基础模块：`LIBLIUI_BUILD_MEDIA`（默认关闭）与独立 `libliui_media_core`/`libliui_media_core_static` target，单曲目 URI/title/artist/duration 拷贝、STOPPED/PLAYING/PAUSED/ENDED 状态机、play/pause/stop/finish/seek、position/duration/has_track、C ABI/C++26 `Session`/`Track`；`media`/`media-static` 预设、ABI 基线、安装与测试 | 建立媒体模块公共底层；解码器、音频输出、队列/播放器、provider/local/UI、loading/idle 状态与真实播放仍待；A-22/B-17、B-118、B-125、B-135 |
| B-137 | 公开 UI Menu 绘制子集：`libliui_ui_menu_measure`/`draw` 与 C++26 `MenuDesc`/`MenuItem`，并行 label/icon/flags、disabled/checked/danger/separator、hover/focused 行高亮、check 图标、焦点环与菜单/标签 clip；扩展 Wayland 控件测试与 ABI 基线 | 完成公开菜单绘制/测量；弹出定位、键盘/子菜单/溢出与无障碍语义仍待；其余公开控件仍待；A-22/B-17、B-134 |
| B-138 | 公开 UI Tooltip/Toast 绘制子集：`libliui_ui_tooltip_measure`/`draw` 与 `libliui_ui_toast_measure`/`draw`、C++26 `TooltipDesc`/`ToastDesc`；Tooltip caption 气泡、Toast 图标+label/error 色与文本 clip；扩展 Wayland 控件测试与 ABI 基线 | 完成提示气泡/通知卡片绘制/测量；延迟/动画、放置、动作按钮、堆叠/焦点与无障碍语义仍待；其余公开控件仍待；A-22/B-17、B-137 |
| B-139 | 公开 UI Canvas shadow/gradient：新增主题色 `draw_shadow`/`fill_gradient` C ABI/C++26 封装；Menu/Tooltip/Toast 使用公开 shadow 两层投影 | 补全主题化 Canvas 效果入口并提升公开 overlay 视觉层次；不改变控件测量与交互/动画等内部语义；A-22/B-17、B-134、B-138 |
| B-140 | 可选音频解码模块：`LIBLIUI_BUILD_MEDIA_AUDIO_DECODE`（默认关闭）与独立 `libliui_media_audio_decode`/`_static` target，基于系统 libsndfile 的文件解码为交错归一化 float32 PCM、64Mi 样本上限、C ABI/C++26 封装；`media`/`media-static` 预设包含该模块，ABI/安装/许可登记与测试 | 建立实际媒体解码模块；流式/重采样/元数据/输出/播放器/provider/local/UI 仍待；A-22/B-17、B-118、B-136 |
| B-141 | HDR 输出颜色查询：公开 `libliui_core_application_output_count`/`output_name`/`query_output_color` 与 C++26 `Application` 封装；解析 output image description 的 primaries/transfer/luminances/target/ICC 字段，KWin Virtual-0 返回 fields=0x1f7 | 完成输出图像描述查询；ICC/参数化创建、preferred feedback 与真实 HDR 显示输出仍待；A-22/B-17、B-133 |
| B-142 | HDR/宽色域 Display P3：记录 manager named primaries/transfer 位掩码；新增 parametric Display P3（display_p3 + gamma22）窗口 color mode 与 `ColorMode::display_p3`；KWin mode=3 applied | 补齐非 sRGB/宽色域内容描述；sRGB explicit transfer/ICC/preferred feedback/真实 HDR 输出仍待；A-22/B-17、B-133、B-141 |
| B-143 | 公开 UI Dialog 绘制子集：`libliui_ui_dialog_measure`/`draw` 与 C++26 `DialogDesc`，固定 400px 宽、标题、显式换行 detail、primary action/ghost cancel 按钮、阴影与 clip；扩展 Wayland 控件测试与 ABI 基线 | 完成确认对话框绘制/测量；detail 不自动换行、无事件/焦点/按钮状态语义；其余公开控件仍待；A-22/B-17、B-138 |
| B-144 | 公开 UI TextArea 绘制子集：`libliui_ui_text_area_measure`/`draw` 与 C++26 `TextAreaDesc`；显式换行多行文本、placeholder、hover/focus/disabled、固定测量宽度/行数高度、文本 clip 与焦点环；扩展 Wayland 控件测试与 ABI 基线 | 完成多行文本绘制/测量；不自动换行、无光标/选择/编辑/IME 语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-145 | 可选媒体播放器模块：`LIBLIUI_BUILD_MEDIA_PLAYER`（需 media_core）与 `libliui_media_player`/`_static` target；队列拷贝/当前项/repeat 状态机与 play_index/play/pause/stop/finish/seek/next/previous，C ABI/C++26 封装；`media`/`media-static` 预设包含 player，ABI/安装/测试 | 完成队列/播放状态机；无真实音频输出、自动计时、解码集成；音频输出/provider/local/UI 仍待；A-22/B-17、B-136、B-140 |
| B-146 | 窗口 preferred color feedback：`libliui_core_window_query_preferred_color` 与 C++26 `Window::query_preferred_color`/`PreferredColorEvent`；复用通用 `ColorInfoQuery` 解析 `surface_feedback.get_preferred` 的 image description；KWin 窗口 fields=0x1f7 | 完成 preferred color feedback 查询；ICC/自定义参数化创建与真实 HDR 输出仍待；A-22/B-17、B-133、B-141、B-142 |
| B-147 | 自定义参数化 image description：`LIBLIUI_CORE_COLOR_MODE_CUSTOM`、`libliui_core_window_set_color_description` 与 C++26 `Window::set_color_description(ColorDescription)`；named primaries/transfer + 可选 primary luminances；KWin custom mode=4 applied | 补齐自定义参数化创建子集；ICC、target/max metadata、tf_power 与真实 HDR 输出仍待；A-22/B-17、B-142、B-146 |
| B-148 | 可选本地媒体扫描模块：`LIBLIUI_BUILD_MEDIA_LOCAL`（需 media_core）与 `libliui_media_local`/`_static` target，基于系统 TagLib 的目录扫描与回调 path/URI/title/artist/时长、扩展名过滤、静态支持；`media`/`media-static` 预设包含 local，ABI/安装/许可/测试 | 完成本地文件枚举与元数据；无解码/播放、无索引缓存/平台 provider/UI；音频输出/provider/UI 仍待；A-22/B-17、B-136、B-145 |
| B-149 | 可选 PipeWire 音频输出模块：`LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT`（默认关闭）与 `libliui_media_audio_output`/`_static` target；拉取回调式 F32 交错输出、start/stop/streaming 状态、`media.audio_output`/静态/ABI 测试；`media`/`media-static` 预设包含 audio_output，PipeWire MIT 登记 | 完成基础音频输出；无重采样/混音/队列/设备选择，真实扬声器人工验证仍待；provider/媒体 UI 仍待；A-22/B-17、B-145、B-148 |
| B-150 | 公开 UI Select 触发按钮绘制子集：`libliui_ui_select_measure`/`draw` 与 C++26 `SelectDesc`；value/placeholder、hover/focus/disabled、chevron-down、测量、clip 与焦点环；扩展 Wayland 控件测试与 ABI 基线 | 完成触发按钮绘制/测量；不含 popup/选择事件/键盘 roving；其余公开控件仍待；A-22/B-17、B-144 |
| B-151 | 公开 UI Label 多行绘制子集：`libliui_ui_label_measure`/`draw` 与 C++26 `LabelDesc`；text role/theme color、左/中/右对齐、显式换行、测量与 clip；扩展 Wayland 控件测试与 ABI 基线 | 完成基础文本标签绘制/测量；不自动换行/截断、无无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-152 | 公开 UI Scrollbar 绘制子集：`libliui_ui_scrollbar_measure`/`draw` 与 C++26 `ScrollbarDesc`；垂直/水平、value/extent、hover/dragging/disabled、轨道/滑块几何；扩展 Wayland 控件测试与 ABI 基线 | 完成公开滚动条绘制/测量；无 wheel/drag 输入、滚动容器或键盘语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-153 | 公开 UI Progress 绘制子集：`libliui_ui_progress_measure`/`draw` 与 C++26 `ProgressDesc`；value 钳制、默认 240×8、轨道/填充、disabled；扩展 Wayland 控件测试与 ABI 基线 | 完成确定值进度条绘制/测量；无不确定动画/无障碍/输入语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-154 | 可选媒体 UI 模块：`LIBLIUI_BUILD_MEDIA_UI` 与 `libliui_media_ui`/`_static` target，NowPlaying 卡片（公开 UI Label/Progress/Canvas）、C ABI/C++26 封装、ABI 与 Wayland 测试；`media`/`media-static` 预设包含 media_ui | 完成基础媒体 UI 卡片；无播放控制按钮/队列/交互、无媒体 core 依赖；provider 等其余模块仍待；A-22/B-17、B-123、B-153 |
| B-155 | 可选本地 provider 模块：`LIBLIUI_BUILD_MEDIA_PROVIDERS`（需 media_local）与 `libliui_media_providers`/`_static` target；基于 media_local 的 title/artist/path ASCII 大小写不敏感搜索，C ABI/C++26 封装；`media`/`media-static` 预设包含 providers，ABI/安装/测试 | 完成本地 provider 搜索；无网络/账号/远端 provider、无缓存/索引；远端与其余媒体模块仍待；A-22/B-17、B-148 |
| B-156 | 公开 UI Badge 绘制子集：`libliui_ui_badge_measure`/`draw` 与 C++26 `BadgeDesc`；neutral/accent/danger tone、20px 高、label width+16px、居中 clip；扩展 Wayland 控件测试与 ABI 基线 | 完成徽标绘制/测量；无图标/交互/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-157 | 公开 UI Radio 绘制子集：`libliui_ui_radio_measure`/`draw` 与 C++26 `RadioDesc`；18px 圆形、checked 内点、hover/pressed/focus/disabled、标签与焦点环；扩展 Wayland 控件测试与 ABI 基线 | 完成单选控件绘制/测量；无组互斥/键盘选择/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-158 | 公开 UI Avatar 绘制子集：`libliui_ui_avatar_measure`/`draw` 与 C++26 `AvatarDesc`；圆形头像、短 label、neutral/accent/danger tone、默认 32px、居中裁剪；扩展 Wayland 控件测试与 ABI 基线 | 完成头像绘制/测量；无图片/在线状态/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-159 | 公开 UI Banner 绘制子集：`libliui_ui_banner_measure`/`draw` 与 C++26 `BannerDesc`；可选 title/message/icon、tone、显式换行、360px 宽卡片；扩展 Wayland 控件测试与 ABI 基线 | 完成内联通知卡片绘制/测量；无动作按钮/关闭/事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-160 | ICC image description API：`LIBLIUI_CORE_COLOR_MODE_ICC`、`libliui_core_window_set_color_icc` 与 C++26 `Window::set_color_icc`；检查 `icc_v2_v4`、memfd profile、ICC creator；KWin 未广告 feature，返回 UNSUPPORTED，成功路径未验证 | 完成 ICC 创建公开 API；成功/失败回调路径未验证，待支持 ICC 的 compositor；真实 HDR 仍待；A-22/B-17、B-133、B-147 |
| B-161 | 公开 UI Icon 绘制子集：`libliui_ui_icon_measure`/`draw` 与 C++26 `IconDesc`；name/size/theme color、默认 20px；扩展 Wayland 控件测试与 ABI 基线 | 完成图标绘制/测量，不含状态/交互/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-162 | 公开 UI CalendarGrid/PillarStrip/DateTimePicker 子集：月网格、四/五柱条、年-月-日 时:分选择器；不依赖历法库 | 通用绘制/测量控件；不含交互/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-163 | 可选 `libliui_ui_calendar`：tyme4cpp 桥接公历/农历、四柱/五柱（含刻柱）、年上取月/日上取时/时上取刻候选、日级黄历数据与 420px 卡片、九宫八卦 provider 钩子；新增 `calendar`/`calendar-static` 预设与 tyme 许可登记 | 按用户 2026-12-17 的传统历法/黄历要求；基础 UI 仍不依赖 tyme；未迁入奇门应用盘面/神煞文本；九宫八卦无内置算法；共享目标要求 tyme PIC；A-22/B-17、B-134、B-133 |
| B-164 | 独立农历月网格：`libliui_ui_calendar_lunar_month_cells` 返回 42 格（农历日名主标签/公历日期副标签，跨月标志，闰月校验）；C++26 `lunar_month_cells` | 与公历月网格同级；不交互；农历/黄历应用可由调用方组合；A-22/B-17、B-133、B-134 |
| B-165 | 公开主题追加 wood/fire/earth/metal/water 五行文字色 token；PillarStrip 每柱可选逐字 token，旧 struct_size 回退 text；颜色校验上界改 WATER | 传统历法/黄历的五行显示进入公开主题；不替代语义色；ABI 枚举追加与可选字段兼容旧结构；A-22/B-17、B-133、B-134 |
| B-166 | 公开 `examples/ui-calendar` 黄历/四柱 demo：月网格点击、上月/下月、四/五柱切换、日期时间选择器、五行色柱条与黄历卡片组合；KWin 虚拟会话运行验证 | 给 Agent 提供可运行组合模板；不进入 CTest；不迁入应用专属盘面；A-22/B-17、B-133、B-134 |
| B-167 | 公开 UI List 绘制子集：`libliui_ui_list_measure`/`draw` 与 C++26 `ListDesc`；label/detail/icon、selected/disabled、hovered/focused、48px 行高与卡片测量；扩展 KWin 控件测试与 ABI 基线 | 完成列表绘制/测量；无选择/滚动/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-168 | 公开 UI Table 绘制子集：`libliui_ui_table_measure`/`draw` 与 C++26 `TableDesc`；headers/column widths/row-major cells、hovered/focused/selected 行、32px 表头 + 36px 行高与列内 clip；扩展 KWin 控件测试与 ABI 基线 | 完成表格绘制/测量；无排序/编辑/滚动/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-169 | 公开 UI Breadcrumb/Pagination 绘制子集：`libliui_ui_breadcrumb_*`、`libliui_ui_pagination_*` 与 C++26 `BreadcrumbDesc`/`PaginationDesc`；路径显示、翻页按钮、边界禁用、hover/focus；扩展 KWin 控件测试与 ABI 基线 | 完成导航显示绘制/测量；无点击/事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-170 | 公开 UI Accordion 绘制子集：`libliui_ui_accordion_measure`/`draw` 与 C++26 `AccordionDesc`；折叠分组 expanded/disabled、chevron、hover/focused、显式换行正文；扩展 KWin 控件测试与 ABI 基线 | 完成折叠分组绘制/测量；无点击/动画/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-171 | 公开 UI Popover 绘制子集：`libliui_ui_popover_measure`/`draw` 与 C++26 `PopoverDesc`；title/message/icon、显式换行、width<=0 用 320px、ELEVATED 浮层卡片；定位/箭头/关闭由调用方负责 | 完成浮层卡片绘制/测量；无定位/事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-172 | 公开 UI IconButton 绘制子集：`libliui_ui_icon_button_measure`/`draw` 与 C++26 `IconButtonDesc`；active/hover/pressed/focus/disabled、可设 size/icon_size、默认 36/18px、圆角背景与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成图标按钮绘制/测量；无 tooltip/事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-173 | 公开 UI NumberInput 绘制子集：`libliui_ui_number_input_measure`/`draw` 与 C++26 `NumberInputDesc`；减/加按钮、格式化数值、suffix、hover/focus/disabled、边界禁用与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成数值输入绘制/测量；无文本编辑/步进事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-174 | 公开 UI Stepper 绘制子集：`libliui_ui_stepper_measure`/`draw` 与 C++26 `StepperDesc`；已完成/当前/未来节点、check/数字、连接线与标签测量；扩展 KWin 控件测试与 ABI 基线 | 完成步骤指示绘制/测量；无事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-175 | 公开 UI ProgressRing 绘制子集：`libliui_ui_progress_ring_measure`/`draw` 与 C++26 `ProgressRingDesc`；value 钳制、64/4px 默认、LINE 轨道、ACCENT/FAINT 前景与 disabled；扩展 KWin 控件测试与 ABI 基线 | 完成确定值环形进度绘制/测量；无不确定动画/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-176 | 公开 UI Rating 绘制子集：`libliui_ui_rating_measure`/`draw` 与 C++26 `RatingDesc`；star-fill/star、value/maximum、ACCENT/TEXT_DIM/FAINT、hover/focus/disabled 与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成评分绘制/测量；无点击/键盘处理/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-177 | 公开 UI ColorSwatch 绘制子集：`libliui_ui_color_swatch_measure`/`draw` 与 C++26 `ColorSwatchDesc`；sRGB 填充、selected/hover/focus/disabled、圆角色块与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成色块绘制/测量；无取色/点击/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-178 | 公开 UI Card 绘制子集：`libliui_ui_card_measure`/`draw` 与 C++26 `CardDesc`；title/message/footer/icon、显式换行、width<=0 用 320px、ELEVATED 内联卡片；扩展 KWin 控件测试与 ABI 基线 | 完成内联卡片绘制/测量；无定位/操作/点击/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-179 | 公开 UI Timeline 绘制子集：`libliui_ui_timeline_measure`/`draw` 与 C++26 `TimelineDesc`；time/title/body、active/disabled、连接线/圆点、width<=0 用 360px；扩展 KWin 控件测试与 ABI 基线 | 完成时间线绘制/测量；无交互/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-180 | 公开 UI TreeView 绘制子集：`libliui_ui_tree_view_measure`/`draw` 与 C++26 `TreeViewDesc`；depth 0..8、has-children/expanded chevron、label/detail/icon/selected/disabled/hover/focused、40px 行高与卡片测量；扩展 KWin 控件测试与 ABI 基线 | 完成扁平树绘制/测量；无折叠/事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-181 | 可选远端 media provider 模块 `libliui_media_net`：`libliui_media_net_search`/`result_message` 与 C++26 `RemoteProviderQuery`；基于 libliui_net 的 JSON tracks 搜索、percent-encoded q/headers/回调/错误；共享与静态 target、ABI 基线与 media 预设 | 完成远端 JSON provider 搜索；无账号存储/重试/分页；libcurl 仍为系统动态依赖；A-22/B-17、B-134 |
| B-182 | 公开 UI RangeSlider 绘制子集：`libliui_ui_range_slider_measure`/`draw` 与 C++26 `RangeSliderDesc`；low/high、min/max、LINE/ACCENT 轨道、双滑块、hover/focus/disabled、width 默认 240px 与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成范围滑块绘制/测量；无拖拽/键盘处理/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-183 | 公开 core Canvas 旋转矩形与横向渐变：`libliui_core_canvas_fill_rect_rotated`/`stroke_rect_rotated`/`fill_rect_gradient_horizontal` 与 C++26 封装；扩展 Canvas 测试、core ABI 符号/头快照 | 补强公开 Canvas 原语；无路径/三角/图像等其余原语；A-22/B-17、B-134 |
| B-184 | 公开 UI MenuButton 绘制子集：`libliui_ui_menu_button_measure`/`draw` 与 C++26 `MenuButtonDesc`；Button + 尾部 chevron、label/icon、kind/state、hover/pressed/focus/disabled；扩展 KWin 控件测试与 ABI 基线 | 完成菜单触发按钮绘制/测量；无菜单打开/选择/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-185 | 公开 core Canvas 角度渐变与 shimmer：`libliui_core_canvas_fill_rect_gradient_angled`/`draw_shimmer`、`libliui_core_shimmer` 与 C++26 封装；扩展 Canvas 测试与 ABI 基线 | 补强公开 Canvas 原语；无路径/三角/图像/其余 shader 效果；A-22/B-17、B-134 |
| B-186 | 公开 core Canvas wave 原语：`libliui_core_canvas_draw_wave` 与 C++26 `Canvas::draw_wave`；filled 钳制、amplitude/wavelength/phase、双色 foreground/rest；扩展 Canvas 测试与 ABI 基线 | 补强公开 Canvas 原语；无路径/三角/图像等其余原语；A-22/B-17、B-134 |
| B-187 | 公开 UI ColorPalette 绘制子集：`libliui_ui_color_palette_measure`/`draw` 与 C++26 `ColorPaletteDesc`；sRGB 色块网格、columns、selected/hover/focus、swatch_size 默认 24px 与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成调色板绘制/测量；无取色/点击/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-188 | 公开 UI MenuBar 绘制子集：`libliui_ui_menu_bar_measure`/`draw` 与 C++26 `MenuBarDesc`；条目、selected/open、hover/focus、disabled、SURFACE 顶栏与焦点环；扩展 KWin 控件测试与 ABI 基线 | 完成菜单栏绘制/测量；无菜单打开/选择/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-189 | 公开 core Canvas 四角独立圆角填充：`libliui_core_canvas_fill_rect_radii` 与 C++26 `Canvas::fill_rect_radii`；radii 顺序 TL/TR/BR/BL、有限且 >=0；扩展 Canvas 测试与 ABI 基线 | 补强公开 Canvas 原语；无路径/三角/图像等其余原语；A-22/B-17、B-134 |
| B-190 | 公开 UI SplitButton 绘制子集：`libliui_ui_split_button_measure`/`draw` 与 C++26 `SplitButtonDesc`；主/箭头独立 state、分隔线、chevron、primary/secondary/ghost 与 focus/disabled；扩展 KWin 控件测试与 ABI 基线 | 完成拆分按钮绘制/测量；无菜单/点击/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-191 | 可选 media accounts 模块 `libliui_media_accounts`：`libliui_media_accounts_*` 与 C++26 `Account`/`Accounts`；内存账号表、id 唯一替换、set/remove/count/get/find、token 尽力擦除；共享/静态 target、ABI 基线与 media 预设 | 完成内存账号注册表；无持久化/OS keyring/OAuth；A-22/B-17、B-134 |
| B-192 | 公开 core Canvas 阴影变体：`libliui_core_canvas_draw_shadow_rotated`/`draw_shadow_cutout` 与 C++26 封装；旋转角、cutout 遮罩；扩展 Canvas 测试与 ABI 基线 | 补强公开 Canvas 原语；无路径/三角/图像等其余原语；A-22/B-17、B-134 |
| B-193 | 公开 UI StatusBar 绘制子集：`libliui_ui_status_bar_measure`/`draw` 与 C++26 `StatusBarDesc`；左右可选文本、SURFACE 条、高 28px 与内容测量；扩展 KWin 控件测试与 ABI 基线 | 完成状态栏文本绘制/测量；无进度/交互/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-194 | 黄历 JSON 导出：`libliui_ui_calendar_almanac_json`/`_destroy` 与 C++26 `almanac_json`；输出 datetime/字段/数组/lists_truncated；扩展 ui_calendar ABI 与测试 | 完成日级黄历导出；无打印排版/搜索/设置；九宫八卦内置算法仍无；A-22/B-17、B-134 |
| B-195 | 公开 UI AppBar 绘制子集：`libliui_ui_app_bar_measure`/`draw` 与 C++26 `AppBarDesc`；title/subtitle、leading/trailing icon、默认 56px、底部边框与内容测量；扩展 KWin 控件测试与 ABI 基线 | 完成顶部应用栏绘制/测量；无动作/事件/无障碍语义；其余公开控件仍待；A-22/B-17、B-134 |
| B-196 | 黄历日期范围搜索：`libliui_ui_calendar_search` 与 C++26 `search_almanac`；闭区间字段/神煞/宜忌 ASCII 不区分大小写匹配、回调与匹配计数；扩展 ui_calendar ABI 与测试 | 完成关键字范围搜索；无设置/打印排版；九宫八卦内置算法仍无；A-22/B-17、B-134 |
| B-197 | 公开 UI SearchField 绘制子集：`libliui_ui_search_field_measure`/`draw` 与 C++26 `SearchFieldDesc`；搜索图标、value/placeholder、清除图标、hover/focus/disabled 与焦点描边；扩展 KWin 控件测试与 ABI 基线 | 完成搜索框绘制/测量；无编辑/清除/提交事件；其余公开控件仍待；A-22/B-17、B-134 |
| B-198 | 公开 UI 控件画廊示例 `examples/ui-gallery`：组合公开控件子集并新增 `libliui_ui_gallery` target；KWin 虚拟会话验证 | 仅展示/视觉检查，无交互/测试注册；公开控件其余交互/无障碍语义仍待；A-22/B-17、B-134 |
| B-199 | 公开 UI ScrollArea 绘制子集：`libliui_ui_scroll_area_measure`/`draw` 与 C++26 `ScrollAreaDesc`；内容回调、viewport 裁切、纵横 scrollbar、偏移钳制与嵌套使用；扩展 KWin 控件测试与 ABI 基线 | 完成滚动视口绘制/测量；无滚轮/拖拽/焦点/无障碍事件；其余公开控件仍待；A-22/B-17、B-134 |
| B-200 | 黄历中文文本导出：`libliui_ui_calendar_almanac_text`/`_destroy` 与 C++26 `almanac_text`；中文标签多行文本覆盖日期/四柱/神煞/宜忌；扩展 ui_calendar ABI 与测试 | 完成可打印文本导出；无打印排版/设置；九宫八卦内置算法仍无；A-22/B-17、B-134 |
| B-201 | 可选账号 keyring 模块：`libliui_media_accounts_keyring` 基于 libsecret 默认集合与 `org.libliui.MediaAccount` schema 做 save/load；token 作为 keyring secret；共享/静态 target、ABI 与头快照；预设 media 开启；测试默认跳过 | 完成账号持久化与 target 拆分；OAuth/刷新仍无；不做日志/token 输出；A-22/B-17、B-134 |
| B-202 | 公开控件里程碑：当前内部 `Ui` 控件均有 draw-only 公开 C ABI/C++26 子集；长期目标“其余控件公开封装”标记完成；画廊示例加入 ScrollArea 内容回调并说明交互/无障碍语义仍为后续边界 | 公开控件 API 封装完成；交互/无障碍语义、OAuth、真实设备验证仍待；A-22/B-17、B-134 |
| B-203 | 可选 OAuth 2.0 PKCE 辅助模块：`libliui_media_oauth` 生成 S256 verifier/challenge、authorization URL、授权码交换与 refresh token；共享/静态 target、ABI 与测试；媒体预设开启 | 完成 PKCE 辅助；浏览器/loopback 回调、state 校验、令牌存储与 discovery 由调用方负责；A-22/B-17、B-134 |
| B-204 | OAuth loopback/state：`libliui_media_oauth` 增加 loopback 回调监听、结果对象与 state 生成；一次 wait 消费一个回调；C++26 `OAuthLoopback` 与本地 socket 测试 | 完成本机回调接收与 state 生成；浏览器启动、state 校验、令牌存储与 discovery 仍由调用方负责；A-22/B-17、B-134 |
| B-205 | OAuth 浏览器/state：`libliui_media_oauth` 增加 `open_browser`（xdg-open，缺失返回 UNSUPPORTED）与 `state_equal`（常量时间）；C++26 封装与伪 xdg-open 测试 | 完成浏览器启动与 state 比较辅助；完整流程编排、令牌绑定与 discovery 仍待；A-22/B-17、B-134 |
| B-206 | OAuth 完整流程编排：`libliui_media_oauth_run_flow`/C++26 `run_oauth_flow` 串起 PKCE/state、loopback、授权 URL、open 回调、state 校验与换码；回调错误/state 不匹配 INVALID_STATE、超时 PLATFORM；注入 open 回调测试 | 完成原生授权码流程编排；令牌绑定/刷新策略与 discovery 仍待；A-22/B-17、B-134 |
| B-207 | OAuth token JSON：`libliui_media_oauth_token_to_json`/`token_from_json`/`json_destroy` 与 C++26 封装；完整 token 往返；供账号/keyring 绑定 | 完成 token 序列化；账号绑定/自动刷新策略与 discovery 仍待；A-22/B-17、B-134 |
| B-208 | OAuth 账号绑定：新增 `libliui_media_oauth_accounts`（bind/token），token JSON 写入 accounts token 字段并按 id 取回；共享/静态 target、ABI 与测试 | 完成账号绑定与 keyring 组合路径；自动刷新/discovery 仍待；A-22/B-17、B-134 |
| B-209 | OAuth token 过期判断：token 追加 `expires_at`/`has_expires_at`，JSON/ABI 保留，换码/刷新按 expires_in 计算；`token_refresh_due`/`refresh_due` 提供 now+skew 判断 | 完成过期元数据与到期判断；自动刷新执行、账号更新与 discovery 仍待；A-22/B-17、B-134 |
| B-210 | OAuth 到期自动刷新：`libliui_media_oauth_accounts_refresh_if_due` 按 expires_at+skew 判断，未到期不触网，到期后刷新/合并字段并回写账号；C++26 封装与本地 endpoint 测试 | 完成到期刷新与账号回写；OAuth discovery 与其余媒体模块仍待；A-22/B-17、B-134 |
| B-211 | OAuth discovery：`libliui_media_oauth_discover` 按 RFC 8414 构造 well-known URL、校验 issuer 并解析 authorization/token/registration/jwks/revocation 端点；C++26 `discover` 与本地 metadata 测试 | 完成 RFC 8414 discovery；其余媒体模块与真实设备验证仍待；A-22/B-17、B-134 |
| B-212 | 可选 LRC 歌词模块：`libliui_media_lyrics` 解析 time tags/元数据/多标签/offset 语义并支持 line_at；共享/静态 target、ABI 与测试 | 完成普通 LRC 解析；逐字增强时间戳、翻译/下载仍待；A-22/B-17、B-134 |
| B-213 | 可选 M3U/M3U8 播放列表模块：`libliui_media_playlist` 解析/格式化 EXTINF 时长/标题与路径；共享/静态 target、ABI 与测试 | 完成普通播放列表解析；相对路径解析/HLS 分段等仍待；A-22/B-17、B-134 |
| B-214 | 可选内嵌封面模块：`libliui_media_cover` 用 TagLib 通用 PICTURE 属性提取首张封面数据/MIME/描述/图片类型；共享/静态 target、ABI 与测试 | 完成内嵌封面提取；目录封面查找/解码/缩放仍待；A-22/B-17、B-134 |
| B-215 | 可选内存媒体库模块：`libliui_media_library` 按 uri 增改删查、跨字段 ASCII 不区分大小写搜索；共享/静态 target、ABI 与测试 | 完成内存目录与搜索；持久化/文件系统扫描仍待；A-22/B-17、B-134 |
| B-216 | 公开 Canvas 纹理：`libliui_core_canvas_create_texture`/`draw_texture`/`libliui_core_texture_destroy` 与 C++26 `Texture`；预乘 RGBA8 像素、圆角/着色/旋转绘制；纹理须在应用销毁前释放 | 完成公开图像纹理绘制；路径/多边形/解码集成仍待；A-22/B-17、B-134 |
| B-217 | 公开 UI Image 控件：`libliui_ui_image_measure`/`draw` 与 C++26 `ImageDesc`；core 纹理、默认尺寸、零 tint 白色、圆角；core 追加纹理尺寸查询 | 完成纹理 Image 绘制；解码/源矩形/命中测试仍待；A-22/B-17、B-134 |
| B-218 | 可选媒体元数据模块：`libliui_media_metadata` 用 TagLib 读取标签与音频属性；共享/静态 target、ABI 与测试 | 完成元数据读取；封面提取/标签写入等仍待；A-22/B-17、B-134 |
| B-219 | playlist/library → media_core track 转换：`to_tracks`/`tracks_destroy`；未知时长转 0、空路径拒绝 | 完成播放队列转换；播放器联动/持久化仍待；A-22/B-17、B-134 |
| B-220 | 播放列表文件 IO：`libliui_media_playlist_load_file`/`save_file` 读写 M3U 文本；C++26 文件封装 | 完成 M3U 文件读写；相对路径解析/HLS 等仍待；A-22/B-17、B-134 |
| B-221 | 媒体模块 target/静态审计：17 个现有可选 `libliui_media_*` 均提供共享与 `_static` 目标；media-static 119/119 | 关闭长目标“其余媒体模块按 target 拆分/声明静态”；仅物理触控与真实 HDR 手动验证保持开放；A-22/B-17、B-134 |
| B-222 | 真实 HDR/宽色域显示器端到端：AOC DP-3 真实 Plasma/KWin 6.8.4 会话启用 HDR/WCG，四种颜色描述均 applied，输出/preferred primaries=6，测试后恢复 SDR | 真实 HDR 验证完成；真实 ICC 因 KWin 未广告 icc_v2_v4 仍开放；物理触控仍开放；A-22/B-17、B-134 |
| B-223 | ICC 成功路径：Weston 15.0.1 有效 sRGB profile 通过 set_color_icc 并 applied；补 fractional-scale 1x 回退、ready v1、Vulkan pass-through 颜色空间；测试支持 --icc | ICC 成功路径与真实 HDR 均关闭；仅物理触控手工验证仍开放；A-22/B-17、B-134 |
| B-224 | 物理触控等硬件手动验证与 Windows/公开 UI 交互无障碍降为延后 TODO，无限期不排期；长期目标主清单清零 | 用户明确非主要任务、只列 TODO；后续主任务按完成处理；真实硬件可用时再补；A-22/B-17、B-134 |
| B-225 | 建立 Arch Linux GitHub Actions 门禁：`scripts/ci.sh` 覆盖 10 个预设、文档链接与空白检查；安装 `lld` | 主回归不再依赖手工逐预设；KWin/Wayland 集成仍手工；A-22/B-17、B-134 |
| B-226 | 自动化安装消费者 smoke：`static`/`media-static` 安装临时前缀，外部 CMake 消费共享/静态 core、UI、media metadata；修复 media_library/metadata 未安装及 config 依赖/组件标志缺失 | 安装后可发现性与静态依赖回归覆盖；KWin 集成仍手工；A-22/B-17、B-134 |
| B-227 | ASan/UBSan 回归与 ABI 边界修复：公开 result/theme/canvas 枚举参数按 32 位值接收并校验；补 theme 测试泄漏修复、media.bad_input 固定+随机语料、media.audio_output LSan 豁免；asan 32/32、media-asan 87/87 | 枚举越界 UB 与解析器坏输入回归已覆盖；LSan 在 libpipewire 单测豁免需保留说明；A-22/B-17、B-134 |
| B-228 | 运行时压力与性能基线：`media.stress` 1000 次生命周期，`bench` Release 预设 + taskset、M3U/LRC/JSON/布局/Player/Library/Application 计时；文档 `docs/PERFORMANCE.md` | 纯 CPU 基线已建立；GPU/文本 shaping/Wayland 帧时间仍需 KWin 集成；A-22/B-17、B-134 |
| B-229 | 公开 UI 边界复核：v0.1 只冻结 draw-only 集；交互/焦点/命中测试/无障碍由应用层负责或后续独立设计；新增 PUBLIC-UI-CONTRACT 与冻结证据清单 | 避免在无消费者时冻结交互 ABI；未来交互层需重新设计/追加；A-22/B-17、B-134 |
| B-230 | 第二验证源：OpenWrt x86-64-v3 路由器 Arch 容器跑通全部 10 预设；GitHub Actions 同步成功（含安装 smoke、asan、media-asan） | 双环境独立回归建立；路由器 Docker legacy builder 问题用 run+commit 规避；A-22/B-17、B-134 |
| B-231 | 核心富文本排版基础：`libliui_text_style` bold/underline flag；`libliui_core_text_run` 段落 measure/draw/hit-test；复用 UAX #9/#14、HarfBuzz；per-run role/color/bold/underline/tag；C++26 `TextRun/TextLayout/TextHit`；`shape_directed` 内部实现 | 为 App 层富文本提供通用 core 基础；不引入 Qt/Pango；颜色不拆 shaping；`text_layout` 头/符号基线追加；B-17、B-134 |
| B-232 | 公开 UI Document：只读 block/run 文档模型，主题 role/color、段落间距/缩进、自动折行、run link 命中，`measure/draw/link_at` + C++26 封装 | 优先满足奇门 App 的详情/帮助/说明文本需求；draw-only、无光标/选择/焦点/AT-SPI；复用 core text_layout；B-17、B-134 |
| B-233 | 公开 UI Splitter：水平/垂直分栏、ratio、三矩形几何、8px 最小命中带、非活动/hover/focus/drag handle；C++26 封装；应用负责拖动/焦点/持久化 | 满足奇门 App 的主分栏布局需求；draw-only、无事件/无障碍；B-17、B-134 |
| B-234 | 公开 UI DocumentTable：row-major Document cells、显式列宽、按内容测行高、selected HOVER 底、整格/run link 命中，`measure/draw/link_at` + C++26 封装 | 满足奇门命理表的富文本单元格需求；不含 span/排序/编辑/滚动/选择事件；复用 Document；B-17、B-134 |
| B-235 | 公开交互辅助：core run 段落字节位置命中/bidi 选择矩形；Document block/byte 位置与选择绘制；DocumentTable cell 命中；Splitter 拖动 ratio；C++26 封装 | 为应用层提供无状态交互几何，不让库拥有事件/焦点/AT-SPI；bidi 选择按视觉段；不改变既有 ABI；B-17、B-134 |
| B-236 | 奇门原生只读垂直切片：`LIBLIUI_BUILD_QIMEN_EXAMPLE` 可选示例，固定真实 ChartData、3x3 九宫、Document 详情、DocumentTable 四柱、Splitter 指针拖动；不引入 Qt | 验证 libqimen 与公开 libliui 组合；暴露时间选择/宫位联动/AT-SPI/持久化等 App 缺口；示例默认关闭；B-17、B-134 |
| B-237 | 奇门切片 App 状态第一批：时间 ±1 时/±1 日、盘型循环、自动/阳遁/阴遁局数循环与重排；排盘失败保留上一盘并显示错误；工具栏用公开 Button 绘制 + 应用层 pointer 命中 | 先打通真实产品操作闭环；应用状态留 App 层；不新增 libliui ABI；B-17、B-134 |
| B-238 | 奇门切片宫位交互：九宫格 pointer 命中、选中宫位高亮、右侧 Document 宫位详情与盘型标题联动 | 打通盘面到详情的 App 层闭环；geometry/点击共用 palette 网格；不新增 libliui ABI；B-17、B-134 |
| B-239 | 奇门切片历史/设置持久化：App 层 JSON（nlohmann_json），历史保存当前时间/盘型/局数并载入最近一条；设置保存暗/亮主题与 Splitter 比例；临时文件+rename，损坏安全回退 | 先建立可恢复状态闭环；历史列表/收藏/笔记/迁移仍后续；不进入 libliui ABI；B-17、B-134 |
| B-240 | 公开 List 命中辅助：`libliui_ui_list_item_at` 按固定行高/padding 返回 item index；App 历史面板用 List 绘制最近 8 条并点击载入 | 为 List 提供无状态交互几何；不新增事件/选择所有权；历史收藏/备注后续；B-17、B-134 |
| B-241 | 奇门历史收藏：历史面板右键命中条目切换 favorite 并写回 history.json；List check 图标显示收藏；storage 测试覆盖 favorite round-trip | 收藏/快速识别历史闭环；备注编辑和迁移后续；不新增 libliui ABI；B-17、B-134 |
| B-242 | 奇门历史备注编辑：公开 TextField 绘制 + App 层 text_input/KeyEvent；Enter 保存、Esc 取消并写回 history.json；H/N/S 快捷键 | 补齐历史备注闭环；文字输入/IME 仍由应用层持有；不新增 libliui ABI；B-17、B-134 |
| B-243 | 奇门历史跨版本迁移：新历史为空时读取旧 Qt 路径 `$XDG_DATA_HOME/DiTianTai/YinPanQiMen/history.json` 并写入新路径；仅迁移当前字段子集，不迁移旧 settings.ini | 兼容旧 App 历史入口；保留旧字段/完整迁移后续；不新增 libliui ABI；B-17、B-134 |
| B-244 | 奇门切片 App 层键盘焦点：Tab/Shift+Tab 在工具按钮/九宫/历史列表切换，方向键/Enter/Space 激活；使用公开 Button/List focused 状态 | 先完成可用键盘交互；公共焦点/无障碍接口仍后续；不新增 libliui ABI；B-17、B-134 |
| B-245 | 奇门历史列表分页：最近 8 条一页，滚轮/PageUp/PageDown 翻页，选中项自动保证可见 | 历史超过 8 条后的可用性；不改 JSON 格式；不新增 libliui ABI；B-17、B-134 |
| B-246 | DocumentTable 跨行跨列：desc 末尾追加 row/column span 数组，0=1，合并布局/绘制/命中返回 origin；旧 struct_size 兼容 | 补齐公开表格通用能力；排序/编辑/滚动与 App 真实使用后续；无新符号；B-17、B-134 |
| B-247 | 奇门设置恢复上一盘：settings.json 增加 chart 对象（时间/盘型/自定义局数/阴阳）；启动时恢复，rebuild 后写回 | 启动即回到上次盘面；不替代历史，不新增 libliui ABI；B-17、B-134 |
| B-248 | 奇门历史导出/导入：历史面板底部按钮导出到 `$XDG_DATA_HOME/libliui-qimen/qimen-history.json`；导入按 createdAt+title 去重合并并写回 history.json | 补齐历史备份/迁移入口；复用 JSON 存储，不新增 libliui ABI；B-17、B-134 |
| B-249 | 奇门切片视觉：App 层窗口暗角 backdrop；选中宫 300ms accent 闪光，Application::post 帧泵驱动；不新增 libliui ABI | 先有视觉反馈/backdrop 体验；原生 Vulkan backdrop 与通用动画 API 仍后续；B-17、B-134 |
| B-250 | DateTimePicker 字段命中 + App 直接时间选择器：`libliui_ui_date_time_picker_field_at` 返回字段 0..4/5；App 时间焦点左右换字段、上下调整并重排 | 公开无状态命中辅助；状态/编辑仍由 App 持有；不改变 draw-only 边界；B-17、B-134 |
| B-251 | 奇门历史删除：历史面板“删除”按钮与 Delete 键删除选中条目并写回 history.json，选中项/分页钳制 | 历史管理闭环；按钮点击坐标未在 fake input 中验证；不新增 libliui ABI；B-17、B-134 |
| B-252 | DocumentTable cell_rect：`libliui_ui_document_table_cell_rect` 返回坐标相对表格的合并矩形与 origin（隐藏单元格解析 origin）；C++ 封装 | 为表格编辑/滚动/选择提供通用几何；排序/编辑/滚动仍后续；B-17、B-134 |
| B-253 | 奇门 App 光标与动态标题：控件/宫位/历史面板 pointer、Splitter e-resize、备注 text；窗口标题含盘面时间与盘型 | 提升指向反馈与窗口可识别性；应用层调用公开 Window API；不新增 ABI；B-17、B-134 |
| B-254 | 奇门 App Splitter 键盘焦点：Tab 焦点链加入 Splitter，左右键调整 ratio 并持久化；指针命中手柄同步焦点 | 补齐公开 Splitter 的 App 层键盘操作；不新增 libliui ABI；B-17、B-134 |
| B-255 | 奇门盘面存盘/读盘：storage `save_archive/load_archive` 写 `$XDG_DATA_HOME/libliui-qimen/chart.json`；App 头部存盘/读盘按钮恢复选项 | 补齐单盘存档入口；无文件对话框，固定路径；不新增 libliui ABI；B-17、B-134 |
| B-256 | 奇门命理主表：MingLi 盘以公开 DocumentTable 5 列 9 行显示十神/四柱/藏干/纳音/地势/自坐/空亡/神煞 | 使用表格能力呈现真实领域数据；命理下钻/大运流年后续；不新增 libliui ABI；B-17、B-134 |
| B-257 | 奇门盘型摘要：山向向度/山名/黄泉/年，穿壬贵人/用神/年命/三传加入右侧 Document | 让非时/刻盘有可读摘要；穿壬十二位外圈和三传完整表格后续；不新增 ABI；B-17、B-134 |
| B-258 | 奇门历史排序：收藏优先/最近优先切换；history_order 统一列表/命中/分页/选中可见性 | 提升历史查找；排序只在内存，不改 history.json 顺序；不新增 ABI；B-17、B-134 |
| B-259 | 奇门命理大运/流年：MingLi 盘“运程/主表”切换；5 列 DocumentTable + ScrollArea，支持 --mingli-dayun 启动参数 | 补齐命理下钻第一层并展示表格滚动；流月/流日/流时后续；不新增 ABI；B-17、B-134 |
| B-260 | 奇门穿壬外环：ChuanRen 盘“外环/主表”切换；5 列 DocumentTable + ScrollArea 显示 12 位天盘支/干/天将/建除；--chuanren-ring 验证参数 | 补齐穿壬外环展示并继续表格滚动；外环图上盘面绘制和交互后续；不新增 ABI；B-17、B-134 |
| B-261 | 命理大运/流年选择：缓存表格行矩形，pointer 按 ScrollArea offset 命中；点击大运/流年更新 mingli_dayun/mingli_year 并高亮选中行 | 让运程视图可下钻；流月/流日/流时后续；不新增 ABI；B-17、B-134 |
| B-262 | DocumentTable cell_neighbor：up/down/left/right 无状态移动，隐藏单元格解析 origin，边界 miss；C++ 封装 | 为表格键盘焦点/选择提供导航几何；不拥有焦点/事件；B-17、B-134 |
| B-263 | 命理流月表：运程视图追加 4 列流月（公历月/节气/干支），与流年表共同置于 ScrollArea | 补齐流月展示；流月点击下钻流日/流时后续；不新增 ABI；B-17、B-134 |
| B-264 | 命理流月选择：缓存流月表行矩形，pointer 按 ScrollArea 偏移命中；点击行设置 mingli_month/mingli_year 并高亮选中月 | 为流月下钻流日/流时做准备；不新增 ABI；B-17、B-134 |
| B-265 | 命理流日：选中流月后显示 3 列流日表（日/公历/干支），行缓存点击设置 mingli_day；年/月选择变化重置 day | 继续命理下钻；流时表/直接日期选择后续；不新增 ABI；B-17、B-134 |
| B-266 | 命理流时表：选中流日后显示 2 列流时表（时/干支），与运程表共用 ScrollArea | 命理下钻展示继续补齐；流时选择/完整点击下钻后续；不新增 ABI；B-17、B-134 |
| B-267 | 奇门山向快捷参数：`[`/`]` 向度、`,`/`.` 副盘、`-`/`=` 年份，重排并显示摘要/提示 | 在不增加布局行的情况下让 ShanXiang 可调；无可见控件，快捷键需文档提示；不新增 ABI；B-17、B-134 |
| B-268 | 奇门穿壬快捷参数：`[`/`]` 贵人（自动/阳贵/阴贵）、`,`/`.` 时家/刻家、`-`/`=` 自选局，重排并显示状态 | 复用山向快捷键模式；无可视控件但摘要有提示；不新增 ABI；B-17、B-134 |
| B-269 | 奇门命理性别：显示乾造/坤造；`[`/`]` 切换 options.gender 并重排 | 补齐命理基础选项；命理姓名/出生时间等后续；不新增 ABI；B-17、B-134 |
| B-270 | 奇门盘面摘要复制：C 快捷键调用 Window::copy_text 复制 ChartData::to_accessible_summary() | 提供可访问文本摘要的 App 入口；不是完整 AT-SPI 节点暴露；不新增 ABI；B-17、B-134 |
| B-271 | 奇门帮助面板：F1 切换右侧快捷键说明，Esc 优先关闭帮助 | 让分散快捷键可发现；不新增 ABI；B-17、B-134 |
| B-272 | 公开无障碍节点快照桥接：`libliui_ui_a11y_*` 接受扁平节点（角色/名称/值/矩形/状态/文本）并复用内部 AT-SPI bridge；C++ `AccessibilityBridge` | 将无障碍从纯边界推进到可发布的公开能力；App 节点树和 DoAction/Value 请求暴露后续；B-17、B-134 |
| B-273 | 奇门 App 无障碍节点树：窗口/工具栏/时间字段/九宫/分栏/盘面摘要通过公开 `libliui_ui_a11y_*` 发布；动作请求暂未消费 | 打通公开桥接的真实 App 消费；DoAction/Value/Text 和语音动作后续；B-17、B-134 |
| B-274 | 公开无障碍 DoAction 请求：`libliui_ui_a11y_take_activation_requests` 回调取出节点 id；App 路由按钮/宫位/焦点动作 | 让 AT-SPI 动作能驱动已有 App 状态；Value/Text 请求后续；B-17、B-134 |
| B-275 | 公开无障碍 Value 请求：`libliui_ui_a11y_take_value_requests` 回调 node id + 0..1 值；App 路由分栏与时间字段 | 让 AT-SPI Value 能改变现有 App 状态；Text/Selection 请求后续；B-17、B-134 |
| B-276 | 奇门历史面板无障碍节点：动作按钮 600..603 与可见行 700+index；动作路由到现有历史操作 | 扩展已发布节点树；Text 请求和表格编辑仍后续；B-17、B-134 |
| B-277 | 公开无障碍 Text 请求：选择/滚动请求回调；App 备注输入节点 604；ABI 仅追加 | 补齐 Text 接口；备注选择状态未接入，后续可在不破坏 ABI 下追加；B-17、B-134 |
| B-278 | 心盘单宫编辑器：E 打开；五字段键盘/按钮编辑；Enter 应用单宫、F5 以锚点宫推算全盘；Esc 取消 | 让心盘从只读变为可编辑；编辑结果只作用于当前 ChartData，不写回 options/history；不新增 ABI；B-17、B-134 |
| B-279 | 命理运程表键盘焦点：FocusTarget::mingli，方向键移动单元格，Enter 选择大运/流年，绘制焦点环 | 补齐表格键盘导航的 App 层语义；排序/编辑仍由 App 数据层负责；不新增 ABI；B-17、B-134 |
| B-280 | 命理出生时间：命理盘时间选择器编辑 `options.mingli_time`；JSON 增 gender/name/mingliTime 字段；旧文件缺省回退 time | 让命理使用独立出生时间并持久化；App 层变更、无 ABI 变化；B-17、B-134 |
| B-281 | 命理姓名编辑：F2 TextField、Enter 保存/Esc 取消、写入 options.name；无障碍节点 605 | 补齐命理输入；姓名长度/校验仍由 App 缓冲与存储负责；不新增 ABI；B-17、B-134 |
| B-282 | 心盘编辑历史持久化：HistoryEntry 保存/恢复 xinpanFill/xinpanCells；rebuild 重放；时间/局/盘型切换清空 | 让心盘编辑可随历史导入导出；设置/存档 JSON 不持久化心盘编辑；不新增 ABI；B-17、B-134 |
| B-283 | 心盘编辑器无障碍节点：字段 1030..1034、按钮 1000..1022；DoAction 驱动字段切换/应用/取消/推算全盘 | 扩展 App 节点树；无 ABI 变化；B-17、B-134 |
| B-284 | 奇门选项持久化补齐：设置/历史/存档 JSON 增山向/穿壬/金口诀字段并校验；缺省回退默认值 | 修复快捷参数重启丢失；无 ABI 变化；B-17、B-134 |
| B-285 | 心盘存档持久化：ArchiveData 保存/读取 xinpanFill/xinpanCells；旧存档缺省兼容 | 补齐单盘存档编辑往返；设置 JSON 不存心盘编辑；无 ABI 变化；B-17、B-134 |
| B-286 | 穿壬起课参数编辑器：F3；用神/贵人/年命/起课法/自选局五字段循环选择；Enter 应用、Esc 取消 | 补齐穿壬完整参数编辑；无 ABI 变化；B-17、B-134 |
| B-287 | 穿壬参数编辑器无障碍节点：字段 1130..1134、按钮 1100..1121；DoAction 驱动字段切换/应用/取消 | 扩展 App 节点树；无 ABI 变化；B-17、B-134 |
| B-288 | 阶段收敛：代码基线 ee40993 完成本地 121/121、路由器 121/121、GitHub CI success、install smoke 7/7；通用表格编辑状态机与原生 backdrop 明确为后续边界 | 长期 App 目标按已实现能力收口；不新增 ABI；B-17、B-134 |
| B-289 | 右侧详情乱码根因：App 层动态字符串生命周期，不是 UTF-8/字体；提升到 draw_details 函数作用域。默认主题改为 light | 纯 App 层修复，无 ABI 变化；主题仍可由用户切换并持久化；B-17、B-134 |
| B-290 | qimen App 请求服务端窗口装饰（set_decoration_mode server_side）并设置 app_id=libliui-qimen；libliui core 默认 CSD 约定不改 | 解决 demo 无边框/无最小化最大化；需要自定义无边框/CSD 的应用仍由公开 API 选择；不新增 ABI；B-17、B-134 |
| B-292 | Demo 范围收敛：盘型仅暴露时盘/刻盘；工具栏使用公开 Select 触发器+App 下拉弹层选择；隐藏盘型仍保留代码但不可达 | 让 `examples/qimen` 回到框架验证 Demo；需要时再逐步启用其他盘型；无 ABI 变化；B-17、B-134 |
| B-293 | 时间选择器自适应：DateTimePicker 测量按字体/主题计算宽度，新增 field_rect 追加符号；App 点击字段打开值列表弹层；年/月/日/时/分可滚动/键盘选择 | 修复字段截断并让调用层免手写宽度；弹层仍 App-owned；B-17、B-134 |
| B-294 | 交互动画：时间/盘型下拉 hover 高亮用 140ms 插值滑移；工具栏/宫位 hover 状态；沿用 App 帧泵 | 增加动态反馈；仍由 App 状态层持有，不新增 ABI；B-17、B-134 |
| B-295 | 下拉 hover 高亮坐标：绝对选项索引转可见行索引（减去 time_menu_first）后绘制 pill | 修复年份/滚动列表高亮跑出弹层；无 ABI 变化；B-17、B-134 |
| B-296 | 九宫按旧 Qt 版重排：八宫三行符号布局，中宫留空；暗干外带、驿马角标；去掉宫号/宫名；无 ABI 变化 | 对齐旧 Qt 观感；仅 App 渲染层；B-17、B-134 |
| B-297 | 默认按钮立体层次：Button 绘制增加软阴影、上下渐变和内描边；状态提示移到工具栏上方独立行 | 改善默认观感；按钮 ABI/状态语义不变；仅 UI 绘制与 App 布局；B-17、B-134 |
| B-298 | 默认 Select 立体外观：轻阴影+上下渐变+内描边，时间选择器与盘型下拉统一 | 让 Select 与 Button 的默认立体层次一致；状态语义/ABI 不变；B-17、B-134 |
| B-299 | 共享原生阴影：`libliui_shadow` + text/texture shadow 新符号；renderer mask_shadow 5×5 alpha mask blur；默认关闭；不改变 `libliui_text_style`/`text_run` 布局 | 字体不是唯一消费者；文字和纹理共用 GPU mask 模糊；旧结构体布局保持追加 ABI；B-17、B-134 |
| B-300 | Demo 字影控件：顶部字影按钮打开浮动面板，复用公开 Slider 绘制 + App 层拖动；实时改浓度/offsetX/offsetY/blur | 验证原生阴影参数可选择；控件在 App 层，无 ABI 变化；B-299 |
| B-301 | 字影面板标题栏拖动：面板位置状态 + press/move/release，clamp 到窗口内；滑块与面板拖动互斥 | 演示自绘 Canvas 控件可拖动/可放置；App 层，无 ABI；B-300 |
| B-302 | 修复 mask_shadow 不可见：emit() 需要 x0/y0/x1/y1 角点，原实现传宽高导致负 rect 被裁剪 | 修复文字/纹理阴影渲染；无 ABI 变化；B-299 |
| B-303 | 阴影采样从 5×5 稀疏高斯改为 17×17 稠密高斯并取消阴影 dither | 修复点阵/矩阵观感；阴影仍只在显式开启时使用；B-299 |
| B-304 | 单色文字阴影改为预模糊 shadow atlas：glyph+size+blur 缓存，CPU 高斯一次生成，shader 单次采样；纹理/彩色 glyph 仍用 mask_shadow 17×17 | 边缘投影而非网格采样叠影；无公共 ABI 变化；B-299、B-303 |
| B-305 | 纹理/图片阴影统一预模糊：纹理创建时保留 alpha；按 texture+blur 缓存 R8 shadow texture；文字/纹理共用 blur_alpha_mask 与单次采样；color glyph 仍 fallback | 统一“影分身”思路，图片/图标同样获得平滑边缘投影；无公共 ABI 变化；B-304 |
| B-306 | 文本 glyph 超采样：Canvas 级 1..4 连续 factor，按 factor× 目标像素栅格化后缩回；默认 1；只影响文字，阴影 atlas 同步 | 解决字体清晰度/DPR 解耦痛点；无结构体 ABI 变化；B-17、B-134 |
| B-307 | 原生 Notepad Demo：内部即时 UI 编辑器 + core Canvas 标题/阴影/超采样；路径栏打开/保存；Ctrl 快捷键、主题、AT-SPI | 作为框架产品级 App 样例，覆盖编辑/IME/剪贴板与自绘效果；无公共 ABI 变化；B-306、B-134 |
| B-308 | Notepad 经典菜单化：文件/编辑/格式/查看/帮助菜单、模态路径对话框、撤销重做、查找/F3、自动换行、字体大小、超采样、状态栏；内部 Ui 补 text_area wrap 与 focus_id | 让 Demo 覆盖传统桌面应用菜单/文件/编辑流程，并补底层缺口；仅内部 UI，无公开 ABI；B-307 |
| B-309 | 多设备输入仲裁：空闲 TouchPointer/TabletPointer 不写入鼠标 x/y/inside/left_down/pressure；`ui.input` 回归 | idle 适配器覆盖鼠标输入会让 Ui 在按压帧末清 active，导致 Notepad 菜单无法点击；只让激活设备写公共字段；B-308 |
| B-310 | text-input-v3 preedit 空值语义：done 批次空 preedit 必须清空合成；Notepad 回调始终写入 FrameInput::preedit；空 preedit 回归 | 空 preedit 曾是“无更新”，切回英文后输入框残留中文合成态；协议每 done 复位，空值为权威清空；B-309 |
| B-311 | 文本 4x 超采样盒式降采样：3x 3×3、4x 2×2 双线性组（覆盖 4×4），2x 单次采样；atlas 边距 2 texel；Notepad 加 --text-oversample | 单次双线性在 4x 只采 2×2，造成锯齿；盒过滤按输出像素覆盖平均；B-306 |
| B-312 | Notepad 格式→阴影：可拖动浮层面板；字号、超采样、文本阴影开关、预览；内部 Ui::text_area 支持可切换 TextStyle 阴影 | 让字体渲染设置集中并可实时预览阴影；无公开 ABI；B-311 |
| B-313 | 文本阴影性能：阴影 mask 独立于正文 text_oversample，按目标分辨率栅格/模糊且去掉阴影亚像素相位；面板字号整数吸附 | 4× 正文阴影按高分辨率 CPU 模糊并随每次字号变化重建，4× 面积×半径使主线程卡顿；阴影是低频效果，目标分辨率足够；B-312、B-311 |
| B-314 | 默认外观过渡：Ui::appearance / appearance_color，pace::steady 175ms + ease::standard，遵循 theme.motion，首次直取目标、重定向续接；阴影开关渐变 alpha/blur/offset | 让渲染状态变化默认自然；不改变控件 ABI；B-312、B-313 |
| B-315 | 新方向 Phase 0：重写 README 并把原技术指标迁入 docs/IMPLEMENTATION-STATUS.md；新增 PRINCIPLES / AGENCY-PROTOCOL / CANVAS-CONTRACT v0；docs/README 重排；ARCHITECTURE 标为迁移期 | 先冻结总纲、Agent/无障碍共同协议与 Canvas 模型，再进入内核实现；A-24～A-27 |
| B-316 | Agency Core 内部原型：World/Node/Command/Event/Time 模型 + JSON-RPC Protocol 处理器；节点改动强制经 set_node 生成事件；Agent/AT Profile 能力差异；nlohmann_json 构建依赖 | 先验证 World 与协议语义，再做公共 C ABI/transport；避免可变节点绕过事件；A-25、B-315 |
| B-317 | Agency Core 公共 C ABI：`libliui_agency` 共享库；节点/命令/事件/时间/会话、JSON-RPC handle、stdio 传输；C11 + stdio 子进程 + ABI 符号/头文件快照测试 | 把内部 World/Protocol 变成可链接、可安装、受 ABI 约束的公共入口；UDS/Grant/AT 投影后续再接；B-316 |
| B-318 | Agency Core Grant 与 UDS：`libliui_agency_grant`（profiles/capabilities）与 `session_create_with_grant`；`session.hello` 只能协商授权 Profile，所有方法按 capability 门禁；单客户端 UDS（0600、同 UID SO_PEERCRED、连接后 unlink）。C 测试与真实 UDS 子进程测试 | 授权是 Session 创建时的宿主决定；UDS 只做本地 IPC 卫生，不替代用户授权；参考 AT-SPI/D-Bus 与本地 capability daemon 的 0600/peer 验证经验；B-317 |
| B-319 | Canvas Core Path v0：内部 `geom::Path` 保留曲线命令，按需自适应展平；精确导数极值边界；直接 winding/even-odd 填充命中，支持多轮廓/孔/自交；公共 `libliui_core_path_*` 与 C++26 `Path`；测试 `core.path` | 先用可靠几何语义固定 Path 对象，再接 GPU；不做对任意路径直接耳切的地基；ABI 追加，旧 Canvas 函数保留；B-315、A-26 |
| B-320 | Canvas Path 填充 v0：4x 垂直超采样 + 水平解析覆盖的 CPU 覆盖率掩码；按 path 实例/版本/填充规则/scale 缓存为纹理，经现有图像 shader 合成；`libliui_core_canvas_fill_path` / C++ `fill_path` 接入窗口 | 先让任意路径可用且 AA 正确，再评估 GPU stencil；掩码可复用于阴影/图层；不接耳切；B-319 |
| B-321 | Canvas 状态栈与 Path 描边：`save/restore` 保存仿射变换、Painter clip 与 alpha；`translate/scale/rotate/set_alpha`；Path 填充/描边使用状态；描边用距离场覆盖率（round join/cap），非均匀变换按 max stretch 近似；真实 Wayland 测试覆盖 | 先确立可组合状态语义；旧图元仅跟随 alpha/clip、变换待迁移；描边 caps/joins 选项与 GPU 优化后续；B-320、B-319 |
| B-322 | Path 描边样式：局部坐标线段四边形 + caps（butt/round/square）/joins（miter/round/bevel）多边形并集，non-zero 填充；miter limit fallback bevel；闭合描边保持内部镂空，仿射变换作用于整个描边；公共 `libliui_core_stroke_style` / `stroke_path_style` | 比距离场更好扩展与几何正确性；复用 Fill 掩码；B-321、B-319 |
| B-323 | Paint v0：`libliui_core_paint` 支持 solid / linear-gradient；渐变端点 path-local，经 Canvas transform 到窗口空间；新增 `KIND_MASK_GRADIENT` shader primitive，从 mask texture 取 alpha 并同 pass 插值渐变；`fill_path_paint` / `stroke_path_paint` | 复用覆盖率 mask，避免为每个路径/paint 重新烘焙颜色；linear 可精确跟随仿射；radial/image 后续；B-322、B-320 |
| B-324 | Paint radial-gradient：`libliui_core_paint` 追加 radius 字段；新增 `KIND_MASK_RADIAL_GRADIENT`；Painter 同时传入中心（窗口/buffer）、local radius 与 buffer→local 逆线性矩阵；shader 在 path-local 空间计算半径并按 mask alpha 合成 | radial 在非均匀 affine 下仍是正确椭圆；不引入 CPU 渐变重烘焙；旧 struct 尺寸对 solid/linear 保持兼容；B-323 |
| B-325 | Paint image：`libliui_core_paint` 追加 image 指针（先复用旧 `libliui_core_texture`），image 矩形 in path-local；`KIND_MASK_IMAGE` 使用 mask + image 两个 texture slot（info.y/info.w）、buffer→local 逆线性映射与 path-local UV；矩形外透明 | 不新增独立 Image 对象前先打通 image paint；与径向共享逆仿射；struct_size 分级兼容旧 solid/linear/radial 调用；B-324 |
| B-326 | Layer v0：full-content render texture，begin_layer/end_layer 交换 Painter 捕获后通过 image 合成；layer alpha 组透明；父 clip/alpha 在合成时生效，父 transform 在 end 恢复；空层清屏，禁止嵌套；C++ Layer | 组透明必须先离屏再统一 alpha（Skia/WHATWG 经验）；路径/Paint 可复用现有 mask 与 image 管线；bounds/mask/filter 与嵌套后续；B-325、B-320 |
| B-327 | Layer bounds：新增 `canvas_begin_layer_bounds` / C++ `begin_layer(...,Rect)`；bounds 为当前 Canvas 局部坐标，transform 后取 AABB，层子 Painter 以 -bounds 原点捕获，end 按 AABB 合成；纹理按区域分配/必要时重建 | full-content Layer 对小区域合成太贵；保持父 clip/alpha 合成语义；蒙版/filter/嵌套后续；B-326 |
| B-328 | Layer path mask：`layer_set_mask(path)` 复制路径，在 begin 的 Canvas 局部坐标/变换下经 PathMaskCache 生成 mask；新增 `KIND_MASKED_LAYER`，同 pass 采样 mask alpha 与 layer texture；空 mask 使整层透明；C++ Layer::set_mask/clear_mask | 复用现有 path coverage，避免 CPU 重新合成；mask 仅 alpha，filter/blend/nested 后续；B-327、B-320 |
| B-329 | Canvas Core 离屏像素回归：`core.canvas_core_offscreen` 用真实 Renderer 断言 solid/linear/radial/image Paint 与 Layer alpha+mask 的 RGBA | 补此前只有 API/shader 编译验证的缺口；实际像素确认 tint×alpha、gradient 方向、mask 裁剪；B-326、B-325、B-323 |
| B-330 | Text v0：`libliui_core_text` / C++ `Text`；创建复制 runs/styles/tags/max_width，无需 Canvas；measure/draw/hit/position/selection 复用现有 text-runs；布局仍依赖 Canvas 字体/shaper，暂不缓存 BuiltLayout | 对应 Pango 可复用 Layout 但需随上下文更新；SkTextBlob 是不可变字形容器，未来可在此基础上加缓存；B-329、B-320 |
| B-331 | Layer blur filter：`layer_set_blur(radius)` 逻辑像素；合成时新增 `KIND_FILTERED_LAYER`，9×9 2D 高斯近似（采样步距 radius/4），可选 path mask、tint、dither；不改层内容；C++ `Layer::set_blur` | GPU blur 常见做法是 separable/mipmap 近似；本项目先做单 pass 近似，避免额外 target 与 pass；像素测试验证中心/扩散；后续可替换为 separable 两 pass；B-328、B-327 |
| B-332 | Agency AT-SPI 投影：独立可选库 `libliui_agency_atspi`，复用现有 AT-SPI bridge；World 快照映射为 a11y 节点，AT DoAction 经 host 侧 `libliui_agency_world_invoke_action` 回 World handler；世界节点使用投影数字 id，根窗口不作为合成应用根 | 复用已验证 D-Bus 细节，保持 Agency 不依赖旧 UI；真实 AT-SPI 集成测试验证树与动作；Value/文本选区 v0 暂不转发；B-331、A-26 |
| B-333 | Material v0：自定义 SPIR-V fragment shader + 固定全屏顶点 shader + filter pipeline layout；复用全局 bindless texture descriptor set，push constant `{vec4 params; uint source_index;}`；Layer 保存 MaterialId，end 前创建 RGBA16F filter texture 并排队 material pass；公开 C++ Material / set_layer_material | 先打通“自定义 GPU 成像法则”的垂直路径，不阻塞 Paint/顶点/参数扩展；Shader 接口需公开文档；当前只用于 Layer filter，Material 需活到引用帧结束；B-331、A-26 |
| B-334 | Material params：`libliui_core_material_set_params` / C++ `Material::set_params`，4 个 finite float，默认 (1,1,1,1)；Renderer Material 保存并由 filter push constant 传给 shader；Material 全局、影响所有使用它的 pass | 让已编译 shader 可参数化而不是每个效果重编；不引入新的 uniform buffer/绑定；后续扩展纹理/更多参数；B-333 |
| B-335 | Image v0：`libliui_core_image` / C++ `Image`，不可变预乘 RGBA8 GPU 图像，nearest/linear 采样；`libliui_core_paint` 末尾追加 `image_object`，旧 `image` texture 字段与旧 struct_size 继续兼容 | 保留 Texture 迁移桥，不破坏既有 Paint；新对象先承担资源与采样，不加入编码/可变更新；采样目前随 Image 固定；对应 SkImage 的不可变资源理念；B-334、B-333 |
| B-336 | 快速 UI 元素第一切片：给现有 C++ `Button/Label/Card/Toggle/Checkbox` 增加一行式 `draw_*` 重载并保留完整 Desc；只改源码头，底层绘制/主题/无障碍不变，无 C ABI 变化 | 落实 A-29 的渐进式披露，不改旧 UI 架构；后续可扩展更多元素和语义变体；A-29、A-28 |
| B-337 | 公开 Button 语义变体追加 `tonal` 与 `danger`：C 枚举在 GHOST 后追加；公开与 SplitButton/MenuButton 校验、配色同步；C++ ButtonKind 与快速入口自动获得；无新符号 | 对齐 HeroUI 的语义意图原则，同时复用内部 UI 已存在的 tonal/danger 语义；旧 primary/secondary/ghost 不变；A-29、B-336 |
| B-338 | 公开窗口捕获：`libliui_core_window_capture_next` / C++ `Window::capture_next`，复用 Renderer 的 premultiplied BGRA8 一次性读回；捕获在下一帧 present 后、owner thread 回调；未接入 Agency render.snapshot | 为 Agent 验收与离屏/画面验证提供公开入口；接口复用内部 capture_next，不改变绘制路径；B-337、A-29 |
| B-339 | 公开契约验收：`examples/canvas-acceptance` 只使用公开头文件组合 Path/Paint/Image/Layer/Material/Text/UI 和窗口捕获，验证实际帧像素；CTest `acceptance.canvas_public` | 把“Agent 只凭公开契约”从原则变成可执行样例；不等于外部 Agent 成功率的统计；A-29、B-338 |
| B-340 | 修复 Path 覆盖 mask 在 `KIND_IMAGE` 分支未预乘：`Painter::image` 增加 alpha_mask 标记，shader 将白色 RGB+alpha 覆盖率转为预乘 RGBA；Path 实心填充/描边传该标记 | 验收中发现 mask AABB 整块着色；修复后新增三角形 mask 外透明回归；已有 image 纹理不受影响；B-339、A-26 |
| B-341 | Agency `render.snapshot` 使用宿主 render provider：C ABI `libliui_agency_world_set_render_handler`，Provider 返回 `width/height/encoding/image_base64` JSON；未注册/失败/非法结果 `-32000` | 保持语义内核与具体编码/离屏解耦；与 action/command/input handler 同模式；宿主可把窗口捕获帧编码后提供；B-338、A-29 |
| B-342 | Agency render 端到端验收：真实窗口 public capture → 宿主 provider 的 base64 BGRA8 JSON → Agency `render.snapshot` 返回同一数据；CTest `acceptance.agency_render` | 证明窗口捕获、provider、协议与 C ABI 连通；编码仍由宿主完成；不把示例当作外部 Agent 成功率证明；B-341、B-338 |
| B-343 | 扩展一行式 UI 快速入口到 Badge/Avatar/Chip/Link/Progress；只加 C++ inline 重载，不改 C ABI | 延续渐进式披露和语义参数优先；复杂图标/高度/role 组合仍走 `*Desc`；B-337、A-28 |
| B-344 | World 节点扩展 `focus_visible/active/numeric/help_text`，C ABI 描述符追加字段并允许旧 `struct_size`；AT-SPI 投影映射 Description/HelpText/Value/active | 为 UI a11y→World 合流提供语义容量；Value 写入请求仍不转发；B-341、A-29 |
| B-345 | 新增可选模块 `libliui_ui_agency`：把公开 UI a11y 快照镜像进 Agency World；非零 id 用 `<prefix>:p:<id>`，id 0 节点用 parent/role/name 派生 key+序号；同步删除消失节点；v0 不推断 actions | 以公共 UI 无障碍节点为边界汇入同一 World，不依赖 UI 内部类型、不复制第二套语义；动作回写留待后续；B-344、A-29 |
| B-346 | `libliui_ui_agency` 镜像 UI 动作：button/link/radio/page_tab/menu_item → click，toggle_button/check_box/switch → toggle；`dispatch_action` 供宿主 action handler 路由回 UI id，不抢装 handler | 保持 UI 现有动作语义、保留宿主 dispatch；Agent JSON-RPC `act` 经 World 校验动作后到达 UI 回调；B-345、B-344 |
| B-347 | UI internal 新增 `export_public_accessibility()`，把 `Ui::accessibility()` 的 `AccessibleNode` 转为公共 `libliui_ui_a11y_node`；公开 ABI 仍只以公共节点为边界 | 让现有内部 Ui 应用无需复制转换逻辑即可接入 `libliui_ui_agency`；内部 helper 不进入公共 ABI；B-345、B-346 |
| B-348 | 真实 Ui 集成测试扩展为 Agent JSON-RPC 闭环：Session observe/act → World action handler → `libliui_ui_agency_dispatch_action` → Ui::request_activate → 下一帧控件激活 | 证明现有 Ui 语义可被 Agent 经同一 World 观察和操作，而非仅镜像数据；仍使用 `session_handle_json`，未接 UDS/应用事件循环；B-345–B-347 |
| B-349 | Material push constant 预留 12 字节扩展为 `extra0/1/2`，新增 `libliui_core_material_set_extra_params` / C++ `set_extra_params`；默认 (1,1,1) | 在不改变 Material 管线布局与旧 shader 的前提下开放额外标量参数；不宣称完整 uniform/纹理体系；B-337、A-26 |
| B-350 | Material 增加 4 个纹理槽：`libliui_core_material_set_texture` / C++ `Material::set_texture/clear_texture` 绑定 Image；push constant 扩展为 48 字节含 `extra_texture0..3` | 在既有 bindless 纹理表上直接引用 Image，无需改描述符布局；旧 shader 在更大 push range 下仍通过验证；Image 生命周期由宿主保证；B-349、A-26 |
| B-351 | Material push constant 再扩展 4 个 vec4 uniform 槽（偏移 48..111，块 112 字节），API `libliui_core_material_set_uniform` / C++ `set_uniform` | 在不改变 descriptor layout 的情况下给 shader 提供通用常量；仍非 UBO/动态 uniform 数组；旧 shader 兼容通过验证；B-350、A-26 |
| B-352 | Material 作为路径填充 Paint：`LIBLIUI_CORE_PAINT_MATERIAL` + `material_object`，C++ `paint_from_material`；内部用临时 Layer、路径 mask 和 Material filter，source 为白色路径覆盖 | 复用现有 Material/Layer 管线快速提供材质填充；v0 只支持 fill、不嵌套在已有 Layer；描边明确 UNSUPPORTED；B-350、B-351、A-26 |
| B-353 | Canvas 路径裁剪 v0：`libliui_core_canvas_push_clip_path`/`pop_clip_path`（C++ 同名 helper），临时全画布 Layer + Path mask；单层、禁止嵌套、成对调用 | 复用已验证的 Layer mask 路径快速提供路径裁剪；不引入第二套 mask 状态；承认临时全画布层的成本；B-337、A-26 |
| B-354 | Layer 拥有的纹理改为延迟到当前 Renderer draw 提交完成后销毁；`DestroyTexture` 在帧回调内调用会立即移除 render job，导致临时 Layer/Material Paint/路径裁剪合成丢失 | 修复帧回调中销毁临时 Layer 时的资源生命周期竞态；纹理在下一轮 draw 完成后进入原有 retired 流程；B-352、B-353 |
| B-355 | Material Paint 支持描边：内部 geom stroke outline Path 作为临时 Layer 的 mask 与白色覆盖，复用 Material filter | 在延迟纹理释放修复后，描边轮廓方案恢复可靠；fill/stroke 共用 Material Paint；仍不支持已有 Layer 内嵌套；B-352、B-354 |
| B-356 | Layer 支持嵌套：Canvas 用 Layer 状态栈保存/恢复父 painter、parent_painter、active_layer、transform、transform stack、clip_depth；嵌套子层禁止 Material filter 返回 UNSUPPORTED | 满足 Layer 作为可嵌套离屏组；Renderer material job 目前在所有 render-texture job 后执行，嵌套子层材质会破坏依赖顺序，故先明确拒绝；B-326、B-327、B-354 |
| B-357 | Renderer 将 render-texture job 与 material job 合并为有序 `RenderJob` 队列：每帧按 Layer end 顺序执行，draw 后清空；嵌套子层 Material filter 依赖顺序正确 | 原实现所有 render-texture 先于所有 material，嵌套会错序；统一队列后按创建/结束顺序执行，嵌套材质与 Material Paint 路径都可扩展；B-356、B-354 |
| B-358 | 解除 Material Paint 与路径裁剪的“不得进入已有 Layer”限制：Material Paint 临时层可嵌套、路径裁剪层可嵌套；路径裁剪仍不可嵌套路径裁剪，pop 要求 active_layer 等于 path_clip_layer | 基于 B-356 嵌套 Layer 与 B-357 有序 job 队列，使组合绘制完整；保留路径裁剪单层语义，避免 pop 误结束其他层；B-352、B-353、B-357 |
| B-359 | 路径裁剪支持嵌套：Canvas 用 `path_clip_layers` 栈记录每个临时 Layer；push 可嵌套，pop 只允许结束栈顶且当前活跃层相同的裁剪层 | 复用已支持的嵌套 Layer 与有序 job；保留 pop 顺序安全；B-353、B-358 |
| B-360 | 多客户端 UDS server：`libliui_agency_server_create/serve/stop/destroy`；每个同 UID 客户端独立 Session、共享 World、可选 Grant；NDJSON 每连接缓冲，输入/输出上限 1 MiB/4 MiB，默认 8、上限 128 客户端；启动清理失效 socket，eventfd 唤醒 stop | 补齐 Agency 传输层从单客户端到多客户端；单线程串行避免 World 数据竞争，比在 C ABI 中引入线程模型更简单；UI 线程亲和性仍由宿主事件循环负责；B-360/A-26 |
| B-361 | 增加 `libliui_agency_server_poll(server, timeout_ms)`：连接状态提升到 server 持久持有，serve 成为 poll_once 循环；poll 单次步进、handler 在调用线程、timeout>=0；serve 与 poll 互斥驱动 | 让 UI 宿主可在自己的事件循环/帧首以 timeout=0 驱动 Agency，保持 UI 线程亲和性；复用现有非阻塞客户端缓冲与背压；B-360、B-44、A-26 |
| B-362 | Notepad `--agency SOCKET`：UI 线程定时器调用 `server_poll(0)`；每帧 `export_public_accessibility` -> `libliui_ui_agency_sync`；World action 经 `libliui_ui_agency_dispatch_action` -> `Ui::request_activate`；Agent 按 observe/act Grant 运行 | 首个真实 UI 应用接入共享 World 与 Agent 控制；UI 线程亲和性与 action 重入由每帧/定时器步进保证；B-361、B-44、A-26 |
| B-363 | UI bridge 动作表扩展为多动作向量，新增 slider `set_value`、text `set_text_selection`/`scroll`；新增保留 args 的 `dispatch_action_args`，桥只验证镜像并透传，宿主导入 UI；Notepad 文本选区/滚动接入 | 让 Agent 经公开 World 控制现有数值/文本控件而不旁路 UI 状态机；保持 args 解释在宿主，桥不依赖 JSON 类型；B-358、B-362 |
| B-364 | UI preview 接入 Agency：`--agency SOCKET`、每帧 Ui a11y 同步、UI 线程 `server_poll` 定时器；action 回调支持 set_value（UI slider numeric 0..100 -> request_value 0..1）与文本选区/滚动 | 证明共享 World/Agent 控制不是 Notepad 专属；把 UI plan 的数值语义与现有 slider accessibility numeric 对齐；B-362、B-363、A-26 |
| B-365 | Notepad 接入 slider set_value：shadow 面板字号 slider 以 UI numeric 0..100 透传，Notepad 回调归一化为 request_value 0..1；验收覆盖打开“格式”→“阴影...”并设置字号 | 让 Notepad 也具备数值动作控制，与 UI preview 形成跨应用一致语义；B-363、B-364、A-26 |
| B-366 | Material 自定义顶点 shader：`libliui_core_material_create_with_vertex` / C++ `create_with_vertex`；沿用 4 顶点 triangle strip、无 vertex buffer；filter push constant range 扩到 VERTEX|FRAGMENT 并在 push 时同时指定；descriptor set 仍 fragment 阶段 | 补齐自定义 GPU 管线，允许顶点阶段改变几何/uv；保持现有 112-byte 布局与旧 fragment-only shader 兼容；B-333、A-26 |
| B-370 | Material 每材质 UBO：set 1 binding 0 为 256B std140 uniform buffer + 独立 descriptor set；host-visible 映射、`set_uniform_buffer` 前缀写入并零填充；filter layout 增加 set 1，material job 绑定 set 1 | 提供材质级任意 uniform 数据；per-material set 避免更新冲突，256B 上限避免重建 descriptor；B-366、A-26 |
| B-375 | Material UBO 改为共享 arena + per-material dynamic offset：256 个 256B 槽，槽步长取设备 minUniformBufferOffsetAlignment 对齐；set 1 绑定一次 dynamic UBO descriptor，material job 以 slot*stride 绑定 set 1；删除每材质 UBO/descriptor | 以动态 uniform offset 补齐材质数组/多实例支持并减少 descriptor 管理；公共 set_uniform_buffer 语义不变；B-370、B-372 |
| B-376 | 奇门原生切片 `--agency SOCKET`：复用 publish_a11y 节点同步到 UI agency bridge；`Application::post` 驱动 UI 线程 `server_poll`；action 回写 click/toggle 与主分栏 set_value | 把目标点名的奇门真实应用接入共享 World；不改变 Qimen 内部 AT-SPI 路径；B-362、B-368、A-26 |
| B-377 | 奇门 AT-SPI 改走 Agency World 投影：始终创建 World/UI bridge/atspi adapter；publish_a11y 只同步 UI bridge，帧末加 atspi_sync；UI 线程泵同时 server_poll/atspi_process；根窗口节点 parent=0 | 移除 Qimen 内部 AccessibilityBridge；修复根节点自父导致 AT-SPI root 为空；Agent 与 AT-SPI 共享同一 World/action；B-376、B-352 |
| B-378 | Paint blur filter v0：`flags` bits 2..3 + `filter_radius`；fill/stroke（含 Material Paint）先画入临时 Layer，`set_blur` 后在最终合成应用 Paint blend | 复用已有 Layer blur 合成，避免独立 filter shader/缓存；filter 是 Paint 策略；struct 末尾追加字段并按 struct_size 兼容；B-374 |
| B-379 | 公开契约验收扩展：场景加入 Paint additive/blur、Layer additive、Path clip；窗口 900×520 逻辑像素；像素断言按捕获物理尺寸/逻辑尺寸换算 | 让验收覆盖最近 API 并验证真实窗口像素，同时兼容 HiDPI 缩放；B-339、B-373、B-374、B-378 |
| B-380 | Canvas 公开契约验收增加 `--agency SOCKET`：World 节点 `acceptance.paint_blur`（slider 0..16）外控 Paint blur，action 更新场景并触发 `Window::capture_next`；CTest `acceptance.canvas_agency` | 把“Agent 控制复杂绘图程序”从固定 fixture 推进到真实外部 Agent UDS 控制；程序仍只使用公开头文件；B-339、B-379 |
| B-381 | 旧 Canvas draw* 状态变换统一：非单位 Canvas transform 下用临时 Layer 捕获旧绘制，内置 `legacy_transform.frag` Material 以 inverse UV 矩阵采样并合成；Renderer 增加隐藏材质与 per-job uniform 快照；旧 fill_rect*/stroke_rect*/gradient/shimmer/wave/arc/shadow/texture/icon/text 全部接入 | 让旧核心与新 Path/Paint 共享同一变换语义；保留身份变换快路径；旧 push_clip 矩形暂保持兼容屏幕坐标；B-321、B-339 |
| B-382 | 旧矩形 clip 状态统一：非单位 Canvas transform 下 `push_clip` 构造局部矩形 Path 并走 Path clip 层；Canvas 增加 path_clip_legacy 标记，`pop_clip` 按当前 layer/Painter clip 深度匹配，单位变换仍用 Painter clip 快路径 | 关闭旧核心最后一个状态变换例外；不改变 path clip API 的成对约束；B-321、B-381 |
| B-383 | 新增可选模块 `libliui_canvas_agency`：把 Canvas 尺寸/缩放/alpha/transform/layer_depth/clip_depth 投影为 `<prefix>:canvas*` World 节点；Core 增加 `get_layer_depth` / `get_clip_depth`；桥只读、destroy 清理节点 | 让 Canvas 状态成为 Agent 可观察的 World 身份，补“两扇门共享身份/语义”的第一步；B-383 后续再接对象级身份；B-381、B-382 |
| B-384 | Canvas Agency 对象投影：`set_objects` 声明语义对象，bounds 按 Canvas transform 转 AABB，发布 `<prefix>:object:*` 节点；`dispatch_action` / `dispatch_action_args` 校验并路由已声明 action；对象集合可清空并删除节点 | 让自绘 Canvas 对象具备稳定 World 身份与可操作语义；宿主控制 action handler，桥不抢装；B-383、B-345、B-346 |
| B-385 | 公开 Canvas 验收程序接入 `libliui_canvas_agency`：发布 `acceptance:canvas*` 状态和 `acceptance:object:blur` 语义对象；外部 Agent 同一 snapshot 观察并继续控制 paint_blur | 把 Canvas 状态/对象桥放到真实外部 Agent 验收，验证不只是内部单元测试；B-383、B-384、B-380 |
| B-386 | Text 对象语义接入：Core 新增 `libliui_core_text_get_utf8` / C++ `Text::utf8`；Canvas Agency object 增加 `text` 字段，sync 自动测量、提取 value、默认 role=text 并带 text 状态 | 让 Principles 中“文字在两扇门交会处”落到内建对象，不要求应用手工复制文本/测量 bounds；B-384、B-383 |
| B-387 | 旧 UI 文本写回：Ui 增加 `request_text` 队列，text_box/text_area 在绘制时用 TextEdit 整段替换并移动 caret；UI agency bridge 为文本角色新增 `set_text` action，参数 `{"text": string}`；Notepad/UI preview 接入 | 让 Agent 不只设置选区/滚动，还能真实编辑旧 UI 控件文本；不做 UI 私有状态外露，由宿主回调应用；B-363、B-364、B-362 |
| B-388 | UI Agency focus 动作：`libliui_ui_agency_desc` 追加 flags，`LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS` 让 focusable 非 window 节点提供 `focus`；Notepad/UI preview 宿主 Opt-in 并把 focus 路由到 `Ui::focus_id` | 把 World 的焦点语义接回旧 UI；opt-in 避免不支持焦点的宿主（如 Qimen 自定义 focus）虚假声明；B-363、B-387 |
| B-389 | World Time 接入真实 UI：Agency 增加 `world_is_paused` / `world_rate`；Notepad/UI preview 在 16ms poll 中 `world_advance`，Ui 时间源改为 World time；poll 检测 pause/time 变化触发 render；Agent grant 增加 TIME | 把 Time 从协议模型落成真实应用的帧时钟，pause/step/resume 直接影响 Ui 动画时间；B-368、B-362、B-364 |
| B-390 | 奇门 `set_text`：时间字段解析整数并走 `activate_a11y_value` 重新排盘；604/605 直接写 note/name buffer；不支持字段返回 unsupported | 补齐奇门在 World 文本动作上的真实写回，和 Notepad/UI preview 共享 set_text 语义；选区/滚动仍保留缺口；B-387、B-376 |
| B-391 | Notepad 注册 World 命令 `document.new` / `document.save`；grant 增加 `COMMAND`；真实 Agent 用 `describe` 发现命令并用 `command` 触发新建 | 让 Agency Command 从协议能力变成真实应用操作；命令是高层应用语义，动作仍是控件级语义；B-317、B-362、B-387 |
| B-392 | 输入注入：Core 新增 `libliui_core_window_inject_pointer/key`，内部 wl Window 新增同名注入；Notepad/UI preview/Qimen World input handler 解析 pointer/key v0 JSON 并调用注入；三者 grant 增加 INPUT | 把 Agent Profile 原始输入接回旧窗口事件回调，App 级命令与动作继续负责语义操作；v0 只支持 pointer/key；B-368、B-369、B-376、B-380 |
| B-393 | 输入注入扩展 text/ime：公共 `libliui_core_window_inject_text_input` 与内部 wl Window 注入；Notepad/Qimen input handler 解析 text/ime JSON 并走既有 text_input 回调；Notepad 真实 Agent 注入 `Agent typed` 验证编辑器读回 | 让 Agent 不靠按键映射即可提交文本/IME 批次，复用旧应用的文本编辑与 IME 路径；B-392、B-363 |
| B-394 | Canvas 验收对象声明 `blur` slider + `set_value` action；宿主 action handler 先经 `libliui_canvas_agency_dispatch_action_args` 路由，再触发捕获；对象 numeric 同步更新 | 在真实公开契约验收中验证 Canvas 语义对象不只能观察，还能驱动绘制参数；保留原 `acceptance.paint_blur` 兼容节点；B-384、B-385、B-380 |
| B-395 | 新增 `libliui_core_layer_get_state` 与 `libliui_canvas_agency_object.layer`；Layer 对象与 Text 互斥，sync 自动发布 role=layer、变换后 bounds、value JSON（alpha/blur/blend/flags），显式 role/name/value 优先 | 让旧 Layer 对象模型在内核/World 中有内建身份，不需要宿主手工复制图层状态；指针生命周期由宿主保证；B-380、B-384、B-385 |
| B-396 | CanvasAgency 对象新增 `path`/`image` 载体，与 text/layer 互斥；Path 用 `libliui_core_path_bounds`，Image 用 `libliui_core_image_get_size`，零宽高对象 bounds 回退到内在尺寸；自动 role/name/value 可被显式字段覆盖 | 完成 Path/Image 在 Canvas 对象模型里的内建身份，保留 Image 显式放置能力；B-395、B-384 |
| B-397 | World action/command/input 增加有序多 handler（add/remove token），新 handler 先于旧 set_*_handler；返回 UNSUPPORTED 继续，首个 OK 生效，其他错误停止 | 让多个语义桥/宿主模块可以在同一 World 上组合，不再要求每个应用手写桥分发；旧单 handler API 保持兼容；B-361、B-314、B-380 |
| B-398 | 新增 action/command result handler（`char **out_result_json`），与普通 route 共用顺序/token；Notepad 的 document.* 改为结果 handler，返回 path/document/saved/status | 让 Agent 操作得到结构化结果而非空对象；结果 JSON 必须为对象，NULL 视为空对象；仍不改变结果 ABI 的旧 handler；B-397 |
| B-399 | `libliui_agency_server_desc.authorize` + peer uid/pid：每个 SO_PEERCRED 校验通过且容量允许的连接在创建 Session 前调用；OK 放行，其余拒绝关闭；请求 grant 在开发期全权路径为 NULL | 为 Grant 运行期用户授权提供真实宿主钩子；拒绝时绝不产生 Session；回调在 serve 线程；开发期无回调仍保持开放；B-314、B-376 |
| B-400 | UI bridge 新增 `NO_TEXT_SELECTION_SCROLL` 旗标（保留 set_text）；奇门启用；UI preview text_input 回调纳入输入注入并消费 FrameInput，真实验收注入文本 | 让声明动作与宿主真实能力一致，关闭 UI preview 的文本输入缺口；不通过隐藏 set_text 冒充选区实现；B-392、B-394 |
| B-401 | UI bridge 增加可选的 `focus_filter(userdata, ui_id, role)`，在 FOCUS_ACTIONS 下按节点裁定 focus 声明（旧 desc 无字段时保持全放行）；奇门启用并映射 toolbar/time/board/splitter/history 焦点，编辑器按钮不声明 | 让奇门 focus 声明与真实自定义焦点状态一致，避免“声明但不能做”；B-390、B-394、B-400 |
| B-402 | Canvas 验收增加 `--atspi` 观察模式；同一 World 经 `libliui_agency_atspi` 投影，AT-SPI 客户端读取 Canvas 语义对象 slider；`acceptance.canvas_atspi` | 验证 Canvas 对象也能通过 AT 门访问，达成“Agent + AT”同 World 两扇门的公开契约验收；不新增第二棵树；B-385、B-394 |
| B-403 | `acceptance.canvas_atspi` 从只读扩展为 Value 写回：AT 客户端设 slider=12 -> World set_value -> 宿主 apply_blur -> 捕获；watchdog 在 catch 触发时立即结束 | 验证 Canvas 对象在 AT 门上的真实回写，与 Agent 门等价；不新增节点/树；B-402、B-394 |
| B-404 | 奇门 Agency pump 推进 World 时间，Qimen AnimatedFloat/菜单高亮/动画使用 qimen_now()（有 World 时取 World time，否则 steady clock）；grant 增加 TIME；无 Agency 时保持墙钟 | 让奇门动画进入 Time 支柱，暂停/步进对真实 UI 动画生效；不改变无 Agency 运行模式；B-386、B-368 |
| B-405 | 奇门注册 `time.shift`（整数 hours，调用现有 shift_time/rebuild 并返回时间字段）与 `history.save`（返回条目数）命令；grant 增加 COMMAND；测试以 describe + command 验收 | 把奇门高层操作也放入 Command 支柱，Agent 无需逐个点击工具栏；命令复用现有业务函数，错误参数返回 INVALID_ARGUMENT；B-392、B-391 |
| B-372 | Material pipeline 缓存：按顶点+片元 SPIR-V 字节去重；Renderer 持有共享 VkPipeline，Material 只保留非 owning 引用；材质销毁不再销毁 pipeline，Renderer 析构统一销毁缓存条目 | 避免相同 shader 的每个 Material 重复编译/创建 pipeline；缓存生命周期由 Renderer 管理；设备丢失重建仍未做；B-333、B-366、B-370 |
| B-373 | Layer blend：`libliui_core_layer_set_blend` / C++ `Layer::set_blend`，normal/additive/multiply/screen；Prim flags 高位编码 blend，Renderer 按连续同类图元段切换混合 pipeline | 补齐 Layer 合成模式；分段绘制保持图元顺序与原有普通图元路径；支持 mask/blur/material 合成路径传递同一 blend 标记；B-326、B-357 |
| B-374 | Paint blend：`libliui_core_paint.flags` 低位编码 normal/additive/multiply/screen，`PaintData` 透传到 mask/gradient/image/Material 合成，Material Paint 将 blend 设到临时 Layer | 复用 Layer blend 的 Prim flag/Renderer 分段机制，让路径填充与描边也能与目标混合；不改 `libliui_core_paint` 布局；B-373、B-352 |
| B-367 | AT-SPI 投影写回：`process` 不再丢弃 Value/文本请求；Value 归一化值映射到节点 numeric range 后调用 World `set_value`，文本选区/滚动调用 `set_text_selection`/`scroll`；仅当节点 actions 声明对应动作时转发 | 让 AT 与 Agent 使用同一 World action 语义，填上 AT 写回缺口；动作存在性由 World 显式 actions 决定；B-358、B-360 |
| B-371 | AT-SPI 文本写回验收：真实总线客户端分别调用 Value、Text.AddSelection 与 Text.ScrollSubstringTo，验证 adapter 构造 args 并命中 World action；fixture 用节点更新回读状态 | 关闭 B-367 仅实现未验证的缺口；证明 AT 文本操作与 Agent 共用 World action 语义；B-367 |
| B-368 | Notepad `--atspi` 切换到 Agency World 投影：移除内部 UI AtspiBridge 路径，创建 World/UI bridge/AT-SPI adapter；16ms 定时器同时处理 server_poll 与 atspi_process；每帧 sync UI bridge 后 sync adapter | 让真实应用的无障碍路径汇入同一 World；AT 写回（Value/文本/激活）复用 World action；B-367、B-362 |
| B-369 | UI preview `--atspi` 切换到 Agency World 投影：移除内部 UI AtspiBridge 路径；与 `--agency` 共享 World、UI bridge、atspi adapter 和 16ms timer | 让两个已接入 World 的真实应用都使用统一的无障碍投影；保留旧 UI AtspiBridge 仅作为测试/内部遗留路径；B-368、B-367 |

| B-406 | World 投影模块正式化：`ui_agency/bridge.h` → `ui_agency/projection.h`，`canvas_agency/bridge.h` → `canvas_agency/projection.h`，源文件与测试同步改名，ABI 头快照重建；历史规划/调研/AGENTS 轮次归档到 docs/history；主文档改为当前架构 | 消除“桥接层/改造期”的过渡叙事，统一模块表达；投影模块仍保持可选依赖方向；B-397、B-402、A-30 |

| B-407 | 新增可选模块 `libliui_agency_host`：创建并拥有 World、可选 server 与 AT-SPI，提供 UI 线程 tick（推进 World 时间、server_poll、AT-SPI sync/process）；Notepad 与 UI preview 迁移，移除各自 World/server/AT-SPI 所有权与重复 poll；host 不安装 handler、不拥有语义状态 | 将应用侧组合根公共化，减少跨应用接线漂移；host 依赖 agency_atspi，因此是可选的 GUI 组合模块，core/ui/agency 不反向依赖 host；B-399、B-397、A-30 |

| B-408 | Qimen 与 Canvas acceptance 迁移到 `libliui_agency_host`；四个真实应用（Notepad、UI preview、Qimen、Canvas acceptance）统一使用 Host 的 World、server/AT-SPI 与 tick；`libliui_agency_window_render_demo` 仍直接使用 Agency render provider | 完成组合根的统一落地，消除四个应用重复的 server/AT-SPI/时间接线；render demo 是 provider 示例，仍直接使用 Agency 内核 | B-407、A-30 |

| B-409 | 新增 `libliui_core_text_context_*`：拥有默认字体回退与 shaping 状态、但不依赖 Window/GPU/Canvas 的可复用离屏文本上下文，提供 measure/hit/position/selection；C++ `DocumentHitTester` 通过它实现帧外命中 | 让文本布局与命中可以在事件处理阶段复用真实字体/排版逻辑，不再要求临时自建 Canvas；不改变原有 Canvas 文本 API，B-408、A-30 |

| B-410 | 新增 `libliui_ui_document_hit_tester_*` 与 C++26 `DocumentHitTester`：借用主题、持有核心离屏文本上下文，提供 measure/position_at/link_at；景的会话/控制流选区改用该公共对象，并移除其对 `libliui_core_internal` 的直接链接 | 把景验证过的 Document 布局/命中能力下沉到公共 libui，减少应用内部依赖；不把 Document 绘制移出 Canvas，B-409、B-408 |

| B-411 | 公共 `libliui::core::Window` 增加 `inject_pointer/key/text_input` C++ 封装；景接入 World `input.inject`，并暴露 `jing.wish` 的 focus/set_text_selection 与 `jing.tab.*` 的 invoke 动作 | 让外部 Agent 经同一输入/World 路径调试和驱动原生窗口；减少 C ABI 直调，不改公开 C ABI，B-409、B-407 |

| B-412 | 景新增 `jing.chat` / `jing.log` 的 `scroll_pane` 节点：标准 `scroll` action（0/1 行、4/5 翻页）与 numeric 偏移/范围；`input.inject` 滚轮走同一滚动目标；World 同步移到 `draw` 末尾 | 让 Agent 可观察并驱动滚动，避免缓存最大范围比消息内容晚一帧；`jing.agency` 用滚轮注入和语义滚动验收，B-411 |

| B-413 | Agent 新增可重置的 `abort_requested_`、`request_abort()`、`turn_cancelled` 与 `queued_message` 事件；排队消息在被消费时进入历史/UI；UI 停止/World `wish.cancel` 与 RPC `abort` 走同一路径，未消费队列退回输入或 abort 响应 | 让停止当前轮与关闭 Agent 解耦，且排队消息不会写入半截会话后丢失；保留当前轮已产生的历史，不新增持久表；B-412、B-411、B-409 |

| B-414 | `libliui_net_request` 追加可选 cancel 回调（旧 struct_size 仍接受）；C++ `Request.cancelled`、libcurl 进度回调与 Agent `perform_openai_stream` 取消参数贯通 | 让模型流式请求可被当前轮 abort 及时中断，而非等待超时；B-413 |

| B-415 | 新增 `user_checkpoints` 表与 `save_user_checkpoint`/`fork_from_entry`；每条用户消息保存进入历史前的 Agent 快照，`AgentEvent.history` 携带排队消息的检查点；`session.fork_from`、消息右键菜单与 RPC 共用；`fork_current` 复制检查点 | 从历史用户消息之前分叉并恢复可继续的 Agent 历史，同时保持完整分支可用；原会话不变，不新建树状事件库；B-413、B-411 |

| B-416 | 景侧栏会话列表按 `parent_id` 生成父子森林、按更新时间排序并缩进；`sessions_parent` 索引；消息右键菜单增加“从此消息分支”，分支前把原消息退回输入 | 在现有 SQLite `parent_id` 上呈现真正的分支树，并把消息级分支接到同一存储/Agent 路径；B-415、B-410 |

| B-417 | 景侧栏新增单行会话搜索框与范围切换，复用 `SessionStore::search` 的 FTS5/trigram 与短查询 LIKE 回退；结果点击/Enter 打开会话、加载更早事件并切换到轨迹定位；`jing.search` World 节点同步查询和结果数 | 把已有会话检索能力接进界面与可测试控制面，不复制索引或新建搜索服务；输入仍走现有窗口回调，B-416、B-408 |
| B-418 | 公共 core 文本 ABI 追加 `libliui_core_text_grapheme_next/prev/floor/ceil`，用 UTF-8 字节偏移暴露 UAX #29 边界；调用方借用文本指针，偏移越界钳制 | 公共文本控件需要与内部 TextEdit 一致的字素语义，但不能调用隐藏的 core 内部符号；同步 core ABI 快照，B-24、B-409 |
| B-419 | 公共 UI 增加有状态 `libliui_ui_text_edit_*` 与 C++26 `ui::TextEdit`（opaque handle、描述结构体、`struct_size`、UTF-8 字节偏移、create/destroy），管理文本、grapheme 选区、撤销/重做、IME preedit、按键文本回退和多行/单行插入；`apply_text_input` 按协议顺序处理 delete→commit→preedit 并合并为单个撤销快照；不包含布局、主题、窗口或键位映射 | 把景私有的多行编辑器状态和 IME/undo 逻辑下沉到公共 libui，同时保留应用对视觉换行、滚动和快捷键的所有权；公共 C ABI 作为稳定边界，B-417、B-418、B-17 |
| B-420 | 景的 `set_text_input` 改为追踪真实光标矩形：按折行、纵向滚动和 preedit 计算 x/y/w/h，并同步 surrounding、cursor、anchor；单行搜索框同样跟随其光标；不再用整个输入框矩形充当候选窗锚点 | 输入法候选窗应跟随文本光标而非控件边框；Wayland 的 `set_cursor_rectangle` 必须随光标/预编辑变化更新，B-419、B-411 |
| B-421 | 景默认工作区改为 `$HOME/jing`（启动时创建并 chdir），`app_settings` 持久化 `workspace_root`/`backup_source`，`JING_WORKSPACE` 可覆盖；默认备份范围与工作区相同；设置页路径/备份管理仍待后续实现 | 用户确认默认工作目录与备份范围应为 `~/jing`，而不是整个家目录或状态目录；为备份/操作账本提供稳定的 workspace 身份，B-419、B-420 |
| B-422 | `AgentEvent` 增加 call_id；景新增 `operations` 表，以 session+call_id 记录 tool/command/args/workspace_root/cwd 起止时间和 tool_call/tool_result 事件序号；UI 与 RPC 共用同一落库路径，RPC 事件附带 call_id | 为“回忆某次具体指令”建立结构化操作来源；不必解析/复制事件正文，后续再接入检索、备份引用和轨迹 UI，B-421、B-417 |
| B-423 | 设置面板扩展为账号/工作区/备份三页签；工作区与 Git 备份目录通过原生 kdialog（缺省回退 zenity）异步选择；切换工作区时 chdir、更新 Agent workspace_root 与 app_settings，并在 backup_source 等于旧工作区时同步；Git 备份目录写入 app_settings.git_backup_path | 把 B-421 的默认路径落地为可操作入口；不引入文本输入框、路径校验框架或自定义文件对话框，目录选择交给原生系统工具，B-421、B-422 |
| B-424 | 外部 Git 备份用标准 `git --git-dir=<bare> --work-tree=<source> add/commit`（无源目录内 `.git`，Git 路径由 `run_process` 直接 argv 调用）；手动按钮和每轮结束的自动备份共用同一实现，开关存 `git_backup_enabled`，`backups` 表记录提交引用；备份库不能位于备份源内，无变化不建新提交 | 复用原生 Git 而非定义私有备份格式；备份目标和范围可配置，默认源仍是 `~/jing`，避免项目内 `.git` 和家目录敏感文件被意外纳入，B-421、B-423 |
| B-425 | btrfs 工作区快照用独立 root helper + `pkexec`（Polkit/PAM），不写任意 root shell；helper 白名单 ensure-subvolume/snapshot/delete/list 并校验调用者 UID、家目录、子卷/权限/名称；空的工作区目录可由 helper 原地转换为子卷；快照目录为状态目录下 `snapshots/`，UI 删除需两次点击确认；自动快照为 opt-in | `~/jing` 初始不是子卷而快照不包含嵌套子卷，必须提供一次初始化；本地只读快照保留敏感历史且不是异地备份，所以不自动开启、删除提权并保留人工确认，B-421、B-424 |
| B-426 | 恢复页签先做只读差异比较（Git diff / btrfs rsync dry-run），支持勾选单文件或恢复全部；恢复前强制创建 Git `pre-restore` 提交或 btrfs `pre-restore` 只读快照，失败即中止；恢复只覆盖备份内文件、不删除新增文件；恢复记录写入 `operations`（tool=restore，事件序号 0）且无 Agent 恢复命令 | 满足“用户主动、分层恢复、恢复前安全备份、账本可追溯”；保留用户恢复后的新文件避免不可逆删除，并让系统级/离线恢复留在后续阶段，B-421、B-422、B-425 |
| B-427 | 用 libsystemd `sd-journal` 直接查询 journal，不复制进 SQLite；`journal_query` 支持时间/boot/unit/comm/pid/priority/消息过滤，默认只查最近 24 小时；`operation_search` 读取结构化账本；操作增加 boot_id 和从 shell 结果解析的 pid | systemd journal 是外部、会轮转的日志源，按需查询避免重复保存；默认窗口防止无界扫描；boot_id/pid/时间让操作账本可关联系统日志，B-422、B-424、B-426 |
| B-428 | 恢复页签增加“导出离线包”：Git 用 `git bundle`（HEAD 历史，选中提交须为祖先）生成 .bundle/.txt/.sh；btrfs 用 rsync -a 复制快照为目录并生成 .txt/.sh；脚本接受目标目录，不自动执行 root/系统级恢复 | 提供可脱离景的离线/系统级恢复物，同时保持“用户主动”边界；不自动挂载/覆盖根文件系统，也不引入新的私有压缩格式，B-426 |
| B-429 | 状态页签按白名单选择性备份：SQLite online backup API 复制 jing.sqlite3，递归复制 blobs/ 与 tools/；不复制账号/设备凭据、exports/、snapshots/ 或未知文件；目标写入唯一 `jing-state-*` 目录和 README，记录 backups kind=state；状态恢复需停景后离线复制 | 状态数据与工作区备份范围不同，凭据不能被 btrfs 全目录快照或 Git 工作区备份意外带走；手工触发和离线恢复避免运行中替换 SQLite，B-421、B-426、B-428 |
| B-430 | 把备份检查/恢复接到聊天 Agent：新增 backup_status/backup_inspect/recovery_preview/recovery_apply/backup_run；按 backup_id 使用同一份 backups 记录；恢复 Git/btrfs 前自动 pre-restore；Agent 无删除工具；状态备份只检查、需停景离线恢复；恢复受 workspace-write 权限约束 | 用户只通过聊天使用 AI，设置面板不能是 AI 能力的唯一入口；保留“用户主动删除”与状态库不可运行中替换的安全边界，B-421、B-426、B-429 |
| B-431 | 打通操作↔备份↔回溯：`memory_search` 统一查 events/operations/backups，`operation_context` 聚合操作/事件/备份/journal；新增 `operations_fts` 与触发器（短词回退扫描）、`backup_links`（created/restored/pre_restore）、备份 `turn_anchor_seq`、`backup_verify` 写 verified_at/verification；Agent 与设置 UI 的恢复共用链接写入 | 让 AI 从聊天直接用稳定引用回溯，不再依赖猜路径或扫描全表；保留来源链和恢复前安全点，B-427、B-429、B-430 |
| B-432 | 备份治理：backups 记录 origin/deleted_at/deletion_note；自动 btrfs 快照按时间桶保留，helper 新增批量 snapshot-prune/prune；旧 helper 触发 cap（默认 64）停止自动快照；自动 Git/btrfs 剩余空间低于 256 MiB 跳过；Git 仅首次 init 并 maintenance，状态 blobs 对上一份备份硬链接去重 | 防止自动备份/状态副本长期无界增长，同时保留手动/Agent 快照和 pre-restore；批量清理需重装 root helper，旧 helper 安全降级，B-429、B-431 |
| B-433 | 操作级安全：Agent 写类操作前 Git checkpoint 并 link role=checkpoint；受保护路径 guard 拒绝 fs/shell 触碰备份库/快照根/状态备份；阻断 shell 的 btrfs subvolume delete 与 helper delete/prune；删除快照写 deleted_at；operations command/args 常见秘密脱敏 | 覆盖 Bash 副作用恢复，把“AI 不能删除备份”从工具约定加固为工具层检查；事件日志/通用 shell 仍不是完整沙箱，不能承诺绝对隔离，B-430、B-431 |
| B-434 | 备份/恢复/验证异步化（后由 B-438 更新为多 worker/进度/取消）：jobs 表持久化任务，单 worker 执行，Agent 三工具返回 job_id 并用 job_poll 查询；重启把 queued/running 标 failed；自动备份按 turn 锚点挂 turn_backup 关系到最后一个 operation；自动快照加最小间隔（默认 300s） | 避免 Polkit/长任务阻塞模型回合，并让自动备份直接出现在 operation_context；不引入常驻 root daemon，批量 prune 与间隔是当前受控的 Polkit 交互削减方案，B-431、B-432 |
| B-435 | 旧备份与恢复演练：backup_search 使用 SQL 过滤 query/kind/before_id 分页，memory_search 复用全量备份搜索；backup_drill 作为异步 job 将 Git/btrfs/状态备份真正恢复到临时目录并核对（Git archive/tar、rsync、SQLite quick_check），成功记录 verified_at/restore drill ok 后清理临时副本 | 让长期历史可发现、可验证；演练不触碰 live 工作区，不增加 AI 删除能力，B-430、B-431、B-434 |
| B-436 | 记忆/日志定位：会话、操作账本、备份、artifact、jobs、journal 引用是景本体的拓展与机器记忆，只用于后续回看、恢复和溯源；项目关注存储安全（不丢、不坏、可校验、可恢复、删除可审计、恢复前有安全点），不把隐私/信息泄露防护作为设计目标；不承诺防同 uid/root/物理接触/网络外传，不做沙箱、全面脱敏、字段级访问控制、加密存储或防篡改档案；现有 guard/脱敏/审批只降低误操作与运营风险 | 明确“存储安全 ≠ 信息泄露安全”，避免把机器记忆误演成隐私产品；需要保密时由 OS 权限、磁盘加密、账号隔离和共享前人工清理负责；B-430、B-433 |
| B-437 | 最大区别：景把操作系统能力原生链接进 Agent 进程，而不是把它包成工具服务。`shell_tty` 用 POSIX PTY 提供真实控制终端，会话/进程保持 job_id 并支持流式输出、输入、信号和停止；文件用 openat/pread/pwrite/ftruncate/fsync 等原生句柄，inotify、/proc、libsystemd journal 直接访问系统；本地默认不额外启动 Node/DSH 工具运行时或本地 HTTP 桥。架构追求降低启动、往返、复制与轮询开销和实时流式体验 | 原生连接与性能是景区别于常见工具封装层的核心取向；真实 shell 仍复用系统工具，性能不是绕过权限/审批/恢复的理由；没有统一 benchmark，不声明未经测量的倍数；B-421、B-430 |
| B-438 | 异步任务模型更新（更新 B-434/B-435）：jobs 使用默认 3 worker + git/btrfs/state 资源锁，recovery 同时取得三类锁；状态为 queued/running/succeeded/failed/cancelled，带 progress 与 cancel_requested；backup_run/recovery_apply/backup_verify/backup_drill 返回 job_id，job_poll 看进度/状态，job_cancel 取消排队任务并在运行安全阶段检查；journal 查询有 2 秒软超时；UI 以显式 turn_start_seq 关联本轮全部 operation；finished job 保留最近 2000 条，owner 不在线的未完成任务在启动时失败 | 解除单 worker 阻塞，让长任务可观察、可取消，同时避免无约束并发破坏恢复/备份一致性；不引入 btrfs/pkexec、Git 或 rsync 进程强杀；真实终态/回退由 job 状态与安全阶段表达；B-434、B-435 |
| B-439 | 备份授权缓存：设置项 `btrfs_helper_authorization_cache` 默认关；开启后首次 btrfs helper 操作通过 `pkexec systemd-run` 启动 TTL 为 1800 秒的临时 root `helper serve`，以 uid 专属抽象 Unix socket 和 `SO_PEERCRED` 只接受同 uid，每请求 fork/exec 原 helper 白名单操作并设置 PKEXEC_UID；缓存到期/设置关闭即退出；不改 Polkit 规则；缓存开启时服务启动失败直接报错而不是静默重复 pkexec；helper 需重装带 serve 模式 | 减少自动 btrfs 操作重复 Polkit 授权，同时保持帮助器最小权限和显式授权；不引入常驻 systemd unit/全局 Polkit 规则；TTL socket 是缓存而非永久提权；与 B-425/B-432/B-436 同一边界 |
| B-440 | 后续范围选择：操作级 checkpoint 不单独实现 btrfs 后端，统一用 Git checkpoint + btrfs 自动快照；继续做授权缓存（B-439）、Git/状态保留、sessions/events/operations/blobs 容量与冷归档降级、远端 unixd journal 归因研究；明确不做定时验证/失败告警、异地/加密、在线状态恢复和语义回忆 | 按用户选择划分后续，不把明确不做的事项继续列为待办；btrfs 操作级快照的恢复价值由自动快照和手动恢复覆盖，B-436/B-439 |
| B-441 | 状态备份自动保留：`state_retention_enabled` 默认开，始终保留最新一份和最近 24h 全部，其余按 14d 每日/8w 每周/6m 每月时间桶清理；手动/Agent/未来 auto 记录均参与；启动、开关、Agent/UI 状态备份后执行；删除 `jing-state-*` 普通目录成功后才标记 deleted_at | 状态备份目前没有 auto origin，若不包含 manual/agent 就永远不裁剪；最近 24h 全留避免刚做的恢复点被同小时策略删掉，UI 可关闭，删除记录保留 provenance；这不是 btrfs 快照的手动/Agent 保护策略，B-432/B-440 |
| B-442 | Git 历史保留：不重写提交哈希；活动裸仓达到提交数/最老提交年龄阈值时移到 `<repo>.archives/<timestamp>/` 并重建活动仓，旧 backup 记录 target 改指向归档；归档超过保留天数且全部存活记录为 auto/checkpoint 时删除全部归档并标记 deleted_at，包含 manual/agent/pre_restore 或最新存活 Git 备份的归档保留；启动、Agent Git 备份和 UI Git 备份后异步维护；`git_history_retention_enabled` 默认开 | 解决 Git 线性历史不能按 btrfs 方式删除中间提交的问题；保留原提交哈希、手动/Agent/pre_restore 备份和最新恢复点，只裁剪可自动重建的历史；活动仓过阈即轮换，归档删除以真实旧历史为限，不把“删除自动记录”误当成重写历史；B-432/B-440/B-441 |
| B-443 | 热库容量与降级：`SessionStore::storage_stats` + `memory_status` 只读工具；`memory_db_limit_bytes` 默认 1 GiB、`memory_blob_limit_bytes` 默认 512 MiB（0 表示不限制）；超限时 `put_artifact` 明确拒绝，`append` 对大事件回退为带“存储降级”标记的 2 KiB UTF-8 预览且不丢失事件；冷归档/旧数据自动移动由 B-444 实现 | 先把容量观测和写入背压落地，避免配额耗尽时静默丢事件或静默超限；降级保留事件存在与可检索前缀，但明确告知完整 artifact 未保存；冷归档/旧数据迁移作为后续独立阶段，不与本次写入降级混为一谈 |
| B-444 | 冷归档：`archive/jing-archive.sqlite3` 保存 archived_events/archived_operations 及 FTS5，blobs 移至 `archive/blobs`；`memory_archive_enabled` 默认开、`memory_archive_days` 默认 90；启动/每轮按年龄迁移非当前会话，热库超过 `memory_db_limit_bytes` 时按最旧优先继续迁移；整会话迁移 events/operations/session_state/user_checkpoints；热冷联合检索、session_read/operation_by_id/read_artifact 回退；`switch_to` 解冻已归档会话；清理后 checkpoint/VACUUM；state_backup 包含 archive/ | 让热库有界、旧机器记忆迁移后仍可检索/恢复，同时不删除会话元数据且当前会话不归档；保留原始 id/seq 便于引用；解冻让旧会话重新成为可编辑当前会话；单归档文件不按月分片，归档本身当前不自动删除；B-443/B-436 |
| B-445 | 合规产品边界（用户决定）：景不提供首次运行法律告知/同意入口；不提供数据主体请求（查阅/复制/更正/删除）或全链路删除工具；状态目录 btrfs 自动快照可能包含账号凭据文件，维持现状，不将“所有备份都不含账号凭据”作为统一承诺。文档仍须说明这些事实，部署者按适用法律自行提供告知、同意、权利响应、删除/留存等流程 | 用户明确不把景扩展为合规/隐私产品；上游不是当然的个人信息处理者，法定流程不能由免责声明替代，但也不需要由景内置；保留透明披露与部署者义务，B-436/B-440 |
| B-446 | 文本布局性能：`wrap_paragraph` 一次收集全部可换行点，用指数探测+二分找最长可容纳前缀，避免对每个候选重复测量；短段落（≤512 字节）整段快速测量；长单样式段落用一次整段 shaping 估算换行点，再按旧 `build_line` 精确校验每条及下一候选，失败则回退精确搜索；保留字体回退、多段/多样式、bidi 与选区契约 | 景的长 JSON/日志行在最大化重排和选区命中时反复重塑前缀，造成明显卡顿；把优化放在 core 文本布局可同时加速绘制、命中、测高和 UI 复用者；精确校验保证不会改变最终换行；2026-12 本机 494 事件会话：最大化相关缓存布局约 2.6s→0.36s（Debug）/约 0.2s（Release），选区拖动帧约 80ms→9ms；无新 API/ABI |
| B-447 | 增量布局：`EntryViewCache` 在宽度变化时保留旧高度作为估算并标记条目失效；每帧同步只测量当前可见前缀（`scroll_to_bottom` 时显式全量），其余条目由 `advance_background` 按 2ms/帧预算补测并请求下一帧，只补测当前激活 Tab 的缓存；轨迹跳转前显式 `ensure_all`；后台完成前总高/滚动条沿用旧高度估算，视口与选区前缀保持精确 | B-446 后最大化仍需同步重排全部会话；增量布局保持视口、选区和命中测试精确，同时避免首帧等待整段会话。2026-12 本机 494 事件 Debug 会话：顶部最大化首帧约 28ms，后续后台补 87 个对话与 383 个系统条目；视口位置较深时首帧约 182ms（视口以上仍需同步测量），彻底消除需改滚动锚定模型；无公共 ABI 变化 |
| B-448 | 阶段决定：libliui 进入稳定维护阶段；不再新增功能，只做缺陷修复、性能/稳定性、安全、测试、文档与工具链兼容维护；保持现有公共 C ABI/API 稳定，确需破坏性变更须用户明确确认并同步 ABI 快照、契约、示例与文档；新增功能须用户明确要求；沿用现有模块边界，不做顺手重构 | 用户（2026-12-18）明确“不是新增功能了，进入稳定维护阶段”；覆盖 A-30 中“开发期允许破坏性调整”的当前适用性，避免把维护工作扩张为功能开发 |
| B-449 | 稳定维护长期目标（用户批准）：执行 `docs/MAINTENANCE.md` 的 A1/A2/A3/A5/B1/B2 小项/B5/C1；允许这些目标所需的最小公共 API/ABI 追加；A4/A6/A7/B3/B2 大项/B4 及需用户决定事项暂缓；不改变 B-448 不新增其他功能 | 用户（2026-12-18）批准改进/维护项并允许少量新 ABI，要求先列长期目标、完成推荐项，需用户决定的暂缓 |
| B-450 | 公开 UI 滚动无状态辅助（A2）：新增 `libliui_ui_scrollbar_layout`/`hit`/`drag_value` 与 `libliui_ui_scroll_area_layout` 及 C++ 封装；只返回轨道、滑块、视口、偏移和命中数据，不保存滚动/拖拽状态；景滚动条拖动改用这些辅助 | 执行 B-449 的 A2；景原来自行计算滚动条几何与点击/拖动换算，两个应用可复用无状态结果；几何与 `scrollbar_draw`/`scroll_area_draw` 共用实现，保持绘制与命中一致 |
| B-451 | 公开 UI 扁平菜单无状态辅助（A3）：新增 `libliui_ui_menu_item_rect`/`item_at` 与 C++ `menu_item_rect`/`hit_menu`；条目/分隔线几何与 `menu_draw` 一致，仅非分隔项可命中，定位继续使用 `libliui_ui_layout_place_floating`；不保存 open/focus/hover 或外点关闭状态 | 执行 B-449 的 A3；景和奇门都在应用层重复计算菜单条目命中，公共 Menu 只有 measure/draw；先补扁平菜单几何，分组标题/滚动菜单和完整交互另设计 |
| B-452 | `libliui_unix` PTY C ABI（A5）：新增 `libliui_unix_shell_run_pty`、`libliui_unix_pty_started_fn` 与 C++ `shell_run_pty`；新建 POSIX PTY、合并 stdout/stderr、回调 pid 与 borrowed master fd，调用方复制 master 写入输入；`$SHELL` 回退 `/bin/sh`，rows/cols 0→24/80；景 `shell_tty` 的本地 libliui_unix 路径改用该 C++ 封装 | 执行 B-449 的 A5；景与 unixd 已各自实现 PTY，本地路径从 `examples/jing` 回收；远端 unixd `shell.start tty:true` 保持同一 shell/终端语义；景应用不再直接依赖 `posix_openpt` |
| B-453 | `grid_measured` 行高二次测量传播（B2a）：首轮按 cell 宽度/内容高度测量并定位，第二轮把分配的 cell 宽度与行高再次传给每个测量回调，再用更新后的高度重新排版；不改变静态 `grid`、不新增公共 ABI；测量回调保持纯函数、可调用两次 | 执行 B-449 的 B2a；此前 `grid_measured` 只测量一次，文本等依赖行高的测量无法反映最终行分配；与 `flow_measured` 的两轮语义对齐 |
| B-454 | 子菜单指针悬停展开（B2c）：`draw_menu` 在可激活的父项行被悬停时复用现有 `open_submenu`，打开其子菜单并沿用焦点/滚动/无障碍路径；重复悬停已打开父项不重复压栈，只剩更深层时截断；不新增定时器或完整菜单状态机 | 执行 B-449 的 B2c；此前子菜单只能由 Right/Enter 或指针点击打开；指针悬停是现有菜单模型的自然入口，保持现有 `open_submenu` 语义 |
| B-455 | 44×44 命中目标已参数化（B2d）：`with_min_hit_target(item, target)` 与 `with_hit_target(item, target)` 本来即接受任意正目标，flow/grid/测量版本使用 `Item::hit_target`；补 44×44 测试并明确 28px 只是默认值 | 执行 B-449 的 B2d；避免误以为需要新增公共 API；自动按输入类型切换触控目标属于更大策略，不在本轮 |
| B-456 | 点击/拖拽阈值系统设置核实（B2b）：不接入系统读取。XDG portal Settings 的 `org.gnome.desktop.peripherals.mouse` 提供 GNOME schema 的 `double-click`/`drag-threshold`（本机实测 400ms/8px）；X11 使用 XSettings `Net/DoubleClickTime`/`Net/DndDragThreshold`，KDE 另有 `kdeglobals`，Wayland 没有跨桌面统一协议。保持现有 0.4s/6px 默认，Ui 不引入阻塞 D-Bus/GSettings 读取，不改变环境相关测试；将来需要时作为输入设置接口另行设计 | 执行 B-449 的 B2b 核实；验收明确不改变默认阈值，避免把桌面特定来源硬编码进 UI 层 |
| B-457 | B5 文档事实校正：按源码/测试修正 `render.snapshot` 已接入、Notepad/UI preview/Qimen 已通过 `libliui_agency_host` 接入 `server_poll`、多输出 DPI 有 KWin 虚拟测试、真实模型 token 已验证、Agency Host 组合层已落地、KWin 虚拟 pointer/触控/跨窗口拖拽端到端与物理硬件未验证的区别；移除无实现的公开渲染统计声明；Material Paint/自定义顶点/UBO 标注为验收场景未覆盖而非未实现 | 清理稳定维护文档与实现/测试的事实矛盾；不改变代码、公共 ABI 或未完成功能的范围 |
| B-458 | Vulkan 错误模型（B1 阶段一）：`gfx::check` 改为抛出 `gfx::VulkanError`，`VK_ERROR_DEVICE_LOST` 抛 `DeviceLostError`；`Context::memory_type` 与 Renderer 纹理上限不再 `std::abort`，分别抛出运行时错误；应用/窗口/公开 Canvas 创建路径已有 catch 边界，映射到 PLATFORM/INTERNAL；新增 `core.gfx_error` 无 GPU 测试 | 执行 B-449 的 B1；先消除可恢复 Vulkan 失败造成的进程中止，再继续设备丢失重建；不改变公共 ABI |
| B-459 | Vulkan 设备丢失透明重建（B1 完成）：`Context::recreate_device` 保留 instance/physical 并重建逻辑设备；`Renderer::recover_device` 释放旧资源、保留 Target 对象并重建 Renderer 资源/交换链；`WaylandState` 重置 atlas/path-mask 缓存；`render_window` 捕获 `DeviceLostError`、取消挂起帧、重建后重试（最多 3 次）；公开 texture/image/material/layer 增加 Renderer 代际，恢复前的句柄失效且 destroy 安全；不改变公共 ABI | 执行 B-449 的 B1；Vulkan 规范说明 lost 状态属于逻辑设备、物理设备可能仍可用；恢复期间保留 surface/target 指针以避免上层重建窗口；公开句柄失效语义写入头文件与 CANVAS-CONTRACT |
| B-460 | 公共文本几何（A4）：用户确认采用独立离屏布局对象；core 追加 `libliui_core_text_affinity`、`libliui_core_text_caret_info` 与 canvas/context/text 的 caret 查询，返回段落相对矩形/行号，区分 bidi 亲和和软换行边界；新增 `libliui_ui_text_layout_*` 与 C++26 `ui::TextLayout`，借用主题、读取 `ui::TextEdit` 当前文本/选区/IME preedit，提供 measure/caret/selection/position_at；preedit 参与布局，选择区不包含预编辑，position 把预编辑内的点映射回插入光标；不绘制、不滚动、不修改 TextEdit 状态 | 公共 `ui::TextEdit`（B-419）只有编辑状态，内部 `Ui` 的几何不能直接复用；把 caret/line 语义落到公共 core 文本布局，再用 UI 离屏对象承接 TextEdit，避免复制内部实现；bidi 亲和与 IME 是 A4 的必要验收语义，B-448、B-449 |
| B-461 | A7 阶段一：公共多条目文档流 `libliui_ui_document_flow_*` 与 C++26 `ui::DocumentFlow`；调用方持有文档并提供 measure/position 回调（回调包含条目宽度），流对象管理条目高度/偏移、宽度重排失效、可见前缀与后台预算测量、viewport/scroll、pointer hit 和跨条目 selection/drag 状态；不拥有文档文本、不绘制、不处理焦点/键盘/剪贴板；景的 EntryViewCache 迁移留待后续阶段 | 用户选择连同滚动、指针命中、跨条目选区和选择状态一起公开；为不复制大文本并保留景现有数据所有权，采用调用方回调和 flow 槽位语义；先落地可独立测试的公共交互模型，再迁移唯一消费者，B-448、B-460 |
| B-462 | A7 阶段二：景的 `EntryViewCache` 改为公共 `DocumentFlow` 适配器：保持会话/通道过滤映射 `indices`，通过共享 `DocumentHitTester` 回调提供条目测量与 pointer hit，绘制和轨迹跳转读取 flow 的缓存高度/偏移；景现有的应用层滚动动画与跨通道 `TextSelection` 仍由应用持有（公共 flow 已提供对应状态/API） | 验证公共多条目流能承接唯一消费者并删除景本地的高度/偏移/失效/预算算法；不把景的会话通道过滤和滚动动画细节塞进公共库；应用层跨通道选区带 channel/all_channels 语义，保持现有行为，B-461、B-448 |
| B-463 | A6 文件选择器：用户选择自绘方案；新增可选 `libliui_ui_file_picker` 模块（C ABI 与 C++ `ui::FilePicker`），应用在窗口内绘制并转发 pointer/key/text-input；支持打开多选、保存、选择目录、路径/过滤/保存文件名输入、懒加载目录树、目录导航与键盘/IME 文本编辑；同步扫描目录；不使用 XDG portal，不处理 flatpak Document portal 授权；删除不存在的 `libliui_portal`/`LIBLIUI_BUILD_PORTAL` 文档声明 | 用户明确选择公共 UI 自绘文件选择器；保持可选模块和公共 UI 边界，不依赖 portal/GTK 或外部 kdialog/zenity 进程；文档必须与真实目标一致，B-448 |
| B-464 | B3 方向确认：应用/UI 持有焦点、文本、选区与 Canvas 状态并作为唯一写入者同步进 World；World 只保存共享语义快照、节点/命令/事件/时间/授权并路由 action/command/input；Agency Host 保持组合根，不拥有事件循环、handler 安装或状态路由；公共 UI 增加通用事件分发，但全局焦点、键盘遍历和浮层焦点语义仍由应用/World 持有；无障碍保持公共节点/动作快照与可选 World 投影边界；v0.1 ABI 冻结推迟到完整兼容性审计之后 | 用户于 2026-12-18 在 B3 评审中选择“应用/UI 持有状态，World 只做共享语义与路由”“公开事件分发但焦点由应用持有”，并要求先做完整兼容性审计再冻结；不把内部即时模式 UI 的焦点/浮层状态机直接暴露为冻结 ABI，B-448、A4、A7、A6 |
| B-465 | B3 收尾：实现公共 UI 通用事件分发 `libliui_ui_event_*`、有序目标分发、TextEdit/FilePicker 事件适配器；首轮兼容性审计与事件分发增量审计通过，v0.1 ABI 于 2026-12-18 冻结（0.1.0 / SOVERSION 0）；后续只允许兼容追加 | 用户确认先实现事件分发首版并增量重跑 ABI/测试审计后再冻结；事件分发不拥有焦点，特殊键位映射/焦点遍历/浮层仍由应用或 World 持有；B-464、ABI-COMPATIBILITY-AUDIT.md |
| B-466 | B2 应用级滚动锚定/深度视口局部重排：`DocumentFlow` 追加 `update_anchored`/`clear_scroll_anchor`；锚点激活时 `ensure_visible`/`position_at` 从锚点局部测量，后台重测上方条目按高度差调整 scroll；景宽变化使用锚定更新并同步 scroll，显式滚动/底部跳转清除锚点 | 用户选择先推进 B2 应用级重排并允许冻结后的兼容追加；解决深视口宽度变化仍从条目 0 同步测量的性能问题；不改变已有 ABI，只追加两个函数；B-447、B-465 |
| B-467 | B2 HDR/宽色域输出编码：用户选择分阶段方案；先保持 sRGB 工作空间，内置 scRGB/BT.2100 PQ/Display P3 选择 RGBA16F 交换链并在 shader 做输出编码（HDR 参考白 203 cd/m²），窗口捕获逆变换回 SDR sRGB；非 sRGB 纹理与线性宽色域工作空间留待下阶段 | 用户确认先做 sRGB 工作+输出编码；解决图像描述与像素编码不一致，不新增公共 ABI；阶段限制为 PQ/P3 输出空间混合、sRGB 输入范围和 custom/ICC 仍仅元数据；B2、B-466、COLOR-MANAGEMENT.md |
| B-468 | B2 HDR 线性工作空间：用户选择先为内置 HDR/宽色域窗口启用线性 BT.2020 工作空间（1.0=203 cd/m²），默认 SDR 保持 sRGB；每交换链槽位 RGBA16F 中间帧经最终合成分支编码到 scRGB/PQ/Display P3；HDR 路径将 sRGB 图元与图像/纹理转换到工作空间；捕获转换回 SDR sRGB | 用户选择先覆盖 HDR/宽色域窗口以避免改变默认 SDR 的像素基线与性能；非 sRGB 公共纹理入口、默认 SDR 线性工作空间和 tone mapping 留后续；不新增公共 ABI；B-467、B-466 |
| B-469 | B2 非 sRGB Texture/Image：新增 `libliui_core_color_space`/`libliui_core_pixel_format`、Texture/Image 扩展描述符与 `create_ex` 入口；支持预乘 RGBA8/RGBA16F 及 SRGB/SCRGB_LINEAR/BT2100_PQ/DISPLAY_P3/LINEAR_BT2020 源颜色空间；采样转换到当前工作空间，SDR 裁剪到 sRGB，HDR 保留线性 BT.2020；旧 create 函数保持 sRGB/RGBA8 快捷语义；C++ 封装同步 | 用户允许 B2 兼容追加；补齐非 sRGB 纹理入口；不修改已有 ABI 符号/结构布局；color-representation 和默认 SDR 线性工作空间留后续；B-467、B-468 |

## 3. 继承自 Lyren

| ID | 决定 | 依据 |
|---|---|---|
| I-01 | 直接用原生 Wayland 客户端协议，不用另一套窗口抽象 | [src/wl](https://github.com/huxint/lyren/tree/main/src/wl) |
| I-02 | 即时模式 UI 与自研 Vulkan 2D/文本渲染 | [src/ui](https://github.com/huxint/lyren/tree/main/src/ui)、[src/gfx](https://github.com/huxint/lyren/tree/main/src/gfx) |
| I-03 | HarfBuzz + FreeType + Fontconfig（Linux）文本栈，字形图集与 CJK 换行 | [src/text](https://github.com/huxint/lyren/tree/main/src/text) |
| I-04 | 支持文本输入法、剪贴板、分数缩放和客户端装饰，不退回 X11 | [src/wl](https://github.com/huxint/lyren/tree/main/src/wl) |
| I-05 | 以 `lyren_ui` 作为可复用 UI 代码的初步边界 | [CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt) |

Lyren 自研事件循环不沿用：根据用户要求，Linux 改用 systemd `sd-event`/`sd-bus`
（见 B-03）。Lyren 没有公共 C ABI、跨平台后端或两层公共库设计，这些是本项目的
新工作，不归为原作者决定。
