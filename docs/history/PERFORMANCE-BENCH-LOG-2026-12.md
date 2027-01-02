# 性能基准历史记录归档（2026-12）

> 归档说明（2027-01-02）：本文是原 `docs/PERFORMANCE.md` 的完整历史快照，包含 2026-12-17 至 2026-12-25 期间各批次（B-446 至 B-811）的单次性能测量数据与多轮优化排查记录。
> 仅作历史对照与溯源，当前性能基准运行入口与基线约束见原位 [`PERFORMANCE.md`](../PERFORMANCE.md)。内部相对链接已按归档位置重算。

---
# 性能基线

性能数字不是跨机器常数；这里记录用途、环境和一次可复现的运行，仅用于
发现退化方向和确认优化目标，不用作 CI 的绝对门槛。

## B-811：真实窗口帧与掩码尾延迟（2026-12-25）

环境：当前 KWin/Wayland、Intel ARL/Mesa，64 条 rounded-rect Path、60 个记录帧、
5 个 warmup 帧。以下是单次主机的诊断数据，不是跨机器 CI 门槛。

| 模式 | CPU record median/p95 ms | draw GPU median/p95 ms | stencil GPU median/p95 ms | present median/p95 ms | frame interval median/p95 ms |
|---|---:|---:|---:|---:|---:|
| reuse | 0.0344 / 0.1321 | 1.2551 / 2.7422 | 无新掩码样本 | 9.1044 / 13.8219 | 4.7080 / 9.6063 |
| recreate | 0.0531 / 0.1539 | 1.2520 / 2.8659 | 无新掩码样本 | 9.1143 / 13.9660 | 4.6961 / 9.6850 |
| new | 1.1087 / 1.5572 | 1.4853 / 2.8837 | 1.6695 / 3.8047 | 7.4871 / 11.6589 | 9.4591 / 14.4685 |

这些阶段分别测量 CPU 记录、最终 draw、queued stencil mask、compositor present
和调度间隔，**不能相加伪造成一个精确总帧时间**。`new` 的 57 个 stencil 样本
证明真实窗口 GPU timing 不再只有最终 draw 或只有 stencil 单阶段中位数。

同次 stencil 微基准：cache hit 约 0；重建同几何命中 0.002 ms/iter；新路径
128/256/512/1024 分段为 0.581/0.590/3.477/6.719 ms/iter，对应 GPU median
0.068/0.102/0.223/0.690 ms；CPU fallback 512 为 1.853 ms/iter。

**决定**：当前 64 新几何负载的 p95 没有给出异步/批量重写的帧预算依据，继续
使用同步掩码与既有批量 flush。若真实消费者给出更短帧预算，且复现场景显示新几何
同步生成或 p95 成为主导，再评估临时资源复用、批量或异步生成。高分段 1024 的
6.719 ms/iter 是重开预警，不是当前 64 路径负载的失败结论。

复现：

```sh
LIBLIUI_WINDOW_BENCH_FRAMES=60 LIBLIUI_CI_JOBS=4 \
  bash scripts/bench-window-canvas.sh
LIBLIUI_CI_JOBS=4 bash scripts/bench-canvas.sh
```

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

测量边界：早期 `Window::capture_next` 的逐帧读回在本机即使 0 条 Path 也观察
到约 323 ms/帧的读回/呈现节拍，远大于路径成本，因此不能用它作为路径成本
指标。B-764 增加了异步路径（`capture_next_async`）并补了受控 capture
基准；见下文“真实窗口 Canvas P1 复测”。真实 GPU path cost 仍由
`canvas_stencil_bench` 的受控微基准补充，早期 323ms 观测不作为优化后口径。

## 真实窗口路径掩码批量提交（B-641）

B-612 的 64 条新几何路径约为 20.8ms，主要来自每个新 `PathMask` 内一次
`vkQueueSubmit` + `vkWaitForFences`。现在 `Renderer::queue_stencil_mask()`
只创建输出纹理和临时资源并排队，`flush_stencil_masks()` 在
`Renderer::draw` / `render_offscreen_color` 开头把所有 pending mask 录进
一个 command buffer，提交一次、等待一次；`PathMaskCache` 的生产路径改为
queue + flush。旧同步 `render_stencil_mask` 保留给内部诊断，不在生产路径。

同一真实窗口基准（Release `bench-local`、绑定 CPU 2、RADV Intel ARL、
960x600、5 帧预热 + 30 帧、64 条路径）：

```text
mode  record_median_ms (3 runs)       interval_median_ms (3 runs)
new   1.1030 / 1.1708 / 1.1605        9.6206 / 9.8939 / 11.2070
```

B-612 原始值：`record=20.8228ms`、`interval=23.1689ms`。这里不能把
20.8→1.1ms 当作同一口径的 CPU 降幅：掩码 GPU 等待已经移出 frame
callback，`record_median_ms` 不再包含它；帧间隔也仍只能是调度观察，不是
GPU timestamp。结构上的变化是每帧/每次 draw 一次等待，而非每个掩码一次
等待；掩码本身的 GPU 工作仍在 draw 开始前完成，生产路径仍不是异步生成。

内部 `libliui_canvas_stencil_bench` 也改为 `queue + flush`，避免只测入队；
本机 scale=4 下 512/1024 新路径约 0.953/3.170 ms/iter（只作趋势参考，
与历史环境数值不做直接跨版本比较）。

## 路径掩码 GPU timestamp（B-643）

`Renderer` 现在可选用 Vulkan timestamp query 测批量掩码的 GPU 时间：
`set_gpu_timing_enabled(true)` 后在 `flush_stencil_masks()` 的同一个
command buffer 内写 `TOP_OF_PIPE`/`BOTTOM_OF_PIPE` 两个时间戳，等待 fence
后读取 `vkGetQueryPoolResults()`；`last_stencil_gpu_ms()` 返回该批次的
设备时间。默认关闭，不写时间戳、不改变绘制；没有 timestamp 支持的队列
或查询池创建失败时返回空。

`libliui_canvas_stencil_bench` 输出 GPU 中位数（Release `bench-local`、
绑定 CPU 2、RADV Intel ARL、scale=4、一次运行）：

```text
metric                   CPU ms/iter   GPU median ms
fill.gpu_new_path_128       0.290          0.067
fill.gpu_new_path_256       0.386          0.102
fill.gpu_new_path_512       0.993          0.222
fill.gpu_new_path_1024      3.186          0.684
```

