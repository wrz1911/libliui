# 景的 GUI 界面、交互与 World 节点契约

> 本分册收录景图形界面的布局、输入框与消息渲染、面板交互、World 节点映射及交互反馈规则。
> 外部 RPC 客户端与工具契约读者见主文档 [JING.md](JING.md)（含 §13.1 命令表）；数据/存储/备份见 [JING-STORAGE.md](JING-STORAGE.md)。
> 部分条目保留历史迭代定型的交互描述（含原批次标注），所描述的最终界面行为与节点映射仍属现行契约。

## 主窗口布局、输入框、消息流与面板界面

![景的浅色三栏组件化界面](images/jing-ui-three-pane.png)

浅色主题下用户消息圆角卡片、思考过程折叠卡片、代码块圆角头部栏与右栏终端卡片同屏呈现（`FE-12` 实拍于真实 KWin Wayland）：

![景的深色主题界面](images/jing-ui-dark.png)

深色主题同样基于景的 `ThemeSet` 统一配色；窄窗口配合右栏一键折叠可将空间全部留给对话阅读：

![景的窄窗与右栏折叠态](images/jing-ui-narrow-folded.png)

上图来自 `--screenshot` 的窗口内容抓帧；标题栏等窗口装饰由服务端合成器绘制，
不在 `Window::capture_next` 的内容帧内。示例会话使用本地测试数据。

界面结构：

- 默认使用 `ThemeKind::light`；
- 窗口请求服务端装饰（`DecorationMode::server_side`），由合成器显示标题栏；
  窗口以 `set_app_id("libliui-jing")` 与 `set_icon_name("libliui-jing")`
  进入桌面，与 `.desktop` 的 `Icon=libliui-jing` 共用同一套图标；
- 应用图标与托盘图标：由 `tools/jing-icon/main.cpp`（目标 `libliui_jing_icon`）
  用公开 Canvas API（Path、多色标渐变、裁剪与 EVEN_ODD 填充）在透明 Wayland
  窗口里矢量绘制，`Window::capture_next` 回读真实预乘 alpha 后，在预乘空间做
  面积加权降采样并用 `libliui_desktop_encode_bgra8` 导出 straight-alpha PNG。
  设计语言为「墨渊 · 青瓷 · 框景成象」：青瓷圆环（器 / 世界 / 外明中虚）框住
  暖金霞光与青绿远山弧线（框中之景、日光成象，与景「墨渊 · 青瓷」主题同源）。
  应用图标带墨渊圆角底座，导出 `assets/jing-icon/libliui-jing-<N>.png`
  （16/22/24/32/48/64/96/128/256/512）；托盘使用同一图案的无底砖专用图标
  `libliui-jing-tray-<N>.png`（22/32/64，内嵌到景二进制作为 `IconPixmap`
  回退，避免深色底砖在托盘面板上糊成暗块）；`scripts/render-jing-icons.sh`
  重新生成，`scripts/install-jing-icon.sh` 安装应用图标到
  `$XDG_DATA_HOME/icons/hicolor/<N>x<N>/apps/libliui-jing.png`；
- 三栏占满整个窗口，不再使用外圈卡片和栏间空隙；栏间用 1px 细线隔离，
  标题区也用同一条水平细线与内容分开；
- 三栏之间支持 `Splitter` 拖拽调宽（双击把手恢复默认宽度，宽度偏好持久化到 `app_settings`，窗口拉窄时临时收缩不覆盖偏好）；右栏支持标题行 `chevron` 按钮或 World 节点 `jing.right.collapse` **一键折叠/展开**（折叠后右栏宽度归零、中栏自动占满空间，窗口右上角显示带底色 `chevron-left` 展开按钮；折叠状态存 `app_settings.right_collapsed`）；
  右栏标题行下方带 `ui::Segmented` 分段控件，在 **“终端卡片”**（默认）与 **“实时流”**（原始系统 I/O 流）之间切换；中间会话列最大 880px，
  输入卡最大 912px，二者共享同一条居中轴，窗口全屏时保持 DSH 式阅读宽度；
- 中间栏不再有“聊天/轨迹”页签；聊天、推理过程、目标条带和右侧系统控制流
  分栏承载原来轨迹页签的内容，启动后不再需要切换视图；
- 会话级目标存在时，中间栏顶部显示高 58px 圆角白卡目标条带：左侧状态小圆点 + 「目标」正文 label + 状态 `Badge`（进行中 accent / 已阻塞 danger / 已暂停与已完成 neutral）+ 弱色 caption 轮次，副标题为按可用像素宽截断的 caption 目标描述，
  右侧同高 28px 垂直居中排布“暂停/继续”（secondary）与“清除”（ghost）按钮；退出当前回合时 stop 会把 active 目标暂停，避免
  自动续轮绕过用户停止；
- 输入卡为**圆角卡片容器 + 无框自适应多行输入 + 底部集成工具行**（`FE-05`）：
  整张圆角卡片（12px 青瓷微圆角）承载聚焦主题色描边，内部输入区透明无内框；多行高度按 `ui::TextLayout`
  折行数自动在 **1～8 行**间增长（空态约 100px 紧凑总高，超出 8 行内部滚动），每次帧前按当前面板宽度
  重新测量行数，因此拖拽左右分栏或缩放窗口时高度实时自适应不冻结，发送清空后自动回落到 1 行最小高度；
  底部集成工具行固定单行不折行（高 30px，契约顺序左起紧凑排列：“控制”按钮、权限 `menu_button`（锁图标）、模型 `menu_button`
  （sparkles 图标）——三个辅助按钮平时统一 `ghost` 单色低噪音风格，菜单打开或 `full_access` 放权态切 `tonal` 轻高亮；
  最右侧为固定 80×30 的“发送/停止”统一主按钮，带 `send`/`square` 图标，busy 切换尺寸不变）；
  模型与权限按钮宽度按 `sync_composer_metrics` 帧首实测 label 像素宽 + 72 紧凑收缩（上限钳制），按钮内容由应用层
  `draw_tracked_menu_button` 左对齐绘制（icon 在 `x+12`、文字在 `x+34`、文字宽恒为 `rect.width - 68` 截断、chevron 固定在右侧 `x+width-26`），
  保证任意长度下文字与 chevron 恒留 8px 净距且绘制/点击命中/World bounds 共用同一 `LayoutSnapshot.toolbar` 矩形；
  卡片下方页脚精简为左侧弱色 `Enter 发送 · Shift+Enter 换行`（busy 时 `Enter 追加排队`）与右侧上下文占用，距窗口底边留有舒适呼吸空间；
- Composer 多行滚动与翻阅（第 26 批）：输入超过 8 行（`composer_max_lines`）封顶时，文本区右缘内侧自动绘制 4px 纵向细滚动条滑块（CPU 预混不透明灰阶色，与文字右界留 3px 净距、不改变折行宽度；轨道/热区由 `input_scrollbar_track_rect` / `input_scrollbar_hit_rect` 纯函数驱动绘制与命中同源），支持点击轨道按比例跳转与拖拽滑块；鼠标滚轮在文本区按标准 3 行步进翻阅并收敛到 `[0, max_scroll]`，翻阅期间挂起「光标强制拉回视野」，一旦输入文字、删除或移动光标立即恢复 caret 跟随，失焦后重置。
- 助手最终消息使用公共 Markdown 渲染器（`include/libliui/ui/markdown.hpp`，
  B-758 起由 vendored md4c 0.6 解析；景的 `main.cpp` 直接使用公共 API，并
  通过本地 helper 注入 `jing-copy-code:` 回调）：CommonMark/GFM 的
  ATX/Setext 标题、段落与软/硬换行、一体式圆角代码卡（连续紧贴的头栏与代码体合并绘制一张 8px 圆角细边外卡，头栏为语言标签 + `· 复制` 弱灰无下划线链接，下方紧贴等宽代码主体）、引用块（左侧 3px 圆角竖条读主题自定义色 `quote_bar`（景设浅 `#8BBDB7`/深 `#467A74` 柔和青瓷，外部默认主题回退原 `LINE`），字色 `text_dim` 保持安静克制）、嵌套无序/有序/任务列表、分隔线（1px 圆角 0 细线读主题自定义色 `rule_line`，景设浅 `#D8E2E8`/深 `#2C3843`，默认主题回退 `LINE`）、GFM 表格
  （结构化表格 `ui::DocumentTable`：8px 圆角细边框、表头 `fill` 底色加粗正文色、偶数数据行预混不透明斑马纹、行内边距 `pad_x=10`/`pad_y=6`、保留列对齐/合并与单元格内行内 run）、转义/实体、行内代码 span（圆润胶囊：景主题 `inline_code_bg` 浅 `#D8E4EA`/深 `#2E3C48` 底 + 青瓷 `accent` 等宽字色，`pad_x=4`/`pad_y=1.5` 圆角 4px 仅作用于绘制背景不影响排版宽高与折行；未提供该自定义 token 的外部应用回退原 `FILL` 行为）、
  粗体/斜体/粗斜体/删除线、内联/引用式/折叠式/快捷链接、图片（alt+链接
  回退，不加载网络图片）、自动链接；原始 HTML 禁用并按字面文本显示；
  任务列表项只读配色（景层 `polish_entry_code_headers` 原地改 `color` 不动文本与标志：`☑` 已完成项前缀青瓷 `accent` + 正文 `text_dim` 弱化，未完成的 `☐` 前缀 `text_dim` + 正文 `text` 保持深色，含链接与行内代码的正文 run 不覆盖）、标题垂直节奏分层（H1/H2 `before=14/after=5`、H3 `before=12/after=4`、H4 `before=10/after=3`，分节上方间距明显大于段落间距）；用户消息、推理过程和 shell 输出仍按纯文本（保留原有 ``` 围栏的简单
  处理，这是当前有意决定）；
- 空态视觉层级统一：中栏会话为空时在视口中上部绘制欢迎引导区（`accent_soft` 52×52 圆角徽章 + `sparkles` 青瓷图标、主标题「今天想做点什么？」、原副标题「说出你的愿望，景会在这里推理并回答。」、宽≥540 且高≥360 时追加三个 `fill` 扁平信息块「编写与修改 / 执行与调试 / 检索与阅读」配 `square-pen`/`keyboard`/`search` 图标，纯展示无按钮描边且不可滚动），右栏实时流为空时绘制居中的 `list-ordered` 图标徽章 + 原说明文字；右栏「终端卡片」空态为三行原说明上方加 `keyboard` 图标徽章，标题「暂无终端作业」改用正文色提升层级；
- 用户消息渲染在独立圆角浅灰气泡卡片中，思考折叠卡与工具卡片为 elevated 白卡细边外壳（与用户气泡分层），助手回复保持全宽 Markdown；
  助手消息末尾有精简的 `复制 · 导出` 小操作行（caption 无下划线链接），`复制`（与 `导出` 均为弱化的 caption 中性灰无下划线文字链接，点击仍可执行）把整条消息复制到剪贴板
  （带 artifact 时复制完整文本），`导出`（`jing-export-entry:<id>`）把该条文本写出到 `$JING_STATE_DIR/exports/message-<id>.md`，
  用户消息卡片内同样带此操作行；点击 `复制` 时状态栏显示
  “已复制此条”；聊天和控制流的文档链接由离屏 `DocumentHitTester::link_at`
  命中后分派：`jing-copy-code:<n>` 复制该条目第 n 个围栏代码块（按
  `markdown::code_blocks()` 的渲染顺序解析），`jing-copy-entry:<id>` 复制
  整条消息；`http://`、`https://`、`mailto:` 链接点击后由
  `jing::open_external_url()` 在后台线程用桌面默认程序打开（`xdg-open`，
  失败回退 `gio open`），状态栏显示“正在打开链接…”，不阻塞界面；其它未知
  scheme 的链接不处理；
- 聊天与控制流的事件标题统一为「标题 + 尾部弱化时间戳」：标题用 label
  样式（用户 accent、景 text、工具/过程/系统 text_dim、错误 danger），
  本地时区 `MM-DD HH:MM:SS` 时间戳移到标题末尾、改成 faint 小号说明文字
  （前面空两格分隔），不再和标题一样醒目；频道前缀（`[聊天]`/`[控制流]`）
  与 `· 附件` 标记也改为 faint caption；分支复制事件时保留原事件时间；
  中栏 `Entry::Kind::error` 按语义分为两级 Callout 卡（8px 圆角、`line` 细边、左侧 3px 竖条、语义图标与 indent 36 对齐的标题/正文/复制列，`entry_doc_layout_width` 统一测量/绘制/位置/链接宽度）：真实故障（标题 `出错了`/`连接已断开` 等）用 `danger_soft` 浅柔红底 + `danger` 竖条与 `circle-alert` 图标 + 红标题，降级/截断/内容安全/会话锁定等提示（`notice` 级，兼容历史标题为 `注意` 的旧记录自动按正文识别）用 `accent_soft` 青瓷浅雾底 + `accent` 竖条与 `info` 图标 + 正文色标题；错误详情若含原始 JSON 仅在展示层提取 `error.message` 并解码中文转义，存储与复制原文不变；源头事件标题保留 `event.title`（不再硬编码为 `注意`）；
- 卡片下方右侧显示当前上下文占用：48×4 细 `Progress` 小进度条 + `上下文 42% · 12.3K / 1.0M` 文字（左条右文垂直居中对齐，空间不足时只画文字，不再在会话视口顶部另画悬空进度条），数据来自
  Chat Completions 的 prompt token 用量与 `context_window_tokens`（默认
  1,048,576）；新会话或切换会话时清空显示，下一次模型响应后更新；
- 输入框启动后自动聚焦，聚焦时有可见光标与焦点描边；点击卡片任意空白处
  也会进入输入状态，输入法预编辑文本会显示在输入框内；
- 输入框支持完整多行编辑：Enter 发送、Shift+Enter 换行、方向键上下跨行、
  Home/End 行首行尾、Ctrl+Home/End 文档首尾、Shift+方向键选择、
  Ctrl+方向键按词移动、Backspace/Delete、Ctrl+Backspace/Delete 按词删除、
  Ctrl+Z/Y 与 Ctrl+Shift+Z 撤销/重做、Ctrl+A/C/V/X、鼠标点击定位、
  拖动选择、双击选词、三击选行；右键输入框弹出撤销/重做/剪切/复制/
  粘贴/全选菜单；输入框支持 IME 预编辑、滚轮纵向滚动和超长无断行机会
  文本的横向滚动；文本、选区、撤销/重做、IME preedit 与按键回退由公共
  `ui::TextEdit` 维护，多行折行、caret、selection 和 position 几何由公共
  `ui::TextLayout` 维护；景只保留滚动、键位映射、绘制样式与焦点策略；
  搜索框同样使用单行 `ui::TextEdit` 维护文本、选区和 IME 状态（外观由 `ui::SearchField` 绘制）；
