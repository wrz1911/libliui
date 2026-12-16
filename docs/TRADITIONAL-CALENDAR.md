# 传统历法与先天规则

> 状态：首个子集已实现（2026-12-17）。公历/农历月网格、四柱/五柱（含刻柱）、
> 三个先天候选表和日级黄历数据/黄历卡片已接入；九宫八卦只提供扩展计算钩子，
> 尚无内置算法。

## 1. 目标与分层

用户要求把日期、日历、时间选择器和传统历法放到同一层基础能力中，公历与
传统历法同级，并保留“年上取月”“日上取时”等先天关系，至少支持到第五柱
“刻”；九宫八卦允许预留计算接口。

当前拆成两层：

1. **公开 `libliui_ui` 的通用绘制控件**（不依赖历法库）：
   - `include/libliui/ui/calendar_grid.h`/`calendar_grid.hpp`；
   - `include/libliui/ui/pillar_strip.h`/`pillar_strip.hpp`；
   - `include/libliui/ui/date_time_picker.h`/`date_time_picker.hpp`。
2. **可选 `libliui_ui_calendar` 模块**（依赖 `tyme::tyme`）：
   - `include/libliui/ui/calendar.h`/`calendar.hpp`；
   - 公历/农历互转、公历月网格与独立农历月网格、四柱/五柱与刻柱、
     三个候选表、日级黄历数据与黄历卡片，以及 `compute_extra` 扩展钩子。

普通控件不暴露 `tyme` 类型；关闭 `LIBLIUI_BUILD_UI_CALENDAR` 时基础
`libliui_ui` 完全不依赖 tyme。

## 2. 分析结果：tyme 与 Qt 程序

### 2.1 tyme4cpp

