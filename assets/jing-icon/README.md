# 景的图标与托盘图标（libliui-jing）

这里存放景（`libliui_jing`）的桌面图标与专用托盘图标 PNG，全部由公开 libliui
Canvas API 矢量绘制，不依赖外部矢量或位图工具：

- **绘制工具**：`tools/jing-icon/main.cpp`（构建目标 `libliui_jing_icon`）。
  在透明 Wayland 窗口的 Canvas 里用 Path、多色标渐变、裁剪与 `EVEN_ODD`
  填充画矢量图形，`Window::capture_next` 回读真实预乘 alpha 像素，在预乘
  空间按面积加权降采样后用 `libliui_desktop_encode_bgra8` 导出 straight-alpha
  PNG（不手算 SDF 反推透明角）。
- **设计语言：「墨渊 · 青瓷 · 框景成象」**：
  - 「景」上“日”下“京”，哲学上是「离火烧出的真实投影」；园林里「框景」是借
    一扇门框住远山落日，框中即是景。
  - **青瓷圆环**（器、窗、世界，外明中虚）包裹**暖金霞光天空与青绿远山弧线**
    （日光、离火之景）。外环与远山同为青瓷色、内外呼应，暖金与青玉冷暖相映，
    与景界面「墨渊 · 青瓷」主题（bg `#10151A`、accent `#53BFB3`）同源。
- **两类资产**：
  - `libliui-jing-<N>.png`（16/22/24/32/48/64/96/128/256/512）：带墨渊色圆角
    底座的应用图标，供 `.desktop`（`Icon=libliui-jing`）、hicolor 图标主题与
    窗口 `set_icon_name("libliui-jing")` 使用；
  - `libliui-jing-tray-<N>.png`（22/32/64）：无底砖的专用托盘图标，环壁稍厚、
    符号占满画布，避免深底砖在深色托盘面板上显小、发闷；在
    `examples/jing/app_ui_common.cpp` 中经 `#embed` 内嵌解码后作为托盘的
    `IconPixmap` 提供。

重新生成（在私有或真实 Wayland 会话中）：

```sh
cmake --build build-jing-release --target libliui_jing_icon
scripts/render-jing-icons.sh
```

安装到用户图标主题（`$XDG_DATA_HOME/icons/hicolor/<N>x<N>/apps/libliui-jing.png`
对应 `libliui-jing.png`）：

```sh
scripts/install-jing-icon.sh
```
