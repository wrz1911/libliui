# 原生多模态与图片输入

状态：**图片输入闭环已实现；原生视频/音频仍是未来方向**。默认 Agent 请求
保持纯文本；只有显式配置 `JING_MODEL_IMAGE=1` 且 provider adapter 可用时，
才把图片 artifact 编码为视觉内容。本文不把 ChatGPT/OpenAI 的专有字段作为
内部格式，也不把未验证的模型能力标为默认可用。

## 图片输入闭环（2026-12-23，B-790）

- `Agent::run_turn_with_media` 接收供应商无关的 `AgentMediaDescriptor`；
  历史 user 消息只保存 `media: [{kind, artifact_id, mime}]` 等元数据，不持久化
  base64。发送请求副本时才读取 artifact，并通过 `AgentSettings::media_encoder`
  生成 provider 内容；进程内缓存避免同一 artifact 在每个步骤重复读取。
- 当前主程序的可选 adapter 生成 OpenAI-compatible `image_url` data URL，
  只有 `JING_MODEL_IMAGE=1/true/on/yes` 时启用。这是宿主侧的显式能力声明，
  不是对所有 DeepSeek/Kimi 模型的自动探测或支持承诺。
- RPC `prompt` 接受 `image_artifact_id` 或 `image_path`（二选一、当前每次一张）：
  支持 PNG/JPEG/WebP、单图最多 16 MiB；成功响应返回 `image_artifact_id`，
  用户 Entry 关联同一 artifact，可复用于后续回合。raw `image/bgra8` 必须先
  通过桌面观察的 PNG/JPEG 编码，不会直接伪装成模型图片。
- 未启用视觉能力、artifact 缺失/超限/读取不完整或 adapter 失败时，回合在
  模型请求前明确失败；纯文本消息的字符串 `content` 完全不变。带图请求的
  字节数按实际序列化结果参与上下文用量校准。
- 验证：`jing.agent` 覆盖图片编码、历史引用、纯文本和错误路径；
  `jing.image_input` 通过真实 RPC + artifact + 可控模型验证文件上传、
  artifact 复用和 base64 与源 PNG 一致。真实第三方视觉模型尚未在本轮调用。

## 范围边界（DMA-BUF / 音频）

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

当前 `Agent::run_turn` 保持纯文本路径；图片由 `run_turn_with_media` 在
`model_media.native_image` 与 `media_encoder` 都可用时编码为 provider 内容
（B-790，当前 adapter 为 OpenAI-compatible `image_url`）。视频、音频与
DMA-BUF 仍未接入请求构造：在真正实现并验证原生视频/音频前，不把未验证
媒体放进模型请求。

## 2. 未来迭代方向

1. 媒体数据面增加音频流、多个 stream、DMA-BUF 和明确的传输状态；
2. 继续把大视频/音频发布到 artifact/blob（图片已走 artifact，B-790），
   不内联大视频/音频；
3. Agent 工具返回 `media` 描述而不是直接塞 base64；
4. Provider adapter 按模型能力选择图片/视频片段/音频片段，并做
   时间抽帧、时长/字节预算和降采样；真实第三方视觉模型的图片验证见
   `IMPROVEMENTS.md` 的 IMP-49；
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
