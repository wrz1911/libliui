# Notepad 原生 Demo

`examples/notepad/main.cpp` 是一个面向经典 Windows Notepad 形态的原生记事本
Demo。它刻意保持菜单式界面：窗口标题栏（服务端装饰）、菜单栏、文本编辑区、
可选状态栏；不再使用大标题和工具栏。

## 菜单与功能

- 文件：新建、打开...、保存、另存为...、退出；
- 编辑：撤销、重做、剪切、复制、粘贴、删除、全选、查找...、
  查找下一个；
- 格式：自动换行（真实影响编辑器）、字体大小、文本超采样 1–4×、
  阴影...（打开可拖动的字体渲染面板）；
- 查看：状态栏、暗色主题；
- 帮助：关于 Notepad。
- 编辑区：右键打开撤销/重做/剪切/复制/粘贴/删除/全选菜单。

编辑器能力来自现有内部即时 UI：

- 多行文本编辑、选择、换行、内部滚动；
- Wayland text-input-v3 preedit / commit；
- 剪贴板复制/剪切/粘贴；
- 路径文件对话框、AT-SPI 无障碍节点；
- 每次 text-input-v3 `done` 的 preedit 都作为权威状态写入，切回英文（空
  preedit）会清掉编辑器里的合成文本；
- 编辑器声明 multiline、路径框声明单行，两者都声明 `preedit_shown` 并
  带各自控件 id；preedit 范围和 hint 进入内部 Ui（编辑器按整段 preedit
  下划线显示），字段切换时核心重新 enable 输入法上下文（B-756）；
- “格式 → 阴影...”打开一个浮在编辑区上的可拖动面板（拖动标题栏，位置
  限制在窗口内）：字号滑块、超采样 1×/2×/3×/4×、文本阴影开关和当前
  字体预览；
- 文本阴影开关作用于编辑器正文（内部 `Ui::text_area` 新增可切换的
  `TextStyle` 阴影路径），同时影响“关于”对话框的标题阴影；
- 文本阴影开关通过 `Ui::appearance` 过渡：alpha、模糊半径和偏移一起从 0
  淡入/收起，不会突然弹出；中途反复切换会从当前值续接；
- 阴影 mask 固定在目标分辨率上生成和模糊，不跟随正文的 1–4× 超采样；
  面板字号按整数像素吸附。这样拖动字号时不会每帧重建 4× 高分辨率模糊，
  同步验证中 4× 文本下开关阴影的逐字号 CPU 成本基本一致。
- 初始焦点直接落到编辑区。

App 层补充：

- 打开/另存为使用路径模态框；
- 撤销/重做基于文档快照；
- 查找使用 `request_text_selection` 定位并选中命中文本；
- 菜单项和快捷键：`Ctrl+S` 保存、`Ctrl+O` 打开、`Ctrl+N` 新建、
  `Ctrl+Shift+S` 另存为、`Ctrl+Z` 撤销、`Ctrl+Y` 重做、`F3` 查找下一个；
- 标题栏仅显示 `路径 - Notepad`；未保存时带 `*`；
- 标题字影作为 `关于` 对话框中的 Canvas 文字效果保留。

## 构建与运行

```sh
cmake --build --preset dev --target libliui_notepad_demo -j 4
./build/libliui_notepad_demo
./build/libliui_notepad_demo path/to/file.txt
./build/libliui_notepad_demo --atspi path/to/file.txt
./build/libliui_notepad_demo --text-oversample 4 path/to/file.txt
```

`--quit-after-ms N` 用于脚本化截图/冒烟测试。

## 本次为 Notepad 补的底层缺口

- 内部 `Ui::text_area` 增加可选 `wrap` 参数，默认 true；关闭时只按显式
  `\n` 分行，为菜单里的“自动换行”提供真实语义；
- 内部 `Ui::focus_id` 让 App 可以把初始焦点直接交给编辑区；
- Notepad 需要的文件路径模态框、菜单栏、撤销/重做和查找在 App 层完成，
  没有为了 Demo 新增公开控件 ABI。

排查期间还修复了内部输入仲裁：空闲的触摸/数位板适配器不再覆盖鼠标
`FrameInput` 字段；否则菜单按钮按下后 `left_down` 被清掉，释放不会成为
点击。`ui.input` 增加回归测试。

## 边界

- 暂未实现打印、页面设置、替换和富文本；
- 文件对话框是路径输入框，不接入 portal 文件选择器；
- 菜单栏和编辑器仍基于内部即时 UI；自定义效果使用 core Canvas /
  Painter。后续若需要公开 API，必须先做公共控件契约和 ABI 设计。
