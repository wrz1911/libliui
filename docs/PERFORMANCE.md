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
base64.encode_1MiB                 iterations=30     1.082 ms/iter
base64.decode_1MiB                 iterations=30     1.143 ms/iter
desktop.jpeg_preview_1280          iterations=10    15.500 ms/iter
desktop.png_preview_1280           iterations=10    12.923 ms/iter
desktop.jpeg_full                  iterations=5     38.367 ms/iter
desktop.png_full                   iterations=2      9.192 ms/iter
image.png_encode_1024              iterations=5     15.227 ms/iter
image.png_decode_1024              iterations=5      6.528 ms/iter
artifact.put_new_1MiB              iterations=1      2.012 ms/iter
artifact.dedup_1MiB                iterations=30     0.058 ms/iter
artifact.read_1MiB                 iterations=10     0.073 ms/iter
```

这组数据用于后续同环境趋势比较，不是 CI 绝对门槛。

## Canvas 路径掩码（GPU stencil，B-583）

`tests/benchmark/canvas_stencil_bench.cpp` 测量 `PathMaskCache` 的路径填充
掩码路径：

- `fill.cache_hit_512`：同一 Path 重复查询，验证缓存命中；
- `fill.gpu_new_path_{128,256,512,1024}`：64 段多边形、新 Path 首次查询，
  包含几何展平、GPU stencil、同步提交、掩码纹理及满缓存下的 `begin_frame`
  淘汰；
- `fill.cpu_fallback_512`：同一几何直接走 CPU 覆盖率栅格化的参考值，
  不包含纹理上传。

运行（需要 Wayland）：

```sh
bash scripts/bench-canvas.sh 4
```

该脚本使用 `bench-local` Release 预设，不绑定 CPU；`4` 为迭代倍率。基准
不会启动真实窗口帧，也不等于应用帧时间。

2026-12-19 基线（Intel Core Ultra 7 270K Plus，Arch Linux，Clang 23.1.7，
Release，`bench-local`，RADV Intel ARL；一次 `bash scripts/bench-canvas.sh 4`）：

```text
fill.cache_hit_512                   iterations=4000     0.001 ms/iter
fill.gpu_new_path_128                iterations=256      0.529 ms/iter
fill.gpu_new_path_256                iterations=256      0.602 ms/iter
fill.gpu_new_path_512                iterations=256      3.102 ms/iter
fill.gpu_new_path_1024               iterations=128     14.251 ms/iter
fill.cpu_fallback_512                iterations=32       6.381 ms/iter
```

缓存命中是微秒级；首次生成的成本随掩码面积增长，1024×1024 路径约
14ms。这个数字值得在真实应用出现“每帧新路径”时继续观察，但当前没有
真实帧数据证明常见界面受影响，因此不先做异步化或资源池化。基准数字
不是 CI 阈值，需在同一环境用同一命令比较趋势。

B-583 是加入内容键之前的初始基准；B-584 后基准新增重建 Path 指标，当前
输出见下一节。

## Canvas 路径掩码（内容键，B-584）

B-584 把 `PathMaskCache` 的键从 Path 对象身份改为 authored 几何签名，
使每帧重建 Path 的 Canvas 场景也能复用掩码；缓存仍在 `begin_frame` 淘汰，
但改为按最近使用顺序。基准新增：

- `fill.recreated_path_hit_512`：每次重新构造相同几何的 Path 对象后查询；
- `fill.gpu_new_path_*` 仍使用彼此不同的几何，代表真正的新掩码生成。

2026-12-19 同机、同命令 `bash scripts/bench-canvas.sh 4` 的 7 次运行中位数
（有一次系统调度抖动使所有指标明显偏慢；趋势比绝对值重要）：

```text
fill.cache_hit_512                   iterations=4000     0.001 ms/iter
fill.gpu_new_path_128                iterations=256      0.260 ms/iter
fill.gpu_new_path_256                iterations=256      0.884 ms/iter
fill.gpu_new_path_512                iterations=256      1.479 ms/iter
fill.gpu_new_path_1024               iterations=128      3.254 ms/iter
fill.recreated_path_hit_512          iterations=4000     0.002 ms/iter
fill.cpu_fallback_512                iterations=32       1.233 ms/iter
```

缓存键和淘汰顺序改变后，真正的新路径成本仍是主要成本；重建相同几何的
Path 从原先的首次生成路径变成微秒级命中。基准不覆盖真实窗口帧和合成器
调度，不作为 CI 阈值。

## 文本 BuiltLayout 缓存（B-594，未纳入自动基准）

`text_layout.cpp` 内部按 Fonts 实例 ID、完整文本、run 样式/装饰/tag、
fallback 与 max_width 缓存 BuiltLayout（线程局部 16 项 LRU）；窗口每帧
重建 Painter 仍能复用，布局只保存 glyph 身份/位置，不保存 atlas UV。
该改动不改变公共 ABI。当前没有独立文本布局基准，正确性由
`core.cpp_application`（同一 run 命中、宽度变化不误命中）、
`core.canvas_core_offscreen` 与 `core.canvas_wayland` 覆盖；真实窗口帧
基准仍列在 Canvas P4 待办中。

2026-12-19 本机 Debug 构建的一次临时 `text_context` 探针（240 段重复
文本、2000 次测量；改变 tag 强制未命中）：同键命中约 18.8 µs/iter，强制
未命中约 4.9 ms/iter。该探针未提交，仅用于确认缓存路径确实生效，不是 CI
阈值或正式基线。

## CanvasAgency 每帧同步（真实窗口回调，B-607）

`tests/benchmark/canvas_agency_bench.cpp` 在真实 Wayland `Window` 的
`callbacks.frame` 中每帧调用一次 `libliui_canvas_agency_sync`，并统计：

- `sync_median_ms` / `sync_p95_ms`：只测同步调用本身的 CPU 时间；
- `frame_interval_median_ms`：相邻帧回调起点的间隔，作为调度观察；
- `world_seq_delta`：测量期间 World 序号是否前进。

运行：

```sh
bash scripts/bench-canvas-agency.sh 0 16 64 256 1024 2048
```

2026-12-20，本机 Release `bench-local`、RADV Intel ARL，10 帧预热 + 90 帧
测量（`world_seq_delta` 均为 0）：

```text
objects=0     sync_median_ms=0.0070  sync_p95_ms=0.0178
objects=16    sync_median_ms=0.0161  sync_p95_ms=0.0439
objects=64    sync_median_ms=0.0456  sync_p95_ms=0.1021
objects=256   sync_median_ms=0.1648  sync_p95_ms=0.1993
objects=1024  sync_median_ms=0.6544  sync_p95_ms=0.6805
objects=2048  sync_median_ms=1.3890  sync_p95_ms=1.4403
```

同一组对象若每帧没有内容变化，`world_seq_delta=0`；这说明同步没有制造
假事件。此前 `World::set_node` 每次线性扫描节点，节点插入后的维护成本近似
平方增长。改为内部节点索引后，同一主机、45 帧测量的 1024/2048 对象同步
从 1.921/4.794 ms 降到 0.666/1.424 ms；该索引不改变公开 C ABI 或 World
语义。

测量口径提醒：[Vulkan Swapchain Present Timing](https://docs.vulkan.org/samples/latest/samples/api/swapchain_present_timing/README.html)
与 [Wayland frame-pacing 示例](https://github.com/PetarKirov/sparkles/blob/main/docs/research/window-system-integration/os-apis/wayland/examples/f04-frame-pacing/app.d#L1)
都表明 `wl_surface.frame` 的完成时间是合成器给的 pacing 信号，不等于渲染
完成或 GPU 耗时；FIFO 还会把低于刷新周期的成本隐藏掉。因此上面的
`frame_interval_median_ms` 只能作调度参考，不能拿它代替路径/GPU 绘制基准。
真实窗口的路径填充 GPU 成本仍需时间戳查询、present timing 或单独受控的
GPU 测量；现有 `canvas_stencil_bench` 和本基准都只覆盖各自的一侧。

## 真实窗口 Canvas 路径记录（B-612）

`tests/benchmark/window_canvas_bench.cpp` 在真实 Wayland `Window` 中画 960x600
的路径场景，比较三种方式：

- `reuse`：Path 对象在窗口启动前创建并反复绘制；
- `recreate`：每帧创建相同几何的 Path 并绘制；
- `new`：每帧创建不同几何的 Path 并绘制。

统计 `record_median_ms` / `record_p95_ms`（`callbacks.frame` 内 Path 创建与
绘制调用的 CPU 时间，含同步路径掩码生成）和 `interval_median_ms`（帧回调
起点间隔，仅作调度观察）。

运行：

```sh
bash scripts/bench-window-canvas.sh
# 或直接指定规模：
taskset -c 2 build-bench-local/tests/benchmark/libliui_window_canvas_bench new 64 30
```

2026-12-20，Release `bench-local`、RADV Intel ARL、960x600、5 帧预热 +
30 帧测量、64 条路径（一次运行）：

```text
mode      record_median_ms  record_p95_ms  interval_median_ms
reuse           0.0343          0.0597            2.5311
recreate        0.0565          0.1126            2.4245
new            20.8228         35.3004           23.1689
```

相同几何即使每帧新建 Path 也走内容键掩码缓存，成本与复用对象同量级；真新
几何的同步掩码生成成为主要成本，真实窗口的帧间隔也随之上升。这证明 P4 中
“每帧新几何”确实值得继续优化，但本次只建立测量，不改渲染架构。

测量边界：`Window::capture_next` 的逐帧读回不适合作为成本指标；本机即使
0 条 Path 也观察到约 323 ms/帧的读回/呈现节拍，远大于路径成本。因此本基准
不提供 capture-synchronized 数值；真实 GPU path cost 仍由
`canvas_stencil_bench` 的受控微基准补充，逐帧 capture 口径不纳入。

## LAP observe 的 JSON 快照（B-608）

`tests/benchmark/agency_observe_bench.cpp` 用公开 C ABI 创建一个 headless
World（一个 root + N 个扁平子节点），重复调用
`libliui_agency_world_snapshot_json`，统计 JSON 构建/序列化时间和输出大小。
它只覆盖 CPU 的 observe 路径，不包含 socket 传输、JSON-RPC 包装或客户端
解析。

运行：

```sh
cmake --preset bench-local
cmake --build --preset bench-local --target libliui_agency_observe_bench
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50
```

2026-12-20，Release `bench-local`、绑定 CPU 2、预热 3 次、测量 50 次；
同一二进制在前/后实现上的中位数（3 次重复运行稳定在个位数百分比内）：

```text
nodes  before_ms  after_ms  JSON bytes
65       0.261     0.261       20,134
257      1.062     1.029       80,183
1025     4.769     4.258      321,264
2049    10.712     8.451      646,128
```

根因是 `World::snapshot` 为每个节点调用的 `children_json` 又扫描全部节点，
构造 children 的成本随节点数近似平方增长。现在每次快照先线性建立
`parent -> children ids` 映射；删除该辅助方法后，输出顺序和字段不变。
大节点的剩余时间主要是 `node_json` 与 JSON 序列化（1025 节点约 321KB），
不是扫描 children；因此下一步若继续优化，应该测 `node_json`/序列化缓存与
`time.control replay` 的重建路径，而不是继续改 children 查找。

## LAP time.control replay（B-609）

`tests/benchmark/agency_replay_bench.cpp` 通过公开 Session 的
`handle_json` 调用 `time.control replay`。它从 `from_seq = world.seq()`、
`limit = 1` 开始，只返回最后一个事件，但 `snapshot_at(last_seq)` 仍会重放
整个事件日志；这样测得的是历史重建 + 快照 JSON，而不是事件列表本身。

运行：

```sh
cmake --preset bench-local
cmake --build --preset bench-local --target libliui_agency_replay_bench
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_replay_bench 1024 2000 10
```

2026-12-20，Release `bench-local`、绑定 CPU 2、预热 3 次、测量 10 次，
公开 `session.handle_json` 路径（含响应字符串复制，不含 socket 传输）：

```text
nodes  updates  events   before_ms  after_ms
65     2000     2065      1.534      1.561
257    2000     2257      2.515      2.450
1025   2000     3025      7.185      6.082
1025   8000     9025     10.821      9.926
```

`snapshot_at` 的事件回放原先对每个 node/command 事件线性查找目标，现改为
局部节点/命令索引；删除后维护移位索引。1025 节点的纯 observe 快照约
4.26ms，所以回放还剩约 1.8–5.7ms 的 node_from_json/重建成本；8000 次更新
时这一成本仍会增长。下一步若要继续，应测事件 payload 解析和快照 JSON 缓存，
而不是重复优化已经索引化的查找。
