# 奇门原生只读垂直切片

`examples/qimen/main.cpp` 是一个不使用 Qt 的奇门 App 验证切片，用来验证
libqimen 的 `ChartData` 与 libliui 公开 core/UI API 的组合是否足够。

> **当前定位**：本切片是仓库内的**框架能力验证 Demo**（盘型只开放时盘/刻盘），
> 不是完整奇门产品；完整应用参考为外部
> [`yinpanqimen`](https://github.com/wrz1911/yinpanqimen)（主线 libliui + 独立
> 领域库 `libqimen`），分层约定见 [`APP-LAYERING.md`](APP-LAYERING.md)。早期
> “把 `examples/qimen` 做成完整 App”的长期目标文档已归档至
> [`history/QIMEN-NATIVE-APP.md`](history/QIMEN-NATIVE-APP.md)。

## 依赖与构建

- `libqimen` 独立包，提供 `Qimen::Core`；
- `tyme` CMake 包（由 libqimen 的配置依赖）；
- `nlohmann_json` CMake 包，仅用于 App 层历史/设置 JSON；
- 不链接 Qt、Qt Widgets 或任何 Qt 兼容层；
- 该示例默认不构建，只在显式打开 `LIBLIUI_BUILD_QIMEN_EXAMPLE` 时加入。

```sh
cmake --preset dev -B build-qimen \
  -DLIBLIUI_BUILD_QIMEN_EXAMPLE=ON \
  -DCMAKE_PREFIX_PATH="/path/to/qimen;/path/to/tyme"
cmake --build build-qimen --target libliui_qimen_native_slice
```

本机验证使用的 libqimen/tyme 前缀是：

```text
/tmp/libqimen-prefix
/tmp/tyme-pic-install
```

## 运行

```sh
build-qimen/libliui_qimen_native_slice
build-qimen/libliui_qimen_native_slice --quit-after-ms 1500
build-qimen/libliui_qimen_native_slice --agency /tmp/qimen.sock --quit-after-ms 3000
```

`--agency SOCKET` 把奇门既有无障碍节点同步进 Agency World，并在 UI 线程以
`server_poll` 处理外部 Agent；可用 `session.hello` / `observe.snapshot` 观察，
或用 `act` 对“主分栏” slider 执行 `set_value`。同一 World 同时投影到 AT-SPI，
真实 AT-SPI 客户端可枚举树并写回 Value。QA：
`tests/qimen/test_qimen_agency.py`、`tests/qimen/test_qimen_atspi.py`。

在虚拟 KWin/Wayland 会话中运行：

```sh
dbus-run-session -- env XDG_RUNTIME_DIR=/tmp/qimen-run \
  kwin_wayland --virtual --socket libliui-qimen --width 1120 --height 780 \
  --exit-with-session /path/to/run-qimen.sh
```

其中 session 脚本执行：

```sh
build-qimen/libliui_qimen_native_slice --quit-after-ms 1500
```

本地 2026-12-17 验证结果：KWin rc=0，app rc=0，`rendered 2 frame(s)`。

## 切片内容

- 固定 2026-09-23 00:06 的真实 `qimen::create_chart_data` 结果；
- 3x3 九宫盘面：传统宫位布局、宫名、八神/九星/八门、天地盘干、暗干、
  空/马标记；
- 右侧 `Document`：标题、公历/农历、阴阳遁/局数、值符/值使、旬首/空亡/
  驿马、节气/月将；
- 右侧 `DocumentTable`：四柱/刻柱标签与干支；
- 主区 `Splitter`：公开 layout 几何 + 主题化 handle；
- 应用层用 `Window::Callbacks::pointer` 实现 handle 拖动，调用
  `hit_splitter`/`splitter_drag_ratio`；Escape 退出；
- 应用层键盘焦点：Tab/Shift+Tab 在工具按钮/九宫/历史列表间切换，方向键移动选中宫，Enter/Space 激活；焦点视觉使用公开 focused 状态；
- Splitter 也参与键盘焦点：Tab 聚焦后左右键调整比例并持久化；
- 视觉：窗口暗角 backdrop、选中宫 300ms accent 闪光；Application::post 帧泵；
  光标随控件/拖动/备注区域变化，窗口标题跟随盘面；
  C 键复制盘面可访问摘要到系统剪贴板；
  F1 显示快捷键帮助面板；
  App 通过公开无障碍桥发布窗口/工具栏/时间/九宫/分栏/摘要节点；
  AT-SPI DoAction 回调可路由按钮/宫位/焦点；
  AT-SPI Value 请求可调整分栏与时间字段；
  历史面板动作/行也可作为无障碍节点被消费；
  备注编辑时以 TEXT_FIELD 节点发布并清空 Text 请求；
- 历史/设置：历史保存当前选项到 `$XDG_DATA_HOME/libliui-qimen/history.json`，
  读取最近一条；主题、分栏比例及最后一次时间/盘型/局数保存到
  `$XDG_CONFIG_HOME/libliui-qimen/settings.json`；JSON 写入使用临时文件
  后 rename；
  历史面板显示最近 8 条，点击载入、右键收藏，滚轮/PageUp/PageDown 翻页；备注用公开 TextField 编辑，
  历史面板导出/导入到 `$XDG_DATA_HOME/libliui-qimen/qimen-history.json`；
  头部存盘/读盘按钮保存/恢复当前盘到 `$XDG_DATA_HOME/libliui-qimen/chart.json`；
  历史面板“删除”或 Delete 键删除选中条目；
  历史面板支持收藏优先/最近优先排序；
  命理盘使用公开 DocumentTable 绘制十神/四柱/藏干/纳音等主表；
  命理盘显示乾造/坤造并支持 [ ] 切换；
  命理盘时间选择器编辑独立出生时间并可持久化；
  山向/穿壬/金口诀等选项随设置与历史持久化；
  F2 编辑命理姓名并持久化；
  运程表支持键盘焦点单元格与 Enter 选择大运/流年；
  心盘支持单宫编辑、应用与以此宫推算全盘；
  心盘编辑结果随历史记录保存/导入/导出；
  心盘编辑结果随单盘存档保存/恢复；
  心盘编辑器字段/按钮可通过无障碍动作驱动；
  命理盘“运程”视图使用 DocumentTable + ScrollArea 显示大运/流年；
  运程视图还显示流月表；
  点击流月行设置选中年份/月份并高亮；
  选中流月后显示流日表并可点击选择日期；
  选中流日后显示流时表；
  点击大运/流年行切换选择并高亮选中行；
  穿壬盘“外环”视图显示 12 位天盘支/干/天将/建除；
  山向/穿壬显示盘型摘要（向度/山名/黄泉/年；贵人/用神/年命/三传）；
  山向支持快捷键调整向度/副盘/年份；
  穿壬支持快捷键调整贵人/时刻家/自选局；
  F3 打开穿壬起课参数编辑器；
  穿壬参数编辑器节点/按钮可经无障碍动作驱动；
  H/N/S 分别为打开历史、编辑备注、保存当前历史；
  新历史为空时从旧 `$XDG_DATA_HOME/DiTianTai/YinPanQiMen/history.json`
  导入当前字段子集；
- 只使用公开 `libliui_core`/`libliui_ui` C++26 封装，不包含内部 UI。

## 再次暴露出的真实缺口

- 公历/农历/局数选择器尚未接进 App；当前是固定示例时刻；
- 九宫宫位选择和详情联动需要应用层命中/焦点状态，公开 UI 尚无统一交互
  上下文；
- Document 表格没有跨行/跨列、排序或可编辑语义；当前命理表足够使用
  基础富文本单元格；
- 无公开 AT-SPI/无障碍语义；窗口的 accessible name 与屏幕阅读器仍局限于
  内部 UI；
- 窗口背景/模糊 backdrop、历史 JSON 持久化、设置页不在本切片范围内。

该示例证明 libqimen 与 libliui 的分层是可行的：领域计算在 libqimen，
通用绘制和富文本/表格/分栏在 libliui，应用层只处理产品状态与输入。
