# 奇门原生 App 长期综合目标

> **归档说明（2027-01-01）**：本文件原目标为“把 `examples/qimen` 推进为完整的奇门原生桌面应用”，与现行定位不再一致——按作者确认的分层（[`../APP-LAYERING.md`](../ARCHITECTURE.md)），仓库内 `examples/qimen` 仅作 libliui 原生框架能力的验证 Demo（时盘/刻盘切片），完整应用参考是使用主线 libliui 与独立领域库 `libqimen` 的外部 `yinpanqimen`（https://github.com/wrz1911/yinpanqimen）。本文件归档供阶段目标溯源；当前 Demo 的构建与验收说明见 [`../QIMEN-NATIVE-SLICE.md`](../QIMEN-NATIVE-SLICE.md)。

目标：把 `examples/qimen` 的只读切片推进为可用的奇门原生桌面应用，同时只把
通用能力回灌到 libliui；奇门算法/内容继续留在 `libqimen` 或 App 工程。
不引入 Qt。

## Demo 当前定位

`examples/qimen` 当前定位为 **libliui 原生框架能力的验证 Demo**，不是完整产品：
盘型只暴露 **时盘 / 刻盘** 两种，通过工具栏公开 `Select` 下拉列表切换；
命理、穿壬、山向、心盘的领域代码与窗口能力保留在代码中作为后续扩展，
不在当前 Demo 的盘型循环里。其余 App 功能按验证框架所需保留。

## 范围与阶段

1. **App 状态与选择**
   - 时间、盘型、局数、自选局选择与重排；
   - 应用层状态/重排入口，排盘错误可见。
2. **宫位交互**
   - 九宫格 pointer/keyboard 命中与选中态；
   - 选中宫位与右侧 `Document` 详情联动；
   - 应用层焦点/指针捕获，不把内部 Ui 暴露为 ABI。
3. **表格能力**
   - 按真实命理表需求补齐 span（如实际需要）、排序/编辑/滚动边界；
   - 选择/焦点语义仍先由应用层持有。
4. **持久化与设置**
   - 历史 JSON 迁移/校验/恢复；
   - 设置、主题、默认盘型与单实例服务（App 层）。
5. **公开交互与无障碍**
   - 根据 App 实际使用逐步公开统一的交互/焦点/选择生命周期；
   - 无障碍语义只在有真实消费者后设计并冻结；不提前承诺内部 AT-SPI 结构。
6. **视觉与平台**
   - 主题切换、动画、窗口 backdrop/模糊（先验证通用性）；
   - 保持 Wayland/Vulkan/systemd 原生实现，不引入跨平台兼容层。

## 当前进度

- [x] 时间小时/天步进、盘型循环、自动/阳遁/阴遁局数循环与重新排盘；
- [x] 帮助面板：F1 切换右侧快捷键说明，Esc 关闭帮助；
- [x] `C` 复制 `ChartData::to_accessible_summary()` 到系统剪贴板；
- [x] App 光标反馈：工具按钮/时间选择器/宫位/历史面板 pointer，Splitter 拖动/e-resize，备注编辑 text；窗口标题随盘面时间与盘型更新；
- [x] 直接时间选择器：公开 DateTimePicker + 字段命中；Tab 到时间焦点后
  左右选字段、上下调整并重排；
- [x] 固定排盘失败时保留上一盘并显示错误；
- [x] 九宫宫位 pointer 命中/选中高亮与右侧 Document 详情联动；
- [x] 盘面存盘/读盘：头部“存盘”/“读盘”按钮保存/恢复当前时间/盘型/自定义局数到 `$XDG_DATA_HOME/libliui-qimen/chart.json`；
- [x] 历史/设置完整闭环：历史 JSON 保存/载入、收藏/备注/排序/删除/翻页/
  导入导出/旧版迁移；设置持久化主题、分栏比例、时间/盘型/局数及选项；
- [x] 历史面板：最近 8 条历史记录用公开 List 绘制，点击条目载入；
  右键条目切换收藏并写回 history.json；
- [x] 历史排序：收藏优先/最近优先切换，分页和选中项跟随排序顺序；
- [x] 历史删除：历史面板“删除”按钮或 Delete 键删除选中条目并写回；
- [x] 历史导出/导入：历史面板导出到 `$XDG_DATA_HOME/libliui-qimen/qimen-history.json`，
  导入按 createdAt+title 去重后合并并写回 history.json；
