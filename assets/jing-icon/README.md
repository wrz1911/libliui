# 景的图标（libliui-jing）

这里存放景（`libliui_jing`）的桌面图标 PNG，全部由公开的 libliui Canvas
API 绘制，不依赖外部矢量/位图工具：

- 绘制程序：`examples/jing-icon/main.cpp`（构建目标 `libliui_jing_icon`）。
  它在一个真实的 Wayland 窗口帧回调里把图标按归一化坐标画出来，
  `Window::capture_next` 回读窗口帧，`libliui_desktop_encode_bgra8` 编码
  PNG；同一次绘制同时验证了 Canvas 路径、渐变、模糊滤镜、窗口捕获与
  PNG 导出这条公共链路。
- 图案：夜水色的圆角窗形底（纵向渐变 + 暖色火光径向晕），内嵌一圈
  细窗框；中间是离卦 ☲（外阳、中虚、外阳）以金到橙红的火色渐变和柔光
  绘出；底部一条坎水线，作为“离火烧出的真实投影”下面的地基。
- 尺寸：16 / 22 / 24 / 32 / 48 / 64 / 96 / 128 / 256 / 512。

重新生成（需要 Wayland 会话与已构建的 `libliui_jing_icon`）：

```sh
cmake --build build --target libliui_jing_icon
scripts/render-jing-icons.sh
```

安装到用户图标主题（`$XDG_DATA_HOME/icons/hicolor/<N>x<N>/apps/libliui-jing.png`），
让 `.desktop` 的 `Icon=libliui-jing`、Wayland toplevel 图标名和托盘
`IconName` 都解析到同一套图标：

```sh
scripts/install-jing-icon.sh
```

景窗口创建时会调用 `Window::set_icon_name("libliui-jing")`，托盘保留
内嵌的 64/32/22 像素回退（同样来自这套 PNG），因此即使没有安装图标主题，
托盘图标也仍然是完整的景图标。
