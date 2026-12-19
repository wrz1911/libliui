# 性能基线

性能数字不是跨机器常数；这里记录用途、环境和一次可复现的运行，仅用于
发现退化方向和确认优化目标，不用作 CI 的绝对门槛。

## 覆盖范围

`tests/media/bench.cpp` 测量纯 CPU、无 GPU/字体测量依赖的路径：

- M3U 512 条解析/格式化；
- LRC 512 行解析；
- OAuth token JSON 解析；
- 512 个布局项的 flow layout；
- player 256 条队列装载；
- library 256 条搜索；
- headless `Application` 创建。

不覆盖：Vulkan 提交/呈现、文本 shaping/栅格化、Wayland compositor 调度、
PipeWire 音频回调或真实窗口帧时间；这些需要 KWin/GPU 集成环境。

## 运行

```sh
bash scripts/bench.sh 200
```

## 基线（2026-12-17）

- 主机：Intel Core Ultra 7 270K Plus，24 逻辑核
- 构建：Arch Linux，Clang 23.1.7，CMake 4.5.1，`bench` Release 预设
- 单线程测量；`scripts/bench.sh` 在有 `taskset` 时绑定 CPU 0
- 命令：`bash scripts/bench.sh 200`

```text
playlist.parse           iterations=200   0.150 ms/iter
playlist.format          iterations=200   0.173 ms/iter
lyrics.parse             iterations=200   68.816 us/iter
oauth.token_from_json    iterations=200   0.342 us/iter
layout.flow_512          iterations=200   14.251 us/iter
player.set_queue_256     iterations=200   18.782 us/iter
library.search_256       iterations=200   16.902 us/iter
application.create_headless iterations=200   2.141 us/iter
```

数据来自 Release `bench` 预设；同一机器上未绑核时曾观察到明显的调度/频率
抖动，因此脚本默认 `taskset -c 0`。重点看同一环境前后变化的趋势，而不是
绝对数值。

## 景的文本布局与交互（B-446/B-447，未纳入 `bench`）

这组测量需要真实 Wayland 合成器、KWin 最大化和一份较大的会话数据，因此
不放进自动基准。2026-12-18 在本机用隔离的状态副本测得（Intel Core Ultra 7
270K Plus，Arch Linux，Debug 构建，`taskset -c 2`；CPU 频率会波动）：

- 优化前，494 条事件会话（约 527KB 文本）在最大化时会触发秒级重排；
- B-446 后，最大化相关布局约 2.6s→0.36s（Debug）/约 0.2s（Release），
  左键拖选帧约 80ms→9ms；
- B-447 后，从顶部最大化首帧约 28ms，随后后台按 2ms/帧预算补完 87 个对话
  与 383 个系统条目；视口在对话较深位置时首帧约 182ms，因为视口以上条目
  仍需同步测量，彻底改善由 B2 的滚动锚定式局部重排接续；
- B2（2026-12-18）：`DocumentFlow` 新增锚定更新和局部可见测量，景在宽度
  变化时从视口顶部条目开始测量；headless `ui.document_flow` 验证深视口不
  再测量锚点上方条目，后台补测按高度差调整 scroll 以保持视口位置；尚未在
  真实大会话上重新记录端到端首帧计时；
- 以上交互计时使用临时日志测得，日志已移除；这些数字用于观察退化方向，
  不是 CI 门槛。

## 本地优化基准（2026-12-19）

`tests/benchmark/local_opt_bench.cpp` 覆盖非 UI 底层中最近优化的路径：

- base64 1MiB 编码/解码；
- `libliui_desktop` 2560x1440 合成帧的 JPEG/PNG 预览与完整编码；
- `libliui_image` 1024x1024 PNG 编解码；
- `SessionStore` 1MiB 文本 artifact 的首次写入、去重查询和读取。

运行：

```sh
bash scripts/bench-local.sh
```

`scripts/bench-local.sh` 使用 `bench-local` Release 预设（Jing + image），
在有 `taskset` 时绑定 CPU 0。基准使用合成数据；PNG/JPEG 时间会随图像
内容变化，不能直接外推到真实截图或最终交付图片。

2026-12-19 基线（Intel Core Ultra 7 270K Plus，Arch Linux，Clang 23.1.7，
Release，`taskset -c 0`，一次运行）：

```text
base64.encode_1MiB                 iterations=30     1.095 ms/iter
base64.decode_1MiB                 iterations=30     1.143 ms/iter
desktop.jpeg_preview_1280          iterations=10    15.522 ms/iter
desktop.png_preview_1280           iterations=10    12.929 ms/iter
desktop.jpeg_full                  iterations=5     38.469 ms/iter
desktop.png_full                   iterations=2    129.913 ms/iter
image.png_encode_1024              iterations=5     47.279 ms/iter
image.png_decode_1024              iterations=5     15.466 ms/iter
artifact.put_new_1MiB              iterations=1      2.025 ms/iter
artifact.dedup_1MiB                iterations=30     0.058 ms/iter
artifact.read_1MiB                 iterations=10     0.074 ms/iter
```

这组数据用于后续同环境趋势比较，不是 CI 绝对门槛。