- [x] 历史列表滚动：最近 8 条为一页，滚轮/PageUp/PageDown 翻页；
- [x] 历史备注：公开 TextField + 应用层 text_input/KeyEvent 编辑备注，
  Enter 保存、Esc 取消并写回 history.json；H/N/S 快捷键打开历史、编辑备注、
  保存当前历史；
- [x] 旧版历史导入：若新历史为空，从
  `$XDG_DATA_HOME/DiTianTai/YinPanQiMen/history.json` 读取并写入新路径；
  仅迁移当前 App 使用的字段，旧 `settings.ini` 不迁移；
- [x] 表格能力边界：公开 DocumentTable 提供跨行/跨列 span、滚动、
  cell_rect、cell_neighbor；排序/编辑由 App 状态层实现（历史排序、备注/
  姓名编辑、心盘单宫编辑、穿壬参数编辑）；通用表格编辑状态机不冻结为公开 API；
- [x] 穿壬参数快捷键：`[`/`]` 贵人、`,`/`.` 时/刻家、`-`/`=` 自选局，重排并显示状态；
- [x] 山向参数快捷键：`[`/`]` 调向度、`,`/`.` 调副盘、`-`/`=` 调年份，重排并显示摘要；
- [x] 盘型摘要：山向显示向度/山名/黄泉/年，穿壬显示贵人/用神/年命/三传；
- [x] 流时表：选中流日后显示 2 列流时表（时/干支）；
- [x] 流日表与选择：选中流月后显示流日表，点击行设置 mingli_day 并高亮；
- [x] 流月选择：点击流月表行设置 mingli_month/mingli_year 并高亮选中月；
- [x] 命理流月表：运程视图在流年表下追加 4 列流月（公历月/节气/干支），随 ScrollArea 滚动；
- [x] 大运/流年选择：点击大运行切换大运并重建流年列表，点击流年行选中年份；选中行高亮；
- [x] 穿壬外环：ChuanRen 盘头部“外环/主表”切换；5 列 DocumentTable 显示 12 位天盘支/干/天将/建除，ScrollArea 滚动；
- [x] 命理表键盘焦点：Tab 进入运程表，方向键移动单元格，Enter 选择大运/流年；
- [x] 心盘单宫编辑器：E 打开，方向键/Tab 选字段、左右改值，Enter 应用、F5 推算全盘、Esc 取消；
- [x] 穿壬参数编辑器无障碍：字段/上一个/下一个/应用/取消节点，DoAction 可驱动；
- [x] 穿壬起课参数编辑器：F3 打开，方向键/Tab 选字段、左右改值，Enter 应用、Esc 取消；
- [x] 选项 JSON 持久化补齐：degree/shanxiangVariant/shanxiangYear/guiRen/shiKe/ziJu/jinkouJiangMode/yongShen/nianMing；
- [x] 心盘存档持久化：单盘存盘/读盘记录 xinpanFill/xinpanCells，旧存档缺省兼容；
- [x] 心盘编辑器无障碍：字段/上一个/下一个/应用/取消/推算全盘节点，动作回调可驱动编辑器；
- [x] 心盘编辑历史持久化：HistoryEntry 保存/恢复 xinpanFill/xinpanCells；单宫/推算全盘可随历史 JSON 导出导入；
- [x] 命理姓名：F2 打开姓名编辑（TextField），Enter 保存、Esc 取消，写入 options.name 并重排；
- [x] 命理出生时间：命理盘的时间选择器编辑 `options.mingli_time`，历史/设置/存盘 JSON 保存 gender/name/mingliTime；
- [x] 命理性别：乾造/坤造显示，`[`/`]` 切换并重排；
- [x] 命理大运/流年：MingLi 盘头部“运程/主表”切换；5 列 DocumentTable 显示大运与流年，ScrollArea 滚动；
- [x] 命理盘主表：使用公开 DocumentTable 显示 十神/四柱/藏干/纳音/地势/自坐/空亡/神煞；
- [x] Splitter 焦点：Tab 可在 Splitter 聚焦，左右键调整比例并持久化；
- [x] App 层键盘焦点/导航：Tab/Shift+Tab 在工具栏按钮、九宫、历史列表间切换；
  左右选择工具按钮并 Enter/Space 激活，方向键移动九宫选中宫，历史列表
  上下选择/Enter 载入；焦点视觉使用 ButtonState::focused / List focused；
