# 功能待改善清单（当前剩余）

> **归档说明（2027-01-01）**：本文件保存 IMP 系列工单从 2026-12-23 盘点到 IMP-50..63 全部闭合的完整实现与验收流水。其中 DeepSeek 官方视觉模型验证（原 IMP-49 主体）亦已由 `DS-C1` 闭环。当前仍暂缓的事项已提炼至原位精简页 [`../IMPROVEMENTS.md`](../IMPROVEMENTS.md)；本文件仅作历史完成记录存档，不再更新。

> 状态：活跃工作清单（2026-12-22 创建，2026-12-23 功能盘点与实测复核，
> 2026-12-24 用户调整：底座基础能力优先）。它不是契约、
> 不是路线图，也不改变 README/PRINCIPLES 的定位。每项可以独立成一个
> B-xxx 轮次与提交；完成一项后同步更新 `IMPLEMENTATION-STATUS.md`、
> `DECISIONS.md` 和本页。
>
> **2026-12-23 整理**：2026-12-22 的原始工单完整内容和历史记录已归档到
> [`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md)。
> 归档包含 IMP-01..11、13..15、17..28、32..40、43 的已完成记录，以及
> IMP-41/42 的评估结论；IMP-44 的多动作验收修复（B-783）和 IMP-12 的
> P1 完成记录（B-784..786）、IMP-16 的远端能力（B-787）、IMP-46/47 的
> journal/构建修复（B-788/B-789）也已追加到该归档。
> 这里不再重复已完成条目。
> 当前待办、未来方向和对应的历史链接仍保留如下。
>
> **2026-12-23 复核**：按最新代码、测试与文档重新核对后，IMP-30、IMP-31、
> IMP-45 三项事实未变，均继续保留；另按本轮盘点新增 IMP-48、IMP-49 两项。
> 本轮 `ctest --preset jing-release -j 4`（无 Wayland 会话）为 116 通过、
> 53 按机制 Skipped、0 失败（退出码 0）；有 Wayland 会话的既有完整基线为
> 168/169，唯一失败仍是外部环境项 `core.primary_selection`。
>
> **2026-12-24 底座优先调整**：按作者要求，优先转向底层基础能力：新增
> IMP-50（UI 公开行为层）、IMP-51（巽为风布局/样式收尾）、IMP-52（巽为风交互
> 与对外接口）、IMP-53（GFx 收尾，合并原 IMP-48）、IMP-54（弹层窗口）。
> 原 IMP-30、IMP-31、IMP-45、IMP-49 降为暂缓（当前做可有可无）；原 IMP-48
> 并入 IMP-53，不再单列。暂缓条目保留原验收文字与复核记录，转到时可继续。

## 当前优先（底座基础能力，2026-12-24）

> 2026-12-24 盘点结论：GFx/Canvas 与窗口输入大体完备；缺口集中在公开 UI
> 行为层、巽为风作者层收尾与对外接口、GFx 收尾、弹层窗口。按 P0（阻塞
> “库可直接搭应用”）→ P1（重要收尾）排列；每项可独立成一个 B-xxx 轮次。

- [x] **IMP-50（P0，已完成 B-791..794）UI 公开行为层：控件状态机、测量布局、滚动/手势、自动无障碍**
  - 当前进度（B-791）：50a 公开控件行为核心已完成。新增 `behavior.h/.hpp`
    与无分配 reducer，覆盖 button/toggle/slider/select/tabs/segmented 的指针、
    键盘、拖拽和取消；状态与值由调用方持有，现有绘制 API 不变。新增
    `ui.behavior` 与 ABI 快照。随后 B-792 已公开 measured flow/grid，复用内部
    二次测量、约束、自适应列和最小命中目标，新增 `ui.layout_measured_public`。
    B-793 又完成公开滚动状态机：wheel/键盘、滚动条拖动、touch fling、惯性和
    边界停止，新增 `ui.scroll_behavior`，50b 已完成。B-794 完成 50c：控件描述符
    生成公开 a11y 节点，覆盖父子、动作、选中/数值和容量查询，可沿用现有
    AT-SPI/`ui_agency_sync` 投影，新增 `ui.control_accessibility`。IMP-50 完成。
  - 现状：公开 `libliui_ui` 导出无状态描述符 + 少数有状态控制器
    （TextEdit/TextLayout/DocumentFlow/FilePicker/InteractionContext）；完整
    有状态 Ui 在 `libliui_ui_internal`（不安装、不导出）。公开 layout 只有
    纯几何 `flow_layout`/`grid_layout`，带测量回调的 `flow_measured`/
    `grid_measured` 未公开。
  - 验收：
    1. 通用控件行为/状态机（hover/press/click/drag、toggle、slider 拖动、
       select 开合、tabs/segmented 切换、值变更）；状态与值仍由调用方持有，
       不引入第二套状态；可复用内部 Ui 实现但必须经公开契约。
    2. 公开带测量回调的 flow/grid 布局（换行、自适应宽度、最小命中目标）。
    3. 滚动状态机（偏移、惯性、滚动条拖动、键盘翻页）及触摸/手势/拖拽在
       公开 UI 层的边界与适配。
    4. 公开控件自动生成无障碍节点（或由描述符生成），可投影到 World/AT-SPI。
    5. 不破坏现有无状态描述符 API；ABI 快照/索引、示例、测试与文档同步。
  - 来源：[`PUBLIC-UI-CONTRACT.md`](../PUBLIC-UI-CONTRACT.md) §1/§3、
    [`history/UI-FOUNDATION.md`](UI-FOUNDATION.md) §10/§11。

- [x] **IMP-51（P0，已完成 B-795..800）巽为风布局与样式收尾**
  - 当前进度（B-795）：文本样式覆盖已完成。Node Style 与 TextSpan 新增统一
    `TextStyleOverride`，支持 weight、italic、line-height、letter-spacing、
    underline/strikethrough、装饰颜色/厚度；已进入 resolver、cache key、JSON
    schema/roundtrip 和核心排版，`no_text_style_overrides` limitation 已移除。
    `core.xun`、`core.xun_json` 定向测试通过。B-796 已加入 min_width/max_width/
    min_height/max_height Length 约束，统一限制测量环境、forced 与最终尺寸，
    min 冲突时优先，max 会约束文本换行，JSON/cache/schema 同步且定向测试通过。
    B-797 已完成 row wrap：测量与放置共享确定性 WrapLine 分组，支持行高、
    gap 行间距、对齐和 layout_exempt，JSON/cache/schema 同步，no_flex_wrap 已移除。
    B-798 已完成 grid 跨格：独立占用矩阵支持自动/显式定位、跨格尺寸和行高
    分配，非法位置与占用冲突有诊断并确定性回退，旧简单 grid 不变，no_grid_spans
    已移除。B-799 完成高度 Hug 行高 Fill：简单/跨格 grid 都先测内容高度，再按
    行或跨行高度重测 Fill 子项，不创造额外空间，旧 limitation 已移除。
    长列表虚拟化由 B-800 完成：显式 virtual_item_extent/virtual_overscan 只测量并
    生成可见/overscan 子节点，保留完整 scroll extent 和 clamp；未设置统一项尺寸时
    保持原全量测量。IMP-51 全部完成。
  - 现状：B-795..800 的作者层字段均已同步 JSON/schema/cache，并经 core.xun 与
    core.xun_json 定向验证。
  - 验收：文本样式覆盖（weight/italic/line-height/letter-spacing/装饰线）进入
    作者层；flex wrap 与 min/max 约束；grid 跨格（占用矩阵/冲突诊断）；高度
    Hug 的 grid 行高 Fill；长列表虚拟化；JSON/schema/cache/diff/patch 与
    limitations 同步；不引入 CSS 兼容层。
  - 来源：[`XUN-WEI-FENG-STYLE.md`](../XUN-WEI-FENG-STYLE.md) §15.1、
    [`xun.hpp`](../../include/libliui/xun.hpp) 的 limitations。

- [x] **IMP-52（P0，已完成 B-801..805）巽为风交互与对外接口**
  - 当前进度（B-801）：新增独立 `xun_interaction.hpp`，把 SolvedNode 几何、
    宿主语义值和 BehaviorState 接到公开 behavior reducer；支持 InteractionContext
    状态同步及现有 `libliui_ui_event_dispatch` 多目标事件分发，动作带节点 id 和
    绑定事件名，不创建保留控件树。`core.xun_interaction` 定向测试通过。
    Node/JSON 原生 binding 已由 B-802 完成：InteractionBinding 移入作者层，
    Node/SolvedNode 在结构末尾携带绑定，cache、interaction_changed diff、JSON/schema
    同步；新增 reduce_node_interaction 直接按 SolvedNode 归约。三项定向测试通过。
    C ABI 已由 B-803 完成：`ui/xun.h/.hpp` 提供 caller-serialized opaque session，
    统一进入 `xun::json::run_tool`，覆盖 catalog/solve/patch/inspect/measure/hit，
    附纯 C/C++ 测试和 ABI 快照。B-804 完成 World/AT-SPI/LAP 投影：
    `xun_accessibility.hpp` 生成可见 Plan 的稳定 id、父子/角色/动作和宿主状态，
    AT-SPI 与 `sync_xun_world` 共用快照，动作由既有 dispatch 回宿主。新增及既有
    投影测试通过。B-805 完成 why/where：共享 Plan 索引为 validate 增加交互控件
    最小命中区、完全裁剪和重叠诊断，why 返回祖先链/诊断/裁剪者/重叠者，where
    返回矩形命中的可见节点与可见区域，JSON/C ABI 通用入口同步。IMP-52 全部完成。
  - 现状：B-803 已新增独立通用 C ABI 会话，C++ 值引擎仍保持 header-only；B-805 已补齐 validate/why/where；B-801/B-802/B-804 已提供交互与投影桥。绘制扩展（渐变/滤镜/blend/box-shadow/旋转/object-fit）与 RTL/
    绝对定位当前由 Canvas/custom leaf/应用承担。
  - 验收：交互状态与事件绑定（状态仍由宿主驱动，与 InteractionContext 桥接，
    不变成保留控件树）；World/AT-SPI 无障碍投影；C ABI（快照、索引、头/测试）；
    LAP/World 可调用 solve/patch/inspect/measure/hit 的入口；validate 的
    why/where 与裁剪/点击区/重叠规则；RTL/绝对定位和绘制扩展按真实消费需求
    决定并记录（不提前扩大协议）。
  - 来源：[`xun.hpp`](../../include/libliui/xun.hpp)、
    [`XUN-WEI-FENG-STYLE.md`](../XUN-WEI-FENG-STYLE.md) §10.3/§15.1。

- [x] **IMP-53（P1，已完成 B-808..811）GFx 收尾（合并原 IMP-48）**
  - 当前进度（B-808）：颜色/位图字形的真实纹理回退已在 Atlas 中存在，本轮把
    emoji 测试从返回码升级为离屏非透明、多颜色像素验证，`core.canvas_core_offscreen`
    通过。颜色位图没有矢量轮廓，`outline_supported=false` 与 outline UNSUPPORTED
    保持不变，绝不伪造 Path；此项关闭。其余色彩管理、Material 与性能项继续评估。
  - B-809 色彩管理收尾：现有 sRGB/scRGB/PQ/P3 编码与 203-nit 参考白测试通过；
    真实 KWin 对 Display P3 返回 applied。ICC creator 已接入但本轮无 ICC 正向
    applied 证据；自定义 tone mapper、客户端 ICC 转换与无 YUV 消费者的
    color-representation 明确不做，理由和复现见 [`COLOR-MANAGEMENT.md`](../COLOR-MANAGEMENT.md)。
  - B-810 Material 限制关闭：边界测试覆盖非法纹理/uniform 槽和 65-float UBO，
    真实窗口 64 项 material-create 60 帧通过。维持 4 纹理、256B UBO、256 动态
    uniform slots、RGBA16F 单输出与 C4 per-draw 暂缓；没有消费者证据不新增
    capability ABI。重开条件和基准见 [`MATERIAL.md`](../MATERIAL.md)。
  - B-811 性能收尾：真实窗口基准新增 interval/draw/stencil/present p95，并跑过
    reuse/recreate/new 三种 64 路径 60 帧模式及 stencil 微基准。new 模式 record
    median/p95 1.1087/1.5572 ms、stencil GPU p95 3.8047 ms、interval p95
    14.4685 ms；当前无帧预算证据支持异步化，保持同步掩码并记录高分段/复杂消费者
    重开条件。IMP-53 全部完成，详见 [`PERFORMANCE.md`](../PERFORMANCE.md)。
  - 验收：上述各项分别给出实现或明确的“继续不做”结论与验证；不改变现有
    Path/Text 公开语义；ABI 快照/索引/文档同步；位图字形不得伪造矢量轮廓。
  - 来源：[`CANVAS-CONTRACT.md`](../CANVAS-CONTRACT.md)、
    [`CANVAS-ROADMAP.md`](CANVAS-ROADMAP.md)、[`LLM-LEXICON.md`](../LLM-LEXICON.md) §6。

- [x] **IMP-54（P1，已完成 B-806/B-807）弹层窗口（xdg-popup）与层叠管理**
  - 当前进度（B-806）：wl::Window 已支持 xdg_popup role，复用现有渲染/输入/
    frame 路径；新增 PopupDesc、window_create_popup、popup_position 和默认
    flip/slide/resize adjustment，popup_done 进入 close，父窗口递归销毁子层。
    纯 C 参数验证与 core ABI 定向检查通过，详见 [`POPUP.md`](../POPUP.md)。
    C++ 便捷包装、外部点击/焦点/键盘桥和真实 compositor 验收已由 B-807 完成：
    C++ State 父子失效避免二次销毁，PopupController 提供外部 press/Escape/
    popup_done 与焦点恢复回调；KWin 实测默认和右下角约束位置、两种销毁顺序通过。
    附加 core.window_state 阴影断言失败单独记录，不伪报全量通过。IMP-54 完成。
  - 现状：窗口模块只有 xdg_toplevel + decoration + icon；没有 xdg-popup
    等弹层 surface，菜单/弹层/提示只能在同一个窗口内绘制，不能溢出窗口
    边界或独立定位。
  - 验收：Wayland 弹层窗口（xdg-popup 或等价）创建/定位/翻转/层级；外部
    点击关闭、焦点返回、键盘导航与 InteractionContext/菜单控件的桥；真实
    窗口测试与文档；不引入跨平台抽象。
  - 来源：2026-12-24 底座盘点（[`PUBLIC-UI-CONTRACT.md`](../PUBLIC-UI-CONTRACT.md)
    §1/§3 的弹层边界）。

## Review 待处理（2026-12-25，Agent 优先）

> 来源：2026-12-25 对 B-791..B-811 的静态 review。按
> [`LLM-NATIVE.md`](../LLM-NATIVE.md) §4.1 的 Agent 闭环标准排序：先保证
> “发现→执行→自纠错→观察”不中断，再处理收尾细节；由实现方后续处理，
> 本页只记录验收口径。

- [x] **IMP-55（P0，已完成 B-812）交互绑定可经 patch 修复**
  - B-812 已新增 C++ `SetInteraction` 与 JSON `set_interaction`，支持对象设置和
    `null` 清除，保留稳定 id/children/revision；patch catalog/schema、失败
    suggestions、inspect/diff 路径同步，C++/JSON/C ABI 定向测试通过。
  - 验收：新增 C++ `SetInteraction` 与 JSON `set_interaction`，同步 patch
    op catalog/schema、inspect/diff、测试与契约；失败带诊断与 suggestions。

- [x] **IMP-56（P0，已完成 B-813）solve/parse 期校验 InteractionBinding**
  - B-813 已统一 effective item count：select/tabs/segmented 的 `item_count=0`
    从直接非 exempt 子项自动推导，非零必须精确一致；空项、空 event、非法 step
    在 parse/solve/patch 产生 `interaction_invalid` 与 suggestions。reducer 和
    a11y 共用 helper，核心/JSON/交互/无障碍/C ABI 六项定向测试通过。
  - 验收：parse/solve 产生诊断与可执行 suggestions；behavior reducer 与
    a11y 投影共用同一计数来源；针对不一致/空项的测试。

- [x] **IMP-57（P0，已完成 B-814）虚拟化下的交互/无障碍索引一致**
  - B-814 在 SolvedNode 末尾新增 `source_index/source_child_count`，所有放置
    分支传递原始索引；虚拟化仍只生成可见节点。effective count 使用完整 source
    数，`reduce_item_interaction` 传原始 item_index，a11y selected 与绘制坐标
    同样按 source 映射，JSON/result schema 同步，六项定向测试通过。
  - 验收：暴露原始 source index 或保留映射；交互、投影与绘制使用同一
    索引；虚拟化列表的 selected/item 动作测试；不得伪造 offscreen 节点。

- [x] **IMP-58（P1，已完成 B-815）tabs/segmented 默认命中几何**
  - B-815 为 behavior/a11y 描述符追加真实 `item_rects` 与显式 EQUAL_WIDTH
    标志：真实矩形优先，单项可直接命中，多项无矩形时只有显式等宽才等分；
    否则 behavior 要求 `item_index`，a11y 生成返回 INVALID_ARGUMENT。巽为风
    自动传 SolvedNode 子项矩形，不等宽/缺几何/ABI 定向测试通过。
  - 验收：默认等分仅在等宽时使用；否则要求宿主传 `item_index`/`item_rects`
    或从描述符取真实项宽；契约写清并补不等宽回归测试。

- [x] **IMP-59（P2，已完成 B-816）JSON `row_span` 上限与诊断**
  - B-816 将 `row_span` 上限统一为 1024：JSON 超限在 parse 返回
    `grid_span_invalid` 与 suggestions；C++ solver 在占用矩阵分配前诊断并
    钳制。`size_t` 极大值和 JSON 1e12 回归测试通过，1024 合法输入保留。
  - 验收：与 columns 同一上限制（如 1024）、超限产生
    `grid_span_invalid` 与 suggestions、拒绝巨大分配；测试覆盖。

- [x] **IMP-60（P2，已完成 B-817）behavior reducer 键盘 repeat**
  - B-817 在 `reduce_key` 入口忽略 Enter/KP Enter/Space/Escape 的 auto-repeat，
    不产生 handled/clicked；方向键/Home/End/Page 保留，slider 连续调整和 tabs
    导航可用。`item_index` 注释限定 select/tabs/segmented，button/toggle/
    slider/tabs repeat 回归测试通过。
  - 验收：明确并实现 repeat 策略（激活键忽略 repeat；slider 方向键可保留），
    写入契约与测试；`item_index` 注释同步限定适用 kind。

- [x] **IMP-61（P2，已完成 B-818）popup positioner 参数校验**
  - B-818 要求 popup anchor width/height 严格大于 0，C/C++ 默认描述符改为
    合法 `1x1`；公共入口和底层构造都在协议调用前拒绝零/负尺寸。纯 C 默认值、
    KWin 零宽/负高 INVALID_ARGUMENT 及既有 popup smoke 全部通过。
  - 验收：拒绝 `<= 0` 等非法 positioner 参数，返回 `INVALID_ARGUMENT`；
    纯 C 校验测试；文档同步。

- [x] **IMP-62（P2，已完成 B-819）`core.window_state` 的环境假设**
  - B-819 在 `set_shadow` 同一时刻记录实际 decoration：client-side 期望
    margin 24，server-side 期望 0，状态未知则测试失败而非跳过。当前 KWin
    `--require-wayland` 实测 client/margin=24/expected=24，通过。
  - 验收：按 decoration 模式条件化断言或显式参数；在有 Wayland 会话的环境
    复跑并记录；不得把 SKIP 或环境差异记成全量通过。

- [x] **IMP-63（P2，已完成 B-820）itemized 交互与几何文档收尾（2026-12-25 review 新增）**
  - B-820 采用明确的禁止规则：itemized 绑定不得含 `layout_exempt` 子项，
    parse/solve/patch 返回 `interaction_invalid` 与迁移建议；指示条/装饰移到
    控件外或 overlay。这样 effective count、reducer item_rects、a11y 和校验不再
    混用 exempt 口径，C++/JSON 回归测试通过。
  - B-820 已补 [`PUBLIC-UI-CONTRACT.md`](../PUBLIC-UI-CONTRACT.md)：item_rects、
    EQUAL_WIDTH、item_index、repeat 和 source-index 规则完整公开；behavior/a11y
    头注释明确 item_rects 与 bounds 使用同一绝对/surface 坐标空间，不是相对偏移。

## 暂缓（原当前待办，2026-12-24 用户调整：当前做可有可无）

- [ ] **IMP-30（暂缓，原 P2）真实 KWin/EIS 验收脚本化**
  - 旧工单位置：[`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md)。
  - 已归档：mock portal + libeis fixture 与 `desktop.portal_eis` 自动化已完成
    （B-769，提交 `33b1ff7`），覆盖 pointer/button/keyboard/UTF-8 text/touch
    注入和 EIS ready/mapping 校验。
  - 复核（2026-12-23）：`tests/desktop/test_desktop_portal.py` 的 eis 模式与
    `test_desktop_eis_fixture.cpp` 仍只提供 mock/fixture 自动化；`scripts/`
    中没有真实 KWin portal 授权后的半自动 smoke 脚本。本条仍成立。
  - 剩余：真实 KWin portal 授权后的半自动 smoke（操作员确认 portal 对话框后
    自动捕获/注入/收集诊断）；不进入 CI，失败时输出诊断，文档写清前置条件
    和命令。