- 英文/输入法关闭状态使用按键文本输入；中文输入法预编辑和提交会接管
  同一段文本，并撤回按键回退文本，避免拼音重复进入输入框；
- 输入法候选窗锚点跟随文本光标：按自动折行、纵向滚动和 preedit 光标计算
  光标矩形，并同步 surrounding、cursor、anchor；侧栏搜索框也跟随自己的
  光标，而不是把整个输入框矩形当作候选窗位置；
- 文本输入向 IME 声明内容类型：会话输入框为 multiline，搜索框、重命名和
  host 输入框为单行，均声明 `preedit_shown`；四个字段使用稳定 `field_id`，
  切换时由核心重新 enable 输入法上下文；preedit 范围和 hint 在输入框中
  以下划线显示（B-756）；
- 会话/系统面板的竖向滚动条支持点击轨道跳转和拖动滑块，滚轮滚动仍然可用；
  滚动条轨道/滑块几何、命中与拖动值换算复用公开
  `libliui_ui_scrollbar_layout`/`hit`/`drag_value`；
  会话和系统区正文都可以用鼠标拖选，选区以半透明高亮显示；右键选区弹出
  “复制”菜单，复制的是选中的文字片段，无选区时复制项禁用；两个面板复用
  同一套公开 `DocumentHitTester` 离屏命中与剪贴板路径；景不链接
  `libliui_core_internal`；
- 滚轮按事件的像素增量滚动，不以固定倍率放大；会话、系统和侧栏各自维护
  目标位置，通过 16ms 滚动泵做平滑逼近，内容高度变化时重新钳制目标；
  流式思考/回答期间用滚动条、滚轮或中键平移离开底部后，实时条目增删和
  重排不会把会话视图拉回顶部或底部，停留在用户预览的位置；
- 打开窗口、打开/切换/新建/分支会话时，会话视图默认定位到最底部（最后
  一条消息）；启动恢复上次会话时同样从底部开始；
- 按住鼠标中键可在会话或控制流区背景上下拖动来平移内容，拖动时使用抓取
  光标；滚动条和滚轮入口继续保留；
- 左侧栏：景品牌、带 `+` 图标的主题色主按钮“新对话”和应用层扁平自绘会话列表
  （双行：小图标 + 标题 + 条目数与时间；列表直接融入侧栏底色、无浮层托盘与阴影，当前会话以柔和 `accent_soft`
  浅雾底与主题色图标标识、文字保持正文灰阶，分支会话按层级缩进并带分支图标，悬停行显示浅灰圆角底并在右侧垂直居中
  出现 `⋯` 快捷菜单按钮且文字自动避让，右键菜单保持原语义，搜索结果行复用同一扁平行样式：第一行为会话标题与事件名、第二行改为 `HH:MM` 短时间 + 匹配上下文片段（`snippet` 单行清理）取代原先占满整行的长日期，搜索无结果时左栏居中显示 `search` 图标徽章、「没有匹配结果」与建议说明；非搜索结果会话行**仅当标题按 `fit_text_to_width` 实际被截断时**才提供「完整会话标题」悬停 Tooltip（450ms 延时高反差胶囊，完整可见标题不弹冗余 Tip，目标矩形避开右侧 `⋯` 按钮热区））；会话标题右侧有“导出”和“分支”
  按钮（右缘与搜索行右缘对齐，宽 56 紧凑 ghost，拖拽最小 200px 宽度下仍与标题保持净距）；搜索行由等高 34px 的搜索输入框与右侧细边圆角「全部/当前」范围按钮并排组成（选中「当前」时 `accent_soft` 浅雾底主题色文字）；左栏所有控件矩形由 `sidebar_*_rect_in(sb)` 纯函数族统一派生，无参包装与 `compute_layout_snapshot` 共同调用同一实现，确保 draw/点击命中/World bounds 严格同源；左栏底部为 2×2 ghost 图标网格（冷归档、账本、记忆、设置）；左右分栏边界带
  `Splitter` 拖拽把手（悬停/拖拽变色、双击把手恢复默认宽度），拖拽宽度在松开时持久化到
  `app_settings` 的 `sidebar_width` / `right_width`，窗口拉窄时临时收缩不覆盖已存偏好宽度，
  窗口恢复或重启后自动还原；“分支”复制当前会话创建一个独立分支，新会话记录 `parent_id`；右键
  用户消息还有“从此消息分支”，复制该消息之前的事件、恢复当时 Agent 历史并把
  原消息退回输入框，方便编辑后重发；“导出”
  把当前会话写到 `$JING_STATE_DIR/exports/<id>.jsonl` 与 `.html`；
- 会话列表按“当前会话”和“已归档”两组显示，并标出各组数量；右键点击会话行
  弹出菜单（`ui::Menu`，外框矩形统一由 `session_context_menu_rect` 给出，绘制/点击/World 同源）按相关性分三组：「重命名 / 分支此会话」（`jing.session_menu.rename` / `.fork`）｜「导出此会话 / 归档或取消归档」（`.export` / `.toggle`）｜已归档会话追加「删除」（`.delete` danger 红字）；菜单构建数据 `build_menu_entries("session")` 同时驱动绘制槽位、点击矩形、World 子项和鼠标点击 `world_action`（与键盘 Enter 同一 invoke 后端），分支/导出针对被右键的那个会话（非当前会话先切过去再执行）；“重命名”打开 420×212 青瓷模态对话框（0.38 轻遮罩、14px 圆角白卡双层阴影，标题“重命名会话”、预填当前标题的高 36 输入框（光标与 `field_pad_x` 同源）、64px 底部分隔按钮栏内“取消/保存”32px 按钮与弱色快捷键提示共线，
  “取消/保存”按钮，Enter 保存、Esc 取消、Ctrl+A 全选、支持粘贴/输入法），
  确认后调用 `SessionStore::rename_session`（去除首尾空白与换行、最多 80
  字节 UTF-8、更新 sessions 行、内存摘要与当前标题），状态栏“已重命名会话”；
  分支会话用分支折角图标与 `detail` 中的“分支 · 消息数量 · 时间”标识（普通会话为对话气泡图标），
  会话行高 48px 与 World `jing.session.<id>` 矩形同源，当前会话高亮；
- 模态确认与界面反馈（`FE-10`）：删除已归档会话、删除远程主机、恢复覆盖三类确认统一使用
  `ui::DialogDesc` 圆角卡片 + 0.38 轻遮罩 + 底部按钮栏分隔线（32px 按钮、正文逐行像素截断）+ 焦点陷阱（Tab/Shift+Tab 仅在确认/取消按钮间循环，Escape 取消、
  Enter 确认，打开期间其它按键与背景点击被拦截；关闭或确认后焦点归还给触发按钮，World 按钮节点通过
  `state.focused` 反映当前焦点供 LAP 校验）。右下角提供 `ui::Toast` 轻提示队列（最多 3 条、3.6 秒自动消失，
- 非胶囊控件圆角统一收口（第 28 批，参照 DSH unified corner-radius standard 与 hds#1470）：`toast` / `tooltip` / `text_area` 公共圆角由 `min(h/2, radius*2)`（14~16px 药丸）统一改为 `min(h/2, radius)`（8px 微圆角）；`segmented` 分段控件外轨道改 8px 微圆角、内滑块按 inset=3px 取同心圆角 `max(0, outer_radius - inset)`（即 8-3=5px），内外弧线严格平行不再「胶囊套胶囊」；`text_area` 同步去掉与 `text_field` 同款的内层 accent 描边双环。`slider` / `chip` 等刻意胶囊形态组件保留半圆不动。
  支持图标与错误色，长文本按像素宽省略号截断不硬切半字，用于复制/导出成功、备份完成、删除主机、远端断连提醒等，不拦截鼠标）；Agent 回合忙碌期间
  中栏顶栏状态文字（如「景正在思考…」）左侧显示青瓷色 `Spinner` 旋转指示（不占对话流位置、不遮挡刚发出的消息，全忙碌阶段一致）；图标按钮（右栏折叠按钮、会话行悬停 `⋯` 菜单按钮）悬停约 0.45 秒后弹出延时 `Tooltip` 说明气泡（深墨底白字高反差胶囊，随深浅主题 token 自动反转；模态/弹层/菜单打开期间不弹出底层悬停 Tooltip）。
- 删除已归档会话：只有已归档分组的会话菜单出现“删除”；点击后弹出一次确认
  对话框（标题“删除已归档会话”，显示会话标题、将删除的分支数，并写明
  “本机备份、状态备份与冷归档存档保持不动”；默认聚焦「取消」，Tab/←→ 方向键切换焦点，Enter/Space 触发当前焦点按钮（取消或删除），Esc 取消
  放弃）。确认后从主数据库删除该会话树——会话本身及所有 `parent_id` 后代
  分支的 `events`/`events_fts`、`session_state`、`user_checkpoints`、
  `session_settings`、`operations`（含 `operations_fts` 触发器）与 `sessions`
  行；**不动** `archived_sessions`/`archived_events` 等冷归档表、`backups`/
  `backup_links` 备份记录、`jobs` 与 artifact 文件（备份与存档不管）。若该树
  包含当前会话，先切到其它未归档会话（没有则新建）再删。删除后状态栏显示
  “已删除归档会话”（有分支时带分支数）；World 暴露 `jing.session_menu`
  （子项 `.toggle`/`.rename`/`.delete` 及新增的 `.fork`/`.export`）与 `jing.session_delete_confirm`
  （`.ok`/`.cancel`）节点；`jing.session_delete` 在真实窗口里用右键注入验证
  菜单项出现、取消不动、确认后会话/事件/状态/设置删除而 backup 与归档行仍在；
- 左侧栏会话列表上方有 `ui::SearchField` 搜索框（带放大镜图标与右侧 `×` 一键清除，`Ctrl+F` 聚焦，Esc 离开）；输入实时查询
  当前会话或全部会话（右侧“当前/全部”切换），结果列表显示会话标题、事件
  标题、通道、时间和 FTS 片段；点击结果（或按 Enter）会打开对应会话，按命中
  的频道分别滚动到主聊天区或右侧控制流，并在需要时继续加载更早事件；搜索框
  非空时，聊天和控制流条目里与查询匹配的子串以青瓷 `accent` 字色高亮（无下划线、不加粗改字宽，不引起折行跳动）（按空白
  拆成多个词、大小写不敏感、长词优先；文档缓存签名包含查询哈希，改查询即重绘，
  颜色/下划线不改字形布局）；查询文本、选区与 IME 状态由单行 `ui::TextEdit`
  维护；
- 中间栏：当前会话的 Agent 推理/对话与愿望输入；推理、工具步骤与回答增量
  进入主对话流，工具细节不伪装成助手回答；目标条带位于消息流顶部；
- `process`（思考过程）条目为独立圆角卡片：流式思考默认展开（卡片头 `▾ 思考过程 · 思考中…`），
  回合完成后按策略默认折叠为圆角摘要卡片（`▸ 思考过程 · <步骤后缀> · N 行 · 时间   展开`，高约 50px）；
  点击卡片头部行（`block 0`）或对 `process` 类型的 `jing.message.<id>` World 节点执行 `invoke`
  在展开/收起间切换（用户手动选择存入 `expanded_process_entries`/`collapsed_process_entries` 覆盖默认策略）；
  折叠策略可在“设置 → 工作区 → 思考过程折叠策略”切换“完成后折叠/保持展开”（存 `app_settings.reasoning_auto_fold`，
  对应 World 按钮 `jing.settings.reasoning.autofold` / `.keep`）。展开后整张卡片内按原始行分组显示：
  `[工具] …` 行高亮为标签样式，紧随其后的 `[结果] …` 行缩进 14px 并显示为
  说明文字，普通推理行保持暗色正文；完整文本超过 64 KB 或 800 行时只显示前
  300 行/24 KB 与后 300 行/24 KB，中间给出折叠计数，完整内容仍保存在会话
  记录中。右栏「实时流」中的 `shell · stdout/stderr` 流块采用紧凑等宽网格卡片（头部 `stdout`/`stderr` 小标签 + `HH:MM:SS` 弱色时间戳，正文 `caption` 等宽 `mono=true` 左缩进 12 对齐，超长仍按 4000B/40 行折叠并附 `jing-toggle-shell:<id>` 链接展开），非工具的系统过程说明条目正文用 `caption`/`text_dim` 灰阶退后一层；工具折叠胶囊的位置、高度与点击展开语义保持不变；控制流里的过程条目（如“控制 · 停止”）不折叠；会话存储与 Agent
  历史仍是全文；`jing.message.*` World 节点对超过 16KB 的条目发布头 7KB +
  尾 7KB 预览，中间一行 `……[景：World 预览省略 N 字节；完整内容见会话记录
  entry <id>]……`，并设 `help_text` 注明原文/省略字节数与 entry id（完整内容
  在会话记录中，用 entry id 检索）；
- 长条目在会话存储里转为 artifact 预览（超过 16 KiB 时 `entry.text` 为头段
  预览 + `…[artifact <id>]` 标记，`artifact_id` 指向完整文本）：界面上剥掉
  原始标记行，末尾显示 `▸ 展开全文 · 附件 <id>`，点击后从会话存储读取完整
  内容（一次最多 4 MiB，再大时按 200 KB/2000 行头尾折叠）并切换为
  `▾ 收起全文`；预览标记与正文渲染一致，聊天和系统控制流都支持。远端会话
  镜像首次没有 blob 时经 RPC `artifact.read` 异步取回并缓存到 mirror（状态栏
  “正在从远端读取附件…”），连接不可用或读取失败时在状态栏说明；
- 文本/输入框右键菜单直接复用公共 `ui::Menu` 组件（10px 圆角白卡、双层柔和阴影、内边距 6px、34px 行高、分隔线 9px、内置语义图标、悬停底色与焦点环，`place_floating` 在光标附近自动避让出屏）；菜单打开期间支持 Up/Down/Tab 跳过禁用项与分隔线循环、Enter/Space 执行焦点项、Esc 关闭，任意其它按键仅关闭菜单并拦截消费，**绝不穿透到被遮挡输入框触发编辑或误发送回车**。文本右键菜单直接复用公共 `ui::Menu` 组件（`draw_menu`/`measure_menu`）绘制而非手写自绘，与模型/权限/会话菜单像素级同一组件（消除自绘行宽 `width-12` 与公共 `width-18` 的 6px 偏差），并按分组插入 `MenuItemFlag::separator` 分隔线（输入框：撤销重做｜剪切复制粘贴｜全选；消息菜单：复制选区｜分支与编辑重发｜复制此条与导出此条）；`text_context_menu_slots()` 统一输出槽位序列（≥0 为原 action 索引，-1 为分隔线），绘制、命中 `text_context_menu_item_rect`（与公共 `item_band` 同公式）与键盘 Up/Down/Tab 循环共同消费同一槽位序列并自动跳过 disabled 与分隔线，菜单原 action 处理逻辑保持不变；菜单期间鼠标移动也只刷新行悬停不穿透选区。
- 会话/控制流的右键菜单保留“复制”（选区）与用户消息的“从此消息分支”，`entry_id_at_point` 补齐与左键一致的槽位垂直区间兜底（点在气泡内边距或文字右侧空白也能拿到条目 id，不再退化成缺「复制此条」的残缺菜单），
  并增加“复制此条”：复制鼠标所在条目的整段文本；条目带 artifact 时优先
  复制 artifact 里的完整文本，读不到再退回预览正文；“导出此条”把该条写入
  `<state>/exports/<session>-entry-<id>.md`（标题、时间与正文；工具结果包在
  代码围栏里，带 artifact 时导出完整文本），状态栏显示路径；用户消息还提供
  “编辑并重发”：原地调用 `SessionStore::truncate_from_entry` 删除该用户
  消息及之后的事件/operations/检查点，恢复该消息前的 Agent 历史，
  entries 快照同步收缩并复用被删的 seq 号；文本放回输入框（状态栏“已撤回
  这条消息，编辑后重新发送”），编辑后再发送；空会话时标题重置为“新对话”；
