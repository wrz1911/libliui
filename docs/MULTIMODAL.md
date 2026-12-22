# 原生视频/音频多模态接口预留

状态：**只预留边界，当前 Agent 仍是纯文本**。本文件固定未来的媒体
描述、传输和模型适配方向；不代表当前已经支持原生音频或视频模型输入。
本项目的未来目标是 DeepSeek 的原生多模态能力，不把 ChatGPT/OpenAI
的专有字段作为内部格式。

IMP-29（桌面 DMA-BUF 捕获/传输）与 IMP-38（桌面音频捕获源）也归入本
未来方向，与原生多模态同批评估；**当前不实现、不承诺**。在边界落地前，
能力报告继续保持 `dma_buf=false`、`audio=false`，CPU 读回不得冒充
DMA-BUF。（B-768）

## 1. 三层边界

### 媒体数据面

`libliui_desktop` 当前只实现视频捕获的 `BGRA8` 最新帧 API：

- `libliui_desktop_session_observe` / `wait_frame`
- `libliui_desktop_frame_info` / 像素与释放

未来媒体源不把音频硬塞进 `image_base64`。预留的媒体描述字段为：

```text
kind: image | video | audio | file
mime, seq, timestamp_ns, duration_ns
width, height, stride           # 视频/图像
sample_rate, channels           # 音频
transport: inline_base64 | artifact | cpu_handle | dma_buf
artifact_id, data_base64
metadata
```

当前 `BGRA8` 帧对应 `kind=video`、`mime=image/bgra8`、
`transport=cpu`、`inline_base64=true`。`observe.desktop` 对超过 2 MiB
base64 的帧已走 `transport=artifact`，把原始 BGRA8 存入本地 artifact
并由客户端用 `command artifact.read` 分段读取；`DMA-BUF`、音频源和
完整媒体压缩/生命周期仍待后续实现；能力报告中的 `dma_buf`、`audio`
字段在此之前保持 false。

### Agency / World 协议

`observe.desktop` 保留旧的顶层 `image_base64` 兼容字段，同时返回
`media` 对象：

```json
{
  "source": "desktop",
  "media": {
    "kind": "video",
    "mime": "image/bgra8",
    "transport": "cpu",
    "inline_base64": true,
    "seq": 43,
    "timestamp_ns": 0,
    "width": 1920,
    "height": 1080,
    "stride": 7680
  },
  "seq": 43,
  "image_base64": "..."
}
```

`observe.desktop` 接受可选 `kind`，当前只接受 `video`，其它值返回
unsupported。未来音频和原生视频使用同一媒体描述方向，但需要各自
的实现、授权和测试后才能把对应 `kind` 标为可用。

`render.snapshot` 和桌面媒体的大载荷保留 artifact/blob 引用方向；当前
`observe.desktop` 的大帧已经使用 artifact 引用，不把完整视频/音频流写
入 World、日志或每次模型上下文。

### Agent / 模型适配

`examples/jing/agent_media.hpp` 定义供应商无关的内部类型：

- `AgentMediaKind`
- `AgentMediaTransport`
- `AgentMediaDescriptor`
- `AgentContentPart`（text / media）
- `AgentModelMediaSupport`
- `AgentMediaEncoder`

`AgentSettings` 预留：

- `model_media`：当前模型是否支持 native image/video/audio；
- `media_encoder`：把 `AgentMediaDescriptor` 翻译为模型供应商的内容
  格式；未来由 DeepSeek 多模态 adapter 设置。

当前 Agent 的 `run_turn` 仍只发送字符串 `content`，`model_media` 和
`media_encoder` 没有接入请求构造。这是刻意保留的边界：在真正实现
DeepSeek 原生视频/音频前，不把未验证媒体放进模型请求。

## 2. 未来迭代方向

1. 媒体数据面增加音频流、多个 stream、DMA-BUF 和明确的传输状态；
2. 把媒体发布到 artifact/blob，不内联大视频/音频；
3. Agent 工具返回 `media` 描述而不是直接塞 base64；
4. DeepSeek adapter 按模型能力选择图片/视频片段/音频片段，并做
   时间抽帧、时长/字节预算和降采样；
5. 只有真实端到端验证通过后，才把能力报告的对应 `modalities`、
   `transports`、`implementation` 翻为 true。

## 3. 当前真实状态

- 视频捕获：已实现模块层和 `observe.desktop`；大帧以原始 BGRA8
  artifact 引用返回（需要 command capability 才能用 artifact.read）；
- 帧预览编码：`libliui_desktop` 已支持 PNG/JPEG 与等比缩放 box 预览，
  `observe.desktop` 可用 `encoding`/`max_width`/`max_height`/`quality`
  请求；默认仍为 BGRA8；
- OCR：`libliui_desktop` 已内置 Tesseract OCR API，`observe.desktop`
  可用 `ocr=true` 对原始帧取 `ocr_text`；视觉模型/原生多模态注入仍未
  接入文本 Agent；
- Agent 原生视频输入：未实现，只有内部描述和 adapter 预留；
- 原生音频：未实现，能力报告 `modalities.audio=false`、`pipewire_audio`
  implemented=false；
- DMA-BUF：未实现；artifact 引用传输：已在大帧观察路径实现，压缩与
  artifact 清理已跨重启限制为最近 2 帧，压缩与更完整生命周期仍待后续；
- ChatGPT/OpenAI 专有字段：不作为内部协议或未来依赖。