CPU 列包含几何展平、临时资源创建、提交/等待和输出纹理创建；GPU 列只包含
该 batch 的命令执行区间，不含 Python/JSON、LAP、窗口呈现或逐帧 present
timing。所有路径仍都是同步完成；这个测量只补齐“掩码 GPU 时间”口径，不等于
完整帧 GPU 成本或 present timing。

## 真实窗口主 draw 与掩码的 GPU 时间（B-644）

`Renderer` 的每个窗口 slot 现在可选创建自己的 timestamp query pool，
`draw()` 在主命令缓冲写 `TOP_OF_PIPE`/`BOTTOM_OF_PIPE` 两个时间戳，槽位下次
复用并等待旧 fence 后读取为 `last_draw_gpu_ms()`。`window_canvas_bench`
通过内部 renderer 读取 `last_draw_gpu_ms()` 与 `last_stencil_gpu_ms()`，把
主 draw 和掩码 batch 分开报告（采集滞后旧帧，脚本只取预热后的 27 个样本）。

Release `bench-local`、绑定 CPU 2、64 条路径、960x600、30 帧：

```text
mode   draw_gpu_median_ms   stencil_gpu_median_ms
reuse          1.8730                0（无新掩码）
new            2.0872                1.8635     （另两次 draw/stencil：2.2522/1.9835、2.0168/1.8045）
```

主 draw 与掩码 batch 是两次 queue submission，这里给出分项而不是单次
“完整帧 GPU”时间；new 模式可把两项约 3.9–4.2ms 当作该场景的 GPU 组成
参考，但不能把它当成一次测量。`vkQueuePresentKHR` 的呈现完成与
`capture_next`/`capture_next_async` 的读回不在本分项口径内；合成器 present
timing 见 B-645，受控 capture 基准见 B-764。

## 真实窗口 present timing（B-645）

Wayland `wp_presentation` 已绑定为内部诊断：`prepare_present` 在提交前创建
`wp_presentation_feedback`，用 `wp_presentation.clock_id` 指定的时钟记录
请求时间；收到 `presented` 事件后计算
`present_timestamp - request_timestamp`，`last_present_latency_ms()` 返回
最近一次延迟。`discarded` 和 Window 析构会销毁未完成的 feedback。

`window_canvas_bench` 在预热后收集 27 个 present 样本（Release
`bench-local`、绑定 CPU 2、64 条路径、30 帧、两次运行）：

```text
mode   present_latency_median_ms
reuse          8.9466 / 8.9933
new            7.7091 / 7.9227
```

这个值从**请求 present feedback（`vkQueueSubmit2` 之后、`vkQueuePresentKHR`
之前）到 compositor 报告 `presented`**，包含 present 排队、合成等待和
呈现完成；不包含更早的 frame callback/GPU draw，也不是 GPU timestamp。
合成器不支持 `wp_presentation` 时没有样本。它补上了 present timing 的
可重复测量口径，但不能与主 draw 或 mask batch GPU 时间直接拼接成单次
完整帧。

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

## World 快照公开 C ABI 复用序列化缓存（B-631）

`libliui_agency_world_snapshot_json` 之前直接调用按值返回的
`World::snapshot()`，再对整棵 JSON 树做 `dump()`；即使 World 自上次以来
没有任何变化，也会重新深拷贝 321KB/646KB 的树。现在改用内部已有的
`snapshot_dump()` 缓存，返回字节不变，LAP raw snapshot、公开 C ABI 和
AT-SPI 共用同一条预序列化路径。

使用 `libliui_agency_observe_bench`（Release `bench-local`、绑定 CPU 2、3 次
预热、50 次，2026-12-20）：

```text
mode                         nodes  median_ms  p95_ms  JSON bytes
unchanged（优化前）           1025    4.2605    4.2793   321264
unchanged（缓存命中）         1025    0.0039    0.0039   321264
mutate（每次改变 node-0）     1025    4.0494    4.1683   321269
unchanged（缓存命中）         2049    0.0071    0.0071   646128
mutate（每次改变 node-0）     2049    8.0640    8.3349   646133
```

这里的 `unchanged` 是完整缓存命中后的字符串分配/拷贝成本；`mutate` 每次
改变一个节点名称以强制失效，仍主要花在 `node_json` 与 JSON `dump()` 上，
不是本轮的优化对象。基准命令支持第三个参数 `mutate` 或 `time`：

```sh
taskset -c 2 build-bench-local/tests/benchmark/libliui_agency_observe_bench 1024 50 mutate
```

## World 节点 JSON 缓存（B-632）

快照失效后 `snapshot_cached()` 仍会重建整棵 JSON 树；其中每个节点的
`node_json`（字符串、bounds、state、actions、extensions 等）是最固定的
部分。现在 World 在内部按 node id 缓存 `node_json` 结果：`set_node` 只使
被改节点的缓存失效，`remove_node` 删除对应项，`snapshot_at` 的历史重建
仍直接调用 `node_json`，避免误用当前节点缓存。

`mutate` 基准每次只改一个节点，因此能直接看到该缓存的收益（Release
`bench-local`、绑定 CPU 2、50 次）：

```text
nodes  before_ms  after_ms
1025     4.0494    3.0300
2049     8.0640    6.0942
```

剩余时间仍是复制全部节点 JSON、拼 children 与整树 `dump()`；缓存只在
World 内保存一份当前节点 JSON，随节点增删同步，不改变公开 ABI。

## 真实窗口静态资源重建（B-635）

`tests/benchmark/window_resource_bench.cpp` 在真实 Wayland 960x600 窗口中
画 8 个圆角面板，比较 `Gradient`/`Image` 跨帧复用与每帧重建。每个模式
只记录 frame callback 内资源创建与绘制的 CPU 时间；预热 5 帧，不把帧
间隔当作 GPU 成本。

2026-12-20，Release `bench-local`、绑定 CPU 2、每次 30 帧：

```text
mode                 panels  median_ms  p95_ms
gradient-reuse            8     0.0049  0.0241
gradient-recreate         8     0.0768  0.1042
image-reuse               8     0.0062  0.0324
image-recreate            8     0.0168  0.0719
```

运行：

```sh
bash scripts/bench-window-resources.sh
# 或：
taskset -c 2 build-bench-local/tests/benchmark/libliui_window_resource_bench image-recreate 8 30
```