- 控制流里工具结果条目（标题以“结果”结尾或“询问 · 回答”）如果紧跟在
  同一通道的工具调用条目之后，显示为 `↳ <标题>` 小标题（12px 缩进、无时间戳），
  与上面的调用、stdout/stderr 片段在视觉上成组；
- shell 工具卡展开后的非 diff stdout/stderr 统一使用等宽字体（`mono=true`、`caption` 字号与 Markdown 代码块一致）并各自放入单个 `LIBLIUI_UI_DOCUMENT_BLOCK_CODE` 圆角代码卡（`pad_x=10`/`pad_y=6`，先经 `display_clean_text` 去除 ANSI 控制序列并裁去尾部空行）；`stdout`/`stderr` 小标签与代码框左缘同取 `indent=12` 与卡片标题左缘对齐，保证 `ps`/目录列表表格逐列对齐、编译器 `^` 诊断指针精确指向对应列；unified diff 继续保持原红绿增删行高亮分支不变；
- shell stdout/stderr 如果看起来是 unified diff（`diff --git` 或同时含
  `+++`/`@@` 标记），按行着色并改用等宽字体：`+` 行绿色、`-` 行红色、`@@`
  行水色、`diff --git`/`index`/`---`/`+++` 等头信息为暗色说明文字；其余
  输出保持纯文本；
- 右侧栏：系统控制与 shell I/O；命令、stdout/stderr 片段和结果实时进入面板；
  显示层会清理 ANSI/回车/制表符，把 shell 退出码、pid、job、信号和超时等
  折叠为摘要行，stdout/stderr 分区显示；输出超过 40 行或 4000 字节时默认按头
  12 行/2200 字节 + `…… 已折叠 N 行 / M 字节；点击展开完整输出 ……` + 尾
  12 行/2200 字节折叠，底部显示 `▸ 展开完整输出` 链接（点击后切换为
  `▾ 收起完整输出` 并显示全文；`jing-toggle-shell:<id>`，状态栏提示）；流式的
  `shell · stdout`/`shell · stderr` 条目同样按此折叠；超过 16 KiB 的整条结果
  仍走 artifact 预览、由附件页脚展开完整记录；工具结果中的 JSON 做缩进并按 token
  着色（键 accent、字符串值 wood、数字 water、`true`/`false` fire、`null`
  暗色、标点与缩进 text_dim，全部等宽字体）；连续同标题
  的 stdout/stderr chunk 在显示层沿用首个标题与时间；原始事件文本与 SQLite
  内容不变。控制流里的工具条目（`shell · 命令`、`shell · 结果`、`文件 · *`、
  `进程 · *`、`会话检索 · 结果` 等所有 `Kind::tool`，shell stdout/stderr
  流片段除外）默认折叠为一行摘要：`▸ 标题 · <正文首行（空白折叠、48 字节内）>
  ·  时间（点击展开）`（紧跟工具调用的结果行为 `↳ 标题 · 摘要（点击展开）`），
  折叠胶囊内采用「动作短标签 + 主体摘要」层级（`fit_path_budget` / `fit_label_px`）：`short_tool_verb_label` 将「文件 · 读取」提取为 `读取`（caption 灰小字前缀，固定完整保留），命令/输出/文件名摘要提升为 `label` 正文深色主体；路径类摘要经 `compact_path_display`（`/home/<u>/` 缩为 `~/`）与 `fit_path_budget` 优先保证完整文件名不被省略号截半、有余量再补父目录，非路径摘要头部截断；`summarize_tool_entry_text` 对 shell 键值对或 JSON 结果优先提取真实 `stdout`/`stderr` 首个非空行（非零退出优先 `stderr`）而非重复显示 `exit_code:` 前缀，并沿用校准字宽预算避免文字到 chevron 间留大块空白；胶囊外框矩形、`indent`、单 block 与点击折叠语义完全不变；点击摘要展开完整内容（JSON 着色/缩进、shell 输出、图片缩略图、附件页脚等），
  展开后标题行显示 `（点击收起）`、点击标题行收起；展开状态存于
  `expanded_tool_entries_`，文档签名包含展开位（256）；折叠时不查找、不叠加
  图片缩略图；
- 多模态内联：工具结果 JSON 带图像 artifact 时（`desktop_observe` 的
  `artifact_id`/`width`/`height`/`media.mime`/`media.artifact.media_type`，
  支持 `image/bgra8` 原始 BGRA 与 `image/png`）在条目末尾追加
  §BT§图片 W×H · PNG§BT§ 简洁说明行（caption、text_dim、与标题同为 §BT§indent=12§BT§ 左缘对齐）和一个
  §BT§style=0§BT§ 透明占位块（不可见 §BT§" "§BT§ run 以 §BT§spacing_before=kImageThumbFrameH=168§BT§ 撑出无背景无竖线的纯空白框，
  杜绝早期误用 QUOTE 样式占位多画出的左侧引用竖线；末尾 §BT§spacing_after=kImageThumbAfter=4§BT§）；绘制时
  §BT§draw_entry_image_overlay§BT§ 以同参 spacer 调 §BT§measure_document§BT§ 实测精确块高并反推出框位（与排版高度严格同源），
  在其中按原图宽高比 §BT§contain§BT§（§BT§image_thumb_fit_size§BT§，最大高 164px、不裁切不拉伸）**左对齐于 §BT§indent=12§BT§** 绘制
  8px 圆角缩略图并描 1px §BT§line§BT§ 细边（横图与竖屏截图均保持自然比例），解码结果与
  §BT§core::Texture§BT§ 各按 artifact id 缓存最近 8 张；解码中或远端镜像尚无 blob 时绘制带居中 §BT§image§BT§ 图标的圆角浅底占位框
  （远端镜像会在缺 blob 时异步请求 §BT§artifact.read§BT§，缓存后失效解码缓存并重绘）；§BT§SessionStore::artifact_info(id)§BT§ 查询媒体类型；
- 会话渲染按条目缓存测量高度，滚动区域只绘制当前可见的条目；流式追加
  只测量新增条目，不再每帧为整段会话重建文档；尾部临时流式条目通过
  `DocumentFlow::invalidate` 局部重算，不重排整段历史。

## 左栏面板 World 节点与命令映射（来自原运行章节）

- `jing.new_chat`、`jing.fork`、`jing.export`、`jing.settings`、
  `jing.permission`、`jing.model`、`jing.send` 是按钮，提供 `invoke` action；
  `jing.stop` 只在本回合运行中出现；
- `jing.jobs` 是右栏标题行的“作业”按钮（value `运行中/总数`，description
  列出 shell 与备份/恢复任务的 id、状态与命令，无任务时 disabled），
  `invoke` 打开/关闭
  作业面板；面板打开时出现 `jing.jobs.panel`（dialog）、
  `jing.jobs.row.<i>`（label，value 带“运行中/已结束”）与每个未结束任务的
  `jing.jobs.stop.<i>` 按钮（shell 停止、异步任务取消；`invoke` 只标记停止，
  不阻塞界面）、
  `jing.jobs.close`；面板最多显示 6 行；
- 左侧栏有 `jing.archive`“冷归档”按钮，打开 `jing.archive.panel`（青瓷分组列表弹层（双主题三级明度阶梯：浅色外灰 `bg` 内白 `elevated`，深色由弹层 `elevated` 抬升至内卡 `fill`、边框用 `surface_edge`）：
  标题+副标题与右上角关闭按钮、白卡列表按行数自适应高度）：
  显示归档会话/事件/操作数量与热库大小，并按「标题 + 条目数与时间」双行列出归档会话（不在屏幕拼接内部 ID）；
  `jing.archive.open.<i>` 打开归档会话（触发事件移回热库），另有
  `jing.archive.close`；
- 左侧栏底部有 `jing.memory`“记忆与待办”按钮，打开 `jing.memory.panel`（左右等高分组卡片并列，
  空态在各自卡片内居中，关闭按钮在右上角）：
  左栏展示最近 5 条跨会话记忆笔记（`jing.memory.note.<i>`，可删除），右栏展示当前会话
  最近 4 条待办（`jing.todo.row.<i>`，以勾选/圆圈状态标识并可切换 pending/completed）；
  数据来自 `memory_notes` 与 `session_todos`，不新增存储表；
- 左侧栏 `jing.operations`“操作账本”打开 `jing.operations.panel`，展示最近
  6 条操作记录（tool/command/workspace/cwd）；只读 shell 命令带
  `jing.operations.replay.<i>`“重放”按钮，通过 `Agent::replay_read_only_command`
  再执行一次，只允许通过只读白名单且当前设置不需要审批的命令，不写入新的
  操作账本行；重放使用当前工作区/权限，不恢复历史 cwd；其他命令不提供重放；
- `jing.sessions` 是会话列表分组，子节点 `jing.session.<id>` 提供 `invoke`
  action 打开会话并带当前会话的 `selected` 状态；搜索激活时改为
  `jing.search_results` 与 `jing.search_result.<session_id>.<seq>`；
- `jing.permission_menu` / `jing.model_menu` 只在菜单打开时出现，子项
  `jing.permission.<mode>`、`jing.model_option.<model>`、
  `jing.effort_option.<effort>` 用 `invoke` 选择模式；
- `jing.settings_panel`（role `dialog`）和
  `jing.settings.tab.<account|workspace|hosts|backup|recovery>` 与
  `jing.settings.hosts.item.<index>`
  只在设置面板打开时出现；面板本身提供 `close` action，页签提供 `invoke`；
- 新增命令 `permission.set`（`mode`）与 `model.set`（`model`、`effort`），
  便于外部 Agent 直接设置而不依赖菜单打开状态；

## 审批、提问与界面交互规则汇总

- 工具审批卡片（`FE-08` 由全屏遮罩模态改为会话内吸底醒目卡片）：位于 Composer 输入卡片正上方、居中于对话栏，
  不带全屏黑遮罩（上下文保持可见、审批期间可滚动阅读聊天流，点击卡片外部不关闭也不拦截），以细边框与左侧主题色状态竖条、警示图标、
  `待确认` Badge、code_bg 冷灰等宽字体命令预览框和底部按钮栏（细分隔线、32px 按钮，右侧「拒绝」与最右主按钮「允许执行」，左侧「本会话记住/本回合全部允许」）呈现；标题行右侧 `待确认` Badge 左侧提供「展开全部/收起」与「复制命令」ghost 辅助按钮（纯函数 `approval_expand_rect`/`approval_copy_rect` 驱动绘制与点击，窄卡 <450px 自动用短标签），点击展开后卡片向上生长（`approval_panel_rect` 按可用空间最高 476px，折叠态保持 232px，展开态新命令弹出时自动复位收起）且底部四个决策按钮始终原位可见；命令预览改用 `approval_command_display_preview` 按 `cmd_box` 高度折算完整可容纳行数（`caption` 等宽），行数放得下就完整显示、放不下则显示前 N-1 行完整代码 + 一行「其余 N 行未展开」摘要，绝不再用半行硬切或藏起后半段风险命令；「复制命令」直接复制完整未截断的 `approval_command_` 到剪贴板并提示「已复制完整命令」Toast，无需先允许执行；
  除“允许执行/拒绝”外有“本回合全部允许”（键 `A`：本回合剩余审批
  自动通过，回合开始/结束时复位）和“本会话记住”（本会话内相同命令不再
  询问）；World 对应 `jing.approval`（常驻容器节点，仅在有待批请求时带 `allow`/`deny` 等 action 与挂载子按钮）
  及 `jing.approval.allow`/`jing.approval.allow_turn`/`jing.approval.remember`/`jing.approval.deny` 子按钮，以及同名去 `jing.` 前缀的