- [ ] **IMP-31（暂缓，原 P2）libliui_image：JPEG/WebP/GIF**
  - 状态：**当前暂缓/不承诺**，保持 PNG-only；只有出现真实消费需求时才按
    格式增加，不提前建设多格式解码（B-771）。
  - 复核（2026-12-23）：`src/image/image.cpp` 仍只有 PNG 解码路径，
    `tests/image` 也只覆盖 PNG；暂缓状态未变。
  - 验收：至少 JPEG/WebP 解码（含错误处理、颜色空间、尺寸限制），按需补
    编码；测试、ABI/索引/文档；不引入非必要依赖。

- [ ] **IMP-45（暂缓，原 P1，真实输入验证）IME 高级状态端到端验收**
  - text-input-v3 的 content purpose/hint、`text_change_cause`，以及 v2 的
    action/language/preedit hint 已有实现；当前 KWin 手测只确认基础回归、
    字段切换和 preedit 范围。cause、action/language、available actions 与
    OSK/输入面板仍只是“代码已接入”，不能写成实机已验证。
  - 复核（2026-12-23）：`src/core/detail/wl/input.cpp`、`src/core/window.cpp`
    仍保留上述发送与事件路径，`tests/core/test_input_wayland.cpp`、
    `tests/ui/test_text_edit.cpp` 覆盖的是注入/公共状态，不涉及真实合成器
    + IME 链路；`docs/INPUT-STATE.md` 仍逐项标注“只实现，未实际测试/
    未验证”。本条仍成立；serial 完整同步、大选区与多 seat 属同一 P2 边界，
    不另立条目。
  - 下一步：准备可重复的输入法/OSK 前置条件与操作脚本，保存事件序列和
    实际合成器/IME 环境；无法触发的能力明确记录环境限制，不伪造通过。
  - 参照：[`OPEN-QUESTIONS.md`](../OPEN-QUESTIONS.md) 与
    [`history/IME-RESEARCH.md`](IME-RESEARCH.md) §9。

