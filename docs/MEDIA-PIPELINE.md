# 媒体流式解码与播放管线

状态：**流式文件解码与参考播放管线已提供**。这不是完整媒体播放器，
不包含网络流缓存、播放速度、均衡器、无缝切歌、设备切换或自动计时。

## 模块职责

- `libliui_media_audio_decode`：用 libsndfile 把文件解码为交错归一化
  float32 PCM。`libliui_media_audio_decode_file` 是整文件便利入口；
  需要控制内存时使用 `libliui_media_audio_decode_stream_*`，按调用方
  给定的 buffer 分块读取，并支持按 frame seek；
- `libliui_media_audio_output`：PipeWire 播放 stream，在 PipeWire 线程
  用 fill 回调拉取 float32 帧；不负责解码、缓存和重采样；
- `libliui_media_player`：队列、当前项、repeat 与播放状态机，不拥有解码器、
  音频输出或真实时间推进；
- `libliui_media_core`：单曲目元数据和播放状态的基础类型。

## 参考管线

`examples/media-pipeline/main.cpp` 把三者接起来：

```text
libsndfile stream --chunk--> AudioStream --fill--> AudioOutput (PipeWire)
        |                         |
        +------ Player 队列/状态/seek/finish ------+
```

运行示例：

```sh
cmake --build --preset media --target libliui_media_pipeline_demo
build-media/libliui_media_pipeline_demo <audio-file> \
  [--seek-ms N] [--stop-after-ms N]
```

示例的填充回调带一个 mutex，避免 seek/stop 与读取竞争。为了保持例子短小，
它直接在 PipeWire 回调里读取文件；**生产用途应在解码线程预取，并通过
有界环形缓冲喂给实时回调**，不要阻塞 PipeWire 进程回调。正常 EOF 时顺序
为 `player.finish()` → `output.stop()` → 按作用域销毁 output/player/stream；
`--stop-after-ms` 走 `player.stop()` + `output.stop()` 分支。示例不实现网络
流式下载，输入必须是可 seek 的本地文件。

## 生命周期与线程

- 一个 `libliui_media_audio_decode_stream` 同一时刻只能由一个线程读写；
  read/seek 必须串行；
- 流内的临时内存只与调用方 buffer 大小相关；不会像
  `libliui_media_audio_decode_file` 一样把整首 PCM 放进内存；
- `AudioOutput` 的 fill 在 PipeWire 线程运行，停止输出后先用显式
  `stop`，再销毁 stream，避免回调持有已释放句柄；
- `Player` 的状态变化不会自动驱动 output 或 decoder；参考管线显式把
  play/seek/finish/stop 映射到 output/stream。

## 限制

- 只支持 libsndfile 能读取的本地文件；未知长度的容器返回
  `info.frames == 0`，seek 由编解码器校验；
- 不提供网络 range/缓存、采样率转换、声道混音、loop、gapless、
  speed/pitch、EQ 或设备选择；
- 端到端 PipeWire 输出需要真实音频 sink；没有 sink 时输出模块测试会 SKIP，
  参考示例会报告创建失败。

## 验收

- `media.audio_decode`：整文件与分块解码、EOF、seek、C ABI；
- `media.audio_stream_bench`：480000 帧 WAV 以 4096 帧块流式读取，
  验证帧数和吞吐输出；
- 参考示例：`libliui_media_pipeline_demo`，需要 PipeWire sink 才能听到声音。