- 审批卡与过程展开分层（第 29 批）：吸底审批卡标题行右侧的「展开全部 / 收起」与「复制命令」已补入 World 节点 `jing.approval.expand` / `jing.approval.copy`（`invoke` 动作与鼠标点击完全同源，`bounds` 取自 `approval_expand_rect` / `approval_copy_rect`，绘制端 `draw_tracked_button` 同步绑定 `action_node`）；展开态卡片高度改为按完整命令 `measure_document` 实测折行高度计算（下限 232px、上限 `min(476, avail_h)`），短命令展开不再撑出大片空白灰底，长命令仍向上生长显示更多行。副标题与标题文字列（`x+44`）左对齐，`Enter` / `A` / `Esc` 用正文深色突出显示。过程折叠卡展开后的 `[工具]` / `[结果]` 行拆为「标签 run + 正文 run」（`[工具]` 青瓷 caption 标签配正文色 label、`[结果]` 弱色标签缩进配 `text_dim` 摘要，组间 9px / 组内 2px），**两个 run 文本拼接与原行字节完全一致**（保留 `[工具]`/`[结果]` 字面契约）。
- 提问卡键盘/鼠标焦点模型（第 30 批，参照 Claude AskUserQuestion Anatomy 与 ADR 0124）：修复了两个交互缺陷——① 原 `allow_free_text=true` 时键盘事件提前交给文本框并 `return`，底栏却写「数字键选择」（数字键根本选不了选项）；② 鼠标点击自由文本输入框区域在鼠标分支被直接 `return`，无法点击定位光标。现引入 `question_focus_index_`（`-1`=自由文本输入框聚焦，`>=0`=对应选项行聚焦）：自由文本卡打开时默认聚焦输入框可直接打字，纯选项卡默认聚焦选项 0；`↑`/`↓`/`Tab`（含 `Shift+Tab`）在选项行与输入框间移动焦点，焦点在选项时 `Enter`/`Space` 选择当前 Active row、数字键 `1`~`9` 直选对应项，焦点在输入框时数字正常输入、`Enter` 提交文本、`↑` 回到最后一个选项；在选项上直接敲可打印字符自动切回输入框并输入该字符。Active row 用 `accent_soft` 底色 + `accent` 描边 + `accent` 实心序号块（`on_accent` 数字自适应深浅对比）+ 右侧 `→` 箭头明示 Enter 落点；焦点环与 caret 只在输入框聚焦时出现（严格单焦点视觉）。输入框支持鼠标点击定位光标与拖选（复用 `input_text_layout()` 引擎 `position_at` 计算字节偏移）；底栏提示随焦点状态实时显示真实可用按键；World 节点 `FOCUSED` flag 与屏幕焦点同步，`jing.question.submit` / `.skip` 绘制端绑定 `action_node`。
- 四个列表弹层横向一致性精修（第 31 批）：① 冷归档与操作账本外框由写死 600px 高改为与任务中心同公式的高度自适应（`min(min(600, win_h-40), 108 + card_h + 52)`，行数提示由 `set_list_dialog_row_hints` 在快照刷新与绘制时同步，行与按钮矩形零偏移），消灭少量记录时下方大片空白底板；② 操作账本仅在有「重放」按钮的行预留 `112px` 右侧宽度，无按钮行预留 `20px` 让长命令充分伸展；③ 任务中心行右侧新增与右栏终端卡一致的状态 Badge（运行中/停止中用青瓷 accent，失败/非零 exit 用 danger 红，完成/排队用 neutral），副行元数据统一灰阶（错误信息红字），备份任务副行去掉重复的英文 `status` 前缀，文字 `reserve_right` 按 Badge 与停止/取消按钮位置动态精确计算不重叠；任务中心空态改为与其余弹层一致的居中文案；④ 记忆与待办弹层行内按钮高度统一为 `28px`（同步 `memory_*_rect` 纯函数，绘制/World 自动同源），「完成」按钮去掉在白卡上近乎隐形的 `tonal` 改为统一的 `secondary` 细框按钮，待办 `✓` 勾独立画成青瓷 `accent`（正文 `text_dim` 弱化）且保持 `✓  ` 间距不变，「完成/恢复」按钮绑定 World `jing.todo.toggle.N` `action_node`。所有 `jing.jobs.row.*` 的 World `value` 与计数文本保持原契约不变。
- 设置页全 5 tab 横向体检与选中态统一（第 32 批，参照 Daintree settings-pages 语法与 Cherry Studio settings-ui 规范）：① 修复设置页互斥选择器选中态「主次倒挂」——原选中项用 `ButtonKind::tonal`（公共实现仅画 alpha=0.13 薄雾叠层且无描边），在白色分组卡上反而比未选中的 `secondary`（有底有框）更像未选中；现设置页 `btn` 对 `tonal` 选中项统一画 `accent_soft` 实色浅底 + 1px `accent` 细描边 + `accent` 字色（空 label ghost `draw_tracked_button` 承接点击桥与焦点环，文字最后绘于最上层），覆盖「自动/仅账号/仅 API Key」「跟随系统/浅色/深色」「完成后折叠/保持展开」三组，选中一目了然；② 「联网问答模式」从全站唯一的「已开启/已关闭」文字按钮改为与全站布尔设置一致的标准 switch 开关（画在原 `web_chat_button_rect()` 点击热区内部并保留空 label ghost 注册 Tab 焦点桥，World `jing.settings.web_chat` ID/name/invoke 完全不变）；③ 备份页「手动快照」默认说明由 15 字被挤省略的「手动创建一次只读 btrfs 快照」精简为完整可读的「只读快照 · 源目录不变」（补充只读与不动源目录实质信息且不重复标签）；④ 主机页列表下方提示去掉与上方重复的前缀，改为增量行为与指引说明（「当前仅在本机执行命令；开启上方远程连接开关后可添加并切换远程主机。」）。
- 中栏顶栏状态与消息头时间扫读降噪（第 33 批）：① 消息卡头部时间改用专用 `entry_message_time_label`——当天消息只显示 `HH:MM`（去掉重复的 `MM-DD` 与秒数噪音），跨天消息显示 `MM-DD HH:MM`；仅作用于用户卡、助手/通用卡、错误卡、过程折叠卡的头部时间行，实时流 `HH:MM:SS` 截取、冷归档副行、导出文本与备份时间仍走原 `entry_time_label`（`%m-%d %H:%M:%S`）完全不变。② 中栏顶栏右侧复合初始状态「模型 xxx · …」去重：模型名已在底部工具行模型按钮展示，顶栏只显示后半段真实状态描述（如「未配置账号/API key」）；含「未配置」的凭据提示用正文深色 `text` 并在文字左侧画青瓷 `info` 小图标与普通「待命」`text_dim` 灰字区分。`status` 字符串本身与 World `jing.status` 的 `value` 完全不变，忙碌态 Spinner 按实际显示文字实测宽度紧贴左侧。
- Markdown 列表层级与视觉锚点精修（第 34 批，仅景层 `polish` 原地调整 `cached.blocks` 字段，不增删 vector 元素以保证 `cached.desc` 指针有效、零排版核心与 ABI 改动）：无序圆点 `•` 与有序序号（`1. ` 等）由灰字改为青瓷 `accent` 色锚点（与 `☑` 青瓷勾统一），任务 `☑` 保持青瓷勾+正文 `text_dim` 弱化、`☐` 方框弱灰；列表符号与正文间距增加呼吸（`• `→`•  `、`☐ `→`☐  `、`☑ `→`☑  ` 静态字面量赋值）；列表垂直节奏改为组首项 `spacing_before=6px`、一级组内 `4.5px`、嵌套子项 `3px`，嵌套列表 `indent` 在原层级上再加深 `6px` 让父子层级分明。正文超链接保留下划线与 `accent` 色（符合 W3C WCAG 1.4.1 F73/G183 不以单一颜色区分链接的无障碍规范）。
- 多段落引用连续贯穿竖线与呼吸节奏（第 35 批）：原 `document.cpp` 对每个 `QUOTE` block 各画一根自身高度的竖条，导致同一引用块含多个自然段时左侧竖条被段间距断成一节节短棒。现绘制循环识别**连续且 `indent` 相同的 QUOTE 块链**：由链首块画一根总高贯穿圆角竖线（高度 = 首块 `box_height` + 后续各块 `spacing_before + bh` 精确累加，止于链末块 `box_bottom` 不含末尾 `spacing_after`），链内其余块只画行内代码背景与文字不重复画竖条——测量代码与文字 `box_top` 坐标完全不动。景层 `polish` 同步微调引用链间距（链首 `spacing_before=8px`、链内 `before/after=4px`、链末 `spacing_after=10px`），使整组引用成一个视觉单元且与后续正文界限清晰。
- 深色开关 off 轨道槽色可见性与浅色选中底 AA 对比度精修（第 36 批）：深色主题下内卡底色为 `FILL`（`#232D36`），而 `ui::draw_toggle` 的 off 轨道填充色也是 `FILL`，两者零色差导致深槽隐形只剩一颗亮圆钮。公共 `toggle.cpp` 为非 disabled 的 off 轨道增加可选自定义色 `toggle_track_off`（通过已有 `libliui_ui_theme_custom_color` 读取，未配置时回退原 `FILL`，其它主题零影响），景双主题分别配置：深色 `#161D24`（内凹深槽配 1px `border` 细边与 `#BCC8D2` 圆钮，圆钮/槽对比度 9.98:1）、浅色 `#E4EBEF`（柔和浅灰槽配白圆钮）。同时将浅色 `accent_soft` 从 `#E0F2EF` 微调到 `#E3F4F2`，使 `accent`（`#0D7A72`）在 `accent_soft` 上的 WCAG 小字对比度从 4.48:1 提升到 4.57:1（深色 5.86:1 原本已达标）。
- 文本选区快捷复制与扩选（第 37 批）：修复「鼠标拖选消息后按 Ctrl+C 无效」缺陷——原拖选入口 `handle_text_selection_press` 会调用 `set_input_focus(false)` 让输入框失焦，而 Ctrl+C 只写在 `if (input_focused_)` 输入框分支内，导致选中消息后 Ctrl+C 无人响应。现于 `handle_key` 输入框分支之前（重命名/确认/提问/审批/搜索模态均已拦截返回之后，且排除设置面板 `account_panel_open_`）支持：`Ctrl+C` 复制当前文本选区（复用 `selected_text_for_target` 与右键「复制」一致的 `status = "已复制选区"`，不弹 Toast 防刷屏）；`Esc` 在输入框未聚焦且有选区时清除选区高亮；`Shift + 左键点击` 在已有同通道选区上保留原 `anchor` 只移动 `cursor` 到点击位置实现跨屏扩选（不进入拖拽态防松手误拖）。无选区或输入框内 Ctrl+C/Esc 原行为完全不变。
- 双击选中单词（第 38 批）：在消息/文档文本区左键双击（`click_count >= 2` 或 `double_click`）自动选中所在单词（ASCII 字母数字与下划线 `_`、连续 UTF-8 中文/非 ASCII 字符为词字符，遇空白与标点分隔；点在词尾空格边界时归入左侧相邻词，点在空白深处不强行误选）。词边界通过 `EntryViewCache::word_range_at_point` 直接读取与渲染同一份 `document_for_slot(slot, entry).desc.blocks[point.block]` 拼接 runs 文本计算（与 `extract_document_selection` 拼接规则一致），因此 `point.block` 与 `byte` 坐标与选区高亮和复制 100% 对齐。选中后不进入拖拽态，可直接配合 `Ctrl+C` 一键复制（「双击单词 → Ctrl+C」闭环）；折叠工具卡点击、链接点击在选区入口之前已先行处理，原交互不受影响。零公共头文件/ABI 改动。
- 主动停止后台任务的状态语义与防重复点击（第 39 批）：修复「用户点停止，界面却误报红色错误」的语义误导——此前停止后台 shell 任务后任务以非零退出码（如 `exit -1`）结束，终端卡与任务中心 Badge 只按 `exit_code != 0` 一律标成 `danger` 红，且顶栏 `status` 停在半截话「正在停止 shell-1」不恢复。现区分用户主动停止与执行失败：通过 `jobs_snapshot_` 的 `ShellJobInfo.stop_requested`（跨帧保留）与结果头 `cancelled: true`（`parse_shell_display().cancelled`）同步 `TerminalGroup.stop_requested` / `.cancelled` 私有标记，主动停止结束的任务在终端卡与任务中心显示**中性「已停止」Badge**（真正失败才红 `exit N`），终端卡空输出占位显示「（任务已手动停止）」，任务中心副行显示「已结束（手动停止）」；停止请求发出后未结束前按钮立即变「停止中」禁用态防重复点击（`stop_requested` 分支在鼠标点击与 World invoke 两侧都做幂等忽略）；点击停止后台任务的 `status` 统一改为完整陈述「已请求停止后台任务」。World `jing.jobs.row.*` 的 `value`（保留「已结束」字样）与节点 ID 不变。
- 三击选中整段补齐鼠标选区闭环（第 40 批）：在第 37、38 批基础上增加左键三击（`click_count >= 3`）选中当前文本块整段（`paragraph_range_at_point` 返回 `[0, block_text_len]`，与 `document_selection_for_entry` 整块字节范围一致），同一自然段因折行占多个视觉行时也会完整选中整段而不影响下一段。三击分支放在双击之前判断（双击条件改为 `click_count == 2` 或 `<3 && double_click`），避免原 `>=2` 把三击吞成选词。`EntryViewCache` 内把取块拼接文本抽成共用的 `block_joined_text_for_point` 供双击与三击复用。至此形成完整选区闭环：双击选词、三击选段、Shift+点击跨屏扩选、Ctrl+C 复制、Esc 取消。
- Goal 目标条与工具参数中文可读性精修（第 41 批，参照 CherryHQ #25785 目标可视化与 hermes-agent #72244 持久目标指示规范）：① 根治工具参数展开时中文显示成 `\uXXXX` 天书的问题——`display_pretty_json` 原 `parsed.dump(2)` 默认 `ensure_ascii=true`，改为 `parsed.dump(2, ' ', false)` 保留 2 空格缩进美化但中文按 UTF-8 原文输出，所有含中文参数的工具卡（create_goal、update_goal、写文件、提问等）参数区与结果区一致可读；② Goal strip 副行目标文本仅在实际被省略号截断时，悬停约 0.45s 弹出已有深色 8px 圆角 Tooltip 显示完整目标全文（不截断目标完整可见时不弹冗余 Tip）；③ `blocked` 且有 `blocked_reason` 时在轮次 `第 N/M 轮` 后追加展示具体阻塞原因（`danger` 色 caption 并按右侧按钮左界精确截断避让，区分外部凭据阻塞与轮次预算耗尽）；④ Goal 的「暂停/继续」「清除」按钮绘制端 `draw_tracked_button` 补绑既有 World ID `jing.goal.toggle` / `jing.goal.clear` `action_node`。
- 工具参数 JSON 原始键序保留与展开提示分隔（第 42 批）：`display_pretty_json` 原先 `nlohmann::json::parse`（内部默认 `std::map` 按 key 字母序重排），导致展开工具时 `path` 被排到 `bytes` 和超长 `content` 后面、展开先看到无关字段。改用 `nlohmann::ordered_json::parse`（仓库 `src/core/detail/agency/world.hpp` 已有使用的现成类型）保留工具调用原始字段顺序，让 `path` 等主参数排在展开首行一目了然；中文 UTF-8 原文输出保持第 41 批 `ensure_ascii=false` 效果。同时把非 shell 工具展开态与结果续行态头行的提示「（点击收起）」统一改为「  ·  点击收起」中点分隔，与全站链接/提示中点分隔语言一致、不再与标题文字括号粘连。
- 文本右键菜单快捷键提示标注（第 43 批）：公共 `ui::MenuItem` 仅含 label/icon/flags 无 shortcut 字段，为不改公共 ABI 在景层 `draw_text_context_menu` 的 `draw_menu` 之后叠加绘制右对齐弱灰 `caption` 快捷键文字（颜色 `ThemeColor::faint`，基线按 caption `line_height/ascent` 与菜单 label 同款居中公式对齐，矩形右端 `band.right - 10` 右对齐），**不修改菜单 label 文本、188px 菜单宽度与 item_rect 矩形**（World 节点 name 与命中/焦点 bounds 零变化）。标注的快捷键均逐项核对真实键位绑定：输入框菜单撤销 `Ctrl+Z`、重做 `Ctrl+Y`（同时支持 Ctrl+Shift+Z）、剪切 `Ctrl+X`、复制 `Ctrl+C`、粘贴 `Ctrl+V`、全选 `Ctrl+A`；选区/消息右键首项「复制」标 `Ctrl+C`（与第 37 批选区 Ctrl+C 快捷键一致）。
- 右键菜单键盘「复制」顺序 Bug 修复与空壳菜单治理（第 44 批）：① 根治键盘打开右键菜单按 `Enter` 执行首项「复制」选区无效的老 Bug——原键盘 Enter 分支先把 `text_context_menu_target_` 清成 `none` 再调用 `text_context_menu_action(action_idx)`，而第 0 项内部用 `selected_text_for_target(text_context_menu_target_)` 取通道选区，导致参数变 `none` 恒返回空串不执行复制（鼠标点击分支本来顺序就是先 action 后清状态所以鼠标一直正常；测试剪贴板残留还会把「没复制」伪装成「复制错了」）。现键盘 Enter 顺序改为与鼠标完全一致：先 `text_context_menu_action` 后清 `target`/`focus`。② 消除消息/系统流空白处右键弹出的「全项禁用空壳菜单」——原空白处右键 `entry_id=0` 无分支项，只剩唯一一项无选区时禁用的「复制」，既点不了键盘也无可用项；现于右键打开源头检查非输入框菜单且 `selected_text_for_target` 为空、`branch_entry` 与 `entry_id` 均为 0 时直接把 `target_` 置回 `none`（不画菜单也避免隐形菜单状态拦截后续键盘）。现有槽位映射 `slots[focus_idx]` 跳过分隔线与禁用项经 `wl-paste` 实测验证正确。
- 下拉菜单键盘首次落点与跨菜单焦点重置（第 45 批）：① 权限菜单安全防误触——原 `handle_overlay_menu_key` 在菜单刚打开（无键盘焦点项）时第一次按 `↓` 就从当前 `checked` 项 `+1` 跳到下一项：权限当前为「工作区内修改」（第 2 项）时按一下 `↓` 焦点直接落在「完全权限」上，再按 Enter 即误放权。现改为：无键盘焦点项但存在 `checked` 项时首次 `↑`/`↓`/`Tab` 先落在当前 `checked` 项本身（看清当前位置，再按一次才移动）；无 `checked` 项（如会话右键菜单）时 `↓` 落首项、`↑` 落末项，`Home`/`End` 直达首末项。② 跨菜单脏焦点继承修复——原打开模型/权限/会话菜单的 6 处入口（鼠标 toggle 2 处、World `jing.model`/`jing.permission` toggle 2 处、会话右键菜单打开 2 处）都不重置 `overlay_menu_focus` 与 `menu_key_nav`，导致上一个菜单键盘导航留下的焦点下标被下一个菜单继承串台。新增公共辅助 `reset_overlay_menu_keyboard_state()` 在六处打开入口统一重置，彻底杜绝跨菜单残留焦点。模型/权限/会话菜单的键盘 `Enter` 均先拷贝 `node_id`/目标 `id` 再执行 `world_action`，经审计无文本右键菜单那类顺序问题。
- 弹层内 Tab 焦点游标循环推进与待办键盘可达（第 46 批）：① 根治弹层内 Tab 卡死在首项——`handle_tab_focus_or_escape` 的弹层分支原先每次先 `focused_control_id.clear()` 再取 `scoped.front()`（Shift+Tab 取 `back()`），任务中心、账本、冷归档、记忆与待办、设置五个弹层内无论按多少次 Tab 都停在第 1 个按钮。现保留 `prev_focus` 后清空旧焦点，候选按视觉行列 `(floor(rect.y/24), rect.x)` 稳定排序去重并从 prev_focus 下标做 `(idx ± 1 + n) % n` 循环推进（无有效焦点首次进入时正向落首项、Shift+Tab 落末项），同步维护 `button_states_` 焦点环。② 记忆弹层待办切换按钮 World ID 是 `jing.todo.toggle.N`，原不在 `jing.memory.` 前缀下导致 Tab 候选过滤与 Enter/Space 触发双双跳过；现引入按当前实际打开弹层精确匹配的作用域函数 `in_active_panel_scope`（memory 弹层同时放行 `jing.memory.*` 与 `jing.todo.*`，Tab 候选与 Enter/Space 归属共用同一判定，并消除 A 弹层打开时可误触 B 弹层前缀节点的跨弹层白名单漏洞）。验证：虚拟 KWin 焦点环像素包围盒追踪确认正向 Tab 按「关闭 → 左1删除 → 右1待办完成 → 左2删除 → 右2待办完成 → 回到关闭」精确闭环，连续 Shift+Tab 反向逐格推进；Tab×3 聚焦待办「完成」按 Space 后 SQLite `session_todos.status` 变为 `completed`。
- 设置面板按钮与文本输入框 Tab 键盘可达补全（第 47 批）：① 设置面板 `app_panels.cpp` 中 19 处按钮在 World 投影 `app_world_projection.cpp` 里早已发布 `jing.settings.*` 按钮节点、且 `settings_action` 已支持对应 invoke（与鼠标点击核心动作同源），但绘制侧 `btn(...)` 漏传第 5 参 `action_node`（默认 `nullptr` 使 bridge 的 `action_node` 为空且 `key` 退化为几何串 `r:x_y_w`），导致这些按钮进不了 Tab 候选、确认框关闭后的 `restore_focus`（如 `jing.settings.hosts.delete.N`）也匹配不上焦点环。本次逐一核对 ID 与矩形一一对应后为 19 处 `btn` 补传既有 World 节点 ID（不新增/不改任何 World 节点 ID）：账号登录/退出 `account.action`、认证方式三按钮 `auth_mode.*`、选择工作区 `workspace.pick`、外观三按钮 `theme.*`、思考折叠两按钮 `reasoning.*`、添加/删除主机 `hosts.add`/`hosts.delete.N`（后缀核准为 `index-1` hosts 下标）、备份选择与运行 `backup.pick/run` 和 `state.pick/run`、快照初始化/创建/删除 `snapshots.initialize/create/delete.N`、恢复页 `recovery.go_backup/restore_selected/restore_all/back/export`。② 设置弹层两个文本输入框（账号页 Kimi API key、主机页主机地址）正式纳入弹层 Tab 序列（与按钮统一按视觉行列排序去重、循环游标推进）：聚焦输入框时设 `kimi_input_focused_`/`host_input_focused_` 并同步 IME（`sync_text_input_state`）、保持 `focused_control_id` 为空不画任何按钮焦点环；从输入框 Tab 移出到按钮时退出输入框焦点并只画按钮焦点环。③ 修复弹层输入框聚焦期间 Enter/Space 被残留 `focused_control_id` 劫持触发按钮的问题（`handle_tab_focus_or_escape` 的 Enter/Space 分支增加 `!kimi_input_focused_ && !host_input_focused_` 条件，回车顺流执行 `save_kimi_api_key()`/`start_add_remote_host()`、空格归输入框）。零公共 ABI 与 World 节点 ID 变更。验证：虚拟 KWin 实测工作区页 Tab 依次经过「关闭 → 选择工作区目录 → 跟随系统 → 浅色 → 深色 → 完成后折叠 → 保持展开 → 关闭」8 目标完整闭环；账号页 Kimi 输入框第 3 次 Tab 聚焦，输入含空格文本后回车 SQLite `kimi_api_key` 精确写入 `sk-p47-abc tail` 并恢复掩码显示，再 Tab 移出后「自动」按钮亮焦点环且空格文本不再进入输入框（像素变化 0）。
- 审批卡片非阻断键盘输入恢复与焦点同源修复（第 48 批）：审批卡片设计为「吸底非阻断卡片」（无全屏遮罩，鼠标点击卡片外部放行、可滚动聊天流），但键盘实现与之矛盾且存在安全级误放权隐患：① 原 `handle_key` 的 `if (approval_command_)` 分支在输入框分支之前无条件拦截并 `return` 一切按键——输入框聚焦时用户在底部打字会被全部吞掉，敲字母 `a` 直接触发 `resolve_approval(true, true)` 批准本回合全部命令，按 `Enter` 直接批准执行待审批 shell 命令，连 Tab、方向键翻历史、Ctrl+V 粘贴也全被吞掉；② 该分支还覆盖了标准焦点分发，导致按 Tab 把焦点环移到「拒绝」按钮上时按 Enter 仍强执「允许」（高亮与实际执行不一致）；③ `handle_tab_focus_or_escape` 主界面分支把 `approval_command_.has_value()` 列入 `other_text_input` 黑名单直接 `return false`，使审批期间 Tab 完全成为死键。修复：重写审批键盘分支为精细分流——输入框聚焦时打字、字母 a、Enter 发送补充消息、Ctrl+V 粘贴全部顺流回输入框，Esc 仅退出输入框焦点不误拒审批；输入框未聚焦且无上层弹层/菜单且无按钮焦点时才响应副标题承诺的裸键快捷键（`Enter` 允许一次、`A/a`（无修饰键）本回合允许、`Esc` 拒绝）；存在按钮焦点（`focused_control_id` 非空）时 Enter 放行给 `handle_tab_focus_or_escape` 按焦点节点 invoke 执行高亮按钮、Esc 先清按钮焦点再按一次才拒批；从 `other_text_input` 移除 `approval_command_.has_value()` 恢复审批期间 Tab 在可见按钮间循环。审批卡片副标题快捷键提示改为随输入焦点状态动态同源切换：输入态显示「景请求执行以下系统操作   输入中 Enter 发消息 · Tab 选按钮」，退出输入态自动恢复原文案「Enter 允许 · A 本回合允许 · Esc 拒绝」。验证：虚拟 KWin 假模型真实触发 shell 审批（`touch` 文件落盘断言）四组测试全过（打字含 a 正常入输入框不批准、输入态回车发送补充不批命令、Tab 第 6 步聚焦「拒绝」回车真拒绝且文件未生成、非输入态副标题 Enter 真执行允许并生成文件）。
- 设置开关行键盘 Tab 焦点桥与居中焦点环统一（第 49 批，参照 WAI-ARIA Switch Pattern）：设置页 7 个布尔开关中只有第 32 批改过的「联网问答模式」绑了空 label ghost 焦点桥（且桥矩形沿用旧文字按钮 104×30 宽块，开关缩在最右端导致焦点框偏左）；其余 6 个开关（主机页「当前执行主机」行右侧的允许远程连接、备份页的「自动备份」「历史轮换」「自动保留」「自动快照」「授权缓存」）只画了 `draw_settings_switch_row` 开关轨道，没有进按钮 bridge，Tab 走不到、也画不出焦点环（而它们的 World 节点 ID 与 `settings_action` invoke 早已存在且与鼠标点击同函数）。现把 `app_panels.cpp` 的 `switch_row` lambda 扩展可选第 4 参 `action_node`：非空时注册统一的紧凑居中焦点桥矩形（以 40×22 开关轨道四周各扩 8px 得 56×32，随开关中心对齐，y 与行基线对齐不影响同行排序桶），并同步传递 `disabled` 状态使禁用开关不进 Tab 候选。绘制顺序改为「先画 ghost 焦点桥、后画开关轨道」——避免公共 `draw_button` 的 ghost hover 实色 HOVER 底色后画把开关轨道盖灰一层。鼠标点击仍保留整行热区（点行文字也可切换开关），World 节点 ID 与 bounds 完全不变。验证：虚拟 KWin 实测备份页「自动备份」第 3 次 Tab 即聚焦（焦点框实测宽 61 高 37 居中套在开关上），按 Space SQLite `git_backup_enabled` 从关切到 '1' 再切回 '0' 可逆生效；「联网问答模式」焦点框宽度由原先偏左宽块收窄为 55px 居中套开关；主机页「当前执行主机/远程连接」开关第 2 次 Tab 即可聚焦。
- Toast 通知位置改为中栏底部居中并避让审批卡（第 50 批，参照 Material Snackbar 不遮主操作按钮规范与桌面聊天应用惯例）：原 `draw_toast_overlay` 把 Toast 固定在窗口右下角（`window_width - tw - 24, window_height - 20` 向上叠）——右栏展开时缩在右栏最底角远离中栏用户的复制/导出操作点，右栏折叠或窗口较窄时则**直接盖住底部 Composer 的「发送」主按钮**（实拍铁证：Toast 白框把发送按钮下半截盖掉）。现改为停靠在 `conversation_rect()`（中栏对话流可视区域）底部居中（底部锚点 `conv.bottom - 10`，位于输入框面板上方约 24px 处）：`tx = conv.x + (conv.width - tw)*0.5f` 水平居中且矩形严格限制在对话流宽度内（`max_toast_w` 取 360、窗宽 40%、conv.width-16 三者最小值防窄窗溢出）；吸底审批卡打开时底部锚点自动抬到 `approval_panel_rect().y - 10`（绝不遮审批卡按钮栏）；多条向上叠放（间隔 8px 不变）的封顶线改为动态 `max(conv.y + 8, Goal 条底 + 8)` 不越顶栏/Goal 条。`push_toast` 原有的最多 3 条队列与 3.6s 过期逻辑、图标/错误样式、文本省略截断及鼠标穿透（不拦截点击）均保持不变。Tooltip 触发（450ms 悬停、弹层/菜单打开时不弹）与位置避让（下方优先、底边越界翻上方、左右 8px 边距）经核查已规范，未做多余改动。验证：虚拟 KWin 实拍对比确认右栏展开与折叠两场景下 Toast 均端正居中于中栏输入框上方、发送按钮完整露出（实测 Toast 中心 x=539 与中栏中心 540 像素级对齐）；审批卡弹出期间触发复制 Toast 后，审批卡底部按钮栏区域像素与无 Toast 时差异为 0（完全不遮挡）。
- 右栏终端卡片输出折行排版与命令锚点精修（第 51 批）：终端卡固定 68px 输出框原先有三个可读性/排版瑕疵——① 长单行超宽用 fit_mono 中段省略（如 `ok: depl…nd all artifacts verified` 把主语拦腰截断），而框内明明还有高度可折行显示；② 超 3 行时「省略前 N 行」文字画在第一行 mono 文本同一基线的右侧并扣减首行宽度，既挤压首行导致更多截断（`Compil…g module_alpha.cpp  省略前 1 行`）又挤成一串；③ 块高公式写死 `mono_ascent*2 + mono_lh*2`（约 56px）导致只有 1 行文本时垂直位置偏上。现改为：① 按像素宽度把逻辑行拆成多个视觉行（`wrap_mono_line`，UTF-8 多字节字符步进边界安全，按 mono 实测像素宽超宽换行——与真终端按列折行一致），保留末尾视觉行让最新输出与错误关键状态完整呈现；② 「… 上方省略 N 行」在输出框顶部独占一行弱灰提示（18px 高），下方完整放 2 行满宽 mono 正文（无省略时放 3 行），提示绝不侵占任何正文行宽度；③ 块高按实际绘制行数计算（`mono_ascent + (body_rows-1)*mono_lh`）做精确垂直居中。同时在终端卡头部命令左侧加青瓷 `accent` 色 `❯` 提示符锚点（命令文字右移至 card.x+26 并同步从 `title_max_w` 扣除 14px 避让右侧 Badge），并删除已不再使用的旧 `fit_mono` lambda 保持零新增警告。卡片高度（116px）、输出框矩形（36/68）、滚动、点击、World 节点与 bounds 全部保持不变。验证：虚拟 KWin 用本地假模型真实执行 shell 命令产生原生终端组，实拍浅色/深色 Before/After 确认长单行 3 行完整折行展示、末尾状态全露出、省略提示独立成行不挤正文；「实时流」页签原有完整 stdout 展示经核查未改动。
- 底部 Composer「完全权限」放权态琥珀警示高亮（第 52 批，参照 VS Code 状态栏警示色与终端 Agent 放权提示惯例）：工具行权限按钮原先在 `full_access`（完全权限，免审批执行任意命令与文件修改的持续放权状态）时只用普通 `ButtonKind::tonal` 浅青瓷色——与用户「只是点开权限菜单看一眼」的选中高亮颜色完全相同，常驻放权状态毫无警示辨识度。现新增景主题自定义琥珀警示四色 `warn_soft` / `warn_hover` / `warn_fg` / `warn_edge`（浅色奶油琥珀软底 `#FBF1DE` + 深琥珀文字 `#8F5408`，深色暖琥珀暗底 `#3B2E1B` + 亮琥珀文字 `#F2B861`，双主题文字对比度均 > 5.5:1 超 WCAG AA）；景层 `draw_tracked_menu_button` 增加内部默认参数 `bool warn_tone = false`（非公共头文件/ABI 变更），`warn_tone && !disabled` 分支自绘琥珀软底 + 1px 琥珀细边 + 暖琥珀文字/锁图标/chevron，并保留 hover 底色切换与键盘 focus_ring 焦点外框（`warn_tone=false` 走原代码逐字不变路径，模型按钮与其他菜单按钮零影响）。权限按钮在 `perm_mode == full_access` 时传 `warn_tone=true`（菜单打开也保持琥珀警示一致），普通 `workspace_write` / `read_only` 保持原 ghost/tonal 不变。World `jing.permission` 的 `id` / `name` / `value` 完全不变，`description` 在 `full_access` 时补充为「当前权限模式：完全权限（自动执行命令与文件修改，无需逐次审批）」（对 AT-SPI 与 Agent 自描述明确风险提示）。另外核查了底部工具行窄窗分配（`composer_toolbar_rects_for_metrics` 已有 deficit 多段裁剪保护）与 Markdown 代码块卡片（公共 `document.cpp` 已把上下紧贴 CODE block 合并画一张圆角外卡，头栏横线为设计分隔线），均无问题未改动。验证：虚拟 KWin 实拍三态对比（常态 ghost / 浅色琥珀警示 / 深色琥珀警示）以及 Tab 聚焦到警示权限按钮时外圈青瓷焦点环清晰完整。
- 空会话欢迎页三张能力卡升级为可用快捷起手卡（第 53 批，参照 NN/g Affordance/Signifier 一致性与 Claude/ChatGPT 模板卡惯例）：空会话欢迎页「编写与修改 / 执行与调试 / 检索与阅读」三张带图标与标题的并排圆角卡片原先注释写「扁平浅灰信息块（非按钮描边，不误导点击）」，鼠标点上去完全无反应、无 World 节点、键盘不可达——但三张并排图标圆角卡在聊天应用里最典型的视觉语义就是「可点击的快捷起手模板」，纯静态反而造成「看着能点却点不动」的认知落差。现按布局同源原则将其升级为真正的快捷起手卡：① 抽取非静态纯函数 `welcome_starter_card_rects(viewport, &roomy)`（公式与原绘制逐像素一致），`draw_empty_state` 绘制循环改为直接消费该纯函数结果；② draw 中紧接中栏 `draw_entries_view` 后调用 `draw_welcome_starter_overlay`，以 `conversation_view_cache_.entry_count()==0`（与 draw_empty_state 的 `no_entries` 同帧同判据）和 `center_tab_ != trajectory` 记录 `welcome_starter_visible_frame_` 与 `welcome_starter_rects_frame_` 帧矩形，叠加绘制鼠标 hover 极浅青瓷底叠层（alpha 0.09）+ 1px accent 描边和键盘 accent 焦点外框，并把三张卡 push 进 `button_bridge_frame_` 使主界面 Tab/Shift+Tab 可循环聚焦；③ 鼠标左键点击命中（在所有弹层/右键菜单拦截分支之后、文本拖拽之前判断 `welcome_starter_rects_frame_`）、World 节点 `jing.welcome.starter.0/1/2`（role=button，bounds 取同一帧矩形数组，仅欢迎页实际显示时发布，不影响任何既有节点 ID 与契约）及外部 `act` invoke 统一调用 `App::apply_welcome_starter(index)`——把引导语（编写与修改→「帮我编写或修改代码：」、执行与调试→「帮我运行命令并排查问题：」、检索与阅读→「帮我查找并梳理项目中的代码：」）填入 Composer 输入框（输入框已有草稿时以空格分隔追加不丢草稿）、光标定位到末尾并聚焦输入框，**不自动发送**由用户确认续写后发送。验证：虚拟 KWin 实测 World bounds [270, 347.92, 172, 86] 与截图卡片像素 rect (270, 348, 172, 86) 重合（误差 <0.5px）；鼠标点击填词聚焦不发送、第二次点击空格追加不丢草稿、外部 invoke 同源、Tab 第 8 步聚焦卡片并画出青瓷焦点环按 Enter 精确填入对应引导语。
- 左栏会话列表与搜索结果行键盘 Tab 焦点桥（第 54 批，参照 WAI-ARIA 焦点与选中态区分原则）：左栏普通会话行（含分支行）和搜索激活时的结果行都由纯绘制函数 `draw_sidebar_row` 绘制（不走 `draw_tracked_button`），因此虽然 World 早已发布 `jing.session.<id>` / `jing.search_result.<sid>.<seq>` 按钮节点且 `world_action` 的 `invoke` 分支早已实现 `open_conversation` / `open_search_hit`（鼠标点击也能正常打开），但主界面 Tab 候选完全不含这些行——键盘用户按 Tab 只能在「新对话 / 导出 / 分支 / 底部导航」间循环，完全无法聚焦和打开任何历史会话或搜索结果。现新增 `App::register_sidebar_row_focus(canvas, vis_rect, action_node)` 在两处 `draw_sidebar_row` 调用后同步调用：把与视觉卡片圆角框完全重合的矩形 `sidebar_session_row_visual_rect(session_view, row_screen_y)`（44px 高）注册进 `button_bridge_frame_`（key 与 action_node 同为 World 节点 ID，action_node 非空故自然进入主界面 Tab 候选、按 `(floor(y/24), x)` 视觉顺序穿插在左栏对应位置），当 `focused_control_id` 匹配该 ID 时用 `ThemeColor::focus_ring` 画外扩 1.5px 的 1.5px 宽焦点外框（与「当前会话」已有的 `accent_soft` 选中底色严格分离——「当前选中会话」与「键盘当前焦点在哪行」两个概念视觉上清楚区分，支持 Tab 浏览非当前会话而不切换它，按 Enter/Space 才经 `world_action` invoke 真正切换会话或定位搜索结果）。鼠标点击仍走原 `sidebar_session_at` 分支、`row_in.hovered` 与 `row_in.selected` 视觉完全不变，不增删任何 World 节点 ID。验证：虚拟 KWin 预造 3 个会话实测 Tab 第 8 步聚焦到非当前会话行画出焦点环、按 Enter 后当前会话 id 从 S1 切换到目标会话；搜索关键词后 Tab 聚焦到搜索结果行、按 Enter 后从 S1 跨会话跳转定位到结果所属会话 B。
- 列表弹层滚轮翻页与数据截断透明性 + 按钮焦点描边同源（第 55 批，参照 VS Code 虚拟列表与 Uno Platform 窗口化无障碍规范）：冷归档（全量装入但只画前 6 条）、操作账本（只拉前 20 条且只画前 6 条）、记忆与待办（笔记拉 50 条只画前 5 条、待办全量只画前 4 条）此前超出上限的数据被静默隐藏，footer 固定文案完全没有截断提示（仅任务中心标注了「仅显示前 6 项」）。现三类弹层统一支持鼠标滚轮翻页浏览完整数据：① 采用「屏幕槽位 `slot` 算矩形/分隔线（`*_row_box(slot)` 等）、数据索引 `index = scroll + slot` 取数据与拼节点 ID 后缀」的严格同源映射——绘制循环、鼠标命中循环、World 发布循环遍历完全相同的可见区间 `[scroll, scroll + visible)`，World 节点（如 `jing.archive.open.<index>`、`jing.memory.delete.<index>`、`jing.todo.toggle.<index>`、`jing.operations.replay.<index>`）的后缀即数据索引、不随滚动漂移，`bounds` 精确等于屏幕槽位矩形，弹层 Tab 候选（来自 `draw_tracked_button` 注册的 `button_bridge_frame_`）只含当前可见按钮，外部 invoke 解析无需二次偏移；② 记忆与待办按两栏卡片中线区分鼠标所在列独立滚动左栏笔记或右栏待办；③ 滚动偏移在快照定时刷新（500ms `tick_due`）与删除刷新时只 clamp 防越界不清零（删除最后一页条目致页码越界时自动回退填满视口不留空），在 6 个打开动作入口（鼠标 3 处 toggle-open 分支与 World invoke 3 处）显式归零；④ footer 超限时实时显示窗口区间（归档「共 N 个归档 · 显示第 A–B 个 · 滚轮翻页 · Esc 关闭」，账本「显示第 A–B / 共 N 条 · 滚轮翻页 · Esc 关闭」，记忆「笔记 A–B/N · 待办 C–D/M · 对应栏滚轮翻页」按需拼接，未超限保持原文案），账本拉取上限从 20 放宽到 50（副标题同步「最近 50 条工具调用」）；⑤ 防虚拟列表「幽灵焦点」（参照 VS Code PR #330945）：滚轮使偏移变化时清除本弹层已滚出视口的按钮 `focused_control_id` 与 `button_states_` 焦点标志，避免先 Tab 聚焦再滚走按 Enter 误触不可见按钮；⑥ 顺带修复全局按钮焦点描边残留：底层 `reduce_pointer` 左键 `PRESS` 会把 `button_states_` 的 `focused` 置 true 且只在按 Tab 时清零，原 `draw_tracked_button` / `draw_tracked_menu_button` 同时判断 `st.focused || view_state_.focused_control_id == key`，导致鼠标先后点过的多个按钮永久同时挂着焦点描边；现统一只看 `view_state_.focused_control_id == key`，绘制焦点环与 World `FOCUSED` 标志严格同源。验证：虚拟 KWin 预造 14 个归档、12 条笔记、9 条待办、25 条只读命令实测全部索引/槽位/DB 副作用/幽灵焦点/焦点环像素断言通过，8 项定点 Python 测试（contract、jobs、background_modal、recovery、agency(PNG)、render、smoke、atspi）全部 rc=0 零 SKIP。
- 任务中心弹层滚轮翻页与全量后台任务可达（第 56 批，参照 Windows Task Manager jumping list 与 Qt 代理索引经验）：任务中心 `jobs_panel_max_rows = 6`，此前虽在 footer 标注了「仅显示前 6 项」但不支持滚动——当有 7 个以上 shell 或备份/恢复任务时，第 7 项之后的运行中任务完全无法在弹层里查看，也无法点击「停止/取消」。现接入与第 55 批三个列表弹层完全同一套的同源窗口映射：① 屏幕槽位 `slot`（0..5）算屏幕矩形（`jobs_row_box(slot, rows)`、`jobs_row_stop_rect(slot, rows)`）与分隔线（`slot > 0`）及徽标避让位置（`badge_right` 同步改用 `slot` 的停止按钮矩形，保证「运行中/已结束」胶囊精确贴在右侧按钮或行右缘左 10px）；合并数据索引 `index = jobs_scroll_ + slot` 取 `jobs_snapshot_[index]` 或 `backup_jobs_snapshot_[index - shell_rows]` 并作为节点与按钮 `action_node` 后缀（`jing.jobs.row.<index>` / `jing.jobs.stop.<index>`）。绘制、鼠标命中、World 发布遍历同一可见窗口 `[jobs_scroll_, jobs_scroll_ + limit)`，`world_action` 中 `jing.jobs.stop.<index>` 解析分支一行未改（后缀仍是快照合并数据索引），未滚动时节点 ID、bounds、`stop.0` 语义与之前完全一致；② 鼠标在弹层内滚轮每次滚动 1 行并钳制在 `[0, rows - 6]`，滚动偏移变化时清除 `jing.jobs.` 前缀残留按钮焦点防止误停滚出视口的任务；③ `refresh_jobs_snapshot()` 每次刷新只 clamp 偏移不清零，重开弹层在鼠标与 World 两个 toggle-open 入口显式 `jobs_scroll_ = 0`；④ footer 超限时改为实时显示「显示第 A–B / 共 N 项 · 滚轮翻页 · 点击右侧按钮结束任务」（未超限保持原文案）；⑤ 刻意不在浏览期间按状态实时重排任务行（依据 Windows Task Manager jumping list 教训与 Firefox about:processes #2090241 报告：实时重排会让正在点击「停止」的行跳走导致误停其它进程，且景 `shell_job_snapshot()` 按 job-id 字典序返回是公共 `Agent` 契约不能改），保持任务行位置稳定、状态徽标原地刷新；⑥ 窗口化语义同样约束外部 Agent：`act` 对滚出可见窗口未渲染的 `jing.jobs.stop.*` 节点直接返回 `unknown node` 拒绝，外部 Agent 不会误触不可见任务。验证：虚拟 KWin + 假 OpenAI 真实拉起 10 个 `sleep 90` 后台进程，实测初始 `[0..5]` → 滚 4 格变 `[4..9]` 且槽位矩形不动、Tab 聚焦 `stop.0` 滚走后按 Return 未误停任何任务（运行数保持 10/10）、滚到 `[4..9]` 点击屏幕首行停止按钮精确停掉 `index=4` 进程（`jobs.value` 变 9/10、`row.4` 变「已结束」而相邻 `row.5` 仍「运行中」）、重开归零、屏幕外节点 invoke 被拒且 invoke 可见 `stop.5` 精确停 `index=5`；8 项定点测试（jobs、contract、render、parallel、smoke、agency(PNG)、background_modal、atspi）全部 rc=0 零 SKIP。
- 设置页小窗口内容区独立滚动与焦点自动滚入视口（第 57 批，参照 solo-ist/prose #154、phase-rs/phase #3407 设置弹层滚动布局经验与 WAI-ARIA 焦点可见性原则）：设置面板 `account_panel_rect()` 高度被 `min(600, window_height - 40)` 压缩，但内部各页卡片偏移全部写死（账号偏好卡底 472、主机列表提示底最高 516、备份左下卡底 528、恢复详情底部操作按钮底 484）——窗口高度低于 570（分屏半高常见尺寸）时卡片直接画出面板圆角外框，而原鼠标逻辑「点击 `account_panel_rect()` 外区域即关闭弹层」导致底部按钮「看得见却一点就关窗」、根本点不到，且右侧内容区没有裁剪 `push_clip`。现按「只滚当前页签内容，固定页头/左侧页签栏/右上角关闭按钮」标准模式实现：① 内容卡片唯一 y 源头 `settings_card_rect` 引入全局内容滚动偏移 `g_settings_content_scroll`（固定 chrome `account_close_rect` / `settings_tab_rect` 及页头标题副标题不经过它、纹丝不动），因绘制、鼠标命中与 World `bounds` 全部统一派生自该函数族，三方矩形自动同步偏移，无需逐处改按钮坐标；② `settings_content_viewport_rect()` 划定右侧内容视口（`panel.y+96` 到 `panel.y+panel.height-14`），用 `push_clip`/`pop_clip` 精准包住 `switch (settings_tab_)` 内容块（`pop_clip` 放在最后 `btn(close_r, ...)` 之前，右上角关闭按钮绝不被裁）；③ 新增纯计算 `settings_content_max_scroll()` 与 `clamp_settings_content_scroll()`，按当前页签真实内容底边计算最大滚动偏移——默认窗口 1180×760（`panel.height=600`）下所有页 `max_scroll=0`、偏移恒为 0，像素级零变化；仅窗口变小导致内容超出视口时 `max_scroll>0`，滚轮每次滚动 32px 并钳制在 `[0, max_scroll]`（小窗口恢复详情页中，鼠标悬停在文件列表卡上时仍优先翻列表内部 7 行，悬停在其它位置时滚整个内容区让底部「恢复/返回」按钮能滚出来；`max_scroll=0` 时恢复页原有 `recovery_scroll_` 滚轮逻辑完全原样）；④ 防止点击被裁剪隐藏的按钮热区：鼠标 `press` 若落在右侧内容列（`x >= panel.x + kSettingsNavWidth`）但不在内容视口内，进入空守卫分支不触发任何按钮也不关闭弹层；滚轮滚动改变偏移时同步清理 `jing.settings.` 残留按钮焦点；⑤ 切页签（统一入口 `set_settings_tab`）与打开设置（鼠标点击与 World invoke）时重置滚动偏移为 0；⑥ 键盘 Tab 自动 reveal（滚入视口）：弹层 Tab 选中下一个候选（含按钮 kind 0、Kimi 输入框 kind 1、主机输入框 kind 2）后，若其屏幕矩形探出内容视口上/下缘，立即调整 `g_settings_content_scroll` 把它滚回视口内（留 8px 内边距）并 clamp，确保键盘焦点环永远落在可见区域、滚动后下一项 Tab 候选依然相邻顺畅。验证：虚拟 KWin 设定 `860×480` 小输出真实压缩景窗口，Before 二进制实测备份页底部控件底边 548 超出面板底边 460 且滚轮完全不动；After 二进制 6 组硬断言连续 3 轮（gdb 1 轮 + 非 gdb 2 轮）全部通过，8 项定点回归（contract、recovery、jobs、agency(PNG)、smoke、render、atspi、background_modal）全部 rc=0 零 SKIP。
- 提问卡片选项区防重叠与滚轮窗口翻页（第 58 批，参照 WCAG 2.5.8 目标尺寸间距与 Ink SelectInput 窗口化滚动经验）：`ask_user_question` 提问卡片原 `question_row_height` 把步距下限硬托在 `28px`（选项框高只剩 20px），当选项较多（如 7 个）且窗口偏矮时选项区总占位超出可用选项高度 `avail_opts`，最后一个选项直接压到底栏「跳过」按钮上，而鼠标点击循环先匹配选项矩形——实测在 `720×360` 小窗口下点击「跳过」按钮内部重叠区会返回 `{"selected":"方案七：全量蓝本替换","skipped":false}`（用户想跳过却误提交了选项）；同时自由文本输入框按全量 `options.size()` 算偏移被挤出面板外 24px。现按「最小可读步距 + 窗口化滚轮翻页」重构：① 统一纯函数 `compute_question_opt_metrics` 计算 `(pitch, vis_n)` 保证 `vis_n * pitch <= avail_opts` 且 `row.height <= pitch` 严格成立——理想高度足够时全部按理想步距显示（默认窗口下与原版完全一致）；理想高度不够但最小可读步距 40px（框高 32px ≥ 24px 目标尺寸、行间距 8px）能全放下时均匀压缩全部显示不滚动；仍放不下时按可读步距（≤48px）只显示 `vis_n` 行并通过滚轮翻看，自由文本框改为紧跟可见窗口下方 `pitch * vis_n` 处，底部提示行自动切换为「滚轮/↑↓ 翻看 · 第 A–B/N 项 · Enter 确认」；② 保持与前批列表一致的三方同源映射：槽位 `slot`（0..vis_n-1）算矩形 `question_option_rect(question, slot)` 与 World `bounds`，数据下标 `index = opt_scroll + slot` 取 `options[index]`、显示全局序号 `index+1`（与键盘数字键 1–9 直选严格对应）并拼节点 ID `jing.question.option.<index>`；鼠标点击只对当前可见槽位命中并调用 `resolve_question(false, index)`（先命中可见选项，重叠误触从结构上消失），`world_action` 的 `jing.question.option.<index>` invoke 解析分支零改动；③ 键盘 ↑↓/Tab 改变 `question_focus_index_`（数据索引）时通过 `reveal_question_option_in_window` 自动把当前可见窗口滚到包含焦点项（覆盖 `cur` 分支与「从输入框按 Up 直接进末项」提前返回分支两条键盘路径），Enter 提交当前 `question_focus_index_` 精确无误；新提问载入时偏移归零。验证：虚拟 KWin `720×360` 小窗口 + 假模型真实 `ask_user_question`（7 选项 + 自由文本），Before 实测重叠 18px、输入框溢出 24px 且点「跳过」误返回 `方案七`；After 鼠标与键盘 5 大组断言全部 `exit=0`，8 项定点回归（ask、remote_session、contract、background_modal、agency(PNG)、render、smoke、atspi）全部 rc=0 零 SKIP。
- 确认框置顶模态层级修复 + 长文本折行增高 + 双主题对比度精修（第 59 批，参照 Fluent「Message content never truncates」Reflow 规范与 WCAG 1.4.11 非文本对比度标准）：① **重大模态层级修复**：通用/删除确认框 `draw_active_confirm_dialog` 原在 `App::draw` 第 8380 行就绘制，而设置（8856）、任务中心、归档、记忆、提问卡等业务弹层在其后才画——从设置里触发「删除远程主机」或「覆盖恢复」确认框时，后画的设置面板先铺全屏 0.38 黑遮罩再画整块不透明 800×600 面板，把确认框彻底盖在底下（实测 Before 屏幕上只剩背景变灰看不见确认框）；而确认框的鼠标拦截（`handle_pointer` 4461 行）和键盘分支（6051 行）本就优先于弹层，造成「用户看不见确认框却点不动背景、甚至误点在看不见的按钮上」——此前测试全走 World `act` invoke 所以一直没暴露。现将 `draw_active_confirm_dialog` 移到所有业务弹层（含 `account_panel`）之后、Toast/Tooltip 之前，并补一层与列表弹层一致的冷青灰 `0.38 alpha` 模态压暗遮罩，实现绘制、鼠标键盘路由、World 三者模态层级严格一致；② **确认框正文不截断、折行并自适应增高**：原 `draw_active_confirm_dialog` 对 `detail` 逐自然行 `fit_text_to_width` 直接砍成省略号（长主机名/路径后缀被吞），框高固定 232px。现按像素宽度贪心折行（优先在空格处断英文单词，否则按 UTF-8 字素断行）完整保留文本，按真实 `line_height` 计算所需高度写入全局 `g_confirm_dialog_height`（默认 `<=4` 行仍保持 232 原高完全不变），`delete_session_dialog_rect()` 统一读取该高度（上限 `window_height - 24` 防超屏），绘制/鼠标按钮矩形/World bounds 自动同源，底部按钮与分隔线随高度自动下移；③ **双主题对比度精修**：开关 off 轨道在公共 `draw_toggle` 里用 `border` 色描边（白卡实测像素对比度仅 1.28:1、深卡 1.19:1，轨道边界几乎隐形），为不破坏全局 line-over-depth 细线色，在景层 `draw_settings_switch_row` 对关闭态轨道补一圈专用 token `toggle_track_edge_off`（浅 `0x8396A1`、深 `0x657985`，禁用态 alpha 降 45%）细描边——实测屏幕像素对比度浅 **1.28→3.02**、深 **1.19→3.04**（双达标 WCAG 1.4.11 ≥3:1）；同时把 `danger` 文字色由浅 `0xD64541`（白卡 4.39、soft 底 3.70）调为 **`0xC22F2B`**（白卡 5.62、soft 底 4.75），深 `0xE0665F`（soft 底 4.27）调为 **`0xEC756F`**（soft 底 5.03、深卡 5.42），全部通过 WCAG AA 4.5:1 且无需改动 `danger_soft` 背景色。验证：虚拟 KWin 双主题实拍实测全部对比度与高度断言 `exit=0`，8 项定点回归（session_delete、recovery、background_modal、contract、smoke、agency(PNG)、render、atspi）全部 rc=0 零 SKIP。
- 右栏终端卡片输出展开/收起 + shell 命令执行统一优先 bash（第 60 批，参照 Warp block collapse/expand 与 VS Code 终端输出折叠设计；bash 优先按用户明确要求）：① **终端卡展开功能**——右栏「终端卡片」此前输出框固定 68px 只显示末尾 2~3 行，超出部分仅写「上方省略 N 行」无展开入口（想看完整输出只能切「实时流」）。现新增默认折叠、按需展开：布局层 `TerminalCardLayout` 增加 `expand`（头部「展开/收起」按钮矩形）、`expand_hint`（折叠提示行热区）、`show_expand`、`expanded` 字段，所有矩形与卡片/输出框高度统一由 `compute_terminal_card_layouts` 与 `terminal_cards_total_height` 共用的 `terminal_card_height_for` 纯函数计算（折叠时 `output=68`、卡片高 `156/116` 与原版逐像素一致；展开后按真实 mono 字宽折行估算行数计算 `out_h = max(68, lines*mono_lh+20)`，卡片向下原地延展，`has_io` 时底部输入框矩形 `l.input` 同步下移）。真实 mono ASCII/CJK 字宽与 `mono_lh` 在 draw 中用 canvas 实测一次缓存为纯数值成员（`term_mono_ascii_w_` 等，仅数值无句柄悬垂风险），之后非 draw 期鼠标命中计算布局只读缓存数值即与实际折行数精确一致，高度严丝合缝无大留白。展开交互：头部状态徽标左侧新增「展开/收起」按钮（命令文本右界 `right_cluster_left` 自动避让不重叠），点击原地展开/收起；折叠时「… 上方省略 N 行」提示行字色由 faint 改为青瓷 accent 提示可点，点击提示行热区同样直接展开；展开时从顶部逐行绘制全部视觉行，由外层右栏 `terminal_scroll` 统一滚动浏览完整内容（无嵌套滚动冲突），展开/收起状态变化自动调整滚动总高。World 新增 `jing.terminal.expand.<key>` 按钮节点（`bounds` 取 `l.expand`）与 `world_action` invoke 分支，统一调用 `App::toggle_terminal_expanded(key)`，支持鼠标、Tab+Enter、外部 `act` 三方同源。② **shell 命令执行优先 bash**：原景 shell 工具三条本地/沙箱路径会落到用户登录 shell（如 fish），而模型生成的命令绝大多数为 bash/POSIX 语法，在 fish 下报 `不支持使用 '='` 等语法错误。现把「用 `-c` 执行脚本命令」的 shell 统一为优先 `bash`（`find_executable("bash")` → `/bin/bash`），检测不到 bash 才回退 `/bin/sh`（覆盖 `src/unix/unix.cpp` 非 PTY `shell_path` 与 PTY `bash_command_shell_path`、380 行环境信息 `shell:` 同步报告实际 bash 路径、`src/unixd/main.cpp` 远端 `-c` 执行、`examples/jing/landlock_sandbox.cpp` 沙箱执行共 4 条路径）；通用交互 PTY 默认程序 `pty_shell_path()` 保持原 `$SHELL` 语义不变，不改公共 C ABI。验证：虚拟 KWin 显式传 `SHELL=/usr/bin/fish` 实测执行含 `i=...` 赋值和 `while` 循环的命令由 `bash 5.3.20`（`$BASH_VERSION`）成功输出完整 20 行；终端卡 6 组交互断言与 ctypes 底层路径断言全过；CTest `unix.shell` Passed；8 项定点回归（render、jobs、process_fold、parallel、contract、smoke、agency(PNG)、atspi）全部 rc=0 零 SKIP。
- 中栏聊天与 Composer 跨分辨率自适应放宽 + Markdown 表格独立封顶（第 61 批，参照 WCAG SC 1.4.8 行长规范、Claude Code #63813 宽屏可读性反馈与 Roomy 宽表需求）：用户反馈全屏时中间聊天和信息界面没撑起左右两边、两侧浪费空间。审计确认三栏外框本身已把剩余宽度分给中栏，浪费根源在 `conversation_rect_for` 写死消息视口上限 `880px` 居中、`composer_panel_width_for` 写死上限 `912px`（2560×1440 全屏中栏外框宽 1840，消息区仅 880，两侧各空 480px 共浪费 960px；1920×1080 中栏 1200 两侧合计空 320px）。先完成排版风险源码评测：确认放宽不会产生文字重叠/高度错位（measure/draw/hit 共用 `measure_text_runs` 与 `entry_doc_layout_width`、缓存键含 `content_width`）或图片拉伸（`image_extent` scale<=1 只缩不放）；但 Markdown 表格默认带 `TABLE_STRETCH` 且各列等宽权重 `1.0`，直接全宽拉满会把两三列小表拉成超宽变形横幅，且超宽正文一行超百字影响可读性（WCAG 1.4.8 建议 CJK ≤40 字）。据此落地跨分辨率平滑方案：① 新增纯函数 `conversation_max_width_for_center(center_width)`（连续线性无折点：`min(1440, max(1280, center_width*0.5 + 640))`），`conversation_rect_for` 用它替代写死的 880、`composer_panel_width_for` 用 `该上限 + 32` 替代写死的 912（保持输入框相对消息视口左右各 16px 包裹对齐关系）——实现 1366/1440 笔记本与 1920 全屏（center≤1280）吃满中栏（仅留 16px 边距，1920 下消息宽 880→1168），2560 2K 全屏放宽到 1440（两侧空白各由 480 缩至 200），4K 超宽屏封顶 1440 不拉畸形超长行；② 在底层 `src/ui/public/document.cpp` 的 `table_descriptor` 中给 Markdown 表格 `STRETCH` 的 `available_width` 封顶 `1200px`（`STRETCH` 全仓库仅 Markdown 表格使用、现有测试 STRETCH 值均为 300 不受影响，且 measure/draw/hit/offscreen 四处共用该函数保证表格高度测量与绘制严格同源、零 ABI 变更），表格在窄屏完全不变、宽屏最多 1200 不拉变形；代码块外框随消息区放宽便于展示长代码行。验证：通过官方 `--fullscreen` 在 1440×900 / 1920×1080 / 2560×1440 三档虚拟全屏实测 `jing.chat` 宽度精确为 `788.8 / 1168 / 1440`（与公式一致），表格宽度符合封顶且无重叠；4 项 CTest（`jing.markdown`、`ui.document_flow`、`ui.canvas_c`、`ui.canvas_cpp`）全 Passed；8 项定点 Python 测试除 `render` 在批内因服务端 4MiB 输出限流偶发断连外全部一次通过，`render` 单独连跑 2 次均 `rc=0` 零 SKIP。
- DeepSeek token 回合统计互斥口径修复与真实 API 从头验证（第 62 批，对齐 DSH `packages/llm/llm/src/types.ts` `TokenUsage` 互斥定义）：用户要求排查数据库实测 token 量异常并对照旧 `/home/wrz/Src/dsh-zhcn/` DSH 源码。经真实 API 受控实验与源码核查确认根因：① **口径重叠**：DeepSeek `/chat/completions` 的 `prompt_tokens = prompt_cache_hit_tokens + prompt_cache_miss_tokens`（已含缓存命中），而 UI 直接累加 `prompt_tokens` 显示为「输入 X」再并列「缓存命中 Y」，把缓存命中部分在视觉上重复计入输入（如实测发一句 hi 多请求回合显示「输入 1.28M · 命中 1.26M」，实际未命中净输入只有约 2 万；DSH 明确规定 `inputTokens` 为 uncached only、与 `cacheReadTokens` 互斥，必须扣除命中部分）；现 UI 回合统计改为「未命中输入 X · 缓存命中 Y (Z.Z%) · 输出 W tokens」（未命中优先取 `prompt_cache_miss_tokens` 累计，缺失时回退 `prompt_tokens - 缓存命中`；命中率四舍五入保留 1 位小数，避免 0.8% 被整数除法抹成 0%），`agent.cpp` 的 `usage` JSON 与 `prompt_tokens` 字段保持不动以维持上下文窗口占用逻辑不变。② **16:44 命中率孤立掉 0% 根因查实**：并非缓存或统计故障，而是 16:38 的「shell 优先 bash」修改改了 `environment_text()` 里的 `shell:` 行（`/usr/bin/fish`→`/usr/bin/bash`），该行位于 `build_system_prompt` 末尾拼接的 `environment` 段内，恰好处在第 40/41 个 64-token 缓存块边界（约 2560/2624 tokens，实测 DeepSeek 按 64 块存取、命中数均为 64 倍数），导致 `shell:` 之前命中、之后历史全部断链；同版本后续重启前缀不变故恢复 98%。顺带把 `build_system_prompt` 与 `shell`/`shell_tty` 工具描述里过时的「系统 shell」表述同步为 bash（缺失回退 `/bin/sh`）。③ **标题异步写错会话隐患修复**：`main.cpp` 单实例 `native_title` 回调原来动态调用 `store.current_id()`，回合期间切换会话时异步标题会写到切换后的会话头上（老会话标题曾被写成 `hi`），改为加锁保存当前 agent 归属的固定 `session_id`（`apply_session_settings` 切会话时同步更新），按固定 ID 写库。验证：归档移走原测试 `jing.sqlite3` 后，在默认目录用全新空库连真实 DeepSeek API 从头跑 4 轮（首轮原生标题 `'景的自我介绍'`、两次优雅重启后工具回合与字面 `hi` 命中率分别为 `98.0%`/`98.2%`、未命中输入与缓存命中互斥数值重算自洽、字面 `hi` 正确落库且标题不被覆盖）全部通过；8 项定点 Python 脚本与 CTest `jing.agent`/`jing.markdown` 全部通过。注：上下文窗口常量 `1,048,576` 经核对官方 `/models` 缓存与 DSH `models.ts` `OFFICIAL_CONTEXT_WINDOW = 1_048_576` 确认无误，未改动。
- 上下文压缩缓存经济性与裁剪游标持久化改进（第 63 批，用户授权删库与真实 DeepSeek API 实测）：聚焦「只算模型 token 账单、不算本地硬件开销」前提下长会话压缩太贵的问题。用公式 `成本 ∝ 0.1·P + 0.9·M`（未命中等价输入）与「压后全量 miss 重建成本 vs 每轮省下的缓存重读底数」回本模型分析后落地：① **有效字节预算剔除 `reasoning_content`**（`history_message_bytes`/`history_bytes_` 统一用剔除 `reasoning_content` 后的序列化字节，实测服务端不计其 token，消除思考链字节水分导致的假超预算提前压缩；`compacted_bytes` 检查同步同口径）；② **省略提示移到请求尾部**（挪到 `trailing_messages` 之后，不再插在头部 system 与历史之间导致省略提示翻转时前缀全断）+ **裁剪游标按会话持久化**（`session_settings` 新增 `context_prefix_start` 与 `context_bytes_per_token` 两列含自动 `ALTER TABLE` 迁移，`SessionStore::set_context_window_cursor` 在 GUI/RPC 两条路径的 usage/compaction 事件落库；`App::apply_session_settings` 与 RPC 启动/设置恢复时调 `Agent::restore_context_window_cursor` 归一化恢复；`set_history` 在同前缀未变时保留游标）；③ **放宽默认模式单次摘要容量**（`context_byte_budget==0` 时 `summary_payload_cap` 由 `budget/2` 改为窗口安全容量，显式 `context_byte_budget>0` 保留原比例以兼容小预算分块语义）+ **摘要篇幅目标**（压缩与 merge 指令均加 2000 字以内约束，防长篇全价输出）；④ **修复连环二次压缩**（`rebuild_messages` 内字节裁剪触发的 `compact_context` 成功后原先漏清 `last_prompt_tokens_`，导致下一步循环看到残留旧 `prompt_tokens` 又压一次，现同步清零）；⑤ **默认压缩参数从 80%→60% 调优为 65%→25%** 并全部开放环境变量调节（`context_compaction_threshold_percent`/`context_compaction_target_percent` 入 `AgentSettings`，新增 `JING_COMPACTION_THRESHOLD_PERCENT`（5–95）、`JING_COMPACTION_TARGET_PERCENT`（1–90 且须小于阈值）、`JING_COMPACTION_KEEP_RECENT_BYTES`、`JING_COMPACTION_ENABLED`、`JING_CONTEXT_BYTE_BUDGET` 五个 env 解析与校验）；⑥ **修复 RPC 模式回合结束用空/旧快照覆盖 `session_state.history` 的严重持久化漏洞**：排查中发现 `SessionStore::history_` 并不随 `append()` 自动构造（只在 `set_agent_history` / `load_current` / CAS 写回时更新），GUI 路径每轮靠 `App::persist_agent_history()` 显式 `set_agent_history(agent->history())` 才正确落库，而 `run_rpc_mode`（`--mode rpc`、`--serve` 远程 RPC 服务共用）从未调用 `set_agent_history`，`turn_finished` 直接 `store.save_agent_history()` 把初始空数组 `[]` 写进 `session_state`——导致 RPC 重启/重连后模型上下文全丢，且因恢复 `history` 无 assistant 触发首轮 `title.enabled=true` 把老会话标题重写成新短消息标题（本轮真实测试复现标题被改写成 `收到`、history `count=0`）。现于 `turn_finished`、`turn_cancelled`、`compact` 命令成功与 `stop_worker` 清理四处保存前先 `set_agent_history(agent->history())`；并在 `tests/jing/test_jing_rpc_headless.py` 补充解压校验持久化 `history` 含 user/assistant 消息的防回归断言。验证：CTest `jing.agent`/`jing.markdown` Passed；9 项 Python 定点（render/observability/contract/smoke/jobs/process_fold/agency(PNG)/atspi/rpc_headless）在独立虚拟 KWin 下全部 `rc=0`；清空旧库后全新库真实 DeepSeek API 三阶段实测（`--mode rpc`）全过——基线重启命中率 98.14% 且标题 `景自我介绍` 不被覆盖；裁剪态游标 `start=2` 持久化后重启命中率 97.72%、切走再切回命中率 97.51%；真实摘要单次压缩生成 646 字摘要保留全部 3/3 关键档案字段，压后追问准确答出代号与口令、零二次连环压缩、压后命中率 98.97%/98.72%；非法 `JING_COMPACTION_TARGET_PERCENT` 配置正确以退出码 2 拒绝。旧测试库归档备份已彻底删除。
  command（如 `approval.allow`）；右栏与对话流中的 shell/工具执行条目以圆角描边卡片展示，卡片头含命令/工具摘要、
  右上角状态 `Badge`（`运行中`/`exit 0`/`exit N`/`工具` 等）与折叠 `chevron`，点击头部展开/收起详情；工具、shell 与附件展开状态统一存于 `card_expanded_map`；