- **IMP-48（已并入 IMP-53）** 颜色/位图字形的轮廓/纹理替代路径。

- [ ] **IMP-49（暂缓，原 P2，真实模型验证）景图片输入的真实第三方视觉模型端到端验证**（2026-12-23 盘点新增）
  - 现状：B-790 已实现图片输入闭环（RPC/artifact/`run_turn_with_media`/
    `image_url` adapter）并有可控模型回归，但真实第三方视觉模型未调用，
    `JING_MODEL_IMAGE=1` 的 provider 兼容性与计费汇总只在本地假服务验证。
  - 下一步：在真实 API key 环境以单图请求验证 PNG/JPEG/WebP 编码、
    provider 错误路径与 usage 计费合并；验证通过前不把能力报告中的相关
    modalities/implementation 标为 true，也不写成默认支持。
  - 来源：[`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)、B-790 记录。

## 已评估、当前不做（已归档）

- **IMP-41（P2）Path 布尔运算/变形**：B-781 评估为当前不做；Canvas 仿射
  变换、Path 现有构造/填充规则/bounds/contains 和 Text outline 已覆盖现有
  需求，无真实布尔或 morph 消费者。重新评估触发条件与完整理由见
  [`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md)
  和 [`CANVAS-ROADMAP.md`](CANVAS-ROADMAP.md)。