来源：[`tyme4cpp`](https://github.com/wrz1911/tyme4cpp)（独立 C++26 MIT
fork，保留上游 `6tail/tyme4cpp` 的 MIT 署名与 ERFA BSD-3-Clause 记录）。

- 提供公历日、农历日、节气、节日、公历/农历互转；
- `SolarTime::get_lunar_hour().get_eight_char()` 提供四柱
  （年/月/日/时），足以作为前四柱的权威来源；
- `SolarDay`/`LunarDay`/`SixtyCycleDay` 提供建除十二值神、黄黑道十二神、
  九星、太岁方位、胎神、六曜、二十八宿、月相、小六壬、吉神宜趋/凶神宜忌、
  宜/忌、彭祖百忌、节气/节日等日级黄历数据；本模块把它们收敛到
  `libliui_ui_calendar_almanac_day`；
- 没有独立的“刻柱”公共 API；刻柱公式在
  [`yinpanqimen-qt`](https://github.com/wrz1911/yinpanqimen-qt) 的
  `libqimen/src/engine/chart_engine.cpp` 与
  `src/engine/chuanren.cpp` 中；
- 因此本模块使用 tyme 计算公历/农历、节日/节气和四柱，刻柱按 Qt 程序既有
  公式实现，不修改 tyme。

### 2.2 Qt 前端

- `app/panels/time_selector.{h,cpp}`：年/月/日/时/分五段选择器，月改日后
  重建天数；抽成 `DateTimePicker`（当前只做绘制/测量，弹出列表与编辑仍由
  调用方负责）；
- `app/panels/pillar_strip.{h,cpp}`：柱标题 + 两字竖排；抽成
  `PillarStrip`，柱数由数据决定（4 或 5）；
- `libqimen/src/engine/chart_data_factory.cpp` 使用
  “年柱/月柱/日柱/时柱/刻柱”标签；`chart_engine.cpp` 的刻柱算法为：

  ```text
  hour_index = 时柱六十甲子索引
  t_min = (hour 为偶数 ? 60 + minute : minute)
  ke_g = hour_index % 10; if (ke_g > 4) ke_g -= 5
  ke_index = ke_g * 12 + t_min / 10
  刻柱 = 六十甲子[ke_index]
  ```

  这与“时上取刻”的十二刻桶一致；模块同时返回 12 个刻候选。

### 2.3 先天候选规则

- **年上取月（五虎遁）**：由年柱天干决定寅月天干
  `first = (year_stem % 5) * 2 + 2`，输出寅..丑 12 个干支；
- **日上取时（五鼠遁）**：由日柱天干决定子时天干
  `first = (day_stem % 5) * 2`，输出子..亥 12 个干支；
- **时上取刻**：由时柱天干决定刻桶起始，输出 12 个刻候选；实际刻柱再结合
  小时奇偶与分钟取桶（见上）。

`libliui_ui_calendar_bazi` 的 `year_month_candidates`、
`day_hour_candidates`、`hour_ke_candidates` 就是这三组表；它们与当前时间
算出的四柱/刻柱并列返回，便于时间选择器做 4 柱/5 柱切换或约束选择。

### 2.4 日级黄历与卡片

`libliui_ui_calendar_almanac` 返回 `libliui_ui_calendar_almanac_day`：
公历/农历文本、星期、年/月/日/时干支、生肖与日肖、星座、节气及是否当日、
农历/公历节日、三伏/数九、建除、黄黑道十二神、黄道/黑道、九星/颜色/五行、
太岁方位、胎神、六曜、二十八宿、月相、小六壬、冲煞、彭祖百忌，以及
吉神/凶神与宜/忌列表（固定容量，超限置 `lists_truncated`）。

`libliui_ui_calendar_almanac_json` 把同一日数据序列化为 UTF-8 JSON，
便于应用层打印/导出/存档；C++ 封装为 `almanac_json`。

`libliui_ui_calendar_almanac_text` 输出中文标签的多行可打印文本；
C++ 封装为 `almanac_text`。

`libliui_ui_calendar_search` 在闭区间日期范围内逐日计算黄历，对关联字段
（含神煞/宜忌）做 ASCII 不区分大小写子串匹配；C++ 封装为 `search_almanac`。

`libliui_ui_calendar_almanac_measure` / `_draw` 是基于这些数据的现成黄历日
卡片：标题、农历、四柱、生肖/星座、节气/建除/黄黑道、九星、胎神、六曜、
二十八宿、月相、小六壬、冲煞、节日、三伏/数九、彭祖百忌，以及分行的
宜/忌/吉神/凶神列表。卡片宽度 420px、高度按内容测量；它只是组合辅助，
调用方仍可用公开 Label/Canvas 自定义布局。

## 3. 公开控件语义

### CalendarGrid

- 7 列、5/6 行，`week_start` 0=周日、1=周一；
- cell 含 flags（`IN_MONTH`/`TODAY`/`SELECTED`/`DISABLED`）、日期和
  `primary[16]`/`secondary[64]` 固定 UTF-8 缓冲区；
- 绘制：周标题、选中填充、today 描边、月外/禁用降色；固定测量
  336×（24 + 行数×44）。

### PillarStrip

- 1..5 柱，每柱 `label[16]` 与 `characters[32]`；
- 柱标题 caption，天干/地支按 UTF-8 首字符竖排，测量宽度
  `max(160, 柱数×48)`、高 84；
- 每柱可选 `colors[2]`（公开五行/主题色 token；0 使用默认 text）；旧
  `struct_size` 仍兼容并回退为默认色；
- 只有显示，不含交互或无障碍语义。

### DateTimePicker

- 年/月/日/时/分五段，年 84px、其余 64px、分隔 8px，高 40px；
- `FOCUSED` + `focus_field` 只高亮一个字段；`DISABLED` 传播到全部字段；
- 不含下拉弹出、输入校验或事件。

### 3.4 组合一个黄历程序

公开 API 已足够让调用方（或 Agent）不复制领域算法就搭出完整黄历界面：

1. 用 `month_cells(year, month, week_start)` 或
   `lunar_month_cells(lunar_year, lunar_month, leap, week_start)` 取得 42 个
   `CalendarCell`，`CalendarGrid` 画月历；把选中日的
   `selected`/`today` 位写回 cell 后重画；
2. 选中日后调用 `almanac(datetime)` 取全部黄历字段；要快速出图时直接
   `measure_almanac_card`/`draw_almanac_card`，要自定义排版时按字段用
   `Label`/`Canvas`/`CalendarGrid` 组合；
3. `bazi(datetime, true)` 取四柱/五柱（含刻柱），用 `PillarStrip` 显示；
   需要 4 柱时传 `include_ke=false` 或只取前 4 柱；
4. `DateTimePicker` 画年/月/日/时/分选择器；`Select`/`Button` 等公开控件
   负责导航与切换；
5. 九宫/八卦等后续算法通过 `compute_extra` provider 注入，不在核心模块
   内置应用盘面；
6. 指针/键盘命中、日期切换、卡片滚动和选中状态由应用层用公开输入回调与
   控件状态位实现；这些绘制控件不隐式处理事件。

这样 Agent 无需重新实现农历、节气、干支、刻柱、黄历字段和列表数据，只需
写窗口、事件和布局代码。

### 3.5 示例程序

`examples/ui-calendar/main.cpp` 是公开 API 的可运行模板：左侧为公历月网格和
“上月/下月”按钮，右侧为四/五柱条（五行色逐字着色）、四/五柱切换按钮、五段
日期时间选择器和完整黄历卡片；点击日期切换选中日，点击上月/下月按钮会
重新生成月历和选中日。它只使用公开 UI/日历 API，不访问内部头或 tyme。

```sh
CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar
cmake --build --preset calendar
./build-calendar/libliui_ui_calendar_demo --quit-after-ms 5000
```

该 demo 已用 KWin 虚拟会话运行退出码 0 验证；它是应用级组合模板，不含打印、
搜索、设置持久化或完整生产 UI。

## 4. 月网格、农历标签与尾注

`libliui_ui_calendar_month_cells` 返回 42 格，`secondary` 优先级为：

1. 农历节日（如春节/元宵节）；
2. 公历节日；
3. 当天精确节气（如立春）；
4. 农历初一时显示农历月名（含“闰”）；
5. 其他时显示农历日名（初一..三十）。

`libliui_ui_calendar_lunar_month_cells` 提供同级的独立农历月网格：按农历
年/月/闰月与周起始日返回 42 格，`primary` 为农历日名（初一..三十），
`secondary` 为公历日期 `YYYY-MM-DD`，跨月格清除 `IN_MONTH`；闰月必须与
tyme 的真实闰月一致，否则返回 `INVALID_ARGUMENT`。调用方设置
`TODAY`/`SELECTED` 后同样交给 `CalendarGrid` 绘制。

公历月网格带农历/节日/节气标签、加上独立农历月网格，已经覆盖“公历与
传统历法同级”的日期选择基础；黄历卡片、宜忌和神煞是日级数据层，不强行
塞进每一格。

## 5. 验证

```sh
CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar
cmake --build --preset calendar
ctest --preset calendar --output-on-failure

CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar-static
cmake --build --preset calendar-static
ctest --preset calendar-static --output-on-failure
```

- `calendar` 当前 **36/36**，`calendar-static` 当前 **53/53**；
- `ui_calendar.core`/`ui_calendar.static_core`：1986-05-29 公历→农历
  1986 年四月廿一、反算；2024-02 月网格（周日/周一起始）、立春/春节/元宵
  标签；1986-05-29 12:00 四柱“丙寅 癸巳 癸酉 戊午”+ 刻柱“戊午”；
  2024-02-10 00:00“甲辰 丙寅 甲辰 甲子”+ 刻柱“庚午”；候选表与非法输入；
  2024-02-10 黄历字段（农历/星期/干支/生肖/节气/建除/黄黑道/九星/胎神/
  六曜/二十八宿/月相/小六壬/冲煞/彭祖/宜忌/吉神凶神）与公开卡片测量；
  农历 2024 正月（周日/周一起始）、2023 闰二月的 42 格、主/副标签与
  跨月标志；非法闰月拒绝；
  扩展 provider 调用与缺失 provider 的 UNSUPPORTED；
- `ui_calendar.wayland`/`ui_calendar.static_wayland`：在 Wayland 窗口中
  组合月网格、五柱条、日期时间选择器和黄历卡片并绘制；无 Wayland 时
  SKIP，KWin 虚拟会话手动运行为 `calendar ui: drawn`；
- `ui_calendar.abi_symbols`/`ui_calendar.abi_headers`：比较模块导出符号与
  `include/libliui/ui/*.h` 头快照；
- `ui.button_wayland` 扩展 CalendarGrid/PillarStrip/DateTimePicker 绘制，
  在 KWin 虚拟会话中手动运行通过；
- 安装后的 CMake 共享/静态消费（`libliui::ui_calendar`/
  `libliui::ui_calendar_static`）与共享 pkg-config 消费已验证。

## 6. 未验证与后续

- **未验证**：九宫/八卦内置算法（目前仅
  `libliui_ui_calendar_compute_extra` 回调钩子，无 provider 返回
  UNSUPPORTED）；
- 五行颜色已进入公开主题 token（见 `THEMING.md`）；PillarStrip 可选择
  逐字五行色；黄历卡片仍以语义色展示，不强制每一字段染五行色；
- 黄历卡片是固定布局的展示组合，不提供可折叠分区或表格；JSON 导出由
  `libliui_ui_calendar_almanac_json` 提供，打印排版仍由应用层决定；
- demo 只演示单月导航、日期选择、四/五柱切换和卡片组合；完整产品级黄历
  程序的设置/搜索/打印/导出等仍在应用层；
- 未验证真实设备上的时间选择器手势/键盘交互；当前控件是绘制/测量子集；
- 不迁移奇门应用专属盘面、神煞文本、局数和宫位详情；这些应保留在应用层；
- 依赖 tyme 的构建需要安装其 CMake 包；共享 `libliui_ui_calendar` 需要
  tyme 静态库带 PIC。tyme MIT 与 ERFA BSD-3-Clause 副本见
  [`licenses/tyme4cpp-MIT.txt`](../licenses/tyme4cpp-MIT.txt)、
  [`licenses/tyme4cpp-erfa-BSD-3-Clause.txt`](../licenses/tyme4cpp-erfa-BSD-3-Clause.txt)。

## 7. 许可

tyme4cpp 保持 MIT（上游版权 6tail，fork 修改也以 MIT 发布），其中 IAU 2000B
章动部分来自 ERFA（BSD-3-Clause）；详见
[`licenses/tyme4cpp-NOTICE.md`](../licenses/tyme4cpp-NOTICE.md)。
libliui 本身仍为 MIT；本模块只链接 tyme，不修改其源码。