- [x] 公开无障碍接口已暴露：`libliui_ui_a11y_*` + C++ RAII；App 发布窗口/
  工具按钮/时间字段/九宫/分栏/盘面摘要/历史动作与行/备注/姓名/心盘/穿壬
  编辑器节点；DoAction、normalized Value、Text 选择/滚动请求均有公开消费
  回调；备注文本选择状态尚未接入。
- [x] 主题切换已接入；App 层窗口 backdrop 轻暗角 + 选中宫 300ms accent 闪光动画
  （Application::post 帧泵，不新增 libliui ABI）；
- [~] 原生 Wayland/Vulkan backdrop 与通用动画 API 保留为后续独立能力；

- [x] 右侧详情乱码修复：`draw_details` 的动态字符串提升到函数作用域，避免 `DocumentRun` 借用的 `string_view` 过早失效；
- [x] 默认启动主题改为 light（无设置或旧设置缺省 dark=false）；主题切换仍持久化；
- [x] 窗口服务端装饰：App 创建窗口后调用 `set_decoration_mode(server_side)` 并设置 `app_id=libliui-qimen`；KWin 提供标题栏、最小化/最大化/关闭；
- [x] 时间选择器自适应：公开 DateTimePicker 按字体/主题计算字段宽度，新增 field_rect；App 使用测量宽度并点击字段打开下拉值列表；
- [x] 交互动画：时间/盘型下拉 hover 高亮以 AnimatedFloat 滑动过渡，工具栏/宫位 hover 状态实时更新；
- [x] 下拉 hover 高亮坐标修正：按 `highlight - time_menu_first` 映射可见行，避免滚动/年份索引时高亮跑出弹层；
- [x] 九宫布局按 Qt 版重排：八神/四维字/空亡、天盘干/人八神/九星、地盘干/地八神/八门三行；中宫留空；暗干与驿马移到盘外带/角标；
- [x] 状态提示移到时间选择器下方独立行（y=82），避免与按钮/focus ring 重叠；
- [x] 时间选择器/盘型选择器采用立体 Select 外观：轻阴影+上下渐变+内描边；
- [x] `--text-shadow` 可选演示原生文字阴影（offset 0/2、blur 4、alpha 0.55）；默认关闭；
- [x] 字影调节控件：顶部“字影”按钮开启后显示浮动面板，拖动滑块实时调浓度/阴影 X/Y/扩散；复用公开 Slider 绘制，App 层命中与拖动；
- [x] 字影面板可拖动：拖动标题栏（“拖动标题栏”提示）移动面板，位置限制在窗口内；滑块与标题栏使用独立拖动状态；
- [x] `--font-oversample N`（1..4）可选文本超采样，默认 1；与系统 DPR 解耦；
## 集中验证结果（代码提交 ee40993）

- 本地全 preset：121/121 通过；docs/空白检查通过；
- 路由器 x86-64-v3 全 preset：121/121 通过；
- GitHub Actions `ci`：success（regression + install consumer smoke + Sanitizer regression）；
- 安装消费者 smoke：7/7 通过；
- qimen：`libliui_qimen_storage_test` 1/1；最近一次 KWin 渲染
  `panType=3/5/6` 与 `--xinpan-editor`/`--chuanren-params`/`--name-editor`
  均 `rendered 2 frame(s)`。
- 后续仅文档/边界更新提交不改变代码，代码验收以该提交为准。

## 验证节奏

用户决定：开发轮次**先本地构建与测试**，不在每轮等待路由器 Docker 容器和
GitHub Actions；路由器 x86-64-v3 与 GitHub CI 留到阶段末/最终**集中测试**。
每个内聚项仍更新 ABI/API、测试和文档并提交推送；本地结果用于快速迭代，
集中测试用于阶段验收。

## 约束

- 通用绘制/交互能力进入 `libliui` 时按追加 ABI、`struct_size`、C ABI +
  C++26 封装、ABI 快照和安装 smoke 规则执行；
- 奇门排盘、神煞、盘型、历史业务不进入 libliui core/ui；
- 不因为旧 Qt App 有某个控件就逐控件照搬，先完成真实 App 使用闭环；
- 物理触控/数位板/拖放硬件手动验证继续留在长期 TODO；
- Windows 仅保留评估，不承诺支持；未来即使探索也可能只有残缺的 UI/Canvas 移植。