8 面板、92x64 图片、无 mipmap 的负载下，每帧重建比复用多约 0.072ms
（Gradient）和 0.011ms（Image）；它们远小于“64 条路径每帧新几何”的
约 20.8ms。结论是：静态资源跨帧缓存仍有必要，但当前不是主导成本；更大
图片、mipmap、更多资源或每形状单独创建需要另测，不能外推。

重复 3 次的同规模结果中位数约为 0.0054/0.0775/0.0079/0.0186ms（依次为
gradient-reuse/recreate、image-reuse/recreate），与上表同量级；紧跟构建后
的首次运行曾观察到 gradient-recreate 0.25ms、image-recreate 0.084ms 的
上探，说明 GPU 上传/调度有波动。这里只按量级判断，不作为阈值。

## World 快照时间推进缓存（B-636）

`World::snapshot_cached()` 的键原来包含 `time_ms`：live World 每帧推进时间
时，即使节点与命令没有变化，也会重建整棵 `seq/time/mode/nodes/commands`
树。现在若 `seq` 与 `include_host_only` 未变，只更新缓存顶层的 `time` 字段
并复用节点/children/命令树；`snapshot_dump` 仍会因时间变化重新序列化。

`agency_observe_bench` 新增第三参数 `time`，每次测量前推进 1ms（不变量节点、
不改变 seq），Release `bench-local`、绑定 CPU 2、50 次：

```text
mode          nodes  before_ms  after_ms
time          1025     2.9144    1.1773
time          2049     5.8951    2.3812
```

剩余成本主要是 321KB/646KB JSON 的 `dump()` 与返回字符串；`node_json` 与
children 不再因单纯时间推进而重建。节点变化路径仍走 `mutate` 缓存失效。

## World 快照时间字段增量序列化（B-637）

时间推进的树更新已经避免重建节点，但 `snapshot_dump()` 仍会重新 `dump()`
整棵快照。现在完整序列化时记录顶层 `"time":` 字段的字节区间；同一
`seq`/host_only 下只有时间变化时，只计算新的 `Json(time_ms_).dump()` 并替换
该区间，保留其余 321KB/646KB 字符串。时间字段长度变化时同步更新区间；
`seq`、host_only 或节点/命令变化仍完整重建，`snapshot_at` 不参与该缓存。

同一 `agency_observe_bench` 的 `time` 模式（Release `bench-local`、绑定 CPU 2、
50 次）：

```text
mode   nodes  before_ms  after_ms
time   1025     1.1773    0.0037
time   2049     2.3812    0.0081
```

现在时间-only 成本接近缓存字符串分配/拷贝；节点变化 `mutate` 仍约
3.02ms（1025 节点）。raw/tree 快照在 `step(5.0)` 与 `step(7.0)` 后的字节
一致性由 `core.agency_world` 覆盖。


## UI 栈自下而上的排查（2026-12-20，景）

背景：景窗口在大会话（本机状态库 6839 条事件、其中 conversation 55 条可见
   条目含 159 条 `process` 思考文本约 2.15MB、system 视图 1274 条）下，回合
   进行中主线程 CPU 约 34–48%（`build/` 为 Debug 构建；空状态的干净实例
   idle 为 0%）。用 gdb 采样主线程栈，命中全部落在
   `libliui_ui_document_flow_update` / `measure_flow` →
   `DocumentHitTester::measure` → `libliui_core_text_context_measure` →
   `cached_layout` → `build_layout` → `wrap_paragraph` → `build_line` →
   （`bidi::analyze_line` 或 `hb_shape_full`）。

### 来源（history）

`libliui` 的 UI 栈来自 Lyren（弦间，huxint，MIT）。`src/ui` 的即时模式
`Ui`/控件/Painter、`src/wl`、`src/gfx`、`src/text`、`src/core` 的兼容层都是
从 Lyren 固定提交 `f1760fbb` 提取的（见 `docs/PROVENANCE.md`、
`src/core/detail/LYREN-EXTRACT.md`）。**但** `src/core/text_layout.cpp`
（1380 行，bidi/span/换行/grapheme/布局缓存）和 `DocumentFlow` 是 libliui
自己新写的，不在 Lyren 里；Lyren 的 painter 直接用 `shaper_.shape()`（带
缓存）绘制文本，没有 bidi 段落分析。因此下面多数开销来自 libliui 新写的
文档文本层与景的文档缓存，而不是 Lyren 的原始代码。

### 发现

1. **构建类型**：`CMakePresets.json` 里所有 preset（含 `jing`）都是
   `Debug`，桌面入口 `Exec=build/libliui_jing` 也是 Debug 二进制。所有
   UI/文本/布局路径都未优化（-O0、断言、无内联）。
   本次新增 `jing-release` configure/build preset（`build-jing-release`，
   Release + Clang；CMakeLists 已全局加 `-march=x86-64-v3`，Release 默认
   `-O3 -DNDEBUG`，即全线基准的 `-O3 x86-64-v3`）。同一份大状态库的
   Release 实例 idle 主线程 CPU 为 0%。
   `scripts/install-jing-desktop.sh` 现在优先选 `build-jing-release/libliui_jing`
   写入桌面入口（Debug 构建留给测试/开发），重启后桌面会话即跑优化版。
2. **每行都跑 FriBidi 且分配 8 个临时向量**（`bidi::analyze_line`，
   `src/core/detail/text/bidi.cpp`）：`build_line` 对每一行调用它（
   `Shaper::shape` 也调用），即使文本是纯 ASCII/CJK。每行、每次测量都要
   做 `utf8` 解码 + 类型/括号/级别/视觉序等 5 个向量 + 多次 `fribidi_*`。
   本次加 `bidi::has_bidi_content()`（只看 RTL 字母、bidi 控制符、呈现
   形式区）快速扫描：纯 LTR 段落直接走单 run 布局，完全跳过 FriBidi 和
   那些向量；`Shaper::shape` 同样先判断再分析。
3. **`Painter::shape_directed` 不走字形缓存**（`painter.hpp`）：
   `text_layout` 的 `Group` 用 `shape_directed` 排版，每次重新 HarfBuzz
   shaping 并复制 `Shaped`。本次把纯 LTR 分组的 shaping 切到
   `painter.shape()`（`Shaper` 按 (text, features, face) 缓存的路径），
   仅真正含 bidi 内容或 RTL 的段仍走 `shape_directed`。