- **IMP-42（P2）World 多 Session 写事务/乐观并发**：B-782 评估为当前不做；
  一个 World 单一所有者，同一 server 的 Session 串行处理，`seq` 用于顺序与
  过期判断；多写者事务/冲突拒绝需求出现前不增加 `expected_seq`。理由见
  [`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md)
  和 [`AGENCY-PROTOCOL.md`](../AGENCY-PROTOCOL.md) §8。

## 未来方向（当前不承诺，不与当前待办混排）

- **原生视频/音频多模态**：当前不做、不承诺；图片输入闭环已由 B-790 完成
  （RPC 文件/artifact、provider adapter、错误与纯文本兼容测试），视频抽帧、
  音频降采样、DMA-BUF 与真实模型默认能力仍不伪报；见
  [`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)；
- **IMP-29（DMA-BUF 捕获/传输）**：与原生多模态同批评估，当前不做、不承诺；
- **IMP-38（桌面音频捕获源）**：与原生多模态同批评估，当前不做、不承诺；
- MCP 客户端以后再做；MCP server / 跨平台 / X11 / 旧 GUI 框架已明确不做；
- 景默认加密、法律告知/数据主体请求/删除工具按 B-445 不重新列为待办；
- 运行期授权 UI 推广到全部参考应用需另行决定（当前最小入口在 Notepad/景）。

完整原始验收文字、逐项 B 编号、提交 hash、验证命令和已完成的
IMP-01..43 记录见
[`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md)。
