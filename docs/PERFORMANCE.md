# 性能基线与基准运行指南

> 本文定义性能基准的运行入口、测量范围与参考基线。历史单次基准数据与多轮优化排查流水已完整归档至 [`PERFORMANCE-BENCH-LOG-2026-12.md`](history/PERFORMANCE-BENCH-LOG-2026-12.md)，仅作追溯。

## 基准纪律

- 只在 Release 预设下测性能（Debug 构建慢一个量级，不作性能基线）；在相同机器、相同绑核条件下对比前后趋势（中位数优先）；
- 本文只保留当前运行方法与参考基线，不再追加单次批次测试流水。

## 运行

```sh
bash scripts/bench.sh 200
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

## 基准入口脚本

仓库内置以下基准脚本（位于仓库 `scripts/` 目录，运行前需对应构建预设已生成）：

| 脚本 | 用途 |
|---|---|
| `scripts/bench.sh [迭代次数]` | 纯 CPU 媒体/布局/队列基础基准（见下方覆盖范围与基线） |
| `scripts/bench-local.sh` | 本地综合基准（`bench-local` 预设，含景 PNG、image 与文本布局） |
| `scripts/bench-canvas.sh [轮数]` | Canvas 绘制基准 |
| `scripts/bench-canvas-agency.sh` | CanvasAgency 同步与投影基准 |
| `scripts/bench-window-canvas.sh` | 真实 Wayland 窗口下 Canvas 帧/滤波 GPU 时间基准 |
| `scripts/bench-window-resources.sh` | 真实窗口资源重建开销基准 |

复现窗口帧基准的完整命令形式（环境变量与参数见各脚本内注释）：

```sh
LIBLIUI_WINDOW_BENCH_FRAMES=60 LIBLIUI_CI_JOBS=4 bash scripts/bench-window-canvas.sh
LIBLIUI_CI_JOBS=4 bash scripts/bench-canvas.sh 4
bash scripts/bench-local.sh
bash scripts/bench.sh 200
```