## 右栏终端卡片与作业视图交互细节

- 右栏“终端卡片”视图（`FE-09` 默认）：按 shell 作业/命令分组展示圆角白卡（细边框，运行中卡片左侧带 3px 主题色状态竖条，
- 右栏终端卡与输入框统一（第 27 批）：① 终端卡补齐 `stderr` 证据链（`g.output` 为空时合并 `stdout_text` + `stderr_text`，非空且未含本次 stderr 时补齐追加，避免 GCC/测试失败只显示 `exit N` 和「(无标准输出)」）；② 输出仅留末 3 行且前文被截断时，在输出框右上角画弱色 `省略前 N 行` 提示并自动收窄首行文字宽度避让，超宽 mono 行采用「短前缀 26% + … + 剩余全部给行尾」的中段省略以优先露出 `PASSED [ N% ]` / 错误正文；③ 公共 `ui::draw_text_field` 圆角由 `min(h/2, radius*2)`（16px 药丸）改为与按钮一致的 `min(h/2, radius)`（8px 微圆角），并去掉聚焦时内层 accent 描边与外层焦点环叠画的双环，统一只画一圈公共 `draw_focus_ring`；④ `stderr` 标签（实时流与中栏 shell 展开卡）不再一律标红：仅当文本含 `error:` / `error[` / `fatal` / `FAILED` / `Traceback` / `panic:` 等明确错误特征时用 `danger`，普通 warning/进度输出保持 `text_dim` 灰阶。
  最新组在上），每张卡片头部为单行化命令标题（换行与字面转义折叠为空格，按 Badge/按钮实测位置像素截断避让）与同中心线对齐的
  状态 `Badge`（`运行中`/`exit N`/`完成`）、`code_bg` 冷灰底等宽字体的最新 3 行实时输出尾行预览（垂直居中、左右对称内边距）；仍在运行且有 `job_id` 的作业卡片提供
  **“停止”按钮**（调 `Agent::request_stop_job`，对应 World 节点 `jing.terminal.stop.<job_id>`）和 **PTY/stdin 输入行**
  （点击聚焦后可正常输入文本/IME/编辑，Enter 调用 `Agent::write_shell_input` → `shell_input` 把文本加换行写入该 job 标准输入），
  输出预览和输入草稿随卡片高度固定公式虚拟化滚动保护性能；World 同时暴露 `jing.terminal` 容器与各卡片的
  `jing.terminal.output.*` 输出文本节点和 `jing.terminal.input.*` 输入框节点，切到“实时流”分段可回到原始系统流视图。