4. **布局缓存命中率几乎为 0**（`text_layout.cpp` `cached_layout`）：
   `thread_local std::vector<LayoutCacheEntry>` 上限 **16 条**，键是
   `make_layout_cache_key()` 每次把整段文本和样式序列化复制成一个新的
   `std::string`，再线性比较 16 个整键。景的文档视图按"一行一个
   `DocumentBlock`"构建（`add_display_text`），一个视图的块数远超 16，每帧
   都是未命中 → 重新 `build_layout`。另外键中包含 `max_width`，宽度不变时
   才可能命中。仍未改（见"后续"）。
5. **存在 live 条目时每次条目追加都重置整个会话视图**
   （`examples/jing/main.cpp` `EntryViewCache::update`）：`reset` 条件里
   有 `live_count_changed` 与 `store_entries_changed && (old_live_present ||
   new_live_present)` —— 流式回合中每次追加事件（工具输出、思考文本等）
   都会 `clear()` 再 `flow->update(entry_count)`，而 `flow->update` 在
   `entry_count > old_count` 时对**全部**被清掉的条目同步重测（gdb 探针看到
   `update: old_entry=0 -> new_entry=55` 反复出现）。这就是回合中 CPU
   34–48% 的直接来源。
   本次改为：`reset` 只保留会话/频道/宽度/条目数回退这些结构性变化；
   live 数量/内容变化或带 live 条目追加时，只从**旧的 live 起始槽位**
   （`old_indices_count`）到末尾 `flow->invalidate()`，让
   `ensure_visible`/`advance_background` 只重测尾部（新条目 + live）。
6. **每次测量/命中去重都重建 DocumentBuilder**（景 `measure_flow` /
   `position_flow` / 绘制可见条目时）：`display_clean_text` 先整体复制
   文本，`add_display_text` 再逐行 `add_owned(std::string(line))` 复制进
   块，然后才测量。大 `process` 文本（单条最大 182KB）尤其贵。仍是后续项。
7. **`DocumentFlow` 只缓存高度，不缓存布局**：`heights/offsets` 只记每
   条目高度，绘制时对可见条目重新 `draw_document`（再次测量 + 生成 glyph
   绘制）。

### 改进后的验证

- `ctest -R 'core\.text|ui\.|jing\.'` 62/62 通过（bidi 快速路径、缓存
  shaping 与增量失效未改变行为）；
- 新的 Release 实例（`build-jing-release/libliui_jing`，复制本机大状态库）
  idle 主线程 CPU = 0%；Debug 实例的 idle 与轻量交互见后续记录。
- `build/` 里的二进制已包含全部修改；运行中的旧进程需重启才会生效。

### 后续优先级建议

1. 文档测量缓存：按 (entry id, 内容/文本长度或 hash, content_width) 记忆
   `measure_flow` 结果，避免结构变化时重建 DocumentBuilder 逐行分块；
2. `cached_layout`：键改为哈希 + 长度（或保留文本的透明哈希查找，避免每次
   复制整段文本），容量按字节预算而非固定 16 条；
3. `process`（思考过程）文本按需折叠/截断显示（当前单条 182KB、全库
   2.15MB 的 process 文本每条都要分行测量）；
4. 给 `DocumentFlow` 增加槽位插入/局部失效 API，绘制的命中不需要再重建
   文档。

## 景的流式回合：live 节流、文档记忆化与 process 折叠（2026-12-20）

接上节“后续优先级建议”的 ① ② ③，全部落在 `examples/jing/main.cpp`。

### 改动

1. **live 条目节流**（`App::refresh_live_conversation_entries`）：流式思考/回答
   拼成 `live_conversation_entries_` 的节奏改为：同一份内容不重建；文本缩小
   （flush/清空）、比上次快照增长 ≥ `live_refresh_growth_bytes`（4096）、
   超过 `live_refresh_interval_ms`（100ms）、或回合首个文本出现时才重建；
   被时间节流推迟时记 `live_refresh_due_unix_ms_`，由 `start_timer_pump`
   的循环按到期时间唤醒（最长 50ms 后重投 `drain_task`），保证突发结束后
   最后一次快照仍会显示。`assistant_delta` 增加 `live_assistant_generation_`
   计数（live 回答到 32000 字节上限后会从头滚出，单看长度看不出新块）。
2. **每槽位文档记忆化**（`EntryViewCache::CachedDocument`）：`document_for_slot`
   按槽位缓存 `DocumentBuilder + blocks + DocumentBuilder::make 的 desc`，
   用内容签名（entry id/timestamp/kind/channel/flag + title/text FNV 哈希）
   校验；容量 64，按最近使用淘汰，`clear()`（会话/频道切换或条目回退）整体清空。
   `measure_flow` 先查 `has_measured && measured_width == content_width` 直接
   返回高度，`position_flow` 复用同一份 desc，`draw_entries_view` 绘制可见条目
   也改用缓存的 desc（不再每帧重新 `DocumentBuilder` + 逐行 `std::string`）。
3. **process 文本折叠显示**（`fold_process_display`/`add_entry_blocks`）：
   `process`（思考过程）条目超过 8000 字节或 80 行时只显示头 24 行/3000 字节、
   尾 24 行/3000 字节，中间一行 `…… 已折叠 N 行 / M 字节思考文本；完整内容
   保存在会话记录中 ……`；单一超长行也按字节窗口截断（按行折叠对无换行的
   流式文本无效）。会话库与 Agent 历史保存的仍是全文；`jing.message.*`
   World 节点当时仍是全文（第五轮起改为 16KB 头尾预览，见下）。

### 测量（`/tmp/turn_cpu_probe.py`：复制本机大会话库，假模型以 20ms 间隔流式
### 输出共 ~96KB 思考文本 5 秒；每 1s 读主线程 CPU%）

| 构建 | 改动前 | 改动后 |
|---|---|---|
| Release（`build-jing-release`，-O3 x86-64-v3） | 22 / 29 / 41 / 19 / 17 | **3 / 4 / 3 / 4 / 1** |
| Debug（`build`） | 66 / 74 / 76 / 80 / 21 | 12 / 14 / 13 / 15 / 14 |

大会话库副本 idle 主线程 CPU：Release 0%。

### 验证

- `ctest -R '^jing\.|^ui\.|^core\.text'`：62/62 通过，含 `jing.scroll`（流式
  预览滚动与完成后稳定）、`jing.stream`（完整 process 文本入库）与新增
  `jing.process_fold`（400 行推理 → `jing.chat` 高度有界、World 节点保留全文）；
- `jing.agency`/`jing.agent` 等全部通过。

