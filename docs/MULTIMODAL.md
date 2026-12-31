# 原生多模态与图片输入

状态：**DeepSeek 图片输入与文档解析问答闭环已实现并真机实测通过（`DS-C1`/`DS-C2`/`DS-C3`）；
原生视频/音频仍是未来方向**。文档解析支持 PDF/Word/PPT/表格/电子书，通过 `document_parse` 工具或 RPC `file_path` 接入。默认按模型目录
`input_modalities` 自动决定图片输入方式，不需要手动设置 `JING_MODEL_IMAGE=1`。

## 图片输入闭环（2026-12-23 B-790；2027-01-01 `DS-C1`/`DS-C2` 更新）

- `Agent::run_turn_with_media` 接收供应商无关的 `AgentMediaDescriptor`；历史消息只保存
  `media: [{kind, artifact_id, mime, width, height}]` 元数据引用，不持久化 base64。
  发送请求副本时由 `Agent::encode_media_messages` 统一解析：支持 `user` 与 `tool` 消息图片
  （`desktop_observe` 截屏可直接作为工具结果图给模型看），绝不向 `assistant` 消息放图。
- **按模型能力自动开启**：默认 `image_input_mode="auto"` 通过 `ModelCatalog` 的
  `supports_image`（`input_modalities`）判断；`deepseek-flash` 原生看图，`deepseek-v4-pro`
  等纯文本模型自动把图片转为含 `artifact_id` 与真实尺寸的文本占位而不报错。环境变量
  `JING_MODEL_IMAGE` 可设 `1/on`（强制开启）或 `0/off`（强制纯文本占位）。
- **像素预算与确定性编码**：小图（≤2 MiB 且边长 ≤ `image_max_side` 默认 1302）原字节直传；
  超大图与 `image/bgra8` 经解码后等比缩放到像素预算内并编码为确定性 JPEG（`detail` 默认
  `high`）。超 20 张高水位按 10 张量子步长批量 offload 最旧图片为文本占位，保护前缀缓存。
- **传输方式（`file_id` 优先，失败整份回退内联）**：默认 `image_file_mode="auto"` 下通过
  DeepSeek Files API（`POST /files`，`purpose=user_data` 严格在 `file` 字段前，默认 7 天有效
  期、到期前 1 小时刷新）上传图片并在模型请求中以 `{"type":"file","file_id":"..."}` 引用；
  本地 `deepseek_files_index.json` 按 endpoint/凭据哈希与内容哈希隔离缓存复用 `file_id`。
  若任一图片上传失败/超时/配额退避跳过或模型报告 `file_id` 失效，会整份统一回退内联
  `image_url` base64（不混用），或自动重传失效 `file_id` 重试一次。设置
  `JING_IMAGE_FILE_MODE=inline` 可强制只用内联（自定义 `media_encoder` 外部 adapter 亦走内联）。
- RPC `prompt` 接受 `image_artifact_id` 或 `image_path`（二选一、当前每次一张）：支持
  PNG/JPEG/WebP、单图最多 16 MiB。若历史 artifact 已被本地清理或上传读取失败，自动转为
  文本占位而不卡死会话。
- 验证：`jing.agent` 与 `jing.image_input` 定点测试、6 个 `tests/jing/test_jing_*.py` 脚本
  均通过；真实 DeepSeek 线上已实测 `deepseek-flash` 内联与 `file_id` 两种方式两轮看图均答对
  颜色（前缀缓存命中 >97%），`deepseek-v4-pro` 自动占位返回 200。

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
   时间抽帧、时长/字节预算和降采样；非 DeepSeek 自定义 provider 的外部
   视觉端点验证暂缓说明见 `IMPROVEMENTS.md`（IMP-49 收尾注记）；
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
