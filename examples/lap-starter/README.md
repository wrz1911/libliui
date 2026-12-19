# LAP 最小起步

这是一份**景愿的落点**，不是一套预设界面：

- `main.cpp` 保留最小的 LAP host、`CanvasAgency` 与 `render.snapshot` 接线；
- `callbacks.frame` 里写你要的画面；
- `set_scene_objects` 里声明需要被观察/操作的语义对象；
- `../common/agency_frame_snapshot.hpp` 提供参数化的 render provider。

它故意不规定配色、字体、布局或控件；字形、风格和交互都由代码作者决定。
`scripts/lap` 是唯一观察/操作入口。

构建并观察：

```sh
cmake --build build --target libliui_lap_starter
scripts/lap probe --app build/libliui_lap_starter \
    --capture /tmp/lap-starter.png --pretty
```

需要多步 observe → act → observe 时，用：

```sh
scripts/lap run --app build/libliui_lap_starter \
    --socket /tmp/starter.sock --pid-file /tmp/starter.pid --pretty
scripts/lap session --socket /tmp/starter.sock
scripts/lap stop --pid-file /tmp/starter.pid
```