## 第二轮排查：布局缓存重写与 live 快照代际（2026-12-20，景）

第一轮之后再次采样：Release 实例（复制本机大会话库）在 5 秒流式回合中主线程
CPU 2–4%，剩余开销主要落在每帧的可见文本绘制。继续往下挖，改了两处：

### 1. `cached_layout` 重写（`src/core/text_layout.cpp`）

原实现是 `thread_local std::vector` LRU，上限 **16 条**，每次查询先把
`painter.fonts().instance_id()`、`max_width`、整段 `text`、fallback/span 样式
序列化复制成一个新的 `std::string` 再线性比较。一个会话视图的块数（每行一个
`DocumentBlock`，折叠后的 process 文本就有 ~49 块）远超 16，缓存基本每帧
全 miss → 每帧重新走 `build_layout`（libunibreak 断行、bidi 快速扫描、逐
group 的 shaping、glyph 向量复制）。

改为：

- `layout_cache_hash()`：对同样字段做 64 位 FNV 混合，**不复制文本**；
- `std::unordered_map<uint64_t, std::vector<LayoutCacheEntry>>` 按哈希分桶，
  `LayoutCacheEntry` 保留完整的 `text/spans/fallback/max_width/fonts_id` 做冲突
  安全比较（`matches()`）；
- 上限提升到 **1024 条**，用全局 `stamp_clock` 做 LRU，超限时扫描全桶淘汰最旧
  条目（只在 miss 插入时发生）；
- `Same layout style` 比较函数替掉原来的字节序列化。

### 2. live 快照代际（`examples/jing/main.cpp`）

`EntryViewCache::update` 每帧都会把 `live_conversation_entries_` 复制进
`filtered_live`（流式思考文本 ~96KB）再 `same_live_entries()` 全文比较。
新增 `live_entries_generation_`（App 每次重建/清空 live 快照递增）与
`EntryViewCache::live_generation`：代际相同且非 reset 时**整段跳过复制和
比较**；`update`/`draw_entries_view` 增加可选 `live_generation` 参数，四
处 `live_assistant_.clear(); live_conversation_entries_.clear();` 合并为
`clear_live_stream_state()`（同时递增 generation 并重置节流状态）。

### 测量（同一 `/tmp/turn_cpu_probe.py` 场景）

- Release、本机大会话库副本、5 秒流式回合：第一轮后 3/4/3/4/1% → 第二轮
  **2/4/2/4/0%**（接近每 16ms 一次 present 的下限）；
- 启动（Release、大会话库副本）：主线程总 CPU 0.34 s 后 idle（约 0.4 s 首帧）；
- `ctest -R '^core\.text|^ui\.|^jing\.'` 63/63 通过。

### 观察到但未做的方向

1. **存储写放大 / checkpoint 膨胀**：本机状态库 95MB，其中
   `user_checkpoints` 28 行占 26MB（单行最大 1.9MB）——每条用户消息都把
   整个 Agent history（`json.dump`）写一份；`session_state` 1.9MB。
   可以考虑只存增量/引用、压缩或只保留最近 N 个 checkpoint。
2. **FTS trigram 索引 32MB**（事件原文 6.8MB）——可以考虑对 `events_fts`
   做 optimize/重建，或只索引 conversation 文本。
3. **每帧 `parse_runs` 的文本复制**：可见块的绘制仍经 `build_runs` →
   `libliui_core_text_run` → `parse_runs` 复制到 `std::string`，再进
   `cached_layout` 哈希；可以加单 run 直通路径。
4. **World/agency 同步**：挂 `--agency`/AT-SPI 时 `sync_world()` 会重建
   1274+ 个 `jing.message.*` 节点，属于可观的额外开销；无 agency 时不发生。
5. 流式下每事件 `request_frame()` 导致 ~50 帧/秒的 Vulkan present；可在 live
   节流命中时合并帧请求。

## 第三轮：历史 JSON 压缩（2026-12-20，景）

第二轮里测出的大头是存储：本机状态库 95MB 中 `user_checkpoints`（29 行）
占 **29.3MB**（单行最大 2.14MB），`session_state` 2.1MB——每条用户消息都把
整个 Agent 历史 `json.dump` 存一份，会话越长每份越大。这正是 PLAN 里
“checkpoint 膨胀”的建议项。

### 改动（`examples/jing/session_store.cpp`）

- 历史 JSON（`user_checkpoints.history` 与 `session_state.history`）写入时用
  zlib `compress2`（默认级别）压缩成 BLOB，前置 3 字节 magic `JZ1`；
  读取（`user_checkpoint`、`load_current`、`fork_current`/`fork_from_entry`
  复制）经 `decompress_history()`：有 magic 就 inflate，否则按旧明文 JSON
  返回（向后兼容）。
- `user_checkpoint` 与两处 fork 读取改用 `sqlite3_column_blob` 的
  `history_blob()`（压缩字节含 NUL，不能当文本读）。
- 打开数据库时 `compress_legacy_histories()` 做一次性迁移（`app_settings`
  键 `history_compression=1` 标记）：把 `typeof(history)='text'` 且
  length > 4096 的旧行压缩，然后 `wal_checkpoint(TRUNCATE)` + `VACUUM` 还
  空间给文件系统。之后启动直接跳过。
- `find_package(ZLIB REQUIRED)`；`libliui_jing` 及编译 `session_store.cpp`
  的 6 个测试目标链接 `ZLIB::ZLIB`。

### 实测（本机真实状态库副本）

| 项目 | 前 | 后 |
|---|---|---|
| `user_checkpoints` 内容 | 29.3MB | 6.7MB（4.4x） |
| `session_state` | 2.14MB | 0.46MB（4.6x） |
| `jing.sqlite3` 文件 | 98.8MB | **72.2MB** |
| 一次性迁移（含 VACUUM） | — | 约 1.2s |
| 迁移后 `--mode rpc` 启动 | 约 0.4s | 约 0.4s（marker 跳过） |

`session_store_test` 新增用例：压缩后 `typeof(history)='blob'` 且比 JSON 小、
`user_checkpoint` 往返一致、`session_state` 也是 blob（注：此处记录的是当时测试；后续 R4 起已按零兼容铁律
删除旧格式自动迁移代码，当前 schema 版本不符直接删库重建，R9 起 `session_state.history` 仅存占位游标）。
`ctest -R '^jing\.|^ui\.|^core\.text'` 63/63 通过。

