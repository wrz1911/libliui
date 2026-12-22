# 测试

> 状态：测试计划实施中。当前已实现 `libliui_core` 的基础测试，见第 7 节。

## 0. 环境角色（2026-12-20 用户约定）

- **开发机**（本机，`~/jing/libliui`，Arch + KDE Wayland）：改代码、
  Debug/Release 构建、Wayland/GUI 测试，以及 `packaging/arch/makepkg` 打包。
- **真实用户平台 `note`**（`ssh note`，192.168.1.3，wrz，Arch + KDE
  Plasma/Wayland）：用项目里的 PKGBUILD 正常 `makepkg` 打包、`pacman -U`
  安装后运行验证；无头 RPC 服务端（`libliui-jing-rpc.service`）也部署在
  这里。打包只保留 `packaging/arch/`（Arch），暂不提供其他发行版配置。
- **CI 容器 `libliui-ci`**（`ssh libliui-ci`，路由器上的 Arch 容器，root，
  4 核 8 GiB，无 `/dev/dri` 与 Wayland 会话）：与 GitHub Actions
  （`.github/workflows/ci.yml` → `scripts/ci.sh` 预设矩阵 + 文档链接/World
  覆盖检查、`scripts/install_smoke.sh`、ASan 预设）一样跑测试。容器里没有
  Wayland 会话，`jing.*` GUI 测试会打印 `SKIP: no Wayland session`
  （脚本返回 0，但 CTest 按 `SKIP_REGULAR_EXPRESSION` 标为 Skipped），
  纯 C++ 单元测试照常执行。仓库源码可从 GitHub 直接 clone 进容器
  （容器能访问 github.com 与 Arch 镜像）。

## 0.1 验证入口（先构建全部测试目标）

- 完整验证入口：`cmake --workflow --preset verify-jing-release`。它按
  configure → build 全部目标 → test（`jing-release` 预设）的顺序执行，
  包含测试二进制与 `libliui_unixd`；只构建过 `libliui_jing` 的目录直接
  跑 `ctest` 可能因旧二进制/旧 `libliui_unixd` 报假失败（B-746）。
- 其他预设按同样方式：`cmake --build --preset <name>` 构建全部目标，再
  `ctest --preset <name>`。
- 依赖 Wayland/GPU/AT-SPI/密钥环等前置条件的测试会打印 `SKIP: ...`；
  CMake 对每个测试设置 `SKIP_REGULAR_EXPRESSION "SKIP:"`，CTest 把它们
  显示为 `***Skipped` 并列入 “The following tests did not run”，不再混入
  Passed（B-747）。看结果时同时看 Passed / Failed / Skipped。

## 1. 基线

- Linux 唯一支持目标与硬基线：Clang 23+、C++26、systemd、Wayland、Vulkan；
- 唯一验收环境为 Arch Linux rolling、x86-64-v3；非滚动发行版和更老 CPU 不在测试范围；
- 不把 X11、Windows/macOS 或旧编译器当成测试路径；
- 无头测试使用独立的 headless 后端，不冒充用户可见窗口后端；
- 测试与库实现同样使用 Clang，保持同一编译基线。

## 2. 必测层次

### 2.1 C ABI 与头文件

- 每个公共 C 头分别用 C 和 C++ 编译；
- C++26 封装头编译与 `std::expected` 错误路径测试；
- 公共结构体 `struct_size`、字段偏移/大小、枚举常量和导出符号进入 ABI baseline；
- 新增字段后，用旧结构大小的调用方仍能正确工作；
- 版本号和 ABI 检查必须在发布前运行。

### 2.2 core

- systemd `sd-event` 循环中的 fd、定时器和任务调度；
- Wayland 窗口创建/销毁、surface 尺寸、输入事件和焦点；
- 指针、键盘、IME 预编辑/提交、剪贴板、拖放事件；
- 分数缩放、显示器信息和 DPI；
- Vulkan 设备选择、交换链重建、离屏渲染；
- 字体发现、HarfBuzz 整形、CJK 换行、字形图集和图标；
- 窗口销毁后不再访问回调对象，错误路径不泄漏资源。

### 2.3 ui

- 即时模式控件状态、ID 稳定性和布局；
- 输入、焦点、文本编辑、滚动、菜单、模态和提示；
- Light/Dark 两套主题使用同一控件行为；
- 逐帧状态/输入模拟 + 固定字体/固定 DPR 的离屏截图回归；
- 动态尺寸、最小窗口、缩放和重新布局；
- 不依赖 Qt 或真实鼠标键盘的确定性测试。

### 2.4 集成

- 真实 Linux Wayland 会话中的键盘/指针/IME/剪贴板测试；
- 可使用嵌套合成器/虚拟 Wayland 会话，但不使用 X11；
- 关闭全部可选模块时，core/ui 的构建和测试必须通过；
- 每个新增可选模块都提供独立的编译开关测试矩阵；
- 媒体模块接入后在 Linux/QEMU/PipeWire 等目标上单独测试。

## 3. 图形测试

- headless/离屏 Vulkan 作为主要快速回归；
- 真实 Wayland 会话用于窗口、缩放、输入法、剪贴板和合成器交互；
- 截图基准记录固定字体、主题、DPR 和设备环境；
- GPU 驱动差异不能作为“结果一致”的绝对保证；失败要保留诊断快照；
- 不把性能数字写成跨机器常数。

## 4. ABI 门禁

- 每次修改公共 C 头或模块 C ABI，更新 ABI 记录并运行对比；
- 旧符号删除、签名修改、结构体字段重排/删除必须阻断提交；
- 新增符号、追加字段需要通过“旧调用方仍可编译/运行”的测试；
- ABI 对比可以是自研快照或专用工具（libabigail/abi-compliance-checker），
  但必须保留可复核的基线产物。

## 5. 暂不覆盖

- Windows、macOS 后端（当前不支持；Windows 仅保留评估，macOS 无限期延后）；
- 可访问性/屏幕阅读器；
- 动态插件 ABI（初期不做）；
- 32 位目标及低于 x86-64-v3 的 CPU（不支持）。

## 6. 初始执行方式

实现阶段先提供可手工运行的 CMake/CTest 命令；是否建立 CI、CI 使用什么运行器，
在实现阶段决定。当前文档不声称已有 CI；本地产物见下一节。

## 7. 当前已实现测试（2026-12-16）

- `core.c_abi`：用 C11 编译公共 C 头，检查版本、错误字符串、headless
  Application 的参数校验、无 Wayland 会话时返回平台错误、headless 下创建窗口
  返回不支持、`post` → `run` → `stop` 流程和重复 run/完成后的错误、公共
  icon 注册/注销与参数校验；
- `core.cpp_application`：C++26 `Application`/`Window` 封装、`std::expected`
  错误路径、跨线程 post 唤醒、完成后 post 返回无效状态；
- `core.gfx_error`（无需 GPU）：`gfx::check` 把 `VK_ERROR_DEVICE_LOST` 映射为
  `DeviceLostError`、其他负结果为 `VulkanError`，非负结果不抛异常；
- `core.gfx_device_lost`（需要 Wayland）：通过窗口帧回调注入
  `DeviceLostError`，验证自动重建逻辑设备与 Target、取消挂起帧、重试成功和
  Renderer 代际递增；无 Wayland 时打印 SKIP；
- `core.canvas_core_offscreen` 同时覆盖渲染器设备重建、Target 交换链重建、
  旧 texture/layer 句柄失效与恢复后的离屏重绘；
- `core.static_c_abi` 与 `core.static_cpp_application`（仅
  `LIBLIUI_BUILD_STATIC=ON`）：用 C 与 C++ 分别链接自包含
  `liblibliui_core.a`，验证公共 ABI 和 headless C++ 封装；C 目标显式使用
  C++ 链接器以带入运行时；
- `core.window_state`：KWin 真实会话下验证 state 回调、get_state、set_min_size、
  set_size、toggle_maximize、set_app_id、set_icon_name、set_icon_pixels、
  request_activation、set_decoration_mode 的服务端装饰状态反馈、
  set_shadow 边距（native margin 24）、set_transparent 切换与 scale 状态；
  另验证最大化/全屏恢复到 420×260，并在 `--wait-tiled` 下等待外部 KWin
  “Window Quick Tile Left” 后断言 tiled 状态；
  无 Wayland 时打印 SKIP 并成功返回；
- `core.canvas_wayland`：KWin 真实会话中创建公开窗口，在帧回调内调用新增的
  Canvas 描边矩形、旋转填充/描边、四角独立圆角填充、纵向/横向/角度渐变、
  shimmer、wave 波形、hairline、圆弧、阴影（含旋转/cutout）、裁剪栈、文本测量与
  `text_metrics`（ascent/descent/line_height 一致性）；并验证非法参数/
  额外 pop_clip 的错误码；另创建 2×2 预乘 RGBA8 纹理并以圆角/着色/旋转
  绘制，在应用销毁前释放纹理；无 Wayland 时打印 SKIP；
- `core.input_wayland`：通过内部窗口注入指针/键盘/焦点/text-input-v3 事件，
  验证公开 C++ 回调、内容坐标转换、旧 `libliui_core_window_callbacks` 前缀
  兼容、公开指针 click_count/double_click 序列、`set_text_input`、cursor API
  和异步 paste；新增触控注入序列（id 3 与 id 4 并发 down/move，id 3 up，
  随后 cancel 剩余 id 4），验证公开 TouchEvent 的类型、id、serial/time、
  逐点 cancel 与扣除 CSD margin 后的内容坐标；
  平板注入通过 `wl::Window::on_tablet` 发送 proximity_in 与 pressure，
  验证 C++ `TabletEvent` 的 tool id/type、serial、帧时间戳、压力/距离与
  CSD margin 转换；另注入 `wl::Window::on_tablet_pad` 的
  button/ring/mode_switch，验证 C++ `TabletPadEvent` 的
  pad/group/control、mode/serial、source、角度与 stop；真实 tablet-v2
  协议路径、真实硬件与真实 pad 设备仍未端到端验证；
  另注入 `wl::Window::on_drag` 的 enter/motion/drop/leave，验证 C++
  `DragEvent` 的坐标/margin、serial、MIME 与 payload；另注入
  `wl::Window::on_drag_source` 的 drop_performed/finished/cancelled，
  验证 C++ `DragSourceEvent`，并验证无指针按压时 `start_drag` 返回
  INVALID_STATE；真实 data_device DnD 源/目标链路仍未端到端验证；
  另注入 `wl::Window::on_pointer` 的 relative_motion，验证公开
  `PointerEventType::relative_motion` 与 `relative_x/y`；注入
  locked/unlocked/confined/unconfined 验证 C++ 回调转换；普通 KWin 虚拟
  seat 只有 keyboard capability，`set_pointer_constraint` 在该会话返回
  INVALID_STATE（`wayland-info` 确认 pointer-constraints 与 relative-pointer
  全局存在）；带 fake-input 注入器的 KWin 虚拟会话已在 §25 验证
  lock/confine，物理设备/真实 compositor 仍未端到端验证；
  另在 KWin 虚拟会话中以 `WAYLAND_DEBUG=client` 确认客户端绑定
  `zwp_tablet_manager_v2`、创建 `zwp_tablet_seat_v2` 并在退出时销毁；
  通过真实 Input 路径在按下按钮后触发 pointer_leave，确认合成
  的 release 带 `cancelled` 且空按钮 leave 不产生额外取消；无 Wayland 会话时
  打印 SKIP 并返回成功，带
  `--require-wayland` 时必须真实运行；
- `core.primary_selection`：KWin 会话中读取外部 `wl-copy --primary` 写入的
  主选区文本，再通过公开 `copy_text_primary` 写入新文本并自读验证，paste 事件
  source 必须为 primary；无 Wayland 时打印 SKIP，真实运行需 `--require-wayland`
  且外部 primary selection 已存在；
- `core.system_appearance`：调用 XDG portal Settings 读取 reduced-motion 与
  contrast；无 portal 时打印 SKIP 并成功返回，带 `--require-portal` 时要求
  真实读取成功；`--watch` 在 Loop 上建立 AppearanceWatcher，可用
  `--wait-ms`、`--expect-reduced-motion`、`--expect-contrast`、
  `--expect-changes` 配合模拟 portal 的 SettingChanged 做自动断言；
- `core.abi_symbols`：用 `nm -D --defined-only` 读取共享核心导出符号，与
  `tests/core/expected_core_abi.txt` 的排序基线精确比较；新增、缺失或意外
  导出都会失败；
- `core.abi_headers`：用 Python libclang 解析全部公共 C 头，生成函数签名、
  typedef、枚举值、版本宏和结构体字段/偏移/大小/对齐快照，与
  `tests/core/expected_core_abi_headers.txt` 精确比较；需要 Python3 与
  Clang 的 Python 绑定；
- `core.abi_inventory`：检查全部 `include/libliui/*/*.h` 恰好被一个 ABI 头
  快照覆盖，并检查每个公共共享库 target 都有同名 `expected_*_abi.txt` 符号
  基线；防止新增公共头或目标被遗漏在 ABI 快照之外；
- `ui.abi_symbols`：用 `nm -D --defined-only` 读取 `libliui_ui` 导出符号，
  与 `tests/ui/expected_ui_abi.txt` 精确比较；
- `ui.abi_headers`：用同一 libclang 工具和 `--surface ui` 快照
  `include/libliui/ui/*.h`，与 `tests/ui/expected_ui_abi_headers.txt` 精确比较；
- `ui.text_edit`：公共 `ui::TextEdit` 的单行/多行插入、grapheme 删除、
  选区/选词、撤销/重做边界、IME preedit 与 commit 批次、按键回退合并和
  公共 core 字素边界 API；离屏 `TextLayout` 的 measure/caret/selection/
  position、bidi 亲和与 preedit 几何；
- `ui.document_flow`：公共多条目文档流的回调测量、宽度重排估算、可见前缀
  精确重排、后台预算、scroll clamp、pointer hit、跨条目 selection/drag、
  失效/回调替换与失败回调回滚；
- `ui.file_picker`：可选自绘文件选择器的 C ABI/C++ 封装、打开/保存/选目录、
  路径/过滤/文件名输入、目录树/键盘导航、pointer 命中、结果路径与目录读取、
  后台扫描 poll 与大目录回归；
- `ui.core_state`：迁移的 easing/spring、Paper/Obsidian 主题、主题规模层级、
  focus ring 颜色/宽度/偏移 token、高对比度主题变换、
  `TextEdit` 插入/选择/删除、UTF-8 边界与单词边界、通用快捷键解析/格式化/
  录制/匹配与保留快捷键、CJK 文本插入/选择/删除与词边界、运行时图标注册后的
  SVG 栅格化、grapheme 边界（组合音标/ZWJ/旗帜/CRLF）与按 grapheme 的
  TextEdit 光标/删除、floor/ceil、选词与逻辑段落选择、TextEdit 光标/锚点
  亲和保存与插入/全选更新、同长度不同内容的 grapheme 缓存失效；
  另有 70 KiB 文本重用/同长度 CRLF 变化失效、300 KiB 超过边界上限时仍正确
  分段的用例；bidi 覆盖 ASCII、希伯来、拉丁/希伯来/数字混合的 run 与视觉
  顺序、中性文本默认 LTR、强制基方向与空行；
- `ui.layout`：流式布局换行、窄/宽容器自适应、grow/shrink、约束、padding、
  溢出、列方向、grow 后换行、交叉轴对齐、主轴 justify start/center/end/
  space_between（含列方向）、自适应/固定网格、行高、碰撞检测、
  1x/1.25x/1.5x/2x 物理像素吸附与不重叠，`with_min_hit_target` 的
  12×12 → 28×28 提级，`with_hit_target` 在 flow/grid 及测量版本中的自动
  命中目标约束与网格测量宽度，浮动定位的下方/翻转/平移/收缩，
  断点宽度分类与自定义阈值，wrapped flow/grid 黄金布局快照，
  next/previous/方向键焦点导航，以及
  `with_hit_target` 显式传入 44×44 触控目标，
  `flow_measured`/`grid_measured` 的测量上下文、结果和静态回退，flow 压缩后
  二次测量与行/列方向的交叉轴高度/宽度重算，以及 grid 行高二次测量传播；
- `ui.measure`（无需 GPU）：空文本、字号缩放、CJK 可测量、换行行数与高度、
  显式换行、按钮/芯片/图标按钮尺寸、文本域按显式行/换行/CJK 的测量、
  toggle/slider/tabs/segmented 默认尺寸、text_box 内容/图标/清空/快捷键/
  secret 宽度、UAX #14 连字符断行、多行 label 的可见行/省略号/高度截断、
  主题行高与 padding token、1x/1.25x/1.5x/2x 下的横/竖 hairline 物理像素；
  `ui.measure` 还比较混合/希伯来文本的 Shaper glyph run 顺序与 bidi 视觉
  run 顺序；
  `ui.measure` 的 bidi 光标测试覆盖纯 LTR/RTL 与混合文本的 grapheme 边界
  视觉往返、previous/next 亲和映射与命中输出、端点回退、跨 run 光标顺序、
  整行选区合并与跨视觉 run 选区拆分；
  `ui.measure` 还验证视觉方向步进（LTR/RTL/混合 bidi 的 grapheme 跨 run
  顺序与端点停止）及 `visual_edge`（LTR/RTL/混合/空文本），并在聚焦文本
  框上模拟 Left 键、Home、Shift+Left，检查 IME cursor/anchor 字节按视觉
  顺序移动且选区扩展；聚焦文本域验证纯 LTR 与混合 bidi 多行在视觉行边沿
  的 Right/Left 跨行到相邻行视觉对边；
  还用合成单字形 LTR/RTL ligature 验证 shaping cluster 内插值，以及真实
  组合音标（a + combining acute）和 ZWJ 家庭 emoji 的光标边界往返；
  指定 Noto Sans 测试 `ffi`、指定 Noto Sans Arabic UI 测试 RTL 连字，
  校验 x_at 采用 GDEF ligature caret 且 offset_at 命中对应 grapheme 边界；
- `ui.focus`（无需 GPU）：Tab/Shift-Tab 顺序与循环、方向键几何导航、
  Enter/Space 激活、不可激活焦点项保留按键、指针按下聚焦、焦点环绘制路径、
  完全裁剪项跳过、部分裁剪焦点环的 clip 规则、模态打开清焦点与关闭恢复、
  slider 的方向键/Home/End、
  滚动容器内离屏焦点项进入 Tab 顺序并自动滚动到可见区，嵌套滚动容器逐层
  滚动到焦点可见、`focus_visible()` 查询与指针/键盘焦点可见性切换、聚焦项
  消失时清理焦点、tabs/segmented roving focus 与鼠标点击聚焦、默认/取消按钮
  与焦点激活优先、文本框消费 Enter 优先、锚点式 popover 的视口内定位、
  focus_trap popover 的首焦点/循环 Tab/Enter 激活/关闭恢复、菜单关闭恢复
  焦点与焦点可见性、菜单打开聚焦首个可聚焦项、菜单 Up/Down 线性循环
  跳过 label-only 项与回绕、disabled 项可聚焦但 Enter 不激活、Home/End、
  Enter 激活、文本键 label 前缀循环 typeahead（ASCII 大小写不敏感）、Tab
  关闭菜单并把焦点交回 base Tab 导航、菜单焦点项自动滚入可见区、
  嵌套菜单 Right/Enter 打开、Left 返回父项、子菜单内 Up/Down/disabled/
  typeahead 只作用于当前层、指针点击打开子菜单并激活叶子项、
  指针悬停打开子菜单且重复悬停不重复压栈、
  布局调试覆盖层遵守当前裁剪
  并产生绘制图元、滚动调试覆盖层产生绘制图元；另验证 modal/menu 打开时
  取消活动按压（`has_active()` 与 held 状态），底层控件在覆盖层关闭后
  不会接收残留释放；模态焦点测试覆盖 generic modal 打开聚焦首个 body
  控制、confirm 初始聚焦 OK、Enter 激活默认、Shift-Tab 到 Cancel、
  在 Cancel 上 Enter 关闭但不执行确认，以及 modal Tab 在 modal 停靠点内
  循环（含关闭按钮）、`request_activate` 下一帧可激活多个匹配控件且只消费一次；
- `ui.input`（无需 GPU）：Ui 左键双击检测的时间/位置阈值、超时、远距离、
  右键排除、平台显式 `double_click` 保留、连续点击计数 1–4、拖拽阈值
  （越界回返仍不点击）、小位移点击、嵌套滚动滚轮路由/边界冒泡，以及
  `ui::TouchPointer` 的单指 tap/drag/cancel（取消不点击）、同帧 tap、
  第二指取消活动按压与双指质心滚动；另覆盖 `ui::PointerInput` 的
  enter/leave、press/motion/release 拖拽、滚轮、取消 release 不点击，以及
  `ui::TabletPointer` 的 proximity/tip/motion/pressure 与 proximity-out
  取消待处理 tip press；
- `ui.graphics`（Wayland + Vulkan）：离屏渲染固定 640×360 UI 场景（控件、
  文本、图标、渐变、裁剪、圆弧、阴影、卡片），生成 32×18 分块平均 RGB
  签名并与基线比较；无 Wayland 时打印 SKIP；
- `ui.localization`（无需 GPU）：`Ui::translate` 无翻译器回退、翻译替换、
  空串回退、异常回退与 clear；溢出 tabs 请求 `More`，确认模态请求
  `Close`/`Cancel`，应用提供的 action label 不被自动翻译；另验证
  `i18n::Locale` 的 `zh_CN.UTF-8`/`en_US.UTF-8@euro`/`C`/`POSIX` 归一与
  子标签回退、`LC_ALL`→`LC_MESSAGES`→`LANG` 优先级，`i18n::Catalog`
  内存条目与文件载入（转义、locale fallback、错误行号）、ICU MessageFormat
  文本/复数/数字/日期参数、`format_number`/`format_date`，以及 catalog
  接入 `Ui::translate`；
- `ui.i18n_c`（无需 GPU）：C11 调用公开 `libliui_ui` 本地化 C ABI，验证
  locale 归一/长度/fallback、catalog add/translate、MessageFormat 文本参数、
  缺失键回退、de-DE 数字与日期格式化、错误输出清理及 `libliui_ui_free`；
- `ui.i18n_cpp`（无需 GPU）：C++26 `Locale`/`Catalog`/`MessageArgument`，
  验证 `std::expected`、locale fallback、翻译/复数格式化、数字/日期与
  缺失目录文件错误；
- `ui.static_i18n_c`/`ui.static_i18n_cpp`（仅 `LIBLIUI_BUILD_STATIC=ON`）：
  同一 C/C++ i18n 测试分别链接 `libliui_ui_static`，验证静态归档与
  `libliui::ui_static` 的链接接口；
- `ui.theme_c`/`ui.theme_cpp`（无需 GPU）：公开 `libliui_ui` 主题 C ABI 与
  C++26 `Theme`，验证 light/dark 标志、背景颜色差异、默认 radius/font_size、
  high_contrast 新句柄/boost、派生颜色、wood/fire 五行色、非法 token 与
  move-only RAII；
- `ui.static_theme_c`/`ui.static_theme_cpp`（仅 `LIBLIUI_BUILD_STATIC=ON`）：
  同一主题测试分别链接 `libliui_ui_static`；
- `ui.layout_c`/`ui.layout_cpp`（无需 GPU）：公开 C ABI 与 C++26 布局 API，
  验证 flow 换行/间距/不重叠、grid 行换行、宽度分类、浮层定位、
  像素吸附、重叠判定、最小命中目标与非法参数；
- `ui.static_layout_c`/`ui.static_layout_cpp`（仅 `LIBLIUI_BUILD_STATIC=ON`）：
  同一布局测试分别链接 `libliui_ui_static`；
- `ui.scroll_geometry`（无需 GPU）：公开 Scrollbar/ScrollArea 无状态几何、
  轨道命中与拖动值换算，覆盖垂直/水平滚动条、thumb/track/miss、钳制与
  无溢出布局；
- `ui.menu_geometry`（无需 GPU）：公开 Menu 的条目/分隔线几何与命中，
  覆盖内边距、分隔线不可命中、禁用项仍保有几何和越界索引拒绝；
- `ui.canvas_c`/`ui.canvas_cpp`（无需 GPU）：公开 UI Canvas 文本样式角色
  （display/body/micro 等）、主题颜色 token、非法角色/颜色/空参数，以及无
  core canvas 的视图对 fill/stroke/text/measure/focus-ring/separator/icon 的
  错误路径；C++ 同时验证 `std::expected` 与 text_style；
- `ui.static_canvas_c`/`ui.static_canvas_cpp`（仅 `LIBLIUI_BUILD_STATIC=ON`）：
  同一 Canvas 测试分别链接 `libliui_ui_static`；
- `ui.button_wayland`（需要 Wayland；无会话时 SKIP）：公开 UI Button 的
  primary/secondary/ghost、hover/pressed/focus/disabled 状态、图标绘制、
  measure_button、draw_button 与非法高度/空矩形错误；同时绘制 Toggle
  on/off/focused/disabled、Slider accent/普通填充/disabled 与 Chip
  label/lead/trail/selected/disabled，并测量绘制 Checkbox 的 checked/
  disabled、TextField 的 value/placeholder/icon/shortcut/secret 与非法高度；
  同时测量绘制 Link 的普通/hover+focus 状态与 Tabs 的 label 数组/selected/
  hovered/focus、Segmented 的 proportional 测量与 focused 绘制、Spinner
  圆弧、Skeleton 静态占位、Menu 的 checked/danger/separator 与
  Tooltip/Toast 绘制、UI Canvas shadow/gradient；真实 KWin 会话可用
  `--require-wayland` 强制验证；Dialog 标题/换行 detail/action/cancel 与
  TextArea 多行/placeholder/焦点绘制，Select 的 value/chevron/焦点绘制，
  Label 的 role/对齐/多行绘制，Scrollbar 的垂直几何与 hover 绘制，
  Progress 的 200×6 测量与 value 绘制，Badge 的 20px 高/accent 绘制，
  Radio 的 checked/focus 绘制，Avatar 的 40px 圆形/initials 绘制，Banner
  的 danger title/message/icon 卡片绘制，Icon 的 20px search 绘制；
  CalendarGrid 的 336×288 测量/selected/today 绘制，PillarStrip 的 5 柱
  240×84 测量/竖排绘制，DateTimePicker 的自适应宽度/40 高测量与 focused 字段绘制；
  List 的 160px 高/选中+disabled+hover+focused 行绘制；
  Table 的 276×120 测量/选中+focus 行与列内文本绘制；
  Breadcrumb 的标签/分隔/hovered/当前项绘制，Pagination 的 224×32
  测量/边界禁用与 hovered+focused 按钮绘制；
  Accordion 的 360px 宽/展开+折叠段/hover+focus 行与正文绘制；
  Popover 的 320px 宽/title+message+icon 浮层卡片绘制；
  IconButton 的 40px 尺寸/20px 图标/active+hover+focus 绘制；
  NumberInput 的 160×40 测量/2.5ms 格式/按钮 hover+focus 绘制；
  Stepper 的三步/current=1、check+数字、连接线与标签绘制；
  ProgressRing 的 64×64/value=0.5 环形进度绘制；
  Rating 的 value=3/maximum=5/136×24 测量与填充/空星/focus 绘制；
  ColorSwatch 的 32px 红色块/selected+hover+focus 绘制；
  Card 的 320px 宽/title+message+footer+icon 内联卡片绘制；
  Timeline 的三项/active+disabled/连接线+圆点+标签绘制；
  TreeView 的三行/136px 高/depth 缩进+expanded chevron/selected+hover+
  focus/disabled 行绘制；
  RangeSlider 的 240×32 测量/low=25/high=75 双滑块/区间+focus 绘制；
  MenuButton 的 label+icon+尾部 chevron/hover+focus 按钮绘制；
  ColorPalette 的 6 色/3 列/84×54 测量与 selected+hover+focus 网格绘制；
  MenuBar 的三项/40px 高/selected+hover+focus+disabled 顶栏绘制；
  SplitButton 的 Save+icon/主区域 hover+focus/箭头 hover/40px 绘制；
  StatusBar 的 Ready/100% 左右文本、28px 高测量与绘制；
  AppBar 的 Almanac/Today/leading+trailing icon/56px 高测量与绘制；
  SearchField 的 240×40、value=tea/placeholder=Search/focus 与清除图标绘制；
  ScrollArea 的 240×160 测量、内容回调一次与 400×300 内容裁切/双滚动条绘制；
  Image 用 2×2 纹理的 64×64 默认尺寸测量与圆角/着色绘制；
- `ui.static_button_wayland`（仅 `LIBLIUI_BUILD_STATIC=ON`）：同一按钮测试
  （含 Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/
  Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 绘制）链接
  `libliui_ui_static`；
- `ui.toggle_c`/`ui.toggle_cpp`（无需 GPU）：公开 Toggle 默认/自定义高度
  尺寸、状态位组合与非法高度/状态/描述符/空输出；
- `ui.static_toggle_c`/`ui.static_toggle_cpp`（仅 `LIBLIUI_BUILD_STATIC=ON`）：
  同一 Toggle 测试分别链接 `libliui_ui_static`；
- `ui.slider_c`/`ui.slider_cpp`（无需 GPU）：公开 Slider 默认/自定义
  width/height、NaN value、非法状态/负数尺寸/空输出与描述符版本；
- `ui.static_slider_c`/`ui.static_slider_cpp`（仅 `LIBLIUI_BUILD_STATIC=ON`）：
  同一 Slider 测试分别链接 `libliui_ui_static`；
- `ui.accessibility`（无需 GPU）：默认不采集节点；启用后覆盖按钮与图标按钮
  名称/焦点、标签文本、text_box 的 placeholder/value 与 secret 不暴露值、
  text_area 值、toggle 的 checked、slider 百分比值与 numeric 范围/步长/
  当前值、chip 的 toggle 状态、
  link 名称、tabs 的 page tab list/selected tab，以及菜单容器、菜单项与
  label-only 项；同时检查 AT-SPI 风格角色名映射、节点 parent、tab 与菜单项
  父子关系、带名称 dialog 的 body 子控件 parent，以及 confirm 标题作为
  dialog 名称；segmented 的 grouping/radio_button 与 selected，以及
  scroll_pane 包裹滚动内容；嵌套菜单验证 root menu、父菜单项、子菜单 node
 与子菜单项的 parent 链；另验证 `Ui::request_value` 在下一帧应用到滑块
  并更新 numeric 语义；带 label 和 tip 的按钮把 tip 暴露为节点 description，
  带 shortcut 的文本框把 shortcut 暴露为节点 help text；标签、文本框与
  文本域带 has_text，secret 文本框不带 Text 语义；窗口节点验证
  role=window、active 状态与控件 parent 指向窗口；
- `cmake --build --preset dev` 会同时构建内部 `libliui_ui_internal`；
- 完整验收入口：`cmake --workflow --preset verify-jing-release`（见 §0.1，
  构建全部目标再测试，避免只构建应用 target 后的测试二进制过期）；
- 构建测试：`cmake --preset dev`、`cmake --build --preset dev`、
  `ctest --preset dev`（32 项）；静态选项用
  `cmake --preset static`、`cmake --build --preset static`、
  `ctest --preset static`（47 项，多出 15 项静态消费测试）；另曾手工验证安装到
  临时前缀后的外部 CMake 消费项目；
- 可选 image 模块用 `--preset image`（36 项）或 `--preset image-static`
  （53 项，含 image 共享/静态与静态消费测试）；详见第 22 节；
- 可选 net 模块用 `--preset net`（35 项）或 `--preset net-static`
  （51 项，含 net 共享/静态与静态消费测试）；详见第 23 节；
- 可选 icons 模块用 `--preset icons`（35 项）或 `--preset icons-static`
  （51 项，含 icons 共享/静态与静态消费测试）；详见第 28 节；
- 可选 media 模块用 `--preset media`（88 项）或 `--preset media-static`
  （121 项，含 net、media_core、audio_decode、player、local、audio_output、
  media_ui、providers、media_net、accounts、accounts_keyring 共享/静态与
  静态消费测试）；详见第 29–39 节；
- 导出符号通过链接器版本脚本限制为 `libliui_core_*`/`libliui_ui_*`，并由
  `core.abi_symbols`/`ui.abi_symbols` 自动对比基线；公共 C 头声明与结构体
  布局由 `core.abi_headers`/`ui.abi_headers` 对比。

## 8. Wayland 图形烟测（手工，2026-12-16）

在 Arch rolling 上以虚拟 KWin 会话验证：

```sh
tmp=$(mktemp -d /tmp/libliui-wayland-XXXXXX)
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
cat > "$tmp/session.sh" <<'EOF'
#!/bin/sh
set -u
/path/to/build/libliui_wayland_text_public_demo --quit-after-ms 7000
EOF
chmod +x "$tmp/session.sh"
dbus-run-session -- env XDG_RUNTIME_DIR="$tmp/run" \
  XDG_CONFIG_HOME="$tmp/config" XDG_CACHE_HOME="$tmp/cache" \
  XDG_STATE_HOME="$tmp/state" \
  kwin_wayland --virtual --socket "libliui-test-$$" --width 1200 --height 900 \
  --no-lockscreen --no-global-shortcuts --no-kactivities \
  --exit-with-session "$tmp/session.sh"
```

验证结果：公开 C ABI 演示与 C++26 封装演示均退出码 0；会话内 `spectacle`
截图确认窗口真实显示，渲染 Obsidian/Paper 两个面板和中文文本。截图保存在
[`images/stage1-wayland-window.png`](images/stage1-wayland-window.png)。
KWin 虚拟输出不支持 `grim` 的 wlr-screencopy 协议；真正的当前 Wayland 会话中
可直接运行演示程序。该烟测尚未接入 CTest。

同一会话可用 C++26 封装演示做同样验证：

```sh
/path/to/build/libliui_wayland_text_cpp_demo --quit-after-ms 7000
```

## 9. 内部 UI 预览烟测（手工，2026-12-16）

同一套虚拟 KWin 会话中运行：

```sh
/path/to/build/libliui_ui_preview_demo --quit-after-ms 7000
```

验证结果：退出码 0；会话内 `spectacle` 截图确认 Paper/Obsidian 两套主题中的
按钮、开关、滑块、标签页、分段控件、文本框、文本域、图标、spinner 和骨架屏
均渲染正常。截图保存在
[`images/stage2-ui-preview.png`](images/stage2-ui-preview.png)。该演示仍使用
内部 `libliui_ui` 实现，不代表公共 UI API 已经稳定。

自适应面板验证：以 `libliui_ui_preview_demo --width 900 --quit-after-ms 7000`
运行时，两个主题面板由并排变为上下两行，窗口高度自动为 1262；退出码 0，
截图窗口边界 900×1262，控件无重叠。截图保存在
[`images/stage2-ui-adaptive-narrow.png`](images/stage2-ui-adaptive-narrow.png)。

## 10. 公共输入事件烟测（2026-12-16）

在虚拟 KWin 会话中使用 `--require-wayland` 运行白盒测试：

```sh
/path/to/build/tests/core/libliui_core_input_wayland_test --require-wayland
```

验证结果：退出码 0；公开 C++ 回调收到 pointer、key、focus、IME 事件，旧大小
的回调表仍能创建窗口；注入的事件坐标按窗口内容区换算；cursor 非法值被拒绝；
paste 回调收到异步结果（本次为空剪贴板）。该测试使用内部窗口注入事件，不经过
真实合成器的鼠标/键盘设备（另含 tablet pad 公共回调注入）；注入的连续左键
按下依次产生 click_count 1/2/3/4/1/1，double_click 与计数一致；真实设备
硬件端到端验证仍按 B-224 延后；KWin fake-input 的触控、pointer 与跨窗口
拖拽端到端见第 24–26 节。

同一白盒输入测试在 KWin 虚拟输出配置 `scale=1.5` 下以 `--require-wayland`
运行，退出码 0；窗口和注入事件的逻辑坐标路径未因分数缩放改变。

## 11. HiDPI 分数缩放烟测（手工，2026-12-16）

KWin 的 `--scale` 只对窗口模式生效，虚拟输出需要用输出配置设置缩放。本次在
隔离的 `XDG_CONFIG_HOME` 中放置 `kwinoutputconfig.json`，把 `Virtual-0` 的
`scale` 设为 `1.5`，再以 `kwin_wayland --virtual --width 1800 --height 1200`
运行内部 UI 预览。

验证结果：

- compositor 下发 `wp_fractional_scale_v1.preferred_scale(180)`；
- 客户端逻辑窗口 1120×680，`wp_viewport.set_destination(1120, 680)`，物理窗口
  实测 1680×1020；
- `spectacle` 截图 1800×1200，窗口边界 1680×1020，文字、图标、圆角和控件
  间距清晰且无重叠；
- 截图保存在 [`images/stage2-ui-hidpi-1.5x.png`](images/stage2-ui-hidpi-1.5x.png)。

该结果验证了分数缩放路径与布局在 1.5x 下的渲染；运行时 scale 变化见第 15
节，多输出不同 DPI 的 KWin 虚拟输出集成测试见第 17 节；物理多显示器硬件
验证仍待。

2x 输出配置复测：`Virtual-0 scale=2`、虚拟输出 2400×1600，预览退出码 0；
逻辑窗口 1120×680，截图 2400×1600，窗口边界实测 2240×1360，控件与文本无
重叠。

## 12. 静态链接验证（2026-12-16）

`LIBLIUI_BUILD_STATIC=ON` 的构建通过 47/47 测试；`core.static_c_abi` 与
`core.static_cpp_application`、`ui.static_i18n_c`、`ui.static_i18n_cpp`、
`ui.static_theme_c` 与 `ui.static_theme_cpp` 链接静态归档，`ldd` 不再出现
`liblibliui_core.so`/`liblibliui_ui.so`，而 libsystemd/Wayland/文本栈/
Vulkan/ICU 仍为动态依赖。

安装到临时前缀后的外部 CMake 消费工程分别用 C（启用 CXX 语言）与 C++ 链接
`libliui::core_static` 的验证现已自动化：`scripts/install_smoke.sh` 安装
`static`、`media-static` 与 `file-picker-static` 后，用
`find_package(libliui CONFIG REQUIRED)` 构建共享/静态外部消费者（core
C/C++、UI C++、unix C++、media metadata C++、ui_file_picker C++）；
历史手工验证中 pkg-config 的 `libliui_core`（共享）与
`libliui_core_static`（静态）消费命令也均成功。
静态归档导出 30 个公共 `libliui_core_*` 符号，内部对象以 hidden visibility
编译；`libliui_ui_static` 导出 16 个 `libliui_ui_*` 本地化符号。另用静态
pkg-config 直接编译公开 C 演示，确认不依赖
`liblibliui_core.so` 后在 KWin 虚拟 Wayland 会话中运行退出码 0。

## 13. 公共窗口状态烟测（手工，2026-12-16）

`core.window_state --require-wayland` 在 KWin 1x 与带 `--expect-scale 1.5`
的 1.5x 输出配置下均通过：state 回调收到初始 configure，scale 与输出一致，
set_size/set_min_size/toggle_maximize 成功。
同一测试设置 app id 并请求激活，KWin 虚拟会话的 `WAYLAND_DEBUG` 日志确认
`xdg_toplevel.set_app_id("org.libliui.core.window-state-test")` 与
`xdg_activation_v1.activate` 请求；还确认 `xdg_toplevel_icon_manager_v1`
的 `create_icon`、`set_name`、`set_icon` 与 icon 对象销毁请求，以及像素图标
的 `wl_shm.create_pool`、`create_buffer`、`add_buffer` 请求。
测试还验证 toggle_maximize 恢复、fullscreen 退出恢复尺寸为 420×260；
`--wait-tiled` 模式下在同一会话约 2.7s 后执行
`qdbus6 org.kde.kglobalaccel /component/kwin org.kde.kglobalaccel.Component.invokeShortcut
'Window Quick Tile Left' default`，随后 get_state 返回 tiled=true。

## 14. 系统外观 portal 烟测（手工，2026-12-16）

在私有 `dbus-run-session` 中启动模拟的 `org.freedesktop.portal.Settings`
服务，实现 `ReadOne` 并返回 `reduced-motion=1`、`contrast=1`；
`core.system_appearance --require-portal` 输出
`reduced-motion=1 contrast=1` 并退出 0。无 portal 的普通 CTest 中打印 SKIP
并成功返回；另用仅实现旧 `Read` 的模拟服务验证双层 variant 回退路径；同一
模拟 portal 环境下预览应用启动并退出码 0。

运行时订阅烟测：模拟服务在 1s 发 `contrast=0`、1.4s 发
`reduced-motion=0`、1.8s 重复发 `contrast=0`、2.2s 发其它 namespace 的
SettingChanged；执行
`core.system_appearance --watch --wait-ms 3000 --expect-reduced-motion 0
--expect-contrast 0 --expect-changes 2`，输出两次 `changed`，最终
`final reduced-motion=0 contrast=0 changes=2` 并退出 0；重复值与无关 key
未触发回调。同一模拟 portal 与 KWin 虚拟会话中运行预览，收到信号后重建
主题并退出码 0。

## 15. 运行时 scale 集成测试（2026-12-16）

`tests/integration/runtime_scale.sh [build-dir] [scale]` 启动私有
`dbus-run-session` + KWin 虚拟输出（1200×900），运行
`libliui_ui_runtime_scale_test --require-wayland --expect-scale 1.5`。
测试程序创建真实 Wayland 窗口、进入全屏并使用 Vulkan 渲染循环；外部脚本在
约 2s 后执行 `kscreen-doctor output.Virtual-0.scale.1.5`。程序在重配置后
重新计算布局并绘制，断言：

- 窗口逻辑宽度从 1200 变为 800；
- 宽度分类从 expanded 变为 medium，自适应网格列数从 2 变为 1；
- 文字图集字形栅格高度从 14 变为 21 缓冲像素。

实测输出：`runtime scale test passed: 1.00x -> 1.50x, logical width 1200 ->
800, columns 2 -> 1, glyph height 14.00 -> 21.00`，脚本退出 0。该测试没有
注册进 CTest，因为需要 KWin 虚拟会话和外部 scale 变更；普通 CTest 仍保持
32/47 项。

## 16. 自动图形回归（2026-12-16）

`libliui_ui_graphic_regression_test` 在真实 Wayland 会话中创建离屏 Vulkan
目标，使用 Fonts/Shaper/Atlas/Painter 和 Ui 控件绘制固定 640×360 画面，
读出 RGBA 后计算 32×18 个 20×20 像素块的平均 RGB。签名基线为
[`expected_graphic_signature.txt`](../tests/ui/expected_graphic_signature.txt)，
逐通道允许 3 级误差；画面参考图见
[`images/stage2-ui-graphic-regression.png`](images/stage2-ui-graphic-regression.png)。
固定场景覆盖文字、图标、圆角卡片、渐变、裁剪、圆弧、阴影、按钮、chip、
toggle、slider、text_box 与 tabs。无 Wayland 的 CTest 会打印 SKIP。

在 KWin 虚拟会话中运行：

```sh
tests/integration/graphic_regression.sh build
# 有意修改场景或渲染后更新基线
tests/integration/graphic_regression.sh build --update
```

实测输出：`graphic regression passed: max per-cell channel delta 0 (tolerance 3)`。
基线随 Arch 字体/渲染栈标定；升级字体、GPU 驱动或有意改变场景后应人工确认
画面并重新生成基线，而不是盲目覆盖。

## 17. 多输出 DPI 集成测试（2026-12-16）

`tests/integration/multi_output_dpi.sh [build-dir]` 启动 KWin
`--virtual --output-count 2` 会话，用 `kscreen-doctor` 把 Virtual-0/Virtual-1
分别设为 1.0x/1.5x，再运行已有的
`libliui_ui_runtime_scale_test --require-wayland --expect-scale 1.5`。
约 2s 后通过 `qdbus6 org.kde.KWin /Scripting` 的 `loadScript`/`start` 加载
KWin 脚本，脚本用 `workspace.screens` 找到 Virtual-1，并用
`workspace.sendClientToScreen` 把标题包含 `runtime scale test` 的全屏窗口
移动到 Virtual-1。

实测输出沿用 runtime scale 测试：
`runtime scale test passed: 1.00x -> 1.50x, logical width 1200 -> 800,
columns 2 -> 1, glyph height 14.00 -> 21.00`，脚本最终输出
`multi_output_dpi: passed (Virtual-0 1.0x -> Virtual-1 1.5x)`。该测试依赖
KWin 的默认初始输出为 Virtual-0、输出名为 `Virtual-0`/`Virtual-1` 以及
KWin scripting 接口；不注册进 CTest。

## 18. UI 文案翻译钩子（2026-12-16）

`ui.localization` 验证 `Ui::set_translator` / `translate` / `clear_translator`：
没有翻译器时返回原键；翻译器返回非空 `std::string` 时替换；返回空串或抛出
异常时回退原键；`clear_translator` 后恢复回退。测试还记录内置文案请求：
窄宽溢出 tabs 会通过翻译器请求 `More`，确认模态通过翻译器请求 `Close` 与
`Cancel`，而应用传入的 action label（例如 `Confirm`）不会自动翻译。应用
仍负责调用公开 `libliui_ui` 的 locale/catalog API 完成 locale 选择、消息
目录加载、复数与格式化；C ABI/C++26 封装由 `ui.i18n_c`/`ui.i18n_cpp`
覆盖，并受 `ui.abi_symbols`/`ui.abi_headers` 基线保护。

## 19. AT-SPI 投影测试（2026-12-16）

`tests/integration/atspi_bridge.sh [build-dir]` 在私有
`dbus-run-session` 中运行 `libliui_ui_atspi_bridge_test`。测试程序启动投影、
等待 `org.a11y.atspi.Registry` 接受 `Embed`，发布包含根级 label、dialog、
dialog 内按钮、根级按钮和 switch 的语义树，再用独立 sd-bus 客户端查询根
`Name`/角色、`GetChildren`、节点角色/名称、`focused`/`focusable`/`checked`
状态、`Parent` 属性与 Application `Id` 的写入/读取。测试还验证非零 id
节点稳定在 `i<hex>` 路径、id 0 label 使用内容派生路径，并在后续增删根级
子节点后保持 label 路径稳定。

事件测试通过单独的 sd-bus 客户端安装 app sender match 与 filter，触发两次
快照更新并检查事件流：第一次给 Save 加焦点、勾选 switch 并新增根级按钮，
等待 `ChildrenChanged` add（index 4、子引用 `(so)`）、`StateChanged`
focused=true、`StateChanged` checked=true 和 `Focus`；第二次移除 Save、
把焦点移到 OK 并取消 switch 勾选，等待 `ChildrenChanged` remove（index 2）、
`StateChanged` checked=false、focused=true 和 `Focus`。每次更新要求恰好
四个事件，并验证 label 路径在增删后仍指向同一节点。

Component 测试验证节点 `GetInterfaces` 声明 Component，并检查：
`GetExtents` 的窗口坐标与父坐标换算（按钮父坐标扣除 dialog 原点）、
`GetPosition`/`GetSize`、`GetLayer`（dialog 7/window、button 3/widget）、
`Contains` 命中与未命中，以及 `GetAccessibleAtPoint` 在 dialog 上返回
其子按钮 OK。根对象不导出 Component；屏幕坐标目前没有 Wayland 全局窗口
偏移，按窗口坐标处理；`GrabFocus`、`Set*` 与 `ScrollTo*` 返回 false。

Action 测试验证可操作按钮声明 Action、`NActions=1`、`GetActions` 返回
`("Click", "", "")`、`GetName(0)` 为 `click`、switch 的 action 为
`toggle`，dialog/label 不声明 Action；dialog 的 `DoAction` 返回 false，
button 的 `DoAction` 返回 true 并让投影队列出现 Ui id 102，随后
`take_activation_requests()` 将其取走并清空。`ui.focus` 另验证
`Ui::request_activate` 在下一帧可激活多个不同匹配控件且只消费一次；预览监听
`activation_fd` 并把取出的 id 交给该方法。

PropertyChange 测试继续用同一事件客户端：一次更新把根级按钮改名并改为
link 角色，要求恰好产生 accessible-name（string variant "Renamed"）与
accessible-role（uint32 variant 88）两个事件；随后把该节点移动到 dialog
下，要求产生根 ChildrenChanged remove（index 3）、dialog ChildrenChanged
add（index 1）与 accessible-parent（`(so)` variant 指向 dialog 路径）
三个事件。

状态编码测试断言 `GetState`（root 与节点）恰好返回两个 uint32 状态字，
测试辅助函数再把位掩码展开为状态 id 集合，用于检查 focusable/checked/
selected 等状态；Cache 项复用同一两字编码。

Value 测试在 dialog 下加入 slider 节点：`GetInterfaces` 声明 Value；读取
MinimumValue=0、MaximumValue=100、MinimumIncrement=1、CurrentValue=50、
Text="50%"；写入 CurrentValue=25 后 `take_value_requests()` 得到
{id=105, normalized=0.25}；随后把数值改为 75 并断言恰好一个
accessible-value（double 75）PropertyChange。`ui.accessibility` 另验证
slider 的 numeric 节点语义和 `Ui::request_value` 下一帧消费。

Description/HelpText 测试给 slider 节点设置 description/help_text，读取
Accessible `Description` / `HelpText` 属性；随后修改两字段，要求恰好产生
accessible-description 与 accessible-help-text 两个 string PropertyChange。

Text 测试给根级 label（`has_text`）验证 CharacterCount=5、CaretOffset=0、
GetText、GetStringAtOffset line 粒度、GetTextAtOffset line 边界、
GetCharacterAtOffset 与 GetNSelections=0；随后加入含 emoji 的 text_field，
验证 UTF-8 字符偏移下 CharacterCount=2、CaretOffset=2、GetText、emoji
code point、GetNSelections=1 与 GetSelection 的字符范围。文本字段还验证
SetCaretOffset、SetSelection、AddSelection（已有选区时拒绝；无选区时创建）、
RemoveSelection 的布尔结果与队列中的 UTF-8 caret/anchor；label 的
SetCaretOffset 返回 false。另在 `ui.accessibility` 中对文本框调用
`Ui::request_text_selection(3,1)`，下一帧节点 caret=3、anchor=1，验证 Ui
侧队列消费；调用 `ScrollSubstringTo(0,2,LEFT_EDGE)` 与
`ScrollSubstringToPoint(1,2,WINDOW,50,60)` 后队列分别得到 start/end
UTF-8 字节范围与 to_point 目标点；父节点坐标目标点会换算到窗口坐标，
screen 坐标与未知 scroll type 不排队；另在
`ui.accessibility` 中验证文本滚动请求使 text_box 的字符盒水平移动、使
text_area 的字符盒垂直移动。Text 几何测试给 label 设置 5 个合成
`text_rects`，验证
GetCharacterExtents(1) = x10/y0/w10/h20、GetRangeExtents(1,3) =
x10/y0/w20/h20、GetOffsetAtPoint(25,10) = 2；`ui.accessibility` 另检查
label "Static label"、text_box "Ada"、text_area "Line one" 与 label_block
"Detail" 的 `text_rects` 码点数、label "A😀" 的 2 个码点盒，并检查文本框
首个字符盒的尺寸与 LTR x 递增。Text 字符/范围/点几何测试同时验证
GetCharacterExtents、GetRangeExtents 与 GetOffsetAtPoint；GetBoundedRanges
另用 label 的 5 个合成盒验证 NONE 裁剪返回字符 1..3（"ell"）、BOTH 裁剪
只保留完全位于框内的字符 2（"l"），并断言 variant 为 dummy int 0；第 5 个
合成盒为空，验证 GetCharacterExtents(4) 与 GetRangeExtents(4,5) 返回空盒
而不是回退到整块近似。
`ui.accessibility` 另验证截断 label "Hello world" 的 11 个码点盒中只有
可见前缀非空；单行 label_block "First line\nSecond line" 只写第一行 10 个
码点盒，隐藏行保持空盒。预编辑几何测试给聚焦文本框输入 preedit "x"，
验证节点文本仍为 "AB"、text_rects 仍为 2 个且首个字符盒因 preedit 插入
而右移；对聚焦文本域同样验证 preedit 插入后首字符盒右移。preedit 自身
码点不写入节点几何。

另做 Text 几何手工端到端验证：在 KWin 虚拟会话中运行预览 `--atspi`，用
原始 Gio D-Bus 客户端找到文本为“奇门”的 entry；本次运行
`GetCharacterExtents(0)` 为 (632,365,13,18)、`GetCharacterExtents(1)` 为
(645,365,13,18)，`GetRangeExtents(0,2)` 为 (632,365,26,18)，取首字符中心
调用 `GetOffsetAtPoint` 返回 0；对照该 entry 的 Component 矩形
(594,352,478,44)，字符盒位于字段内且 LTR x 正确递增。该探针依赖预览与
KWin，不注册进 CTest。

另做 Text 手工端到端验证：在 KWin 虚拟会话中运行预览 `--atspi`，用原始
Gio D-Bus 客户端经 registry 遍历找到文本为“奇门”的 entry，依次调用
`SetCaretOffset(1)`、`AddSelection(0,1)`、`SetSelection(0,0,2)`、
`RemoveSelection(0)`；每次调用约 0.45s 后读取 `CaretOffset`、
`GetNSelections`、`GetSelection`，结果为光标 0→1、选区 (0,1)→(0,2)、
移除选区后 caret=2，确认 `text_selection_fd` →
`Ui::request_text_selection` → 下一帧语义快照的链路贯通。该探针依赖预览
与 KWin 会话，不注册进 CTest。

Cache 测试调用 `/org/a11y/atspi/cache` 的 `GetItems`，验证 version=2、初始
5 个节点全部返回，并解析其中 label 的路径、名称与角色；事件客户端还要求
首帧产生 Ready 与 5 个 AddAccessible，update 2 产生 AddAccessible（新节点
路径），update 3 产生 RemoveAccessible（被移除的 Save 路径），以验证快照
增量同步。另做 libatspi 手工端到端验证：
在 KWin 虚拟会话中运行预览 `--atspi`，用 GObject `Atspi` 客户端获取
desktop 并等待应用首帧，读到 1 个应用、38 个子节点，且不再出现
`GetItems` 未知对象或 `expected 2 values in states array` 警告；该验证
依赖系统 libatspi 与 KWin，不注册进 CTest。

另做 Value 手工端到端验证：在 KWin 虚拟会话中运行预览 `--atspi`，用独立
D-Bus 客户端经 registry 枚举应用并定位滑块节点，读取 Value 属性（本次运行
初始 CurrentValue 约 35、Text="35%"），写入 CurrentValue=75；约 0.8s 后
读回 CurrentValue=75.0、Text="75%"，确认 registry → Value.CurrentValue
写入 → value_fd → `Ui::request_value` → 下一帧 semantic snapshot 的链路。

另有手工端到端验证：在 KWin 虚拟会话中运行预览 `--atspi`，通过 registry
枚举应用并定位左侧开关的稳定对象路径，调用 `Action.DoAction(0)`；
`Accessible.GetState` 在调用前的状态包含 checked(4)，约 0.6s 后的状态
不再包含 checked，确认事件循环 watcher、`Ui::request_activate` 与 toggle
激活链路贯通。该验证依赖预览控件 id 与 KWin 会话，不注册进 CTest。

实测输出 `AT-SPI bridge test passed`，退出码 0。该测试需要
`dbus-run-session` 与 at-spi2-core 的 `org.a11y.Bus`、
`org.a11y.atspi.Registry` 服务，因此不注册进 CTest；普通 CTest 仍保持
32/47 项。另在 KWin 虚拟会话中运行
`libliui_ui_preview_demo --atspi --quit-after-ms 800`，退出码 0；该烟测只
覆盖预览接入与启动；libatspi 客户端枚举已做手工验证，真实 Orca 51.2
端到端见第 21 节。当前投影提供
Accessible/Application 查询、根 Socket 的 `Embedded`/`Unembed` 握手方法、
Application `Id` 写入、稳定对象路径、`Cache` 接口（GetItems 与
AddAccessible/RemoveAccessible/Ready）和
`ChildrenChanged`/`StateChanged`/`Focus` 事件，以及节点 Component 的
矩形、坐标、命中与图层查询、PropertyChange（name/role/parent/value/
description/help-text）、Value/Text/Action 接口。结构事件当前覆盖
子节点增删；仅改变子节点顺序不单独发送事件。id 0 节点使用内容派生路径，
其名称/角色变化表现为节点移除/新增而非 PropertyChange。

## 20. 公开 UI 主题/本地化 demo 烟测（2026-12-17）

`libliui_ui_public_demo` 只链接公开 `libliui_ui` 与 `libliui_core`，在窗口帧
回调中通过公开 `libliui_core_canvas` 绘制主题化面板和文本，并用公开
`libliui_ui::Theme`、`Locale`、`Catalog` 选择颜色、度量与本地化文案；
指针释放落在主题切换按钮内时切换 dark/light 并请求下一帧。KWin 虚拟会话：

```sh
dbus-run-session -- env XDG_RUNTIME_DIR="$tmp/run" \
  XDG_CONFIG_HOME="$tmp/config" XDG_CACHE_HOME="$tmp/cache" \
  XDG_STATE_HOME="$tmp/state" \
  kwin_wayland --virtual --socket "libliui-ui-demo-$$" \
  --width 1200 --height 900 --no-lockscreen --no-global-shortcuts \
  --no-kactivities \
  --exit-with-session /path/to/libliui_ui_public_demo
```

本次以 `--quit-after-ms 800` 运行退出码 0。该 demo 不使用内部
`libliui_ui_internal` 控件；它验证当前已公开的 UI Canvas/Button/主题/本地化子集与
core Canvas 的跨库配合。KWin 虚拟输出没有 screencopy，未生成截图；不注册进
CTest。

## 21. 真实 Orca 屏幕阅读器端到端（2026-12-17）

入口：

```sh
tests/integration/orca_screen_reader.sh build
```

脚本在 KWin 虚拟会话中先启动 `libliui_ui_preview_demo --atspi`，再启动真实
Orca（本次验证版本 51.2），等待其注册到 accessibility bus 后，通过
`org.gnome.Orca1.FlatReviewPresenter.SayAll` 读取当前窗口，并检查 Orca
日志中的 `Active window is [window: 'libliui_ui · 通用控件预览']` 与
`SPEECH OUTPUT` 文本。本次还验证了：

- 语义树顶层 `window` 节点有 `ATSPI_STATE_ACTIVE`，子控件 parent 指向窗口；
- application root 的 `GetParent` 返回
  `org.a11y.atspi.Registry` 的 desktop 根，而非空引用；
- Orca 的 `PresentTitle` 和 `SayAll` 输出窗口标题、`保存/取消/...` 按钮、
  `输入名称` 输入框值与 `天地玄黄，宇宙洪荒。` 正文；
- 本 headless 会话没有可用的 speech-dispatcher 音频输出，验证的是
  Orca 实际生成的 `SPEECH OUTPUT`/语音请求文本；Orca 进程本身、AT-SPI 读取与
  焦点/窗口选择链路都是真实运行的。

脚本不注册进 CTest（需要 `orca`、`kwin_wayland`、`gdbus` 和
`dbus-run-session`）；`ui.accessibility` 和
`libliui_ui_atspi_bridge_test`（由 `tests/integration/atspi_bridge.sh` 运行）
分别覆盖窗口节点与根父引用回归。

## 22. 可选 PNG 图片模块（2026-12-17）

```sh
cmake --preset image
cmake --build --preset image
ctest --preset image              # 36/36

cmake --preset image-static
cmake --build --preset image-static
ctest --preset image-static       # 53/53
```

- `image.c`/`image.cpp`：用 `tests/image/png-2x2.png`（RGBA8、含半透明和全透明
  像素）验证 PNG 解码、预乘 RGBA8 输出、编码、解码回环、创建、尺寸限制、
  非 PNG 格式、非法长度、空指针与 buffer 释放；
- `image.static_c`/`image.static_cpp`：同一测试分别链接 `libliui_image_static`；
- `image.abi_symbols`：精确比较 `libliui_image` 的 C 导出符号；
  `image.abi_headers`：用 libclang 快照 `include/libliui/image/*.h`；
- 依赖系统 libpng（动态链接）；`LIBLIUI_BUILD_IMAGE` 默认关闭，普通 dev/static
  测试计数不受影响。

## 23. 可选 HTTP 网络模块（2026-12-17）

```sh
cmake --preset net
cmake --build --preset net
ctest --preset net                # 35/35

cmake --preset net-static
cmake --build --preset net-static
ctest --preset net-static         # 51/51
```

- `net.http`/`net.static_http`：测试进程内创建 loopback TCP server，验证
  C++ `perform`/`get`/`post`、C ABI `libliui_net_http_perform` 的 GET、
  状态码 200、响应 headers/body、响应销毁与空 URL 错误；
- `net.abi_symbols`：精确比较 `libliui_net` 的 C 导出符号；
  `net.abi_headers`：用 libclang 快照 `include/libliui/net/*.h`；
- 依赖系统 libcurl（动态链接），每个请求使用独立 easy handle，全局初始化和
  `CURLOPT_NOSIGNAL` 按 libcurl 线程安全要求处理；`LIBLIUI_BUILD_NET` 默认
  关闭，普通 dev/static 测试计数不受影响。

## 24. KWin 虚拟 compositor 触控端到端（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
tests/integration/touch_wayland.sh build
```

- `tests/integration/touch_wayland.sh` 启动 `dbus-run-session` +
  `kwin_wayland --virtual`，由 `libliui_touch_e2e_test` 创建公开 core 窗口并
  全屏，由 `libliui_fake_input_injector` 通过 `org_kde_kwin_fake_input`
  发送 touch down/motion/up；窗口收到 down/up 后退出 0；
- 注入器与测试窗口只在 `BUILD_TESTING` 下构建，不加入 CTest 计数；
  KWin 6.8+ 对非沙箱客户端允许该接口（上游提交
  `f9bf0ee6b1e65cf9bad5a3d38ea417d264a33b55`）；
- 协议文件 [`protocols/fake-input.xml`](../protocols/fake-input.xml) 为
  test-only 的 LGPL-2.1-or-later 协议来源，许可登记见
  [`NOTICE.md`](../NOTICE.md) 与
  [`licenses/LGPL-2.1-or-later.txt`](../licenses/LGPL-2.1-or-later.txt)；
- 该测试验证的是 KWin compositor 的触控路由，不等于物理触控设备的手动
  验证；物理触控手动验证现列为无限期延后 TODO。

## 25. KWin 虚拟 compositor pointer lock/confine 端到端（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
tests/integration/pointer_wayland.sh build
```

- `tests/integration/pointer_wayland.sh` 在同一个 KWin 虚拟会话中依次运行
  `--mode lock` 与 `--mode confine` 的 `libliui_pointer_e2e_test`；
  `libliui_fake_input_injector` 通过 `org_kde_kwin_fake_input` 建立 fake
  pointer capability；
- lock：注入绝对定位到窗口内，测试窗口在 pointer enter 时调用公开
  `set_pointer_constraint(LOCKED)`，随后注入相对运动；要求收到 `locked`
  回调与 `relative_motion` 事件；
- confine：在 pointer enter 时调用 `set_pointer_constraint(CONFINED)`，
  先注入越界绝对点、再注入窗口内点；要求收到 `confined` 回调、后续 pointer
  motion，且所有 confined 后坐标仍在窗口范围内；
- KWin 的 confine 实现（`PointerInputRedirection::applyPointerConfinement`）
  对同时越出两个轴的绝对运动可能直接保持原位，因此测试先注入边界外动作再
  注入内点，验证没有越界事件而非假设必然产生边缘 clamp 事件；
- 注入器与测试窗口仅 `BUILD_TESTING` 构建，不加入 CTest 计数；协议许可见
  [`protocols/fake-input.xml`](../protocols/fake-input.xml) 与
  [`NOTICE.md`](../NOTICE.md)。

## 26. KWin 虚拟 compositor 跨窗口拖拽端到端（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
tests/integration/drag_wayland.sh build
```

- `libliui_drag_e2e_test` 创建一个全屏窗口 B，再创建 800×800 窗口 A；
  `libliui_fake_input_injector drag 500 400 950 750` 在窗口 A 内注入
  pointer press，再拖到 A 外（覆盖 B 的全屏区域）并 release；
- 预期事件序列：A 收到 enter/press、越界 motion（内容坐标 x=850、y=750，
  超出 A 的 800 宽）、release、leave；拖拽期间 B 不接收 pointer 事件，
  release 之后 B 才收到 enter；
- 该测试验证 Wayland 隐式 grab 下跨窗口拖拽的 compositor 路由，不改变
  libliui 的指针捕获 API；注入器/测试窗口仅 `BUILD_TESTING` 构建，不加入
  CTest 计数。

## 27. KWin 虚拟 compositor HDR 图像描述端到端（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
tests/integration/color_wayland.sh build
```

- `color_wayland.sh` 在 KWin 6.8.4 虚拟会话中依次运行
  `libliui_color_e2e_test --mode scrgb`、`--mode bt2100`、
  `--mode display-p3` 与 `--mode custom`；
- 公开窗口通过 `set_color_mode` 请求 Windows-scRGB 线性、Windows-BT.2100
  PQ、Display P3，或通过 `set_color_description` 请求 named primaries/
  transfer + luminances 的自定义参数化描述，等待 `ColorEvent::applied`；
  实测日志为 `color mode=1/2/3/4 type=0 cause=0`；
- KWin 的 `wp_color_manager_v1` v3 广告 `windows_scrgb` 与
  `windows_bt2100`；测试只验证 compositor 接受并 ready 图像描述，不验证
  物理 HDR 显示器输出或 tone mapping；
- 测试目标仅 `BUILD_TESTING` 构建，不加入 CTest 计数；协议来源与范围见
  [`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)。

输出颜色查询：

```sh
tests/integration/color_output_wayland.sh build
```

- `libliui_color_output_e2e_test` 调用公开 `Application::output_count`/
  `output_name`/`query_output_color`；KWin 虚拟输出 `Virtual-0` 返回
  `output color ready=1 cause=0 fields=0x1f7 primaries=1 transfer=2`；
- `fields=0x1f7` 表示 named/xy primaries、named transfer、luminances 与
  target primaries/luminance/max CLL/max FALL 字段已解析；测试不加入 CTest。

preferred feedback：

```sh
tests/integration/color_preferred_wayland.sh build
```

- `libliui_preferred_color_e2e_test` 创建窗口并调用
  `Window::query_preferred_color`；KWin 返回
  `preferred color ready=1 cause=0 fields=0x1f7 primaries=1 transfer=2`；
- 每个窗口只允许一个 pending 查询；window 销毁取消未完成查询；测试不加入
  CTest。

ICC API：

```sh
tests/integration/color_icc_wayland.sh build
```

- `libliui_color_icc_e2e_test` 创建窗口并调用 `Window::set_color_icc`；
  KWin 6.8.4 未广告 `icc_v2_v4`，测试打印
  `SKIP: compositor does not advertise icc_v2_v4 (ICC success path unverified)`；
- 空 profile 被拒绝；成功创建/failed 回调在当前环境未验证；测试不加入
  CTest。

真实显示器会话验证（2026-12-17）：

```sh
export XDG_RUNTIME_DIR=/run/user/1000
export WAYLAND_DISPLAY=wayland-1
export DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus
kscreen-doctor output.DP-3.wcg.enable output.DP-3.hdr.enable
for mode in scrgb bt2100 display-p3 custom; do
  build/tests/integration/libliui_color_e2e_test --mode "$mode" --require-wayland
done
build/tests/integration/libliui_color_output_e2e_test --require-wayland
build/tests/integration/libliui_preferred_color_e2e_test --require-wayland
kscreen-doctor output.DP-3.hdr.disable output.DP-3.wcg.disable
```

- 显示器：AOC DP-3，EDID 报 10bpc、BT.2020 与 HDR Static Metadata；
- 真实 Plasma/KWin 6.8.4 会话中启用 HDR/WCG 后，四种描述均输出
  `color mode=1..4 type=0 cause=0` 并返回 applied；
- 输出查询与 preferred 查询均返回 `fields=0x1f7 primaries=6 transfer=2`；
- 测试后已执行 disable 恢复 SDR/WCG 关闭；
- ICC 测试在真实会话仍输出 `SKIP: compositor does not advertise icc_v2_v4`；
- 本验证依赖真实硬件/会话，不注册进 CTest。

ICC 成功路径在 Weston 15.0.1 验证（2026-12-17）：

- 本机把发行版 Weston 15.0.1 临时解包到 `/tmp`（不安装、不修改系统），
  以 `[core] color-management=true` 启用 lcms color manager，通过 GL
  renderer 与 Wayland backend 嵌套在真实 KWin 会话中；
- `wayland-info` 观察到 `wp_color_manager_v1` v1、`wl_seat`、
  `wp_viewporter`、`xdg_wm_base`；Weston 未广告 `wp_fractional_scale_manager_v1`，
  core 回退到 1x 比例；
- 生成有效 588 字节 sRGB ICC profile（例如 Python Pillow 的
  `ImageCms.createProfile("sRGB")`），执行：

```sh
build/tests/integration/libliui_color_icc_e2e_test --require-wayland \
  --icc /tmp/libliui-srgb.icc
```

- 结果：`color mode=5 type=0 cause=0`、`ICC e2e: applied`；
- 为通过严格 compositor，交换链使用 `VK_COLOR_SPACE_PASS_THROUGH_EXT`
  （由 Wayland 色彩管理独占），并补 `ready` v1 事件处理；测试不注册进
  CTest，需显式提供真实 compositor 与有效 ICC profile。

## 28. 可选 SVG 图标模块（2026-12-17）

```sh
cmake --preset icons
cmake --build --preset icons
ctest --preset icons              # 35/35

cmake --preset icons-static
cmake --build --preset icons-static
ctest --preset icons-static       # 51/51
```

- `icons.svg`/`icons.static_svg`：栅格化内联红方块 SVG 到 8×4，验证按比例
  居中、输出预乘 RGBA8、letterbox 透明、C ABI 直接调用、零宽度与畸形 SVG
  错误、buffer 释放；
- `icons.abi_symbols`：精确比较 `libliui_icons` 的 C 导出符号；
  `icons.abi_headers`：用 libclang 快照 `include/libliui/icons/*.h`；
- 复用已 vendored 的 nanosvg（zlib 风格许可）；`LIBLIUI_BUILD_ICONS` 默认
  关闭，普通 dev/static 测试计数不受影响。

## 29. 可选媒体基础模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media              # 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static       # 121/121
```

- `media.core`/`media.static_core`：创建 session，验证空状态 play/pause/
  finish 拒绝、set_track 拷贝元数据、duration/position、play/pause/resume、
  seek clamp、ENDED 状态、ENDED 上 seek 进入 PAUSED、ENDED 上 play 从头、
  stop、clear 与 C ABI 创建/销毁；
- `media.abi_symbols`：精确比较 `libliui_media_core` 的 C 导出符号；
  `media.abi_headers`：用 libclang 快照 `include/libliui/media/*.h`；
- `media_core` 自身无解码器/音频输出/队列或外部依赖；`LIBLIUI_BUILD_MEDIA` 默认关闭，
  普通 dev/static 测试计数不受影响。

## 30. 可选音频解码模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.audio_decode'   # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(audio_decode|static_audio_decode)'
```

- `media.audio_decode`/`media.static_audio_decode`：写入 8 kHz/单声道/4 帧
  PCM16 WAV，解码为归一化 float32，验证 channels/sample_rate/frames/
  sample_count、C ABI buffer 与释放、空路径/缺失文件错误；
- `media.audio_decode.abi_symbols`/`media.audio_decode.abi_headers`：
  比较 `libliui_media_audio_decode` 导出符号与 `include/libliui/media/*.h`
  头快照；
- 依赖系统 libsndfile（动态链接，LGPL-2.1-or-later）；模块限制为文件解码、
  最多 64Mi 样本，不提供流式/重采样/音频输出；`media`/`media-static` 预设
  目前同时开启 media_core、audio_decode、player、local 与 audio_output。

## 31. 可选播放器模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.player'         # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(player|static_player)'
```

- `media.player`/`media.static_player`：创建 player 并拷贝两首 track 队列，
  验证 queue_count/current_index、play_index/next/previous、repeat
  off/all/one、finish 推进或重播当前项、clear 与空队列错误、非法索引/模式；
  C ABI 直接调用 create/set_queue/play_index/get_state/get_duration/destroy；
- `media.player.abi_symbols`/`media.player.abi_headers`：比较
  `libliui_media_player` 导出符号与 `include/libliui/media/*.h` 头快照；
- 只依赖 media_core，不包含真实音频输出、自动计时或解码器；预设
  `media`/`media-static` 同时开启 player。

## 32. 可选本地媒体扫描模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.local'          # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(local|static_local)'
```

- `media.local`/`media.static_local`：在临时目录写入 8 kHz/单声道/1s WAV、
  嵌套 WAV 与 txt；验证递归/非递归扫描、扩展名过滤、TagLib 时长/title
  fallback/artist、percent-encoded `file://` URI、缺失目录错误与 C ABI
  回调计数；
- `media.local.abi_symbols`/`media.local.abi_headers`：比较
  `libliui_media_local` 导出符号与 `include/libliui/media/*.h` 头快照；
- 依赖系统 TagLib（动态链接，LGPL-2.1-only 与 MPL-1.1）；只做扫描与元数据，
  不提供解码/播放；预设 `media`/`media-static` 同时开启 local。

## 33. 可选 PipeWire 音频输出模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.audio_output'   # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(audio_output|static_audio_output)'
```

- `media.audio_output`/`media.static_audio_output`：创建 48kHz/双声道输出，
  fill 回调补零并计数，启动后等待 state=STREAMING 与回调调用，再 stop 验证
  STOPPED；无 PipeWire 会话或 sink 时打印 SKIP；
- 当前环境手动以 `XDG_RUNTIME_DIR=/run/user/$(id -u)` 运行共享/静态测试，
  输出 `audio output: streaming and stopped`；
- `media.audio_output.abi_symbols`/`media.audio_output.abi_headers`：比较
  `libliui_media_audio_output` 导出符号与 `include/libliui/media/*.h` 头快照；
- 依赖系统 PipeWire（动态链接，MIT）；只做拉取回调式输出，不做重采样/混音/
  队列；预设 `media`/`media-static` 同时开启 audio_output。

## 34. 可选媒体 UI 模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media_ui\.'            # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media_ui\.(now_playing|static_now_playing)'
```

- `media_ui.now_playing`/`media_ui.static_now_playing`：创建 Wayland 窗口，
  在 frame 中通过公开 UI Canvas 测量/绘制 NowPlaying 卡片；无 Wayland 会话时
  SKIP；手动 KWin 运行输出 `media ui now playing: drawn`；
- `media_ui.abi_symbols`/`media_ui.abi_headers`：比较
  `libliui_media_ui` 导出符号与 `include/libliui/media/*.h` 头快照；
- 依赖 `libliui_ui`；只提供 NowPlaying 卡片，不含播放控制按钮/队列/交互；
  预设 `media`/`media-static` 同时开启 media_ui。

## 35. 可选本地 provider 模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.providers'      # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(providers|static_providers)'
```

- `media.providers`/`media.static_providers`：写入同目录/嵌套 WAV 后，验证空
  query 匹配全部、`test` 大小写不敏感匹配 title/path、`NESTED` 匹配嵌套
  title、缺失目录拒绝、C ABI 过滤计数；
- `media.providers.abi_symbols`/`media.providers.abi_headers`：比较
  `libliui_media_providers` 导出符号与 `include/libliui/media/*.h` 头快照；
- 依赖 media_core + media_local；只做本地搜索，不含网络/账号/远端 provider；
  预设 `media`/`media-static` 同时开启 providers。

## 36. 可选远端 provider 模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.net'            # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(net|static_net)'
```

- `media.net`/`media.static_net`：本地 HTTP 服务器返回带转义/Unicode/未知字段
  的 `tracks` JSON，验证 query 的 percent-encoding、已有 query 的 `&` 追加、
  headers、C++ 回调与 C ABI 回调、malformed JSON 与非 2xx 返回错误；
- `media.net.abi_symbols`/`media.net.abi_headers`：比较
  `libliui_media_net` 导出符号与 `include/libliui/media/*.h` 头快照；
- 依赖 media_core + net（libcurl）；只做远端 JSON provider 搜索，不含账号
  存储/重试/分页；预设 `media`/`media-static` 同时开启 net 模块。

## 37. 可选账号注册表模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.accounts'    # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(accounts|static_accounts)'
```

- `media.accounts`/`media.static_accounts`：创建内存账号表，验证 set/replace/
  remove/count/get/find、id 唯一且原位替换、空 id 拒绝、缺失账号错误，以及
  C ABI 创建/设置/查找/计数/删除/销毁；
- `media.accounts.abi_symbols`/`media.accounts.abi_headers`：比较
  `libliui_media_accounts` 导出符号与 `include/libliui/media/*.h` 头快照；
- 依赖 media_core；只做内存注册表，不做持久化/OS keyring/OAuth/日志；
  token 在替换/删除/销毁时尽力擦除；预设 `media`/`media-static` 同时开启
  accounts。

## 38. 可选传统历法/黄历模块（2026-12-17）

```sh
CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar
cmake --build --preset calendar
ctest --preset calendar --output-on-failure   # 36/36

CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar-static
cmake --build --preset calendar-static
ctest --preset calendar-static --output-on-failure   # 53/53
```

- `ui_calendar.core`/`ui_calendar.static_core`：1986-05-29 公历↔农历、
  2024-02 月网格的周日起始/周一起始与立春/春节/元宵标签；1986-05-29
  12:00 四柱“丙寅 癸巳 癸酉 戊午”+ 刻柱“戊午”；2024-02-10 00:00
  四柱“甲辰 丙寅 甲辰 甲子”+ 刻柱“庚午”；年上取月/日上取时/时上取刻
  候选表；农历 2024 正月与 2023 闰二月的独立月网格（周日/周一起始、
  主/副标签、跨月标志、非法闰月拒绝）；2024-02-10 黄历字段（农历/星期/
  干支/生肖/节气/建除/黄黑道/
  九星/胎神/六曜/二十八宿/月相/小六壬/冲煞/彭祖/宜忌/吉神凶神）；
  `almanac_json`/C ABI 输出 datetime、字段、推荐列表与截断标志；
  `almanac_text`/C ABI 输出“公历/农历/四柱/宜忌/彭祖百忌”中文文本；
  `search_almanac`/C ABI 在 2024-02-01..15 搜索“春节”与倒序/空 query 拒绝；
  `compute_extra` provider 调用与无 provider 的 UNSUPPORTED；
- `ui_calendar.wayland`/`ui_calendar.static_wayland`：Wayland 窗口中组合
  月网格、五柱条、日期时间选择器与黄历卡片并绘制；无 Wayland 时 SKIP；
  KWin 虚拟会话手动运行输出 `calendar ui: drawn`；
- `ui_calendar.abi_symbols`/`ui_calendar.abi_headers`：比较
  `libliui_ui_calendar` 导出符号与 `include/libliui/ui/*.h` 头快照；
- 依赖独立 tyme4cpp CMake 包；`calendar`/`calendar-static` 预设需要设置
  `CMAKE_PREFIX_PATH`；共享模块要求 tyme 静态库带 PIC；许可记录见
  `licenses/tyme4cpp-*`。控件与黄历卡片只做展示，不迁入奇门应用盘面。

示例程序：

```sh
./build-calendar/libliui_ui_calendar_demo --quit-after-ms 1500
```

在 KWin 虚拟会话中运行退出码 0；包含月网格点击、上月/下月、四/五柱切换、
日期时间选择器与黄历卡片组合。
控件画廊示例 `build/libliui_ui_gallery` 可手工在 Wayland 会话中启动
（`--quit-after-ms N` 自动退出），组合渲染公开控件子集；不注册进 CTest。

## 39. 可选账号 keyring 持久化模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.(accounts_keyring|static_accounts_keyring)'  # 默认 SKIP（无 LIBLIUI_TEST_KEYRING=1）

cmake --preset media-static
cmake --build --preset media-static
LIBLIUI_TEST_KEYRING=1 ctest --preset media-static -R '^media\.static_accounts_keyring$'
```

- 构建开关 `LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING`，要求 accounts 与 media；
  目标 `libliui_media_accounts_keyring`，静态构建时提供
  `libliui_media_accounts_keyring_static`；依赖 libsecret-1、GLib/GIO；
- `media.accounts_keyring`/`media.static_accounts_keyring`：默认无
  `LIBLIUI_TEST_KEYRING=1` 时跳过，避免清理真实用户的默认 keyring；设置后
  保存两个账号、加载到新表并校验字段，最后用空表清理自身条目；
- `media.accounts_keyring.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：使用 `org.libliui.MediaAccount` schema 与 libsecret 默认集合；
  save 先清理本 schema 条目再逐条写入，load 按 id 合并；token 作为 secret
  存储；不做 OAuth、令牌刷新或输出；
- 依赖 `libliui_media_core`、`libliui_media_accounts` 与 libsecret-1；
  `media`/`media-static` 预设同时开启 keyring 模块。

## 40. 可选 OAuth 2.0 PKCE 辅助模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.oauth'       # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(oauth|static_oauth)'
```

- `media.oauth`/`media.static_oauth`：RFC 7636 S256 测试向量
  `dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk` →
  `E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM`；随机 PKCE 的 verifier/
  challenge 一致性；authorization URL 的百分号编码与 response_type/
  code_challenge_method；本地 HTTP token endpoint 的授权码交换与 refresh
  请求体；非法 endpoint 拒绝；loopback 监听器的 redirect URI、成功回调
  （code/state 百分号解码）、error 回调与 state 生成；
  完整流程编排用注入的 open_browser 回调模拟浏览器回跳，校验换码请求与
  state 不匹配拒绝；
  通过临时 PATH 注入伪 `xdg-open` 校验浏览器 URL 传递，state_equal 等值/
  不等值；
  完整流程编排用注入的 open_browser 回调模拟浏览器回跳，校验换码请求与
  state 不匹配拒绝；token JSON 往返、非法 JSON 拒绝、expires_at 保留与
  refresh_due 到期/未到期判断；本地 HTTP endpoint 返回 RFC 8414 metadata，
  验证 well-known 请求与 issuer/端点解析；
- `media.oauth.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：S256 PKCE、authorization URL、授权码交换、refresh token、127.0.0.1:0
  loopback 回调监听与 state 生成、xdg-open 启动与 state 常量时间比较；
  完整授权码流程编排；不做令牌存储或 OAuth discovery；
- 依赖 `libliui_media_core` 与 `libliui_net`；`media`/`media-static` 预设
  同时开启 oauth 模块。

## 41. 可选 OAuth 账号绑定模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.oauth_accounts'   # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(oauth_accounts|static_oauth_accounts)'
```

- `media.oauth_accounts`/`media.static_oauth_accounts`：创建账号表，将
  OAuthToken 绑定到账号，校验账号 token 为 JSON，再按 id 读回 access/
  refresh/token_type/expires_in；缺失账号与空 identity 拒绝；未到期时不
  发网络请求；到期后经本地 HTTP endpoint 刷新、保留 provider/label 并写回
  账号；缺少 refresh_token 的到期 token 返回 INVALID_STATE；
- `media.oauth_accounts.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：token JSON 写入账号 token；与 keyring 模块组合可持久化；不做
  OAuth discovery；`refresh_if_due` 负责到期刷新与账号回写；
- 依赖 `libliui_media_core`、`libliui_media_oauth`、
  `libliui_media_accounts`；`media`/`media-static` 预设同时开启。

## 42. 可选 LRC 歌词模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.lyrics'       # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(lyrics|static_lyrics)'
```

- `media.lyrics`/`media.static_lyrics`：带 UTF-8 BOM/CRLF 的 LRC，校验
  ti/ar/al/offset 元数据，`[00:01.00]`、一行 `[00:02.50][00:04.00]` 多标签
  展开、offset=500 提前、排序与 C ABI line_at；越界秒数行被跳过；
- `media.lyrics.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：时间标签/元数据/多标签/offset；不做增强型逐字时间戳、翻译或下载；
- 依赖 `libliui_media_core`；`media`/`media-static` 预设同时开启。

## 46. 可选媒体元数据模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.metadata'       # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(metadata|static_metadata)'
```

- `media.metadata`/`media.static_metadata`：用 TagLib 写入 ID3v2 标题/
  艺术家/专辑/流派/年份/音轨号并读回；8000Hz 单声道 WAV 的时长/码率/
  采样率/声道属性；缺失文件拒绝；
- `media.metadata.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：TagLib 标签与音频属性读取；不做封面提取/标签写入；
- 依赖 `libliui_media_core` 与 TagLib；`media`/`media-static` 预设同时开启。

## 44. 可选内嵌封面模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.cover'       # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(cover|static_cover)'
```

- `media.cover`/`media.static_cover`：用 TagLib 写入带 ID3v2 APIC 的 MP3，
  校验提取的 8 字节 PNG 头、image/png、描述与 Front Cover 类型；无标签/
  非音频文件与删除后的文件拒绝；
- `media.cover.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：TagLib 通用 PICTURE 属性、首张封面；不做目录封面查找/解码；
- 依赖 `libliui_media_core` 与 TagLib；`media`/`media-static` 预设同时开启。

## 45. 可选内存媒体库模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.library'       # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(library|static_library)'
```

- `media.library`/`media.static_library`：insert/replace/count/get/find/remove
  by uri；标题 "Morning Beat" 的大小写不敏感搜索；专辑 "album two" 搜索；
  空 uri 拒绝与缺失条目 INVALID_STATE；C ABI create/destroy；
- 另验证 C++/C ABI 的 library→tracks 转换；
- `media.library.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：内存媒体目录与搜索；不做持久化/文件系统扫描；
- 依赖 `libliui_media_core`；`media`/`media-static` 预设同时开启。

## 43. 可选 M3U/M3U8 播放列表模块（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.playlist'       # 包含于 88/88

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static -R '^media\.(playlist|static_playlist)'
```

- `media.playlist`/`media.static_playlist`：带 BOM/CRLF 的 `#EXTM3U`，
  `#EXTINF:180,Artist - Song`、`#EXTINF:-1,Stream`、注释与普通路径；
  校验 duration_ms、path、title；格式化后重新解析往返；小数秒 12.5；
  C ABI parse/format；
- 另验证 C++/C ABI 的 playlist→tracks 转换（时长/标题/未知时长）；
- 另验证 C++26/C ABI 的 `save_file`/`load_file` 往返；
- `media.playlist.abi_symbols`/`.abi_headers`：比较导出符号与
  `include/libliui/media/*.h` 头快照（共享快照包含新头）；
- 语义：M3U/M3U8 EXTINF 时长/标题与路径；不做相对路径解析/HLS 分段；
- 依赖 `libliui_media_core`；`media`/`media-static` 预设同时开启。

## 47. ASan/UBSan 与坏输入回归（2026-12-17）

```sh
cmake --preset asan
cmake --build --preset asan
ctest --preset asan              # 32/32

cmake --preset media-asan
cmake --build --preset media-asan
ctest --preset media-asan        # 88/88
```

- ASan/UBSan 发现并修复公开 C ABI 的枚举越界读取：
  `libliui_core_result_message`、theme 颜色/度量/kind、canvas 文本角色/
  颜色 token 改用 32 位无符号 ABI 值接收并在进入 C++ 枚举前校验；未知值
  返回安全错误（`unknown result`/INVALID_ARGUMENT），C++ 封装仍保留类型化枚举；
- `ui.theme_c` 的 LSan 泄漏是测试复用输出指针覆盖仍存活 high_contrast
  句柄，改为独立输出变量；库 API 仍保证失败时将输出置空；
- `media.bad_input` 对固定语料 + 512 个固定种子随机输入测试 M3U、LRC、
  OAuth token JSON 解析/格式化，全部在 ASan/UBSan 下运行；
- `media.audio_output` 的 LSan 报告来自 libpipewire 进程级配置分配，单测
  通过 `ASAN_OPTIONS=detect_leaks=0` 关闭泄漏检测，其余测试保持 LeakSanitizer；
- CI 在 GitHub 默认预设矩阵后追加 `asan`/`media-asan` 步骤；
  `calendar`/`calendar-static` 需要外部 tyme，默认不纳入。

## 48. 运行时压力与性能基线（2026-12-17）

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media -R '^media\.stress'   # 包含于 88/88

bash scripts/bench.sh 200                  # Release bench 预设
```

- `media.stress`：1000 次 headless Application 创建销毁、1000 次 Player
  创建/装载 16 条队列/播放暂停停止/销毁、1000 次 Library 创建/写入/搜索/
  删除/销毁，在 `media` 与 `media-asan`（ASan/UBSan）下运行；
- `libliui_media_bench`：纯 CPU 的 M3U/LRC/JSON/布局/Player/Library/
  headless Application 计时；`bench` 是 Release 预设，脚本默认绑核 CPU0；
- 结果与硬件环境见 [`PERFORMANCE.md`](PERFORMANCE.md)；不作为跨机器硬阈值。


## 49. 核心富文本排版与只读文档（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev -R '^(core\.cpp_application|ui\.canvas_cpp)$'
```

- `core.cpp_application` 内新增内部 `Painter` 测试：measure、自动折行、显式
  `\n`、bold 宽度、link tag 命中、未知 style flag/零宽度/失效画布拒绝；
- `ui.canvas_cpp` 内新增主题化文档测试：block 间距/缩进、主题 role/color、
  run 上的 link 查询、未带 link 的 run 不命中、非法 role 拒绝；
- 覆盖 `libliui_core_canvas_measure_text_runs`/`draw_text_runs`/
  `hit_test_text_runs` 与 `libliui_ui_document_measure`/`draw`/`link_at`
  的 C ABI；ABI 符号与头快照同步更新；
- 当前仍是 draw-only 文档：光标、选择、焦点、链接点击事件和 AT-SPI 语义
  由应用层或后续阶段负责。

## 50. 公开 Splitter（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev -R '^ui\.canvas_cpp$'
```

- `ui.canvas_cpp` 内测试水平/垂直分栏几何、ratio 计算、handle 命中与
  面板 miss、非法 ratio 拒绝；`splitter.h` 头快照/符号已加入 ABI 基线；
- `draw` 只绘制主题化 handle；应用负责拖动、焦点/键盘和 ratio 持久化，
  当前没有公开事件或无障碍语义。


## 51. 公开富文本文档表格（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev -R '^ui\.canvas_cpp$'
```

- `ui.canvas_cpp` 内覆盖 row-major Document cells、显式列宽、按内容测量行高、
  selected 标志、整格 link 与 run link 命中、越界 miss；
- 覆盖 `libliui_ui_document_table_measure`/`draw`/`link_at` 与 C++26
  `DocumentTableDesc` 头文件编译；ABI 符号/头快照同步；
- 当前不支持跨行/跨列、排序、编辑、滚动或选择事件；表格与文档仍为
  draw-only。

## 52. 公开文本位置与交互辅助（2026-12-17）

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev -R '^(core\.cpp_application|ui\.canvas_cpp)$'
```

- 核心文本 run 段落位置命中/末尾钳制、选择矩形回调、空选择、越界拒绝；
- 文档 block/byte 位置、选择绘制（25% accent 底）、表格 cell row/column
  命中、Splitter 拖动 ratio；
- 不触发输入事件或焦点管理器；应用负责 pointer/keyboard 状态与选择生命周期。


## 53. 奇门原生只读切片（2026-12-17）

```sh
cmake --preset dev -B build-qimen \
  -DLIBLIUI_BUILD_QIMEN_EXAMPLE=ON \
  -DCMAKE_PREFIX_PATH="/path/to/qimen;/path/to/tyme"
cmake --build build-qimen --target libliui_qimen_native_slice
build-qimen/libliui_qimen_native_slice --quit-after-ms 1500
```

- 使用真实 `qimen::create_chart_data` 的 2026-09-23 00:06 时盘；
- 3x3 九宫、Document 详情、DocumentTable 四柱、Splitter 主分栏；
- 时间 -1 时/+1 时/-1 日/+1 日、盘型循环、局数自动/阳遁/阴遁循环与重排；
- 九宫格 pointer 命中、选中宫位高亮与右侧宫位详情联动；
- 历史 JSON 保存/读取、设置 JSON 暗色/分栏比例、损坏 JSON 安全回退；
- List 固定行高命中辅助：首行/次行命中与越界 miss；
- 历史收藏 round-trip（favorite 字段）、历史面板右键收藏与 List 命中；
- 历史备注编辑：公开 TextField + App 层 text_input/KeyEvent（Enter 保存、Esc 取消）；
- 历史列表分页/滚动：history_first 偏移、滚轮/PageUp/PageDown 翻页与键盘选中可见性；
- 历史导出/导入：qimen-history.json round-trip、按 createdAt+title 去重合并；
- 历史删除：选中条目删除后写回 history.json，选中项/分页钳制；
- 历史排序：收藏优先/最近优先切换、分页偏移和选中项可见性；
- App 动画/backdrop：选中宫 300ms 闪光、Application::post 帧泵、窗口暗角绘制；
- App 光标状态：时间选择器/工具按钮/宫位/历史面板/Splitter/备注编辑对应 cursor；窗口标题随盘面更新；
- 复制盘面摘要：C 调用 Window::copy_text，状态显示成功/失败；
- 帮助面板：F1 显示/隐藏、Esc 关闭帮助；编译和 KWin 渲染；
- 公开无障碍接口：create/update、非法角色/未知 flags 拒绝、C++ RAII 析构；
- Select 默认外观：阴影+上下渐变+内描边；时间/盘型选择器实际窗口截图；
- 按钮默认外观：阴影+上下渐变+内描边；状态提示 y=82 独立行不与按钮重叠；实际窗口截图；
- 下拉 hover 高亮：绝对选项索引减去 first 后映射可见行；滚动/长列表不越界；
- 交互动画：时间/盘型下拉 hover pill 140ms 插值、工具栏/宫位 hover 状态；App 帧泵驱动；
- Notepad 经典菜单版：菜单栏/模态路径框/状态栏/撤销重做/查找/F3/自动换行/字体大小/超采样；内部 `Ui::text_area(wrap)` 与 `Ui::focus_id`；
- Notepad Demo：构建 `libliui_notepad_demo`；`--quit-after-ms` 冒烟启动/退出；标题阴影/超采样、编辑区、路径栏、主题、IME/剪贴板/AT-SPI 接线；
- 文本超采样：`set_text_oversample` 默认 1、1..4 连续；超采样字形按高分辨率栅格+缩回绘制；3×/4× 用 shader 盒式降采样（3×3 / 2×2 双线性组），1×/2× 单次采样；阴影 atlas 同步高分辨率；Wayland canvas 测试与 Notepad `--text-oversample 4` 截图确认；
- 图片/纹理阴影统一：创建纹理保留 alpha；`draw_texture_shadow` 按 blur 生成/缓存 R8 预模糊 shadow texture，shader 一次采样；color glyph 保留 17×17 mask fallback；Wayland canvas 测试通过；
- 文字阴影质量：单色 glyph 走预模糊 shadow atlas（按 glyph+size+blur 缓存，一次采样），实际截图确认无矩阵点阵；纹理阴影保留 17×17 mask 采样；
- 阴影质量：mask_shadow 使用 17×17 高斯核（step=blur/8）+ 去除阴影 dither，避免 5×5 稀疏采样矩阵点阵；默认截图确认平滑；
- 文字/纹理阴影：mask_shadow rect 使用 x0/y0/x1/y1 角点（修复负宽高导致阴影不可见）；截图确认强阴影可见；
- 字影面板拖动：标题栏命中、窗口内 clamp、拖动与滑块互斥；实际窗口截图；
- 字影控件：顶部“字影”开关、浮动面板 4 个滑块（浓度/阴影 X/阴影 Y/扩散）；App 层拖动实时重绘；实际窗口截图；
- 原生文字/纹理阴影：`libliui_shadow` 共享描述；`draw_text_shadow`/`draw_texture_shadow`；mask_shadow 5×5 模糊、glyph atlas 边界裁剪；默认关闭；`--text-shadow` 截图验证；
- 九宫布局：中宫留空，八宫三行符号（八神/星/门、天地干、人地八神/四维字/空亡圈），暗干带与驿马角标；KWin 截图核对；
- 时间选择器：按字体/主题自适应宽度、字段宽高不截断；点击字段打开下拉列表（年 1900..2200、月/日/时/分）；
- Demo 盘型范围：仅时盘/刻盘；盘型使用公开 Select 触发器和 App 下拉弹层；
- 窗口装饰：qimen App 请求 server-side decoration 与 app_id；KWin 实际截图确认标题栏/最小化/最大化/关闭；
- 右侧详情生命周期：动态 title/symbols/stems/marks/summary/params/san_chuan 在 Document 绘制全程存活；实际窗口截图核对；
- App 无障碍节点发布：窗口/工具栏/时间字段/九宫/分栏/摘要节点；create/update 路径；
- 公开无障碍动作请求：take_activation_requests 回调空队列与 App 动作路由；
- 公开无障碍 Value 请求：take_value_requests 回调空队列与 App 分栏/时间路由；
- 历史面板无障碍：动作按钮 600..603 与可见历史行 700+index；KWin 渲染；
- 心盘单宫编辑：E/字段/值/应用/F5 推算全盘/Esc；--xinpan-editor + panType=3 KWin 渲染；
- 命理表键盘焦点：Tab/方向键/Enter 焦点单元格高亮与行选择；KWin panType=6 --mingli-dayun 渲染；
- 命理出生时间：时间选择器/工具栏/无障碍字段走 mingli_time；存储 JSON 保存 gender/name/mingliTime；KWin panType=6 渲染；
- 命理姓名：F2 编辑、Enter/Esc、options.name 持久化与重排；--name-editor KWin 渲染；
- 心盘历史持久化：xinpanFill/xinpanCells 往返、旧字段兼容；storage 测试与 KWin 渲染；
- 心盘编辑器无障碍：节点 1000..1022 的字段/按钮与动作路由；KWin --xinpan-editor 渲染；
- 心盘存档持久化：ArchiveData 往返 xinpanFill/xinpanCells 与旧存档兼容；storage 测试；
- 选项 JSON 完整往返：山向/穿壬/金口诀字段范围校验；storage 测试；
- 穿壬起课参数：F3 编辑器、字段/值切换、Enter/Esc；--chuanren-params + panType=5 KWin 渲染；
- 穿壬参数编辑器无障碍：节点 1100..1134 与动作路由；KWin --chuanren-params 渲染；
- 公开无障碍 Text 请求：text_selection/text_scroll 回调空队列；备注输入节点 604；
- DateTimePicker 字段命中：年/月/分钟命中、分隔符和区域外 miss；
- DocumentTable 跨行/跨列：合并单元格 measure/draw/cell_at 返回 origin；隐藏单元格不命中；
- DocumentTable cell_rect：跨行/跨列隐藏单元格解析 origin 和合并矩形；
- DocumentTable cell_neighbor：左右/上下移动、边界 miss；
- App 层键盘焦点：Tab/Shift+Tab 焦点循环、工具栏 Enter 激活、九宫方向键移动、历史列表选择/载入；
- 旧版历史迁移：legacy 路径条目导入新 history.json，保留标题/收藏/备注/盘型/时间；
- 应用层通过公开 `Window::Callbacks::pointer` 调用 `hit_splitter` 和
  `splitter_drag_ratio`，不接入内部 Ui；
- 本机虚拟 KWin 会话验证 KWin rc=0、app rc=0、`rendered 2 frame(s)`；
- 该示例默认关闭，不改变默认 CI 预设；需要独立 libqimen/tyme 包。
- 输入仲裁：`ui.input` 覆盖空闲 TouchPointer/TabletPointer 不覆盖鼠标 `left_down/x/y/inside`，以及鼠标按压经空闲适配器后仍能点击。
- 输入法 preedit：`ui.accessibility` 覆盖空 preedit 清空文本区合成几何；Notepad 的 text-input-v3 回调空 preedit 必须传给编辑器。
- Notepad 阴影面板：格式 → 阴影... 打开可拖动浮层；字号/超采样/文本阴影开关/预览；内部 text_area 阴影只作用于正文；AT-SPI 开关与 4x 文本截图确认。
- 文本阴影性能：4× 正文 + 编辑器阴影，面板字号逐值变化；阴影 mask 目标分辨率，开关阴影的 CPU 成本接近空阴影；整数字号吸附。
- 默认外观过渡：`ui.input` 覆盖 `Ui::appearance` 首次直取目标、后者从当前值插值、`theme.motion=0` 立即完成；阴影开关的 alpha/blur/offset 走该路径。

## 54. 公共多行文本布局与 caret 几何（2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4
ctest --test-dir build -R \
  '^(core\.cpp_application|ui\.text_edit|core\.abi_symbols|ui\.abi_symbols|core\.abi_headers|ui\.abi_headers)$' \
  --output-on-failure
```

- 核心 caret 几何：段落起点/末尾、硬换行前后、软换行 NEXT/PREVIOUS 行选择、
  RTL 混合文本的 bidi 亲和、canvas/context 一致性、未知 affinity 与空输出
  拒绝；
- 公共 `ui::TextLayout`：measure 折行、caret、选区矩形、position_at 及
  affinity、IME preedit 参与 measure 与 caret 位置、C++26 包装与错误返回；
- ABI 符号/头快照覆盖新增的 core caret 与 `libliui_ui_text_layout_*` 符号；
- 不验证实际窗口渲染、滚动或焦点管理：布局对象只提供离屏几何，输入/滚动
  状态仍由应用持有。

## 55. 公共多条目文档流（2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4
ctest --test-dir build -R \
  '^(ui\.document_flow|ui\.abi_symbols|ui\.abi_headers)$' \
  --output-on-failure
```

- 回调测量新条目、宽度变化保留高度估算、可见前缀按 viewport 测量、预算 0
  仍至少补测一个条目；
- scroll 上下界 clamp、viewport 高度、pointer hit 与当前宽度/滚动偏移；
- 跨条目 selection 的 begin/extend/end、选区清除、回调替换与失效清理；
- 条目截断、测量回调失败时不提交部分新增条目、参数与越界校验；
- 景的 `EntryViewCache` 已改为该公共对象适配器，保留应用层滚动动画与跨通道
  选区；实际 Wayland 会话下 `jing.ui_smoke` 与 `jing.agency` 通过。

## 56. 自绘文件选择器模块（2026-12-18）

```sh
cmake --preset file-picker
cmake --build build-file-picker -j 4
ctest --test-dir build-file-picker -R \
  '^(ui\.file_picker|ui_file_picker\.abi_symbols|ui_file_picker\.abi_headers)$' \
  --output-on-failure
```

- 头文件/模块目标由 `LIBLIUI_BUILD_UI_FILE_PICKER` 启用，默认构建不拉入该
  可选模块；
- 测试用临时目录验证打开、保存、选择目录；pointer 命中文件行后 Enter 接受；
  Ctrl+F 过滤、IME text-input commit、返回结果路径、C++ `ui::FilePicker`
  创建与目录读取；
- 模块 ABI 符号与公共 UI 头快照同步；不测试 XDG portal、flatpak Document
  portal 授权或实际窗口外观；目录扫描当前为同步实现。

## 57. v0.1 ABI/API 兼容性审计方法（历史审计，2026-12-18；冻结结论已推翻）

历史记录见 [`ABI-COMPATIBILITY-AUDIT.md`](history/ABI-COMPATIBILITY-AUDIT.md)。
作者已于 2026-12-20 推翻该审计所支持的 v0.1 ABI 冻结并认定为错误决策；
下列方法与门禁继续保留，不因取消冻结而删减：

```sh
cmake --preset dev
ctest --test-dir build -R '^core\.abi_inventory$' --output-on-failure

bash scripts/install_smoke.sh static media-static file-picker-static

LIBLIUI_CI_PRESETS='asan media-asan' bash scripts/ci.sh
```

- `core.abi_inventory` 检查 119 个公共 C 头恰好被 11 份头快照覆盖，并检查
  30 个公共共享库 target 都有符号基线；
- `dev`、`static`、`image`、`image-static`、`net`、`net-static`、`icons`、
  `icons-static`、`media`、`media-static`、`jing`、`calendar`、
  `calendar-static`、`file-picker`、`file-picker-static` 全部通过；
  `calendar*` 需要外部 tyme CMake 包；
- 安装烟测的外部共享/静态消费者全部通过，覆盖 core、UI、unix、media
  metadata 与 `libliui::ui_file_picker`；文件选择器共享/静态 `pkg-config`
  直接消费也通过；
- ASan/UBSan：`asan` 72/72、`media-asan` 128/128 通过；另启用
  `LIBLIUI_BUILD_UI_FILE_PICKER=ON` 后事件分发与文件选择器相关测试 4/4 通过；
  期间修复
  `agency.c_abi` 输出指针复用泄漏并澄清 `libliui_agency_session_handle_json`
  的输出生命周期；
- 审计发现并修复文件选择器测试预设、CMake 组件 FOUND、静态 pkg-config、
  CI/安装覆盖和 ABI 库存检查等缺口；未发现需修改现有公共 C ABI 布局的问题。

## 58. 公共 UI 通用事件分发（2026-12-18）

```sh
cmake --preset file-picker
cmake --build build-file-picker -j 4
ctest --test-dir build-file-picker -R \
  '^(ui\.event|ui\.file_picker|ui\.abi_symbols|ui\.abi_headers|ui_file_picker\.abi_(symbols|headers))$' \
  --output-on-failure
```

- `ui.event` 验证事件信封校验、目标顺序、首个 handled 停止、非 OK 错误中止、
  无目标调用、非法 struct_size/空 handler/未知类型拒绝；
- `TextEdit` 适配器验证 TEXT_INPUT、可打印 KEY 文本回退、特殊键/Ctrl 组合键
  和 pointer 事件留给应用；`FilePicker` 适配器通过通用分发完成 pointer 与
  Enter 接受路径；
- C++26 `event.hpp`/`TextEdit::event_target()`/`FilePicker::event_target()`
  的编译与分发路径也在测试中覆盖；焦点、Tab 遍历和浮层仍由应用持有；
- ABI 符号/头快照与 `core.abi_inventory` 同步更新（新增公共 C 头后为 119 个
  公共 C 头）。

## 59. DocumentFlow 滚动锚定与景局部重排（B2，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4
ctest --test-dir build -R \
  '^(ui\.document_flow|ui\.abi_symbols|ui\.abi_headers|core\.abi_inventory)$' \
  --output-on-failure
```

- `ui.document_flow` 的锚定用例以 100 条目、宽度 100→200 的内容构造深视口
  805px，验证 `update_anchored` 后可见测量只覆盖锚点及下方条目，锚点上方
  条目保持陈旧；`position_at` 同样不触发上方测量；
- 后台先测一条锚点上方条目后，`scroll` 按高度差从 805 调到 815；完成全部
  后台补测后为 1455，锚点条目的视口偏移保持不变；`clear_scroll_anchor`
  后背景补测不再自动调整滚动；
- 景的 `EntryViewCache` 在宽度变化时启用锚定更新并同步 `DocumentFlow` 的
  scroll；显式滚动会清除锚点；`jing.ui_smoke` 与 `jing.agency` 回归通过；
- 新增 C ABI 追加函数同步进入 UI 符号/头快照；公共头数量不变（119）。

## 60. HDR/宽色域输出编码（B2 首阶段，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4 \
  --target libliui_core_cpp_test libliui_canvas_core_offscreen_test \
           libliui_color_e2e_test
ctest --test-dir build -R '^core\.cpp_application$' --output-on-failure
# 需要真实 Wayland 会话；无显示时 core.canvas_core_offscreen 会 SKIP
ctest --test-dir build -R '^core\.canvas_core_offscreen$' \
  --output-on-failure
bash tests/integration/color_wayland.sh build
```

- `core.cpp_application` 新增内部颜色数学测试（tests/core/test_color_pipeline.cpp），
  校验 sRGB、scRGB、BT.2100 PQ、Display P3 的正逆转换与 203 cd/m² 参考白；
- `core.canvas_core_offscreen` 在 Wayland 会话中通过 `Renderer` 的 RGBA16F
  离屏路径校验 shader 输出：sRGB 不变、scRGB 中灰约 0.5431294、PQ 约
  0.4270190、P3 约 0.4962272，以及 scRGB 预乘 alpha；
- `tests/integration/color_e2e.cpp` 在 `APPLIED` 后请求下一次渲染捕获；
  阶段二A 后该用例改为 0.25 灰色背景上的 0.5 sRGB 灰色纹理中心，见第 61
  节；KWin 虚拟会话的 scrgb/bt2100/display-p3/custom 四种模式必须把捕获
  结果与对应工作空间的预期值比较并保持 alpha 255；
- 本轮验证：CPU 颜色测试通过；真实 Wayland 会话下的 GPU shader 用例通过；
  `color_wayland.sh` 四种模式通过。`core.canvas_core_offscreen` 在无显示
  CI 中仍按原机制 SKIP，因此 HDR 交换链格式需要 Wayland/KWin 集成环境验证；
- 全 15 个公共预设通过（计数与 B-466 后基线相同）；ASan/UBSan 为
  `asan` 72/72、`media-asan` 128/128；`static`、`media-static`、
  `file-picker-static` 安装消费者烟测通过；`git diff --check` 与文档链接
  检查通过。

## 61. HDR 线性 BT.2020 工作空间（B2 阶段二A，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4 \
  --target libliui_core_cpp_test libliui_canvas_core_offscreen_test \
           libliui_color_e2e_test
ctest --test-dir build -R '^core\.cpp_application$' --output-on-failure
# 需要真实 Wayland 会话；无显示时 core.canvas_core_offscreen 会 SKIP
ctest --test-dir build -R '^core\.canvas_core_offscreen$' \
  --output-on-failure
bash tests/integration/color_wayland.sh build
```

- 内置 scRGB/BT.2100 PQ/Display P3 窗口改用线性 BT.2020 工作空间
  （1.0=203 cd/m²）、每交换链槽位 RGBA16F 中间帧和最终合成；默认 SDR
  当时仍走 sRGB 路径，后续由 B-471 统一；
- `core.cpp_application` 新增 CPU 校验
  `encode_linear_working_color(working_from_srgb(x))` 与 sRGB 工作空间输出
  一致；
- `core.canvas_core_offscreen` 新增 `working_linear=true` 的 GPU 用例，验证
  线性工作空间到 scRGB/PQ/Display P3 的输出与 sRGB 工作空间结果一致；
- `tests/integration/color_e2e.cpp` 在 0.25 sRGB 灰色背景上居中绘制
  0.5 sRGB 灰色纹理，再叠加 0.5 alpha 黑色覆盖；HDR 线性工作路径必须把
  纹理转换到工作空间、做线性混合并经过最终合成，捕获中心回到约 92
  （阶段二A 时 SDR/custom 旧路径约 64；若图像未转换或未线性混合会明显
  偏亮）；四种模式通过；
- HDR 线性路径的 sRGB 图像/纹理转换已验证；非 sRGB Texture/Image 的公共
  入口见第 62 节；
- 全 15 个公共预设通过（计数与 B-467 后基线相同）；ASan/UBSan 为
  `asan` 72/72、`media-asan` 128/128；`static`、`media-static`、
  `file-picker-static` 安装消费者烟测通过；`git diff --check` 与文档链接
  检查通过。

## 62. 非 sRGB Texture/Image（B2 阶段二B，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4 \
  --target libliui_canvas_core_offscreen_test libliui_color_e2e_test
ctest --test-dir build -R '^core\.(abi_symbols|abi_headers|abi_inventory)$' \
  --output-on-failure
# 需要真实 Wayland 会话
ctest --test-dir build -R '^core\.canvas_core_offscreen$' \
  --output-on-failure
bash tests/integration/color_wayland.sh build
```

- `core.canvas_core_offscreen` 通过公开 C 描述符创建 Display P3 Texture，
  用 `libliui_core_canvas_draw_texture` 生成 Prim，并通过
  `render_offscreen_color` 验证：P3 工作空间输出返回原编码值，最终 sRGB
  输出与 CPU 逆转换一致；再创建 Display P3 Image 并通过 Paint 在默认
  SDR 路径中验证转换；同时检查 RGBA16F 纹理创建和非法描述符拒绝；
- `libliui_core_canvas_create_texture`/`libliui_core_image_create` 仍保持
  sRGB/RGBA8 快捷语义；`Canvas::create_texture_ex`/`Image::create_ex` 提供
  C++ 封装；
- core ABI 符号/头快照更新，公共 C 头仍为 119 个；
- `color_wayland.sh` 的四模式线性工作空间捕获继续通过。
- 全 15 个公共预设通过（计数与阶段二A 后基线相同）；ASan/UBSan 为
  `asan` 72/72、`media-asan` 128/128；`static`、`media-static`、
  `file-picker-static` 安装消费者烟测通过；`git diff --check` 与文档链接
  检查通过。

## 63. HDR 原始输出与名义亮度验证（B2，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_hdr_raw_verify_test
bash tests/integration/hdr_raw_wayland.sh build
```

- 内部工具 `tests/integration/hdr_raw_verify.cpp` 创建普通 Wayland 窗口，
  设置内置 scrgb/bt2100/display-p3 颜色模式，在 `APPLIED` 后通过
  `Renderer::capture_next_raw` 读取下一帧的原始交换链像素，不做 SDR
  显示编码逆转换；窗口内容为 sRGB 白色（1.0）或 0.5 灰色；
- 工具校验目标格式为 `VK_FORMAT_R16G16B16A16_SFLOAT`、目标输出颜色空间、
  中心像素预乘 RGBA16F 编码值与 CPU 预期一致，并按输出颜色空间计算
  名义亮度；期望白色 203 cd/m²、0.5 灰色 43.45 cd/m²；
- 2026-12-18 在 KWin 虚拟会话实测：
  `scrgb` 白色编码 2.5371（202.97 nits）、灰色 0.5430（43.44 nits）；
  `bt2100` 白色编码 0.5806（202.76 nits）、灰色 0.4268（43.33 nits）；
  `display-p3` 白色 1.0000（203.00 nits）、灰色 0.4961（43.42 nits）；
  六组均返回 0；
- 这是软件层的实际交换链原始输出与名义亮度验证；真实显示器的光度/色度
  测量明确不做（B-585；无测量设备，以用户实际运行观察为准）；tone mapping
  和 visual HDR 画质评估仍不能由该工具替代；工具不注册到 CTest，避免无显示
  CI 失败，也不改变 CTest 计数。
- 全 15 个公共预设通过且计数不变；ASan/UBSan 为 `asan` 72/72、
  `media-asan` 128/128；安装消费者烟测通过；`color_wayland.sh` 四模式
  通过；`git diff --check` 与文档链接检查通过。

## 64. 默认 SDR 统一线性工作空间（B2 阶段二C，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_canvas_core_offscreen_test \
  libliui_core_cpp_test libliui_color_e2e_test libliui_ui_graphic_regression_test
ctest --test-dir build -R '^core\.(cpp_application|canvas_wayland)$' \
  --output-on-failure
# 需要真实 Wayland 会话
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
bash tests/integration/color_wayland.sh build
bash tests/integration/graphic_regression.sh build
```

- 所有窗口目标（DEFAULT、CUSTOM/ICC、scrgb、bt2100、display-p3）都分配
  RGBA16F 线性工作中间帧并通过最终合成分支输出；默认/CUSTOM/ICC 的
  8-bit 目标最终编码 sRGB，HDR/宽色域目标保持 scRGB/PQ/P3 编码；
- 内部新增 `OutputColorSpace::linear_working` 作为中间 pass 的不编码
  输出空间；shader 的 `encode_output` 对默认 sRGB 目标在
  `working_linear=true` 时执行线性 BT.2020→sRGB 编码，中间 pass 直通；
- 图层纹理在合成时按线性 BT.2020 源空间处理，`KIND_FILTERED_LAYER` 的
  `color2.x`（模糊半径）不再被误当作颜色做 sRGB→线性转换；材质 shader
  的参数/输出按线性工作空间约定，测试期望已按 sRGB 编码后的值更新；
- `Renderer::render_offscreen` 现在走 RGBA16F 线性工作 pass 并在 CPU
  编码 sRGB；`Readback` 支持 CPU 存储。`tests/ui/expected_graphic_signature.txt`
  按新线性基线更新（32×18 格，576 格）；
- `tests/integration/color_e2e.cpp` 的 custom 旧 SDR 预期 64 改为 92，
  与 scrgb/bt2100/display-p3 一致；`tests/integration/hdr_raw_wayland.sh`
  的 HDR 模式路径不变；
- 2026-12-18 实测：`core.canvas_core_offscreen` 通过、`core.canvas_wayland`
  通过、`color_wayland.sh` 四模式通过、`graphic_regression.sh` 通过；
  UI 图形回归签名差异 430 个 channel-cell 已由新基线吸收；
- 全 15 个公共预设通过且计数不变；ASan/UBSan 为 `asan` 72/72、
  `media-asan` 128/128；`static`、`media-static`、`file-picker-static`
  安装消费者烟测通过；`git diff --check` 与文档链接检查通过。

## 65. 应用级重新栅格化策略（B2，2026-12-18）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_ui_core_test \
  libliui_canvas_core_offscreen_test
ctest --test-dir build -R '^ui\.core_state$' --output-on-failure
# 需要真实 Wayland 会话
ctest --test-dir build -R '^core\.canvas_core_offscreen$' \
  --output-on-failure
```

- `ui.core_state` 验证运行时 `register_icon`/`unregister_icon` 推进内部
  图标栅格版本；
- `core.canvas_core_offscreen` 注册满幅 SVG 图标并绘制，确认四角覆盖；
  注册同名缩进 SVG 后再次绘制同一尺寸，确认角部透明、中心仍覆盖，说明
  `Atlas::icon` 的缓存按版本失效并重新栅格化；
- 字形/图标缓存键包含物理尺寸，scale 变化重新栅格；路径 mask 按 scale
  缓存。景在检测到 `Theme` 对象变化时清空布局缓存、重建借用主题的
  `DocumentHitTester` 并清输入布局；内置 light/dark/high-contrast 主题的
  文档度量一致，scale 不使逻辑布局失效；
- 景当前没有应用级保留栅格纹理缓存，条目仍逐帧绘制；引入保留条目的纹理
  缓存需要新的公共离屏图像/纹理接口与产品决策，未在本次实施；
- 当前景以固定浅色主题运行，没有运行时主题切换入口；`Theme` 变化清理
  路径为后续主题替换保留，不改变固定主题行为；
- 2026-12-18 实测：`ui.core_state`、`core.canvas_core_offscreen`、
  `jing.ui_smoke` 通过；全 15 个公共预设通过且计数不变；ASan/UBSan 为
  `asan` 72/72、`media-asan` 128/128；安装消费者烟测通过；
- 未新增公共 ABI；图标替换/注销的公开头注释已更新为下一帧重新栅格化。

## 66. 远端 unixd 文件句柄 provider（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_unix libliui_unixd \
  libliui_unix_client_test
ctest --test-dir build -R \
  '^(unixd\.protocol|unix\.abi_symbols|unix\.abi_headers)$' \
  --output-on-failure
```

- `unixd.protocol` 验证 `file.open/read/write/truncate/stat/sync/close` 与
  `directory.open/next/close` 的 NDJSON 请求/响应、系统错误 `errno` 传递
  以及文件句柄按连接隔离；C++ 测试通过 `RemoteFile`/`RemoteDirectory`
  完成远端写入、回读、stat、sync、truncate 与目录遍历；
- `unix.abi_symbols`/`unix.abi_headers` 验证新增的
  `libliui_unix_client_file_*`/`_directory_*` 导出符号和公共头快照；
  C++ `ServiceClient::native_handle()`、`RemoteFile`、`RemoteDirectory`
  为源码级封装；
- 2026-12-19 实测 targeted 三个测试通过；无显示 dev 全量测试通过（当时
  仍为 99 项，随后新增的 `jing.atspi` 使 dev/jing 计数变为 100）；
  公共预设矩阵、文档链接和 `git diff --check` 通过。

## 67. 景 World/AT-SPI 扩展（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_jing
# 需要真实 Wayland 会话
ctest --test-dir build -R '^jing\.(agency|agency_remote|atspi)$' \
  --output-on-failure
```

- `jing.agency` 验证外部 Agent 可观察侧栏/发送/权限/模型/设置按钮、
  `jing.sessions` 与 `jing.session.<id>`、设置面板和页签、权限/模型菜单
  及其 `invoke`/`close` action；`permission.set` 与 `model.set` 命令
  可直接更新状态；
- `jing.agency_remote` 在远端 unixd shell 闭环中复用同一 World 验收；
- `jing.atspi` 用真实 AT-SPI 客户端触发“设置”按钮、切换到“工作区”页签
  并验证 `selected` 状态；无 Wayland、会话总线或无障碍总线时打印 SKIP；
- 2026-12-19 实测：真实 Wayland 会话下三个测试通过；全 15 个公共预设
  通过，其中 dev 与 jing 由 99 增为 100，其余预设计数不变；
  ASan/UBSan 为 `asan` 72/72、`media-asan` 128/128；
  `scripts/check_docs_links.py` 与 `git diff --check` 通过。

## 68. SSH 密码/PAM 转发路径（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_unixd libliui_unix_client_test
tests/integration/ssh_unixd_password.sh build
```

- 脚本要求 `sshd`、`ssh`、`ssh-keygen`、`ssh-keyscan`、`sshpass`、
  `unshare`、`mount`、`newuidmap`/`newgidmap`、`pam_permit.so` 与可用的
  `subuid`/`subgid` 范围；不满足时以错误退出（本脚本不注册进 CTest）；
- 在私有 user+mount namespace 中映射当前用户为 namespace root，临时
  bind mount `pam_permit` PAM 服务和空目录，启动 `sshd` 的
  `UsePAM yes`/`PasswordAuthentication yes` 路径；`sshpass` 携带测试密码
  建立 streamlocal forwarding，运行 `libliui_unix_client_test`；
- 验证 OpenSSH 密码认证、PAM 会话与 SSH streamlocal forwarding 到
  `libliui-unixd` 的代码路径；不验证真实系统账号密码、宿主 PAM 策略、
  密码变更或公钥登录；宿主 `/etc/pam.d`、`/run`、`/usr/share/empty.sshd`
  不被修改，bind mount 仅存在于子命名空间，退出后清理 sshd、unixd 与 tunnel；
- 2026-12-19 实测脚本通过；`libliui_unix_client_test` 同时覆盖该转发链路上的
  远端文件/目录句柄。

## 69. 公共窗口触摸注入与 Agency touch（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_core_input_wayland_test \
  libliui_ui_preview_demo libliui_notepad_demo
# 需要真实 Wayland 会话
ctest --test-dir build -R \
  '^(core\.input_wayland|ui_agency\.preview|ui_agency\.notepad)$' \
  --output-on-failure
ctest --test-dir build -R '^(core\.abi_symbols|core\.abi_headers)$'
```

- `core.input_wayland` 验证公共 C++ `Window::inject_touch` 的 down/move/up
  序列、坐标和 serial/time 原样到达窗口 touch 回调；
- `ui_agency.notepad` 通过 `input.inject` 的 touch down/up 触发“帮助”菜单；
  `ui_agency.preview` 通过 touch 将滑块从指针点击后的中点移动到约 25%；
- 发现并修复 UI preview 的输入合并顺序：先 `pointer_input.apply` 再
  `touch_pointer.apply`，避免触摸状态被随后的鼠标状态覆盖；
- 新增 core 符号进入 `core.abi_symbols`/`core.abi_headers`；公共 C 头数量
  和共享 target 数量不变；景/奇门仍未接入 touch（返回 unsupported）；
- 2026-12-19 实测三个 Wayland 测试与 core ABI 测试通过；全 15 个公共预设
  计数不变；ASan/UBSan 为 `asan` 72/72、`media-asan` 128/128；
  `scripts/check_docs_links.py` 与 `git diff --check` 通过。

## 70. 景远端文件 provider 接入（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_unixd libliui_jing \
  libliui_jing_agent_test
# 需要真实 Wayland 会话
ctest --test-dir build -R \
  '^(unixd\.protocol|jing\.agent|jing\.agency|jing\.agency_remote)$' \
  --output-on-failure
```

- 新增 `examples/jing/file_provider.*`：`FileProvider`/`FileHandle` 抽象、
  本地实现和远端实现；远端每次 open/list/canonical 使用独立
  `ServiceClient` 连接，文件句柄由连接和服务端句柄共同持有；
- unixd 追加不依赖句柄的 `file.canonical`，按服务端 cwd 解析相对路径并
  `weakly_canonical`；`unixd.protocol` 验证 capability 与规范化结果；
- 景窗口模式 `--unix-socket` 时设置 `RemoteFileProvider`，远端文件工作区取环境
  文本的 `cwd:`；`fs_open/read/write/truncate/stat/sync/close/list` 走
  远端 provider，`within_workspace` 通过 provider 规范化根与目标；本地
  工作区继续用于本地备份/状态；远端 `fs_watch` 明确返回不支持，进程工具
  仍本机；
- `jing.agency_remote` 在真实 unixd 上执行模型工具序列
  `fs_open → fs_write → fs_read → fs_list`，并检查读取/列出的结果与本地
  文件落盘一致；`jing.agent` 与 `jing.agency` 覆盖本地 provider 回归；
- 2026-12-19 实测四个目标测试通过；全 15 个公共预设通过且计数不变；
  `scripts/check_docs_links.py` 与 `git diff --check` 通过。

## 71. Agency v0 键名映射（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_jing libliui_notepad_demo \
  libliui_ui_preview_demo
# Qimen 可选宿主另需 Qimen/tyme 前缀后构建 libliui_qimen_native_slice
# 需要真实 Wayland 会话
ctest --test-dir build -R \
  '^(jing\.agency|ui_agency\.notepad|ui_agency\.preview)$' \
  --output-on-failure
ctest --test-dir build-qimen -R '^qimen\.agency$' \
  --output-on-failure
```

- 四个宿主（景/Notepad/UI preview/Qimen）的 `input.inject` key 事件支持
  `key` 字符串；仅在数字 `keysym` 为 0 或缺失时用 xkbcommon
  `xkb_keysym_from_name` 解析，大小写不敏感；非法名称返回 invalid
  argument，数字 `keysym` 非 0 时保持优先；
- 各宿主显式链接 xkbcommon（此前仅通过 UI/internal 依赖传递）；不新增
  公共 C ABI；
- 测试改用键名：`jing.agency` 用 Escape 关闭设置面板，
  `ui_agency.notepad` 用 Ctrl+N 清空编辑器，`qimen.agency` 用 h 键切换
  导出/隐藏状态；`ui_agency.preview` 继续覆盖指针/触摸/文本/IME；
- 2026-12-19 实测四个目标测试与 Qimen 可选测试通过；全 15 个公共预设
  通过且计数不变；`scripts/check_docs_links.py` 与 `git diff --check` 通过。

## 72. Agency v0 指针扩展字段（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_core libliui_ui \
  libliui_ui_input_test libliui_jing libliui_notepad_demo \
  libliui_ui_preview_demo
# 需要真实 Wayland 会话
ctest --test-dir build -R \
  '^(ui\.input|ui_agency\.(notepad|preview)|jing\.agency)$' \
  --output-on-failure
# Qimen 可选宿主：构建后运行 qimen.agency
```

- 内部 `wl::PointerEvent` 增加 `mods`/`click_count`/`double_click`；真实
  Wayland 输入填充当前修饰键；`PointerInput` 将事件字段写入既有
  `PointerAction`（不新增状态机）；
- 景、Notepad、UI preview、Qimen 的 `input.inject` pointer 解析这些可选
  字段；UI preview 指针点击验收附带 `mods/click_count/double_click`；
- `ui.input` 验证平台提供的双击/点击次数/修饰键到达 `Ui`；
  `ui_agency.notepad`、`ui_agency.preview`、`jing.agency` 与
  `qimen.agency` 回归通过；
- 2026-12-19 实测以上测试通过；全 15 个公共预设通过且计数不变；
  `scripts/check_docs_links.py` 与 `git diff --check` 通过。

## 73. Agency v0 景/奇门触摸覆盖（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_jing
# Qimen 可选宿主另需 Qimen/tyme 前缀后构建 libliui_qimen_native_slice
# 需要真实 Wayland 会话
ctest --test-dir build -R '^jing\.agency$' --output-on-failure
ctest --test-dir build-qimen -R '^qimen\.agency$' \
  --output-on-failure
```

- 景与奇门注册公共 `Window::inject_touch` 回调；单触点 down 映射为左键
  press，move 映射为指针 move，up 映射为 release，cancel 映射为 cancelled
  release；第二触点被忽略；两宿主不引入多指手势；
- `jing.agency` 用触摸 down/up 点击“聊天”标签并等待 selected；`qimen.agency`
  用触摸 down/move/up 拖动“主分栏”滑块并验证 ratio 增大；
- Notepad/UI preview 继续使用多指 `TouchPointer` 路径；四个宿主的
  `input.inject` touch 字段（phase/id/x/y/serial/time）由此全部接通；
- 2026-12-19 实测 `jing.agency`、`qimen.agency` 与 Notepad/UI preview 回归
  通过；全 15 个公共预设通过且计数不变；`scripts/check_docs_links.py` 与
  `git diff --check` 通过。

## 74. Agency v0 命令参数 schema 校验（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_agency libliui_agency_world_test \
  libliui_agency_c_abi_test
ctest --test-dir build -R '^(core\.agency_world|agency\.c_abi)$' \
  --output-on-failure
```

- `World::invoke_command` 在调用 handler 前按命令的 `arguments` schema
  校验参数；支持 JSON Schema 2020-12 子集：`type`、`properties`、
  `required`、`enum`、`minimum`、`maximum`、`additionalProperties:false`；
  未列出的关键字忽略，空 schema 接受任意对象；
- 参数顶层仍必须是对象；校验失败返回命令错误，消息以
  `invalid command arguments:` 开头；`describe` 原样返回 schema；
- `core.agency_world` 新增缺必填字段、enum、错误类型、数值边界与多余字段
  用例；`agency.c_abi` 与四个宿主的 command 流程回归通过；
- 2026-12-19 实测目标测试通过；全 15 个公共预设通过且计数不变；
  `scripts/check_docs_links.py` 与 `git diff --check` 通过。

## 75. Agency v0 多 Session 串行策略（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_agency_server_fixture
ctest --test-dir build -R '^agency\.server(_poll)?$' \
  --output-on-failure
```

- 同一 server 的多个 session 共享一个 World；服务端单线程按 poll/连接顺序
  串行处理完整请求，后写覆盖前写，不提供跨请求事务；响应 `seq` 用于判断
  请求顺序和快照是否过期；
- fixture 注册共享 `bump` 命令，修改共享 editor 的 value；测试让两个
  session 各发一次 `bump`，检查两者都得到带 `seq` 的成功响应，随后读取
  editor 得到 `bumped 2`，证明两个请求都落在同一 World 且没有丢失；
- 2026-12-19 实测 `agency.server` 与 `agency.server_poll` 通过；文档链接与
  `git diff --check` 通过。

## 76. Agency v0 时间响应与 generic AT 映射（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_agency libliui_agency_atspi \
  libliui_agency_world_test libliui_agency_atspi_fixture
# agency.atspi 需要真实无障碍总线
ctest --test-dir build -R '^(core\.agency_world|agency\.atspi)$' \
  --output-on-failure
```

- `time.control` 成功响应包含 `seq`，与 `act`/`input.inject`/`command` 的
  排序字段一致；
- Agency AT-SPI 适配器的 `generic` 角色改为 UI a11y `GENERIC`（实际
  AT-SPI 角色名为 `unknown`），不再落入 `GROUPING`；
- fixture 增加 `generic` 节点；真实 AT-SPI 客户端遍历树并断言其角色；
  `core.agency_world` 断言 time.control 响应带整数 `seq`；
- 2026-12-19 实测两项测试通过；文档链接 47 文件/313 链接/0 missing；
  `git diff --check` 通过。

## 77. Agency v0 session.hello 能力裁剪（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_agency_internal \
  libliui_agency_world_test
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
```

- `session.hello` 可选 `capabilities` 数组只请求能力子集；未知名称返回
  `-32602`；实际能力 = Profile 固有范围 ∩ Session grant ∩ 请求集合；
  请求范围外的能力位被静默裁掉，客户端以响应 `capabilities` 为准；
- `core.agency_world` 新增 grant 限制下的 observe/command 请求、AT Profile
  请求 input 被裁掉、未知 capability 拒绝三类用例；
- 2026-12-19 实测 `core.agency_world` 通过；全 15 个公共预设通过且计数
  不变；文档链接 47 文件/313 链接/0 missing；`git diff --check` 通过。

## 78. Agency v0 time.control 参数边界（B4，2026-12-19）

```sh
cmake --preset dev
cmake --build build -j 4 --target libliui_agency_internal \
  libliui_agency_world_test
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
```

- `step.ms` 与 `set_rate.rate` 必须是有限非负数；非法值返回 `-32602`，
  不推进 World 时间；
- `core.agency_world` 新增负 step 与负 rate 的拒绝用例，并检查非法 step 后
  World 时间保持不变；
- 2026-12-19 实测 `core.agency_world` 通过；文档检查通过。

## 79. Agency AT-SPI 映射边界文档（B4，2026-12-19）

- 新增 [`AGENCY-AT-MAPPING.md`](AGENCY-AT-MAPPING.md)：逐字段记录 World 到
  AT-SPI2 的映射、角色表、单动作桥限制、文本/Value/动作入口与测试；
- 当前平台只支持 Linux AT-SPI；Windows UI Automation 与 macOS AX 明确留作
  未来平台工作；
- 2026-12-19 文档链接检查通过（含新文档）。

## 80. libliui_desktop 首版与景入口（Agent-first，2026-12-19）

```sh
cmake -S . -B build -DLIBLIUI_BUILD_DESKTOP=ON
cmake --build build -j 4 --target libliui_desktop libliui_desktop_test \
  libliui_jing libliui_jing_agent_test
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R \
  '^(desktop\.|jing\.desktop_control$|jing\.agent$|jing\.agency$)' \
  --output-on-failure
```

- `libliui_desktop`（`LIBLIUI_BUILD_DESKTOP`，默认 OFF）首版通过同一个
  RemoteDesktop session 调用 ScreenCast `SelectSources`，请求屏幕捕获、
  指针与键盘权限；C ABI 为 `libliui_desktop_session_open/close/get_state/
  granted_capabilities/error`，可选状态回调；
- `desktop.portal_success/cancel/partial/closed` 在独立
  `dbus-run-session` 中由 Gio mock portal 驱动：成功 READY 且能力掩码为
  `0x7`、用户取消 CANCELLED、部分授权 READY 且只报告实际授予的子集、portal Session.Closed 后
  CLOSED；仍不消费 PipeWire 帧、不发送 EIS 输入；
- `desktop.abi_symbols` / `desktop.abi_headers` 固定首版 C ABI；景底部
  “屏幕和键鼠控制”位于工具行最左，使用与相邻控件相同的普通按钮样式，
  默认只显示标签文字，点击/World `act` 触发 portal 授权；READY 时按钮
  内部右端显示绿色圆点，状态仍写入 World `jing.desktop_control`
  （value/checked/description）；内部 Agent 工具
  `desktop_control_status` 读取同一状态（`jing.agent` 覆盖）；
- `jing.desktop_control` 在独立 `dbus-run-session` 中由 mock portal 驱动
  “关闭 → 授权开启 → 关闭”，并断言 Agent 看到 checked/value 变化；
- 2026-12-19 实测上述测试通过；`dev`/`jing` 预设测试数各由 100 增至
  107（其余预设计数不变），15 个公共预设全部通过；文档链接 49 文件/
  322 链接/0 missing。

## 81. 托盘模式与 Agent 自隐藏（2026-12-19）

```sh
cmake -S . -B build -DLIBLIUI_BUILD_DESKTOP=ON -DLIBLIUI_BUILD_TRAY=ON
cmake --build build -j 4 --target libliui_tray libliui_tray_test \
  libliui_jing libliui_jing_agent_test
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(tray\.|jing\.)' --output-on-failure
```

- `libliui_tray`（`LIBLIUI_BUILD_TRAY`，默认 OFF）用 sd-bus 实现
  StatusNotifierItem 与 `com.canonical.dbusmenu`；依赖 systemd/线程，不引入
  GLib/Qt；C ABI 为 `libliui_tray_create` / `libliui_tray_destroy`；
- `tray.sni` 在独立 `dbus-run-session` 中用 Gio mock watcher/host 注册
  SNI，验证 `Activate`、`GetLayout` 和菜单 `Event` 回调；
  `tray.abi_symbols` / `tray.abi_headers` 固定首版 C ABI；
- 景关闭默认隐藏到托盘；手动 KDE/Plasma 会话用 KWin 脚本触发
  `closeWindow`，确认进程仍存活、窗口从画面消失并保留托盘项；tray 菜单
  “退出”结束进程；最小化/恢复路径做了截图对比；`tray.sni` 验证
  `Activate` 回调被调用；
- `jing.desktop_control` 额外创建 mock StatusNotifierWatcher，验证景注册
  tray item，以及 World `jing.window` 的 `hide_to_tray` /
  `restore_from_tray` 把窗口节点 `value` 从“显示”切到“托盘”再切回；
- `jing.agent` 验证 `desktop_hide_window` / `desktop_restore_window` 工具
  向模型提供并能分派；
- 2026-12-19 实测上述测试通过；`dev`/`jing` 预设测试数由 107 增至 110
  （其余预设计数不变），15 个公共预设全部通过；文档链接 50 文件/
  329 链接/0 missing。

## 82. 景 Agent 步数策略对齐 DSH（2026-12-19）

- 查阅 DSH `dsh-agent-loop`：它没有内置 turn budget，工具调用/steering
  可继续当前 turn；设置页只控制 `maxParallelToolCalls`；goal 的
  `maxGoalRounds` 只约束自动 goal round；
- `AgentSettings.max_steps` 默认改为 `0`，表示不设固定每回合上限；循环
  仅当显式 `max_steps>0` 时才在达到上限后报错结束；
- 新增 `--max-steps N` 与 `JING_MAX_STEPS=N`（0 表示不限；非法值拒绝，
  CLI 优先于环境变量）；
- `agent_test` 的 inotify overflow 用例改用默认 0，覆盖超过旧 8 步的
  40+ 次工具调用；有界备份用例仍显式设置 16 步；
- 2026-12-19 实测 `jing.agent` 及相应测试通过。

## 83. Agent 可信化第一批（F-002/F-003/F-005，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(jing\.|tray\.)' --output-on-failure
```

- F-002：`desktop_control_status`/World/UI 把 portal 授权和数据面分开，
  授权成功后按钮和 `jing.desktop_control` 的 value 为“已授权”，
  description 明确“采集/控制通道尚未接入”；Agent JSON 返回
  `authorization=granted`、`data_plane=unavailable`、`ready=false`、
  `capabilities=[]`、`authorized_capabilities=[capture,pointer,keyboard]`；
  数据面未接入前不把授权能力报成可用能力；
- F-003：`jing.window.state.active` 跟随 hide/focus/configure activated
  同步，隐藏为托盘时 active=false；World `hide_to_tray` / `restore_from_tray`
  的 value/active 测试通过。手动用 KWin 关闭再真实激活（把窗口设为
  activeWindow）验证：World 从“托盘/非活跃”恢复为“显示/活跃”；仅设
  `minimized=false` 而不激活没有 xdg-shell 通知，记录为协议限制；
- F-005（历史）：搜索结果 UI 和 World 描述当时统一为“轨迹 · 事件 N”，
  `jing.agency` 断言点击后进入 `jing.tab.trajectory`。2026-12-20 已移除
  聊天/轨迹页签，搜索命中按频道滚动到主聊天或控制流，旧页签节点断言改为
  确认不存在；
- 2026-12-19 实测 `jing.agent`、`jing.desktop_control`、`jing.agency`
  及全部 `jing.*` 测试通过；完整 `jing.*` 与托盘测试通过。`jing.desktop_control`
  现在还断言隐藏时 `jing.window.state.active=false`、恢复后为 true。

## 84. 景设置页与审批 World 可操作性（F-001/F-004，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(jing\.|tray\.)' --output-on-failure
```

- 设置面板打开时，当前页签发布字段、按钮、开关、复选框、列表项节点；
  每个节点带当前 value、checked/selected、disabled、bounds 和 invoke
  动作，关闭/切换页签后由动态节点清理移除；
- 覆盖账号（状态/登录按钮）、工作区（路径/选择目录）、主机（当前主机、
  本机/远端主机行）、备份（备份源、Git 目录、自动备份、历史轮换、立即备份、
  授权缓存；快照源状态、初始化/创建、自动快照、列表项/删除二次确认；状态
  目录、状态备份目录、选择/备份/自动保留）和恢复（备份列表、
  文件复选、恢复选中/全部、返回、导出离线包）；
- `jing.agency` 现在实际切换工作区/主机/备份/恢复页签并断言控件节点存在
  （本机模式断言“本机”行默认选中）；还通过 World invoke 切换“自动 Git
  备份”再恢复，验证 World action 链路；`jing.host_windows` 验证主机窗口：
  `--remote-session box` 窗口的 World description/选中行、在本地窗口点
  `jing.settings.hosts.item.1` 启动 `--remote-session box` 新客户端进程并
  持有独立锁 `jing-host-box.lock`、本机窗口仍是本机、再次点击提示已在运行；
  `jing.host_add` 验证“主机”页开关与新建表单：开关默认关、World toggle
  置开并持久化、`jing.settings.hosts.input` `set_text` 输入 IP、添加后
  后台 ssh 探测（JING_REMOTE_SSH 包装输出 hostname/runtime/uid）生成
  `fakebox` 条目（ssh=user@ip、remote_socket=/run/user/2000/...）、二次
  点击删除；`jing.remote_hosts` 断言开关默认关时 host.select 被拒绝；
  `unixd.multiclient` 验证跨连接 input、finished session 错误、陈旧 id
  不断连与 owner 断开清理；
  `jing.remote_session` 用 JING_REMOTE_SSH 包装脚本把 `--mode rpc` 当作
  “目标主机 server”（独立状态目录/工作区），验证消息、审批、shell 执行与
  最终回答都发生在服务器、客户端镜像 `remote/box/jing.sqlite3` 同步且本地
  会话不被污染；
  `jing.rpc_clients` 验证同一 server 两个 `--mode rpc --serve` 客户端
  （第二个进程拿不到 rpc-server 锁，经 `<state>/rpc-server.sock` 中继接入，
  `get_state.client` 为 `A`/`B`）：A 的慢回合运行中 B 的 prompt 被拒并
  提示“客户端 A 正在工作中（会话已锁定）… 已排队”，B 的 session.new/
  host.select/abort/approval 被拒、只读 session.list 仍可用；A 的
  `turn_finished` 之后 B 的排队 prompt 自动运行并广播答案；还断言 B 收到
  `state` 推送（`you=B, busy=true, lock_owner=A`，队列数 1）、空闲后 B
  `session.new` 的 `session`/`state` 推送同步到 A 且 `get_state.session_id`
  全局一致；`state` 断言 per-client 的 `mine`（A 持锁时 A true / B false，
  锁转交后 B true）与 `dropped`；`client_msg_id` 断言（直接 prompt 与排队
  放行的 `queued_message` 都回带同一个 id）；协议上限：2 MiB prompt 回
  “prompt 文本过长”；per-client 排队 8 条后第 9 条回“该客户端排队已满”，
  临时接入 C/D/E/F 客户端一起排队到全局 32 条后第 33 条回“排队已满”，
  C/D/E/F 退出后它们的排队项被移除；raw 客户端发 5 MiB 无换行单行被断开
  且 A 仍正常；B 的
  `shutdown` 只让 B 退出、server 继续服务 A；新接入的客户端复用空闲编号
  仍是 `B`；随后 A 发慢回合、关闭 A 的 stdin（持锁客户端断线）→ 新 B 收到
  “会话锁已转交给你”的 `error` 事件与 `state.lock_owner=B`，B 的 `abort`
  成功停掉失去主人的回合，最后 B 退出后 server 结束；
  `jing.slow_client` 验证不读数据的客户端不阻塞 server：raw socket 连上
  `rpc-server.sock` 后不读任何字节，A 让模型回 4 MiB 的
  `assistant_message`，A 自己仍能收到完整消息、`get_state` 在 3 秒内返回、
  再发一个 prompt 也完成；关掉慢客户端后 A `shutdown`，server 正常退出；
  `jing.rpc_headless` 验证无界面守护进程
  `--mode rpc --serve --headless`：stdin 为 /dev/null 且环境去掉
  `WAYLAND_DISPLAY`，无客户端时进程保持存活、socket 出现；socket 客户端 1
  是 `A`，ssh 风格的 `--mode rpc --serve` 子进程拿不到锁→中继接入为 `B`
  并正常 `get_state`，它 `shutdown` 后守护进程还在、`A` 仍是 `A`；`A`
  `shutdown` 后守护进程仍存活且新客户端复用编号又是 `A`；prompt 往返
  （假模型回 `OK`）；只有唯一客户端时中途断开 → 失去主人的回合被停掉
  （`busy=false`、`lock_owner=""`）、守护进程继续接新客户端并发 prompt；
  SIGTERM 后进程退出码 0 且 `rpc-server.sock` 被删除；
  `jing.shared_state` 验证同状态目录双写入者：headless 守护进程 + 同目录
  `--mode rpc` 进程（拿 `jing.lock`）交替在同一会话各发 3 次 prompt，
  双方都被接受并跑完回合，最后该会话 `events.seq` 是连续的 1..N 且两边
  6 条用户消息与 6 条回答都在（`SessionStore::append/append_to` 事务内
  `MAX(seq)+1` 分配序号）；
  `jing.local_daemon_client` 验证本机窗口自动当守护进程客户端：同状态目录
  起 `--mode rpc --serve --headless` 后开普通窗口（无 `--remote-session`），
  `jing.window` description 含“本机服务端”、镜像库
  `<state>/remote/local-daemon/jing.sqlite3` 存在；窗口 `wish.submit` 的
  用户消息、审批、shell 命令（workspace 里生成 `local-daemon.txt`）与
  最终回答都落在守护进程的库/工作区，镜像也有回答；关掉窗口后守护进程
  仍在（socket 还在）；
  `jing.remote_clients` 用两个 `--remote-session box` 窗口接同一个
  `--mode rpc --serve` server：A 窗口提交慢回合，B 窗口提交的 wish 在 B
  窗口显示锁定/排队提示（`jing.status` 含“会话已锁定”），A 结束后 B 的
  排队回合运行，两个窗口都看到
  `A慢回合完成` 与 `B排队完成`；镜像库去重断言（A 的 mirror `slow-a` 只有
  1 条、B 的 mirror `from-b` 只有 1 条、A 的 mirror 也显示 B 的 `from-b`）；
  随后 B 通过 `session.new` 新建会话，
  A 窗口跟随切换（`jing.session` 变为“新对话”），B 在新会话提交
  `after-new` 后两个窗口都看到回答，server 状态库两个用户条目各一份且
  新会话已持久化；最后杀掉 server 子进程，两个窗口的状态都变成
  “远端会话连接已断开”（`link_closed`）；断线后 B 窗口再提交 wish 被拒绝：
  状态“远端会话连接已断开，无法发送”，镜像库没有 `after-dead` 条目；
- 审批弹窗新增 `jing.approval.allow` / `jing.approval.deny` 按钮节点
  （role=button、actions=invoke）；`jing.agency` 通过 `jing.approval.allow`
  的 World invoke 允许命令，保留 `jing.approval` dialog 的 allow/deny
  与 Enter/Esc；
- 2026-12-19 实测全部 25 个 `jing.*` / `tray.*` 测试通过；文档链接
  50 文件/329 链接/0 missing。

## 85. 托盘品牌图标与动态菜单（F-006/F-007，2026-12-19）

```sh
cmake --build build --target libliui_tray libliui_tray_test libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(tray\.|jing\.)' --output-on-failure
```

- `libliui_tray_set_menu` 在独立 mock watcher 测试中替换菜单，验证
  `LayoutUpdated` 信号、新菜单 label（“隐藏窗口”/“新菜单项”）和新宿主
  item id 回调；`tray.abi_symbols` / `tray.abi_headers` 覆盖新增 ABI；
- `libliui_tray_set_icon_pixmaps` 发送 ARGB32 网络字节序像素并发出
  `NewIcon`；`tray.sni` 仍通过；景实现内建 64/32/22 像素太阳/山景图标，
  IconName 为 `libliui-jing`；
- `jing.desktop_control` 验证 SNI `IconName=libliui-jing` 且 `IconPixmap`
  非空；窗口隐藏/恢复时托盘菜单 label 在“显示窗口”和“隐藏到托盘”之间
  切换；动态菜单通过 `libliui_tray_set_menu` 走 DBusMenu；
- 2026-12-19 实测全部 `jing.*` / `tray.*` 测试通过；文档链接检查通过。

## 86. 托盘复验残余（B-495，2026-12-19）

```sh
cmake --build build --target libliui_tray libliui_tray_test libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(tray\.|jing\.desktop_control$)' --output-on-failure
```

- `jing.desktop_control` 的 mock SNI 现在验证 `ToolTip` 包含 title“景”和
  description“点击恢复窗口”，并验证 `IconName=libliui-jing`、`IconPixmap`
  非空；
- mock `org.freedesktop.Notifications` 记录 `Notify`；测试会在首次用户
  隐藏到托盘后断言 app_icon=`libliui-jing`、summary=`景仍在后台运行`、
  body=`点击托盘图标恢复窗口`；
- Agent 回合进行中托盘“退出”的二次确认由 B-495 实现；首次点击改成
  “确认退出”，回合结束由 turn_finished 清除确认状态，不自动退出；
- 手动 KDE 探针（隔离实例、真实 watcher、假模型阻塞当前回合）验证：点击
  “退出”后菜单 label 变为“确认退出”且进程仍存活；再次点击后正常退出；
- 2026-12-19 实测 `tray.*` 与 `jing.desktop_control` 通过，完整
  `jing.*` / `tray.*` 25 项通过；文档链接检查通过。

## 87. 桌面自动能力探测与缓存（B-496，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(desktop\.|jing\.desktop_control$)' --output-on-failure
```

- `libliui_desktop_probe_capabilities_json` 只读探测 portal/KWin，不弹
  session 授权；真实会话手动验证报告含 KWin 6.8.4、ScreenCast 6、
  RemoteDesktop 2、EIS/PipeWire 协议标志、DMA implemented=false，第二次
  调用 `cache.hit=true`（TTL 300000ms）；
- `jing.desktop_control` 在授权 READY 后断言 World
  `jing.desktop.capabilities` 存在且内容是 schema=1、机制列表非空、
  `implementation.capture/input=true`、`dma_buf=false`（B-499 后）、缓存命中；
- `desktop.portal_*` 既有授权/取消/部分/关闭测试、`desktop.abi_*` 与
  `jing.desktop_control` 全部通过；
- 2026-12-19 实测 7 个 `desktop.*` / `jing.desktop_control` 测试通过；
  ABI header inventory 与文档链接检查通过。

## 88. Agency 桌面 observe/input 来源（B-498，2026-12-19）

```sh
cmake --build build --target libliui_agency libliui_agency_world_test libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(agency\.|jing\.agency$|jing\.desktop_control$)$' --output-on-failure
```

- 协议新增 `observe.desktop` 与 `input.desktop`，分别使用 observe/input
  capability；`test_agency.cpp` 验证 provider 挂接、无 provider 报错、
  desktop observe 返回 provider 对象、desktop input 转发给 provider；
- 景 World 挂接 desktop observe/input provider，转发到
  `libliui_desktop` 的 latest-frame 和 EIS 输入；真实 portal/EIS 数据
  面验收尚未进行；
- ABI 追加 `libliui_agency_world_set_desktop_observe_handler` /
  `libliui_agency_world_set_desktop_input_handler`，快照通过；
- 2026-12-19 实测 13 个 agency/jing 相关测试通过；`implementation.capture`
  与 `implementation.input` 随后在 B-499 翻转。

## 89. 数据面运行期 readiness 与 implementation 翻转（B-499，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(desktop\.|jing\.desktop_control$|jing\.agent$|jing\.agency$)' --output-on-failure
```

- `libliui_desktop_session_data_plane_capabilities` 按首帧到达/EIS 设备
  resume 报告运行期 readiness；景 status 的
  `data_plane`/`ready`/`capabilities`/`capture_ready`/`input_ready` 改为
  实时值；能力报告 `implementation.capture/input=true`、DMA=false；
- `jing.desktop_control` 的 mock portal 不会真正出帧/恢复 EIS 设备，因此
  运行期 readiness 仍为 unavailable/false；World
  `jing.desktop.capabilities` 断言 implementation capture/input=true、
  dma_buf=false 且缓存命中；
- 2026-12-19 实测 9 个 desktop/jing 相关测试通过；真实 KWin/EIS 手动验收
  仍是后续验证项。

## 90. P2 触摸输入（B-500，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(desktop\.|jing\.desktop_control$|jing\.agency$)' --output-on-failure
```

- 新增 `libliui_desktop_session_touch(id,x,y,down/move/up/cancel)`；
  libei touch 对象按 id 维护，设备暂停/移除和 session 关闭时释放；
  readiness 包含 touch 设备；
- 景 `input.desktop` 接受 `type=touch` 事件并转发到该 API；
- desktop ABI 快照已更新；2026-12-19 实测 8 个 desktop/jing 相关测试
  通过；真实 EIS 触摸注入验收仍待后续。

## 92. 多模态接口预留（B-502，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(desktop\.|jing\.desktop_control$)' --output-on-failure
```

- `jing.desktop_control` 断言能力报告包含 `modalities.video=true`、
  `modalities.audio=false`、`transports.cpu=true`、`transports.dma_buf=false`；
  报告新增保留机制 `pipewire_audio`（false/false）；
- `observe.desktop` 输出在旧顶层帧字段外增加 `media` 描述，当前
  `kind=video`、`transport=cpu`、`inline_base64=true`；可选 `kind` 仅
  接受 video；
- 内部 `agent_media.hpp` / `AgentSettings.model_media` /
  `media_encoder` 当前未注入请求，文本 Agent 行为不变；不引入 ChatGPT
  或 OpenAI 专有字段。

## 93. ScreenCast 捕获格式协商修复（B-503，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(desktop\.|jing\.desktop_control$)' --output-on-failure
```

- 真实 KWin 验收报告（`/home/wrz/jing/desktop-control-verification-2026-12-19.md`）
  确认 EIS 输入端到端可用，捕获失败为 `no more input formats`；
- 对照 WebRTC ScreenCast 实现，修复为：`pw_stream_new(core)` 使用 portal
  remote core；格式枚举 BGRA/RGBA/BGRx/RGBx；尺寸使用 choice range
  1x1..UINT32_MAX；format 后更新 Buffers（MemFd/MemPtr）；
- 2026-12-19 实测 8 个 desktop/jing 测试通过；真实 KWin 捕获复验尚未执行。

## 94. 大帧 artifact 与 Agency 输出上限（B-504，2026-12-19）

```sh
cmake --build build --target libliui_agency libliui_agency_server_fixture libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(agency\.server$|agency\.server_poll$|jing\.desktop_control$|jing\.agency$|jing\.agent$|desktop\.)' \
  --output-on-failure
```

- 第二轮真实报告确认捕获/输入数据面可用，但 2560x1440 内联 base64
  约 19.7 MiB 超过 Agency 4 MiB 输出上限并导致静默断连；
- `observe.desktop` 现在支持 `transport=auto|inline|artifact`；auto 在
  base64 >2 MiB 时存储原始 BGRA8 artifact，返回 `media.transport=artifact`
  与 `artifact_id`，不返回 `image_base64`；读取走 `command artifact.read`
  （需 command capability，建议每次 ≤1 MiB）；
- Agency server 超大响应现返回 `-32002 response exceeds server output limit`
  并保持连接；`agency_server_fixture` 注册 5 MiB provider，两种 server
  测试都验证该错误后可继续请求；
- 2026-12-19 实测 20 个相关测试通过；真实桌面大帧 artifact 读取仍需复验。

## 95. 第三轮 artifact 收尾（B-505，2026-12-19）

```sh
cmake --build build --target libliui_agency libliui_agency_server_fixture libliui_agency_world_test libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(core\.agency_world$|agency\.server$|agency\.server_poll$|jing\.sessions$|jing\.desktop_control$|jing\.agency$|desktop\.)' \
  --output-on-failure
```

- 第三轮真实报告确认：`observe.desktop` 大帧默认 artifact、`artifact.read`
  分 15 段读回、像素与 Spectacle 截图逐像素一致、inline 大帧显式拒绝、
  `-32002` 后连接保持；输入与状态无回归；
- 能力报告 `transports.artifact=true`，与运行时一致；
- provider 的 `INVALID_ARGUMENT` 在 `observe.desktop` 映射为 `-32602`；
  `test_agency.cpp` 增加该映射断言；
- `SessionStore::delete_artifact` 删除 DB 行与 hot/cold blob；景只保留最近
  2 个 frame artifact；`jing.sessions` 覆盖删除与二进制往返；
- 2026-12-19 实测 13 个相关测试通过。

## 96. 持久 frame artifact 保留（B-506，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.sessions$' --output-on-failure
```

- 第四轮报告发现只保留 2 帧的队列在重启后清空，旧状态目录累积到 4 帧
  约 58 MB；
- `SessionStore::retain_artifacts(media_type, keep)` 按 media_type 查询、
  按 created_at/rowid 保留最新 N 条并删除其余 DB 行与 hot/cold blob；
- 景启动时和每次 observe 保存后都将 `image/bgra8` 裁剪到 2 帧；
  `jing.sessions` 覆盖保留/删除语义；
- 2026-12-19 实测 `jing.sessions` 通过；跨重启真实复验待下一轮报告。

## 97. 持久保留硬化（B-508，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.sessions$' --output-on-failure
```

- 第五轮真实报告确认跨重启裁剪通过，并指出保留顺序依赖
  `created_at` wall clock、多客户端并发未覆盖；
- `retain_artifacts` 的排序改为 `rowid DESC`；景用 App 级互斥锁串行化
  frame artifact 的 `put_artifact` 与 `retain_artifacts`；
- `jing.sessions` 继续覆盖最近 2 条保留与删除路径；并发 observe 的真实
  多客户端场景仍依赖人工/后续验证。

## 98. Portal host app 注册（B-509，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^desktop\.' --output-on-failure
```

- 第六轮报告确认只安装 `libliui-jing.desktop` 时 KDE 对话框仍显示
  “地铁：最后的曙光 重制版”，因为 portal 的 host app id 为空；
- 新增 `libliui_desktop` 在 session bus 连接上、首次 portal 请求前调用
  `org.freedesktop.host.portal.Registry.Register("libliui-jing", {})`；
- mock portal 注册 Registry 接口并断言调用与 app_id；真实 D-Bus 探针
  已验证 `Register` 返回成功；
- 2026-12-19 实测 7 个 desktop 测试通过；真实 portal 对话框显示“景”
  仍需人工复验。

## 99. 帧编码与缩放预览（B-510，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_desktop_encode_test libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(desktop\.|jing\.sessions$|jing\.desktop_control$|jing\.agency$)' --output-on-failure
```

- `libliui_desktop` 新 API：`libliui_desktop_frame_encode`、
  `libliui_desktop_encode_bgra8`、`libliui_desktop_encoded_image_free`，
  支持 PNG/JPEG 与 `max_width`/`max_height` 等比 box 降采样；
- `desktop.encode` 用合成 BGRA8 验证 PNG 缩放 2x2、像素方向、JPEG 头部
  尺寸和非法 stride 拒绝；
- `observe.desktop` 支持 `encoding`/`max_width`/`max_height`/`quality`；
  编码结果走既有 2 MiB inline/artifact 阈值；frame artifact 保留预算
  按 bgra8/png/jpeg 共享最近 2 帧；
- `jing.sessions` 增加跨编码类型共享保留预算断言；
- 2026-12-19 实测 23 个 desktop/jing 相关测试通过；真实 KWin 编码预览与
  JPEG 画质仍需人工验收。

## 100. 内置 OCR（B-511，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_desktop_ocr_test libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^desktop\.ocr$' --output-on-failure
```

- `libliui_desktop` 新增 `libliui_desktop_frame_ocr` /
  `libliui_desktop_ocr_bgra8`（Tesseract C API，BGRA8→RGB；语言串
  `chi_sim+eng`，NULL 默认 `eng`；返回 malloc UTF-8，string_free 释放）；
- `desktop.ocr` 使用 `tests/desktop/ocr-hello.png` 真实字体图片断言识别
  HELLO，并覆盖空白图、零宽、短 stride、空输出指针；
- `observe.desktop` 支持 `ocr`/`ocr_languages`，返回 `ocr_text`；
- 2026-12-19 实测 OCR 测试通过；真实屏幕 OCR 与中文语言质量仍需人工验收。

## 101. KWin 窗口枚举/激活与逻辑几何（B-512，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
```

- `libliui_desktop_windows_json` 通过 KWin scripting 返回 `desktop`、
  `screens[]`/`active_output`（含 `device_pixel_ratio`）、
  `active_window_id` 和窗口 UUID/标题/状态/frame/client/buffer 几何；
- `libliui_desktop_activate_window_json` 通过同一 bridge 激活目标窗口；
  景暴露 `desktop.windows` / `desktop.activate_window` World 命令；
- 2026-12-19 真实 KWin 探针验证：当前桌面/输出逻辑几何
  `1707x960`、DPR `1.5`、活动窗口 UUID、窗口 UUID 和几何；激活当前活动
  窗口返回 `ok=true` 并清理临时脚本；
- 窗口枚举/激活依赖本机 KWin scripting，不加入跨环境 CI；对普通应用窗口
  的实际激活仍需人工验证。

## 102. 高层键盘/文本输入（B-513，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_desktop_keys_test libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^desktop\.keys$' --output-on-failure
```

- `libliui_desktop_keycode_from_name`/`session_key`/`session_keycombo`/
  `session_text` 已加入；`desktop.keys` 验证键名/别名/null 输入；
- ASCII 文本走 US 布局与自动 Shift；该旧记录中的 clipboard 模式经
  Klipper D-Bus `setClipboardContents` + Ctrl+V 插入任意 UTF-8（B-767
  已禁用该路径并改为 EIS text，见 §346）；
- `input.desktop` 支持 `key`/`keycombo`/`text` 高层事件，保留原 keycode；
- 2026-12-19 实测过 Klipper 可用、真实剪贴板读写；B-767 后该路径不再
  作为文本输入入口。真实 KWrite 中文插入与 `keycombo` 端到端仍需人工
  验收，不加入 CI。

## 103. 内部 Agent 桌面工具循环（B-514，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.agent$' --output-on-failure
```

- Agent 增加 `desktop_windows`、`desktop_activate_window`、
  `desktop_observe`、`desktop_input` 工具与 App 回调；
- `desktop_observe` 默认 JPEG 1280x720 预览、强制 artifact、默认 OCR；
  返回 `ocr_text`、媒体元数据和 `artifact_id`，并剥离 `image_base64`；
- `jing.agent` 用假模型依次触发四个工具，确认回调各执行一次且结果回到
  模型上下文；
- 2026-12-19 实测 `jing.agent` 通过；真实内部 Agent 模型驱动 KWrite/中文
  的端到端仍需人工验证，不加入 CI。

## 104. Agent UTF-8 工具输出容错（B-515，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.agent$' --output-on-failure
```

- 真实会话在 `tail -c 6000` 截断中文 Markdown 时得到首字节 `0xB9` 的
  非法 UTF-8；该 shell 结果进入 Agent history 后，`context_history` 的
  `message.dump()` 抛 `json.exception.type_error.316`，回合停止并可复现
  于后续“继续”；
- 修复：工具/shell 输出、事件文本、用户/排队消息和 `set_history` 清洗
  UTF-8；上下文估算、摘要和模型请求使用 replace 错误处理；
- `jing.agent` 新增 `printf '\\271'` 非法 shell 字节和脏 history 恢复
  断言；
- 2026-12-19 实测 `jing.agent` 通过；真实主景重启后的“继续”恢复仍需
  人工确认。

## 105. 键码映射与 keycombo 保存修复（B-516，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_desktop_keys_test libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^desktop\.keys$' --output-on-failure
```

- r7 报告唯一失败项为 `keycombo ctrl+s` accepted 但 KWrite 文件未保存；
- 根因是 Linux keycode 非字母连续，旧实现 `KEY_A + offset` /
  `KEY_0 + offset` 让 `s` 实际发送 KEY_B，ASCII text 也产生乱码；
- 改为显式字母/数字 keycode 表；EIS 同批事件使用严格递增时间戳并在
  事件间留 2ms；
- 真实隔离景 + 真实 portal + KWrite 手动脚本验证：`keycombo save test 123`
  ASCII 文本后发送 `keycombo ctrl+s`，文件落盘 23 字节且内容正确；
- 2026-12-19 实测 `desktop.keys` 通过；人工 keycombo 测试脚本在 `/tmp/jing-keycombo-test/`，不入 CI。

## 106. 内部 Agent 工具 schema 裁剪（B-517，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.agent$' --output-on-failure
```

- `AgentSettings::tool_filter` 按工具名过滤；景的宿主策略按当前消息、
  最近工具名（只对“继续”类回合生效）、桌面授权状态裁剪桌面/备份/工具
  创建/进程/文件监控/shell 交互工具；未授权桌面只保留
  `desktop_control_status`；
- `jing.agent` 新增过滤断言：被过滤工具不出现在请求工具数组里；
- 2026-12-19 真实隔离景 + 本地 fake model 测得：
  - 普通“你好”：50→23 个工具，schema 30,921→14,351 字符；
  - 备份请求（授权前）：31 个工具、19,436 字符；
  - 含 6 个桌面工具的桌面组测量：29 个工具、19,186 字符；当前未授权时
    桌面组被隐藏，仍为 23 个工具；
- 后续加入历史/记忆工具懒加载（B-523）后，同一普通消息为 17 工具、
  9,232 字符；备份请求为 25 工具、14,317 字符。
- 本轮只裁剪 schema，不改变工具实现和返回结构。

## 107. OCR 结果缓存（B-518，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
```

- `observe.desktop` 的 OCR 结果按桌面会话 generation + 原始帧内容 hash +
  原始尺寸 + `ocr_languages` 缓存，最多 8 条；会话启动/关闭清空；
- 成功命中时跳过 Tesseract，响应增加 `ocr_cache_hit=true`；不缓存失败；
- 2026-12-19 真实隔离景 + 真实 portal + 静态桌面：
  - 首次 OCR：2.354 秒，`ocr_cache_hit=false`，418 字符；
  - 第二次：0.046 秒，`ocr_cache_hit=true`，418 字符；
- 同一轮复测帧变更（B-519）：首次 `frame_changed=true`、hash
  `28ac612651200827`；第二次 `frame_changed=false`、hash 一致；真实
  KWrite `keycombo ctrl+s` 仍落盘 23 字节；
- 同时复验修复后的真实 KWrite `keycombo ctrl+s` 保存：23 字节内容正确；
- 人工测试脚本在 `/tmp/jing-keycombo-test/`，不入 CI。

## 108. 工具结果摘要与引用化（B-520，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.agent$' --output-on-failure
```

- `AgentSettings.tool_result_preview` 将模型历史中的大型工具结果替换为
  `truncated`、`artifact_id`、`preview`、`full_chars` 和 tool 名的 JSON；
  完整结果仍发送到 UI 的 tool_result 事件并进入会话日志；
- 景的宿主只对超过 8 KiB 的结果写 `text/plain` artifact；
  写入失败时保留原始完整结果，不因引用化丢数据；
- `jing.agent` 新增断言：preview 回调收到工具名和完整结果，模型只看到
  preview/引用；
- 2026-12-19 真实隔离景 + 本地 fake model：`fs_list` 产生 74,779 字符
  结果，模型历史只收到 2,374 字符的 preview/引用；artifact 元数据为
  `text/plain`；完整 tool_result 事件仍保存；B-532 起相同文本 artifact
  按内容 hash 复用，preview 与完整事件共享同一个 artifact，不再重复存储。

## 109. 本地资源与缓存度量（B-521，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
```

- `memory_status` 的 `local` 字段包含：
  - L2 OCR 缓存 entries/capacity/hits/misses；
  - 帧 changed/unchanged 计数；
  - 工具结果 previews/chars_saved；
  - RAM 总量/可用量、CPU 线程与各级缓存；
  - ROCm device/runtime/available、NPU device/OpenVINO/available，
    `cpu_fallback=true`、`semantic_backend=false`；
- 2026-12-19 真实隔离景 + 本地 fake model 调用 `memory_status`：
  - CPU 探测到 L1d 48 KiB、L1i 64 KiB、L2 3 MiB、L3 36 MiB（每核视图），
    24 线程；
  - RAM total 33,076,342,784 字节，available 22,692,872,192 字节；
  - ROCm device/runtime/available 均为 true；
  - NPU device=true、OpenVINO runtime=false、available=false；
  - 当前只探测，未声明语义计算已接入。

## 110. 本机校验优先（B-522，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.agent$|jing\.desktop_control$)' --output-on-failure
```

- `fs_write` 返回 `written` 后附带同 handle 的 `stat`；
  `fs_truncate` 和 `fs_sync` 同样附带 `stat`；
- 系统提示要求直接使用 shell exit_code、文件 stat、窗口 active 状态
  做本机验证，不用 `accepted=true` 代替验证，不为同一结果重复增加模型回合；
- 2026-12-19 构建通过，相关测试通过；这是减少“保存/激活后确认”回合的
  行为与结果字段改动，不改变文件写入或窗口激活语义。

## 111. 历史工具懒加载与 OCR 缓存预算（B-523/B-524，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
```

- 历史/记忆/日志工具在普通消息中不暴露，当前消息含“之前/上次/历史/
  记忆/会话/日志/操作记录/session/memory/journal”等词，或继续回合最近
  使用过时暴露；`artifact_read`/`memory_status` 始终保留；
- 真实隔离景 + 本地 fake model 测量：普通消息 17 工具/9,232 字符，
  备份消息 25 工具/14,317 字符；
- OCR 缓存增加 1 MiB 文本字节上限，与 8 条上限共同淘汰最旧条目；
  `memory_status.local.cache.l2.ocr` 报告 entries/bytes/limit_bytes；
- 2026-12-19 构建与相关测试通过。

## 112. SQLite L3 页缓存（B-525，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
```

- 热库连接在 `SessionStore::open()` 设置：
  - `PRAGMA cache_size=-65536`：64 MiB SQLite page cache；
  - `PRAGMA mmap_size=268435456`：256 MiB mmap；
- `StorageStats`/`memory_status.database` 实际查询并报告：
  - `sqlite_cache_bytes=67108864`
  - `sqlite_mmap_bytes=268435456`
- 2026-12-19 真实隔离景 + fake model 调用 `memory_status` 验证上述字段；
- 本轮只调热库连接；归档 SQLite 连接未调；没有做跨缓存命中率的
  A/B 延迟测试，不声称性能倍数。

## 113. 工具 schema 文本压缩（B-526，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
```

- 压缩 shell、desktop_control_status、desktop_observe、desktop_input、
  desktop_hide/restore 等工具的描述和参数说明；
- 不删除工具、参数、字段或约束；
- 真实隔离景 + fake model 测得核心 17 工具 schema：
  9,232→8,537 字符；
- 该测量不包含未授权桌面组、历史工具组和备份工具组。

## 115. 帧 hash 的 XXH3/AVX2 加速（B-528，2026-12-19）

```sh
cmake -S . -B build
cmake --build build --target libliui_jing libliui_desktop -j 4
```

- CMake 可选查找 `libxxhash`；找到时定义 `JING_HAVE_XXHASH=1` 并链接；
  缺失时保留 FNV-1a 回退；
- `frame_hash` 仍输出 16 位十六进制，语义仍是本地内容键；
- `/tmp/hashbench` 对 2560x1440 BGRA（14.7MB）测得：
  - FNV-1a：15.045 ms/帧；
  - XXH3_64bits：0.205 ms/帧；
- 编码/OCR 测试通过；手写 AVX2 像素转换微基准没有明显收益
  （约 2.43 vs 2.49 ms/帧），已不保留该额外实现；
- 2026-12-19 构建与相关测试通过。

## 114. 核心工具 schema 二次压缩（B-527，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
```

- 进一步精简 fs/web/job/memory 核心工具的描述和参数说明；
- 不删除工具、参数、必填项或约束；
- 真实隔离景 + fake model 测得核心 17 工具 schema：
  8,537→7,077 字符；
- 该测量不包含未授权桌面组、历史工具组和备份工具组。

## 116. 桌面预览缩放优化（B-529，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
```

- 源尺寸能被目标尺寸整除时，使用固定整数倍 box 快路径；块平均数为
  2 的幂时用移位，其他情况保留除法；
- 非整除比例预计算 x/y 边界，避免每个目标像素重复做整数除法；
- 真实 2560x1440 BGRA 编码基准（本机，10 次平均）：
  - JPEG 1280x720：42.52→38.49 ms；
  - PNG 1280x720：94.90→89.95 ms；
  - full 尺寸结果不受影响；
- 独立 2x2 box 缩放微基准：24.46→6.77 ms；
- `desktop.encode`/`desktop.ocr`/`jing.desktop_control` 测试通过；
- 输出 box filter 语义未改变。

## 117. base64 padding 修复与快路径（B-530，2026-12-19）

```sh
cmake -S . -B build
cmake --build build --target libliui_jing_base64_test libliui_jing libliui_unixd -j 4
ctest --test-dir build -R '^jing\.base64$' --output-on-failure
```

- 标准向量覆盖空串、1/2/3 字节余数以及 `fo`/`foo`/`foob`/`fooba`/`foobar`
  和 0xff 字节；
- 修复前多个实现（main/agent/session_recall/unixd）在输入余 2 字节时
  输出 5 个字符（多一个 `=`）；单元测试可捕获；
- 当时 `examples/jing/base64.hpp`（B-539 已迁到
  `src/core/detail/core/base64.hpp`）用预分配字符串和直接索引写入替代 push_back；
  1MiB 基准约 6.95→2.69ms；
- `jing.base64` 通过；`jing.agent`、`jing.agency`、桌面/UNIX 相关测试通过；
- 该修复改变了 artifact/图像/远端 shell 的 base64 编码输出，属于正确性修复，
  不是只做性能优化。

## 118. PNG 预览快速压缩（B-531，2026-12-19）

```sh
cmake --build build --target libliui_desktop libliui_jing -j 4
```

- `scale_bgra_to_rgba` 产生缩小预览时，`encode_png` 设置
  `PNG_IMAGE_FLAG_FAST`；源尺寸与目标尺寸完全相同则保持默认压缩；
- 本机 2560x1440 BGRA→PNG 1280x720 合成图基准：
  - 时间 89.95→36.83 ms；
  - 字节 5,393→27,750；
- 完整 PNG 不受影响；`desktop.encode`/`desktop.ocr` 测试通过；
- 这是速度/文件大小取舍，仅用于预览，不改变解码后的像素语义。

## 119. 文本 artifact 内容去重（B-532，2026-12-19）

```sh
cmake -S . -B build
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.sessions$|jing\.agent$)' --output-on-failure
```

- `artifacts` 新增 `content_hash` 与索引；旧库自动迁移；
- `put_artifact` 只对 `text/*` 计算 128 位内容 hash，同内容/媒体类型/
  大小时复用已有 artifact ID 和 blob；
- 工具结果 preview 使用 `text/plain`，与后续完整 tool_result 事件复用
  同一个 artifact；
- 真实隔离景 + fake model 的 `fs_list` 大结果用例：
  - 修复前：`text/plain` artifact 2 个；
  - 修复后：`text/plain` artifact 1 个，事件与模型引用同一 ID；
- session_store 新增相同文本 artifact 复用断言；相关测试通过。

## 120. 工具策略缓存（B-533，2026-12-19）

```sh
cmake --build build --target libliui_jing -j 4
```

- `agent_tool_allowed` 按 `Agent::history` 大小/数据指针和桌面授权状态
  缓存工具组策略；
- 同一次模型请求里 50 个工具的过滤复用同一份历史扫描结果；
- 真实隔离景 + fake model 复测：
  - 普通消息 17 工具/7,077 字符；
  - 备份消息 25 工具/12,162 字符；
- 工具分组语义不变；本轮未做单次过滤的微秒级基准，只确认结果和
  请求构建通过。

## 121. 静态内置工具目录（B-534，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^jing\.agent$' --output-on-failure
```

- `tools_description()` 改为首次调用时构建静态 JSON 目录；
- `run_turn_impl` 先按过滤结果决定工具，只把允许项复制进请求数组，
  不再每步构造并深拷贝完整 50 工具目录；
- 真实隔离景 + fake model 请求仍为普通消息 17 工具/7,077 字符；
- `jing.agent` 通过；本轮没有单独的微秒级基准，只确认行为与数量不变。

## 122. base64 剩余编码路径（B-535，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_backup_helper libliui_unix libliui_unixd -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.base64$|jing\.agent$|jing\.sessions$|jing\.agency_remote$|jing\.backup$|jing\.backup_helper$)' --output-on-failure
```

- `backup_agent.cpp` 使用共享 base64 快路径（B-539 后位于
  `src/core/detail/core/base64.hpp`）；
- `src/unix/client.cpp` 从 push_back+reserve 改为预分配直接索引写入，
  正确保留余 1/2 字节的 padding；
- 预期是 B-530 同样的约 2.6 倍编码提升，但未单独重跑 1MiB 基准；
- 6 个相关测试通过。

## 123. Agent 事件移动语义（B-536，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.agent$|jing\.agency$|jing\.desktop_control$|jing\.sessions$|jing\.base64$)' --output-on-failure
```

- `EventFn` 由 `void(const AgentEvent&)` 改为 `void(AgentEvent)`；
- 景 App 的事件回调和模型 delta 回调把事件 move 进 `QueuedEvent`；
- `Agent::emit` 对已经过 `ensure_utf8` 的文本使用 `ensure_utf8_owned`，
  有效 UTF-8 时不再复制；
- 工具结果在历史写入后 move 进 tool_result 事件；
- 5 个相关测试通过；本轮主要验证行为和编译，没有单独复制次数基准。

## 124. base64 解码快路径（B-537，2026-12-19）

```sh
cmake --build build --target libliui_jing_base64_test libliui_jing -j 4
ctest --test-dir build -R '^jing\.base64$' --output-on-failure
```

- 共享 `base64` 头（B-539 后为 `src/core/detail/core/base64.hpp`）新增
  `base64_decode_fast`（现在名为 `decode`）：
  - 按输入长度预分配输出，直接索引写入；
  - 校验输入长度、字符值、padding 位置和 `=` 形式；
  - 拒绝 padding 出现在非最后一组或前两位的情况；
- main/agent 的旧解码实现改用该函数；
- 1MiB 随机数据经 base64 编码后的解码基准：
  - 旧 push_back：21.61 ms；
  - 新预分配：3.69 ms；
- `jing.base64` 覆盖编码/解码标准向量和 malformed padding；本次测试通过。

## 125. unix 侧 base64 解码快路径（B-538，2026-12-19）

```sh
cmake --build build --target libliui_unix libliui_unixd libliui_jing -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(unix\.|jing\.agency_remote$|jing\.agency$)' --output-on-failure
```

- `src/unix/client.cpp` 解码改为预分配 + 直接索引，并拒绝非末尾 padding；
- `src/unixd/main.cpp` 的流式解码先预分配上限，合法输入解码后缩到实际长度；
- 远端 shell 的 stdout/stderr、base64 数据响应验证通过；
- `unix.shell`、`unix.abi_symbols`、`unix.abi_headers`、`jing.agency`、
  `jing.agency_remote` 5 个测试通过；
- 本轮没有单独重跑 1MiB unix 解码基准。

## 126. 全局 base64 共享（B-539，2026-12-19）

```sh
cmake -S . -B build
cmake --build build --target libliui_jing libliui_unix libliui_unixd \
  libliui_jing_base64_test libliui_jing_agent_test libliui_jing_session_test \
  libliui_jing_backup_agent_test libliui_jing_job_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.base64$|jing\.agent$|jing\.sessions$|jing\.agency$|jing\.agency_remote$|jing\.backup_agent$|jing\.jobs$|unix\.|desktop\.)' --output-on-failure
```

- 共享实现移到 `src/core/detail/core/base64.hpp`，命名空间
  `libliui::base64`；
- 提供标准编码、严格标准解码、无 padding 的 base64url 编码；
- 景、unix client、unixd、media oauth、agency-window-render 改用；
- `examples/jing/base64.hpp` 删除；
- `tests/jing/base64_test.cpp` 更新到共享头，并增加 base64url 标准向量；
- 20 个相关测试通过；在启用 media/net/oauth 的临时构建中，
  `media.core`、`media.oauth`、`media.oauth.abi_symbols`、
  `media.oauth.abi_headers`、`media.abi_symbols`、`media.abi_headers`
  6 个测试也通过（2026-12-19 补跑）。

## 127. 共享 artifact 删除保护（B-540，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.sessions$|jing\.agent$)' --output-on-failure
```

- `delete_artifact` 删除前查询 `events` 与 `archived_events` 的
  `artifact_id` 引用；
- 有引用时返回 false 并保留 blob，未引用时保持原删除行为；
- session_store 测试断言：事件引用的 artifact 删除失败且仍可读取；
- `jing.sessions`、`jing.agent` 通过。

## 138. World 投影覆盖清单检查（B-551，2026-12-19）

```sh
python3 scripts/check-world-coverage.py
```

- 读取 [`WORLD-COVERAGE.json`](WORLD-COVERAGE.json)，检查参考应用源文件中的
  projection/host/input/time/render 接线 marker、命令名和 CTest 测试名；
- 覆盖 Notepad、UI preview、Qimen、Canvas acceptance、Jing 与
  agency-window-render；
- 仅做静态接线检查，不启动应用，不代替 `ui_agency.*`、`qimen.agency`/`qimen.atspi`、
  `jing.agency`、`acceptance.*` 等运行时验收；
- 同一检查已加入 `scripts/ci.sh` 的 docs 阶段。

## 133. artifact 引用边界审计（B-546，2026-12-19）

- 强引用：`events.artifact_id` 与 `archived_events.artifact_id`；
  `delete_artifact` 遇到任一引用即拒绝删除（B-540 测试覆盖）。
- 桌面帧引用：`image/bgra8`、`image/png`、`image/jpeg` 共享
  “最近 2 帧”预算（B-505/B-506/B-508）；旧帧 blob 被裁剪后，历史事件
  JSON 里的 frame id 可能不可读，这是有界缓存的预期语义，不改成永久保留。
- 文本 artifact：事件引用时持久保留；B-532 去重后多个事件可共享同一 blob。
- 审计未发现需要在当前阶段修改契约的新增强引用；调用方看到旧 frame id
  时应重新 `observe.desktop`，而不是假定 artifact 永久存在。

## 134. 本地底层优化回归流程（2026-12-19）

本次优化涉及 base64、artifact、image 和桌面编码，回归分两层：

```sh
# 1. 受影响预设的构建与 CTest（Debug/可选模块/ABI）
LIBLIUI_CI_PRESETS="dev jing image image-static media media-static" \
  LIBLIUI_CI_JOBS=4 bash scripts/ci.sh

# 2. Release 本地优化基准
bash scripts/bench-local.sh
```

- `bench-local` 预设为 Release，继承 `jing` 并启用 image；
- `tests/benchmark/local_opt_bench.cpp` 链接 desktop、image、
  SessionStore 和共享 core detail base64；
- 基准覆盖：
  - base64 1MiB 编码/解码；
  - 2560x1440 合成帧的 JPEG/PNG 预览与完整编码；
  - 1024x1024 PNG image 编解码；
  - 1MiB 文本 artifact 首次写入、去重和读取；
- 基线数据与运行环境记录在
  [`PERFORMANCE.md`](PERFORMANCE.md)；
- 基准脚本默认用 `taskset` 绑到 CPU 0；没有 `taskset` 时直接运行；
- `test_tools.py` 一类真实 Agent 请求测量仍由集成测试/人工脚本负责，
  这个 Release 基准不启动模型或桌面会话。

2026-12-19 运行结果：

- `dev`：115/115；
- `jing`：115/115；
- `image`：77/77；
- `image-static`：94/94；
- `media`：129/129；
- `media-static`：162/162；
- 文档与空白检查通过；本地 Release 基准结果见
  [`PERFORMANCE.md`](PERFORMANCE.md)。

## 135. PNG 单遍内存编码（B-547，2026-12-19）

```sh
bash scripts/bench-local.sh
ctest --test-dir build-bench-local \
  -R '^(image\.(c|cpp|abi_symbols|abi_headers)|desktop\.encode)$' \
  --output-on-failure
```

- 新增共享辅助 `src/core/detail/core/png.hpp`；
- 使用 PNG/zlib 压缩上界直接分配并写入，不再先用
  `png_image_write_to_memory(NULL)` 做一遍完整压缩；
- 上界不足时按 libpng 返回的所需大小重试一次；
- 基准结果：
  - `image.png_encode_1024`：104.60→54.45ms；
  - `desktop.png_preview_1280`：15.95→12.98ms；
  - `desktop.png_full`：260.52→131.90ms；
  - JPEG、base64、image decode 基本不变；
- image 的 c/cpp/ABI 测试和 desktop.encode 通过；
- 1024x1024 的 image benchmark 仍是合成数据，真实图片端到端验证留待后续。

## 136. PNG 完整尺寸 compression level 4（B-548，2026-12-19）

```sh
bash scripts/bench-local.sh
ctest --test-dir build-bench-local \
  -R '^(image\.(c|cpp|abi_symbols|abi_headers)|desktop\.encode)$' \
  --output-on-failure
```

- `src/core/detail/core/png.hpp` 增加 libpng 完整写入路径，使用
  `png_set_compression_level(png, 4)`；非预览 PNG 走此路径；
- 预览 PNG 继续走简化 API 的 `PNG_IMAGE_FLAG_FAST`；
- 基准结果：
  - `image.png_encode_1024`：54.45→47.28ms；
  - `desktop.png_full`：131.90→129.91ms；
  - `desktop.png_preview_1280`：12.98→12.93ms（基本不变）；
- 合成 1024x1024 图的 PNG microbench 大小约 342,156→349,566 字节
  （约 +2.2%）；这是压缩级别带来的速度/体积取舍；
- image 的 c/cpp/ABI 测试和 desktop.encode 通过。

## 137. PNG 完整尺寸 Sub 过滤器（B-549，2026-12-19）

```sh
bash scripts/bench-local.sh
ctest --test-dir build-bench-local \
  -R '^(image\.(c|cpp|abi_symbols|abi_headers)|desktop\.encode)$' \
  --output-on-failure
```

- 共享完整 PNG 写入路径设置 `PNG_FILTER_SUB`，仍使用 level 4；
- 合成 Release 基准：
  - `image.png_encode_1024`：47.28→15.23ms；
  - `desktop.png_full`：129.91→9.19ms；
  - image decode：15.47→6.53ms；
- 真实截图用同一 libpng 写入器（level 4，只切换过滤器）对比：
  - 1547x1207：302.92→86.35ms，541,441→581,270 字节；
  - 2560x1440：218.70→84.61ms，2,086,365→1,985,662 字节；
  - 2560x1440 复杂图：341.92→183.59ms，4,946,238→5,062,967 字节；
- 过滤器对体积的影响随图片内容变化（-4.8%~+7.4%），因此仍需真实图片
  样本做后续验证；预览 fast 路径不变。

## 132. artifact hash 新旧兼容（B-545，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.sessions$|jing\.agent$)' --output-on-failure
```

- 新 XXH3 `content_hash` 使用 `xxh3:<hex>`，FNV 回退仍是无前缀 hex；
- `put_artifact` 对 text artifact 依次尝试：
  1. 当前格式；
  2. B-544 的未加前缀 XXH3；
  3. B-532 的裸 FNV-1a-128；
- 旧 FNV 行可直接复用；测试手动插入一个带裸 FNV hash 和 blob 的
  legacy artifact，`put_artifact` 返回同一个 id；
- `jing.sessions`、`jing.agent` 通过。

## 128. base64 测试迁到 core（B-541，2026-12-19）

```sh
cmake -S . -B build
cmake --build build --target libliui_core_base64_test -j 4
ctest --test-dir build -R '^core\.base64$' --output-on-failure
```

- `tests/jing/base64_test.cpp` 移到 `tests/core/base64_test.cpp`；
- 目标改为 `libliui_core_base64_test`，测试名改为 `core.base64`；
- 之前的 `jing.base64` 名称只保留在历史记录中，当前只使用 core 测试；
- 标准 base64 编码/解码和 base64url 向量全部通过。

## 129. image 像素变换 AVX2（B-542，2026-12-19）

```sh
cmake -S . -B /tmp/libliui-image-build \
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang \
  -DLIBLIUI_BUILD_IMAGE=ON
cmake --build /tmp/libliui-image-build \
  --target libliui_image libliui_image_c_test libliui_image_cpp_test -j 4
ctest --test-dir /tmp/libliui-image-build -R '^image\.(c|cpp)$' --output-on-failure
```

- `src/image/image.cpp` 的 premultiply/unpremultiply 增加 AVX2 快路径；
- 4 像素一组处理；尾部保留标量；
- unpremultiply 将 alpha=0/255 的倒数表项设为 65536，使无分支公式保持
  原先 skip 语义；
- 独立 4096x4096 RGBA 微基准：
  - premultiply 52.89→11.68 ms；
  - unpremultiply 40.02→27.20 ms；
- `image.c`/`image.cpp`/`image.abi_symbols`/`image.abi_headers` 通过；
  主构建当前 `LIBLIUI_BUILD_IMAGE=OFF`，本次在临时 image 构建中验证。

## 130. base64 解码查找表（B-543，2026-12-19）

```sh
cmake --build build --target libliui_core_base64_test -j 4
ctest --test-dir build -R '^core\.base64$' --output-on-failure
```

- `libliui::base64::decode` 用 256 项静态表替代字符分支；
- 非法字符为 -1；仍检查输入长度、padding 位置和 `=` 形式；
- 同输入 1MiB 原始数据（编码后约 1.4MiB）同进程 A/B：
  - 分支版约 2.07ms；
  - 查找表版约 1.14ms；
- `core.base64` 通过。

## 131. 文本 artifact hash 加速（B-544，2026-12-19）

```sh
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest -R '^(jing\.sessions$|jing\.agent$)' --output-on-failure
```

- `session_store.cpp` 在 `<xxhash.h>` 存在时用 `XXH_INLINE_ALL` +
  `XXH3_128bits`，否则保留原 128 位 FNV-1a；
- 独立微基准：
  - 74,779 字节：0.626→0.016ms；
  - 1MiB：4.495→0.043ms；
- 旧库已有 FNV `content_hash` 行不重算；旧/新同内容 artifact 不自动
  去重，但读取、删除保护和事件引用语义不变；
- `jing.sessions`、`jing.agent` 通过。

## 139. render.snapshot 参数、artifact 与可选 PNG（B-554/B-555，2026-12-19）

```sh
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^(ui_agency\.(notepad|preview)|acceptance\.canvas_agency)$' \
  --output-on-failure
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build-qimen -R '^qimen\.agency$' --output-on-failure
```

- `render.snapshot` 参数传给 provider；参考应用请求 `bgra8` + `artifact`，
  客户端用 `blob.read` 按 256 KiB 分块验证。覆盖 Notepad、UI preview、
  Qimen、Canvas acceptance；
- `image` 预设下同一批测试设置 `LIBLIUI_EXPECT_PNG=1`，额外请求
  `format=png` + `artifact` 并校验 PNG 签名；
- 非 image 构建的 PNG 请求应返回 unsupported，不伪造成功；
- `core.agency_world` 覆盖 provider params、blob 存储/分块读取/未知 blob；
- C ABI 测试覆盖 `set_render_handler_ex` 与 `put_blob`。


## 140. 运行时 World 投影覆盖验收（B-556/B-557，2026-12-19）

```sh
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^world\.runtime_coverage$' --output-on-failure
```

- `tests/integration/test_world_coverage_runtime.py` 启动真实参考应用（可用则
  包含 Qimen/Jing），通过 Agency 校验 `WORLD-COVERAGE.json` 的 runtime
  capabilities/commands/必需节点动作，并实际调用 `input.inject`、`time.control`、
  `render.snapshot` artifact 与 `blob.read`；
- `ui_agency.notepad` / `ui_agency.preview` 以及 image 构建的 PNG 路径继续
  保留各自的细粒度验收；
- 无 Wayland 时脚本输出 SKIP。


## 141. hello 级运行期 Grant（B-558，2026-12-19）

```sh
ctest --test-dir build -R '^agency\.authorize_hello$' --output-on-failure
```

- `agency_server_fixture` 在 `LIBLIUI_HELLO_AUTHORIZE=allow|partial|deny` 下
  设置 `LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO`；
- 测试分别以 `poll` 与 `serve` 驱动验证：
  - allow 返回请求的全部能力；
  - partial 只返回允许的 observe；
  - deny 返回 `-32001 authorization denied`；
  - pending 连接在决定前不会创建 Session；
- 该测试走公共 C ABI：`next_authorization` / `decide_authorization` /
  `authorization_destroy`；Notepad 的真实设置开关验收见 §142。

## 142. Notepad 运行期 Agent 开关（B-559，2026-12-19）

```sh
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^ui_agency\.notepad_agent_protocol$' --output-on-failure
```

- `--agent-protocol SOCKET` 创建带 `AUTHORIZE_AT_HELLO` 的运行期 server；
  `--agency SOCKET` 保持开发期静态授权，两者不能组合；
- 通过真实 AT-SPI 打开“查看”→“设置...”，把三档颗粒度选择切到“自动允许”；
- 关闭档位时 hello 返回 `-32001 authorization denied`；开启后返回请求的
  observe/act capability；
- 再切回“关闭”时，已建立的 Agent 连接应被服务器断开（`disconnect_all`）；
- 设置面板节点标记为 host-only：Agent 的 `observe.snapshot` 不包含选择器
  与说明文字，AT-SPI 仍能操作；
- 设置面板显示当前连接（PID/profile/能力）；点击“断开”只断开该连接，
  再切到“关闭”会断开第二个连接；
- 底层 `core.agency_world` 断言 host-only 节点在宿主快照中可见、Agent 快照
  被过滤、Agent `act` 被拒绝。


## 143. Notepad 逐连接审批、能力缩减与持久化（B-563/B-564，2026-12-19）

```sh
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build -R '^ui_agency\.notepad_agent_(prompt|persistence)$' \
  --output-on-failure
```

- `ui_agency.notepad_agent_prompt`：以 `--agent-protocol-ask` 启动（启动时即
  为“逐连接”档）；Agent 连接后不自动批准，设置面板出现“待授权 Agent 请求”；
  通过 AT-SPI 关闭 `act` 能力开关后点击“允许”，hello 返回的能力只剩
  `observe`；
- `ui_agency.notepad_agent_persistence`：在临时 `XDG_CONFIG_HOME` 下把三档
  选择切到“自动允许”、打开“记住设置”并重启；第二次启动无需任何点击即可
  批准 hello；
- “记住设置”只写 `$XDG_CONFIG_HOME/libliui/notepad-agent-protocol.conf`
  （或 `~/.config/...`）中的总开关/审批模式，不持久化逐连接授权；
- 设置/审批面板打开时 Agent 的 `input.inject` 被忽略；真实输入与 AT-SPI 不受
  影响。独立宿主窗口或系统 portal 仍是更强的后续边界；
- `ui.accessibility` 覆盖 `Ui::segmented` 消费 AT 激活请求、切到未选中项。


## 144. Time replay：公开 World 时间线回放（B-571，2026-12-19）

```sh
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
```

- `time.control {"action":"replay","from_seq":2,"limit":2}` 返回按 `seq`
  排序的历史事件，并返回 `last_seq`、`has_more`、`next_seq`；
- 响应 `replay.snapshot` 由事件日志重建，反映历史节点值而非当前值；
- 回放不改变当前 World 的节点、时间或 `seq`；
- 测试同时覆盖最后一页快照和非法 `limit` 拒绝。


## 145. Canvas Path arcTo（B-572，2026-12-19）

```sh
ctest --test-dir build -R '^core\.path$' --output-on-failure
```

- 验证 C ABI `libliui_core_path_arc_to` 接受合法圆角参数、拒绝负半径；
- 用四条 `arc_to` 构造 100×100 圆角矩形，验证 bounds、中心填充、圆角外/内；
- 验证 Path C++ `arc_to` 与 C ABI 参数校验。


## 146. C++ API 一致性（B-573，2026-12-19）

```sh
ctest --test-dir build -R '^core\.path$' --output-on-failure
```

- `Path::create()` 返回 `expected`，`valid()` 可检查默认构造失败句柄；
- `Paint::set_blend`/`set_filter` 与 `c_flags()` 生成与 C ABI 相同的 bit；
- 示例和离屏测试改用类型化 Paint/Layer 字段与 `LayerBlend`；
- `Layer::state()` 返回 `LayerState`（bounds/alpha/blur/blend/has_mask/material/texture）。


## 147. Ui 自动投影（B-574，2026-12-19）

```sh
ctest --test-dir build -R '^ui_agency\.projection$' --output-on-failure
```

- `Ui` 帧尾观察者自动导出公共无障碍节点；
- `AutoProjection<Ui>` 安装后，无需逐帧调用 `libliui_ui_agency_sync`；
- 测试渲染新一帧并改变按钮名称，World 快照自动更新；
- 参考应用 Notepad、UI preview 已迁移；Qimen/Jing 自定义节点仍显式投影。


## 148. Paint color-matrix（B-575，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- 4×5 行主序矩阵通过临时 Layer + 内建 Material 应用到工作空间；
- 白色 Paint 经 0.5 对角矩阵后在离屏 sRGB readback 中得到约 (188,188,188)；
- `Paint::set_color_matrix` 设置 `PaintFilter::color_matrix` 与对应 C flags。


## 149. Image wrap/mipmap（B-576，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- 2×2 四色 Image 在 repeat/clamp 采样器下得到不同的边缘像素与角像素；
- 4×4 红蓝棋盘 mipmap 链在 LOD 1 采样时得到平均后的紫色；
- `libliui_core_image_desc` 的 `wrap`/`mipmap` 字段可被 C ABI 与 C++ 创建。


## 150. Paint shadow/glow（B-577，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- shadow 使用偏移、颜色与 blur 生成内容后方的轮廓，内容仍绘制在最上方；
- glow 使用相同颜色/模糊但忽略偏移；
- 测试验证中心内容颜色、偏移阴影与外侧 glow 像素；
- `Paint::set_shadow`/`set_glow` 设置 3-bit filter flags。


## 151. Layer 离屏颜色空间（B-578，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- 五种 `libliui_core_color_space` 在 Layer 内容绘制、离屏编码、合成解码后与直接绘制基线一致；
- `libliui_core_layer_set_color_space` 的状态可由 `libliui_core_layer_get_state` 读回；
- sRGB Layer 的 blur 路径在解码到工作空间后过滤；
- 测试覆盖 Layer color_space 的 ABI 追加与 C++ `LayerState`。


## 152. 自定义顶点 / UBO 一致性（B-579，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- 自定义 vertex shader 读取 Material UBO，按 UBO 值决定是否镜像 UV；
- 同一 Material 更新 UBO 后，下一次 Layer filter pass 使用新值；
- 覆盖 uniform buffer 的 null+count、超过 64 floats、非有限值与零长度清空。


## 153. GPU stencil 路径填充（B-580，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- 三角形填充由 GPU stencil-then-cover 生成 AA 掩码，边界外透明；
- 相反 winding 的双轮廓 non-zero 填充保留孔洞；even-odd 同样保留；
- CPU 覆盖率掩码作为 GPU 失败或描边路径的回退保留。


## 154. GPU stencil 性能基准（B-583，2026-12-19）

```sh
bash scripts/bench-canvas.sh 4
```

- 基准目标 `libliui_canvas_stencil_bench` 使用内部 `PathMaskCache` 和
  `Renderer::render_stencil_mask`，不新增公共 ABI；
- 覆盖缓存命中、满缓存下 64 段多边形在不同 extent 的首次 GPU 掩码生成，
  以及 512 路径的 CPU 覆盖率栅格化参考；
- 需要 Wayland；没有 `WAYLAND_DISPLAY`/`WAYLAND_SOCKET` 时脚本直接失败，
  不产生假基准；
- 2026-12-19 本机 Release 结果见 [PERFORMANCE.md](PERFORMANCE.md) 的
  “Canvas 路径掩码（GPU stencil，B-583）”一节；
- 结论：缓存命中约 1µs；新 1024 掩码约 14ms。暂不异步化/资源池化，
  等真实应用帧数据再决定。
- B-584 随后把缓存键改为几何内容并加入重建 Path 命中项；见下一节。


## 155. PathMaskCache 内容键与 LRU（B-584，2026-12-19）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
bash scripts/bench-canvas.sh 4
```

- `geom::Path::geometry_signature()` 提供进程内 authored-command 字节签名；
  `PathMaskCache` 使用内容签名而非 Path 指针/instance/generation 作键；
- 离屏测试用两个不同 Path 对象构造相同几何，断言返回同一掩码纹理；
- `begin_frame` 按 `last_used` 淘汰最久未使用项，避免内容键顺序影响淘汰；
- `fill.recreated_path_hit_512` 覆盖每帧重建 Path 的命中路径；
- 性能数据见 [PERFORMANCE.md](PERFORMANCE.md) 的“Canvas 路径掩码（内容键，
  B-584）”一节。


## 156. Path 虚线描边（B-586，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.path|core\.canvas_core_offscreen|core\.abi_headers)$' --output-on-failure
```

- `libliui_core_stroke_style` 追加 `dashes`/`dash_count`/`dash_offset`，旧
  `struct_size` 保持实线；C++ `StrokeStyle` 增加 `dashes`/`dash_offset`；
- 虚线模式支持奇数次重复为偶数、逐 subpath 起点和偏移、正/负 offset；
- 闭合轮廓跨接缝的可见段合并，整段可见时保持闭合描边；
- 公共 Canvas 测试验证虚线可见/空隙像素、非法 dash 数组拒绝；
- 断言与 ABI 快照更新见 `core.path` 与 `core.abi_headers`。


## 157. 多 stop 渐变资源（B-587，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.canvas_wayland|core\.abi_symbols|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- 新增 `libliui_core_gradient` 与 C++ `Gradient`，创建时复制 stop 并稳定
  排序，生成 2049×2 RGBA16F LUT；
- `core.canvas_core_offscreen` 覆盖三 stop 线性/径向渐变的 stop 位置、
  乱序输入、sRGB 非工作路径、Canvas 全局 alpha 与至少两 stop 的校验；
- `core.canvas_wayland` 覆盖 C++ `Gradient` + `Paint::linear_gradient`
  资源生命周期与真实窗口绘制；
- `core.abi_headers` / `core.abi_symbols` / `core.abi_inventory` 覆盖新增头/
  符号与旧 Image Paint 尺寸兼容；旧两色 Paint 渐变测试保持通过。


## 158. Conic 渐变（B-588，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.canvas_wayland|core\.abi_headers)$' --output-on-failure
```

- `libliui_core_paint` 追加 `start_angle`，`libliui_core_paint_kind` 追加
  `LIBLIUI_CORE_PAINT_CONIC_GRADIENT`；C++ 增加两色与 Gradient 两个
  `conic_gradient` 构造器；
- `core.canvas_core_offscreen` 用 5-stop Gradient 验证 conic 的 +x/+y/-x/-y
  方向，并验证两色 conic 的 `start_angle` 旋转；
- `core.canvas_wayland` 覆盖 C++ `Paint::conic_gradient`；
- `core.abi_headers` 快照更新 struct size/字段偏移和枚举值；公共符号基线不变。


## 159. Path 便捷构造（B-589，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.path|core\.abi_symbols|core\.abi_headers)$' --output-on-failure
```

- `libliui_core_path_rect` / `ellipse` / `circle` / `rounded_rect` / `arc`
  与 C++ `Path` 同名方法全部生成普通 Path 命令；
- `core.path` 覆盖四个闭合形状的 bounds/contains、圆角半径 clamp、arc 的
  正/负 sweep 范围、arc 与已有开 subpath 的连接、零/负参数拒绝；
- C ABI 测试覆盖五个新入口的成功路径和非法参数；
- `core.abi_headers` / `core.abi_symbols` 快照已更新；无新增公共头或渲染
  类别，`core.abi_inventory` 计数不变。


## 160. Image Paint tile 标志（B-590，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.path|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE` 是 `paint.flags` bit 5；
  C++ `Paint::set_image_tile()` 写入同一位；
- `core.canvas_core_offscreen` 使用 nearest + repeat Image，验证默认 Image
  Paint 在 image 矩形外透明、tile 后外部按 wrap 重复采样；
- `core.path` 验证 `c_flags()` 的 blend/filter/tile 位组合；旧调用未设置
  该位时行为不变；
- `core.abi_headers` 快照包含新宏；无新增 C 符号或公共头。


## 161. 组合模式扩展（B-591，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.path|core\.abi_headers)$' --output-on-failure
```

- `PaintBlend` / `LayerBlend` 追加 destination-over、destination-out、
  source-atop、xor；`paint.flags` bit 6 是扩展 blend 位，C++ `c_flags()`
  编码、`to_internal_paint` 解码；C++ `xor_mode` 避开关键字；
- `core.canvas_core_offscreen` 用不透明红/蓝源目标覆盖：destination-over
  保留目标、destination-out 清空目标、source-atop 在透明目标上不画、
  source-atop 在红色目标上变蓝、xor 在透明目标上画源、在重叠处清空；
- Layer 覆盖 destination-over 设置和合成；
- `core.path` 覆盖高位 blend flag 的 `c_flags()` 编码；`core.abi_headers`
  快照包含新枚举值和宏，公共符号基线不变。


## 162. 文本装饰 flags（B-592，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.text_object|core\.cpp_application|core\.canvas_wayland|core\.abi_headers)$' --output-on-failure
```

- `libliui_text_style.flags` 接受 strikethrough/overline 新位，未知位仍拒绝；
  C++ `TextStyle` 同步映射；
- `core.canvas_core_offscreen` 用空白文本的红色三条线验证 legacy
  draw_text 与 Text 对象在 underline、strikethrough、overline 位置的像素；
- `core.text_object` 覆盖 C ABI 与 C++ Text 创建接受装饰 flags；
- `core.cpp_application` 覆盖 text-runs 测量接受装饰样式；
- `core.canvas_wayland` 覆盖 C++ `Canvas::measure_text`/`draw_text` 的装饰
  样式映射；`core.abi_headers` 快照包含两个新宏，符号基线不变。


## 163. Text outline Path（B-593，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.canvas_wayland|core\.abi_symbols|core\.abi_headers)$' --output-on-failure
```

- `libliui_core_text_outline` 与 C++ `Text::outline` 复用现有 layout/
  shaping/fonts；成功时替换 Path，失败时保持原 Path；
- `core.canvas_core_offscreen` 验证 “H” glyph 轮廓位于段落框内、bounds 非空、
  填充后产生可见像素，以及 “O” 的内孔在 non-zero 填充下保持透明；
  C++ `Text::outline` 在 `core.canvas_wayland` 中覆盖；
- 公共头数量仍 124、共享 target 32；`core.abi_symbols` 新增该符号，
  `core.abi_headers` 快照更新。


## 164. 文本 BuiltLayout 缓存（B-594，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.cpp_application|core\.canvas_core_offscreen|core\.canvas_wayland|core\.abi_symbols|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- 同一 run 连续测量走缓存命中路径并得到一致的 width/height/line_count；
- 同一 run 改变 `max_width` 会得到重新换行的结果（验证宽度在缓存键内）；
- `core.canvas_wayland` 的窗口帧每帧重建 Painter，仍能覆盖缓存开启后的
  绘制正确性；`core.canvas_core_offscreen` 覆盖 Text outline/装饰与缓存的
  组合；
- 无新增公共 C 头/符号，`core.abi_symbols`/`core.abi_headers` 与
  `core.abi_inventory` 保持不变。


## 165. Layer Porter-Duff 模式（B-595，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.canvas_wayland|core\.abi_symbols|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- full-canvas Layer 的 source-in/source-out、destination-in/destination-atop、
  copy 通过中心与角点像素验证：中心按固定 blend factor 合成，角点在源 alpha
  为 0 时清除背景；
- 非法 Layer blend 值 13 返回 `INVALID_ARGUMENT`；
- C++ `LayerBlend::source_in/source_out/destination_in/destination_atop/copy`
  在 `core.canvas_wayland` 中检查 setter；
- 新增 5 个 C enum 值进入 `core.abi_headers` 快照，符号基线/头数量/target
  数量保持不变。


## 166. Paint 全量 Porter-Duff（B-596，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.path|core\.canvas_core_offscreen|core\.abi_symbols|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- Paint 的 source-in/source-out、destination-in/destination-atop、copy
  通过 full-canvas Layer 的中心/角点像素：中心按固定 blend factor 合成，
  角点在源 alpha 为 0 时清除背景；
- C ABI `paint.flags` 的 low 位、HIGH、HIGH2 组合覆盖 8..12，未知 blend
  值 13..15 返回 `INVALID_ARGUMENT`；
- C++ `PaintBlend` 新名称与 `c_flags()` 编码在 `core.path` 覆盖；
- 新增 5 个 C enum 值和 bit 7 宏进入 `core.abi_headers` 快照，符号基线/
  头数量/target 数量保持不变。


## 167. Image Paint 按轴 tile（B-597，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.path|core\.canvas_core_offscreen|core\.abi_symbols|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- 2×2 repeat-wrap Image 作为 Paint：`IMAGE_TILE_X` 在不重复的 y 轴矩形外
  透明、tile 的 x 轴继续采样；`IMAGE_TILE_Y` 对称验证；
- `core.path` 覆盖 C++ `Paint::image_tile_x/y` 与 `c_flags()`；
- 新增 2 个 C 宏进入 `core.abi_headers` 快照，符号基线/头数量/target 数量
  保持不变。


## 168. Text 装饰字体度量（B-598，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.canvas_wayland|core\.cpp_application|core\.abi_symbols|core\.abi_headers|core\.abi_inventory)$' --output-on-failure
```

- 离屏测试按实际 glyph face 的 FreeType underline/HarfBuzz strikeout/
  ascender 计算期望位置，验证 legacy text 与 Text 对象的 underline、
  strikethrough、overline 像素；
- 无字体度量时的旧公式仍保留为 fallback；
- 无公共头/符号变化，ABI 快照与库存不变。


## 169. LLM 语言层与 lap 本地客户端（B-599，2026-12-19）

```sh
ctest --test-dir build -R '^(core\.lap_client|core\.lap_recipe)$' --output-on-failure
```

- `core.lap_client` 通过 `scripts/lap probe` 启动 `libliui_ui_preview_demo`
  （Wayland 下），验证 `session.hello`、`observe`/`render` capability、
  `describe`、`observe.snapshot`、真实窗口帧和 PNG 输出；
- `core.lap_recipe` 用同一客户端启动 `libliui_llm_recipes_demo`，验证
  可执行 recipe 场景的 CanvasAgency 语义节点与渲染捕获；
- 无 Wayland 时测试 SKIP；客户端本身仅使用 Python 标准库；
- 本批没有核心 ABI/头变化，ABI 快照与库存不变。


## 170. 可选 debug sidecar（B-601，2026-12-19）

```sh
ctest --test-dir build -R '^core\.lap_debug$' --output-on-failure
```

- `core.lap_debug` 启动 recipe 示例、等待 LAP socket，再执行
  `scripts/lap debug --pid ... --socket ... --capture ...`；
- 验证进程信息、LAP snapshot、PNG 捕获和 GDB 全线程回溯；无 GDB 或
  Wayland 时 SKIP；
- `lap debug` 是可选外部 sidecar，不新增应用链接依赖、核心 ABI 或协议；
  普通观察仍优先走 LAP。


## 171. 持久 LAP 入口（B-602，2026-12-19）

```sh
ctest --test-dir build -R '^core\\.lap_persistent$' --output-on-failure
```

- `core.lap_persistent` 启动 recipe 示例并验证 `scripts/lap run` 返回
  PID/socket/capabilities、`lap session` 在一条连接内执行 `describe`、
  `observe.snapshot` 和 capture 步骤、`lap capture` 生成真实 PNG；
- `lap stop --pid-file` 结束同一个应用进程并删除 PID 文件；无 Wayland 时 SKIP；
- 该入口只改变客户端生命周期：`lap session` 保持同一 LAP Session，
  `lap call`/`capture` 每次新建 Session 但仍对同一个 World 操作；不新增协议方法
  或核心 ABI。


## 172. 最小公开 LAP starter（B-605，2026-12-20）

```sh
ctest --test-dir build -R '^core\.lap_starter$' --output-on-failure
```

- `examples/lap-starter/` 公开了最小 LAP host/CanvasAgency/render provider starter；
- `core.lap_starter` 通过 `scripts/lap probe` 验证 starter 可观察、可渲染并可
  截图；不规定视觉风格；
- 该 target 与 starter 只使用公开头；无核心 ABI/头变化。


## 173. LAP 地基健壮性（B-606，2026-12-20）

```sh
ctest --test-dir build -R '^core\\.lap_robustness$' --output-on-failure
```

- `core.lap_robustness` 验证永久 render 错误立即失败、`not ready` 才重试，
  以及不透明/混合 alpha 的 BGRA→PNG 转换；
- 手工验证：同一 socket 在 stop 后可重新 `lap run`；非 LAP 进程的 PID
  文件会被拒绝；
- 不透明 1440x900 的 BGRA→PNG 单次转换在本机从约 0.65s 降到约 0.05s
  （一次性探针，不是 CI 阈值）。


## 174. CanvasAgency 真实窗口同步基准（B-607，2026-12-20）

```sh
bash scripts/bench-canvas-agency.sh 0 16 64 256 1024 2048
```

- `scripts/bench-canvas-agency.sh` 构建 Release `bench-local` 的
  `libliui_canvas_agency_bench`，依次启动真实 Wayland 窗口；
- 每帧在 `callbacks.frame` 内调用 `libliui_canvas_agency_sync`，输出 sync
  median/p95、调度间隔与 `world_seq_delta`；
- 该基准不是 CTest：需要 Wayland/真实窗口，且数值依赖 GPU、合成器与机器；
- `core.agency_world` 额外覆盖带索引后的 set_node、remove_node、移位节点
  查询与 no-op 更新。


## 175. LAP observe JSON 快照基准（B-608，2026-12-20）

```sh
cmake --preset bench-local
cmake --build --preset bench-local --target libliui_agency_observe_bench
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50
```

- `libliui_agency_observe_bench` 使用公开 C ABI，没有窗口/GPU；
- 输出 observe snapshot 的中位数/p95 与 JSON 字节数；
- 本轮同时把 `World::snapshot` 的 children 构造改为一次线性映射；输出字段与
  顺序由 `core.agency_world` 回归覆盖；
- 数值受机器和分配器影响，不是 CI 阈值。


## 176. LAP replay 重建基准（B-609，2026-12-20）

```sh
cmake --preset bench-local
cmake --build --preset bench-local --target libliui_agency_replay_bench
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_replay_bench 1024 2000 10
```

- `libliui_agency_replay_bench` 通过公开 Session 的 `handle_json` 调用
  `time.control replay`，只返回最后一个事件但强制 `snapshot_at` 重建全部日志；
- 输出节点数、更新次数、事件数、中位数/p95 与响应字节数；
- `core.agency_world` 增加历史删除后 replay 的移位节点查询测试；
- 数值受机器和分配器影响，不是 CI 阈值。


## 177. UNIX fd 与 live socket 回归（B-610，2026-12-20）

```sh
ctest --test-dir build -R '^(unix\.shell|unix\.abi_symbols|unix\.abi_headers|unixd\.protocol|agency\.unix)$' --output-on-failure
ctest --test-dir build-media -R '^media\.oauth$' --output-on-failure
```

- `unixd.protocol` 现在在真实服务里执行 `/bin/sh -c 'ls -l /proc/$$/fd'`，
  断言 shell 子进程看不到继承的 socket；
- 同一测试在 live socket 上启动第二个 `libliui-unixd`，断言它失败且原服务
  继续可用；
- `unixd.protocol` 同时运行 `test_unix_client`，客户端连接后启动本地 shell，
  断言子进程同样看不到该连接；
- `unix.shell` 继续覆盖 shell/PTY 行为。信号屏蔽与 SIGPIPE 处置也在
  spawn 边界清理，但 fish 本身会忽略 SIGPIPE，不能作为 SIGHUP/SIGPIPE 继承
  的对照，因此没有把不可靠的 shell 命令测试加入 CI；
- `media.oauth` 在启用 OAuth 的 `build-media` 中验证 loopback 代码路径；
  本轮不改变公开 ABI。


## 178. 瞬态 GPU 资源销毁回归（B-611，2026-12-20）

```sh
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
  ctest --test-dir build -R '^(core\.canvas_core_offscreen|core\.canvas_wayland)$' \
  --output-on-failure
```

- `core.canvas_core_offscreen` 在帧回调内创建 Gradient/Image/Texture 并立即
  销毁，随后调用 render_offscreen；修复前 Gradient 用例可复现
  `VK_ERROR_DEVICE_LOST`，修复后像素断言通过；
- `core.canvas_wayland` 在真实窗口帧回调中创建并销毁瞬态 Gradient，覆盖
  真实 WSI 路径；
- 修复方式是 `defer_destroy_texture`：GPU texture 在帧提交/读回后释放，
  CPU 句柄生命周期仍需遵守；`Material` 仍是等待 idle 的严格路径；
- 测试依赖 Wayland 与 RADV 环境，不作为纯 CPU 测试运行。


## 179. 真实窗口 Canvas 路径基准（B-612，2026-12-20）

```sh
bash scripts/bench-window-canvas.sh
```

- `libliui_window_canvas_bench` 在真实 Wayland 窗口逐帧绘制 reuse/recreate/new
  三种 Path 场景，输出 record median/p95 与帧间隔中位数；
- 默认 `LIBLIUI_WINDOW_BENCH_PATHS=64`、`LIBLIUI_WINDOW_BENCH_FRAMES=30`，带
  5 帧预热；可用环境变量覆盖规模；
- 结果不是 CTest 门槛：需要真实 Wayland/GPU，且帧间隔受合成器和环境调度影响；
- 逐帧 `capture_next` 会在本机引入约 323ms/帧的读回/呈现开销，已从基准中
  排除，不作为 GPU 成本口径；
- `canvas_stencil_bench` 仍负责受控的 GPU path-mask 成本测量。


## 180. shell/PTY 等待失败回归（B-613，2026-12-20）

```sh
ctest --test-dir build -R '^unix\.shell$' --output-on-failure
```

- `unix.shell` 临时把 `SIGCHLD` 设为忽略，分别运行 `shell_run("exit 7")`
  和 `shell_run_pty("exit 7")`；
- 修复前两者会被报告为成功（退出码 0），修复后返回
  `LIBLIUI_RESULT_PLATFORM`；
- 正常退出、超时、流式输出与 PTY 输入的既有覆盖保持通过；
- 最终等待路径现在也重试 `EINTR`，不再把未知状态留作 0。


## 181. unixd PTY 默认超时与线程安全（B-614，2026-12-20）

```sh
ctest --test-dir build -R '^(unix\.shell|unixd\.protocol)$' --output-on-failure
```

- `unixd.protocol` 启动 `tty: true` 的 `shell.start` 并传 `timeout_ms: 0`，
  断言最终不是 timeout 且命令结果正确；修复前该用例复现 `timed_out: true`；
- `unix.shell` 继续覆盖本地 PTY 输入、输出与合并语义；
- PTY master 创建即非阻塞、slave 使用 `ptsname_r`，unixd PTY 子进程清空
  信号屏蔽；这些改动不改变公开 ABI/协议；
- 测试日志中的 `SyntaxWarning`（Python 对 `finally` 中 `return` 的提示）
  是既有夹具提示，不影响结果。


## 182. unixd session 输出上限（B-615，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.protocol$' --output-on-failure
```

- `unixd.protocol` 分别以普通和 `tty: true` 的 `shell.start` 运行持续输出
  `yes`，在客户端不轮询的情况下等待队列填满；
- 服务端必须终止命令，并在快照结果中返回包含 `queue` 的错误；两条路径都必须
  在测试超时前结束；
- PTY 最终 stdout 捕获上限 4 MiB、`truncated` 的设置通过同一实现路径维护；
- 输出上限只限制异常积压，不改变小输出/正常轮询协议。


## 183. unixd 持久 PTY 等待失败（B-616，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.protocol$' --output-on-failure
```

- 测试用 `preexec_fn` 让第二个 unixd 以 `SIGCHLD=SIG_IGN` 启动；
- 该 daemon 的 `shell.start`（`tty: true`）执行 `exit 7`，客户端轮询时必须
  得到 `finished: true` 且错误含 `wait`，不能悬挂；
- 修复前 `run_pty_session` 忽略 `waitpid` 的 ECHILD，会话会一直等待；
- 正常 daemon 的 PTY 输入/输出回归保持通过。


## 184. 远端 shell.poll 错误传播（B-617，2026-12-20）

```sh
ctest --test-dir build -R '^jing\.agency_remote$' --output-on-failure
```

- `jing.agency_remote` 验证景通过 unixd 的远端 shell 闭环仍正常；
- 服务端 `shell.poll` 的失败形状（`finished` + `error`）由
  `unixd.protocol` 的等待失败与输出上限用例覆盖；
- 景的 ShellRunner 现在显式传播该 error，并对缺少对象 `result` 的 finished
  响应报错；这条消费端路径本轮以代码审查修复，尚无独立故障注入用例。


## 185. unixd session 所有者断开清理（B-618，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.protocol$' --output-on-failure
```

- 测试用一条独立连接启动 `sleep 60`，取得 `pid` 后关闭创建连接；
- 5 秒内该 pid 必须消失，且主连接仍能继续 `environment` 请求；
- 修复前该用例输出 `disconnected session owner left pid ... running`；
- 其他连接对活跃 session 的 input/signal/poll 行为保持通过。


## 186. unixd 退出停止会话（B-619，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.protocol$' --output-on-failure
```

- 测试用独立 daemon 启动 `sleep 60` session，取得 pid 后保持 owner 连接
  打开，随后向 daemon 发送 SIGTERM 并等待退出；
- 退出后 5 秒内该 pid 必须消失；保持 owner 连接是为了避免 owner 断开清理
  掩盖服务退出路径；
- 修复前手动复现 unixd 退出后 `sleep 60` 子进程仍存活；
- 服务退出还会阻塞新 session 创建并等待 worker 收尾；owner 断开与其他
  shutdown 竞态由 live_sessions 计数覆盖。


## 187. LAP 单客户端输入边界（B-620，2026-12-20）

```sh
ctest --test-dir build -R '^(agency\.unix|agency\.stdio)$' --output-on-failure
```

- `agency.unix` 在正常请求后另起 fixture，通过 Unix socket 发送
  `1024 * 1024 + 1` 字节且不发送换行，保持 socket 打开并等待服务端主动
  关闭；服务端不能等待 EOF 才处理；
- `agency.stdio` 发送同样超限输入，fixture 必须非零退出并报告
  `serve_stdio failed`；
- 正常 session.hello/observe/time.control 与 Unix 权限/清理检查保持通过；
- 多客户端 server 的 1 MiB 输入上限语义与单客户端一致。


## 188. unixd 已完成 session 保留上限（B-621，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.protocol$' --output-on-failure
```

- 测试用 `LIBLIUI_UNIXD_SESSION_TTL_MS=100` 启动独立 unixd；
- owner 连接保持打开，启动 `true` 后不 poll，等待 800ms 再 poll，必须得到
  `unknown shell session`；
- 运行中 session 的 signal/poll/owner 断开、服务退出清理用例保持通过；
- 0 禁用 TTL，非法值由 daemon 忽略并使用默认值。


## 189. LAP 单客户端输出边界（B-622，2026-12-20）

```sh
ctest --test-dir build -R '^(agency\.unix|agency\.stdio)$' --output-on-failure
```

- fixture 的 `--large-output` 模式创建 4 MiB+ 文本节点，使
  `observe.snapshot` 响应超过 4 MiB 输出上限；
- `agency.unix` 和 `agency.stdio` 都断言 `observe.snapshot` 返回 `-32002`
  且错误文本包含 `output limit`；
- 超限后同一连接继续执行 `time.control` 并得到 result，证明连接未被关闭；
- 正常 UDS/stdio 请求、输入上限和 Unix socket 清理检查保持通过。


## 190. lap 客户端请求/响应边界（B-623，2026-12-20）

```sh
ctest --test-dir build -R '^core\.lap_robustness$' --output-on-failure
```

- fake socket 的请求超过 1 MiB 时，`LapClient.call` 必须在
  `sendall` 前抛出包含 `input limit` 的 `LapError`，且发送缓冲为空；
- fake stream 返回 4 MiB+ 的无换行响应时，必须抛出包含 `output limit`
  的错误，并确认传给 `readline` 的 size 为 `4 MiB + 1`；
- 既有 lap render 重试、不透明 BGRA→PNG 与透明反预乘回归保持通过。


## 191. 本地 UDS EINTR 重试（B-624，2026-12-20）

```sh
ctest --test-dir build -R '^(agency\.unix|unixd\.protocol)$' --output-on-failure
```

- `agency.unix` 的 fixture 通过 `LIBLIUI_AGENCY_UNIX_ACCEPT_SIGNAL_MS=200`
  安装不带 `SA_RESTART` 的 SIGALRM handler，并在 accept 阻塞期间触发；
- 测试等待信号后确认 fixture 未退出，再连接并完成 `session.hello`；
- 修复前 accept 返回 EINTR，fixture 以服务错误退出；
- 本地 connect 的 EINTR 重试覆盖 unix client、Agency/unixd socket probe 与
  景备份 helper；正常 Unix socket/ABI 测试保持通过。


## 192. Material 句柄延迟释放（B-625，2026-12-20）

```sh
ctest --test-dir build -R '^core\.canvas_core_offscreen$' --output-on-failure
```

- 离屏测试在帧回调内创建 `material_extra` + Layer，完成 end_layer 后立即
  destroy Material 和 Layer，再验证像素仍是材质变换后的
  `(73,192,229)`；
- 旧实现的帧提交前 null 材质会让 pending material job 被跳过；该用例在
  旧实现下明确失败，修复后通过；
- `core.gfx_device_lost`、`core.canvas_wayland` 同受影响头文件的测试需在
  renderer 布局变化后重编译；重编译后均通过；
- 内部 filter 材质仍在提交末尾释放，公开 Material 只按 GPU 完成序号退役，
  不改变像素输出或公开 ABI。


## 193. LAP PID 身份状态文件（B-626，2026-12-20）

```sh
ctest --test-dir build -R '^core\.lap_(robustness|persistent)$' --output-on-failure
```

- `lap run` 写 JSON 状态文件，至少包含 `pid`、`start_time_ticks`、`socket` 和
  `log`；`core.lap_persistent` 检查这些字段并继续验证 session/capture/stop；
- `core.lap_robustness` 启动一个带 `--agency` 参数的替身进程，写入一个
  starttime 不匹配的状态文件，`lap stop` 必须拒绝并报身份不匹配，替身进程
  必须保持存活；
- 旧整数 PID 文件仍被读取，但只能退回命令行 `--agency` 校验；新 state 文件
  用临时文件 + `os.replace` 写入；
- 不改变 LAP 协议或公开 ABI，不改变正常运行路径的停止行为。


## 194. unixd 并发连接上限（B-627，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.' --output-on-failure
```

- 测试用 `LIBLIUI_UNIXD_MAX_CLIENTS=2` 启动独立 unixd，两个连接完成 hello
  后保持打开；
- 第三个连接必须收到 `too many unixd clients` 错误响应并被关闭；
- 关闭一个已有连接后重新连接必须再次通过 hello，证明槽位按连接退出回收；
- 连接上限只约束活动客户端线程，不改变 shell session TTL、共享与停止语义。


## 195. unixd 并发会话上限（B-628，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.' --output-on-failure
```

- 测试用 `LIBLIUI_UNIXD_MAX_SESSIONS=2` 启动独立 unixd，一个 owner 连接
  连续启动两个 `sleep 30` 会话；
- 第三个 `shell.start` 必须收到 `too many unixd sessions` 错误响应；
- 关闭 owner 连接后，新连接必须能重新创建 session，证明 owner 断开时释放
  该连接的 session 槽位；
- 上限计数包含尚未 poll 的 finished session；协议字段、跨连接会话共享与
  会话 TTL 语义不变。


## 196. unixd 客户端线程回收（B-629，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.' --output-on-failure
```

- `check_shutdown_cleans_sessions` 保留打开的 owner 连接后发 SIGTERM，覆盖
  空闲客户端线程的 shutdown+join 路径；
- `check_shutdown_cancels_run` 发送同步 `shell.run sleep 60`，通过
  `/bin/sh -c 'echo $$ > file; exec sleep 60'` 记录 PID，再发 SIGTERM：
  daemon 必须在 10 秒内退出，PID 对应的进程必须消失；
- 同步 `shell.run` 现在和流式路径共用 `continue_fn`，服务退出或客户端断开
  时终止命令进程组；正常 shell.run/stream 回归保持通过；
- 不改变协议字段或公开 ABI。


## 197. unix 客户端发送超时（B-630，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.' --output-on-failure
```

- 假服务端完成 `hello` 后不读取后续请求，并把接收缓冲压小；
- 客户端设置 200ms 超时后发送 2 MiB `request_json`，必须在 900ms 内返回
  `LIBLIUI_RESULT_PLATFORM` 且 `errno == ETIMEDOUT`，不能等假服务端 1.5 秒
  后关闭连接；
- 原有的读取超时/重连、`set_timeout_ms`、`request_json` 和流式调用回归保持
  通过；不改变公共 C ABI。


## 198. World 快照 C ABI 缓存复用（B-631，2026-12-20）

```sh
cmake --build --preset bench-local --target libliui_agency_observe_bench
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50 mutate
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
```

- `libliui_agency_world_snapshot_json` 改走 `World::snapshot_dump()`；
  未变 1025/2049 节点重复快照（3 次预热、50 次测量）约
  **0.0039/0.0071 ms**，JSON 字节数仍为 321264/646128；
- 第三个参数 `mutate` 在每次测量前修改 `node-0` 名称强制失效，1025/2049
  节点约 **4.0494/8.0640 ms**，证明成本仍来自 `node_json` 与 JSON dump，
  不能把缓存命中数字当作重建成本；
- 公开 C ABI、LAP raw snapshot 和 AT-SPI 输出字段/顺序由
  `core.agency_world`、`ui.accessibility` 与 ABI 测试继续覆盖；
- 数值是 Release `bench-local` 绑定 CPU 2 的本机趋势，不是 CI 门槛。


## 199. World 节点 JSON 缓存（B-632，2026-12-20）

```sh
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50 mutate
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 2048 50 mutate
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
```

- `mutate` 每轮只改变 `node-0`，覆盖 `set_node` 只失效单个节点 JSON 的路径；
- 1025/2049 节点重建中位数从 4.0494/8.0640ms 降到 3.0300/6.0942ms；
- `core.agency_world` 的 raw/tree 快照一致性与修改后快照断言继续通过。


## 200. LAP 自动临时目录清理（B-633，2026-12-20）

```sh
ctest --test-dir build -R '^core\.lap_(persistent|robustness)$' --output-on-failure
```

- `core.lap_persistent` 在 `TMPDIR` 指向测试目录的环境中运行
  `lap run --app ...`（不指定 `--socket`），检查输出的 `temp_dir` 存在；
- 通过该临时 socket 执行 `lap call describe`，再用
  `lap stop --pid-file ... --cleanup-temp` 停止；
- 断言 stop 输出 `temp_removed: true` 且整个 `libliui-lap-*` 目录消失；
- 默认 `lap stop` 仍保留日志；显式清理只接受 `tempfile.gettempdir()` 下
  `libliui-lap-` 前缀的普通目录，拒绝符号链接与非目录。


## 201. 公开 API 索引（B-634，2026-12-20）

```sh
python3 tests/core/check_llm_api_index.py --check
ctest --test-dir build -R '^core\.llm_api_index$' --output-on-failure
```

- 索引由 `tests/**/expected_*_abi.txt` 与 `include/libliui/**/*.h{,pp}` 自动
  生成；B-634 当时为 32 个共享库、735 个 C 符号、234 个公开头文件。当前
  计数以自动生成的 `docs/LLM-API-INDEX.md` 为准；
- `--check` 在 `docs/LLM-API-INDEX.md` 与基线不一致时失败；更新时运行
  `python3 tests/core/check_llm_api_index.py --write`；
- 索引只列 C ABI 符号与头文件路径，不把自然语言词表与 API 全集混同；
  语义入口仍由 `docs/LLM-LEXICON.md` 和各契约文档负责。


## 202. 真实窗口静态资源基准（B-635，2026-12-20）

```sh
bash scripts/bench-window-resources.sh
```

- `libliui_window_resource_bench` 在真实 Wayland 窗口中画 8 个圆角面板，
  比较 `gradient-reuse`/`gradient-recreate` 与 `image-reuse`/`image-recreate`；
- 默认 8 面板、30 帧、5 帧预热，可用
  `LIBLIUI_WINDOW_BENCH_PANELS` / `LIBLIUI_WINDOW_BENCH_FRAMES` 调整；
- 本机 Release `bench-local` 结果：Gradient 复用/重建约
  0.0049/0.0768ms，Image 复用/重建约 0.0062/0.0168ms；与每帧新路径几何
  约 20.8ms 相比，小静态资源重建不是主导成本；
- 重复 3 次同规模结果中位数约 0.0054/0.0775/0.0079/0.0186ms；紧跟构建的
  首轮曾出现 0.25/0.084ms 上探，按量级判断，不作为阈值；
- 该基准只测 frame callback 内创建/绘制 CPU 时间；不是 GPU timestamp，
  也不覆盖更大图片、mipmap 或每形状独立资源。


## 203. World 快照时间推进缓存（B-636，2026-12-20）

```sh
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50 time
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 2048 50 time
```

- 仅推进 World 时间、不修改节点/seq 时，`snapshot_cached()` 只更新顶层
  `time`，不重建节点/children/命令树；`snapshot_dump` 仍按时间失效；
- `time` 模式 1025/2049 节点中位数从约 2.9144/5.8951ms 降到
  1.1773/2.3812ms，剩余成本为 321KB/646KB JSON dump；
- `core.agency_world` 的 raw/tree 快照在 `fresh.step(5.0)` 后仍一致，
  断言 time-only 更新不会留下旧时间或破坏节点树。


## 204. World 快照时间字段增量序列化（B-637，2026-12-20）

```sh
ctest --test-dir build -R '^core\.agency_world$' --output-on-failure
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50 time
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 2048 50 time
```

- `snapshot_dump()` 完整序列化时保存顶层 `"time":` 字节区间，仅时间变化
  时替换该区间，不重新 dump 整棵快照；
- `time` 模式 1025/2049 节点中位数从 1.1773/2.3812ms 降到
  0.0037/0.0081ms；`mutate` 节点变化仍约 3.02ms；
- `core.agency_world` 连续执行 `fresh.step(5.0)` 与 `fresh.step(7.0)`，
  raw/tree 快照字节保持一致且时间字段正确，覆盖时间文本长度变化。


## 205. unixd 随机 job_id（B-638，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.' --output-on-failure
```

- `shell.start` 返回的 job_id 必须是 `session-` 加 32 位小写十六进制
  token；`unixd.protocol` 的并发会话上限测试启动两个会话并断言格式与
  唯一性；
- 实现用 `getrandom(2)` 生成 16 字节随机值，按 session 表做碰撞重试；
  随机源失败时关闭 stdin/PTY 资源并返回 `cannot generate session id`；
- 同 uid 其它连接只要知道 job_id 仍可 poll/input/signal；随机化只移除
  `session-N` 的序号可枚举性，不改变协议字段或 LAP/ABI。


## 206. unixd 服务端发送总超时（B-639，2026-12-20）

```sh
ctest --test-dir build -R '^unixd\.' --output-on-failure
```

- `unixd.protocol` 以 `LIBLIUI_UNIXD_SEND_TIMEOUT_MS=100` 启动服务，客户端
  发 2 MiB 输出的 `shell.run` 后停止读取（4KiB `SO_RCVBUF`）；
- 通过 `/proc/<pid>/status` 的线程数确认阻塞的连接线程在 5 秒内退出，随后
  另开连接完成 `hello`；
- 实现用单一 deadline + `poll(POLLOUT)` + `send(MSG_DONTWAIT)`，默认
  5000ms，`LIBLIUI_UNIXD_SEND_TIMEOUT_MS` 可设置 1–60000ms；超时或服务
  退出时 `send_line` 返回 false，连接关闭；
- 选用显式 deadline 而不是 `SO_SNDTIMEO`：后者只约束单次阻塞写，不能
  约束整段响应的总耗时。


## 207. 文本图集 sheet 纹理退休（B-640，2026-12-20）

```sh
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
ctest --test-dir build -R '^ui\.graphics$' --output-on-failure
```

- `test_graphic_regression` 在正式图形回归前构造独立 Atlas/Painter，先画一个
  早期 glyph 并记录其 `Prim.info[1]` 纹理 ID；
- 通过 `Atlas::glyph` 填满 1024 sheet，触发增长到 2048；再填满 2048 sheet，
  覆盖满尺寸清空路径；
- 两条路径都断言清空后的当前图集纹理 ID 不同于早期 glyph prim 引用的 ID；
  若 `Atlas::clear` 立即销毁并复用旧纹理，测试会失败；
- 当前实现为新 sheet 创建新纹理并 `defer_destroy_texture(old)`，旧纹理在
  draw 末尾回收，因此本帧已记录的 glyph prims 保持有效。


## 208. 路径掩码批量提交（B-641，2026-12-20）

```sh
ctest --test-dir build -R '^(core\.canvas_wayland|core\.canvas_core_offscreen|ui\.canvas_cpp|ui\.graphics|acceptance\.canvas_public)$' --output-on-failure
bash scripts/bench-window-canvas.sh
bash scripts/bench-canvas.sh 4
```

- `PathMaskCache` 的新掩码调用 `Renderer::queue_stencil_mask`，在
  `Renderer::draw` / `render_offscreen_color` 开头由 `flush_stencil_masks`
  一次提交、一次等待；
- 真实窗口 `new 64 30` 的 callback 记录中位数约 1.1ms、帧间隔约 9.6–11.2ms；
  callback 记录不再包含掩码 GPU 等待，不能与 B-612 的 20.8ms 直接比较；
  帧间隔原约 23.2ms，仍只是调度观察，不是 GPU timestamp；
- 真实窗口/离屏/公共 Canvas 的路径填充与像素回归通过；内部
  `canvas_stencil_bench` 改为 queue+flush 后仍测到 GPU 生成成本；
- 掩码仍在 draw 前同步完成，没有引入后台线程或异步生成；公开 ABI 不变。


## 209. lap run 失败清理自动临时目录（B-642，2026-12-20）

```sh
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
ctest --test-dir build -R '^core\.lap_persistent$' --output-on-failure
```

- `test_lap_persistent.py` 在隔离 `TMPDIR` 中运行
  `lap run --app /bin/false --timeout 1`，断言非零返回且没有遗留
  `libliui-lap-*` 自动目录；
- `lap run` 失败路径先打印 application log 尾部，再删除自动目录；显式
  `--socket`/`--log` 路径不受影响，需要完整日志时使用 `--log`；
- 只在进程已退出或未启动时清理；既有成功路径仍由
  `lap stop --cleanup-temp` 显式回收。


## 210. 路径掩码 GPU timestamp（B-643，2026-12-20）

```sh
bash scripts/bench-canvas.sh 4
```

- `canvas_stencil_bench` 调用 `renderer.set_gpu_timing_enabled(true)`；
  `flush_stencil_masks` 在同一 command buffer 内写 `TOP_OF_PIPE` /
  `BOTTOM_OF_PIPE` 时间戳，等待 fence 后通过 `vkGetQueryPoolResults` 读取
  `last_stencil_gpu_ms()`；
- 默认关闭；设备队列 `timestampValidBits == 0`、`timestampPeriod == 0` 或
  query pool 创建失败时没有 GPU 样本，基准不打印 GPU 行；
- 本机 scale=4 一次运行：128/256/512/1024 新路径 GPU 中位
  0.067/0.102/0.222/0.684ms，CPU 约 0.290/0.386/0.993/3.186ms/iter；
  两者口径不同，GPU 列不含展平、资源创建、提交/等待或窗口呈现；
- 该测量只覆盖掩码 batch，不是完整帧 GPU 成本，也不是 present timing。


## 211. 真实窗口主 draw 与掩码 GPU 分项（B-644，2026-12-20）

```sh
bash scripts/bench-window-canvas.sh
```

- `window_canvas_bench` 通过内部 renderer 的 `last_draw_gpu_ms()` /
  `last_stencil_gpu_ms()` 收集预热后的 27 个样本（读回滞后旧帧）；
- 每个窗口 slot 的 query pool 在 `draw()` 主命令缓冲写 TOP/BOTTOM 时间戳，
  槽位下次复用并等待旧 fence 后读取；`query_pending` 防止重读；
- 本机 Release `bench-local`、64 条路径、30 帧：new 模式掩码 batch GPU 约
  1.80–1.98ms、主 draw GPU 约 2.02–2.25ms；reuse 主 draw 约 1.87ms；
- 这是两次 queue submission 的分项，不是单次完整帧 GPU；present timing
  见 B-645，`capture_next` 仍不在口径内。


## 212. 真实窗口 present timing（B-645，2026-12-20）

```sh
bash scripts/bench-window-canvas.sh
```

- 绑定 Wayland `wp_presentation`；`prepare_present` 在提交前创建
  `wp_presentation_feedback`，用 `wp_presentation.clock_id` 记录的时钟值
  保存请求时间；`presented` 事件到达后以 `present_time - request_time`
  写入 `last_present_latency_ms()`；
- `discarded` 与 Window 析构销毁未完成 feedback；合成器不提供
  `wp_presentation` 时基准不输出 present 行；
- 本机两次 Release `bench-local` 运行、64 条路径、30 帧：reuse 中位约
  8.9466/8.9933ms，new 约 7.7091/7.9227ms（27 个样本）；
- 该值从 present feedback 请求（`vkQueueSubmit2` 之后、`vkQueuePresentKHR`
  之前）到 compositor `presented`，不含更早的 frame callback/GPU draw；
  不是 GPU timestamp，也不能与主 draw/mask GPU 时间直接拼成单次完整帧。


## 213. 内部缓存与 Layer 纹理延迟回收（B-646，2026-12-20）

```sh
ctest --test-dir build -R '^(core\.canvas_wayland|core\.canvas_core_offscreen|ui\.graphics|acceptance\.canvas_public)$' --output-on-failure
bash scripts/bench-window-canvas.sh
```

- `PathMaskCache` 析构与满缓存淘汰改为 `defer_destroy_texture`；
  `Layer::begin_layer` 尺寸变化和 `end_layer` 滤镜纹理尺寸变化同样延迟
  到 draw 末尾回收，避免本帧已记录的 prims/jobs 引用被立即释放或复用的
  texture id；
- 真实窗口/离屏/公共 Canvas 路径回归通过；基准仍正常输出 GPU 与 present
  分项，说明延迟回收没有引入缺失或崩溃；
- 该改动不改变 texture 内容、绘制顺序、公开 ABI 或 LAP/World。


## 214. 巽为风 Style 引擎 Phase 1 prototype（B-647，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- [xun.hpp](../include/libliui/xun.hpp) 是 header-only 的纯求解器，不创建
  Window、GPU、World 或 LAP；`Engine::create()` 只创建公开 headless text
  context，`Engine::solve(theme, scene, viewport)` 返回
  `Plan{root, diagnostics}`；
- `core.xun` 覆盖：column 卡片的 Fill 宽度/Hug 高度、padding/gap、角色到
  Theme 文本样式解析、嵌套节点查询；Hug column 下的 Fill 报
  `unbounded_fill`；固定文本高度不足报 `text_overflow`；B-647 初版的 row
  主轴 Fill 限制已在 B-648 补齐（见 §215）；
- B-647 初版支持 `row`/`column`/`text`、Hug/Fixed 与有界跨轴 Fill；
  JSON 工具面、patch/diff/inspect、绘制适配器与其他节点仍尚未实现。


## 215. 巽为风主轴 Fill 与权重（B-648，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `SizeSpec::fill(weight)` 支持权重；`row` 的宽度 Fill 与 `column` 的高度
  Fill 现在在父级主轴有界时按 weight 分配剩余空间；
- fill 子节点先以基础尺寸预留，再用最终主轴尺寸测量其内部文本/子节点；
- `core.xun` 新增：row 两子宽度权重 1:2 → 100/200；column 两行高度权重
  1:2 → 200/3 与 400/3；
- 父级主轴无界时仍报 `unbounded_fill`，不会静默想当然分配。


## 216. 公开文本行盒（B-649，2026-12-21）

```sh
cmake --build build --target libliui_core_cpp_test libliui_xun_test -j 4
ctest --test-dir build -R '^(core\.cpp_application|core\.xun|core\.abi_)' --output-on-failure
```

- 新增公开 C ABI：`libliui_core_text_line`（rect、绝对 baseline、UTF-8 半开
  字节范围）、`libliui_core_text_line_fn`、
  `libliui_core_canvas_text_runs_lines`、
  `libliui_core_text_context_text_runs_lines`；C++ 封装 `core::text_lines`；
- 行按视觉顺序回调，硬换行 `\n` 不计入前一行范围，空段落也有一行；行指针
  只在回调期间有效；
- `core.cpp_application` 校验 Canvas/headless context 行盒、硬换行边界、软换行
  范围相接、baseline 与行高；`core.xun` 校验 `TextBlock::lines` 与
  `line_count` 一致；
- `core.abi_symbols`、`core.abi_headers`、`core.abi_inventory` 与
  `core.llm_api_index` 需随 2 个新增 C 符号（719→721）更新。


## 217. 巽为风绘制适配器（B-650，2026-12-21）

```sh
cmake --build build --target libliui_xun_draw_test libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun(_draw)?$' --output-on-failure
```

- `draw_plan(canvas, plan)` 只调用公开 Canvas：`fill_rect`、`stroke_rect`、
  `draw_text_runs`；按节点顺序画 fill/border/text/children；
- `SolvedNode::text_content` 保存原始文本，`TextBlock::wrap_width` 保存折行
  宽度，保证重绘时使用同一布局输入；
- `core.xun_draw` 使用内部 Painter/Canvas 验证适配器成功并产生 Canvas prims；
  `draw_plan(nullptr, plan)` 返回错误；
- 当前不做裁剪、圆角、文本 ellipsis 或 layer 合成；这些属于后续策略。


## 218. 巽为风 catalog/inspect/validate（B-651，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `catalog()` 返回当前 kind（6）、role（7）、size mode（3）、诊断编码
  （19）、features 和 limitations；
- `inspect(plan, id)` 返回节点副本、revision 与该节点诊断；未知 id 返回空；
- `validate(plan, min_contrast=4.5f)` 复制布局诊断并追加 sRGB 文本对比度
  检查；透明填充/半透明文字不判断，避免假精确；
- `core.xun` 覆盖正常卡片的 inspect/validate，以及低对比度文本产生
  `contrast_low`。


## 219. 巽为风不可变 patch（B-652，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `PatchOp` 支持 `SetText`/`SetRole`/`SetSize`/`SetPadding`/`SetGap`/
  `SetStyle`/`InsertChild`/`RemoveNode`；
- `patch(scene, ops, expected_revision)` 返回新 Scene；成功后 revision+1，
  原 Scene 不变；失败（revision 失配、节点缺失、非法目标、索引越界、重复/
  空 id）不产生部分修改并返回结构化 `Diagnostic`；
- `core.xun` 覆盖 set_text、按索引 insert、remove、revision 失配与
  `SetText` 指向容器等非法目标。


## 220. 巽为风 Plan diff（B-653，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `diff(before, after)` 返回 `before_revision`/`after_revision`、`nodes`、
  `added_diagnostics`、`removed_diagnostics`；
- 节点按稳定 id 比较；报告 added/removed、kind_changed、box_changed、
  style_changed、text_changed（含 text_content 与文本行盒）；
- `core.xun` 覆盖 patch 后 title 文本变化、相同 Plan 的 diff 为空、插入节点
  产生 added、合成诊断产生 added_diagnostics。


## 221. 巽为风真实窗口示例（B-655，2026-12-21）

```sh
cmake --build build --target libliui_xun_card_demo -j 4
env XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
  build/libliui_xun_card_demo
```

- `examples/xun-card` 在真实 Wayland frame 回调中调用
  `Engine::solve(theme, scene, canvas_size)`，再调用
  `xun::draw_plan(canvas.native_handle(), plan)`；
- 真实会话中 startup 日志正常；用 `spectacle` 截屏确认标题、正文与
  `LIGHT` / `INVISIBLE / EVERYWHERE` 两列 caption 可见；
- 示例没有 LAP/World 绑定，也不把引擎变成常驻服务；它是调用方演示。


## 222. 巽为风 custom leaf（B-656，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_draw)?$' --output-on-failure
```

- `Kind::custom` 叶子通过 `Node::leaf` 命名；必须给 Fixed 或父轴有界的 Fill
  尺寸，Hug 会产生 `custom_leaf_needs_size` warning；
- `draw_plan(canvas, plan, leaf_draw)` 在画完 fill/border 后把 custom 节点
  交给回调；没有回调时返回 `LIBLIUI_RESULT_UNSUPPORTED`；
- `core.xun` 覆盖 custom 布局/名称校验；`core.xun_draw` 覆盖回调委托与
  缺少处理时的拒绝；不新增注册表/协议。


## 223. 巽为风 overlay 容器（B-657，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `Kind::overlay` 子节点共享同一内容区并从内容原点叠放；
- Hug 时 overlay 宽高取子节点最大值；Fixed/Fill 按既有约束；
- `core.xun` 覆盖两个子节点 `box.x/y` 相同且 Fill 宽度 200；
- 当前不做 per-child 对齐/偏移，catalog limitation 记录
  `no_overlay_alignment`。


## 224. 巽为风 grid 容器（B-658，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `Kind::grid` + `Layout::columns`：固定列数、`gap` 行列间距、行主序；
- 宽度 Fixed/Fill 时等分单元格；宽度 Hug 时按列内子节点最大宽度；
- 子节点宽度 Fill 可占满单元格；子节点高度 Fill 暂报
  `fill_not_supported`；
- `core.xun` 覆盖 2 列 4 个文本子节点：单元格宽度 146、第二列 x=154、
  第二行 y 大于第一行；catalog 计数更新。


## 225. 巽为风显式状态（B-659，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `Node::state` 是单一显式状态（none/hover/pressed/focused/selected/
  disabled/loading/invalid）；`state_style` 给各状态提供 typed `Style` 覆盖；
- 解析顺序：role base → node.style → 当前 state 的 StateStyle；
- `core.xun` 覆盖 `action_primary + hover` 覆盖 `text_color=danger`；
- `SetState` 已加入 patch；catalog 公布 states 与 `state_styles` feature。


## 226. 巽为风 JSON 投影（B-660，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- 新增可选头 `include/libliui/xun_json.hpp`，无第三方 JSON 依赖；
- `scene_from_json` 严格解析 Scene；未知字段、未知 kind/role/state、错误
  类型和尾随数据返回 `Error`；
- `scene_to_json`、`catalog_to_json`、`plan_to_json`、
  `validation_to_json` 提供机器表示；
- `core.xun_json` 覆盖 JSON Scene 解析、state_style 求值、Scene 输出/
  round-trip、Catalog/Plan/Validation 输出与错误路径；
- B-661 随后加入 `run_tool` 分发器；公开头计数 230。


## 227. 巽为风 JSON 工具分发（B-661，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- `run_tool(engine, theme, request_json)` 支持 `xun.catalog`、`xun.solve`、
  `xun.inspect`、`xun.validate`、`xun.patch`、`xun.diff`；
- 请求/响应都是 JSON；成功为 `ok/result`，失败为
  `ok/error{offset,path,message}`；
- `xun.patch.ops` 支持 set_text/set_role/set_size/set_padding/set_gap/
  set_style/set_state/insert_child/remove_node；
- `core.xun_json` 覆盖六种工具调用、patch 文本更新、diff 文本变化和未知工具
  错误；无网络/进程/协议。


## 228. 巽为风 measure/hit（B-662，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Engine::measure(theme, node, viewport)` 复用单节点 solve，返回 box、行盒与
  诊断；
- `hit_test(plan, x, y)` 返回最深层盒子命中；文本节点额外给 line 和
  begin_byte/end_byte；
- JSON 工具新增 `xun.measure`/`xun.hit`；`core.xun` 覆盖 20,20 命中 title 与
  root 外 miss，`core.xun_json` 覆盖两个工具；
- catalog feature 18、limitations 7。


## 229. 巽为风 radius/clip（B-663，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- `Style::radius` 经 resolve 进入 `ResolvedStyle`，draw_plan 传给公开
  fill_rect/stroke_rect；
- `Layout::clip` 进入 `SolvedNode::clip`；draw_plan 在内容区
  push_clip/pop_clip，并保证 pop 错误回传；
- `core.xun` 覆盖 overlay 的 clip/radius；`core.xun_draw` 在 root clip 下
  仍生成 prims；`core.xun_json` 覆盖 radius/clip round-trip；
- catalog feature 19、limitations 7；文本 ellipsis 仍缺。


## 230. 巽为风 overlay 对齐（B-664，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Layout::align_x/align_y` 支持 start/center/end，目前仅 overlay 使用；
- `core.xun` 验证 200x100 内容区内 80x40 子节点 center/end → x=60/y=60；
- `core.xun_json` 验证 `align_x` round-trip；
- catalog feature 20、limitations 6；移除 `no_overlay_alignment`。


## 231. 巽为风 token 词表（B-665，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `catalog()` 额外列出 22 个 ThemeColor、9 个 TextRole、6 个 spacing token；
- catalog JSON 同步 `colors`/`text_roles`/`space_tokens`；
- `core.xun` 校验数量，`core.xun_json` 校验 JSON 字段；feature 增
  `token_catalog`。


## 232. 巽为风 patch 覆盖面（B-666，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- 新增 `SetLayout`/`SetStateStyle`/`SetLeaf` 与 JSON `set_layout`/
  `set_state_style`/`set_leaf`；
- `core.xun_json` 通过一次 patch 修改 root layout（clip/align_x）、title
  state_style 和 leaf，验证 Scene JSON 输出；
- 作者字段 patch 盲区减少；app role registry 仍未实现。


## 233. 巽为风 Scene role recipes（B-667，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Scene::roles` 定义 role recipe，节点用 `Node::role_name` 引用；缺失 recipe
  产生 `unknown_role` warning；
- resolve 顺序：role base/recipe state → node.style → node state_style；
- JSON Scene `roles` 与自定义 `role` 字符串可解析/输出；patch 支持
  `set_role_name`；
- `core.xun` 覆盖 custom role 与 unknown role；`core.xun_json` 覆盖 Scene
  roles JSON；feature 增 `scene_role_recipes`，limitation 改为
  `no_global_role_registry`。


## 234. 巽为风真实窗口验收升级（B-668，2026-12-21）

```sh
cmake --build build --target libliui_xun_card_demo -j 4
env XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
  build/libliui_xun_card_demo
```

- 示例场景使用 Scene role recipe `app.title`、grid（2 列 caption）、
  custom leaf `app.badge`（回调绘制 accent pill）和 panel radius；
- 真实会话启动日志正常；`spectacle` 截图确认 title/body/两列 caption/
  圆角 pill 可见；
- 示例不引入 LAP/World 绑定，引擎默认隐形/headless。


## 235. 巽为风 Phase 1 验收（B-669，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_draw_test \
  libliui_xun_json_test libliui_xun_card_demo -j 4
ctest --test-dir build -R \
  '^(core\.xun(_draw|_json)?|core\.cpp_application|core\.abi_symbols|core\.abi_headers|core\.abi_inventory|core\.llm_api_index)$' \
  --output-on-failure
```

- Debug/Release 8 项相关 CTest 全通过；
- 真实窗口示例 `libliui_xun_card_demo` 启动并截图验证；
- 文档链接检查通过；核心 C ABI 无新增符号；
- 剩余 limitation 已写入 catalog：无全局 role registry、无 scroll/image、
  无 ellipsis、无增量布局、无 custom leaf registry、grid 高度 Fill 未支持。


## 236. 巽为风文本截断/省略号（B-670，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_draw_test \
  libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- `Layout::max_lines` + `overflow: clip|ellipsis`；
- `ellipsis` 用候选前缀 + `…` 重新测量并二分选择，末行省略号由显示串承载；
  `clip` 截断行盒并把 `SolvedNode.clip` 置真；
- 原文本仍保存在 `text_content`；显示替代串在 `text_display`，行盒
  `truncated` 可查；
- `core.xun` 覆盖两种模式，`core.xun_draw` 覆盖绘制结果，`core.xun_json`
  覆盖 JSON 输入/输出；catalog 增 `text_ellipsis`、移除 `no_ellipsis`。


## 237. 巽为风滚动视口（B-671，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test \
  libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- 新增 `Kind::scroll`、`ScrollAxis`、`scroll_x`/`scroll_y`；
- 垂直/水平滚动轴按无界测量子项，Plan 输出 scroll extent 与 clamp 后的
  偏移；越界产生 `scroll_clamped` warning；
- 绘制与 `hit_test` 都在内容区 clip 内；`core.xun` 覆盖垂直/水平、
  clamp、padding 裁剪；`core.xun_draw` 覆盖绘制；`core.xun_json` 覆盖
  JSON 解析与 Plan 输出；
- catalog kinds 7、diagnostics 21、features 24、limitations 5。


## 238. 巽为风 grid 行高 Fill（B-672，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- grid 宽高都 exact 时，非 Fill 子项先确定行高，剩余高度按行内 fill 权重和
  分配；Fill 子项最后以 forced height 测量；
- `core.xun` 验证 200x120、2 列、行权重 1/3 时行高为 35/75，且没有
  `fill_not_supported`；至少一轴 Hug 时仍不支持；
- catalog feature 25、limitations 5（`no_grid_fill_height_when_hug_axis`）。


## 239. 巽为风 row/column 对齐（B-673，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `align_x`/`align_y` 扩展为 row/column 的主轴组/交叉轴子项对齐，overlay
  语义保持不变；
- `core.xun` 验证 row 200x100 中 40x20/50x30 子项 end/end 落到
  (100,80)/(150,70)，column center/center 落到 (80,20)/(75,50)；
- 只实现 start/center/end，不含 space-between；catalog feature 增
  `container_alignment`。


## 240. 巽为风 LeafRegistry（B-674，2026-12-21）

```sh
cmake --build build --target libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun_draw$' --output-on-failure
```

- 新增调用方拥有的 `LeafRegistry`：`add`/`remove`/`contains`/`find`/`draw`/
  `size`/`clear`；`draw_plan` 增加 registry 重载，原 callback 形式保留；
- `core.xun_draw` 覆盖登记、命中、缺失 leaf 返回 `UNSUPPORTED`、移除；
- catalog feature 27、limitations 4（移除 `no_custom_leaf_registry`）。


## 241. 巽为风 patch set_roles（B-675，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- 新增 `SetRoles` 与 JSON `set_roles`，整体替换 `Scene::roles`；
- `core.xun` 验证未知 role 用 set_roles 补上 recipe 后可求解；
- `core.xun_json` 验证一次 patch 中 set_roles 输出到 Scene JSON；
- 无新增 catalog feature/limitation。


## 242. 巽为风 LayoutCache（B-676，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `LayoutCache` 由调用方拥有，保存 `Measure` 和诊断切片；`solve` 默认
  不接受 cache，显式传 `&cache` 才启用；
- 键包含节点子树签名、Env 约束、Scene roles、theme/engine 指针；命中
  跳过重测并恢复诊断，兄弟未变时可局部复用；
- `core.xun` 覆盖整树命中、修改一个子项后的兄弟复用、缓存诊断恢复；
- catalog feature 28、limitations 3。


## 243. 巽为风 grid 宽度 Hug 行高 Fill（B-677，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- grid 高度 exact 时支持行高 Fill，不再要求宽度 exact；
- 宽度 Hug 时先探测列宽，再分配剩余行高并强制 Fill 子项高度；
- `core.xun` 覆盖 width Hug 时根宽 120、行高 35/75；高度 Hug 仍不支持；
- limitation 改为 `no_grid_fill_height_when_height_hug`。


## 244. 巽为风精确文本命中（B-678，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `HitResult` 增加 `byte_offset`；`Engine::hit_test` 在节点命中后调用
  `libliui_core_text_context_text_runs_position` 返回精确偏移；
- ellipsis 显示串走 `text_display`，clip 走 `text_content`；
- `core.xun` 覆盖 title 的 byte_offset，`core.xun_json` 覆盖 xun.hit 输出；
- catalog feature 增 `text_byte_hit`。


## 245. 巽为风文本 caret/selection（B-679，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- 新增 `CaretGeometry` 与 `Engine::text_caret` / `text_selection`；
- 复用 `libliui_core_text_context_text_runs_caret/selection`，返回节点内容区
  绝对坐标；
- JSON 工具新增 `xun.caret` / `xun.selection`；`core.xun(_json)` 覆盖输出；
- catalog feature 30；无新增 limitation。


## 246. 巽为风 catalog token 数值（B-680，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- `catalog_value`/`catalog_to_json` 增加可选 `Tokens*`，输出 `space_values`；
- `xun.catalog` 工具自动附带当前 Engine 的 spacing token 数值；
- `core.xun_json` 覆盖 `space_values` 与默认 `lg=16`；
- catalog feature 31；无新增 limitation。


## 247. 巽为风收尾回归（B-681，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_draw_test \
  libliui_xun_json_test libliui_xun_card_demo -j 4
ctest --test-dir build -R \
  '^(core\.xun(_draw|_json)?|core\.cpp_application|core\.abi_symbols|core\.abi_headers|core\.abi_inventory|core\.llm_api_index)$' \
  --output-on-failure
```

- Debug/Release 各 8 项相关 CTest 通过；
- 真实 Wayland 会话启动 `libliui_xun_card_demo` 并截图确认；
- 文档链接检查 123 个文件、822 个链接、0 缺失；
- 保留 `no_global_role_registry`、`no_image`、`no_grid_fill_height_when_height_hug`，理由见设计文档 15.3。


## 248. 巽为风工具自描述与严格参数（B-682，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog JSON 输出 `tools` 数组（10 个工具，各有 tool/summary/fields）；
- 每个工具只接受自己的字段：inspect 拒绝 min_contrast，validate 拒绝 id；
- `core.xun_json` 覆盖 tools 输出与 foreign parameter 返回 `ok:false`；
- catalog feature 32；无新增 limitation。


## 249. 巽为风诊断建议与 patch_ops 目录（B-683，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Diagnostic::suggestions` 由 code 生成并在 JSON 输出；
- `xun.validate` 的高对比度阈值会触发 `contrast_low` 及 suggestions；
- `xun.catalog` 输出 14 个 `patch_ops`；
- catalog feature 34；无新增 limitation。


## 250. 巽为风工具 schema（B-684，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog tools 每个条目保留 fields 并集，增加 required/optional/types；
- 10 个工具的必填/可选字段与 JSON 类型均有静态描述；
- `core.xun_json` 覆盖 required/types 与 min_contrast:number 输出；
- catalog feature 35；无新增 limitation。


## 251. 巽为风 patch op schema（B-685，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog 新增 `patch_op_schema`，14 个 patch op 均列 required/types；
- `patch_ops` 名称表保留，二者并存；
- `core.xun_json` 覆盖 `patch_op_schema` 与 `insert_child` 输出；
- catalog feature 36；无新增 limitation。


## 252. 巽为风工具错误上下文（B-686，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- `xun.patch` 的 `revision_mismatch` 错误响应带
  `"code":"revision_mismatch"` 与 `suggestions`；
- offset/path/message 字段保持原样；解析错误仍沿用原有格式；
- catalog feature 37；无新增 limitation。


## 253. 巽为风 patch operation 定位（B-687，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- 多 op patch 的第二个 op 失败时，C++ Diagnostic 带 operation_index=1；
- JSON 错误带 `"operation":1` 与 `path: "patch.ops[1].missing"`；
- 原 offset/path/message/code/suggestions 字段保持；
- catalog feature 38；无新增 limitation。


## 254. 巽为风工具 returns 与错误上下文（B-688，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog tools 每条声明 `returns`（Plan/Scene/NodeInspection/…）；
- 未知工具、缺失工具、inspect 缺节点分别返回 `unknown_tool`、
  `missing_tool`、`node_not_found` 并带 suggestions；
- catalog feature 39；无新增 limitation。


## 255. 巽为风 scene schema（B-689，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog 输出 `scene_schema`，包含 Scene/Node/RoleRecipe/Layout/Style/
  StateStyle/SizeSpec 及 required/optional/fields；
- `core.xun_json` 覆盖 `scene_schema` 与 `SizeSpec` 输出；
- catalog feature 40；无新增 limitation。


## 256. 巽为风 catalog 诊断建议（B-690，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog diagnostics 条目带静态 `suggestions`；
- `core.xun_json` 覆盖 catalog suggestions 与 `give the parent axis` 文案；
- catalog feature 41；无新增 limitation。


## 257. 巽为风修复闭环测试（B-691，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- 初始 Hug column + width Fill 子项：`unbounded_fill` 诊断带 suggestions；
- 读取 suggestions 后，用 `SetLayout` patch 根宽度为 Fixed 300；
- 重新 solve 后 `unbounded_fill` 消失；
- 证明 catalog/诊断建议不是不可执行的文案。


## 258. 巽为风结果 schema（B-692，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog 增加 `result_schemas`，覆盖 Plan、SolvedNode、Box、TextBlock、
  TextLineBox、ResolvedStyle、TextStyle、TextShadow、Rgba、Diagnostic、
  Validation、NodeInspection、PlanDiff、NodeDelta、Measurement、HitResult、
  CaretGeometry；
- `core.xun_json` 覆盖 result_schemas/SolvedNode/HitResult 输出；
- catalog feature 42；无新增 limitation。


## 259. 巽为风工具 envelope schema（B-693，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- catalog 增加 `tool_envelopes`：success、error、ToolError；
- `core.xun_json` 覆盖 `tool_envelopes` 与 `ToolError`；
- catalog feature 43；无新增 limitation。


## 260. 巽为风 schema 一致性测试（B-694，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- 测试解析真实 catalog 响应与 Plan JSON；
- 对照 `result_schemas` 的 required/optional 检查 Plan 与 SolvedNode
  字段集合，既不允许缺失必需字段，也不允许未声明字段；
- 无新增 feature/limitation；防止静态 schema 与实现漂移。


## 261. 巽为风输入/包装 schema 一致性（B-695，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- 解析真实 Scene JSON 后，验证 `scene_schema.Scene`/`Node` 的 required/
  optional 与实际字段一致；
- 验证成功响应命中的 `tool_envelopes.success`；
- 验证错误响应及其 `error` 对象命中的 `tool_envelopes.error`/`ToolError`；
- 无新增 feature/limitation。


## 262. 巽为风工具错误码索引（B-696，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- `tool_envelopes.ToolError.code_values` 包含 `missing_tool`、
  `unknown_tool` 与所有 diagnostic codes；
- `core.xun_json` 覆盖 `code_values` 与 `missing_tool` 输出；
- catalog feature 44；无新增 limitation。


## 263. 巽为风 catalog 自检（B-697，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- 每个 tool：`fields == required ∪ optional`、`types` 键集合等于 `fields`、
  `required`/`optional` 不相交；
- `patch_ops` 名称集合等于 `patch_op_schema` 键集合；
- 无新增 feature/limitation。


## 264. 巽为风 role recipe 校验（B-698，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- Scene::roles 中空名产生 `empty_role_recipe_name`；
- 重名产生 `duplicate_role_recipe` warning，附带 suggestions；
- `core.xun` 覆盖两条诊断；catalog diagnostics 23、features 45。


## 265. 巽为风 image 节点（B-699，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test \
  libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- `Kind::image` + `Node::image` 引用资源名，必须 Fixed 或有界 Fill 尺寸；
- `ImageRegistry` 由应用持有，`DrawResources` 组合 image 与 custom leaf
  registry；缺少纹理返回 `UNSUPPORTED`；
- `core.xun` 覆盖 image 资源名/box 与空名诊断；`core.xun_json` 覆盖解析/
  输出/求解；`core.xun_draw` 覆盖缺失纹理与 null texture 拒绝；
- catalog kinds 8、diagnostics 26、features 46、limitations 2（移除
  `no_image`）。


## 266. 巽为风 image schema 一致性（B-700，2026-12-21）

```sh
cmake --build build --target libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun_json$' --output-on-failure
```

- 解析 image Scene/Plan 的真实 JSON；
- 验证 `scene_schema.Node` 与 `result_schemas.SolvedNode` 接受 image 字段且
  无未声明字段；
- 无新增 feature/limitation。


## 267. 巽为风 card demo 接入 image（B-701，2026-12-21）

```sh
cmake --build build --target libliui_xun_card_demo -j 4
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
  ./build/libliui_xun_card_demo
```

- demo 在首帧用公开 `Canvas::create_texture` 生成 64x32 渐变测试纹理；
- `ImageRegistry` 注册 `card.artwork`，`DrawResources` 同时携带 badge 的
  custom leaf callback；
- Scene root 增加 `Kind::image` 的 88px 高 banner；真实 Wayland 会话用
  `spectacle` 截屏确认 image、标题、body、grid 与 badge 可见。


## 268. 远端会话设置同步与 full_access 免审批（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R '^jing\.rpc$' --output-on-failure
```

- `jing.rpc` 在 RPC 模式下发送 `settings.set`（`permission_mode=full_access`），
  响应与 `get_state` 都返回 `full_access`，`state` 广播带 `permission_mode`；
- 非法 `permission_mode` 被拒绝；`model`/`reasoning_effort` 同时可设；
- 切到 full_access 后，假模型请求 `shell` 工具时不再出现
  `approval_request`，直接执行并返回回答；
- `session_settings` 表按当前 session_id 持久化 `permission_mode` 与
  `reasoning_effort`。


## 269. fs_edit 原子替换、路径锁与 unixd rename/remove（2026-12-21）

```sh
cmake --build build --target libliui_jing_agent_test libliui_unixd -j 4
ctest --test-dir build -R '^(jing\.agent|jing\.remote_fs_edit|unixd\.protocol)$' --output-on-failure
```

- `jing.agent`：fs_edit 结果带 `atomic:true`；保留原文件 `mode`（0755）；
  目录中没有 `.jing-tmp-*` 残留；通过包装 FileProvider 在读到 EOF 后追加
  内容模拟并发写入，fs_edit 必须拒绝且不改动对方内容；两个线程各自用
  Agent 并发编辑同一文件，锁按 canonical path 串行化，两个修改都保留；
- `jing.remote_fs_edit`：`--mode rpc --unix-socket` 经 unixd
  RemoteFileProvider 做 fs_edit，验证 `atomic:true`、内容、mode（0750）、
  无临时文件残留；
- `unixd.protocol`：`file.rename`（`from`/`to`/可选 `mode`，chmod 后覆盖
  目标）、`file.remove`（`ENOENT` 幂等）以及 `LIBLIUI_UNIXD_MAX_OPEN_FILES=2`
  时第三个 `file.open` 返回 `too many open file handles`，关闭一个句柄后
  可再次打开。


## 270. ABI 方法论口径整理（B-702，文档，2026-12-21）

```sh
python3 scripts/check_docs_links.py
git diff --check
```

- 统一 README、PRINCIPLES、ABI-POLICY、API-STYLE、DEVELOPMENT、
  ARCHITECTURE、PUBLIC-UI-CONTRACT、MAINTENANCE、LLM 入口/词表、JING、
  DESKTOP、THEMING、CANVAS-CONTRACT、XUN、IMPLEMENTATION-STATUS 与
  AGENTS 的 ABI 口径；
- ABI 方法论 = 快照、验证、索引、差异；不设冻结目标；
- “相容性” = 人类与 LLM 依据公开材料可编译、可运行、可测试的公共契约
  相容性，不是旧二进制永久可用；
- 不改代码、ABI、World 或 LAP；历史冻结记录保留在 `docs/history/`。

## 272. 文档块级样式与 Markdown 渲染（2026-12-21）

```sh
cmake --build build --target libliui_ui_canvas_test libliui_jing_markdown_test libliui_jing -j 4
ctest --test-dir build -R '^(ui\.canvas_cpp|jing\.markdown|ui\.abi_headers|core\.abi_headers)$' --output-on-failure
```

- `ui.canvas_cpp`（test_document.cpp）：CODE 块高度 +2*pad_y、宽度含两侧
  pad_x；QUOTE 块高度 +2*pad_y；RULE 高度 = spacing + 1px；CODE 内边距内
  position_at 不命中、文本区内命中；32 字节旧块（无 style 字段）仍可
  measure；未知 style 位与 RULE 带 runs 返回 INVALID_ARGUMENT；带样式的
  draw 与 draw_selection 成功；
- `jing.markdown`（tests/jing/markdown_test.cpp）：标题级别→
  title/heading/lead 且 bold；行内 bold/mono/link 与标记剥离；围栏代码块
  语言标签 + CODE 样式 + 保留行/去围栏；列表 bullet/编号/嵌套缩进；引用
  QUOTE + 暗色文本；RULE 空块；GFM 表头/行；未闭合围栏到结尾、未匹配
  `*` 保持字面；
- 真实窗口：`--agency` 提愿 + 假模型返回 Markdown，`render.snapshot` 抓帧
  OCR 可见 标题、列表、引用、表格、代码块、链接文本，帧内存在 CODE 底色
  与描边颜色。


## 271. 审批按钮、挂起重放、跨进程 fs_edit 锁（2026-12-21）

```sh
cmake --build build --target libliui_jing libliui_unixd libliui_jing_agent_test -j 4
ctest --test-dir build -R \
  '^(jing\.(agent|rpc|rpc_pending_replay|remote_fs_edit|agency)|unixd\.protocol)$' \
  --output-on-failure
```

- `jing.agent`：fs_edit 结果含 `context` 且含 `2 | BETA`；经符号链接编辑时
  链接保留、目标内容更新；fork 的子进程持 `lock_path` 时父进程锁等待
  （≥350ms）且子进程正常退出；并发/原子替换/mode 保留用例保持通过；
- `jing.rpc`：等待审批时 `get_state` 返回 `approval_pending=true`、
  `approval_command` 为待审批命令、`question_pending=false`；
- `jing.rpc_pending_replay`：A 发起回合并停 pending approval；B 中途经
  `rpc-server.sock` 接入，先收到服务端重放的 `approval_request`，
  `get_state` 显示 pending 字段；B（非持锁者）发 `approval allow` 成功，
  A/B 都收到 `turn_finished`，之后 `approval_pending=false`；
- `unixd.protocol`：`file.open` 对 flags=0、未知位（1<<4、1|1<<20）返回
  错误；`jing.remote_fs_edit` 经 unixd 的 `file.lock`/`file.unlock` 路径
  完成原子编辑（mode 0750、无临时文件）；
- `jing.agency`：manifest 命令含 `approval.allow_turn`、
  `approval.remember`，World 含对应 `jing.approval.*` 按钮节点。

## 273. 思考过程折叠、附件展开、工具成组与 diff 着色（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\.(render|process_fold|scroll)$" --output-on-failure
```

- `jing.render`（tests/jing/test_jing_render.py）：真实窗口 `--agency` +
  假模型先 reasoning + `shell` 调用输出 unified diff（经 `approval.allow`），
  再返回超过 16 KiB 的长回答；验证 `jing.message.*` 里思考过程条目保留
  `[工具]`/`[结果]` 全文、助手条目变为 artifact 预览；默认会话被折叠成
  摘要行（滚动高度很小）；点击思考过程摘要 → 状态“已展开思考过程”且内容
  高度增长，点击标题行 → “已收起思考过程”恢复；滚到底部点击“展开全文” →
  “已展开附件全文”且内容高度增至全文；
- `jing.process_fold`：400 行推理完成后会话不再撑出滚动高度（折叠为摘要行），
  World 节点仍保留完整推理文本；
- `jing.scroll`：流式长回答在流结束后保持用户滚动位置（改为 content 流生成
  可滚动长回答，配合折叠后的会话布局）；
- 布局高度在一帧内变化（后台测量或折叠/展开）后会把 `world_dirty_` 置真，
  World 的 `jing.chat` 滚动范围在无新输入事件时也会刷新。

## 274. 标题去噪：时间戳尾部弱化与标题层级统一（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `add_entry_blocks` 的条目标题改为多 run 段落：频道前缀（faint caption）、
  标题（label，按条目类型着色）、`· 附件`（faint caption）、尾部 `  MM-DD HH:MM:SS`
  时间戳（faint caption）；时间戳不再以 label 样式顶在标题前；
- 过程摘要行保持「▸/▾ 思考过程 … + 尾部 faint 时间」的一致写法；工具结果
  `↳` 续行不变；
- 全部 `jing.*` 测试通过（标题文本仍由 entry.title 提供，World 节点值不变）。

## 275. 代码块/消息复制按钮与剪贴板链接动作（2026-12-21）

```sh
cmake --build build --target libliui_jing_markdown_test libliui_jing -j 4
./build/libliui_jing_markdown_test
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `jing.markdown`（tests/jing/markdown_test.cpp）：围栏代码块标题行现在是
  两个 run（语言 + `  复制` accent 下划线 link `jing-copy-code:<n>`），无
  语言围栏只有 `复制` 一个 run；`code_blocks()` 按渲染顺序返回围栏代码块
  （多块用例 `sh`/`cpp`）；未闭合围栏仍带复制链接并跑到结尾；
- 修复：label 的 `copy_text`/`copy_link` 字符串必须活到
  `add_owned_runs` 拷贝完成（先前局部块作用域导致 link string_view 悬空）；
- 聊天/控制流点击分派：离屏 `DocumentHitTester::link_at` 命中 `复制` 链接
  后调用 `window->copy_text`，状态栏“已复制代码”/“已复制此条”；用户与助手
  消息末尾增加 `复制本条` 链接；`toggle_entry_at` 改为按 block 文本识别
  “展开全文/收起全文”，避免复制页脚影响附件展开点击；
- 全部 `jing.*` 测试通过。

## 276. 聊天链接点击打开浏览器（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `activate_document_link` 在复制链接之后处理 `http://`/`https://`/`mailto:`
  链接：复制 URL 后在 detached `std::thread` 调用 `jing::open_external_url`
  （`deepseek_account.cpp` 的 `open_browser` 移出匿名命名空间并导出声明，
  `xdg-open` 失败回退 `gio open`）；状态栏立即显示“正在打开链接…”，
  UI 线程不等待启动器退出；
- 未知 scheme 返回未命中，继续走原有的文本选择/折叠点击路径；
- 全部 `jing.*` 测试通过。

## 277. 工具结果 JSON 着色（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `add_entry_blocks` 的工具 JSON 分支从纯文本 `add_display_text` 改为
  `add_json_text`：按行词法切分，键（引号串后跟冒号）accent、字符串值
  wood、数字 water、true/false fire、null text_dim、标点与空白 text_dim；
  缩进与换行结构保持 `dump(2)` 的逐行段落；
- 全部 `jing.*` 测试通过。

## 278. 长 shell 输出默认折叠头尾与点击展开（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `fold_process_display` 增加尾部说明参数（默认仍为“；完整内容保存在会话
  记录中”）；`add_shell_display_blocks` 增加 `expanded` 参数，未展开时对
  stdout/stderr 用 4000 字节/40 行阈值做头 12 行/2200 字节 + 尾 12 行/
  2200 字节折叠，标记“；点击展开完整输出”；
- `parse_shell_display` 与 `shell · stdout`/`shell · stderr` 流条目在超阈值
  时追加 `▸ 展开完整输出` / `▾ 收起完整输出` 链接
  （`jing-toggle-shell:<id>`）；点击切换 `expanded_shell_entries_` 并失效
  文档缓存，状态栏“已展开完整输出”/“已收起完整输出”；
- `EntryViewCache::document_signature` 增加 shell 展开位（128）；
- 全部 `jing.*` 测试通过。

## 279. 流式思考与正文视觉区分（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `add_entry_blocks` 对 live process 条目走独立分支：accent 小字
  `✳ 正在思考 · <标签>` 标题 + 单块 QUOTE 样式（dim body、左竖条、缩进
  12px），超过 64 KB/800 行用 `fold_process_display` 折并注明“；完整内容
  会写入回合记录”；
- live assistant 条目在标题后加 accent 小字 `正在回答…`；
- 全部 `jing.*` 测试通过（`jing.stream`/`jing.scroll`/`jing.process_fold`/
  `jing.render` 均不受影响）。

## 280. 搜索命中在聊天文本中高亮（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `EntryRenderContext` 增加 `search_query`（指向 `search_highlight_query_`，
  draw 时从搜索框 trim 得到）；`document_signature` 混入查询哈希，查询变化
  会使缓存文档重建；`document_for_slot` 在 `add_entry_blocks` 之后调用
  `highlight_document_builder`；
- 高亮算法：按空白拆词、ASCII 大小写不敏感、同一位置取更长词，把命中的 run
  片段改成 `metal` 色 + 下划线（不设 bold，避免字宽变化影响缓存高度），
  保留原 role/mono/link；无 run 的 RULE 块与空段落原样保留；
- 全部 `jing.*` 测试通过。

## 281. 多模态截图/图片内联显示（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `SessionStore::artifact_info(id)` 返回 artifacts 行的 id/size/media_type/
  created_at；
- `lookup_image_thumb()` 解析工具结果 JSON（desktop_observe 的 artifact_id、
  width/height、media.artifact.media_type / media.mime / format），识别
  image/bgra8（需 stride）与 image/png，按 session+entry 缓存查找结果；
- `add_entry_blocks` 在条目末尾追加 `图片 W×H · 类型 · 附件 id` 说明行与
  QUOTE 样式占位块（pad_y=70，caption 单行 + 140px 预留）；`draw_entries_view`
  新增 overlay 回调，按 caption 实测行高定位占位区并叠加缩略图：libpng
  png_image 解码 PNG 或 BGRA→RGBA 转换，等比缩放到最高 132px、圆角 6px，
  解码与纹理各缓存 8 张，纹理失效时移除缓存重试；
- 全部 `jing.*` 测试通过。

## 282. 消息编辑重发、单条导出与会话重命名（2026-12-21）

```sh
cmake --build build --target libliui_jing_session_test libliui_jing -j 4
./build/libliui_jing_session_test
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `jing.sessions`（session_store_test.cpp）新增 rename/truncate 用例：
  `rename_session` 去空白后更新当前标题与摘要列表，空标题被拒且不改状态；
  `truncate_from_entry` 删除指定用户消息及之后事件、operations 与检查点，
  返回消息文本，恢复该消息前的 Agent 历史，保留更早检查点；截断后追加消息
  复用被删的 seq 号；assistant 条目不接受截断；截断首条用户消息后会话为空、
  标题回到“新对话”、历史回到空数组；
- 主窗口：右键用户消息新增“编辑并重发”（走 truncate_from_entry，文本回填
  输入框），右键任意条目新增“导出此条”（写 exports/<session>-entry-<id>.md）；
  会话右键菜单新增“重命名”及模态输入对话框（TextField + 光标，Enter 保存 /
  Esc 取消 / Ctrl+A / 粘贴 / 输入法），World 增加
  `jing.session_menu.rename` 节点；
- 全部 `jing.*` 测试通过。

## 283. 每回合耗时/模型/缓存命中行（2026-12-21）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test libliui_jing_session_test -j 4
./build/libliui_jing_session_test
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- agent usage 事件新增 `elapsed_ms`（该次模型请求耗时）与
  `cached_prompt_tokens`（优先 `prompt_tokens_details.cached_tokens`，
  回退 DeepSeek 的 `prompt_cache_hit_tokens`）；
- GUI 在 usage 事件累计每回合请求数、prompt/completion/cached tokens、
  模型耗时与模型名；`turn_finished` 时追加一条 `Entry::Kind::meta`
  “回合统计”条目：`耗时 …（模型 …）· 模型 <name> · 输入 … · 缓存命中 … (N%)
  · 输出 … tokens · N 次请求`；meta 条目不显示标题头/折叠/复制页脚；
- `Entry::Kind` 增加 `meta`，session_store/session_recall/memory_service 的
  kind 名称映射同步；
- `jing.render` 的假模型流新增 usage chunk（prompt 2000 / cached 1500 /
  completion 300），断言“回合统计”World 节点包含 `模型 fake-model`、
  `缓存命中 1.5K (75%)`、`耗时 `、`输出 300 tokens`；
- 全部 `jing.*` 测试通过。

## 284. 后台并行任务在聊天中的呈现（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\.parallel$" --output-on-failure
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `BackgroundTurn` 记录 title、started_at、activity；`handle_background_event`
  按事件类型更新 activity（思考/回答/模型请求/压缩/重试/工具调用/处理结果/已回复）；
- 聊天区底部新增后台任务条（最多 3 行，预留视口高度，行显示标题、运行秒数、
  活动与“切回”，点击 `open_conversation`）；World 暴露 `jing.background` 与
  `jing.background.<session_id>`（invoke 切回）；
- 后台回合完成且不是当前会话时，在当前聊天流追加 `Kind::meta` 提示行；
- `jing.parallel` 断言 `jing.background` / `jing.background.<A>` 节点存在并通过
  `act invoke` 切回 A；
- 全部 `jing.*` 测试通过。

## 285. 远程会话 artifact 读取与镜像缓存（2026-12-21）

```sh
cmake --build build --target libliui_jing libliui_jing_session_test -j 4
./build/libliui_jing_session_test
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `SessionStore::set_entry_artifact(session_id, seq, artifact_id)` 回填条目
  artifact 引用（DB 行 + 当前会话内存 entries 与快照失效）；
  `cache_artifact(id, media_type, data)` 把远端取回的 blob 写入 mirror 的
  `blobs/<id>`（0600 临时文件+fsync+rename）与 artifacts 行，拒绝含路径
  字符的 id；`jing.sessions` 新增对应往返用例；
- 远程 server 新增 `artifact.read {artifact_id, offset?, max_bytes?}`：
  返回 base64 数据、bytes/total_bytes、media_type，max_bytes 上限 16 MiB，
  只读且不受会话锁限制；`session.entries` 镜像时保留 `artifact_id` 并调用
  `set_entry_artifact`；
- 客户端：展开附件在 mirror 读不到 blob 时经 `send_async(artifact.read)`
  请求（状态“正在从远端读取附件…”），响应到达后 cache_artifact 并自动展开
  目标条目；图片缩略图解码缺 blob 时同样异步拉取，成功后失效解码/纹理缓存
  重绘；请求去重（inflight 集合）；失败在状态栏提示；
- 全部 `jing.*` 测试通过。

## 286. 底部工具栏按钮碰撞修复（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\.(agency|jobs|desktop_control)$" --output-on-failure
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- `composer_toolbar_rects()` 统一计算四个工具按钮：发送/模型/权限从右向左
  固定间距 8px 排布，桌面控制按钮取剩余宽度（200 起步，最小 132，随后
  依次压缩权限/模型/发送）；默认 1180px 窗口下桌面控制 240..406、权限
  414..544、模型 552..752、发送 760..840，无重叠；
- 内宽不足（< 522px）时工具栏折两行，输入卡高度 164→204；
- `jing.agency` 新增断言：四个按钮候选矩形两两不相交。

## 287. 时间戳乱码修复与工具条目默认折叠（2026-12-21）

```sh
cmake --build build --target libliui_jing -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- 修复标题时间戳乱码：`add_entry_blocks` 中 process 摘要行与统一标题行的
  `time_text` 原先是 `if` 块内的局部 `std::string`，`runs` 里的
  `DocumentRun::text`（string_view）在 `add_owned_runs()` 拷贝前已悬空；
  现把 `time_text` 提到分支外层作用域，保证存储活到拷贝完成；
- 工具条目默认折叠：`tool_entry_collapsible()` 判定 `Kind::tool` 且非
  shell stdout/stderr 流片段；未展开时渲染单行摘要（`▸`/`↳` + 标题 +
  正文首行摘要 48 字节 + 时间 + `（点击展开）`），点击切换
  `expanded_tool_entries_`（状态栏“已展开/已收起工具条目”），展开后显示
  `（点击收起）` 并走原有完整渲染（JSON 着色、shell 折叠、缩略图、附件页脚）；
  文档签名增加展开位（256）；折叠时跳过图片缩略图查找与 overlay 占位；
- `jing.render` 增加断言：`jing.log` 顶部工具条目点击展开/再点标题收起。

## 288. 公共窗口移动、窗口菜单与透明输出（2026-12-21）

```sh
cmake --build build -j 8
# 需要真实 Wayland 会话
ctest --test-dir build -R '^(core\.window_state)$' --output-on-failure
ctest --test-dir build -R '^(core\.abi_symbols|core\.abi_headers|core\.llm_api_index)$'
```

- 背景：独立项目 `yinpanqimen`（阴盘奇门前端）要做客户端装饰的圆角窗口与外框
  阴影。`set_shadow` 的边距与 `set_decoration_mode(client_side)` 已就绪，但帧
  清屏固定为不透明黑 `{0,0,0,1}`（`src/core/window.cpp`），边距区与圆角外是
  黑的；`move` / `show_menu` 在内部 `wl::Window` 已有，公开 C API 没有暴露。
- 新增三个公开接口（C 与 C++26 封装）：
  - `libliui_core_window_move`：交互式移动（`xdg_toplevel.move`，用最近一次
    输入 serial），要在指针按下回调里调用；
  - `libliui_core_window_show_menu(window, x, y)`：入参是窗口内容坐标，内部加
    上阴影边距再交给合成器；
  - `libliui_core_window_set_transparent(window, bool)`：帧清屏在 `{0,0,0,0}` 与
    `{0,0,0,1}` 之间切换，**默认仍不透明**；切换后请求一帧。
- present 通道不需要改：`Kind::present` 图元只做采样 + `encode_output`（保留
  alpha），混合是预乘 over，swapchain 在支持时用
  `VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR`。
- `core.window_state` 增加 `set_transparent` 开关断言；`move` / `show_menu` 依赖
  输入 serial，未在测试里调用。
- 新增 3 个 core 符号进入 `core.abi_symbols` / `core.abi_headers`；公共 C 头数量
  和共享 target 数量不变；`docs/LLM-API-INDEX.md` 已重新生成。
- 2026-12-21 实测：`core.window_state` 与 core ABI 测试通过；yinpanqimen 的帧
  探针里阴影边距区像素 alpha 随距离衰减（`-6px` 处 34、`-14px` 处 8、`-27px`
  处 1），圆角外 alpha 为 0。


## 289. 巽为风 hit_transparent 命中透明（B-703，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- 新增 `Node::hit_transparent` / `SolvedNode::hit_transparent`；节点及其子树
  不参与 `hit_test`，不影响布局和绘制；
- JSON 解析/输出与 scene_schema/result_schemas 同步；
- `core.xun` 覆盖有/无 hit_transparent 的遮挡节点，`core.xun_json` 覆盖解析/
  输出；feature 增 hit_transparent（47）。


## 290. 巽为风 leaf 绘制错误隔离（B-704，2026-12-21）

```sh
cmake --build build --target libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun_draw$' --output-on-failure
```

- 新增 `DrawIssue`/`DrawReport`；custom/image leaf 失败只跳过该节点，兄弟与
  后续子树继续绘制；
- 报告节点 id、结果码和消息；无 report 的旧重载仍返回首个错误；
- `core.xun_draw` 覆盖一个未注册 leaf + 一个正常 leaf，断言后者仍被绘制、
  report 只记录失败节点；feature 增 draw_report（48）。


## 291. 巽为风 HitResult 命中链（B-705，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `HitResult::chain` 记录“最深层 → 祖先 → 根”；hit_transparent 节点不出现
  在链中；
- `core.xun` 覆盖普通遮挡与透明遮挡后的链；`core.xun_json` 覆盖 `xun.hit`
  输出 chain；feature 增 hit_chain（49）。


## 292. 巽为风文本块对齐（B-706，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- Style 增加 `text_align`（start/center/end）；`ResolvedStyle` 输出；
  JSON `Style` 解析/输出与 scene_schema 同步；
- 文本块内容盒按对齐位置收窄，绘制、hit、caret、selection 共用该坐标；
- `core.xun` 覆盖 center/end 内容盒与命中 line，`core.xun_json` 覆盖解析/
  输出；feature 增 text_align（50）。


## 293. 巽为风 LayoutCache 覆盖 text_align（B-707，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `cache_append_style` 补入 `text_align`，避免同一缓存中旧对齐结果复用；
- `core.xun` 在同一 LayoutCache 下改 `text_align`，断言 content 坐标随新样式
  改变且缓存未返回旧测量。


## 294. 巽为风 layout_exempt 浮层/背景（B-708，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Node::layout_exempt` 不参与父级 flow/gap/溢出；父级定尺寸后按父内容盒测量
  与放置，原 child 顺序保留；
- `core.xun` 在 Hug column 中放正常 text + Fill overlay exempt，断言根高只由
  正常子节点决定、exempt 拿父内容尺寸；`core.xun_json` 覆盖解析/输出；
  feature 增 layout_exempt（50→51）。


## 295. 巽为风文本 span 分段着色（B-709，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Node::spans` 提供 `{text, text_color?}` 分段；颜色不影响文本几何，
  measurement/hit/caret/selection 仍按整段文本；
- SolvedNode 输出 `text_spans`（解析后的颜色），JSON/scene_schema/
  result_schemas 同步；`SetText` 清除 spans；
- `core.xun` 覆盖 spans 文本拼接与颜色，`core.xun_json` 覆盖解析/输出；
  feature 增 rich_runs（52）。


## 296. 巽为风 Layout::aspect 宽高比（B-710，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Layout::aspect` 在 width 明确时推导 height，在 height 明确时推导 width；
  两轴都明确时不改动；非正/非有限触发 `aspect_invalid` warning；
- `core.xun` 覆盖 Hug column 内 Fill grid aspect=1 推导为 300×300，以及
  aspect=0 的诊断；`core.xun_json` 覆盖解析/输出；feature 增 aspect_ratio
  （53），diagnostics 增 aspect_invalid（27）。


## 297. 巽为风 text_scale 字号缩放（B-711，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Style::text_scale` 缩放解析后的 TextRole 字号；非正/非有限报告
  `text_scale_invalid` warning；不自动按容器 shrink-to-fit；
- `core.xun` 覆盖 0.5 后解析字号减半与 0 值诊断，`core.xun_json` 覆盖
  解析/输出；feature 增 text_scale（54），diagnostics 增
  text_scale_invalid（28）。


## 298. LAP 截图编码在透明窗口上避免逐像素（B-712，2026-12-21）

```sh
python3 tests/core/test_lap_robustness.py scripts/lap
ctest --test-dir build -R '^core\.lap_(robustness|client)$' --output-on-failure
```

- `write_bgra_png` 保留整行不透明快速路径；透明窗口先快速交换整行通道，
  只对透明边带/非连续 alpha 区间做反预乘；
- 新增 3×1 的“透明-不透明-透明”和“不透明-半透明-不透明”回归，确保结果与
  旧逐像素算法字节一致；
- 合成 2244×1434（28px 透明边距 + 圆角阴影）本机约 2.03s → 0.43s；输出仍
  为同一 PNG 尺寸/字节；不改变 LAP 协议或认证。


## 299. 巽为风文本自动缩小（B-713，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Layout::shrink_text` 只在高度确定时生效；从 1.0 按 5% 步进试到
  `min_text_scale`（默认 0.5），选择第一个不超过内容高度的文本块；
- `core.xun` 覆盖固定 1px 高文本缩到 min 0.25、解析字号变为基线的 25%；
  `core.xun_json` 覆盖 shrink_text/min_text_scale 解析与输出；feature 增
  text_shrink（55），复用 text_scale_invalid（28）。


## 300. LAP 捕获代次与宿主契约（B-714，2026-12-21）

```sh
cmake --build build --target libliui_agency_frame_snapshot_test -j 4
ctest --test-dir build -R '^core\.agency_frame_snapshot$' --output-on-failure
```

- 参考 `AgencyFrameSnapshot::frame_generation()` 从 0 开始，每次被接受的
  `set_frame` 递增，非法像素/零尺寸不递增；`render.snapshot` 结果附带该代次；
- 新增 `core.agency_frame_snapshot` 覆盖三组断言；同步 AGENCY-PROTOCOL
  的动作后同步、`time.control` 与缓存帧宿主契约；不改 LAP 协议方法或 ABI。
- 验收：用第 88fa232 之后的 libliui 头重建 yinpanqimen 后，
  `yinpanqimen --selftest --quit-after-ms 25000` 的 70 帧全部通过；
  `scripts/lap_smoke.py` 30 项 PASS（含 2244×1434 截图）。


## 301. 公开动画原语（B-715，2026-12-21）

```sh
cmake --build build --target libliui_ui_core_test -j 4
ctest --test-dir build -R '^ui\.core_state$' --output-on-failure
python3 tests/core/check_llm_api_index.py --check
```

- 新增 header-only `include/libliui/ui/motion.hpp`：`Bezier`、`Spring`、
  `ease`；内部 `ui/motion.hpp` 改为转发 include，删除 `ui/motion.cpp`；
- `tests/ui/test_ui_core.cpp` 改为直接包含公开头，并增加
  `Spring::settled` 断言；不新增 C ABI 符号，公开头列表与 LLM API 索引同步；
- yinpanqimen 的 `src/motion.hpp` 改为公开头别名，保留自己的 `pace`
  常量；应用帧泵和节点动画值仍由宿主写入。


## 302. 主题颜色覆盖（B-716，2026-12-21）

```sh
cmake --build build --target libliui_ui_theme_c_test libliui_ui_theme_test -j 4
ctest --test-dir build -R '^(ui\.theme_c|ui\.theme_cpp|ui\.abi_symbols|ui\.abi_headers)$' --output-on-failure
```

- `libliui_ui_theme_with_color` / `Theme::with_color` 复制内置主题并覆盖一个
  基础颜色 token（`accent`、`bg`、五行色等）；`on_accent`、`faint`、`line`、
  `surface_edge`、`fill` 是派生 token，写入返回 `UNSUPPORTED`；
- 源主题不变，返回新句柄；颜色分量要求有限且在 `[0,1]`，非法参数返回
  `INVALID_ARGUMENT`；C/C++ 测试覆盖成功、源不变、派生拒绝和非法颜色；
- UI ABI symbol/头快照与 `LLM-API-INDEX` 重新生成；不改内置 Light/Dark
  的取值，也不增加主题文件格式。


## 303. 巽为风 rich runs 按 span 指定 TextRole（B-717，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- `TextSpan` 增加可选 `text_role`；每个 span 解析成独立 `TextStyle`，
  `SolvedNode::text_spans` 输出 role 和解析后的 style；测量/行盒/绘制/hit/
  caret/selection 使用多 run；
- `core.xun` 覆盖 caption/display 两种 span 的字号不同与 caret 几何；
  `core.xun_json` 覆盖 `text_role` 解析、输出和 `style`；`core.xun_draw`
  保持通过；catalog limitation 增
  `rich_runs_ellipsis_or_shrink_fallback`（3 条）；
- 省略号显示和 `shrink_text` 仍回退基础样式，作为明确限制记录。


## 304. rich runs 覆盖省略号与 shrink_text（B-718，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- 省略号候选按 span 前缀构造 runs，生成 `text_display_spans`；绘制与
  hit/caret/selection 使用显示 span，不再回退基础样式；
- `shrink_text` 在每个候选比例上复制并缩放所有 span 的解析样式，保持
  role/颜色；移除 `rich_runs_ellipsis_or_shrink_fallback`，catalog
  limitations 恢复 2 条；
- `core.xun` 覆盖 rich 省略号显示 span 文本与 shrink 后 caption span 缩到
  0.25；`core.xun_json` 覆盖 `text_display_spans` 输出；JSON/Measurement
  schema 同步。


## 305. Style ColorMix 颜色插值（B-719，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- Style 增加 `text_mix` / `fill_mix` / `border_mix`（`ColorMix{from,to,amount}`），
  解析成线性 sRGB 插值颜色；amount 越界或非有限产生
  `color_mix_invalid`（diagnostics 29）；
- `core.xun` 覆盖 text/accent 0.5 混合后的红蓝分量与 amount=1.5 的诊断；
  `core.xun_json` 覆盖 `text_mix` 解析/输出；feature 增 color_mix（56）；
- yinpanqimen 导航文字去掉两层 text overlay，改用单节点 `text_mix`。


## 306. Theme 全 token 覆盖（B-720，2026-12-21）

```sh
cmake --build build --target libliui_ui_theme_c_test libliui_ui_theme_test -j 4
ctest --test-dir build -R '^(ui\.theme_c|ui\.theme_cpp|ui\.abi_symbols|ui\.abi_headers)$' --output-on-failure
```

- `with_color` 现在接受全部 22 个颜色 token；派生 token 的覆盖保存为内部
  optional 字段，源主题不变；新增 `with_metric` 覆盖 10 个度量 token；
- 颜色分量必须有限且在 [0,1]，度量必须有限且非负；C/C++ 测试覆盖派生
  faint、custom radius、源不变、负值拒绝；
- 新增 UI ABI 符号 `libliui_ui_theme_with_metric`，头快照与 `LLM-API-INDEX`
  同步；不修改内置 Light/Dark 或主题文件格式。


## 307. custom leaf 到 ui::Canvas 的帧内桥接（B-721，2026-12-21）

```sh
cmake --build build --target libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun_draw$' --output-on-failure
```

- `core::Canvas::from_native(libliui_core_canvas*)` 返回非拥有帧内视图；
  `core.xun_draw` 覆盖原始句柄往返；
- custom leaf 可 `Canvas::from_native` → `ui::Canvas` 调用 `ui::*`；
  yinpanqimen 的 `draw_hairline` 改用 `ui::Canvas::draw_separator`，selftest /
  lap_smoke / 截图复验；
- 不改变 C ABI；ui 控件仍未进入 Scene 节点树，保持回调式边界。


## 308. 字体族公开入口（B-722，2026-12-21）

```sh
ctest --test-dir build -R '^(core\.cpp_application|core\.xun_draw|core\.abi_symbols|core\.abi_headers|core\.abi_inventory|core\.llm_api_index)$' --output-on-failure
```

- `libliui_core_text_context_create_with_fonts` 与 `libliui_core_application_set_fonts`
  增加公开入口；`libliui_core_font_desc` 校验 `struct_size`/字符串长度；
- `core.cpp_application` 覆盖 headless 应用拒绝 `set_fonts`；`core.text_layout`
  （在 `libliui_core_cpp_test` 内）覆盖 `Fonts::reconfigure` 的实例号、Shaper
  缓存刷新，以及 `list_system_fonts` 枚举 / CJK 标记 / 空回调拒绝；
  `core.xun_draw` 覆盖 Engine 创建路径；ABI 符号/头快照和 LLM API 索引同步；
- yinpanqimen 的 `--font-cjk` 同时设置窗口和 Engine；自定义字体 selftest PASS，
  默认字体 selftest/lap_smoke 保持通过；未引入每节点 face 或字体文件格式。


## 309. custom leaf 无界尺寸诊断与头注释复核（B-723，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- 固定宽 + Hug 高的 custom leaf 现在产生消息含 "height" 的
  `custom_leaf_needs_size`；width/height 两轴未定界时消息同时指明两轴；
- `core.xun` 覆盖新的 height 消息；不改变布局尺寸策略或诊断码；
- 复核 `xun.hpp` 头注释：当前范围已列出 image、LayoutCache、rich runs、
  layout_exempt、custom leaf；无实现漂移。


## 310. grid style.fill 使用内容盒（B-724，2026-12-21）

```sh
cmake --build build --target libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun_draw$' --output-on-failure
```

- `Kind::grid` 的 `Style::fill` 改为覆盖 `node.content`，不再覆盖 padding；
  其他容器继续覆盖整 box；
- `core.xun_draw` 覆盖 200×120、padding 10 的 grid，命中的 fill prim
  rect 为 `(10,10,180,100)`；
- yinpanqimen 重建后 `--selftest` PASS（70 帧）、`lap_smoke.py` 30 项 PASS，
  截图确认盘面仍正常。


## 311. alternate 字体族与按节点 font_family（B-725，2026-12-21）

```sh
cmake --build build --target libliui_core_cpp_test libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^(core\.xun(_json)?|core\.cpp_application|core\.abi_headers)$' --output-on-failure
```

- `FontSpec`/`Fonts` 增加 alternate 族与 feature 位；公开 font desc 追加
  alternate 字段，旧 struct_size 仍接受；
- `core::TextStyle::alternate` 映射到 `LIBLIUI_TEXT_STYLE_ALTERNATE`，text/
  text_layout/canvas 三条路径均接受；
- xun `Style::font_family` 解析/输出，ResolvedStyle 输出 font_family 和
  TextStyle alternate；feature 增 font_family（57）；
- `core.xun` 覆盖 alternate 解析到 text 样式，JSON 覆盖 font_family 往返；
- yinpanqimen `--font-alt "Noto Serif CJK SC"` 只让盘面角色切衬线，
  selftest PASS（70 帧），默认字体路径不变。


## 312. AnimatedValue 值通道（B-726，2026-12-21）

```sh
cmake --build build --target libliui_ui_core_test -j 4
ctest --test-dir build -R '^ui\.core_state$' --output-on-failure
```

- `ui::AnimatedValue` 保存 `Spring`、`target`，提供 `snap`/`set_target`/
  `advance`/`value`/`settled`；`ui.core_state` 覆盖目标推进到 1 并收敛；
- 宿主保留帧泵；Scene/leaf 读 `value()`；不增加全局状态或自动时钟；
- yinpanqimen 的 `NavAnim`/`NodeAnim` 改用 `motion::AnimatedValue`，
  默认 `--selftest` PASS（70 帧）、`lap_smoke.py` 30 项 PASS；
- X-14 仍为部分修：值通道已有，Scene 仍由宿主逐帧重建。


## 313. Theme 自定义 token 与主题文件（B-727，2026-12-21）

```sh
cmake --build build --target libliui_ui_theme_c_test libliui_ui_theme_test libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^(ui\.theme_c|ui\.theme_cpp|ui\.abi_symbols|ui\.abi_headers|core\.xun(_json)?)$' --output-on-failure
```

- Theme 增加命名自定义色：with_custom_color / custom_color / count / name /
  clone；C/C++ 测试覆盖读取、枚举、clone 与源主题不变；
- `theme_file.hpp` 的 apply_theme_text / theme_to_text 覆盖颜色、度量、
  `custom.<name>` 和未知 key 行号；xun 覆盖 custom text/fill 与缺失诊断；
- xun Style JSON/schema/cache/diff 同步；feature 增 theme_custom_color（58），
  diagnostics 增 custom_color_missing（30）；UI ABI 符号/头快照与 API 索引同步；
- yinpanqimen `--brand` 走 custom 色，选择宫边框和导航指示条使用；
  `--theme-file` 可加载覆盖；默认 selftest PASS（70 帧），lap_smoke 30 项 PASS。


## 314. ui 控件节点（B-728，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_json|_draw)?$' --output-on-failure
```

- `Kind::ui` + `Node::ui` + `UiRegistry`：注册回调收到 theme-aware
  `ui::Canvas`，节点拥有 id、box、命中与 World 投影；
- `core.xun` 覆盖节点框与控制名、未命名/未定界诊断；`core.xun_json` 覆盖
  `ui` 字段往返；`core.xun_draw` 覆盖 UiRegistry 回调；
- catalog：kinds 9、diagnostics 33（ui_missing_name/ui_has_children/
  ui_needs_size）、features 59（ui_node）；
- yinpanqimen 历史 chip 改用 `Kind::ui` + UI button；selftest/lap_smoke 通过。


## 315. UI button 自动测量（B-729，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun(_draw|_json)?$' --output-on-failure
```

- 公开 `libliui_core_text_context_canvas` / 文本上下文画布；核心 ABI 符号/头快照
  与 API 索引同步；
- `Kind::ui` 的 `ui="button"` 在宽或高未定时通过临时 `ui::Canvas` 调用
  `ui::measure_button`，吸收 hug 轴尺寸；未知/其他控件仍报 `ui_needs_size`；
- `core.xun` 覆盖 Hug 宽 + Fixed 高按钮自动测量；应用历史按钮宽度改 Hug，
  selftest/lap_smoke/截图通过。


## 316. Scene 动画值通道（B-730，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Scene::animations` 保存命名 `ui::AnimatedValue`；
- `Style::opacity_channel` 与 `ColorMix::amount_channel` 在 solve 时读取值，
  缺失报 `animation_channel_missing`（34）并回退字面量；
- `core.xun` 覆盖 opacity 与 mix 通道驱动，`core.xun_json` 覆盖通道字段往返；
- catalog features 60（scene_animation_channel）；cache/merge 包含通道名；
- yinpanqimen 的 board.fade 与 nav.select.* 由 Scene 通道驱动，selftest/lap
  smoke/截图为 0 diagnostics。

## 317. 动画默认推进（B-731，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\\.xun$' --output-on-failure
```

- `ui::AnimatedValue` 增加 `response`/`bounce` 字段与单参 `advance(dt)`；
- `Scene::advance(dt)` 遍历 `Scene::animations` 全部通道；
- `core.xun` 覆盖 `Scene::advance` 推进与收敛；feature 增
  scene_animation_advance（61）；宿主仍决定调用时机，不引入自动时钟。


## 318. UI chip 自动测量（B-732，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun$' --output-on-failure
```

- `Kind::ui` 的 `ui="chip"` 用 `ui::measure_chip` 测量未定宽/高轴；
- `core.xun` 覆盖 Hug 宽 + Fixed 高 chip；
- 应用存盘按钮改 UI chip，selftest/lap smoke/截图通过。


## 319. ThemeSet 多套命名主题（B-733，2026-12-21）

```sh
cmake --build build --target libliui_ui_theme_test -j 4
ctest --test-dir build -R '^ui\.theme_cpp$' --output-on-failure
```

- `ThemeSet::standard()` 提供 contrast/dark/light；names 按字典序；
- `set` / `remove` / `find` / `clone` 覆盖命名主题读写与缺失错误；
- empty name 被拒绝；无全局注册表；应用 `--theme contrast` 采用。


## 320. 模型请求前缀缓存：动态状态尾置（B-734，2026-12-21）

```sh
cmake --build build --target libliui_jing libliui_unixd libliui_jing_agent_test -j 4
ctest --test-dir build -R '^(jing\.agent|jing\.agency|jing\.rpc|jing\.rpc_pending_replay|jing\.remote_fs_edit|jing\.remote_session)$' --output-on-failure
ctest --test-dir build -R '^jing\.' --output-on-failure -j 4
ninja -C build-jing-release libliui_jing
```

- 目标状态与动态 live-state（当前时间/上下文用量/待办）system 消息从历史
  之前移到历史之后，live state 保持最后一条；两者不进入 `history_` 和请求
  前缀，避免每步变化让 DeepSeek 前缀缓存中的整段历史失效；
- `jing.agent` 断言目标/动态状态消息位于历史之后且 live state 为最后一条；
  C++ 测试 helper 与 RPC/远程假模型忽略尾部 system 状态，按最后一条非
  system 历史消息判断用户消息或工具结果；
- 2026-12-21 本机 6 个相关测试全部通过，完整 `jing.*` 50/50 通过；Debug
  构建与 Release `libliui_jing` 重建成功。运行中景的真实 API 缓存命中率
  复测需重启后观测。

## 321. 上下文预算校准、低水位裁剪、分段摘要与旧 tool 结果瘦身（B-735，2026-12-21）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
ctest --test-dir build -R "^jing\." --output-on-failure -j 4
```

- 字节/token 校准：`Agent::context_bytes_per_token_` 初始 3.0，
  `usage.prompt_tokens ≥ 2000` 时用 `last_request_bytes_ / prompt_tokens`
  以 0.35 权重指数平滑并钳制 1.5..12；`context_byte_budget == 0` 的推导预算
  改用它（`context_compaction_percent` 80% × 窗口 × bytes/token − 固定前缀）；
- 低水位裁剪：`context_history()` 记住 `context_prefix_start_`，后缀超预算时
  一次落到 75% 低水位并记录起点（不每步滑动），起点跳过前导 tool 消息；
- 压缩水位：目标 60%（保留量 = 预算 × 60/80，`compaction_keep_recent_bytes`
  默认 0 = 推导）；`compaction_keep_recent_bytes` 非 0 仍作为保留上限；
- 分段摘要：`compact_context` 单次摘要 payload 上限 `max(64 KiB, 预算/2)`，
  超限时按块摘要再逐轮 reduce；小历史仍只调用一次 `summarize`；
- 旧 tool 结果瘦身：压缩时保留段内除最新 4 条 tool 外的长 tool 结果
  （>400 字节）替换为一行“较早的工具结果已省略 … artifact_id=…”；
- 字节缓存：`history_bytes_` + `append_history_message()` /
  `refresh_history_bytes()` 维护；`tool_schema_dump_size()` 按静态工具元素
  地址缓存；`rebuild_messages` 写 `last_request_bytes_`；
- `jing.agent` 新增/更新断言：默认 `compaction_keep_recent_bytes == 0`；
  低水位前后两次请求的首条 context 消息相同（前缀稳定且非最旧消息）；
  20 万字节历史触发分段摘要（`summaries > 1`）且请求含摘要；tool 结果
  瘦身（有省略提示且最新 tool 保留且不超 4 条完整）；全部 `jing.*` 50 项
  通过；Release `libliui_jing` 重建成功。


## 322. Scroll 动画通道（B-736，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test -j 4
ctest --test-dir build -R '^core\.xun(_json)?$' --output-on-failure
```

- `Layout::scroll_x_channel` / `scroll_y_channel` 从 Scene 动画通道取值，
  scroll 测量后 clamp；缺失报 `animation_channel_missing`；
- `core.xun` 覆盖 200 高内容、100 高视口、通道值 50 的 scroll_y；
- `core.xun_json` 覆盖字段往返；应用 side.scroll 使用通道。


## 323. 节点级缩放（B-737，2026-12-21）

```sh
cmake --build build --target libliui_xun_test libliui_xun_json_test libliui_xun_draw_test -j 4
ctest --test-dir build -R '^core\.xun(_json|_draw)?$' --output-on-failure
```

- `Style::scale` / `scale_channel` 解析；无效值报 `scale_invalid` 并回退 1；
- `core.xun` 覆盖通道驱动与无效值；`core.xun_json` 覆盖字段往返；
- `core.xun_draw` 用 Canvas transform 断言缩放后的矩阵；
- feature 增 node_scale（62），diagnostics 35；应用按压缩放使用。


## 324. LayoutCache 缓存键纳入动画通道值（B-740，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun(_json|_draw)?$' --output-on-failure
```

- `LayoutCache` 键补齐节点 / 状态样式 / role recipe 引用的 `opacity_channel`、
  `scale_channel`、`*_mix.amount_channel` 与 `Layout::scroll_*_channel` 当前值；
  同时把 `env.animations` 是否为空的标志写入环境键；
- `core.xun` 新增回归：同一 Scene、同一缓存，只改 `animations["cache.fade"]`，
  第二次 solve 的 `ResolvedStyle.opacity` 必须跟随当前通道值；
- 修复真实启动盘面发灰：Scene 不重建只推进动画时不再复用旧 `ResolvedStyle`。


## 325. 自动动画时钟：Scene::advance_to / Engine::solve_animated（B-741，2026-12-21）

```sh
cmake --build build --target libliui_xun_test -j 4
ctest --test-dir build -R '^core\.xun(_json|_draw)?$' --output-on-failure
```

- `Scene` 增加 `advance_to(now_seconds)` / `advance_now()` / `reset_animation_clock()` /
  `animating()`：首次时间只建基准，后续按单调秒由 Scene 自己算 dt 并推进全部通道；
- `Engine` 增加 `solve_animated(theme, scene, viewport, now_seconds, cache)` 与
  `solve_animated_now(...)`；宿主不再手算帧差，仍由宿主在未收敛时请求帧；
- `core.xun` 覆盖：首次不推进、第二次按绝对时间推进并驱动 opacity、时间倒退不推进、
  大步长收敛、`animating()` 收敛；
- 不改 `Scene::advance(dt)` 与原 `Engine::solve` 的纯函数语义；`solve_animated`
  只负责推进传入的 Scene 后调用原 solve。


## 326. 轻量 Markdown 提升为公共 UI 组件（B-742，2026-12-21）

```sh
cmake --build build --target libliui_jing_markdown_test libliui_jing -j 4
ctest --test-dir build -R '^jing\.markdown$' --output-on-failure
```

- 实现移到 `include/libliui/ui/markdown.hpp`，命名空间 `libliui::ui::markdown`；
  `examples/jing/markdown.hpp` 只保留 Jing 兼容包装（默认注入 `jing-copy-code:`
  回调）；
- 公共 `Options` 提供 `indent/after/body_role/body_color/code_copy_link/
  code_copy_label`；核心渲染不再硬编码景的复制链接；不提供复制回调且无语言标签时
  不生成代码块标题行；
- 支持范围仍为轻量 Markdown：ATX 标题、围栏代码块、引用、列表、分隔线、GFM 表格、
  行内粗体/代码/链接；B-757 已补斜体（`*em*`/`_em_`），仍不支持 HTML、
  引用式链接与转义；此范围在 B-758 被 md4c P0（见 §337）取代，旧自研解析器
  已移除；
- `jing.markdown` 同时覆盖公共 API（无应用专用链接）与自定义 `code_copy_link`；
  Jing 真实窗口构建通过。
- B-743：Jing 的 `examples/jing/main.cpp` 直接 include `libliui/ui/markdown.hpp` 并使用
  本地 `jing_markdown_options()` 注入 `jing-copy-code:`；删除旧
  `examples/jing/markdown.hpp`，测试 target 不再把 examples/jing 加进 include path。


## 327. 摘要请求热前缀、摘要不缩就放弃、溢出最大缩减（B-744，2026-12-22）

```sh
cmake --build build --target libliui_jing libliui_jing_agent_test -j 4
ctest --test-dir build -R '^jing\.' --output-on-failure -j 4
```

- `compact_context()` 的摘要请求不再用「单独 system 指令 + dump(earlier)
  JSON」：重放 `settings_.system_prompt` + 被压缩消息原文 + 与主请求相同的
  tools，末尾追加一条 user 压缩指令（`merge` 参数区分「压缩」与「合并
  分段摘要」两种指令）；分段 map 的 chunk 原样重放，切块不落在 tool 结果
  之前（`orphan_tool` 检查），reduce 传 `merge=true`；
- 提交压缩前比较新 `compacted` 与原 `history_bytes_` 的序列化字节总数，
  若 `compacted_bytes >= previous_bytes` 返回 false、不改 `history_`；
- `compact_context(budget, model, minimal_keep)` 新增 `minimal_keep`：
  `keep_chars=0`（保留策略被绕过，只保留最新消息及 tool 配对）；仅
  `context_length_exceeded` 重试路径传 true；
- `jing.agent` 断言：摘要请求 messages 首条为 system prompt、末条为 user
  指令且含原历史内容（`c` 序列）、带非空 `tools`；分段 map 请求含原消息
  （`m` 序列，reduce 合并调用除外）；新测试「不缩的摘要被拒绝」（summarize
  返回 20000 字节 x、断言请求里无【较早对话摘要】）；
- 全部 `jing.*` 50 项通过；Debug `libliui_jing` 与 Release `libliui_jing`
  重建成功。


## 328. 待改善清单 P0：摘要截断、验收工作流、SKIP 显式化、文档漂移（B-745..B-748，2026-12-22）

```sh
cmake --workflow --preset verify-jing-release
```

- B-745（IMP-01）：`examples/jing/agent.hpp` 新增
  `summary_response_text(const nlohmann::json &)`；`agent.cpp` 的
  `request_summary` 默认路径改用它。响应结构非法、空 content、
  `finish_reason == "length"` 或 `"content_filter"` 都返回错误，不提交部分
  摘要。`jing.agent` 新增 stop/length/content_filter/empty/malformed 用例；
  `ctest --test-dir build-jing-release -R '^jing\.agent$'` 通过。
- B-746（IMP-02）：`CMakePresets.json` 补 build preset `jing-release`，新增
  workflow preset `verify-jing-release`（configure `jing-release` → build
  全部目标 → test `jing-release`）；`docs/DEVELOPMENT.md` 与本文 §0.1 说明。
  在测试目标不完整的 `build-jing-release` 上运行该 workflow：
  configure 成功，build 376 步（含 `libliui_ui_canvas_test`、
  `libliui_jing_markdown_test`、`libliui_unixd` 等），测试退出码 0。
- B-747（IMP-03）：根 `CMakeLists.txt` 定义 `libliui_mark_skippable_tests()`，
  对调用目录的所有测试设置 `SKIP_REGULAR_EXPRESSION "SKIP:"`；`tests/` 下
  15 个含测试的目录末尾调用。生成后的 160 个测试均带该属性；无 Wayland
  等其他前置条件的环境下 CTest 输出 `***Skipped`，本次 52 项 Skipped、
  其余通过（`100% tests passed out of 160`，退出码 0）。
- B-748（IMP-04）：`AGENCY-PROTOCOL.md` 景 render provider 改为已注册共享
  provider（bgra8/artifact，无 PNG）；`IMPLEMENTATION-STATUS.md` 计数改为
  736 个 C 符号/235 个头文件；`MODULES.md` 标注 `minimal`/`gui`/`everything`
  未提供；`TESTING.md` B-634 计数改为“当时 32/735/234”；`LLM-NATIVE.md`
  当前计数改为 736/235。
- 验证：`python3 scripts/check_docs_links.py`、
  `python3 tests/core/check_llm_api_index.py --check`、
  `python3 scripts/check-world-coverage.py`、`git diff --check`。


## 329. 公开交互法层（InteractionContext，B-749，2026-12-22）

```sh
cmake --preset jing-release
cmake --build --preset jing-release --target \
  libliui_ui_interaction_test libliui_ui_interaction_demo
ctest --test-dir build-jing-release -R '^ui\.interaction$' --output-on-failure
cmake --workflow --preset verify-jing-release
```

- 新增 header-only `include/libliui/ui/interaction.hpp`（C++26，无新 C 符号、
  无新共享库）：`ui::InteractionContext` 由调用方持有，提供稳定 Id、指针
  hover/press/release/click/drag、focus/focus-visible、Tab/Shift+Tab、
  Enter/Space 激活、默认/取消动作、模态/浮层焦点陷阱与 roving focus；
  不绘制、不测量、不布局、不拥有控件值、无全局状态、不依赖 World/LAP；
  文本/IME/滚轮仍由应用或专门控制器负责；
- 新增 `tests/ui/test_interaction.cpp`（test target
  `libliui_ui_interaction_test`，CTest `ui.interaction`）：覆盖 hover/click/
  right/double/drag/disabled、Tab/Shift+Tab 与焦点清理、Enter/Space/default/
  cancel/request_activate、模态 focus trap + pointer block + focus restore、
  roving 单 Tab 停靠点与方向/Home/End/记忆；
- 新增最小示例 `examples/ui-interaction/main.cpp`（target
  `libliui_ui_interaction_demo`）：只用公开头文件，点击按钮、Tab 焦点、
  Enter/Space 激活；在虚拟 KWin 会话以 `--quit-after-ms 500` 启动并退出 0
  （未做合成输入；交互分支由 `ui.interaction` 覆盖）；
- `verify-jing-release` 全量：161 项测试（52 项 Skipped，无 Wayland 等前置
  条件），其余通过；`check_llm_api_index.py --check` 为 32 个共享库、736 个
  C 符号、236 个公开头文件；文档链接与 `git diff --check` 通过；
- 契约同步：`PUBLIC-UI-CONTRACT.md` §4.1、`ARCHITECTURE.md`、`API-STYLE.md`、
  `LLM-LEXICON.md`、`LLM-RECIPES.md`、`llms.txt`、`OPEN-QUESTIONS.md`；
  无新 C ABI 符号（header-only C++26），C ABI 封装另行决定。


## 330. TextEdit 键位助手与 text-input-v3 修正（B-750/B-751，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_ui_text_edit_test
ctest --test-dir build-jing-release -R \
  '^(ui\.text_edit|ui\.abi_symbols|ui\.abi_headers)$' --output-on-failure
cmake --workflow --preset verify-jing-release
```

- B-750（IMP-06）：新增 C ABI `libliui_ui_text_edit_key` 与 C++26
  `ui::TextEdit::handle_key`（`TextEditKeyAction`/`TextEditKeyResult`），
  返回 IGNORED/HANDLED/COPY/CUT/PASTE/SUBMIT/CANCEL 与编辑状态 changed；
  映射逻辑行 Left/Right/Up/Down/Home/End（Ctrl 按词或文档边界）、
  Backspace/Delete（Ctrl 删词）、Ctrl+A、Ctrl+Z/Y 与 Ctrl+Shift+Z、
  Enter（多行换行/单行 SUBMIT）、Escape（CANCEL）、可打印文本（走
  `insert_key_text`）和 Ctrl+C/X/V 动作；COPY/CUT 保留选区，剪贴板/焦点/
  事件路由/重绘仍归调用方，Tab 与单行 Up/Down 返回 IGNORED；软换行视觉
  行移动仍由 `ui::TextLayout`/应用负责；
- B-750 同时修公开 TextEdit 的 IME 语义：`apply_text_input` 的
  delete_before/after 按 UTF-8 字节删除，有选区时删除范围覆盖选区及两侧
  字节（与内部 Ui 和协议一致），并保留一次撤销快照；按键文本回退改在
  **当前光标**处移除，不再要求光标在文末；移除不再使用的 `grapheme::ceil`；
- B-751（Wayland）：`wl::Input` 按 surface 保存 `TextInputState`，公共
  `window.set_text_input` 与 Notepad 传入所属窗口 surface；焦点切换不再
  把旧窗口的 surrounding/cursor 发给新窗口；text-input leave 向旧焦点发送
  空 `TextInputEvent` 清 preedit，并清 pending/ti_want/ti_sent；`detach`
  清该 surface 的状态；绑定 `zwp_text_input_manager_v3` 版本 2（旧合成器
  回退 1），补 v2 action/language/preedit_hint 的忽略监听；v2 光标矩形依赖
  下一帧 `wl_surface.commit`，渲染链路为帧 callback 内发 text-input commit
  → `before_present` → `vkQueuePresentKHR`（WSI 提交 surface）；surrounding
  超过 3800 字节时按 UTF-8 对齐窗口截断并重映射 cursor/anchor，不再跳过请求
  留下旧状态；
- 测试：`ui.text_edit` 新增 UTF-8 字节删除（before/after）、选区覆盖删除、
  光标处按键回退、全部键位助手动作及单行/多行边界；`ui.abi_symbols`/
  `ui.abi_headers` 通过；公共 C 头快照与 `docs/LLM-API-INDEX.md` 已更新
  （32 个共享库、737 个 C 符号、236 个头文件；头快照 `ui` surface 为 68 个
  头文件）；`ui.text_edit` 与上述 ABI 测试均通过；
- 全量 `verify-jing-release`：161 项测试、52 项 Skipped（无 Wayland 等
  前置条件）、`100% tests passed out of 161`，退出码 0；
- 附带修测试竞态：`tests/unixd/test_unixd.py` 的 `check_client_limit`
  在超限连接上先 `sendall(hello)` 会与服务端“发错误后立即关闭”竞态
  （EPIPE）；改为直接读取拒绝响应，并在关闭槽位后的重试里容忍
  BrokenPipe/ConnectionReset，不改变 unixd 行为；
- 未验证/边界（B-751 当时）：text-input-v3 的 `text_change_cause`、
  content purpose/hint、v2 `action`/`language`/`preedit_hint` 未进入公共
  状态/事件结构；随后 B-756 已接入，见 §335；未在真实 IME 会话做端到端
  候选窗/合成验证；键位助手的方向/Home/End 是逻辑行，
  软换行视觉行移动仍需应用用 `TextLayout` 处理；`done` serial 不用于过滤
  或重发状态（协议要求文本变更照常应用；已知合成器序列问题见 AGENTS.md）；
- 文档同步：`AGENTS.md`、`PUBLIC-UI-CONTRACT.md` §4、`INPUT-STATE.md`
  §6、`PLATFORMS.md`、`IMPLEMENTATION-STATUS.md`、`LLM-NATIVE.md`、
  `LLM-LEXICON.md`、`LLM-RECIPES.md`、`llms.txt`、`OPEN-QUESTIONS.md`、
  `history/DECISIONS.md`（B-750/B-751）、`IMPLEMENTATION-STATUS.md` 与
  `LLM-NATIVE.md` 符号计数 737。


## 331. 内部 Ui 按键 release 重复修复（B-752，2026-12-22）

```sh
cmake --build --preset jing-release --target \
  libliui_ui_focus_test libliui_notepad_demo
ctest --test-dir build-jing-release -R '^ui\.focus$' --output-on-failure
cmake --workflow --preset verify-jing-release
```

- 现象（手测）：编辑态按 Enter、方向键、Backspace 等，操作像执行两次
  （回车提交两次/光标移动两步/删除两个字素）。
- 根因：Wayland `wl_keyboard.key` 同时给 press 和 release；Notepad 把两者
  都放进内部 `FrameInput::keys`，而内部 Ui 的 `focus_keys`、菜单/焦点和
  文本编辑循环没有检查 `KeyEvent::pressed`，release 被当作第二次按键。
  普通字符 release 的 `text` 为空，因此此前文字输入不易暴露；控制键的
  keysym 仍在，故出现重复。Jing 的 `handle_key` 与公开
  `TextEdit::handle_key` 原本已过滤 `!pressed`。
- 修复：`Ui::begin` 在入口统一 `std::erase_if(input.keys, !pressed)`；
  repeat 事件仍是 `pressed=true, repeat=true`，继续生效；Notepad 保持
  转发原始 press/release 流，内部 Ui 入口丢弃 release。
- 回归：`tests/ui/test_focus.cpp` 增加 Backspace、Enter 的 press/release
  用例（press 生效、release 不再编辑/提交）；修复前两项失败，修复后
  `ui.focus` 通过。公开 ABI 未变。
- 全量：`verify-jing-release` 161 项测试、52 项 Skipped、`100% tests passed
  out of 161`，退出码 0。


## 332. Notepad 编辑区右键菜单（B-753，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_notepad_demo
dbus-run-session -- env XDG_RUNTIME_DIR=... kwin_wayland --virtual ... \
  --exit-with-session ./run-notepad-agency-test.sh
cmake --workflow --preset verify-jing-release
```

- 现象（手测）：Notepad 编辑区右键没有菜单。
- 根因：内部 `text_area` 的 `interact` 会先消费右键 press，Notepad 必须在
  `text_area` 绘制前调用 `Ui::context_click`；应用侧漏接，不是 Ui 菜单损坏。
- 修复：`examples/notepad/main.cpp` 在编辑区绘制前 `context_click`，给
  `editor` 聚焦后打开撤销/重做/剪切/复制/粘贴/删除/全选菜单；动作复用
  “编辑”菜单的 `undo`/`redo`/`inject_key` 路径，保持既有剪贴板与文本状态
  语义；对话框、设置面板、已有菜单/模态打开时不抢右键。
- 回归：`tests/ui/test_notepad_agency.py` 在真实 Notepad + Agency 输入注入
  下右键编辑区，检查七个菜单项存在，并点击“全选”后验证 text area 的
  anchor/caret；在虚拟 KWin 会话运行该脚本通过（`Notepad Agency acceptance
  test passed`）。
- 全量：`verify-jing-release` 161 项测试、52 项 Skipped、`100% tests passed
  out of 161`，退出码 0；公开 ABI 未变。


## 333. IME 手测第一轮（2026-12-22；长文本归因见 §334）

```sh
cmake --workflow --preset verify-jing-release
```

- 用户手测（KWin 6.8.4 + Fcitx5 5.1.25，Notepad 与景）：
  - Notepad：preedit 显示/光标正常；候选窗跟随折行位和滚动后的 caret，
    提交、Esc 正常；preedit 中的 Backspace/Delete、选中文本后输入、撤销/
    重做、IME 提交与按键回退未发现重复或异常；
  - 景：对话输入框、搜索框、重命名对话框、host 输入框之间切换焦点无
    preedit 残留；Alt-Tab、多窗口切换正常；鼠标点击移动 caret 后继续
    输入正常；
  - 长文本 >3800 字节：用户最初记为 Notepad，随后更正实际发生在景的会话
    输入框；根因和修复见 §334。Notepad 默认换行最终保持原样。
- 全量：`verify-jing-release` 161 项测试、52 项 Skipped、`100% tests passed
  out of 161`，退出码 0。


## 334. 景会话输入框长词折行与撤销 Notepad 默认换行（B-755，2026-12-22）

```sh
cmake --build --preset jing-release --target \
  libliui_core_cpp_test libliui_ui_text_edit_test libliui_notepad_demo
./build-jing-release/tests/core/libliui_core_cpp_test
./build-jing-release/tests/ui/libliui_ui_text_edit_test
cmake --workflow --preset verify-jing-release
```

- 更正：用户明确长文本溢出发生在**景的会话输入框**，不是 Notepad；
  Notepad 的 `word_wrap` 默认恢复为 false（撤销 B-754 的代码改动）。
- 根因：景输入框用公共 `ui::TextLayout`；core `wrap_paragraph` 在 UAX #14
  没有断点、且最早候选行已超宽时，把整段无断点词作为一行塞入，`width` 超过
  `max_width`。带空格的 4000 字节长段落本来能折行；4000 个连续 `a` 则
  `line_count == 1` 且超宽。
- 修复：无断点超宽时在扩展字素边界上回退找能放下的最长前缀（单字素仍过宽
  时允许该字素独占一行），`measure`/`lines`/`draw_text_runs`/caret/selection
  共用同一布局；不改变有正常断点段落的换行。
- 测试：`tests/core/test_text_layout.cpp` 增加 4000 字节带空格与无断点词
  用例（修复前无断点两项失败，修复后通过）；`tests/ui/test_text_edit.cpp`
  增加公开 `ui::TextLayout` 对 4000 连续 `a` 的折行断言。
- 用户复测（2026-12-22）：景会话输入框长文本换行问题已解决。
- 全量：`verify-jing-release` 161 项测试、52 项 Skipped、`100% tests passed
  out of 161`，退出码 0；公开 ABI 未变（仅文本布局行为修复）。


## 335. text-input-v3 v2 P0/P1 补全（B-756，2026-12-22）

```sh
cmake --build --preset jing-release
ctest --preset jing-release --output-on-failure
python3 tests/core/check_llm_api_index.py --write
python3 scripts/check_docs_links.py
```

- 公共 API 追加：`libliui_core_text_input_state` 的
  content_hint/content_purpose/change_cause/available_actions/field_id；
  `libliui_core_text_input_event` 的 preedit_cursor_end/action/action_serial/
  preedit_hints；`libliui_core_window_callbacks` 的 language 回调；
  `libliui_core_window_set_input_panel_visible` 与
  `libliui_core_window_inject_text_input_language`；公开 UI 增加
  `libliui_ui_text_edit_get_preedit_range/get_preedit_hints`。旧
  `struct_size` 的 state/event 和旧回调表前缀仍被接受。
- core：内容类型、available actions、change cause、v2 事件读取、字段
  disable/enable 重置、输入面板请求、language 回调和 preedit range/hints
  均已接通；Notepad 内部 Ui 与景的字段 hint/purpose/field id/preedit_shown
  已映射；景在 preedit 范围画下划线。
- 测试：`ui.text_edit` 新增 preedit 范围/hint 保留断言（通过）；
  `core.input_wayland` 扩展 action/preedit hints/language 回调断言（本环境
  无虚拟 Wayland，CTest 显示 Skipped）；ABI 头/符号基线、
  `docs/LLM-API-INDEX.md` 已重新生成（32 个共享库、741 个 C 符号、236 个
  头文件）。
- 全量：`ctest --preset jing-release --output-on-failure` 161 项测试、
  52 项 Skipped、`100% tests passed out of 161`，退出码 0；P2 与实验性项
  未做，原因见 `history/IME-RESEARCH.md` §9。
- 用户手测结果（2026-12-22，按上一轮回复的清单编号）：
  - 1 基础回归：通过，全部正常；
  - 2 字段切换：通过；
  - 4 preedit 范围/hint：通过；
  - 3 content hint：本轮未单独报告，暂记为未确认；
  - 5 change cause：只实现，KWin 环境下未测到实际效果，未验证；
  - 6 language/action/输入面板：只实现，KWin 环境下未测到触发，未验证。


## 336. 文本斜体、行高、字距、字体族/字重与装饰扩展（B-757，2026-12-22）

```sh
cmake --build --preset jing-release
ctest --preset jing-release --output-on-failure
python3 tests/core/check_llm_api_index.py --check
python3 scripts/check_docs_links.py
```

- `libliui_text_style` 末尾追加 `weight`、`family`/`family_length`、
  `line_height`、`letter_spacing`、`decoration_color`、
  `decoration_thickness`；新增 `LIBLIUI_TEXT_STYLE_ITALIC`（C ABI 追加）。
  旧 `struct_size` 仍接受并读取已覆盖字段；`family` 借用 UTF-8，进入
  `libliui_core_text` 时深拷贝。
- 斜体由 Fontconfig 选择斜体字面，无斜体时按 Fontconfig 回退，不做合成
  倾斜；run 级 family 经 Fontconfig 懒解析，缺失字形回退全局配置链；
  weight 映射到现有 regular/medium/semibold 最近档（0 沿用 BOLD）。
- 行高是逻辑像素最小行盒高度（0=字体度量，不压过字体升降部；额外空间
  居中）；字距是字素簇之间的额外逻辑像素（>=0），进入 Shaper 缓存键、
  换行、caret/hit/selection、省略号与绘制；装饰颜色/厚度只影响装饰绘制。
- UI document 增加 `LIBLIUI_UI_DOCUMENT_RUN_ITALIC`，Markdown 支持
  `*italic*`/`_italic_`；xun 的公开节点样式不接入这些字段（IMP-37/B-778
  已明确不接入，原因见 XUN 文档 limitations）。
- 测试：`core.cpp_application` 新增行高、字距宽度/caret、italic、run 级
  family/weight、旧 struct_size 断言；`jing.markdown` 新增 `*em*`/`_em_`
  断言；`core.canvas_core_offscreen` 新增装饰颜色/厚度像素断言（本环境
  无 Wayland，CTest 显示 Skipped）。
- 全量：`ctest --preset jing-release --output-on-failure` 161 项测试、
  52 项 Skipped、`100% tests passed out of 161`，退出码 0；ABI 头快照已
  重新生成，公开 C 符号仍为 741、头文件 236。


## 337. Markdown md4c 接入与常见编辑辅助（B-758，2026-12-22）

```sh
cmake --build --preset jing-release
ctest --preset jing-release --output-on-failure
python3 tests/core/check_llm_api_index.py --check
python3 scripts/check_docs_links.py
```

- 解析器换成 vendored md4c 0.6.0（tag `v0.6.0`，MIT；`md4c.c/h` 与
  `entity.c/h` 编译进 `libliui_ui`，md4c 符号不导出）；`NOTICE.md`、
  `PROVENANCE.md` 与 `licenses/md4c-MIT.txt` 已登记。
- 公开 C ABI 追加 `libliui_ui_markdown_render`/
  `libliui_ui_markdown_code_blocks` 与 `include/libliui/ui/markdown.h`；
  C++ `markdown.hpp` 保持 `render`/`Options`/`code_blocks` 接口，`Options`
  追加 `flags`（默认 GFM 核心，`LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY` 可关闭
  GFM 扩展）；raw HTML 禁用并保持字面文本，图片暂按 alt+链接回退。
- P0 解析覆盖：Setext/ATX 标题、缩进/围栏代码、嵌套/惰性引用、完整列表
  与任务列表、GFM 表格（对齐/单元格内 run）、转义/实体、可变反引号代码
  span、规范强调/粗斜体/删除线、内联/引用式/折叠式/快捷链接与标题、图片、
  自动链接、软/硬换行；`DocumentRun` 追加删除线 flag。
- 编辑辅助：新增 header-only `include/libliui/ui/markdown_edit.hpp`，提供
  Ctrl+B/I 选区强调包裹/解除与光标空标记、Enter 续行无序/有序/任务列表
  与引用、空列表项退出；景会话输入框接入 Ctrl+B/I 与 Shift+Enter；不是
  完整 Markdown 编辑器。
- 测试：`jing.markdown` 新增 Setext/缩进代码、转义/实体、引用式链接、
  图片、自动链接、任务列表、删除线、表格对齐、HTML 字面断言；
  `ui.text_edit` 新增 Markdown 编辑辅助断言；全量
  `ctest --preset jing-release --output-on-failure` 161 项通过、52 项
  Skipped、`100% tests passed out of 161`，退出码 0。
- ABI/API 索引已重新生成：32 个共享库、743 个 C 符号、238 个公开头文件；
  P1（inline code 底色、脚注/admonition、专门表格布局、真实图片）与
  Markdown 编辑器未做。


## 338. 文本轮廓能力查询（B-759，2026-12-22）

```sh
cmake --build --preset jing-release
ctest --preset jing-release --output-on-failure
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-jing-release/tests/core/libliui_canvas_core_offscreen_test
python3 tests/core/check_llm_api_index.py --check
python3 scripts/check_docs_links.py
```

- 新增 C ABI `libliui_core_text_outline_supported`（`bool *out_supported`）
  与 C++ `Text::outline_supported`；查询只读扫描字形、不构造 Path，与
  `outline` 共用 face/颜色位图/加载/outline format/decompose 检查。
- `outline` 现有语义不变：任意彩色/位图字形返回 `UNSUPPORTED`，失败时
  Path 不被修改；查询 false 时调用方按文档回退到 `text_draw`（彩色字形
  atlas 仍正常绘制）；本次不做位图轮廓或纹理掩码。
- 测试覆盖：`core.canvas_core_offscreen` 验证普通文本查询为 true、非法
  参数、emoji/位图查询与 outline 结果一致性、失败时 Path 保持 marker；
  同用例验证 C++ 包装；`core.text_object` 通过；`text_draw` 回退可调用。
  本机显式提供 Wayland 环境后离屏测试 `Canvas Core offscreen pixel test
  passed`（常规 ctest 仍按既有环境跳过）。
- 全量 `cmake --workflow --preset verify-jing-release` 通过：161 项测试
  100% passed、52 项 Skipped；ABI/API 索引重新生成（32 个共享库、744 个
  C 符号、238 个公开头文件）；文档链接与 `git diff --check` 通过。


## 339. 手动压缩入口（B-760，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_jing libliui_jing_agent_test
ctest --preset jing-release -R '^(jing\.agent|jing\.rpc)$' --output-on-failure
```

- `Agent::compact_now()`：按当前上下文预算/目标水位手动压缩，不受
  `compaction_enabled` 自动开关限制；成功发 `compaction` 事件，压缩不动
  时返回 false；把 `last_prompt_tokens` 清零。
- GUI：输入框 `/compact` 清空输入并触发手动压缩；回合/worker 进行中拒绝
  并提示“当前回合运行中，完成后再压缩上下文”，不排队；本地用专属 worker
  避免阻塞 UI，成功/失败可见并持久化历史；远端窗口用异步 `compact` 请求。
- RPC：新增 `{"type":"compact"}`；空闲执行、运行中返回 busy 错误；成功
  返回 `compacted:true` 并保存 Agent 历史；远程会话客户端走同一命令。
- 测试：`jing.agent` 覆盖自动开关关闭时的手动压缩、摘要事件、历史变短、
  无法压缩时返回 false；`jing.rpc` 覆盖 `compact` 响应的成功/不可压缩
  分支；`jing.agent`、`jing.rpc` 均通过。


## 340. 定时器持久化（B-761，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_jing libliui_jing_agent_test
ctest --preset jing-release -R '^(jing\.agent|jing\.rpc|jing\.timer_persist)$' \
  --output-on-failure
```

- Agent 增加 `timer_load`/`timer_save` 钩子和 `reload_timers()`；持久化 JSON
  含 `next_id`、`timer_id`、`prompt`、`due_unix_ms`、`status`。调度、取消、
  取走到期定时器都会写回；加载时恢复 pending（含已过期）项。
- GUI 以 `SessionTag`、RPC 以当前会话为维度接入 SessionStore 的
  `session_timers:<session_id>` app setting；会话切换后 RPC 调
  `reload_timers()`，GUI 新 Agent 构造时自然恢复。RPC 启用定时器工具，
  主循环按最近到期时间等待并触发 `timer_fired` 事件；远程窗口把该事件
  显示为“定时 · 触发”。
- 测试：`jing.agent` 验证调度/取消后的持久化状态、换 Agent 恢复、过期取回
  及取消项不恢复；新增 `jing.timer_persist` 启动真实 RPC 进程、调度 5 秒
  定时器、重启进程后仅凭持久化状态触发新回合；相关测试通过。


## 341. ask_user_question 自由文本回答（B-762，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_jing libliui_jing_agent_test
ctest --preset jing-release -R '^(jing\.agent|jing\.rpc)$' --output-on-failure
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  python3 tests/jing/test_jing_ask.py ./build-jing-release/libliui_jing
```

- `ask_user_question` 工具 schema 与 `UserQuestion` 增加
  `allow_free_text`，`UserQuestionAnswer` 增加 `text`；工具结果保留
  `selected`/`skipped`，自由文本非空时追加 `text`。
- GUI 模态在 `allow_free_text` 时显示“其他回答”输入框与“使用此回答”按钮，
  支持选项点击、数字键选择（无自由输入时）、输入后 Enter/按钮提交、Esc
  跳过和 IME 输入状态；Agency World 暴露 `jing.question.text`（focus/
  set_text）与 `jing.question.submit`。
- RPC/远程会话：`question_request` 携带 `allow_free_text`，`question` 回答
  可带 `text`；旧客户端只发 `selected` 仍兼容。
- 测试：`jing.agent` 检查 schema、回调收到的标志、`text` 结果；
  `jing.rpc` 检查自由文本请求/回答；`jing.ask` 通过真实窗口的 Agency
  set_text + submit 验证模态输入；相关测试通过。


## 342. RPC/无窗口远端 unixd（B-763，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_jing
ctest --preset jing-release \
  -R '^(jing\.remote_hosts|jing\.remote_attribution|jing\.remote_fs_edit)$' \
  --output-on-failure
```

- 主程序启动解析已经让 `--mode rpc` 在未给 `--unix-socket`/`--unix-host`
  时读取 `remote_host_default`，并建立 unixd `environment`、远端
  `RemoteFileProvider`、远端 shell runner 与 exec-host 归因；本次复核确认
  该启动路径有效，无需新增主路径代码。
- `jing.remote_hosts` 填充默认主机并重启真实 RPC server，验证默认主机下的
  `shell` 与本次新增的 `fs_edit` 都走 unixd；`jing.remote_attribution` 与
  `jing.remote_fs_edit` 继续覆盖远端 shell 归因和原子文件编辑。
- JING 的旧描述已修正为：RPC 未配置远端时用本地 shell，配置
  `remote_host_default` 或 `--unix-socket`/`--unix-host` 时与 GUI 一样走
  unixd。

## 343. Canvas P1（B-764，2026-12-22）

```sh
cmake --workflow --preset verify-jing-release
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-jing-release/tests/core/libliui_canvas_core_offscreen_test
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-jing-release/tests/core/libliui_core_canvas_wayland_test
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-bench-local/tests/benchmark/libliui_window_canvas_bench \
  capture-sync 0 30
```

- 离屏像素测试：CanvasPattern 锚定逻辑原点、忽略当前变换、独立
  `pattern_matrix` 平移与重复；CanvasAgency `begin/end_legacy_draw` 在
  非单位变换下统计 `fill_rect` 并发布 `:draw` 子节点。
- 真实窗口测试：`libliui_core_canvas_wayland_test` 在同步捕获回调内发起
  `capture_next_async`，断言回调在后续帧收到非空预乘 BGRA8。
- 基准：真实窗口 `window_canvas_bench` 的 `reuse/recreate/new` 与新增
  `capture-sync`/`capture-async` 模式验证性能数字；数据见 PERFORMANCE。
- 契约：IMP-21 预乘 stop 插值、IMP-22 无全局绘制状态为正式语义决定；
  CanvasAgency 关联由所有者显式声明，不推断私有状态。

## 344. Material v0 公开验收与边界（B-765，2026-12-22）

```sh
cmake --build --preset jing-release --target \
  libliui_agent_canvas_acceptance libliui_canvas_core_offscreen_test
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-jing-release/libliui_agent_canvas_acceptance
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-jing-release/tests/core/libliui_canvas_core_offscreen_test
```

- 公开验收 `examples/canvas-acceptance` 新增 Material Paint（带额外 Image
  纹理槽）与自定义 4 顶点 Material + vertex/fragment UBO 水平镜像；真实
  捕获按逻辑坐标断言绿色 Material Paint 区域和镜像后的红/蓝区域。
- 边界测试覆盖：非法 SPIR-V 创建失败、null 自定义顶点 SPIR-V、Material
  Layer 拒绝 `SRGB` 颜色空间、linear Material 层之后不能再切到非线性的
  `SRGB`、设备丢失后旧 Material setter 被拒绝而 destroy 仍安全。
- `material.h` 记录 v0 硬限制；Material 完整盘点与 Batch C/D 待决项见
  [`MATERIAL.md`](MATERIAL.md)。

## 345. Material C0 决策与 D0 基准（B-766，2026-12-22）

```sh
cmake --preset bench-local
cmake --build --preset bench-local --target libliui_window_canvas_bench
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-bench-local/tests/benchmark/libliui_window_canvas_bench material-filter 64 30
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-bench-local/tests/benchmark/libliui_window_canvas_bench material-paint 64 30
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ./build-bench-local/tests/benchmark/libliui_window_canvas_bench material-create 128 30
```

- C0 边界记录在 [`MATERIAL-C-DECISIONS.md`](MATERIAL-C-DECISIONS.md)：
  C1 不直接支持 backdrop/其他 Layer/path mask，C2 保持 `LINEAR_BT2020`
  only，C3 维持 4 顶点受控 strip，C4 per-draw 参数暂缓；均未新增 ABI。
- D0 内部基准补齐 filter/Paint/每帧 Material churn 数据；64/128 churn 可
  运行，129/200/255/256 失败于容量/延迟释放边界。数据写入
  [`PERFORMANCE.md`](PERFORMANCE.md) 和 [`MATERIAL.md`](MATERIAL.md)。

## 346. 桌面 window source/mapping 与 EIS text（B-767，2026-12-22）

```sh
cmake --build --preset jing-release --target \
  libliui_desktop libliui_desktop_test libliui_jing
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build-jing-release \
  -R '^desktop\.portal_(window|window_bad|text)$' --output-on-failure
```

- `desktop.portal_window`：fake portal 返回 `source_type=window` +
  `mapping_id=window-1`；断言 READY、`streams_json` 暴露 source_type 与
  mapping_id。
- `desktop.portal_window_bad`：请求 window 但 portal 返回 monitor
  source_type，会话进入 ERROR，不接受错误来源。
- `desktop.portal_text`：无 EIS text 设备时，旧 `CLIPBOARD` 与默认非 ASCII
  text 都返回 `UNSUPPORTED`，ASCII 默认仍需要 keyboard 数据面；不调用
  Klipper，也不回退剪贴板。
- 新增公开 API `libliui_desktop_session_streams_json`；桌面 ABI 符号/头文件
  快照同步。
- 已知范围限制：测试只覆盖 source_type 不匹配和 streams/mapping 数据；
  portal 不暴露被选窗口 UUID，不做 KWin active-window 身份比对，window
  source 不构成窗口级输入焦点隔离。

## 347. Mock EIS CI 输入验收（B-769，2026-12-22）

```sh
cmake --build --preset jing-release --target \
  libliui_desktop_test libliui_desktop_eis_fixture
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build-jing-release -R '^desktop\.portal_eis$' --output-on-failure
```

- `test_desktop_eis_fixture` 用 libeis 启动本地 EIS server，在 region 上设置
  `mapping_id=test-mapping`；fake portal 的 `ConnectToEIS` 把客户端 fd
  交给 `libliui_desktop`，`Start` 返回同样 mapping 的 stream。
- `test_desktop_session eis` 等待 EIS input ready 后发送 absolute pointer、
  button、keyboard、UTF-8 text 与 touch down/up；fixture 写事件日志，
  Python 脚本断言 pointer/key/button/text/touch 都实际到达 EIS server。
- 这是 CI 自动化路径：不经过真实 KWin、不需要用户点击 portal 对话框；
  真实 KWin portal/EIS 半自动 smoke 仍为后期待办，不进入 CI。

## 348. 远端 process_* fail-closed（B-770，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_jing libliui_jing_agent_test
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build-jing-release -R '^jing\.agent$' --output-on-failure
```

- `AgentSettings.file_provider` 使用 `RemoteFileProvider` 时，
  `process_list`/`process_inspect`/`process_tree` 明确返回远端不支持，
  不再读取本机 `/proc` 冒充远端进程。
- `agent_test` 的远端 provider 用例验证 `process_list` 返回明确错误；
  `fs_watch` 的远端错误提示 `fs_list`/`fs_stat` 轮询或远端 shell 替代。

## 349. 景 PNG-only render.snapshot（B-771，2026-12-22）

```sh
cmake --build --preset jing-release --target libliui_jing
XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 \
  ctest --test-dir build-jing-release -R '^jing\.agency$' --output-on-failure
```

- image 关闭时 `jing.agency` 验证 `format:"png"` 明确失败，不伪造 PNG；
- 用 `LIBLIUI_BUILD_IMAGE=ON` 构建景（CTest 自动设置
  `LIBLIUI_EXPECT_PNG=1`）时，`jing.agency` 额外请求 PNG artifact 并校验
  PNG 签名；默认仍保留 bgra8/artifact 路径；
- 景只支持 PNG，不新增 JPEG/WebP/GIF；`libliui_image` 仍保持 PNG-only。

## 350. 媒体流式解码与参考管线（B-772，2026-12-22）

```sh
cmake --build --preset media --target \
  libliui_media_audio_decode_test \
  libliui_media_audio_stream_bench \
  libliui_media_pipeline_demo
ctest --test-dir build-media \
  -R '^media\.(audio_decode|audio_stream_bench)$' --output-on-failure
```

- `media.audio_decode` 覆盖整文件与 stream open/read/seek/destroy、
  分块 EOF、seek 恢复和 C ABI；
- `media.audio_stream_bench` 生成 480000 帧 WAV，按 4096 帧块读取，
  验证帧数并打印吞吐；内存只保留调用方块缓冲；
- `libliui_media_pipeline_demo` 是参考示例，需要 PipeWire sink 才能输出声音；
  示例不进入 CI；
- 模块职责、接线和限制见 [`MEDIA-PIPELINE.md`](MEDIA-PIPELINE.md)。

## 351. 文件选择器后台扫描（B-773，2026-12-22）

```sh
cmake --build --preset file-picker --target libliui_ui_file_picker_test
ctest --test-dir build-file-picker \
  -R '^(ui\.file_picker|ui_file_picker\.abi_(symbols|headers))$' \
  --output-on-failure
```

- 目录和目录树扫描由后台 worker 执行；`libliui_ui_file_picker_poll`
  返回 changed/scanning，`draw` 和事件入口也应用已完成结果；
- `ui.file_picker` 以 `poll` 等待异步扫描后，继续覆盖打开/多选/过滤/保存/
  选目录、C++ 封装、目录切换与选择语义；新增 2000 文件大目录扫描后选择；
- 新目录/过滤请求用 generation 丢弃旧结果；picker 销毁时停止并 join worker；
  不接 XDG portal。

## 352. 无头 Wayland + 软件 Vulkan CI 子集（B-774，2026-12-22）

```sh
bash scripts/ci_headless_wayland.sh
```

- CI 容器安装 `weston` 与 `vulkan-swrast`，启动 Weston headless
  (`--backend=headless --fake-seat`)，设置
  `VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json`；
- 运行 `core.input_wayland`、`core.canvas_wayland`、`ui.button_wayland`；
  脚本要求 3/3 实际 Passed，出现 `***Skipped`/`did not run` 即失败；
- 在项目 CI 容器实测：3/3 Passed，GPU 报告
  `llvmpipe (LLVM 23.1.7, 256 bits)`，不需要 `/dev/dri`；
- 真实 KWin/Portal、颜色、AT-SPI、触控、拖放仍不进入该无头子集。

## 353. AT-SPI 多动作与文本字符矩形（B-780，2026-12-22）

```sh
cmake --build --preset dev --target \
  libliui_agency_atspi_fixture libliui_agency_atspi_test
ctest --test-dir build -R '^agency\.atspi' --output-on-failure
```

- `libliui_agency_atspi` 把 World 显式 `actions` 按顺序写入
  `libliui_ui_a11y_node.actions`；AT-SPI Action 的 `NActions`、`GetName`、
  `GetActions` 与 `DoAction` 使用同一索引，`DoAction` 的函数名随
  `libliui_ui_a11y_take_action_requests` 回调后路由回 World；
- 没有显式 actions 的旧 UI 节点仍走角色推导的单动作路径；这是兼容边界，
  不是 World 动作限制；
- World 节点 `text.rects` 和 C descriptor
  `libliui_agency_node_desc.text_rects` 提供每字符 x/y/w/h，AT-SPI Text
  的字符/范围几何优先使用它；缺省时桥仍按文本长度均分近似；
- `agency.atspi` 真实客户端覆盖多动作索引、`text.rects` 的第 1 个字符矩形、
  Value 写入、文本选区/滚动与 DoAction 后的 World 同步；
- `libliui_agency_atspi_test` 覆盖 API/同步/无总线 start 路径；
  `ui.accessibility` 与 ABI 符号/头/LLM API 索引回归通过。