- 作业视图：右栏标题行左侧为与中栏同基线的“系统”标题，右侧依次为“作业”按钮（固定在折叠按钮左侧，不随 busy 状态位移；回合运行中的临时“停止”按钮固定出现在“作业”左侧）与最右折叠图标；分段控件下移至 `panel.y+62` 消除与标题重叠。“作业”按钮（有运行中任务时显示 `作业 N`，
  否则在无任务时禁用）；点击打开模态面板（`任务中心`）列出 shell 作业和
  最近 40 条异步备份/恢复任务（青瓷白卡行式列表：主标题命令/请求 + 状态耗时副标题 + 右侧按钮），
  运行中的 shell 行带“停止”按钮（`Agent::request_stop_job()` 只置
  `stop_requested` 并
  notify，不在 UI 线程等待），Esc 或“关闭”收起；`Agent::shell_job_snapshot()`
  给界面与 agency World 提供轻量快照（id/command/pid/tty/finished/background/
  stop_requested/started_unix_ms/pending 字节数/exit_code）；异步任务来自
  `SessionStore::recent_jobs(40)`，按钮调用 `AsyncBackupJobs::cancel()`；
  App 在每帧与
  `sync_world()` 刷新；`jing.jobs_view` 通过 agency socket 在真实窗口里验证
  节点出现、打开面板、点“停止”让作业结束并变成“已结束”、关闭面板；