## 第四轮：FTS 合并、流式帧合并、单 run 免复制、snapshot 缓存（2026-12-20，景）

### 1. FTS5 搜索索合并（`examples/jing/session_store.cpp`）

`events_fts_data`（trigram）在 1.1 万条事件后占 43MB（是原文的 6 倍），因为
FTS5 每次 flush 追加一个 b-tree 段而不合并。新增
`maybe_optimize_search_index()`：`app_settings.fts_optimize_events` 记录上次
合并时的事件数，差值不足 2000 时直接返回；否则执行
`INSERT INTO events_fts(events_fts) VALUES('optimize')`（以及
`operations_fts` 同理）、写回标记、`wal_checkpoint(TRUNCATE)` + `VACUUM`。
在 `SessionStore::open`（压缩迁移之后）与 `archive_idle_sessions`（回合结束
的整理）里各调用一次。

实测（本机库副本）：`events_fts` 43MB → 33.7MB，整库 75.4MB → **64.0MB**，
一次性约 1.1s；之后启动 ~0.42s（`--mode rpc`，多次测量 0.24–0.45s）。

### 2. 流式帧合并（`examples/jing/main.cpp`）

`drain_events()` 末尾无条件 `request_frame()`，而流式期间每个 chunk 都触发
一次 `drain_events`，导致每 ~10–20ms 渲染一帧——但 live 快照按 100ms 节流，
绝大多数帧画的是完全相同的内容。把 live 刷新判定抽成
`live_snapshot_changed()` / `live_refresh_due_now()` 两个谓词：

- `drain_events` 记录本批事件是否只有 `reasoning_delta`/`assistant_delta`；
- 只有 delta、且 `live_refresh_due_now()` 为 false 时**不请求帧**，改为把
  `live_refresh_due_unix_ms_` 置为 now+100ms，由定时器泵到点再唤醒
  `drain_events`（空批 → 走默认的 `request_frame()` → `draw()` 里
  `refresh_live_conversation_entries()` 生效）；
- 有第一个字（`live_refresh_bytes_ == 0`）、缩短、增长 ≥4KB 或间隔已到，
  仍然立即出帧。

流式回合主线程 CPU（Release，大状态库副本）：2–4% → **1–5%**（每 1s 采样，
多数在 1–2%），且渲染次数随流式速率下降。

### 3. `parse_runs` 单 run 免复制（`src/core/text_layout.cpp`）

每个可见文档块绘制/测量/命中测试都会走 `parse_runs`：原先总是把各 run 的
字节 `append` 进 `ParsedRuns::text`（`std::string` 分配 + 整行复制）。文档块
几乎总是单 run，改为：

- `ParsedRuns::text` 变成 `std::string_view`；
- `run_count == 1` 时直接借用 `run.utf8` 的字节，只在 `spans` 里放一个 span；
- 多 run 时拼接进 `thread_local std::string`（`parse_runs_scratch()`），
  仍复用容量；
- `parse_runs` 增加 `std::string &scratch` 参数，7 个调用点传入
  `parse_runs_scratch()`。

注意：`ParsedRuns::text` 只在当次 API 调用内有效（借用 run 的字节或
thread-local scratch），不要跨调用保存。

### 4. Agency world snapshot 按 (seq, time) 缓存
（`src/core/detail/agency/world.hpp/.cpp`）

`observe.snapshot` 每次请求都重建 1000+ 个节点的 JSON（本机会话 1019 节点、
1.06MB，最大单个 `jing.message.*` 113KB 的 shell 输出）。`sync_world()` 本身
已经是增量的（`published_entry_count_` 只发布新条目，`clear_published_messages()`
只在切会话时重置），真正的开销是每次 snapshot 的 JSON 构造。`World` 新增
mutable 缓存 `snapshot_cache_`，键为 `(seq_, time_ms_, include_host_only)`，
命中时直接返回缓存副本；`seq_` 在每次 emit_event 递增（所有节点/命令变更都
会发事件）。

实测（`--agency` + 5Hz `observe.snapshot` 轮询，流式回合）：主线程 CPU 4–7%
（缓存前 4–9%）；剩余主要是 1MB JSON 的 dump 与 IPC（在 `allocate_json`
和传输层，未改）。无 agency 时该项为零开销。

### 测试

`ctest -R '^jing\.|^agency\.|^ui\.|^core\.text'` **74/74 通过**；
`session_store_test` 新增 `fts_optimize_events` 标记写入断言。

## 第五轮：snapshot 预序列化、World 预览截断、启动 git 合并、按需 VACUUM（2026-12-20，景）

### 1. `observe.snapshot` 预序列化快路径（`src/core/detail/agency/*`, `src/agency/agency.cpp`）

第四轮把 snapshot 的 **Json 树**按 `(seq, time_ms, include_host_only)` 缓存了，
但每次 `observe.snapshot` 仍要：`snapshot()` 按值返回（深拷贝 1MB 树）→
`Protocol::result` 再包一层 → `allocate_json` 里 `dump()`（重新序列化 1MB）→
malloc + memcpy。现在：

- `World::snapshot_cached()` 返回缓存 Json 的 **const 引用**（无拷贝）；
  `snapshot()` 仍按值返回（保持原 API）。
- 新增 `World::snapshot_dump(include_host_only)`：以 `snapshot_cached()` 的
  `(seq, time_ms, host_only)` 为键缓存 `snapshot_cache_.dump()` 的结果。
- `Protocol` 新增 `enable_raw_snapshot()`（C ABI session 构造时开启）：
  `observe.snapshot` 带 id 时直接拼好
  `{"jsonrpc":"2.0","id":<id>,"result":<snapshot_dump>}` 放进
  `raw_response_`，`handle()` 返回 null；`take_raw_response()` 取走。
  其他方法、通知路径、默认未启用 raw 的 `Protocol`（核心测试）行为不变。
- `agency.cpp` 的 `libliui_agency_session_handle_json` 优先用
  `take_raw_response()`；新增 `allocate_text()` 让 `allocate_json` 也走它。

实测（`/tmp/snap_size_probe.py`，本机会话 1019 节点）：握手后单次
`observe.snapshot` 往返 **93.9ms → 78.2ms**；5Hz 轮询下的主线程 CPU
4–7% → 4–6%（剩余主要在 1MB 文本的 socket 写出与客户端解析，宿主端只剩
malloc+memcpy）。`tests/core/test_agency.cpp` 增加等价性断言：raw 文本与
树路径 `dump()` 逐字节相同、world 变化后内容跟着变。

