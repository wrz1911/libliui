# Notepad 原生 Demo

`examples/notepad/main.cpp` 是 libliui 的原生记事本 Demo，目标是同时验证“即开即用的 App”与可下探到字符/形状的权利。

## 功能

- 多行文本编辑：光标、选择、换行、内部滚动；
- 通过 Wayland text-input-v3 接入输入法 preedit / commit；
- 剪贴板复制、剪切、粘贴；
- 打开 / 保存 / 新建：顶部路径栏直接输入文件路径；
- Ctrl+S 保存、Ctrl+O 打开、Ctrl+N 新建、Ctrl+T 切换主题、
  Ctrl+W 切换标题字影；
- 亮/暗主题；
- “超采”按钮在 1×/2×/3×/4× 间切换，作用于全部文字 glyph；
- 标题使用 core Canvas 自绘，并可选预模糊字形阴影；
- `--atspi` 启用 AT-SPI 无障碍树绑定；
- 路径栏、编辑区和按钮都走内部即时 UI 控件，App 只负责业务状态与文件读写。

## 构建与运行

```sh
cmake --build --preset dev --target libliui_notepad_demo -j 4
./build/libliui_notepad_demo
./build/libliui_notepad_demo path/to/file.txt
./build/libliui_notepad_demo --atspi path/to/file.txt
```

`--quit-after-ms N` 用于脚本化截图/冒烟测试。

## 边界

- 文件打开/保存使用路径栏，不调用 portal 文件选择器；
- 暂未实现查找替换、undo/redo 和富文本；
- 编辑器、IME、剪贴板和无障碍节点复用 `libliui_ui_internal`/core
  现有实现；标题、主题、字影、超采样等效果留在 App 与 core Canvas；
- 样式、布局和交互逻辑在 App 层组合，不新增公开 UI 控件。
