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