### 轨迹页签的移除

景最初按 DSH 的模式保留了独立的 Trajectory 页签，但实际使用后确认：它承载
的事件流已经由中间主对话和右侧控制流完整覆盖，额外页签只会增加一次切换。
中间栏现在只显示对话、过程、目标和输入；右侧栏显示系统调用、shell 输出、
工具结果和搜索/控制流定位；会话搜索按事件频道直接跳转到对应栏。历史事件
仍保存在 `events`，导出、分支、归档和备份语义不变。

## 工程易错点：抓帧验收与宿主帧调度（自原 AGENTS 迁入）

- **LAP 抓图与视觉验收陷阱**：裸调 `render.snapshot` 返回最近缓存帧并触发刷新——动作后需轮询直到 `frame_generation` 大于 `g0`；`scripts/lap capture` 与 `session` 的 `capture` 已自动轮询到 `> base_generation` 的新帧再保存（返回 `frame_generation`/`base_generation` 可直接断言严格递增）；
  **模态框 Z 序被后画的业务面板盖住时，World 节点和 `act` invoke 测试照样全绿但人看不见弹窗**——模态/弹层/视觉改动必须至少拍一张截图确认像素真实可见；
  默认 dev 构建别假设 PNG 可用（`format=png` 依赖 image 模块）；UI 绘制、命中测试与 World `bounds` 必须读同一批 `xxx_rect()` 布局纯函数（布局同源），
  禁止绘制与命中两套硬编码坐标；弹层滚轮只改偏移不转移焦点，避免视口外幽灵焦点。
- **KWin virtual 帧调度与宿主重绘纪律**：`agency_poll_task` 或周期 timer 里严禁调 `App::request_frame()`（它会重新 post `agency_poll_task` 形成每秒数千次自旋饿死 Wayland dispatch），也不得在无实际变化时强制 `window->request_frame()` 空重绘（会打乱 KWin virtual 按需帧与 `frame_snapshot`，表现为 `frame_pending()` 恒真、`wl_surface_frame` 不再回 `done`、`render provider is not ready`）；仅当 world time 真实变化需同步画面时才调底层 `window->request_frame()`，且不 post `agency_poll_task`；`step` 滚动推进应在 `agency_poll_task` 中当场结算并 `sync_world()`，不依赖后续 `observe.snapshot` 轮询。