### 2. `jing.message.*` World 节点头尾预览（`examples/jing/main.cpp`）

`sync_world()` 把每条 entry 全文设为节点 `value`：当前会话 1000 条中 96 条
> 8KB（最大 113KB shell 输出），`observe.snapshot` 因此 1.06MB。现在
`world_message_preview()`：超过 **16KB** 的 entry 发布头 7KB + 尾 7KB，
中间 `……[景：World 预览省略 N 字节；完整内容见会话记录 entry <id>]……\n`，
`help_text` 写明原文/省略字节数与 entry id（UTF-8 边界 + 优先行边界）。
完整文本仍在会话记录与 Agent 历史；`jing.process_fold` 测试断言的
首尾行（第000行推理/第399行推理）都在预览中。

实测：snapshot **1,057,685 → 982,586 字节**；最大节点 **113KB → 20.6KB**。
余下体积主要是每节点固定字段（1019 节点 × ~350B JSON 骨架），要再降需精简
协议字段，未做。

### 3. 启动时 git 调用合并（`examples/jing/git_history.cpp`）

`inspect_repository()` 原来 `git rev-list --count HEAD` +
`git rev-list --timestamp HEAD` 两次 spawn。`--timestamp HEAD` 的输出每行
`<unix-time> <sha>`，行数就是 commit 数、最后一行是最旧 commit：合并为
一次调用（输出体积不变，少一次进程创建）。

### 4. 归档后的 VACUUM 按空闲页比例触发（`examples/jing/session_store.cpp`）

`archive_idle_sessions()` 只要 `archived > 0` 就整库 `VACUUM`。新增
`vacuum_would_reclaim()`：`PRAGMA page_count` 与 `PRAGMA freelist_count`，
空闲页 ≥25% 或 ≥4MB 才 VACUUM（`wal_checkpoint(TRUNCATE)` 仍每次做）。
归档一个大会话会留下大部分空闲页，仍会触发。

### 测量汇总

| 项目 | 前 | 后 |
|---|---|---|
| `observe.snapshot` 单次往返 | 93.9 ms | **78.2 ms** |
| snapshot 字节 | 1,057,685 | 982,586 |
| 最大单节点 | 113 KB | 20.6 KB |
| agency 5Hz 轮询 主线程 CPU | 4–7% | 4–6% |
| 启动主线程 CPU（大库副本） | 0.34–0.67 s | 0.28 s（0.4s 后 idle） |
| `--mode rpc` 启动 | 0.24–0.45 s | 0.21–0.41 s（负载噪声内） |

`ctest -R '^jing\.|^agency\.|^ui\.|^core\.text|^core\.agency'` **75/75 通过**。

## 第六轮：历史压缩换 zstd、storage 探测缓存（2026-12-20，景）

### 1. 历史压缩 zlib → zstd（`examples/jing/session_store.cpp`）

上一轮把历史 JSON 改成 zlib 压缩后，本轮用 `/tmp/hist_bench.cpp` 实测
（688 KB 的 `session_state.history`，Release -O3）：

| 阶段 | zlib 默认级 | zstd level 3 | 备注 |
|---|---|---|---|
| parse | 15.1 ms（首）/ 4.2 ms（热） | — | nlohmann |
| dump | 14.8 ms（首）/ 2.7 ms（热） | — | nlohmann |
| compress | **38.7 ms**（首）/ 5.5 ms（热） | ~1–2 ms | 142 KB vs ~150 KB |

`save_user_checkpoint` 在**每条用户消息发送时**（`send_wish`，UI 线程、
`launch_worker` 之前）都会 dump+压缩整个 history；`save_agent_history`
每回合结束再压一次。zlib 默认级那 38ms 就是用户按回车后到开始请求的可感
延迟之一。

- `compress_history` 改用 `ZSTD_compress(..., level 3)`，magic `JZ2`；
- `decompress_history` 按 magic 分派：`JZ2` → `ZSTD_decompress`（
  `ZSTD_getFrameContentSize`，限制 64MB），`JZ1` → 旧的
  `decompress_zlib_history`（zlib inflate，兼容已经写成 JZ1 的旧行），
  其它 → 明文 JSON；
- CMake：`pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)`，7 个
  链接 `session_store.cpp` 的目标在 `ZLIB::ZLIB` 后加 `PkgConfig::ZSTD`。
- `session_store_test` 增加 JZ1（zlib 数据，手写 compress2 + magic）兼容用例。

实测（Release + 本机状态库副本）：
- `prompt → accepted`（append + checkpoint）：29–31 ms（首次 142ms 含
  warm-up）；
- 回合结束 `stop → turn_finished`：49.2 ms → **30 ms**（多次 29.7–31.0）。

### 2. `automatic_snapshot` 的 storage 探测缓存
（`examples/jing/session_store.cpp/.hpp`）

每回合结束 `automatic_snapshot(7)` 都先 `detect_storage_capabilities(root_)`
（`/tmp/cap_time.cpp` 实测 ~5 ms/次：`probe_reflink` 建/删两个探测文件 +
对非子卷目录 spawn `btrfs subvolume show` 子进程）。状态目录是否为
snapshot 可用的 btrfs 子卷在进程生命周期内不会变 → `SessionStore` 新增
`snapshot_supported_cache_`（并在 move ctor/assign 里传递），第一次探测后
缓存 `snapshot_supported`，为 false 时后续直接返回空快照。

### 未做（记录）

- `archive_idle_sessions()` 每回合被调用两次（正常 + 容量压力），两次都会
  触发 `maybe_optimize_search_index()` 的 `SELECT COUNT(*) FROM events`
  （~0.5 ms）与 `wal_checkpoint(TRUNCATE)`；量级小，未改。
- 回合结束 30ms 里仍有 nlohmann `dump`（2.7ms 热/15ms 冷，分配 700KB）
  与 SQLite WAL fsync，可以进一步做「history 保存异步化」，但涉及
  SessionStore 跨线程安全，未动。
- `shell · stdout` 事件粒度：库中 3396 条平均 757 字节/条（上限 8KB），
  每条一个事务 + FTS 插入；合并 chunk 能减 fsync/索引，但需要引入定时
  flush 语义，未做。

## 第七轮：每帧快照、文档签名与侧栏索引（2026-12-20）

### 发现

