# Lyren UI 源码提取记录

本目录包含从 Lyren（弦间）提取并通用化、扩展到 `libliui_ui` 的即时模式 UI
代码。

| 项 | 值 |
|---|---|
| 原作者 | huxint |
| 上游仓库 | <https://github.com/huxint/lyren> |
| 复制基线 | `<code>f1760fbb8da774f95e0cb39ff081160d7a2abad6</code>` |
| 许可证 | MIT，Copyright (c) 2026 huxint |
| 许可证副本 | [`licenses/lyren-MIT.txt`](../../../licenses/lyren-MIT.txt) |
| 提取日期 | 2026-12-16 |

## 已提取文件

### 即时模式 UI 核心（`ui/`）

- `ui/ui.hpp`、`ui/ui.cpp`
- `ui/widgets.cpp`、`ui/text_box.cpp`
- `ui/text_edit.hpp`、`ui/text_edit.cpp`
- `include/libliui/ui/motion.hpp`（公开的 header-only 动画原语）；
  内部 `ui/motion.hpp` 仅保留转发 include，原 `ui/motion.cpp` 已移除
- `ui/frames.hpp`、`ui/frames.cpp`
- `ui/shortcuts.hpp`、`ui/shortcuts.cpp`（仅通用快捷键解析/录制/匹配，去掉
  `ShortcutAction` 播放器动作表和 `Config` 绑定；应用动作表由应用自己维护）

这些文件只做命名空间清理和通用化：控件、布局/裁剪、焦点、菜单、模态、
tooltip、toast、滚动、滑块、标签页、开关、文本框/多行文本编辑、cubic-bezier
和 spring 动画都保留。`Frames` 已改用本项目的 systemd `sd-event` `Loop`。

### 通用主题（`ui/theme.*`）

`theme.hpp/.cpp` 按 Lyren 的 UI 主题 API 重写为通用版本，保留：

- `Color` 的 OKLab 混合与亮度辅助函数（类型定义移动到 core 的
  `ui/types.hpp`）；
- Paper（Light）与 Obsidian（Dark）两套内置颜色；
- `Theme` 的字号、圆角、间距、交互反馈与 `style()/faint()/fill()/line()/...`
  查询方法。

去掉了 Lyren 的音乐专用部分：封面取色、舞台/桌面歌词字段、播放器强调色、
六套主题、TOML 主题加载和 `Config` 依赖。此前 A-15 已确定只保留
Light=Paper / Dark=Obsidian 两套内置主题。

libliui 新增 `field_line_ratio`、`area_line_ratio`、`field_pad_x`、`area_pad`
四个主题几何 token，供文本控件绘制与测量共用。

### 依赖

- `text/icons.hpp/.cpp`、通用 SVG 图标集与 nanosvg 位于
  [`src/core/detail/LYREN-EXTRACT.md`](../../core/detail/LYREN-EXTRACT.md)；
- 目标 `libliui_ui_internal` 链接 `libliui_core_internal`，链接进
  `libliui_core_internal` 的图标系统已恢复。

### libliui 新增的 UI 基础

- `ui/layout.hpp/.cpp`：本项目新增的通用流式布局/约束/碰撞检测/像素吸附，
  不属于 Lyren 提取代码；
- `ui/measure.hpp/.cpp`：本项目新增的文本/控件内容测量基础；
- `ui/size.hpp` 与 `layout::MeasuredItem`/测量回调：本项目新增的测量-布局
  公共内部基础；
- `Ui` 的基础焦点登记、键盘导航/激活与通用焦点环是本项目在 Lyren 原有
  `focus` 字段和模态焦点逻辑之外新增的通用基础；
- Ui 的左键双击时间/位置判定为本项目新增的输入状态基础；Lyren 的
  `PointerAction::double_click` 路径现在由 Ui 自动填充；
- Ui 的嵌套滚动焦点自动滚动、滚轮/触控板层级路由和焦点清理是本项目新增；
- `ui/touch_pointer.hpp/.cpp`：本项目新增的触控到指针/双指滚动适配器；
- Ui 的 `MenuItem::children`、`MenuLevel` 栈与嵌套子菜单的 Right/Enter/Left
  导航、子菜单滚动/无障碍节点为本项目新增；
- `ui.layout` 测试与 HiDPI 基础测试也是本项目新增。

## 未提取/后续事项

- Lyren 的 `ui/shortcuts.*` 播放器动作表、可配置动作展示和搜索别名表没有
  迁移；通用解析/录制/匹配工具已迁移；
- Lyren 的 `core/i18n.*` 和完整 `zh.json` 应用词库没有导入。三个控件内置
  标签当前分别为中性的 `More`、`Close`、`Cancel` 英文文本；通用本地化 API
  按需求增加；
- 播放器/歌词/歌单/账号/在线服务等应用层 UI 不进入 `libliui_ui`。

## 文件级说明

每个提取的 C++ 文件顶部都记录了 Lyren 的版权、来源提交和许可位置；UI
manifest 补充记录通用化改动。