- **每帧全量拷贝**：`SessionStore::sessions()`/`entries()` 在上一轮改为
  加锁返回拷贝后，景 `draw()` 仍通过 `const auto &entries =
  session_store->entries()` 绑定临时 vector，一次绘制会复制整份 entries
  （一处空判断、一处绘制入口），另外复制一次 sessions；`sync_world()`
  还有一组 entries/sessions 拷贝。临时 Release 微基准使用当前本机会话的
  1000 条加载窗口（约 120 万字），一次 `entries()` 拷贝约 **1.0 ms**；
  拷贝期间持有递归 mutex，会和 worker 写入竞争。
- **文档签名全文哈希**：`EntryViewCache::document_for_slot()` 每次
  measure/position/绘制访问都会调用 `document_signature()`，旧实现对
  `entry.text` 逐字节 FNV。即使 `process` 显示已折叠到 8000 字节，签名仍
  哈希原始全文。当前会话历史中存在 3.8M 字符的 process 条目；同算法
  Release 微基准 3.8MiB 全文约 **26 ms**，162KiB 约 **1 ms**。
- **侧栏树 O(n²)**：`sidebar_session_items()` 在每次构建时对每个会话线性
  扫描父会话；它在主绘制、`sidebar_max_scroll()`（滚动动画每 16ms）和
  指针命中路径都会被调用，会话/归档数量增长后会放大。

### 改动

- `SessionStore` 增加 `sessions_snapshot()` / `entries_snapshot()`：
  返回 `shared_ptr<const vector<...>>`，写路径（reload/append/append_to/
  load_current/load_older/create_new/set_archived）使缓存失效，下一次读取
  懒拷贝；旧的返回拷贝访问器保留给非热路径/测试。
- 景的 `draw()` 在帧首只取一次 entries/sessions 快照；`sync_world()`、
  `sidebar_max_scroll()`、`sidebar_session_at()`、搜索命中、选区读取、
  分支命中、RPC `session.list` 等改用快照；空会话判断改用
  `newest_entry_id() == 0`。
- `EntryViewCache::document_signature()` 对存储条目使用
  id/timestamp/text-size/title-size 等不可变字段（槽位 reset/entry id
  保证不误用），对 live 条目使用 `live_generation` + live 槽位，只有无法
  取得代际的合成条目才回退全文哈希。
- `sidebar_session_items()` 用 `unordered_map<id,index>` 查父会话；App
  按 sessions 快照指针缓存扁平列表，`sidebar_max_scroll()` 和绘制/命中
  共用同一结果。
- `session_store_test` 增加快照复用、append/create_new 失效和旧快照不可变
  断言。

### 验证

- `cmake --build build --target libliui_jing libliui_jing_session_test`
  构建通过；
- `ctest -R '^jing\.'` **46/46** 通过（含真实 Wayland 的 UI 测试）；
- 本轮未重新跑整窗流式 CPU 探针；上面的 1ms/26ms 是同一环境下的临时
  Release 微基准，不是完整帧耗时承诺。

## 真实窗口 Canvas P1 复测（B-764）

本机 Release `bench-local`、绑定 CPU 2、RADV Intel ARL、960x600、5 帧预热
+ 30 帧；64 条路径，`window_canvas_bench` 一次运行：

```text
mode       record_median_ms  record_p95_ms  interval_median_ms  draw_gpu_ms  stencil_gpu_ms
reuse           0.0360          0.0475            4.7681          1.6922         0
recreate        0.0580          0.1062            4.7799          1.6454         0
new             1.2519          1.5292           11.7127          1.8391       2.4282
```

`new` 的 frame callback 记录仍由 B-641 的 queue+flush 批量掩码承担，约
1.25ms；它不是掩码异步生成。GPU 两列仍是分项：new 模式 mask batch 约
2.43ms、主 draw 约 1.84ms。

同一工具新增受控 capture 模式（0 条路径，请求→回调的墙钟延迟，含窗口帧
调度，不是纯 GPU readback）：

```text
mode             callback_samples  callback_median_ms  interval_median_ms  draw_gpu_ms
capture-sync             35                 2.7814            4.8550            1.7537
capture-async            17                 4.8499            4.6720            0.8235
```

同步模式在产生帧的 draw 内等待并回调；异步模式先返回，待后续帧取回同一
份一次性 BGRA8，因此异步的回调延迟包含额外帧调度、样本数也更少（请求数
受在途限制）。异步路径没有改变 `capture_next` 的“下一帧一次性预乘 BGRA8”
语义；旧文档中 0 条路径约 323ms/帧的观测来自更早的逐帧读回配置，和这里的
受控请求延迟不可直接比较。

## Material v0 成本与 churn（B-766）

本机 Release `bench-local`、RADV Intel ARL、960x600、5 帧预热 + 30 帧，未
绑定 CPU 的一次运行；`window_canvas_bench` 新增的内部模式（不新增公共 ABI）：

```sh
./build-bench-local/tests/benchmark/libliui_window_canvas_bench material-filter 64 30
./build-bench-local/tests/benchmark/libliui_window_canvas_bench material-paint 64 30
./build-bench-local/tests/benchmark/libliui_window_canvas_bench material-create 128 30
```

```text
mode             record_median_ms  record_p95_ms  interval_median_ms  draw_gpu_median_ms
material-filter         0.0017          0.0018            4.7740            3.1882
material-paint          0.0367          0.4938            7.2110            4.4078
material-create(64)     0.0106          0.0120            2.3735            0.7251
material-create(128)    0.0256          0.0935            2.4212            0.7479
```

- `material-filter`：960x600 Layer 内容 + 自定义 fragment filter，frame
  callback 记录约 0.002ms，draw GPU 约 3.19ms（相对 reuse 960x600 path
  的 draw GPU 约 1.69ms，filter 有可见 GPU 成本）。
- `material-paint`：Material Paint 的临时 Layer/filter 路径，callback 记录
  约 0.037ms、draw GPU 约 4.41ms；p95 的 0.49ms 包含创建/首帧波动，不能
  当作稳定 median。
- `material-create`：每帧创建并销毁 N 个 Material；64/128 可运行，但
  129/200/255/256 在该基准下失败（受 256 uniform slot 与跨帧延迟销毁边界
  影响；128×2 已占满 256 槽）。
  这说明 per-draw 参数/C4 前应先处理容量与 release 时序，当前不增加 ABI。
- 这些是单次、真实窗口分项数据，不是完整帧 GPU 承诺；`capture_next` 仍
  不用作成本指标。
