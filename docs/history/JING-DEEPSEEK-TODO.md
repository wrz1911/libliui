# 景 · DeepSeek 适配与架构改进详细待办

> **归档说明（2027-01-01）**：本清单的全部批次（`DS-A1`–`DS-A5`、`DS-B1`–`DS-B7`、`DS-C1`–`DS-C4` 含评估取舍、`ARCH` 系列与前端 `FE-00`–`FE-12`）均已完成，并已基于最终 `main`（代码提交 `009f763`）打出 Arch 双包在目标机 `note` 完成正常安装与后端/前端真机终验（见文末终验记录）。本文件归档供实现依据与排查溯源；景的现行规范与使用说明见 [`../JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)、[`../MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)，当前实现状态见 [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)。

> 创建日期：2026-12-31（Asia/Shanghai）
> 调研基线：
> - 景源码：本仓库 `main`（commit `05217c4`），应用代码位于
>   [`examples/jing`](https://github.com/wrz1911/jing/tree/main/src)（约 6.34 万行 C++）。
> - DSH 对照基线：`0.4.1-alpha.1` 源码树中 `packages/llm/llm-deepseek`、
>   `llm-deepseek-api-key`、`llm-deepseek-account`、`deepseek-llm-api-extensions`、
>   `llm/auxiliary-model`、`llm/llm-retry`、`llm/token-meter`、
>   `web/web-deepseek-api`、`web/web-search-deepseek` 等包的源码与中文 README。
> - DeepSeek 官方文档：2026-12-31 抓取的官方中文 API 文档原文（各条目内附链接）。
>
> **本文性质**：可执行待办清单与架构改进提案，不是已交付承诺。所有条目在落地
> 前若涉及代码行为变化，需按本文 §7.2 的“增量测试 + LAP 优先”规则验证受影响
> 部分，同步更新相关文档，不得把推测写成事实（不再默认跑全量构建与全量测试）。
>
> **2026-12-31 后续追加**：文末新增“第 10 章 前端升级改造：现状分析与末尾待办”
> （用户已授权改景前端，排在全部任务最后执行）。正式执行任何代码改动前，请先
> 阅读 §7.0 的模型限流与并发前提。

---

## 0. 范围、边界与非目标

### 0.1 本文目标

景的主力模型是 **DeepSeek**。本清单只回答一个问题：**怎样让景把 DeepSeek 的
模型与 API 能力用得更好、更稳、更省**。

- 重点借鉴 DSH 在 DeepSeek 协议、推理参数、上下文缓存、视觉与文件、检索、
  重试与容错上的设计经验；
- 同时列出调研中发现的、会直接阻碍上述适配落地的**景自身架构不合理之处**，
  给出符合景自身哲学的改进方案（而非引入另一套框架）。

### 0.2 明确非目标（不照搬 DSH）

景在 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §1 已声明“它不是一个重新实现的 DSH”。本次适配继续
坚守该边界：

1. **不引入 Cordis / Loader / Node.js 运行时**，不把工具改走本地 HTTP/MCP 桥；
2. **不复制插件平台或 marketplace**：景的动态工具继续使用原生
   [`tool_store`](https://github.com/wrz1911/jing/blob/main/src/tool_store.cpp) 与 bash 脚本工具包；
3. **不改变 Agent Loop 的所有权**：模型调用与 Agent Loop 仍在景应用进程内，
   `libliui-unixd` 依然只是可选系统能力提供方，不升格为 Agent Host；
4. **不照搬 DSH 的默认遥测上传字段**：DSH 默认发送 `dsh_session_log`（增量会话
   日志）和 `dsh_plugin_packages`（活跃插件包清单）供官方诊断。这属于 Harness
   客户端与官方网关的约定扩展，会增加请求字节并外传会话/环境细节，**景不采纳、
   不默认上传**；
5. **不违背“机器记忆是存储安全而非保密安全”的边界声明**；本文提出的执行沙箱
   （见 `ARCH-7`）约束的是**工具副作用范围（防误操作）**，不是给会话库做加密
   保密，二者不冲突。

---

## 1. 景当前已做对的 DeepSeek 基线（修改时不得破坏）

后续改动不得误删以下已有且正确的实现（均已核对源码）：

1. **双认证与禁重定向**：支持 DeepSeek 账号 OAuth/PKCE token
   （`x-dsh-auth-token` + `x-client-*` 头）与 API key（`Authorization: Bearer`）；
   模型与搜索 HTTP 请求均设 `follow_redirects = false`，避免凭据随 302 外泄
   （[`agent.cpp`](https://github.com/wrz1911/jing/blob/main/src/agent.cpp) 2394–2476、2994–3030 行）。
2. **`reasoning_effort` 取值合法**：Chat Completions 官方 schema 枚举为
   `["none","low","high","max"]`（`none` 关闭思考），景菜单的
   `none/low/high/max` 均合法，不需要改成别的字段名。
3. **缓存命中统计已读取**：已解析 `prompt_cache_hit_tokens`（及
   `prompt_tokens_details.cached_tokens`）写入 `cached_prompt_tokens` 事件
   （`agent.cpp` 8872–8890 行）。
4. **上下文窗口默认对齐官方**：默认 `context_window_tokens = 1048576`（1M），
   与官方 `deepseek-flash` / `deepseek-v4-pro` 列表声明一致
   （[`agent.hpp`](https://github.com/wrz1911/jing/blob/main/src/agent.hpp) 255 行）。
5. **前缀缓存友好的请求布局与截断稳定性**：
   - 静态 system prompt 在前，动态状态（当前时间、上下文用量、待办清单）打包为
     末尾 `trailing_messages`，不放在历史之前（`agent.cpp` 8484–8565 行）；
   - 工具结果预览在**写入 `history_` 之前一次性定形**，不在后续轮次改写旧历史
     （`agent.cpp` 8978–8988 行）；
   - 历史超字节预算截断时用 `context_prefix_start_` **记住截断起点**并保持后续
     步骤不变，且跳过开头孤儿 `tool` 消息避免 `tool_call_id` 失配
     （`agent.cpp` 5840–5905 行）；
   - 用真实 `prompt_tokens` 在线校准字节/token 比（1.5–12 区间滑动平均）。
6. **上下文超长专门恢复**：识别上下文超长错误后触发历史压缩并有限重试
   （`context_overflow_retry_limit = 2`），压缩时失败再缩小窗口
   （`agent.cpp` 8715–8748 行）。
7. **工具参数错误的低成本反馈**：参数非法 JSON 在各工具内捕获并作为
   `tool` 结果文本返回给模型自我修正，不崩溃也不盲目整轮重发模型请求。
8. **SSE 边界处理安全**：`choices` 为空数组的纯 `usage` chunk 可安全遍历跳过，
   `usage` 在判断 `choices` 之前独立读取；能识别流内 `{"error": {...}}` 帧。

---

## 2. A 类：协议正确性与运行生存性修复（P0，最高优先级）

这 5 项直接关系到 DeepSeek 思考工具调用能否稳定完成。建议最先落地。

### DS-A1【协议/思维链】DeepSeek 多轮工具调用必须保留并回传 `reasoning_content`（已完成代码，2027-01-01）

- **级别**：P0（已违反官方强制规则，存在 400 失败与推理链断裂风险）
- **官方依据**：DeepSeek 官方[思考模式](https://api-docs.deepseek.com/zh-cn/guides/thinking_mode)
  明确写明：
  > 携带了 `tools` 参数的请求，在后续所有请求中，必须完整回传 `reasoning_content`
  > 给 API——即使该轮模型未实际进行工具调用。若您的代码中未正确回传
  > `reasoning_content`，API 会返回 400 报错。
  同时规定无 `tools` 时 `reasoning_content` 不拼接进上下文。Anthropic 兼容文档
  （[使用 Anthropic API](https://api-docs.deepseek.com/zh-cn/guides/anthropic_api)）
  进一步说明：遗漏思考内容时服务端**可能**按工具调用 ID 尝试恢复，恢复不了返回
  400，“请勿依赖自动恢复”。
- **DSH 对照设计**：
  - `llm-deepseek`（Messages 协议）：`serialize.ts` 把历史 `reasoning` 序列化为
    `thinking` 块并附 `signature`；`translate.ts` 解析 `signature_delta` 并保存在
    `replayState`；无效签名仅告警省略签名而保留思考文本。
  - `pi-ai`（OpenAI Chat Completions 协议）：`openai-completions.js` 在
    `thinkingFormat === "deepseek"` 下回传 `reasoning_content`，并通过兼容开关
    `requiresReasoningContentOnAssistantMessages` 为缺失的 assistant 消息补
    `reasoning_content`。
- **景现状（已验证，两层都未给 DeepSeek 保留）**：
  1. **SSE 流式路径（主路径）不存**：`ChatCompletionStream` 在流里解析了
     `reasoning_`，但 `response()` 构造的 `message` 只有 `role/content/tool_calls`
     （`agent.cpp` 2655–2682 行）；`perform_openai_stream` 收尾时只在
     `settings.provider == "kimi"` 时把 `reasoning_content` 重新挂回 `message`
     （`agent.cpp` 2949–2961 行）。因此 DeepSeek 的 `history_` 和持久化历史里
     **从来就没有存下思维链**。
  2. **组装请求时再剥一层**：非流式 JSON 回退路径保留的原样 `message` 若含
     `reasoning_content`，也会在 `rebuild_messages` 中被
     `if (settings_.provider != "kimi") strip_reasoning_content(rebuilt);` 删掉
     （`agent.cpp` 8635–8637 行），而请求每次都固定携带 `"tools": tools`（8648 行）。
  - **为什么目前多数回合没报 400（推断，与官方机制一致）**：带 `tool_calls` 的
    assistant 消息有 `tool_call_id` 可供服务端尝试索引恢复；但没有 `tool_calls`
    的普通 assistant 文本回复（官方要求同样回传 reasoning）或被截断窗口保留的
    更早历史一旦服务端记录不可用，就会触发 400。且 400 不在景的重试码内，会直接
    终止整轮任务。
- **最小改法**：
  1. 请求组装层（配合 `ARCH-2` 的模型快照字段 `replay_reasoning`）对 DeepSeek 与
     Kimi K3 都保留 `reasoning_content`，删除主请求 `rebuild_messages` 里的
     `provider != "kimi"` 剥离；**仅在不带 tools 的纯文本压缩摘要请求中剥离**。
  2. `ChatCompletionStream::response()` 或 `perform_openai_stream` 对 DeepSeek
     也在 `!reasoning_.empty()` 时把 `reasoning_content` 写入 `message`；确保
     写入 `history_` 和持久化历史的 assistant 消息包含完整思维链。
  3. **存量旧历史兼容（需实测）**：本机已有会话历史中的旧 DeepSeek assistant
     消息没有存 `reasoning_content`，无法凭空还原原文。实现时须用真实
     `deepseek-flash` API 实测两种策略：a) 旧消息保持缺字段（看服务端能否按
     tool_call_id 恢复）；b) 对无字段的旧 assistant 消息补空串 `""`。按实测结果
     选不触发 400 且效果稳定的一种，并写入本文“实测记录”。
- **验收标准与测试**：
  - `agent_test.cpp` 假模型测试：第一轮模型返回带 `reasoning_content` + tool_call，
    第二轮捕获的请求 JSON 中该 assistant 消息完整带有相同 `reasoning_content`；
    普通文本 assistant 历史轮（无 tool_calls）同样带 `reasoning_content`。
  - 持久化恢复测试：保存会话 → 重建 Agent 恢复历史 → 下一次请求仍带思维链。
  - 真实 API 冒烟（临时 `JING_STATE_DIR`）：连续 5 步以上工具调用 + 新开会话
    第二轮追问均返回 200，不报 reasoning 相关 400。
- **实施与验证记录（2027-01-01）**：
  - `ChatCompletionStream::response()` 统一把非空 `reasoning_` 写入 `message`
    （不再仅限 Kimi）；`perform_openai_stream` 去掉只对 Kimi 回挂的分支；
    主请求 `rebuild_messages` 删除 `provider != "kimi"` 时的
    `strip_reasoning_content`（摘要路径剥离保留）。
  - 已通过：`--target libliui_jing_agent_test libliui_jing` 增量构建、定点测试
    `ctest -R '^jing\.agent$'`（新增 fake 模型测试覆盖 DeepSeek 工具轮与纯文本轮
    跨轮回传及历史存储），以及临时 `JING_STATE_DIR` + 本地假 SSE 服务的窗口级
    LAP 冒烟（回复正常上屏、无模型请求失败、`lap stop` 干净退出）。
  - **待真机实测补充**：存量旧会话历史本身未存 `reasoning_content` 时向真实
    DeepSeek 发送的行为边界（服务端恢复 vs 400）将在本批 P0 真机冒烟时用独立
    临时状态目录补测并记录回 §8；`DS-A4`（流中断半截 UI 清理）随重试批次跟进。

### DS-A2【超时/流式】模型流请求取消 120 秒总时长硬顶，改为“流空闲超时”（已完成，2027-01-01）

- **级别**：P0（长思考、max 档位、服务端排队场景下必然失败）
- **官方依据**：[限速与隔离 · 请求保活机制](https://api-docs.deepseek.com/zh-cn/quick_start/rate_limit)
  明确：推理开始前服务端持续发送 `: keep-alive` 注释，**最长 10 分钟未开始推理
  服务器才关闭连接**。
- **DSH 对照设计**：`llm-deepseek` 使用 `streamIdleTimeoutMs`（默认 `300_000`
  即 **5 分钟流空闲超时**），只限制相邻数据间隔，不设流式回复总时长上限。
- **景现状（已验证）**：
  - `AgentSettings::http_timeout_ms` 默认 `120000`（`agent.hpp` 226 行），全项目
    没有任何代码覆盖它（`grep` 仅见默认值与两处赋给 `http.timeout_ms`）；
  - `agent.cpp` 2474 行将 `http.timeout_ms` 传给网络层，而
    [`src/net/http.cpp`](../../src/net/http.cpp) 233 行把它设置为 libcurl 的
    **`CURLOPT_TIMEOUT_MS`**——这是整个请求从发起到流读完的**总时长硬上限**；
  - 后果：即便模型正在正常流式输出 token，满 120 秒也会被 curl 以超时掐断；
    超时又被归为可重试错误，最多额外重试 2 次（每次再等 120 秒重复失败），
    既浪费时间又重复发送输入。
  - `web_search`（`agent.cpp` 3022 行）也共用这个 120s 超时，而 Search/Fetch 与
    未来的 OCR/文档解析超时需求各不相同（见官方 OCR 总时长可达 180 秒、文档解析
    需按上传+解析时长设置）。
- **最小改法**（依赖 `ARCH-4` 的网络层小扩展）：
  1. 在 `libliui_net` 请求结构中增加 `idle_timeout_ms`（以及可选
     `connect_timeout_ms`），利用已有的 `CURLOPT_XFERINFOFUNCTION` 回调记录
     最近一次收到数据（含 keep-alive 注释字节）的时间戳，超过空闲阈值无进展才
     触发取消；`connect_timeout_ms` 映射 `CURLOPT_CONNECTTIMEOUT_MS`。
  2. 模型流请求默认改为：连接超时 15s、首字节前等待超时（或含 keep-alive 的
     空闲超时）600s 以内对齐官方 10 分钟保活、流式传输空闲超时 **300s**（无
     keep-alive 或断流 5 分钟无字节才判超时），**取消 120s 总时长上限**。
  3. 环境变量 `JING_HTTP_IDLE_TIMEOUT_MS` 允许高级用户覆盖；非流式短 REST 请求
     （如 `/models`、Search、Fetch）保留各自合理的总超时（如 20s–60s，文档解析
     另设更长时间）。
- **验收标准与测试**：
  - 网络层单元测试：假 HTTP 服务每隔 50ms 发一个字节持续超过设定的总时长上限
    但不触发 idle（测试中把 idle 设为 200ms），必须成功读完整流；反向测试假
    服务发出响应头后沉默超过 200ms，必须在 ~200ms 触发超时而非总时长。
  - 模型流超时与 `CURLOPT_TIMEOUT_MS` 解耦，且取消回调仍能立即中断流。
- **实施与验证记录（2027-01-01）**：
  - 采用**应用层零公共 ABI 方案**落地（不改动 `libliui_net` 公共 C ABI）：模型流请求
    将 `http.timeout_ms` 设为 1 小时兜底总上限，通过 `http->cancelled` 包装回调在
    libcurl `XFERINFOFUNCTION` 中检查自上次收到响应体字节（含 `: keep-alive`）以来
    的间隔，首字节前用 `model_first_byte_timeout_ms`（默认 600s），收到首字节后用
    `model_stream_idle_timeout_ms`（默认 300s）；超时原因与用户取消分开识别（用户
    取消返回“已取消”，空闲超时返回明确中文超时文本）。非流式 `http_timeout_ms`
    保持 120s 不变用于短请求。环境变量 `JING_MODEL_FIRST_BYTE_TIMEOUT_MS` 与
    `JING_MODEL_STREAM_IDLE_TIMEOUT_MS` 已接入 `main.cpp`。
  - 已通过：`jing.agent` 定点测试新增本地 POSIX socket SSE 服务两例真实 HTTP 流测试
    （① 流总时长 1.2s > 故意设小的 `http_timeout_ms=900ms` 但相邻字节 120ms < 空闲
    阈值 800ms，流完整读完且 `reasoning_content` 正确解析；② 发一帧后沉默，在设定
    400ms 空闲阈值附近触发“模型流空闲超时”而非等满 `http_timeout_ms=60s`），以及
    上述窗口级 LAP 假模型冒烟。

### DS-A3【终止语义】主循环正确处理 `finish_reason`（拒答、截断、空响应）（已完成，2027-01-01）

- **级别**：P0（安全拒答会把违规内容留在历史里；空响应与截断被误当成功）
- **官方依据**：[模型内容安全](https://api-docs.deepseek.com/zh-cn/guides/safety)：
  - Chat Completions 拒答结束形式为 **`finish_reason: "content_filter"`、
    `message.content` 为空字符串**（流式已下发的内容无法撤回）；
  - 官方明确要求：“**响应以拒答结束时，请删除已展示的回答，改为展示你的拒答
    文案**”；拒答前已消耗的 token 照常计费，安全审核 token 单列在
    `usage.completion_tokens_details.safety_tokens`。
  - `finish_reason: "length"` 表示达到最大输出长度被截断（`max_tokens` 官方
    上限 393216；不传时非思考默认 8K、思考默认 64K、`max` 默认 128K——因此景不传
    `max_tokens` 本身合法且默认不小，问题在截断后未处理）。
- **DSH 对照设计**：`translate.ts` 对拒答先 yield 最终 usage 再抛
  `CONTENT_REFUSED`，撤回已流式回复、不写入模型历史（单独存 `assistant/attempt`
  供审计），不执行其中的工具调用；空内容 `stop` 判为 `EMPTY_RESPONSE` 并默认
  重试；`max-tokens` 作为独立 `finish` 原因传给上层，参数 JSON 截断单独处理。
- **景现状（已验证）**：
  - SSE 解析器记录了 `finish_reason_` 并放进 `choice.finish_reason`
    （`agent.cpp` 2681、2792 行），但主循环 `agent.cpp` 8922 行只取 `message`
    并**直接 `append_history_message(message)`**，完全没读 `finish_reason`；
  - 结果：
    - `content_filter` 且内容为空 → 往历史写入一条空 assistant 消息，然后走
      `turn_finished` 当作成功完成；已流式显示的文本留在 UI 不撤回；
    - `content_filter` 但带了部分文本/工具调用 → 照常被保存甚至执行工具；
    - `length` → 截断的半截正文当最终回答，或把不完整的工具参数 JSON 交给工具
      报错却不告知模型“是因为长度截断”；
    - **空响应**：`content` 为空且无 `tool_calls` 时直接 `turn_finished` 返回
      `true`（8925–8937 行），不触发重试。
  - 注：摘要路径 `summary_response_text`（2522–2526 行）反而检查了 `length` 与
    `content_filter`——主路径反而漏了。
- **最小改法**：
  1. 主循环从 `(*response)["choices"][0]` 读取 `finish_reason`，在
     `append_history_message` **之前**分支处理：
     - `content_filter`：发出专用事件（新增或复用错误/拒答事件）让 UI 撤回本轮
       已流式追加的助手临时条目并替换为“内容被 DeepSeek 安全审核拒绝”提示；
       **不写入模型 `history_`**（如要审计可像 DSH 一样写独立非模型可见事件）；
       不执行任何工具调用；结束本轮并返回明确状态。
     - 无任何有效文本且无 `tool_calls`（空响应）：判为可重试 `EMPTY_RESPONSE`
       进入模型重试（`DS-A4`），不要先写空消息进历史。
     - `length`：如实写入已生成文本（若有 tool_calls 且不完整 JSON，不直接执行
       残缺工具），在下一轮前明确告诉模型“上一次输出因达到输出长度上限被截断，
       请分段续写”，同时 UI 状态栏提示 `length` 截断而非正常完成。
  2. usage 解析补充读取 `usage.completion_tokens_details.safety_tokens`（有则
     随用量事件展示/记录）。
- **验收标准与测试**：
  - 假模型/假 SSE 服务测试三种 finish_reason：断言 `content_filter` 时 `history_`
    不含该 assistant 回复、工具未执行、UI 收到撤回/拒答事件且 usage 仍记录；
    空响应触发重试而非直接 `turn_finished`；`length` 不静默当成功。
- **实施与验证记录（2027-01-01）**：
  - 重试循环内识别非 `content_filter` 的空响应并判为可重试 `EMPTY_RESPONSE`（把
    `response` 置为失败，重试耗尽走失败返回，绝不写入空 assistant 历史）；
    `content_filter` 直接跳出重试循环不盲重试。
  - 收尾处在 `usage` emit 后、`append_history_message` 前检查 `finish_reason`：
    `content_filter` 发明确拒答 error 事件并 `turn_finished` 返回 false（模型历史不
    含该回复、工具不执行）；`main.cpp` 窗口统一事件处理的 `error` 分支新增
    `live_assistant_.clear()` 清理未落盘流式预览；`length` 纯文本保留并提示发送
    “继续”；`length` 下参数 JSON 残缺（且非全空白）的工具跳过 `before_tool` 与
    `run_tool`，直接写入配对 `tool` 结果供模型修正（最多自动循环 2 次）。
  - 已通过：`jing.agent` 定点测试（含新增 3 组 fake 测试：空响应重试不入历史、
    拒答先报 usage 不入历史不重试、截断残缺参数 `before_tool_calls == 0` 且补齐
    配对 tool 结果后恢复）与 LAP 窗口级假模型冒烟（先发带独特标记的半截流式文本
    再 `content_filter` 结束：UI 快照中该标记文本为 0 残留、拒答提示存在）。

### DS-A4【重试/限流】尊重 `Retry-After`、退避封顶加抖动、重试语义不污染上下文（已完成，2027-01-01）

- **级别**：P0（高峰期/限流时容易把会话卡死十几分钟或反复撞墙）
- **官方依据**：
  - [网页搜索](https://api-docs.deepseek.com/zh-cn/guides/search)错误表明确：
    408/429/5xx 等待后重试，**402 余额不足先充值再重试**，其它 4xx 不改请求勿重试；
  - DeepSeek 对限流/过载响应会返回 `Retry-After`（DSH 代码显式解析该头）。
- **DSH 对照设计（`llm-retry` README）**：
  - normal 默认最多重试 5 次，覆盖 `EMPTY_RESPONSE`、`INVALID_TOOL_ARGUMENTS`、
    `RATE_LIMIT`、`SERVER`、`TIMEOUT`、`TRANSPORT`；退避 **500ms–10s 并带 10% 抖动
    （jitter）**；服务端提供的有效 `Retry-After` 优先于本地退避；重试事件在持久
    日志中留痕；支持可选 `always` 无上限模式供后台任务使用。
- **景现状（已验证）**：
  - `model_retry_limit = 2`（仅额外重试 2 次，共 3 次尝试）；
  - 退避计算为 `settings_.model_retry_backoff_ms << min(attempt-1, 10)`，默认
    800ms 起步、**无上限封顶**——左移上限 10 意味着单次退避可达 `800 × 1024 =
    819,200 ms`（**约 13.6 分钟**），虽然 sleep 循环能响应停止，但用户会盯着界面
    等很久；**无随机抖动**；
  - **完全不解析 `Retry-After` 响应头**（`agent.cpp` 中无相关字段读取）；
  - 重试判定 `model_error_retryable`（`agent.cpp` 575–586 行）靠**从错误文本里
    扫描十进制数字**猜 HTTP 状态码（如 408/429/5xx），错误体文案变化极易误判；
  - 若流式输出到一半断流（`libliui::net::perform_stream` 返回传输失败或流内错误），
    之前已经通过 `delta_callback` 推到 UI 的半截文本没有清理，重试成功后新旧两
    段文本叠加显示（**此条流中断 UI 表现建议实现前用假服务实测确认**）。
- **最小改法**：
  1. 先落地 `ARCH-3` 结构化错误（拿到准确 `http_status` 和响应头），不再解析
     字符串猜状态码；重试码集合对齐 `408/429/5xx` + 网络传输错误 + 空响应
     （`409/425` 对幂等性可疑的带工具轮次谨慎处理，优先只重试纯模型生成步骤）。
  2. 退避改为：基础 `initial_delay_ms`（默认 500–800ms）× 2^(n-1)，**封顶
     `max_delay_ms`（默认 15s–30s）**，乘上 **0.9–1.1 随机抖动**；若响应带合法
     `Retry-After`（秒数或 HTTP 日期，且不超过合理上限如 300s），优先按它等待。
  3. 默认额外重试次数提到 4–5 次（保留环境变量/`AgentSettings` 可配）；每次重试
     发出带尝试序号、原因码、等待毫秒数的结构化事件并写入会话日志，UI 显示
     “限流等待，Xs 后第 N 次重试”而非只有一串 HTTP 文本。
  4. 流式中途失败重试前，向 UI 发出本轮失败 attempt 的撤回/替换事件，确保界面
     最终只呈现一次完整回复。
- **验收标准与测试**：
  - 假 HTTP 服务连续 2 次返回 `429` 带 `Retry-After: 1` 后第 3 次返回 200：断言
    实际等待时间接近服务端指定值而非本地 800ms，且最终成功；
  - 连续 10 次 503：断言退避间隔不超过设定上限且两次运行间隔不完全相等（有抖动）；
  - 流中途断开测试：断言 UI 不残留半截重复回复。
- **实施与验证记录（2027-01-01）**：
  - 新增应用层内部结构 `ModelRequestDiagnostics`（零公共 ABI）：作为
    `perform_openai_stream` 第 5 个带默认值的可选输出参数填写（兼容所有旧调用点），
    记录 `http_status` / `transport_error` / `idle_timeout` / `has_retry_after` /
    `retry_after_ms` / `request_id`（`x-ds-request-id`、`request-id`、`x-request-id`）
    / `trace_id`（`x-ds-trace-id`）；非 2xx 错误文本附带 `request_id` 便于报障。
  - `main.cpp` 两处模型回调 lambda 在栈上建局部诊断对象传给 `perform_openai_stream`，
    调用后写回对应 `Agent` 的 `record_model_diagnostics`（`Agent` 在每次 `model_`
    调用前清零，无线程共享竞争；fake `ModelFn` 不写则走原字符串兜底分支，现有测试
    完全兼容）。
  - 有真实诊断时按 `http_status`（408/409/425/429/5xx）与 `transport_error` 精确判断
    重试；退避改为 `base << min(attempt-1, 8)` 并封顶 `model_retry_max_backoff_ms`
    （默认 15s）+ `std::mt19937_64` 10% 抖动；服务端有 `Retry-After` 数字秒头时优先
    使用（上限 120s）。`model_retry` 事件文案区分空响应/限流等待/请求失败并带
    `request_id`；`main.cpp` 在收到 `model_retry` 事件时清空 `live_assistant_`。
  - `model_retry_limit` 默认仍为 2（保留现有 defaults 断言；用户可用环境变量调大），
    但消除了原先退避左移到 819 秒（13.6 分钟）的风险。
  - 已通过：`jing.agent` 定点测试（新增 `Retry-After` 覆盖 8000ms 本地退避实际仅等
    ~120ms 即成功的测试、`http_status=400` 覆盖误导性错误字符串不重试的测试）与
    LAP 假模型“先空响应一次再正常回复”窗口冒烟（出现“模型 · 重试”条目且最终正常
    回复上屏）。流中途失败后半截 UI 撤回随重试清 `live_assistant_` 覆盖。

### DS-A5【错误与账号失效】401/402/403/429 明确分类，账号 401 引导重新登录（已完成，2027-01-01）

- **级别**：P0（影响 DeepSeek 账号主力的日常可用性）
- **官方依据**：官方错误码文档
  （[错误码](https://api-docs.deepseek.com/zh-cn/quick_start/error_codes)）与
  Search 错误表区分 401 无效 Key、402 余额不足、400 审核/参数、429 限流、5xx 服务
  异常。
- **DSH 对照设计**：`llm-deepseek` 将非 2xx 分类为稳定 code（`AUTH`、
  `QUOTA`、`RATE_LIMIT`、`CONTEXT_WINDOW_EXCEEDED`、`INVALID_REQUEST`、
  `SERVER`、`HTTP_<status>`），账号路由收到 401 通过凭据回调使旧授权失效并通知
  账号服务；`0.4.1` UI 已做错误码本地化原因展示（原始错误收进详情）。
- **景现状（已验证）**：
  - `perform_openai_stream` 非 2xx 一律拼成字符串 `"模型 API 返回 HTTP <code>:
    <body前2000字节>"` 返回（`agent.cpp` 2937–2940 行），UI 只能原样展示英文/JSON
    错误体；
  - 账号 token 过期或失效返回 401 时，`DeepSeekAccount`（
    [`deepseek_account.hpp`](https://github.com/wrz1911/jing/blob/main/src/deepseek_account.hpp)）不会自动把
    本地 token 标记失效，设置面板仍显示“已登录”，但所有模型与搜索请求持续 401，
    用户只能自己猜要去退出重登；且没有“优先使用 API key 还是账号 token”的显式
    开关——`append_auth_headers` 只要 `account_token` 非空就永远用账号 token，
    忽略已配置的 `api_key`。
- **最小改法**：
  1. 基于结构化 `http_status` 生成错误码（`auth` / `quota` / `rate_limit` /
     `context_length` / `invalid_request` / `content_risk` / `server` / `network`），
     UI 显示中文原因摘要 + 可展开原始错误详情；402 明确提示“DeepSeek 账号余额
     不足，请充值后重试”，且不重试。
  2. 401 处理（注意防误删）：仅当本次请求发出的 token 与 `DeepSeekAccount` 当前
     存储的 token 相同时（比较快照，防止旧请求把刚登录的新 token 清掉），才把
     账号标记为“登录已失效（401）”，设置账号页显示“重新连接 DeepSeek 账号”按钮
     与醒目提示；提供“本次会话改用 API key”的回退入口（有 key 时）。
  3. 设置面板增加显式“认证方式：自动（账号优先）/ 仅 DeepSeek 账号 / 仅 API Key”，
     让持有 API key 的用户不被失效的登录态卡死。
- **验收标准与测试**：假服务返回 401/402/403/429/400 Content Exists Risk 时，
  错误码、重试决策、UI 中文提示分别符合预期；旧请求迟到 401 不清除新登录 token。
- **实施与验证记录（2027-01-01）**：
  - 非 2xx 错误保留 `模型 API 返回 HTTP <code>` 兼容前缀并加中文原因与建议（详情
    有界截断至 600 字节，附 `request_id`）；`ModelRequestDiagnostics` 内存记录本次
    `used_account_token`（不写日志），两处模型 lambda 在收到 401 诊断后调用新的
    `DeepSeekAccount::invalidate_rejected_token`（`mutex_` 内比较 token 相等才清除
    并 `save()`，持久化 `auth_invalid_reason`，登录成功/退出清除；旧 token 迟到 401
    直接返回 false 不清新登录）。
  - 新增 `app_settings.deepseek_auth_mode`（`auto`/`account`/`api_key`）与账号页
    三档按钮 + World 按钮 `jing.settings.auth_mode.{auto,account,key}`（鼠标点击与
    LAP `act` 共用 `settings_action`），`build_model_request` 统一按 `auth_mode`
    过滤凭据与本地缺失提示；`SessionStore::app_setting` 补 `recursive_mutex` 读锁。
  - 已通过：`jing.agent` C++ 定点测试（402 中文“余额不足”分类、`api_key` 模式服务端
    只收到 Bearer key 而无 `x-dsh-auth-token`、`account` 模式无凭据本地拦截零网络请求）；
    新增独立集成脚本 `tests/jing/test_jing_auth_401.py`（临时状态目录预置假账号 token +
    假 401 HTTP 服务 + `--mode rpc` 真实进程，验证确实发送账号头后 401 自动清空本地
    token、持久化 `auth_invalid_reason` 且 RPC 输出含“鉴权失败”，PASS）；
    LAP 窗口冒烟通过 `act` 点击 `.auth_mode.key` / `.auto` 验证选中状态刷新与 SQLite
    `deepseek_auth_mode` 持久化正确（PASS，无残留进程）。

---

## 3. B 类：DeepSeek 公开 API 能力快赢（P1，改动小收益大）

以下能力全部是 **DeepSeek 官方公开 API**（不依赖 Harness 私有扩展），景用现有
`Chat Completions` 协议即可直接调用。

### DS-B1 接入 `GET /models` 动态模型发现与能力元数据（已完成，2027-01-01）

> **线上 `/models` 实测快照（2027-01-01，`GET https://api.deepseek.com/models` 返回 200）**：仅含 `deepseek-flash` 与 `deepseek-v4-pro` 两个 id。`deepseek-flash`：`context_window=1048576`、`max_output_tokens=393216`、`input_modalities=["text","image"]`、`output_modalities=["text"]`、`api_capabilities.anthropic_messages.system_prompt_update="in-history"`、`tool_update="addition-only"`；`deepseek-v4-pro`：`context_window=1048576`、`max_output_tokens=393216`、`input_modalities=["text"]`、`system_prompt_update="leading-only"`、`tool_update="leading-only"`。即 **flash 有原生视觉能力而 v4-pro 是纯文本**，且窗口为 1M 而非旧值。
- **官方依据**：[获取模型列表](https://api-docs.deepseek.com/zh-cn/api/list-models)
  （`GET https://api.deepseek.com/models`）每个模型返回：
  - `id`、`name`（展示名，如 `DeepSeek-V4.1-Flash`）；
  - `context_window`（1048576）、`max_output_tokens`（393216）；
  - `input_modalities`（`["text","image"]` 或 `["text"]`）、`output_modalities`；
  - `effort.supported_levels`（`["low","high","max"]`）与 `default_level`；
  - `api_capabilities.anthropic_messages.system_prompt_update` / `tool_update`。
  支持 `Authorization: Bearer <API_KEY>`；DSH 账号模式下使用 `x-dsh-auth-token`
  （景账号接口已验证网关支持 `x-dsh-auth-token`）。
- **DSH 对照设计**：
  - 首次访问最长等待 `modelsTimeoutMs`（默认 5s），随后每 `modelsMaxAgeMs`
    （默认 10 分钟）后台自动刷新；失败或空列表保留上一份缓存，无缓存时退回内置
    兜底目录（`deepseek-flash` + `deepseek-v4-pro`）；401 只让本次刷新失败；
  - **列表缓存按凭据哈希区分**（不同账号 token 缓存各自列表，支持官方按账号灰度
    开放新模型）；
  - 请求 `max_tokens` 默认不超过服务端 `max_output_tokens`；纯文本模型（不在
    `input_modalities` 里声明 `image`）对图片输入给稳定占位文本而不是把图塞过去；
  - 列表未列出的模型 id 在手动请求时仍允许透传（不硬卡目录）。
- **景现状（已验证）**：模型菜单数组与 `model.set` 枚举写死 3 款模型
  （`main.cpp` 525–526 行、8154 行），其中数组名还叫 `kDeepSeekModels` 却装着
  `kimi-k3.1-pro`；没有调用 `/models`；`context_window_tokens` 固定不随模型变化。
- **最小改法**：
  1. 新增 `model_catalog.cpp/hpp`（配合 `ARCH-2`）：负责拉取 `/models`、解析上述
     字段、维护 `{凭据摘要哈希 -> 缓存列表与时间}`、后台定时刷新与内置兜底。
  2. 模型菜单改为从 `ModelCatalog` 动态渲染（同时列出内置的 Kimi 模型与
     `/models` 返回的 DeepSeek 模型，或分组显示）；`model.set` 不再限制死枚举，
     允许目录中模型及显式手填 id；模型按钮旁显示可选角标（若有）或展示名。
  3. 每次解析 `ModelProfile` 时用目录条目填充 `context_window`、`max_tokens`
     （取默认与 `max_output_tokens` 合理值）、`supports_image`、思考默认档位。
- **验收标准与测试**：本地假 `/models` 服务测试首次加载、10 分钟刷新、失败回退
  缓存、不同 token 缓存隔离；真实 DeepSeek 环境一次拉取确认能看到官方当前模型。

> **实施记录（2027-01-01）**：新增 `model_catalog.hpp/.cpp`（`ModelCatalog` +
> `ResolvedModelProfile` 轻量快照，对应 `ARCH-2` 应用层部分）并接入 `Agent`
> `context_window_provider`、GUI 动态模型菜单（自适应高度与分组间距、视觉角标、World
> `jing.model_option.<model_id>` ID 保持不变）、World `model.set`/`model_option` 与 RPC
> `settings.set` 手填模型 id 放开；同步修复 `fallback_models` 只改 model 名导致端点/凭据
> 与消息不联动的问题（`rebuild_messages` 重建 + 模型 lambda 按 `request.model` 校正
> provider）。磁盘缓存 `model_catalog_cache.json` 以不可逆 FNV-1a 哈希键分桶，`0600` 权限、
> 不含明文 token。验证：`ctest -R '^jing\.agent$'` 1/1 通过（含 TTL 过期、500/空列表失败
> 保留缓存、不同 token 隔离、磁盘重载不含 token、窗口驱动与 fallback 切 Kimi 剥离 reminder
> 测试）；新增 `tests/jing/test_jing_model_catalog.py` PASS（真实 RPC 拉 `/models` 落盘、
> 灰度模型 `context_window=77777` 驱动 usage 窗口、手填合法 id 成功与非法换行 id 拒绝）；
> 3 个既有 Python 脚本回归 PASS；LAP 窗口冒烟确认 `/v1/models` 自动推导拉取、菜单动态出现
> 远端模型与手填模型、bounds 零重叠，并实际发送消息验证请求模型变为 `ds-menu-vision`；
> 抓取窗口截图人工复核并优化了“思考强度”分组间距。真实官方 `/models` 拉取此前已实测 200
> （`deepseek-flash` 与 `deepseek-v4-pro`）。至此 B 类 `DS-B1`～`DS-B7` 七项全部完成。

### DS-B2 新增 `web_fetch` 工具（Fetch API）并修复 `web_search` 信息损失（已完成，2027-01-01）

- **官方依据**：
  - [网页抓取](https://api-docs.deepseek.com/zh-cn/guides/fetch)：`POST
    https://api.deepseek.com/v1/tools/fetch`，body `{"url": "<http(s) URL>"}`，
    返回 `{"title": "...", "content": "<Markdown 正文>"}`，Bearer 鉴权；
  - [网页搜索](https://api-docs.deepseek.com/zh-cn/guides/search)：Search API
    请求支持 `type`（`text` / `text_to_image` / `image_to_image`）、`query`
    （支持 `site:`、`-site:`、引号等操作符）、`count`（1–50，默认 10）、
    `ori_question`（触发搜索的用户原始问题，帮助理解意图）、`need_content`
    （true 时在 `content` 返回正文）；结果中 `summary` 为 600–800 字符的长摘要，
    官方标注“适用于给模型阅读”（`snippet` 只有 100–200 字符）；账号 QPS 上限 100；
  - **计费差异（重要）**：客户端直调 Search API **按成功请求收费，5 元/1000 次**
    （仅 200 且 `results` 非空计费），不按条数计费；Fetch 的错误与计费细节以官方
    页面为准（实现前再核对一次 Fetch 计费小节）。
- **DSH 对照设计**：提供成对工具 `web_search` 与 `web_fetch`；`web-deepseek-api`
  中 Search API 支持 `count`（最多 50）、`ori_question`（截取用户问题前 128 字符）、
  `searchRequestsPerSecond` 客户端限流、独立配置 `fetchBaseURL`/`fetchApiKeyEnv`。
- **景现状（已验证）**：
  - 没有网页抓取工具，模型读全文只能靠 `shell` 跑 `curl`（触发 shell 审批、带回
    HTML 标签/脚本垃圾）或屏幕 OCR；
  - `web_search` 写死 `{"query": q, "count": 10, "need_content": false}`，未传
    `ori_question`（`agent.cpp` 3006–3010 行）；
  - **`summary` 被 `truncate_text(summary, 800)` 按字节截断**（`agent.cpp` 3093 行）：
    UTF-8 中文每字 3 字节，**600–800 字的中文长摘要会被砍到只剩约 260 字**；
  - 工具描述未提示模型可以使用 `site:` 等搜索操作符（`agent.cpp` 1423–1432 行）。
- **最小改法**：
  1. 新增内置工具 **`web_fetch`**（参数 `url` 必填，可选 `max_chars` 默认如 20000
     按字符截断）：调用 `POST /v1/tools/fetch`，复用 DeepSeek 凭据但**不弹 shell
     审批**（与现有 `web_search` 一致，属只读外部获取，结果提示模型按外部不可信
     数据处理并引用 URL）；超长正文可存入 `artifact` 并返回前部预览 + `artifact_id`
     （复用景现有 artifact 机制，避免一次塞爆上下文）。
  2. 修 `web_search`：`summary` 不再用 800 字节截断（改为按 Unicode 码点最多
     800–1000 **字符**或直接保留完整 `summary`，合并总数仍限制 10 条）；请求体
     增加 `ori_question`（从当前回合用户愿望文本截取前 128–500 字符，通过参数或
     运行时上下文传入 `perform_web_search_query`）；给 `web_search` 增加可选参数
     `count`（1–50，默认 10）和可选 `need_content`（默认 false，说明开启后单条
     返回正文片段更长）；工具描述补充 `site:example.com` 等常用语法示例。
  3. 给 Search/Fetch 设置独立的短超时（如 30s，不复用模型长流超时），429 按
     `DS-A4` 的 `Retry-After` 重试；搜索结果为空数组时明确提示“未找到结果（本次
     按官方规则不计费）”。
- **验收标准与测试**：假 Search/Fetch HTTP 服务测试 URL、参数与鉴权头正确；
  600 字中文 `summary` 完整进入模型工具结果（不再被砍成 260 字）；`web_fetch`
  返回 Markdown 正文（本版按 `max_bytes` 有界截断直接返回模型，未额外引入
  artifact 写入链路，避免半成品跨层依赖；`max_bytes` 最大 100000 字节可调大）。
- **实施与验证记录（2027-01-01）**：
  - 工具总数基础项由 64 增至 65（新增 `web_fetch` schema 并接入 `run_tool`）；
    `web_fetch` 走 `settings.fetch_endpoint`（默认官方 `/v1/tools/fetch`，支持
    `JING_FETCH_ENDPOINT` 覆盖），60s 独立超时、`follow_redirects=false`、复用
    `append_auth_headers` 与模型凭据一致；拒绝非 http(s)、>8192 或含 `@` userinfo
    的 URL；错误按 401/402/429 给中文提示。
  - `web_search` 支持 `count`（1–50）、`ori_question`（可选字符串）、`need_content`
    （布尔，true 时附正文节选），`summary` 改为 `truncate_text(summary, 2400)` 并保留
    UTF-8 边界，合并上限 `max(10, count)`；工具描述补充 `site:` 搜索语法。
  - 已通过：增量构建 `--target libliui_jing_agent_test libliui_jing` 与定点测试
    `ctest -R '^jing\.agent$'`；新增独立脚本 `tests/jing/test_jing_web_tools.py`
    实跑 **PASS**（本地单一假服务同时模拟模型/Search/Fetch，经 RPC 驱动三轮模型
    验证 `web_fetch` schema 下发、Fetch 干净 Markdown 回到 tool 消息、Search 收到
    `count=5` 与 `ori_question`、600 字中文 summary 完整 600 字回到模型未截断）。

### DS-B3 接入免费原生会话标题（`title: {"enabled": true}`）（已完成，2027-01-01）

- **官方依据**：[会话标题](https://api-docs.deepseek.com/zh-cn/guides/conversation_title)
  ——**Chat Completions 支持**：请求加 `"title": {"enabled": true}`，模型回答时
  顺带生成标题，**无需额外请求、标题不计费**；流式在最后一个 chunk 的 `delta.title`
  中返回。官方建议只在会话第一次请求开启（回答结束后服务端最多等标题 5 秒），
  拒答/出错时可能不带标题，需自行兜底。
- **景现状（已验证）**：会话标题只取用户首条消息的前 **24 个 Unicode 字符**
  （`session_store.cpp` 268 行 `session_title_from`），无语义总结。
- **最小改法**：
  1. 判定“会话首次模型请求”（如当前会话还没有任何 assistant 事件，或尚未
     记录过已获取原生标题标志）时，在请求 JSON 加 `"title": {"enabled": true}`。
  2. SSE 解析器在 `delta` 中识别 `delta.title`（字符串且非空），保存到
     `title_` 字段并随 `response` 的 `message.title` 或顶层可选字段返回；在
     `run_turn` 完成时若拿到非空标题且该会话仍是默认/初始标题，则调用
     `SessionStore` 更新会话标题并刷新左栏列表与 World `jing.window` 描述。
  3. 兜底：未返回标题（拒答、超时、旧会话非首轮）时继续用现有 24 字截断，不报错。
  4. 注意：DSH 的 `in-history` 压缩等场景不要求标题，开启标题会让最后一个响应
     稍等（最多 5s），因此严格只在首轮开启一次。
- **验收标准与测试**：假 SSE 最后一个 chunk `delta` 携带 `title` 时，断言会话
  标题更新为模型返回值，且第二次请求不再带 `title.enabled`；无 `title` 字段时
  回退正常不报错。真实 API 验证一次首轮标题生成（留待目标机真机冒烟阶段执行）。
- **实施与验证记录（2027-01-01）**：
  - `ChatCompletionStream` 新增 `title_` 解析 `delta.title` 并写入 `result["title"]`；
    `run_turn_impl` 在首轮且 `history_` 尚无 assistant 消息的首个模型请求设
    `request["title"]={"enabled":true}`，拿到非空标题调 `settings_.native_title` 回调
    （防重复只调一次）；RPC 与窗口工厂（按 `tag->id`）绑定 `rename_session` 改库更新标题，
    未返回时不回调沿用原 24 字兜底。
  - 已通过：`jing.agent` 定点测试（fake 首轮带 `title.enabled`、回调一次、次轮不带 +
    本地 SSE 服务 `delta.title` 解析测试）与 LAP 窗口端到端冒烟（假服务最后一个 chunk
    带 `delta.title="景的原生标题"`：验证请求发出了 `title.enabled=true`，且窗口
    `observe.snapshot` 快照中出现了新会话标题“景的原生标题”，无残留进程）。
    真实 DeepSeek API 免费标题端到端验证留待目标机实测批次少量串行执行。

> **补充限制（2027-01-01 线上实测）**：`deepseek-v4-pro` 不支持 `title.enabled`（返回 400），现按 `model_supports_native_title` 仅对 `deepseek-flash` 系开启并带 400 自动移除重试兜底。

### DS-B4 压缩摘要请求治理（保留 tools 缓存前缀但 `tool_choice="none"`、放宽输出上限）（已完成，2027-01-01）

- **景现状（已验证，`agent.cpp` 6030–6100、8725–8745 行）**：
  - 压缩摘要请求 `summary_tools` 塞入了**全部 64 个基础工具 + 动态工具 schema**
    （`tools_description()` + `dynamic_tools()`）；
  - `max_tokens` 硬编码 **`2048`**，一旦模型摘要超过 2048 token 触发
    `finish_reason == "length"`，摘要直接判失败（`agent.cpp` 2521–2523 行）；
  - 摘要带 `tools` 还可能让模型真的返回 `tool_calls` 而无正文，被判“摘要为空”；
  - 摘要同样受 120s 总超时限制（`DS-A2` 修后会好转）；
  - 自动压缩失败后，`context_history` 截断分支与上下文溢出重试分支会**直接缩小
    历史窗口丢弃旧消息**（虽有 system 提示说可用 `session_search` 找回，但模型
    推理上下文已不完整）。
- **DSH 对照设计**：压缩策略显式保证 `contextWindow` 给摘要留足 `minSummaryTokens`
  与输出余量；摘要按明确预算生成，摘要请求标记用途 `purpose: 'compaction'`；
  摘要质量与保留比例（`retainTail`）绑定配置校验。
- **最小改法（2027-01-01 调研深化修正）**：
  - **修正原“去掉全量 tools”建议**：读源码确认原实现故意让摘要请求带上与主请求相同
    的 `tools` schema，使摘要请求的 `system+tools+历史前缀` 成为真实请求的精确前缀以
    **命中已落盘的上下文硬盘缓存**。删掉 `tools` 反而破坏该缓存前缀，因此保留 `tools`
    不动；真正需要消除的风险是“摘要请求意外调用工具”，故用官方 `tool_choice: "none"`
    强制不调用任何工具（既保住前缀，又杜绝因返回 `tool_calls` 无正文而报“摘要为空”）。
  - `max_tokens` 从硬编码 2048 改为可配置 `summary_max_tokens`（默认 **8192**，
    环境变量 `JING_SUMMARY_MAX_TOKENS` 允许 1024–65536），消除 2048 长度截断导致的
    “摘要被截断”失败。
- **验收标准与测试**：断言摘要请求 `tool_choice` 为 `"none"`、保留 `tools` 前缀字段、
  `max_tokens` 默认 8192；既有压缩/分段合并/缩减摘要测试全部继续通过。
- **实施与验证记录（2027-01-01）**：已按上述修正方案落地；已通过增量构建
  `--target libliui_jing_agent_test libliui_jing` 与 `ctest -R '^jing\.agent$'`（新增
  摘要 `tool_choice=="none"`、`max_tokens==8192`、含 `tools` 前缀断言，且既有全部压缩/
  摘要相关 fake 测试原样通过，未跑全量测试）。

### DS-B5 对齐 DeepSeek 原生 `latest_reminder` 用户元信息角色与 system 边界（已完成，2027-01-01）

- **官方依据**：[用户元信息标记](https://api-docs.deepseek.com/zh-cn/guides/latest_reminder)
  ——Chat Completions 与 Messages API 均支持：
  - `{"role": "latest_reminder", "content": "YYYY-MM-DD,星期X,<location>,Web,中文"}`，
    放在所属 `user` 消息**紧前方**；`<location>` 可为空字符串，`platform` 取
    `App` 或 `Web`；
  - 官方建议每轮携带并**随历史一起回传之前各轮的消息**（不回传会降低上下文缓存
    命中）；`content` 必须是字符串（否则 422），格式错返回 400；**后面必须紧跟
    一条 `user` 消息**（不能放在 `tool_use`/`tool_calls` 与 `tool_result` 之间）。
- **关联事实**：官方 `/models` 示例中 `deepseek-v4-pro` 的
  `api_capabilities.anthropic_messages.system_prompt_update` 是 **`leading-only`**
  （只把开头 system 当提示更新），`deepseek-flash` 是 `in-history`（最新 system
  消息更新当前生效 system 提示）。景目前对两种模型都在历史末尾放 `role: system`
  消息。
- **景现状（已验证）**：`agent.cpp` 8484–8565 行每步生成一条末尾
  `{"role": "system", "content": "当前时间：YYYY-MM-DD HH:MM:SS ...（含秒）..."}`。
- **最小改法**：
  1. 把日期/星期/语言/平台改为官方 `latest_reminder` 格式，**放在每个真实 `user`
     消息（愿望）紧前面**，内容按“轮”固定（格式 `YYYY-MM-DD,星期X,,App,中文`，
     不带秒级时间戳），并随 `history_` 一起持久化与回传（保证落盘缓存单元可复用）；
  2. 工具循环中的每步动态信息（上次请求 `prompt_tokens` 用量、待办清单变更提示）
     保留在末尾一条消息，但需用假模型或真机验证：DeepSeek Chat Completions 在
     `tools` 循环中末尾放 `role: system` 还是把上下文状态放进当前最后一个非
     工具冲突位置更稳（**待实测** DeepSeek 是否接受末尾 system 及其指令遵循度；
     如不稳定可改为轻量 `user` 包裹或仅在有显著变化时更新待办提示）；
  3. 不要把 `latest_reminder` 插入到 `assistant(tool_calls)` 与 `tool` 结果之间，
     也不要让历史截断在 `latest_reminder` 与其配对的 `user` 之间切开（扩展现有
     `context_history` 的孤儿消息跳过规则）。
- **验收标准与测试**：断言每个 `latest_reminder` 后紧跟 `user` 且不含秒级时间戳，
  截断后首条非 system 消息不会单独剩一个 `latest_reminder`；真实 API 验证 200
  不返回 400/422。

> **实施记录（2027-01-01）**：已实现配对持久化（仅对 `model_supports_latest_reminder`
> 白名单模型写入 `history_`，`rebuild_messages` 再按 `active_model` 动态过滤并跳过孤儿，
> `context_history` 预算计入 reminder 并保护配对）。**线上真实 API 实测重要修正**：
> `deepseek-v4-pro` 并不支持 `latest_reminder`（服务端明确返回 400 `The latest_reminder
> message is unavailable for model deepseek-v4-pro. Please use deepseek-flash instead.`），
> 因此增加了 `deepseek-flash` 系白名单 + 按 `active_model` 过滤（含 fallback 切换）+
> 收到 `latest_reminder` 相关 400 时本回合自动剥离重试一次三重保护。末尾 `role: system`
> 动态状态块在 `deepseek-flash` 与 `deepseek-v4-pro` 上实测均返回 **200**（不返回 400/422），
> 故保留末尾 system 方案不改。

### DS-B6 凭据与 origin 绑定、稳定匿名 `user_id` 与真实客户端 `User-Agent`（已完成，2027-01-01）

- **官方依据**：[限速与隔离](https://api-docs.deepseek.com/zh-cn/quick_start/rate_limit)
  说明公开参数 **`user_id`**（Chat Completions 顶层字段）用于内容安全隔离、
  **KVCache 隔离**、调度隔离；建议仅字母数字/`_`/`-`、≤512 字节、不含隐私。
- **DSH 对照设计**：凭据服务按目标 URL origin 决定是否释放 API key / 账号 token
  （密钥只发给该 baseURL 所属 origin，拒绝内嵌凭据 URL 与重定向）；账号 token 有
  `inferenceOrigin` 限制；发送 Harness home 级**稳定匿名 UUID** 作为用户标识；
  发送明确的 `User-Agent`（`product/version (+url)` 形式）。
- **景现状（已验证）**：
  - `build_model_request` 只要非 Kimi 就用 `settings.endpoint`（可由 `JING_ENDPOINT`
    或 `--endpoint` 改成任意第三方 URL），`append_auth_headers` 直接发
    `account_token` 或 `api_key`——**若用户为调试把 endpoint 指到第三方代理，账号
    token 会原样发给该第三方**（虽已关闭重定向，但首跳就已外发）；
  - 模型请求 `User-Agent` 写死为 `Mozilla/5.0 ... Chrome/130.0 ...` 浏览器 UA
    （`agent.cpp` 2460 行），同时又带 `x-client-platform: desktop-linux`，身份
    信号互相矛盾；
  - 未发送 `user_id`。
- **最小改法**：
  1. **凭据 origin 守卫**：`account_token` 仅允许发往官方许可的 DeepSeek origin
     （默认 `https://api.deepseek.com`，或官方文档认可的子域），若 `endpoint`
     指向非官方主机而持有的是账号 token，则拒绝发送账号 token 并给出明确错误
     （提示改用该网关自己的 API key）；API key 仅对配置的 `endpoint` 所属 origin
     释放（自洽一致，不为别的 origin 取 key）。
  2. `User-Agent` 改为 `libliui-jing/<version> (Linux; Wayland)` 之类的明确客户端
     标识（版本号可复用 `x-client-version` 来源）。
  3. 生成并持久化一个**状态目录/安装级稳定匿名 UUID**（去掉花括号，符合
     `[A-Za-z0-9_-]` 字符集），作为每次 DeepSeek 请求的顶层 `"user_id"` 发送；
     **同一安装所有会话共用一个 `user_id`**，避免按 `user_id` 的 KVCache 隔离把
     公共 system/tools 缓存切碎（**此点与 KVCache 隔离的实际效果可在接入后观察
     缓存命中率验证**）。
- **验收标准与测试**：断言非官方 `endpoint` + 账号 token 被拒绝且请求未发出；
  不同会话请求 `user_id` 一致且不含路径等隐私；`User-Agent` 不再是 Chrome UA。

> **实施记录（2027-01-01）**：全部落地并验证（`ctest -R '^jing\.agent$'` 通过、前序两个
> Python 脚本回归 PASS、LAP `--wish` 真实窗口冒烟确认 UA=`libliui-jing/0.4 (Linux; Wayland)`、
> 顶层 `user_id` 与 `system → latest_reminder → user` 序列正确，线上真实 API 验证 `user_id`
> 与 `latest_reminder` 组合返回 200）。`endpoint_allows_account_token` 支持剥离端口、拒绝
> `@` userinfo 与后缀仿冒域名。

### DS-B7 可观测性与诊断：记录官方请求/追踪 ID、缓存命中率与用量口径（已完成，2027-01-01）

- **DSH 对照设计**：`llm-deepseek` 从响应头读取 `x-ds-trace-id` 与 `x-ds-request-id`
  （后备读取 `request-id`、`x-request-id`、`x-deepseek-request-id`），无论成功或
  失败（含流超时/中断/协议错误）都随该次尝试记录进会话日志，供用户报障定位。
- **景现状（已验证）**：`libliui_net` 已收集响应头（`src/net/http.cpp` 有
  `CURLOPT_HEADERFUNCTION write_headers`），但 `perform_openai_stream` 未提取任何
  追踪头；用量事件有 `prompt_tokens`、`completion_tokens`、`cached_prompt_tokens`，
  但展示层没有直接算缓存命中率，重试消耗也没有单独汇总（失败尝试的 token 消耗
  不可见）。
- **最小改法**：
  1. 提取 `x-ds-request-id` / `x-ds-trace-id`（及后备头）写入每次模型尝试事件
     （成功、失败、重试均记录），错误展示详情里带上这两个 ID 方便用户复制给官方。
  2. 用量面板/状态栏补充：`缓存命中率 = hit / (hit + miss)`（DeepSeek Chat
     Completions 返回 `prompt_cache_hit_tokens` 与 `prompt_cache_miss_tokens`，
     优先读这两个字段算分母，比单看 `prompt_tokens` 推算更准）、本回合累计输入/
     命中/输出 token 与失败尝试次数。
- **验收标准与测试**：假服务响应头带 `x-ds-request-id: test-123` 时断言错误与
  usage 事件包含该 ID；缓存命中百分比计算分母正确。

> **实施记录（2027-01-01）**：已实现 `x-ds-request-id` 全后备链（含 `x-deepseek-request-id`）
> 与 `trace_id` 提取、传输失败也预填 `used_account_token`（仅内存、不写日志）、每次尝试
> 快照列表 `last_turn_attempts()`（清空 token）、`usage` 事件携带 `request_id`/`trace_id`/
> `turn_attempts`/`turn_failed_attempts`、重试与最终错误事件附带双 ID，GUI 回合统计命中率
> 分母优先 `hit+miss` 并展示失败尝试次数与 `request_id`。验证：`ctest -R '^jing\.agent$'`
> 1/1 通过；新增 `tests/jing/test_jing_observability.py`（RPC 端到端，含 500 重试→200 成功→
> 400 最终失败与 token 不外泄断言）PASS；`test_jing_web_tools.py`/`test_jing_auth_401.py`
> 回归 PASS；LAP 窗口冒烟构造 `hit=800, miss=200, prompt_tokens=1200` 验证统计文本显示
> `(80%)` 而非 `(66%)` 且含 `失败尝试 1` 与 `request_id`，确认分母正确。

---

## 4. C 类：多模态、文档与高级 DeepSeek 能力（P1.5 / P2）

### DS-C1 图片输入按模型能力自动开启 + 官方像素/token 预算 + 放开工具图片 + 历史图片 offload（已完成，2027-01-01）

- **官方依据**（[图像理解](https://api-docs.deepseek.com/zh-cn/guides/vision)，
  **Chat Completions 原生支持**）：
  - `deepseek-flash` 支持图片（JPEG/PNG/GIF/WebP），`deepseek-v4-pro` 官方列表
    `input_modalities` 仅为 `["text"]`；
  - 格式为标准 OpenAI `image_url`（`data:...;base64,...` 或外部 `https://` URL），
    支持 `detail` 字段：`"low"`（缩到 512×512 更省更快）/ `"high"` 或 `"original"`；
  - 官方视觉 token 规则：小图（小于约 544×544）等比放大，大图等比缩到总像素约
    **1300×1300**，**每张图最多约 1024 token**；
  - 限制：内联请求体总大小 **48 MiB**；base64/URL 单图最大 **32 MiB**；`file_id`
    单图可达 **64 MiB**；单请求最多 **600** 张图；**15 张及以上时图片单边最长
    4096 像素**（少于 15 张单边最长 8192 像素）；
  - 位置规则：图片可出现在 **`user`、`system` 和 `tool`（工具结果）**消息中；
    **`assistant` 消息携带图片会返回 400**。
- **DSH 对照设计（值得借鉴的核心）**：
  - 按模型目录 `inputModalities` 决定能否发图；纯文本路由收到图片自动替换成稳定
    文本占位符（保留附件 id、尺寸、路径信息）而不是报错或硬塞图；
  - 请求前按视觉网格（14px patch、3:1 降采样、单图最多 1024 token）把图片缩放成
    **确定性的请求版本**（例如 16:9 发约 1708×961 对应网格，正方形约 1302×1302；
    alpha 图用 WebP，不透明图用 JPEG 质量阶梯 85/75/60 向目标体积收敛），确保同一
    张图每次编码出的字节完全一致（否则图片块字节变了会影响缓存单元匹配）；
  - 每张保留图片前附一小段文本句柄（附件 id + 实际发送尺寸 + 可读路径），让模型
    知道图是什么、原图在哪；
  - **分阶量子 offload 保护缓存**：图片超预算时不每加一张图就挤掉最旧一张（那样
    每步历史都在变），而是按**固定步长量子**（如数量按 20 张一档、字节按 64 MiB
    一档）把最旧前缀的一批图片一次性替换为占位文本，减少抖动次数；
  - 每张图片硬上限 32 MiB，请求图片总预算与数量高水位（默认参考：Files 模式
    128 MiB / inline base64 模式 20 MiB、600 张）。
- **景现状（已验证）**：
  - `encode_media_messages`（`agent.cpp` 8251 行）调用 `main.cpp` 24390 行的
    `media_encoder`，编码结果本身是标准 `image_url` base64（格式正确）；
  - 但开关是全局环境变量 `JING_MODEL_IMAGE=1`（`main.cpp` 24380 行），不设就一律
    报“当前模型未启用原生图片输入”；设了之后不区分模型是不是纯文本；
  - 强制 `message.role == "user"`，非 user 带 media 直接报错（`agent.cpp` 8262 行），
    **不允许 `tool` 消息返回图片**——而景本身有 `desktop_observe` 屏幕捕获工具，
    却无法把截屏图片直接作为工具结果喂给模型看，只能先存 artifact 再让用户手动
    以图片形式发愿望，链路割裂；
  - 原图最高 16 MiB 直接 base64，无缩放预算、无张数/总字节预算、无历史图片
    offload，多图会话请求体线性膨胀；文档自注“真实第三方视觉模型未验证”。
- **最小改法**（建议在 `ARCH-2` 的 `ModelProfile.supports_image` 之上实现）：
  1. `supports_image` 从模型目录（`DS-B1`）或内置已知模型能力读取，取代
     `JING_MODEL_IMAGE` 一刀切（保留环境变量作显式覆盖/强制关闭）；
  2. `encode_media_messages` 放开 `tool` 消息图片（Chat Completions 中 `tool`
     消息带图的格式需先实测官方 `content` 数组结构，或用 `user` 紧随消息承载的
     兼容形式——**实现前必须对 `tool` 图片块格式做官方 API 实测**），同时严守
     **绝不向 `assistant` 消息放图片**；纯文本模型收到图片统一替换为文本占位符。
  3. 接入本地图片预处理（仓库已有 `libpng`/`libjpeg-turbo` 链接基础）缩放到官方
     1024-token 等效像素网格并**确定性编码**（固定格式与质量参数），加 `detail`
     选项（设置面板或默认 `auto`/`high`，长截图可 `low`）。
  4. 历史图片保留策略：最近 N 张图（如默认 20 张 / inline 20 MiB 高水位）保留
     图像，超出部分按固定量子步长替换为文本占位（含原 `artifact_id` 便于模型用
     `artifact_read` 或让用户重发），避免每步改动历史前缀。
- **验收标准与测试**：本地真实 `deepseek-flash` 图片问答实测通过；`deepseek-v4-pro`
  自动降级占位不报错；多轮带图会话请求体大小有上界，未触发 offload 阈值时历史
  图片字节逐字节不变（验证缓存前缀稳定）。

> **实施记录与线上实测（2027-01-01，全部验收达成）**：
> - **线上格式实测结论**：`tool` 消息 `content` 数组直接携带 `{"type":"image_url",...}`
>   及 `detail` 字段在 `deepseek-flash` 返回 **200**（附带条件：前面的 assistant tool_calls
>   历史必须带 `reasoning_content`，否则按 thinking 契约报 400——`DS-A1` 已保证回传）；
>   `assistant` 消息带图实测返回 **400**（`Image in assistant message is not supported`），
>   代码已强制剥离 assistant 的 `media`；`detail=high` 对 64×64 纯绿测试图准确回答“绿色”。
> - **真实 `deepseek-flash` 图片问答**：默认 `auto` 模式（不设 `JING_MODEL_IMAGE`）下 RPC
>   `image_path` 发送左红右蓝测试图，第一轮模型准确答 `'左红右蓝'`，第二轮纯文字追问历史图
>   答 `'没有'`（无绿色）；第二轮 `prompt_tokens=13359` 中 `cache_hit=13184`（**约 98.7%
>   前缀缓存命中**），实证确定性图片字节与前缀缓存设计有效。
> - **真实 `deepseek-v4-pro` 自动占位**：切到 `deepseek-v4-pro` 发图，模型回复“我只看到文本
>   占位，看不到图片画面内容”并原样复述了带 `artifact_id` 的占位文本，HTTP 正常完成零报错。
> - **附带挖出的线上限制修复**：实测中发现 `deepseek-v4-pro` 首轮返回 400，二分定位是
>   **`title.enabled` 不支持**（报错文案同时提到 `deepseek_web_search`，但景并未发送该工具）。
>   已新增 `model_supports_native_title` 白名单与 `title` 400 自动剥离重试自愈，并补单测。
> - **回归与请求体上界测试**：`ctest -R '^jing\.agent$'` 通过（更新两条旧报错预期为占位测试，
>   新增像素缩放确定性、tool 图片 content 数组、assistant 剥离、20 张高水位→25 张量子 offload
>   降至 10 张且滞回区间不回退测试）；新增 `tests/jing/test_jing_multimodal.py` PASS（25 轮连发
>   不同图片验证历史图片 `url` 逐字节不变、offload 后 `image_url` 数 ≤20 且请求体大小有上界、
>   切 v4-pro 后占位含真实尺寸 `64x64`）；4 个既有 Python 脚本回归 PASS；LAP 窗口冒烟确认
>   World 视觉/纯文本能力描述准确且 v4-pro 请求不带 `title`。

### DS-C2 接入 Files API 与 `file_id` 复用缓存（已完成，2027-01-01）

- **官方依据**（[Files API](https://api-docs.deepseek.com/zh-cn/guides/files_api)，
  **OpenAI 兼容端点**）：
  - 上传：`POST https://api.deepseek.com/files`，`multipart/form-data`；
    **表单字段 `purpose` 必须放在 `file` 字段之前**（官方明确强调，顺序错会 400）；
  - `purpose` 取值：
    - `user_data`：图片（JPEG/PNG/GIF/WebP）、纯文本（txt/md/csv/json/代码等）、
      表格（XLSX/XLS）与电子书（EPUB/MOBI）——**注意 PDF/Word/PPT 用 `user_data`
      会返回 400**；
    - `text_recognition` / `rich_layout_recognition`：PDF、Word（DOC/DOCX）、
      PowerPoint（PPT/PPTX）及图片（用于文档解析，见 `DS-C3`）；
  - 过期时间：`expires_after[anchor]=created_at` + `expires_after[seconds]`
    （3600–2592000 秒，即 **1 小时–30 天**）；不传则永久有效；
  - 大小与配额：图片单文件 ≤ **64 MiB**，PDF/Word/PPT ≤ **100 MiB**，纯文本/表格/
    电子书 ≤ **32 MiB**；单用户最大存储 **25 GiB**、最大文件数 **10,000 个**；
    上传超时限制：文档类需 120 秒内传完，其他类 10 分钟内传完；
  - 管理接口：`GET /files`（分页 `after`、`limit`、`order`、`purpose`）、
    `GET /files/{id}`、`DELETE /files/{id}`（删除返回 `{id, type:"file_deleted"}`）；
  - 对话引用（Chat Completions）：图片用 `{"type":"file","file_id":"file-api-..."}`
    （也支持 `{"type":"file","file_data":"data:..."}` 内联二选一）；引用方式以
    官方[图像理解](https://api-docs.deepseek.com/zh-cn/guides/vision)与[文件解析](https://api-docs.deepseek.com/zh-cn/guides/document_parsing)
    页面为准。
- **DSH 对照设计（Files 工程细节非常完整，`llm-deepseek/src/file-store.ts`）**：
  - `file_id` 缓存键按 **端点 + 凭据指纹哈希** 隔离（绝不跨账号/跨 baseURL 复用），
    本地不存原始凭据；
  - 请求显式带 `expires_after`（DSH 默认 7 天），本地复用期限按上传时间计算，
    **到期前 1 小时主动刷新重传**（因为 Files 元数据不回传真实远端删除时间）；
  - singleflight 合并同一张图片的并发上传解析；遇到服务端“陈旧 file_id / 文件
    不存在”错误时使对应缓存失效并重传一次；
  - **配额恢复**：上传遇存储配额错误时自动删除一批**由本客户端上传管理的最旧
    文件**（DSH 默认一批 100 个）腾出名额再重试（带总重试次数上限）；
  - 上传遇 429 按 `Retry-After` 限流重试（总次数有限，如每图最多额外 2 次）；
  - 上传失败/超时回退内联 base64 时，**整份模型请求统一用内联模式，不混用
    `file_id` 与内联**；连续上传超时后按 1、2、4、8… 次跳过上传（指数退避跳过），
    实际上传成功后清零超时计数。
- **景现状**：完全没有 Files API、上传管理、`file_id` 缓存或配额概念；图片只走
  base64 内联。
- **最小改法**：
  1. 在景应用层新增 `deepseek_files.cpp/hpp`（不放进 `libliui_core`）：实现
     multipart 上传（手写 `multipart/form-data` 或用 libcurl `CURLOPT_MIME` ——
     需在 `libliui_net` 支持 multipart 表单或直接用 libcurl easy 接口封装一个
     内部函数，`purpose` 字段确保先于 `file` 写入 body）。
  2. 本地小表（或 JSON 文件）记录 `{file_hash(sha256+purpose), endpoint, 凭据摘要
     哈希 -> file_id, uploaded_at, local_expires_at}`；凭据变化或 endpoint 变化
     绝不复用 `file_id`；到期前 1 小时重传。
  3. 上传请求设置 `expires_after[anchor]=created_at` 与 `expires_after[seconds]`
     （默认 7 天，与本地复用期一致）；配 20–30s 上传超时（大图放宽），失败回退
     inline base64；遇到配额 4xx/5xx 错误时清理自己记录的最早 N 个远端文件重试
     （只删本工具记录过的 `file_id`，绝不碰用户其它来源文件）。
- **验收标准与测试**：本地假 Files HTTP 服务（解析 multipart body）验证
  `purpose` 在 `file` 前、字段值正确、过期参数正确；缓存命中不重复上传；伪造
  “文件不存在”响应触发自动重传一次；配额错误触发最旧文件清理与重试且不删未
  记录文件。

> **实施记录与真实线上实测（2027-01-01，全部验收达成）**：
> - 新增 `deepseek_files.hpp/.cpp`（自包含 SHA-256、`DeepSeekFileStore` 本地索引 `0600` 原子持久化、
>   singleflight 并发合并、提前 1h 刷新、配额只删本地已记录的 `jing-` 自有文件、429 `Retry-After`、
>   超时 1/2/4/8 退避跳过）。`Agent::encode_media_messages` 改为两遍式装配：全图上传成功才统一发
>   `{"type":"file","file_id":...}`（官方 Chat Completions 顶层 `file_id` 格式），任一失败/退避跳过
>   整份统一回退内联不混用；stale `file_id` 报错按 DSH 规则精确失效（点名只失效点名项）并重传重试一次。
> - **本地测试全部通过**：`ctest -R '^jing\.agent$'` 与 `ctest -R '^jing\.image_input$'` 均 1/1 通过；
>   新增 `tests/jing/test_jing_files_api.py` PASS（真实 RPC 进程验证 multipart 字段顺序与 7 天过期参数、
>   缓存命中不重传、stale `file_id` 自动重传新 `file_id` 成功、配额恢复只删本地记录文件且不碰外部
>   未托管文件 `file-api-external-user`、索引无 token 明文）；6 个 Python 测试脚本回归全部 PASS。
> - **真实 DeepSeek 线上闭环实测**：用临时 `JING_STATE_DIR` 和账号 token 上传左红右蓝 PNG（文件名
>   `jing-<hash>.png`，7 天过期），第 1 轮模型以 `file_id` 引用准确答 `'红色'`，第 2 轮复用本地缓存
>   `file_id`（未重新上传）准确答 `'蓝色'`，前缀缓存命中 `13184/13559`（97.2%）；测试后通过
>   `GET /files` 核对文件名归属后调用 `DELETE /files/{id}` 删除该测试文件，服务端返回 **200**
>   `{"id":"...","object":"file","deleted":true}`（确认 OpenAI 格式删除响应），远端零测试残留。

### DS-C3 文档上传与官方文档解析问答（PDF / Word / PPT / 表格 / 电子书）（已完成，2027-01-01）

- **官方依据**（[文件解析](https://api-docs.deepseek.com/zh-cn/guides/document_parsing)）：
  - 与 DeepSeek 网页端上传文件一致：上传到 Files API 时即由服务端完成解析，
    解析成功后返回 `file_id`（用户消息引用 `file_id` 提问，Chat Completions、
    Messages、Responses 三协议均支持；Chat Completions 下用 `file` 内容块引用
    `file_id`）；
  - 解析方式选择：
    - `text_recognition`：只把文字给模型（文档中的图表/照片丢弃），适合合同、
      论文、纯文字扫描件，更省 token；
    - `rich_layout_recognition`：**文字 + 文档内图表自动裁剪后按原位置一起给
      模型看**（裁出的图计入输入 token 与图片张数上限），适合财报、PPT、说明书；
  - 大小限制：PDF/Word/PPT ≤ 100 MiB；纯文本/表格/电子书 ≤ 32 MiB；
  - 超时与计费注意：解析期间服务端不发送任何数据直到完成；**客户端中途断开时
    服务端仍会继续解析且解析成功后照常计费保存**（上传失败的文件不保存不计费）；
    原始文件与解析结果不支持下载回传。
- **景现状**：没有文档上传/引用工具或附件入口；处理 PDF 只能靠本地 shell 调
  `pdftotext` / LibreOffice（若环境有装）或 OCR 截图，表格和图文混排信息大量丢失。
- **最小改法**：
  1. 依赖 `DS-C2` Files 上传器；在设置面板“工作区”或输入框附件入口支持选择
     PDF/DOCX/PPTX/XLSX/EPUB/TXT 等文件上传（同时 RPC `prompt` 支持 `file_path`
     或 `file_artifact_id`）；
  2. 提供两种模式（默认或按扩展名推荐）：
     - 默认 `text_recognition`（文字类文档省 token）；
     - 用户选择“包含图表/图片理解”或 Agent 工具判断需要看图时用
       `rich_layout_recognition`。
  3. 在 `user` 消息里放置文件引用块 + 用户愿望文本块；把 `file_id`、原文件名、
     解析方式记录到景的 artifact / 事件元数据（**原始文件仍在本机工作区/指定
     路径，景本地持久化保留原始文件或哈希关联，因为远端原始文件不可下载**）。
  4. 超时与防重复计费：文档上传+解析 HTTP 总超时设足（如 300s），且该请求**断流/
     超时后不盲目自动重试上传**（官方明确说断开也会继续解析并计费——应先提示
     用户“解析可能仍在服务端进行”，或先调用 `GET /files` 按文件名/时间查询是否
     已生成对应 `file_id` 再决定是否重传，**此去重策略需实测验证**）。
- **验收标准与测试**：真实 API 上传一份含图表的 PDF 用两种 `purpose` 提问，验证
  `rich_layout_recognition` 能答出图中数据；上传中断后的防重复计费逻辑按实测结果
  工作；本地 artifact 记录完整可追溯。

> **实施记录与真实线上实测（2027-01-01，全部验收达成）**：
> - **线上契约实测确认**：Chat Completions 下文档与图片均用顶层 `{"type":"file","file_id":"..."}`
>   引用块；历史 user 消息携带 `file` 块在多轮中回传官方返回 **200**（服务端完整保留文档上下文）；
>   `deepseek-v4-pro` 在 `text_recognition` 下引用文档也返回 **200**（服务端已解析为文本），故仅对非
>   DeepSeek（Kimi 等）做占位过滤。
> - **真实 API 两种 `purpose` 图表差异验收（全部实测 200）**：构造一份文字只含标签 `ALPHA`/`BETA`、
>   柱高差异仅由矢量矩形高度表达的测试 PDF：独立会话用 `text_recognition` 上传提问，模型只能看到纯文字，
>   最终回答 `'UNKNOWN'`（正确表明纯文字看不出高低）；换用 `rich_layout_recognition` 在另一独立会话提问，
>   模型拿到了文档中的图形信息，准确回答 **`'ALPHA'`**（高红柱标签）。同字节不同 purpose 在本地索引中
>   分键缓存互不串用。测试结束后所有远端测试文件均 `DELETE` 返回 200 清理。
> - **真实模型自主 `document_parse` 工具验收**：提示真实 `deepseek-flash` 解析含代号 `ORION_ZETA_5588`
>   的本地 PDF，模型真实发起 `document_parse` tool_call → 工具上传解析成功返回 `ok:true` → 文档引用 user
>   消息在 tool 配对完整后注入 `history_` → 模型下一步基于文档准确回答 **`'ORION_ZETA_5588'`**（过程中模型
>   也会自主追加少量 `shell` 命令交叉验证文件，属于正常 Agent 自主行为，工具与文档注入链路本身工作正常）。
> - **超时/断连防重复计费**：`ensure_parsed_document_uploaded` 本地缓存未命中时只发 1 次上传（仅 429 额外
>   重试至多 1 次），超时/断流/5xx 后走 `GET /files` 按文件名+字节数+时间窗三重匹配查重认领，绝不盲目重传。
>   在 `tests/jing/test_jing_document_parsing.py` 中模拟“服务端已保存文件但立即关闭 TCP 使客户端收不到响应”，
>   验证景成功通过 `GET /files` 认领该 `file_id`、**总上传请求次数严格 == 1（0 次重传）** 且模型正常收到引用。
> - **其它验证**：本地原始文件字节已通过 `store_artifact` 持久化为本地 artifact 可追溯；`ctest -R '^(jing\.agent|jing\.image_input)$'`
>   2/2 通过，全部 7 个 Python 集成脚本 PASS；LAP 窗口冒烟验证 GUI 模式 `document_parse` 工具同样注册可用、
>   purpose 推断正确、第 2 步请求含 `file` 块并正常完成回复。

### DS-C4 免费服务端联网模式与云端 OCR 补充（已完成：A 已实现并实测，B 明确取舍记录，2027-01-01）

- **A. 服务端联网模式（适合“免搜索次费”的对话式联网场景）**
  - 官方依据：
    - [联网工具](https://api-docs.deepseek.com/zh-cn/guides/web_tools)：声明
      `{"type": "deepseek_web_search"}` 与 `{"type": "deepseek_read_url"}`（Chat
      Completions 工具项不带 `name` 或按 schema 要求），支持 `deepseek-flash`；
      有普通搜索、**开启思考时的深度思考搜索**（模型边推理边搜索/开网页/页内查找）
      与阅读链接；**模型通过服务端工具执行的搜索/抓取不计次费，只计模型 token**
      （对比客户端 Search API 5 元/千次）。
    - **官方定位提醒**：官方明确写“这两个工具为对话场景（构建 Chatbot）设计；
      如果要在 Agent 或自己的程序里搜索和抓取网页，请使用 Search 与 Fetch API”。
    - Chat Completions 专有回传格式（已核对官方文档）：
      - 流式中工具过程通过 choice 上与 `delta` **并列**的 `server_tool_event` 发送
        （`step_reasoning_done` / `call_started` / `call_completed`）；
      - 完整 `server_tool_calls` 与引用 `annotations` **只在带 `finish_reason` 的
        最后一个 chunk 的 `delta` 中一次性发送**；
      - `message.reasoning_content` 只含最后一步思考；多轮回传必须把 assistant
        消息连同 **`server_tool_calls` 原样回传**（服务端用其中的 `signature` 还原
        读过的网页；丢弃 `server_tool_calls` 会导致之前读过的网页不再进上下文）；
      - `tool_choice` 不能指定这两个工具名（否则 400）；`deepseek-v4-pro` 建议不
        作为目标（官方写“请使用 `deepseek-flash` 模型”）。
  - 景现状与缺口：不支持上述任何 `server_tool_*` 解析与回传。若直接把这两个
    type 塞进现有 `tools` 数组，UI 看不到引用角标来源，多轮历史也会丢已读网页。
  - 建议落地方式：**做成独立的“联网问答模式”（开关或会话模式，类似官方网页版
    联网对话）**，不与 71 个本地执行工具的 Agent 回合强行混跑；实现时新增
    `server_tool_event` 流事件解析（UI 显示“正在搜索：xxx / 已读完某网页”卡片）、
    `delta.server_tool_calls` 与 `annotations` 保存进 assistant 历史并在后续请求
    原样回传、`url_citation` 在回答下方渲染引用链接列表。启用前必须做真实 API
    多轮搜索+链接阅读冒烟。
- **B. 云端 OCR API 补充（低优先）**
  - 官方[ OCR 指南](https://api-docs.deepseek.com/zh-cn/guides/ocr)：
    `POST https://api.deepseek.com/v1/tools/ocr`（multipart，字段 `file` 与
    `purpose`），支持 PDF/Word/PPT/图片，≤100 MiB、≤1000 页，总时长上限 180 秒，
    按页返回文字；不存 Files API、不喂模型；服务端识别时持续发换行保活。
  - 景现状：本地屏幕 OCR 用 Tesseract（离线免费、低延迟，继续保留用于
    `desktop_observe`）。仅在以后有批量识别中文扫描 PDF/古籍需求时再加可选工具
    `ocr_document`，不要替换本地截屏 OCR 链路。

> **实施与取舍记录（2027-01-01）**：
> - **A. 服务端联网模式（已实现并线上验收通过）**：做成独立的联网问答模式（不与本地 71 工具混跑，
>   因为官方错误表明确 `other tools cannot be used together with deepseek_web_search, deepseek_read_url...`
>   以及 `title` 冲突）。落地内容：`ChatCompletionStream` 解析 `choice.server_tool_event` 实时回调
>   `ModelDeltaKind::server_tool` 进度提示，并在末帧 `delta` 解析 `server_tool_calls` 与 `annotations`
>   写入 assistant `message`；`run_web_chat_turn_impl` 专用轻量 system + 最近 40 条历史原样保留并回传
>   `server_tool_calls`（含 `signature`），`tools` 仅两个 `deepseek_*` 服务端声明项、不带 `title`/`tool_choice`/
>   `web_search_options`/本地工具；`url_citation` 按 URL 去重渲染为回答下方 `**参考来源**` Markdown 链接列表
>   （历史 `content` 不污染）；模型白名单仅 `deepseek-flash` 系（v4-pro/Kimi 本地中文提示拦截）。开关入口：
>   设置→账号“联网问答模式”按钮（`jing.settings.web_chat`）与 RPC `settings.set` `web_chat_mode` 字段，持久化
>   `app_settings.web_chat_mode`。验证：`ctest -R '^jing\.agent$'` 通过；新增 `tests/jing/test_jing_web_chat.py`
>   及全部 8 个 Python 脚本 PASS；LAP 窗口冒烟验证按钮切换与 `on/off` 落盘、窗口只发 2 个服务端工具并展示引用链接。
> - **真实 API 冒烟结论**：多轮搜索问答（`reasoning_effort=low` 深度搜索）收到多查询词搜索与打开网页进度事件
>   （`正在联网搜索：...` → `正在读取网页：https://www.statice.is/...` → `已完成联网检索：Statistics Iceland...`），
>   答出精确人口数据 `139,804`，`usage.server_tool_use` 返回实际搜索次数（`tool_search` 不计次费）；第 2 轮
>   追问正常回传 `server_tool_calls`（含 `signature`）返回 200 并附 Britannica 参考链接。关闭思考
>   （`reasoning_effort="none"`）发 `https://example.com/` 链接准确触发 `deepseek_read_url`，进度显示
>   `正在读取网页：https://example.com` 并正确总结网页正文。另实测确认带 `server_tool_calls` 的 assistant
>   历史发给**不声明联网工具的普通请求**也返回 **200**，故联网与普通模式可安全共用同一历史。
> - **B. 云端 OCR 取舍结论（明确记录，不重复造独立工具）**：OCR API（`POST https://api.deepseek.com/v1/tools/ocr`）
>   是独立**付费**工具（1.5 元/千页，按成功页计费），不存 Files API 也不喂模型；景本地屏幕 OCR 由 Tesseract
>   离线免费承担（保留不替换），视觉版式理解由 `deepseek-flash` 原生图片能力承担，文档文字/图表阅读由
>   `DS-C3` Files API `text_recognition`/`rich_layout_recognition` 完整覆盖并与对话模型无缝衔接。为避免付费
>   入口重叠与用户计费混淆，当前**不新增 `ocr_document` 工具**。备查接口规范（未来若明确需要批量古籍/坐标裁剪时
>   直接按此实现）：multipart 只能传 `purpose` 和 `file` 两个字段（多传返回 400）；`purpose` 取
>   `text_recognition`（无图 Word/PPT 直接抽文字，其余逐页识别）或 `rich_layout_recognition`（全部逐页识别）；
>   限制 ≤100 MiB、≤1000 页、上传 ≤120s（停顿 ≤30s）、总时长 ≤180s（客户端超时设 ≥200s）；识别中服务端持续发
>   换行保活，整体按 JSON 解析；**HTTP 200 也可能是错误对象**，必须先检查 `error` 字段再读 `pages[].index/text`
>   （`finish_reason="length"` 为截断页，`<｜ref｜>`/`<｜box｜>` 坐标按 0–1000 归一化）；失败/超时不计费，客户端
>   断开后服务端仍继续识别计费并占用并发名额（每账号并发上限 15）。

---

## 5. D 类：架构不合理处与结构改进待办（ARCH）

以下问题不是“不像 DSH”，而是**在景自身代码与演进中已经造成实际 bug、维护阻力
或可靠性隐患**的结构性问题。改进全部在景自身的 C++ 原生体系内完成，不引入外部
框架。

### ARCH-1 `main.cpp` 单文件 28,379 行巨石（已完成：按职责拆分为独立翻译单元，`main.cpp` 收敛至 3,982 行）

- **现状（已验证）**：[`main.cpp`](https://github.com/wrz1911/jing/blob/main/src/main.cpp) 28,379 行，单文件
  混合承担：三栏窗口绘制与文本布局缓存、所有鼠标/键盘/IME 输入分发、设置/备份/
  恢复/记忆/作业面板状态、World/Agency 节点投影与 action 回调、本地 JSONL RPC
  客户端处理、多客户端远程 RPC server（含 writer 线程、锁仲裁、队列广播）、
  远程会话客户端镜像与 artifact 拉取、桌面入口/单实例锁、Agent 生命周期与模型
  回调装配。
- **带来的实际后果**：
  - 编译单元过大：改一行 UI 颜色或 RPC 字段都要重编 2.8 万行 TU，日常迭代慢；
  - 职责边界模糊，不同模块靠互相访问同一个巨型状态结构体的字段通信（例如模型
    回调 lambda 里手动抄 `settings` 再逐字段覆盖 `current.provider =
    agent->provider()`、`current.kimi_api_key = ...`，`main.cpp` 25017–25023 行），
    这类补丁式同步正是字段遗漏 bug 的温床；
  - 并行开发或多个 Agent 同时改不同功能时极易在同一文件冲突；2.8 万行单文件
    内的静态函数/常量难以被单元测试直接复用。
- **目标方案（只拆文件与职责，不改功能与线程模型）**：
  按现有代码块边界渐进拆分为 `examples/jing/` 下的独立翻译单元（每步拆分后独立
  编译验证，不做一次性大重写）：
  - `jing_app_state.hpp/.cpp`：应用级共享状态结构与设置读写；
  - `app_model_bridge.hpp/.cpp`：模型 HTTP 回调装配、凭据快照获取、Provider/模型
    切换 glue（消除散落的 `current = settings` 手工抄字段）；
  - `app_world_projection.hpp/.cpp`：World 节点生成、`jing.*` action 与命令注册；
  - `app_rpc_protocol.hpp/.cpp` + `app_rpc_server.hpp/.cpp`：多客户端 server hub、
    会话锁与 FIFO 队列、writer 线程池（同时解决 `ARCH-8`）；
  - `app_remote_client.hpp/.cpp`：`--remote-session` 客户端链路、镜像同步与
    artifact 拉取；
  - `app_panels_*.cpp`（设置、备份恢复、记忆待办、作业与归档面板）与
    `app_composer.cpp`（底部输入区、模型/权限菜单）；
  - `main.cpp` 最终收敛为**命令行解析 + 模式分发（GUI / RPC / 远程客户端）+
    顶层装配**，控制在几千行以内。
- **验收标准**：CMake 产物名与安装布局不变；每次拆分后 `libliui_jing` 构建通过、
  本次拆分涉及的 RPC/GUI Python 测试按单脚本增量跑通，并用 LAP 验证窗口与受影响
  面板节点状态无回归（不跑全量 CTest）；拆分提交与功能提交分开（避免一次
  commit 既移动代码又改逻辑导致 review 困难）。

> **第一批拆分记录（2027-01-01，纯代码移动拆分提交，不改功能逻辑）**：新建
> `examples/jing/app_rpc_server.hpp/.cpp`（`namespace jing::rpcserver`，仅编入 `libliui_jing`），
> 把 `run_rpc_mode` 内的 `RpcClientConn`/`RpcClientEvent`/`RpcServerHub` 结构、9 个 hub lambda 与
> `accept_thread` 循环体逐字抽成独立 `JingRpcHub` 类（同时完成 `ARCH-8` 目标 2 的 `JingRpcHub` 拆类）；
> 用“成员函数内绑定 `const auto hub = hub_;` + 同名局部转发 lambda”使原内层线程捕获列表原封不动，
> `main.cpp` 保留 `using` 类型别名与薄转发 `emit`/`emit_to`/`retire_client` 保持其余调用点零改动。
> `main.cpp` 从 29111 行降至 28643 行。CMake 产物名 `libliui_jing` 与安装布局不变。
> **验证**：增量构建 `--target libliui_jing` 一次通过且 `app_rpc_server.cpp` 零警告；单脚本增量跑
> `test_jing_rpc.py`、`test_jing_rpc_clients.py`、`test_jing_rpc_headless.py`、`test_jing_rpc_pending.py`
> **全部 rc=0**（覆盖 stdio 主客户端、多客户端广播、无头信号退出、中途加入回放审批）；LAP 窗口在临时
> `JING_STATE_DIR` 自动接入新 `JingRpcHub` 服务端，外部 socket 发的请求与回复实时同步到窗口（截图确认
> 左栏 2 个会话、单条用户消息与回复无重复），客户端 `shutdown` 按协议仅断开自身、SIGTERM 后守护进程
> 完整清理退出 rc=0 且删除 `rpc-server.sock`。**下一批计划**：`app_model_bridge.hpp/.cpp`（模型回调
> 装配与凭据/Provider 切换 glue，消除两处 `current = settings` 手工抄字段），再逐步把 `App` 类声明
> 移出具名头文件并拆出 `app_world_projection`、`app_panels_*` 与 `app_composer` 成员函数翻译单元。

> **第二批拆分记录（2027-01-01，纯代码移动独立提交）**：新建 `examples/jing/app_common.hpp/.cpp`
> （`env_or`、`is_kimi_model`、`json_string_field`/`json_int_field`/`json_bool_field` 移入 `namespace jing::app`）
> 与 `examples/jing/app_remote_client.hpp/.cpp`（`RemoteSessionLink` 324 行类从匿名 namespace 拆为头文件声明
> 加 `.cpp` 独立成员函数定义）。`main.cpp` 在匿名 namespace 前通过全局 `using` 声明引入原名，所有原调用点
> 零改动，行数降至 28292。两新 TU 仅编入 `libliui_jing`。增量编译一次通过、新 TU 零警告；
> `test_jing_rpc.py`、`test_jing_remote_session.py`、`test_jing_remote_clients.py` **全部 rc=0**；
> LAP 窗口启动并收模型回复冒烟 PASS。

> **第三批记录（2027-01-01，独立装配收敛提交）**：按目标列表新增 `examples/jing/app_model_bridge.hpp/.cpp`
> （`namespace jing::app`），提供纯函数 `build_bridge_settings` 与一站式 `run_bridge_model`（内部经
> `ModelRunner::run_once` 调 `perform_openai_stream`），把原 RPC `model` lambda 与 GUI `configure_agent_factory`
> 模型 lambda 中重复的 settings 抄字段/token/provider/auth_mode 拼装、诊断回写与 401 清 token 逻辑收敛到一处；
> `agent_getter` 每次现取当前 `Agent*` 保证 `tag->agent.load()` 切换与 `stop_requested()` 检查语义不变。
> 顺带清理未使用 `using RpcServerHub` 警告。增量构建 `libliui_jing` 通过且 `app_model_bridge.cpp` 零警告；
> `test_jing_observability.py`、`test_jing_auth_401.py`、`test_jing_rpc.py` **全部 PASS/rc=0**；LAP 窗口走
> GUI `agent_factory` 模型 lambda 冒烟通过（回复正文 `ModelBridge装配GUI验证OK` 与待命状态截图核对正常）。
> **下一批计划**：把 `class App` 声明移入具名内部头文件（依赖 struct 一并整理），再按 World 投影
> （`app_world_projection.cpp`）与设置/备份/记忆/作业面板（`app_panels_*.cpp`）及 `app_composer.cpp`
> 拆分 `App::` 成员函数独立翻译单元。

> **第四批拆分记录（2027-01-01，纯代码移动与职责扩充）**：新建 `examples/jing/jing_app_state.hpp/.cpp`
> （`ARCH-1` 目标列表第 1 项，承载 `session_root`、`InstanceLock`、`RemoteHostConfig` 及其 JSON 解析序列化、
> `resolve_ssh_target`、`RemoteHostProbeOutcome`）；`app_remote_client.hpp/.cpp` 并入 `SshTunnel`、
> `RemoteControlLink`、`make_remote_shell_runner`、`resolve_exec_host`；`app_model_bridge.hpp/.cpp` 并入
> `configure_landlock_sandbox`、`configure_native_image_adapter`、`image_dimensions_from_bytes` 与
> `prompt_image_attachment`；`app_common` 并入 `base64_encode_main`/`base64_decode_main`。已独立编译的 TU 扩充不新增
> CMake 源项，仅新增 `jing_app_state.cpp` 进 `libliui_jing`。增量编译一次通过、搬移代码零警告；
> `test_jing_image_input.py`（传 `tests/image/png-2x2.png`）、`test_jing_host_add.py`、`test_jing_rpc.py` **全部 rc=0**，
> `ctest -R '^jing\.instance$'` **1/1 通过**（真实窗口进程 `InstanceLock` 单实例锁验证）；LAP 窗口启动与模型回复
> 冒烟 PASS。`main.cpp` 降至 27613 行。

> **第五批拆分记录（2027-01-01，纯代码移动大拆分提交）**：新建 `examples/jing/app_ui_common.hpp/.cpp`
> （`namespace jing::app`），用精确状态机把 `class App` 之前的 292 个顶层块（189 个函数、20 个 struct、常量、
> 枚举、`using` 别名与函数前向声明）按原顺序和注释间隔整体搬入。非 `inline`/`constexpr` 函数在 `.hpp` 放原型
> （默认参数保留在声明处）、在 `.cpp` 放去掉默认参数的原定义；`inline`/`constexpr` 函数放 `.hpp` 完整定义，
> 确保具名 namespace 下有正确的外部链接符号；20 个 struct、常量、枚举与别名原样入 `.hpp`；`window_width` 和
> `window_height` 在 `app_ui_common.cpp` 中定义并在 `.hpp` 中 `extern` 声明；3 个 `#embed` 图标静态数组放在
> `app_ui_common.cpp` 中编译（复用 `libliui_jing` target 的 `--embed-dir` 选项）。`.hpp` 头部合并了原 `main.cpp`
> 前 110 行所有头文件以及 `JING_BACKUP_HELPER_PATH` 宏保护块。`main.cpp` 在全局作用域写入
> `using namespace jing::app;` 引入原名，剩余调用点零改动；`CMakeLists.txt` 仅向 `libliui_jing` 目标加入
> `app_ui_common.cpp`。
> **验证**：增量编译 `libliui_jing` 通过（新代码无新增警告，仅原有 `sd-bus.h` C99 宏警告随原函数一并搬入该 TU）；
> 带 Wayland 环境执行 `ctest -R '^(jing\.ui_smoke|jing\.agency|jing\.scroll)$'` **3/3 全部通过**（覆盖窗口冒烟、
> World/Agency 审批双平面与流式滚动布局），`test_jing_rpc.py` rc=0；LAP 窗口发含 `ls -la` 工具调用与 Markdown
> 粗体/列表/代码/引用块回合，思考折叠、Markdown 排版、右栏 shell stdout 与滚动条全部截图核对正常。
> `main.cpp` 由 27,613 行降至 **22,451 行**（较本项起点累计减少 6,660 行），`app_ui_common.hpp` 已聚齐
> `App` 类外移所需的外部函数原型与前置类型。**下一批计划**：把 `App` 内联成员函数体批量移出类外，将瘦身后
> 的 `class App` 声明放入具名 `app_window.hpp`（包含 `app_ui_common.hpp`），再把 `App::` 成员定义按 World
> 投影、面板与 Composer 等职责分发到多个独立 `.cpp` TU 编译。

> **第六批收口记录（2027-01-01，`ARCH-1` 完成，纯代码移动拆分提交）**：新增内部头
> `examples/jing/app_window.hpp`（`namespace jing::app` 的 `class App` 声明，保留 21 个不超过 2 行的小 getter
> 为类内内联，283 个成员函数体移出类外；嵌套 struct 与 public/private 标签原位不动），将 `App` 成员定义按职责
> 分发到 4 个独立编译翻译单元：`app_world_projection.cpp`（10 个函数，World/Agency 投影与外部 action）、
> `app_panels.cpp`（76 个函数，设置/账号/备份恢复/快照/记忆/作业/桌面面板）、`app_composer.cpp`（69 个函数，
> 输入搜索编辑器/菜单/文本选择滚动交互）与 `app_window_core.cpp`（128 个函数，含 `sync_world`/`draw` 与生命周期
> 核心）。4 个新 `.cpp` 与之前的 `app_ui_common.cpp` 只加入 `libliui_jing` 目标，共用 `app_window.hpp` 类声明，
> 不另建重复头文件（协议常量与载荷编解码职能由已落地的 `rpc_messages.hpp` 承担，多客户端 server hub 拆类
> 由 `app_rpc_server.hpp/.cpp` 的 `JingRpcHub` 承担）。
> `main.cpp` 最终从起点 29,111 行（本项原文 28,379 行）收敛至 **3,982 行**（累计减少 25,129 行，减幅 86%），
> 仅保留命令行解析、GUI/本地 RPC/远程模式分发与顶层装配。CMake 产物名 `libliui_jing` 与安装布局不变。
> 踩坑记录（已写入 `AGENTS.md`）：C++14 数字分隔符 `60'000` 中的单引号会被朴素扫描器误判为字符字面量起始而吞掉
> 后续 15 个成员函数；`R"(...)"` 原始字符串内嵌 `"`/`{}` 需专门识别；类外成员函数定义不可带 `static` 关键字。
> **验证**：增量编译 `libliui_jing` 通过，4 个新 TU 零编译警告；带 Wayland 环境定点运行
> `ctest -R '^(jing\.ui_smoke|jing\.agency|jing\.scroll|jing\.jobs_view|jing\.memory)$'` **5/5 全部通过**，
> `test_jing_rpc.py` 与 `test_jing_rpc_clients.py` 均 rc=0；LAP 窗口确认 22 个核心稳定 `jing.*` 节点全部存在，
> invoke `jing.settings` 打开设置面板节点与窗口绘制正常（截图核对五页签、认证方式与关闭控件完整）。

### ARCH-2 模型 Provider 用字符串二分硬编码，模型行为散落在几十个 if/else（所有适配事故的根源）（已完成，2027-01-01）

- **现状（已验证）**：
  - 系统只有 `settings_.provider` 字符串（`"kimi"` vs 其他），请求 endpoint 选择、
    API key 选择、请求头构造、思考强度映射、缓存参数、是否保留 `reasoning_content`、
    图片编码与否全靠 `provider == "kimi"` / `provider != "kimi"` 散点判断
    （`agent.cpp` 2426–2468、6068、6079、6085、8636、8657 等）；
  - 模型目录数组名 `kDeepSeekModels` 却装 `kimi-k3.1-pro`（`main.cpp` 525 行）；
    `agent->provider()` 与会话当前模型 `active_model` 是两套状态，切换模型时的
    同步靠 `main.cpp` 多处手工赋值维持；
  - **已造成的实际 bug**：
    1. **`fallback_models` 跨 provider 必坏**：候选模型循环里只执行
       `request["model"] = candidate; active_model = candidate;`
       （`agent.cpp` 8698–8702 行），而 `model_` 回调里 `current.provider` 仍取自
       `agent->provider()` 不变（`main.cpp` 25021 行）——如果 `fallback_models`
       里填了 Kimi 模型，模型名变成 `kimi-*` 但请求 URL、鉴权头、图片编码仍按
       DeepSeek 发，必失败；历史清洗逻辑同样不随 candidate 切换；
    2. **图片能力一刀切**：`JING_MODEL_IMAGE` 一个环境变量控制所有模型；
    3. **DeepSeek 思维链被当 Kimi 对立面删掉**（`DS-A1`）：因为代码里只有
       `is_kimi` / `非 kimi` 两种分支，没有“该模型是否要求回传 reasoning”这个
       独立的模型能力维度。
- **目标方案：引入不可变的 `ResolvedModelProfile` 模型快照（纯 C++ 值对象）**：
  借鉴 DSH `resolveAdapterOptions()` 在每次操作开始时解析一份快照的思路，但用
  几十行 C++ struct 实现，不引入 Cordis：
  ```cpp
  enum class ApiDialect { openai_chat_completions, anthropic_messages };
  enum class ReasoningParamStyle { effort_only /* DeepSeek none/low/high/max */,
                                   kimi_effort /* none 提升为 low */ };

  struct ResolvedModelProfile {
      std::string model_id;
      std::string provider_id;          // 稳定路由 id，如 "deepseek-official" / "kimi"
      ApiDialect api_dialect;           // 为将来 DS-E1 Messages 后端留接口
      std::string chat_endpoint;        // 完整请求 URL（已按 dialect 确定）
      CredentialKind credential_kind;   // account_token | bearer_api_key
      std::string credential_value;     // 仅保存在本次请求快照内，不写入日志
      ReasoningParamStyle reasoning_style;
      bool send_prompt_cache_options = false; // Kimi K3 implicit cache
      bool replay_reasoning_content = true;   // DeepSeek(带 tools) 与 Kimi K3 为 true
      bool supports_image = false;
      std::uint64_t context_window_tokens = 1048576;
      std::uint32_t default_max_tokens = 0;   // 0 = 用服务端默认
      std::uint32_t max_output_tokens_cap = 393216;
  };
  ```
  - `resolve_model_profile(model_id, settings_snapshot, catalog_snapshot)` 为唯一
    解析入口：回合开始与**每次切换候选 fallback 模型**时重新生成整个 profile
    （URL、凭据类型与值、reasoning 回传、图片能力、窗口与上限随之**原子整体切换**）；
  - `Agent` 与 HTTP 构造函数只读取 profile 字段，**删除全部散落的 `provider ==
    "kimi"` 字符串比较**；请求执行中快照固定，进行中的流不受后续设置变更影响
    （符合 DSH 也遵循的“在途请求用旧快照、下一请求用新配置”原则）。
- **验收标准**：`fallback_models` 配置同 provider 与跨 provider 候选时，请求
  URL、鉴权头、`reasoning_content` 保留策略、模型 id 四者始终一致；源码中不再
  存在按模型名前缀临时决定 endpoint 的分支（`is_kimi_model` 只用于兼容旧配置
  迁移或收进 `resolve_model_profile` 一处）。

> **实施记录（2027-01-01）**：
> - 落地集中路由解析入口 `resolve_model_route`（`ModelRouteProfile` 快照，与 `DS-B1` 的目录能力
>   `ResolvedModelProfile` 配合）并替换 `agent.cpp` 全部 12 处 `provider == "kimi"` 裸比较；`build_model_request`
>   内部直接按 `request["model"]` 解析路由选择 endpoint 与鉴权凭据，形成请求级双保险（不依赖调用方手动同步
>   `settings.provider`）；`apply_route_request_fields` 在初次构造与每次 fallback 切候选时统一原子刷新
>   `model`/`title`/`user_id`/`reasoning_effort`（Kimi 自动 none→low）/`prompt_cache_options` 与消息副本。
> - `reasoning_content` 回传策略统一对所有模型保留（`DS-A1` 已落地，`ChatCompletionStream::response()` 统一写入，
>   不再按 provider 分叉）；图片视觉能力按模型目录 `supports_image` 判定（`DS-C1` 已落地）；`main.cpp` 的
>   `is_kimi_model` 仅用于兼容旧配置/UI 默认提示与模型 lambda 的 `current.provider` 预设（`build_model_request`
>   还会再按 `req.model` 校正一次），endpoint 选择本身集中在 `build_model_request` 一处。
> - 验证：`ctest -R '^jing\.agent$'` 1/1 通过。新增跨 provider 真实 HTTP 端到端测试：主模型 `deepseek-flash`
>   （`reasoning_effort=none`）收到 503 后 fallback 到 `kimi-k3.1-pro`，模型 lambda **故意不手动改 `provider`**，
>   仍由 `build_model_request` 把请求发往 `kimi_endpoint`、携带 `Authorization: Bearer <kimi_api_key>`、`model`
>   为 `kimi-k3.1-pro`、`reasoning_effort` 自动提升为 `low`、无 `latest_reminder` 且带 `prompt_cache_options`。

### ARCH-3 错误处理靠拼接字符串再“扫数字/找子串”猜原因（结构化分类已落地，2027-01-01）

- **现状（已验证）**：
  - 模型 HTTP 错误被拼成字符串 `"模型 API 返回 HTTP 429: {...body...}"`
    （`agent.cpp` 2938 行）；
  - 重试判定函数（`agent.cpp` 560–586 行）在字符串里手动找数字字符解析出
    `code` 来判断是不是 408/429/5xx；上下文超长也靠
    `model_error_context_overflow(error)` 匹配错误文本子串（8720 行）；
  - 流内 JSON `error` 与 HTTP 非 2xx 共用字符串返回，丢失 HTTP 状态码、响应头、
    `request_id` 与 `Retry-After`。
- **不合理之处**：字符串是人看的展示文本，把协议控制流建立在文案子串匹配上，
  一旦服务端改措辞（或网关把错误返回成 HTML）就会出现“该重试不重试、不该重试
  乱重试”或“上下文超长没触发压缩反而把会话报错终止”。景已经加了
  `model_error_context_overflow` 和重试码补丁，正说明这种写法在不断打补丁。
- **目标方案**：定义贯穿传输层到 UI 的结构化错误结构体：
  ```cpp
  enum class ModelErrorKind {
      cancelled, missing_credential, auth, quota, rate_limit,
      context_length, invalid_request, content_risk, refusal,
      empty_response, invalid_tool_arguments, server, timeout_idle,
      timeout_connect, network, protocol, unknown
  };
  struct ModelError {
      ModelErrorKind kind;
      int http_status = 0;              // 0 表示无 HTTP 响应（网络/超时）
      std::optional<std::uint32_t> retry_after_ms;
      std::string request_id;           // x-ds-request-id / x-request-id
      std::string trace_id;             // x-ds-trace-id
      std::string message;              // 面向人的摘要
      std::string detail_excerpt;       // 原始错误体（有界截断，供展开）
  };
  ```
  - `model_` 回调返回 `std::expected<nlohmann::json, ModelError>`；
  - 重试器、`context_length` 压缩分支、401 账号失效处理只判断 `err.kind`；
  - UI 按 `err.kind` 渲染中文标题与建议动作（充值/重登/稍后重试/查看详情），
    原始 `detail_excerpt` 收进可展开详情。非流式 HTTP 客户端（Search/Fetch/Files/
    `/models`）共用同一个错误解析 helper。
- **验收标准**：假服务在 429 body 中不含数字或含误导性文字时仍能正确判为限流；
  400 body 中含 `"context_length"` 字样但结构不同也有确定处理；所有重试判断点
  不再出现从 `std::string` 扫数字的代码。

> **实施记录（2027-01-01）**：
> - 新增 `ModelErrorKind` 枚举与 `classify_model_error` / `model_error_kind_retryable` 结构化分类函数，
>   `ModelRequestDiagnostics` 增加 `error_kind` 与有界 `error_detail_excerpt`；`perform_openai_stream` 在
>   全部失败分支（本地凭据/参数失败、取消、网络/空闲超时、非 2xx、流内错误、非 JSON 协议错误）写入 `error_kind`。
> - `run_turn_impl` 在 `diag.populated` 时重试判定与 `is_context_overflow` 判断**只读 `diag.error_kind` 和
>   `http_status`**；手写的 `while` 逐字符扫描 `HTTP ` 后数字的代码已彻底删除（`!diag.populated` 的外部测试桩
>   回退分支只做固定字面量子串匹配，无数字扫描）。结构化规则明确：HTTP 429 直接判 `rate_limit` 不受 body
>   数字/文字误导；402 归为 `quota` 不盲目重试；400 JSON `error.code` 非超长时即便 message 出现 `context_length`
>   字样也确定归为 `invalid_request` 不触发误压缩。
> - **取舍说明**：为不破坏现有数百处返回 `std::expected<json, std::string>` 的 `model_` lambda 测试桩与回调
>   签名，`model_` 返回类型保持兼容，结构化错误类别统一通过 `ModelRequestDiagnostics` 通道传递给 `Agent`
>   控制流；非流式 Search/Fetch/Files 上传已有各自 `status_code`/`is_files_quota_error` 结构化判断（Files
>   在 `DS-C2` 已独立实现配额/stale/429 分类）。
> - 验证：`ctest -R '^jing\.agent$'` 1/1 通过（新增分类矩阵 + 本地真实 HTTP 端到端测试：429 body 完全无数字
>   且含误导文案时仍判 `rate_limit` 并成功重试 2 次成功；400 message 含 `context_length` 但 `code` 不同归为
>   `invalid_request` 不触发压缩重试只请求 1 次即失败）；`test_jing_observability.py` 与 `test_jing_auth_401.py`
>   回归 PASS。（代码与测试已在 commit `2706141` 推送，本条为补齐的文档同步。）

### ARCH-4 网络层只有单一“总时长超时”且缺少面向 AI 流式的传输参数（模型流需求已随 DS-A2 在应用层解决）

- **现状（已验证）**：`libliui_net` 的 `libliui_net_request` 只暴露一个
  `timeout_ms`，直接赋给 `CURLOPT_TIMEOUT_MS`（
  [`src/net/http.cpp`](../../src/net/http.cpp) 228–234 行）。虽然 `libliui_net` 已有
  `perform_stream` 流式分块接口，但超时语义是为短 HTTP 请求设计的总时长超时。
- **不合理之处**：AI 流式响应的寿命是“分钟级甚至十几分钟”，健康与否取决于
  **是否持续有字节到达（含 keep-alive）**，而不是总时长。网络层不提供流空闲
  超时，导致上层 `Agent` 被迫用一个 120 秒总时长去套所有模型流式请求（`DS-A2`
  的根因）；同时上层也无法分别设置连接超时与首字节前排队等待超时。
- **目标方案（公共 ABI 需按仓库 ABI 政策增量演进）**：
  - 在 `libliui_net` C ABI 请求结构尾部按 `struct_size` 兼容规则增量追加
    `connect_timeout_ms`、`idle_timeout_ms`（0 表示不启用对应独立超时），C++
    封装 `libliui::net::Request` 同步加字段，并更新 ABI 快照、索引、契约文档与
    安装 smoke 测试（遵循 [`ABI-POLICY.md`](../ABI-POLICY.md)）；
  - 实现上保留 `timeout_ms`（总时长）用于 Search/Files 等短请求；`connect_timeout_ms`
    用 `CURLOPT_CONNECTTIMEOUT_MS`；`idle_timeout_ms` 在 `CURLOPT_XFERINFOFUNCTION`
    中结合最近一次下载字节计数的变化时间戳判定，且**连接建立阶段与流式阶段可
    使用不同的空闲预算**（例如首字节前 600s，流开始后 300s）；
  - 确保 `cancel` 回调、`timeout` 触发的取消与对端主动关闭在错误码上可区分。
- **验收标准**：ABI 快照检查通过；只跑网络层相关定点测试与 `DS-A2` 所列超时测试
  （不跑无关模块的全量 CTest）。
- **实施取舍记录（2027-01-01）**：`DS-A2` 已优先采用景应用层方案（基于现有
  `libliui_net` 的 `cancel` 与 `on_chunk` 回调在应用侧计算字节活性间隔）解决模型流
  空闲超时，**未修改 `libliui_net` 公共 C ABI、无需更新 ABI 快照**，符合长目标“优先
  应用层方案避免不必要的公共 ABI 变更”原则。未来若其他非模型模块也需要独立的
  连接/首字节/空闲超时分层参数，再按上述 ABI 兼容规则评估扩展。

### ARCH-5 `run_turn_impl` 巨型单函数与工具执行串行/状态碎片（已完成：只读并发、`execute_tool_calls` 与 `ModelRunner` 抽取落地）

- **现状（已验证）**：`agent.cpp` 的 `run_turn_impl` 从 8353 行延续到 9007 行，
  单个函数约 **650 行**，内部混合：构建静态前缀、拼动态状态、计算历史预算与
  触发压缩、重建 messages lambda（捕获十几个可变局部变量）、媒体编码、候选
  模型外层循环 + 重试内层循环 + 上下文超长重试计数三层嵌套、usage 校准与统计、
  工具循环与预算检查、队列消息追加。同时 `Agent` 类把跨步骤状态散落在
  `last_prompt_tokens_`、`context_bytes_per_token_`、`context_prefix_start_`、
  `effective_budget`（局部又被 lambda 按引用捕获）等处。
- **不合理之处**：控制流极难推理（多层 `continue`/`break` 跨越“切候选模型”与
  “重试当前模型”两层循环时容易跳错层级——例如 `candidate` 内层 `continue`
  是在 `for (attempt)` 还是外层候选循环？这类嵌套阅读负担很重）；状态修改点
  太多导致类似“切了模型没切历史预算”的 bug。
- **工具执行现状**：模型返回多个 `tool_calls` 时严格 `for` 循环串行 `run_tool`
  （`agent.cpp` 8938 行起），即便模型一次并行请求了 5 个只读检索/文件读取工具，
  也要逐个等完。DeepSeek 思考模型在 Agent 场景下并行发起多个独立只读查询是常态。
- **目标方案**：
  1. 把模型请求生命周期拆成独立的 **`ModelRunner` 组件**（放在新文件
     `model_runner.hpp/.cpp`，输入为 `messages + tools + ResolvedModelProfile +
     cancel_token`，内部负责 SSE 解析、重试退避、超时、候选模型循环、usage 汇总，
     输出 `ModelTurnResult { message, usage, request_id, trace_id, attempts }` 或
     `ModelError`）——`DS-A1`～`DS-A5` 的逻辑集中在这一个可独立单元测试的组件里，
     不必每次测试都拉起整个 `Agent`。
  2. `run_turn_impl` 拆成命名清晰的小步骤（`prepare_turn_context()`、
     `maybe_compact_if_needed()`、`execute_tool_calls()` 等），每步通过显式的
     `TurnContext` 结构传递状态，减少按引用捕获的临时 lambda。
  3. **工具并发（第二阶段优化，需保证确定性）**：给工具标注执行类别（只读无副作用
     vs 写文件/shell/外部状态变更），对**同一批连续只读工具调用**允许小并发执行
     （如默认最多 2–4 个 worker，受 `AgentSettings` 配置，默认先保守可设 1 关闭），
     **但回写 `history_` 的 tool 消息顺序必须严格按模型返回 `tool_calls` 的原始
     顺序**（结果先收齐再按 index 落历史，保证日志顺序、重放一致性与前缀缓存
     确定性不受线程完成先后影响）；任何需要用户审批或写操作的工具仍严格串行并
     按顺序触发审批，绝不并发弹多个审批窗。
- **验收标准**：并发执行测试中断言无论工具耗时谁短谁长，`history_` 中 tool 消息
  顺序始终与 `tool_calls` 数组顺序一一对应；审批交互在任何时刻最多只有一个挂起。

> **阶段一进度记录（2027-01-01，只读并发与 `execute_tool_calls()` 拆分已完成）**：
> 新增 `AgentSettings.readonly_tool_concurrency`（默认 `3`，`0`/`1` 关闭）与导出纯函数
> `is_parallel_safe_readonly_tool(name)`（10 个经源码核实零 `emit`、不写 `Agent` 无锁成员、
> 底层走带锁 `SessionStore`/互斥锁容器的纯只读工具）；`run_turn_impl` 内联工具循环已拆为
> 成员方法 `Agent::execute_tool_calls(...)`（返回 `bool` 决定是否继续下一 step，原预算/截断
> notice/取消语义逐条等价保留）。连续相邻白名单只读工具并发执行（worker 只跑 `run_tool`
> 写独立 `results[idx]`，异常不外抛），主线程收齐后严格按 `tool_calls` 原顺序落 `history_`
> 并发 `tool_result` 事件；遇到 length 残缺项立即截断当前只读批交由串行分支即时配对，杜绝
> 乱序；`before_tool` 在主线程收集阶段按序调用，非白名单写/审批工具严格串行。
> **验证**：`ctest -R '^jing\.agent$'` 连续 3 次全过（新增 4 组测试：乱序完成下 `max_in_flight>=2`
> 证明真重叠且 `history_`/`tool_result` 事件顺序严格 `par-0..par-4`；混合 `session_search`+
> `fs_open` 工作区外写审批下 `max_approval==1`、审批与只读并发零重叠、`before_tool` 顺序严格
> 为原顺序；length 残缺夹在只读批中间不执行但配对补齐顺序 `lt-0,lt-1,lt-2`；并发度 1 回退严格
> 串行 `max_in_flight==1`）；`test_jing_rpc.py` rc=0；LAP 真实窗口混合 3 个并发 `session_search`
> 与 1 个串行沙箱只读 `shell` 冒烟通过（模型请求与右栏 I/O 面板均严格按 `alpha/beta/gamma/shell`
> 顺序，截图核对无误；非白名单 `printf` 混合用例实测仅挂起 1 个审批弹窗）。前人调研来源链接与
> 结论已记入 `AGENTS.md`。**阶段二待办**：`ModelRunner` 独立可测组件（`model_runner.hpp/.cpp`）
> 抽取与 `TurnContext` 显式状态传递收口。

> **阶段二完成记录（2027-01-01，`ARCH-5` 全部收口）**：新增独立内部模块
> `examples/jing/model_runner.hpp/.cpp`（`libliui_jing` 与 `libliui_jing_agent_test` 均已编入，零公共 ABI
> 变更）。`ModelRunner` 提供 `run_once`（单次流式结果 `ModelTurnResult` 汇总）与 `run_with_retries`
> （候选模型循环 + 普通重试退避 + `Retry-After` 优先 + 指数封顶 0.9~1.1 抖动 + 空响应重试 + 可中断
> 退避），纯函数 `model_retry_delay_ms`（splitmix64 确定性种子可测）与 `is_empty_model_completion`
> 独立导出；不传 `invoke` 时直走 `perform_openai_stream` 打 HTTP，传入 `Hooks.invoke` 时兼容 `Agent`
> 的 `model_` 回调并通过 `reset/get_diagnostics` 同步结构化诊断。`run_turn_impl` 原 210 行候选/重试
> 三层嵌套循环已替换为 `ModelRunner::run_with_retries` 调用，原 4 个非配额自愈逻辑（`file_id` 刷新、
> `title` 剥离、`latest_reminder` 剥离、上下文压缩）原代码逐字移入 `on_recoverable_failure` hook
> （`continue` 改为 `return true`），保持不消耗重试配额语义；`last_request_elapsed_ms` 改由
> `ModelTurnResult.last_elapsed_ms` 内聚回传。`run_turn_impl` 由阶段二前 841 行降至 745 行（控制流最重的
> 工具循环与重试候选循环均已外移为命名组件）。**`TurnContext` 明确取舍**：`rebuild_messages` 与上下文
> 前缀缓存增量统计闭包不宜为形式统一做大面积捕获改名，保留已抽出的 `ModelRunner` 与
> `execute_tool_calls` 组件边界与局部职责 lambda，不再强推 `TurnContext` 结构体搬迁。
> **验证**：`ctest -R '^jing\.agent$'` 1/1 通过（新增 3 组不构造 `Agent` 的 `ModelRunner` 独立测试：
> 直打本地 HTTP SSE 验证 content/title/usage/request_id/诊断聚合；纯函数 Retry-After 优先与封顶抖动
> 确定性、`content_filter` 非空响应判定、注入 StreamFn 验证 model-a 重试耗尽切 model-b 共 3 次尝试且
> `used_account_token` 全脱敏；`model_retry_limit=0` 时 `on_recoverable_failure` 自愈重试成功）；
> 带 Wayland 环境实跑 `jing.fallback` **1/1 通过**（503 切备用模型窗口端到端）、`jing.sessions` 通过；
> `test_jing_observability.py` 与 `test_jing_auth_401.py` PASS；新增代码零编译警告；LAP 窗口冒烟
> （首轮 503 带 request_id → 46ms 退避重试 → 成功返回正文 + `delta.title`）截图核对标题自动更新、
> 用量行 `失败尝试 1 次`/`request_id req-200-retry`/模型耗时准确、右栏重试留痕完整且不污染对话正文。

### ARCH-6 模型历史 `history_` 后写覆盖与“启动顺序决定谁是写入者”的一致性隐患（CAS 部分已完成，2027-01-01）

- **现状（文档自认 + 代码结构印证）**：
  - `events` 表是 append-only，且在 `BEGIN IMMEDIATE` 事务里用 `MAX(seq)+1` 分配
    序号，多写入者追加事件本身不会撞唯一约束（`JING.md` 2249–2252 行说明）；
  - 但 Agent 的模型历史 `history_` 持久化是 **`agent` 历史后写覆盖先写**
    （`JING.md` 2251 行原文：“`agent` 历史仍是后写覆盖先写，所以仍推荐单一写入者”）；
  - 本地普通窗口与守护进程的单写入者切换**依赖启动先后顺序**：若本机守护进程
    先跑，后开的窗口自动变成客户端走 `rpc-server.sock`；但如果窗口先开着直写，
    守护进程之后才启动，**已开的窗口不会自动切到客户端模式，必须重启窗口**
    （`JING.md` 2245–2247 行明确记载）——这个窗口期内两个进程都在直写同一状态
    目录，后结束的进程会把旧内存 `history_` 整体覆盖写回，**抹掉另一个进程刚
    追加的模型历史步骤**（事件流里可能还在，但恢复给模型的历史被回滚了）。
- **不合理之处**：景把“机器记忆：不丢、可恢复、来源链完整”作为核心北极星，却
  让模型真正消费的历史存在“内存快照最后写赢”的双写覆盖窗口；同时客户端模式与
  直写模式的切换具有隐式启动顺序依赖，用户很难察觉自己处在双写窗口里。
- **目标方案（不推翻 SessionStore 表，先消除覆盖语义）**：
  1. **历史版本化 CAS**：给会话持久化历史记录增加单调递增的 `history_version`
     （或绑定最后一条已消费事件的 `seq`），写入时在同一 SQLite `BEGIN IMMEDIATE`
     事务里校验 `current_version == expected_version`，不符则拒绝覆盖并重新加载
     最新事件重放/合并（乐观锁），彻底消灭后写盲覆盖；
  2. **历史可从 append-only 事件重建**：把恢复给模型的 `history_` 视为由持久化
     `events`（user/assistant/tool/compaction 事件）**确定性投影**出的缓存视图
     （进程启动或发生冲突时按 `session_id` 顺序 fold 事件得到模型消息列表），
     而不是一份独立可变的内存真源；压缩摘要同样作为一条持久化压缩事件落库，重放
     到压缩点时用摘要替换前缀即可；
  3. **统一本地窗口连接策略**：本地窗口启动时永远先探测权威写入者（socket 是否
     存在/锁是否被持有），并监听一个轻量本机通知或定期探测；若本机窗口直写期间
     有守护进程启动，新守护进程改为**复用已持锁进程的 socket 中继或等待锁释放**
     （现在非 `--serve` 的普通窗口只持 `jing.lock`，可让它同时持有并服务
     `rpc-server.sock` 或明确禁止守护进程在它存活时接管直写），消除“晚来进程
     改变存量窗口写入语义”的灰色地带。
- **验收标准**：模拟两个 `SessionStore` 实例交替写同一 `session_id` 历史，
  CAS 保证任何一个写入的条目不被另一个静默覆盖；窗口先开再启动守护进程的顺序
  下不再产生双写者。

> **实施记录与取舍边界（2027-01-01）**：
> - 目标第 1 点（历史版本化 CAS）已完整落地：`session_state` 平滑补列 `history_version`（`PRAGMA
>   table_info` 探测 + `ALTER TABLE`，`user_version` 保持 1 不变）；`save_agent_history`/`save_agent_history_for`
>   统一走 `BEGIN IMMEDIATE` 内版本校验 + 冲突合并写回，当前会话内存 `history_` 与窗口 `Agent` 内存历史
>   同步收敛；另提供严格拒绝式 `save_agent_history_cas`。第 2 点的“以事件重放为唯一模型历史真源”
>   未推翻现有 `session_state` 快照缓存表，改为以 CAS + 合并消除盲覆盖（重放合并分支/旧 checkpoint 仍按
>   显式 `set_agent_history` 语义处理）。
> - 验证：`ctest -R '^(jing\.sessions|jing\.agent)$'` 2/2 通过（`session_store_test.cpp` 新增两个独立
>   `SessionStore` 实例交替写同一 `session_id` 测试：过期版本 B 保存触发自动合并保留双方消息；严格 CAS
>   过期版本拒绝不改盘；8 轮 A/B 各 8 条唯一消息共 18 条消息在第三方新实例读盘中**全部保留无丢失**；
>   `PRAGMA user_version == 1` 断言通过）；既有 `test_jing_rpc.py` rc=0 通过；LAP 窗口冒烟验证窗口
>   `persist_agent_history` 正常落盘且 `history_version >= 1`。
> - 第 3 点（守护进程晚启动时已开窗口自动切为客户端）**保留现有“重启窗口后切客户端”约定并如实记录**：
>   自动把运行中直写窗口迁移到晚启动守护进程需要跨进程热迁移 socket transport，风险大；现在通过 CAS
>   已保证即使该窗口期内出现两个写入者，双方的模型历史条目也不会被静默覆盖丢失（文档已同步说明）。

### ARCH-7 权限控制依赖手写 bash 字符串“只读分类器”打地鼠，未用 Linux 内核执行沙箱（已完成，2027-01-01）

- **现状（已验证）**：为了让“工作区内修改”权限下部分 shell 命令免审批，景在
  `agent.cpp` 开头维护了一套约 **170+ 行的 shell 分词与参数白/黑名单解析器**
  （`readonly_simple_command` / `shell_command_read_only` 等），试图证明一条
  bash 命令字符串“绝对只读”。为此已经踩过并修补了 `git`（`core.fsmonitor`）、
  `sed`（`e` 执行命令 / `w` 写文件）、`uniq`/`xxd`/`tree`（第二参数写文件）、
  `find -exec`、``sort -o``、`rg --pre`、``ss -K``、`journalctl --rotate` 等一连串
  反例（见 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) 629–647 行与
  [`history/JING-SECURITY-RESEARCH-2026-12.md`](JING-SECURITY-RESEARCH-2026-12.md)）。
- **为什么不合理（架构层面）**：
  - **bash 语义无限而白名单规则有限**：可执行程序自身的参数（尤其是 `-c`、
    配置文件、环境变量如 `GIT_CONFIG_*`、`BASH_ENV`、`LD_PRELOAD`）与用户环境
    变化无穷；用字符串分词去证明任意进程“无写副作用”在理论上不可靠，每一次新
    发现的绕过都是一次生产风险；
  - **有安全机制却放错层**：景已经在 C++ 里给 shell 子进程做了 cgroup v2
    资源限制（内存/PID），说明景完全有能力在 fork/exec 之间对子进程做内核级
    约束，却在文件系统写入上只靠字符串猜测。
- **目标方案（用 Linux 原生能力替代字符串证明，不引外部框架）**：
  1. **接入 Linux Landlock LSM 执行沙箱（内核 5.13+ 起内置，纯 syscall 无需 root）**：
     在 shell 子进程 `exec` 之前调用 `landlock_create_ruleset` / `landlock_add_rule`
     / `landlock_restrict_self`（配合 `prctl(PR_SET_NO_NEW_PRIVS, 1)`）施加文件系统
     权限规则：
     - **只读沙箱档**：整个文件系统只放行 `LANDLOCK_ACCESS_FS_READ_FILE` /
       `READ_DIR`，**不授予任何写权限**；规则一旦 enforce 对该进程及其所有子
       进程不可逆生效（不能靠 bash 语法、`LD_PRELOAD` 或子进程绕过）；
     - **工作区写沙箱档**：只对工作区根目录 fd 授予写相关权限（写文件、建删
       文件目录等），其余文件系统路径只读（`~/.local/state` 等景自身目录按需
       只读或按明确白名单放行）。
     - 启动时探测内核 Landlock ABI 版本，可用则启用。
  2. **权限策略简化**：Landlock 可用后，“只读命令自动免审批”不再需要 bash
     参数分类器来证明安全——命令直接在只读 Landlock 沙箱里跑，写不进去就是内核
     直接返回 `EACCES`；保留现有白名单最多作为“连沙箱都不想进/减少弹窗噪音”的
     体验优化或直接默认所有只读沙箱内 shell 免审批、非沙箱命令才弹审批。
  3. **回退策略**：当内核不支持 Landlock（或 ABI 探测失败）时，回退为保守行为
     ——shell 默认全部弹审批，只有景自己的**原生结构化只读工具**（`fs_read`、
     `fs_list`、`fs_stat`、`process_*`、`session_search` 等本身就是 C++ 只读函数、
     不经过 bash 的工具）免审批；字符串分类器退役或仅作非默认兼容选项。
  4. **边界文档同步**：在文档中明确区分“**执行沙箱（限制命令能改哪些文件）**”与
     “**数据保密（防同 uid 进程读取本地明文库）**”——前者用于防误操作，是本次
     新增能力；后者依然按 `JING.md` §6 声明不做，互不混淆。
- **验收标准**：在开启只读 Landlock 沙箱后，用 `bash -c 'echo x > /tmp/landlock_probe'`
  以及任意复杂嵌套命令（含 `$(...)`、管道、子 shell）尝试写文件，均被内核
  拒绝（返回非零退出码/EPERM/EACCES），即使白名单分类器误判为只读也无法写盘。

> **实施与验收记录（2027-01-01）**：
> - 新增 `landlock_sandbox.hpp/.cpp`（纯 syscall，零公共 ABI 变更），父进程预构建 ruleset fd 与参数、
>   子进程仅纯 syscall 施加 Landlock（零 malloc 防多线程 fork 死锁）、失败 `_exit(126)` 拒绝执行。
>   只读沙箱给 `/` 授 `READ_FILE|READ_DIR|EXECUTE`、单独给 `/dev/null`/`/dev/zero` 授 `WRITE_FILE`
>   （同一 layer 内规则取并集，官方文档证实），强制要求 ABI ≥ 3（具备 `TRUNCATE` 位，本机实测 ABI = 11）。
> - 策略落地：`read_only` 模式非 TTY 非交互 stdin 的 shell 直接在只读沙箱免审批运行；`workspace_write`
>   白名单免审批只读命令进只读沙箱（消除白名单误判风险），非白名单保留审批并在批准后走原执行器（保护
>   正常写 `/tmp` 临时文件、stdin、后台 job、信号管理等既有行为）；另提供完整 `workspace_write` 沙箱原语
>   供显式目录写入隔离调用。环境变量 `JING_LANDLOCK_SANDBOX=0` 或 `AgentSettings.landlock_sandbox_enabled=false`
>   可回退到原字符串分类器策略（内核 ABI < 3 自动回退）。
> - 验证：`ctest -R '^jing\.agent$'` 1/1 通过（新增 6 组真实内核 Landlock 测试：只读命令与 `2>/dev/null`
>   成功、重定向/tee/truncate/子 shell/循环/外部 `dd` 写全部被内核拒绝且预置原文件字节不变、`workspace_write`
>   沙箱内可写沙箱外拒绝、`Agent` `read_only` 免审批拦截写入零审批弹窗、`workspace_write` 白名单沙箱+审批后原路径
>   正常；原两条字符串白名单拒绝用例显式 `landlock_sandbox_enabled=false` 继续覆盖回退路径）；既有 `test_jing_jobs.py`
>   （带 Wayland）与 `test_jing_rpc.py` 定点脚本 rc=0 通过；LAP 窗口冒烟在真实 GUI 切 `read_only` 权限后验证模型
>   shell 写文件被内核拒绝、目标文件未生成且回合正常完成。边界已在 `JING.md` 与 `IMPLEMENTATION-STATUS.md`
>   如实声明（不防读取/网络/`chmod` 等元数据）。

### ARCH-8 自定义 JSONL/RPC 协议 server/client 手写两套，编解码逻辑散落在巨石中（已完成：共享 `rpc_messages.hpp` 与 `JingRpcHub` 独立 TU 均已落地）

- **现状（已验证）**：`libliui_jing` 有 3 种协议角色：普通 stdin/stdout JSONL
  RPC、`--serve` 多客户端 server（`rpc-server.sock` 中继 + 状态/会话/锁推送）、
  `--remote-session` 远程客户端。这些协议的命令字符串（`"session.open"`、
  `"session.entries"`、`"artifact.read"`、`"host.select"` 等）和 JSON 字段名
  在 `main.cpp` 的 server 分发、server 响应构造、client 请求构造、client 响应
  解析四处分别手写，没有共享的消息结构体或字段常量表。
- **不合理之处**：协议字段拼写和可选字段缺省行为只能靠人肉对齐；新增一个字段
  （比如这次要加的 `file_id`、原生标题 `title`）要在 2.8 万行 `main.cpp` 的不同
  位置改 3–4 处，漏改客户端解析就会静默丢字段（`tests/jing` 里 38 个测试大量是
  手工 RPC 集成测试，维护成本高）。
- **目标方案**：
  1. 抽出 `examples/jing/rpc_messages.hpp`：集中定义命令名常量
     （`inline constexpr std::string_view kCmdSessionOpen = "session.open";` 等）、
     事件名常量，以及关键载荷的编解码辅助函数（`encode_prompt(...)`、
     `decode_session_entries(...)` 等），server 端解析与 client 端构造都调用同一
     份代码；
  2. 把多客户端 hub（连接表、writer 队列、`turn_owner` 锁与 FIFO 队列、`client_msg_id`
     去重）从 `main.cpp` 拆成独立的 `JingRpcHub` 类（与 `ARCH-1` 协同推进）；
  3. 协议文档（`JING.md` §13）附一份命令-字段-方向对照表，改协议必须同步更新。
- **验收标准**：命令名和事件名不再以裸字符串字面量散落在 `main.cpp` 的 if/else
  里；本次改动涉及的 `tests/jing/test_jing_rpc*.py` 与远程会话测试按单脚本增量跑通，
  并通过 LAP 连接验证状态/会话推送（不默认全量跑全部 RPC 测试）。

> **完成记录（2027-01-01）**：新增 header-only 共享协议头 `examples/jing/rpc_messages.hpp`
> （`namespace jing::rpcmsg`，零公共 ABI）。集中定义 22 个 `kCmd*` 命令常量、7 个 `kType*` 帧类型常量、
> 4 个 `kEvent*` 事件名常量（`char[]` 类型避免 nlohmann initializer_list 推导歧义）与 server/client
> 共用编解码函数（`encode/decode_prompt`、`approval`、`question`、`approval_request`、`question_request`、
> `encode_response`、`encode_event`、`encode_session_open`、`session_entries` 与 `artifact.read` 共用
> limit/16MiB 归一化函数、`encode_link_closed`、`read_string`/`read_bool`/`read_u64` 防类型异常）。
> `main.cpp` 中全部 RPC 命令/帧类型的 `type == "<字面量>"` 与 `{"type", "<字面量>"}` 已清零替换为常量，
> server 解析与 client 构造上述载荷已调用同一套编解码函数。`JING.md` 新增 §13.1 完整命令-字段-方向-
> 编解码函数对照表，约定改协议必须同步改 `rpc_messages.hpp` 与该表。前人经验来源链接（Codex App Server、
> `codex-codes`、wire protocol 帧分类与测试收件箱缓存教训）已记入 `AGENTS.md`。
> **验收核对**：增量编译 `libliui_jing` 与 `libliui_jing_agent_test`，`ctest -R '^jing\.agent$'` 1/1 通过；
> 单脚本增量跑 `test_jing_rpc.py`、`test_jing_rpc_clients.py`、`test_jing_rpc_headless.py`、
> `test_jing_remote_clients.py` **四个全部 rc=0**（未默认全跑 38 个脚本）；LAP + 实时 socket 现场验证：
> `get_state`/`session.new` 响应、`state` 广播推送、`prompt` accepted 响应与 `turn_finished` 事件、
> `prompt.text` 传非字符串返回干净 `ok:false` 错误信封全部正确；另将 LAP 窗口在同一临时 `JING_STATE_DIR`
> 下自动以客户端模式接入 `--serve`，外部 socket 发的消息与模型回复实时同步到窗口 UI（截图核对会话列表、
> 标题与回复正文均已镜像显示；观察到一个与本次改动无关的既有边界：极快背靠背发 `session.new`+`prompt` 时，
> `mirror_remote_entries` 在非当前会话分支用 `append_to` 追加可能使镜像用户条目出现重复，保持原逻辑未动）。
> **`JingRpcHub` 协同边界**：目标 2 的多客户端 hub（连接表、writer 队列、`turn_owner` FIFO 与
> `client_msg_id` 去重）抽成独立 `JingRpcHub` 类按原文“与 `ARCH-1` 协同推进”，将在 `ARCH-1` 拆 `main.cpp`
> 时移入独立翻译单元并直接复用本 `rpc_messages.hpp`，不阻塞本次协议单一真源验收。

> **目标 2 收口补充（2027-01-01）**：`JingRpcHub` 已随 `ARCH-1` 第一批拆分为独立类并落入 `examples/jing/app_rpc_server.hpp/.cpp`（连接表、读写线程、有界队列背压、连接生命周期均在其中），至此 `ARCH-8` 三点目标全部落地。

### ARCH-9 规范文档与代码/历史决策自相矛盾，契约可读性下降（已完成：三点全部落地）

- **具体证据（已验证）**：
  1. [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §7“明确不做”第 492 行写着“**不做网络服务端、桌面全局
     输入**”，但同一篇文档 §12（2219 行起）详细描述了已实现的
     `--headless` 远程会话 server（`rpc-server.sock`），模块表与工具列表也已
     实现 `desktop_input`（EIS 全局键鼠输入）桌面控制——同一份权威规范前后矛盾；
  2. 文档开头、§4“首版垂直切片”、§9“运行首版”仍把大量早已成为现状的历史验收
     流水（几十条“`jing.agent` 还验证……”的 B-xxx 过程记录）放在规范正文中，
     读者难以分辨哪些是**当前对外契约**，哪些是**历史里程碑流水账**；
  3. 代码注释与实现直接矛盾：`agent.cpp` 2958 行注释写保留 `reasoning_content`
     “so the next request reuses the exact history prefix”，但作用域仅限
     `kimi` 且随后 DeepSeek 在 8636 行又被删掉——误导读者以为 DeepSeek 历史也
     保留了思维链。
- **改进方案**：
  1. 借本次 DeepSeek 适配修订 `JING.md` §7 表述，改为准确反映现状的边界：
     例如“**不暴露未认证的公网/TCP 服务端口**（远程会话与 unixd 只经同 uid
     UDS、SSH 转发与 SO_PEERCRED 认证）；**桌面全局输入与屏幕捕获默认关闭，需
     用户独立授权并经 Wayland portal / libei 系统机制**”；§6.7“运行授权边界”
     同样核对一致。
  2. 将 §4 中的历史首版验收流水迁到 `docs/history/` 归档文件，在 `JING.md` 只
     保留指向链接；把 `JING.md` 收敛为“当前定位、模块契约、用户须知、当前运行
     与配置参考、协议参考”。
  3. 本次修改涉及的所有源码文件，顺手修正与行为不符的注释（尤其是 reasoning
     回传、权限分类器不再是安全边界等注释），做到代码行为、注释、文档三者一致。
- **验收标准**：`python3 scripts/check_docs_links.py` 通过；文档中不再出现与
  已实现功能直接冲突的“不做 X”条款（真实非目标用准确限定语表述）。

> **进度记录（2027-01-01）**：第 1 点已完成（本 commit 为纯文档提交，按纪律未跑构建与测试）：
> `JING.md` §7 删除了与 §6.7、§12 冲突的“不做网络服务端、桌面全局输入”和“不把 Agent Loop、聊天放进系统
> 无头服务”绝对表述，改为“不暴露未认证公网/TCP 端口（仅同 uid UDS + SO_PEERCRED + SSH 转发）”、“桌面屏幕
> 捕获与全局键鼠输入默认关闭，需用户显式授权并经 Wayland portal / libei 开启”；§7 中“不做沙箱”绝对表述
> 校准为“不做防同 uid 读取的保密型沙箱”，并说明已落地的 Landlock 执行沙箱只约束文件写入不承担数据保密。
> 第 3 点中 `reasoning_content` 与权限分类器过时注释已随 `DS-A1`/`ARCH-7` 代码修改清理；第 2 点 §4 历史首版
> 验收流水迁移至 `docs/history/` 归档留待 `ARCH-9` 收口轮执行。

> **进度补充（2027-01-01，纯文档提交）**：第 2 点历史流水归档完成。`JING.md` §4 的 129–151 行
> 首版定位契约保留在正文，原 153–266 行“当前首版状态”与“后续阶段”流水（约 110 行 B-xxx/`jing.*`
> 里程碑过程记录）已原样迁入 [`history/JING-FIRST-SLICE-ACCEPTANCE.md`](JING-FIRST-SLICE-ACCEPTANCE.md)
> （内部相对链接已改为 `../` 前缀），§4 原位仅保留指向链接与当前契约查阅指引；同步校准 `JING.md` §1
> “无头端不是 Agent Host”表述以区分 `libliui-unixd` 系统能力端与景自身 `--mode rpc --serve --headless`
> 会话服务，并在 `docs/history/README.md` 索引登记。第 3 点涉及 `agent.cpp` 等源码注释修改，按增量纪律
> 放入紧随的代码提交中完成（不混入纯文档提交）。

> **最终收口（2027-01-01，随代码提交完成第 3 点）**：核实 `agent.cpp` 3730 行 `reasoning_content`
> 注释已是正确现状（DeepSeek/Kimi 均回传、不再按 provider 剥离，旧误导注释已在 `DS-A1` 清理）；
> 在 `shell_command_read_only` 函数上方新增边界注释，明确 Landlock 沙箱开启时字符串白名单只是额外
> 收窄层而非唯一安全边界（权限分类器、代码注释与 `JING.md` §6.7/§7/§9 三处口径现已一致）。
> `ARCH-9` 第 1、2、3 点至此全部完成。

---

## 6. 协议路线决策备忘：Chat Completions 还是 Anthropic Messages？

调研确认，DSH 主力 DeepSeek 适配器默认走 `https://api.deepseek.com/anthropic`
（Anthropic Messages 格式），而景走 `https://api.deepseek.com/chat/completions`
（OpenAI Chat Completions）。两者**不是所有能力都等价**。以下是官方文档核实的
能力对照表：

| 能力 | Chat Completions（景当前） | Anthropic Messages（DSH 主力） | Responses API |
|---|---|---|---|
| 思考开关 | `reasoning_effort:"none"` 或 `thinking.type:"disabled"` | `thinking.type:"disabled"` | `reasoning.effort:"none"` |
| 思考强度 | `reasoning_effort: low/high/max` | `output_config.effort: low/high/max` | `reasoning.effort: low/high/max` |
| 工具轮思维链回传 | `reasoning_content`（带 tools 必须回传） | `thinking` 内容块 + `signature`（建议原样回传） | reasoning item 回传 |
| 原生图片输入 | **支持**（`image_url` / `file` 块） | **支持**（`image` source: base64/url/file） | **支持**（`input_image`） |
| Files API 上传复用 `file_id` | **支持**（`POST /files`） | **支持**（`POST /anthropic/v1/files`） | **支持** |
| PDF/Office 官方文档解析 | **支持**（`file` 块引用 `file_id`） | **支持**（`document` 块引用 `file_id`） | **支持** |
| 免费原生会话标题 `title.enabled` | **支持**（最后 chunk `delta.title`） | **支持**（`message_delta.delta.title`） | **支持**（`response.title`） |
| 服务端联网工具（Chatbot 向） | **支持**（`server_tool_event` / `server_tool_calls`） | **支持**（`server_tool_use` 内容块） | **支持** |
| `latest_reminder` 用户元信息角色 | **支持** | **支持** | **不支持** |
| 独立 Search API / Fetch API（REST） | 与对话协议无关，直接 HTTP 调即可 | 同左 | 同左 |
| **`defer_loading` 延迟加载工具 / 中途 `tool_addition` 加载** | **不支持**（官方表格明确） | **支持（仅 `deepseek-flash`）** | **支持（仅 `deepseek-flash`）** |
| **历史中途 `system` 消息更新提示词（`in-history`）** | 官方未在 `api_capabilities` 承诺（只列在 `anthropic_messages` 下） | **支持（仅 `deepseek-flash`）** | 按 Responses 规范 |

- **`defer_loading` 为什么与缓存有关（官方原文结论）**：官方[工具调用指南](https://api-docs.deepseek.com/zh-cn/guides/tool_calls)
  说明，改变顶层 `tools` 数组中非延迟加载的工具集合会改变请求开头提示词，可能
  导致之前落盘的缓存前缀无法匹配；延迟加载把新工具 schema 追加在对话历史之后，
  不动开头部分，已落盘缓存前缀仍然有效。
- **对景的明确建议**：
  1. **前中期继续用 Chat Completions 完成本文 A/B/C 大部分条目**——除了
     `defer_loading` 延迟加载和历史内 `system` 提示增量，其它对 DeepSeek 的主力
     适配在 Chat Completions 上**全能做**，完全不必换协议。
  2. 过渡期保护工具缓存的小习惯：自定义工具合并进 `tools` 时**固定排序（如按
     名称字典序）并只往末尾追加**，不在工具列表中间插入或随机重排，保持前缀字节
     稳定。
  3. **何时再加 Anthropic Messages 后端**：只有当景决定把“数十/上百个动态自编辑
     工具的按需加载（不破坏前缀缓存）+ `deepseek-flash` 历史内系统提示增量更新”
     列为正式需求时，再为 DeepSeek 增加一条 Messages transport（请求地址
     `https://api.deepseek.com/anthropic/v1/messages`，认证 `x-api-key` 或账号
     token，图片引用 `file_id` 时带 `anthropic-beta: files-api-2025-04-14`）。
     借助 `ARCH-2` 的 `ApiDialect` 抽象，这只会新增一个请求序列化器 + 一个 SSE
     解析器，`Agent Loop`、工具执行、SessionStore、UI 全部复用（如同 DSH 里
     `llm-deepseek` 与 `llm-pi-ai` 并存的关系）。

---

## 7. 推荐实施批次、依赖关系与验收纪律

### 7.0 执行前提：模型限流与并发保护（2026-12-31 用户指定）

- **这几轮只做调研与文档**：用户当前另一个线程正在跑占用模型配额的任务（该模型
  请求经常撞限流墙），因此调研阶段只做只读源码/文档阅读与文档写入，不改运行代码、
  不跑重型构建、不刷真实模型 API；
- **正式执行代码改动前由用户先停掉另一个线程**：确保账号级请求率/并发配额不被两个
  线程同时打满。官方并发限制是按**账号粒度**计算的（与 API key 数量无关，见官方
  [限速与隔离](https://api-docs.deepseek.com/zh-cn/quick_start/rate_limit)），两个
  Agent 线程同时跑长任务/多工具循环很容易互相挤压；
- **执行期我方纪律**：
  1. **串行单线程做任务**：不为了赶工并行拉起多个同时请求模型的子代理线程；
  2. **逻辑测试优先用本地假模型 HTTP 服务**（复用 `tests/jing` 里的本地假服务
     模式），真实 DeepSeek/Kimi API 只在局部逻辑验证通过后**少量、按需、串行**
     发起当前改动所需的最小冒烟请求（通常每个场景 1–2 次），不在循环里反复刷
     真实 API，不开无限 `always` 重试模式打限流；
  3. 若冒烟遇到 429，严格按响应 `Retry-After` 等待或暂停报告用户，不立即连续重发。

#### 目标机打包实测流程约定（2026-12-31 用户指定；本轮仅立约定，暂不执行）

- **总原则**：景的真机/正常 Arch 环境实测放到另一台 Arch 机器上做，**本机开发机
  不用 `pacman -U` 安装 `libliui` / `libliui-jing`**（本机只做改代码、增量构建验证与
  打包；日常逻辑冒烟仍可用本机 build 目录 + 本地假模型 + LAP 临时状态目录，不装系统）。
- **打包 → 推送 → 目标机安装实测的标准链路**（仓库已写好 PKGBUILD，直接复用）：
  1. **打包前代码必须已 commit**：项目 `packaging/arch/PKGBUILD` 的源码源是
     `git+file://<本仓库路径>#branch=main`——只打 `main` 分支已提交内容，工作区没
     commit 的改动不会进包；
  2. **在本机用项目自带 `packaging/arch/PKGBUILD` 打包**（split 包 `libliui` 与
     `libliui-jing`，只保留这一个 Arch 打包配置，不新增其它打包格式）；
  3. **防同名旧包误传（已实测确认的真实坑）**：`PKGBUILD` 的 `pkgver` 写死 `0.1.0`、
     `pkgrel=1`，而 `packaging/arch/` 目录下已经存有 12-22 打出的同名 `.pkg.tar.zst`
     文件。打包时必须设干净的 `PKGDEST`（如
     `PKGDEST=/tmp/jing-pkgs-$(git rev-parse --short HEAD)`），或先移走旧包；打出后
     检查新包时间戳并记录 `sha256sum`，确保传的是刚打出来的包而不是旧包；
  4. **推送到目标机临时目录**：`scp` 把 `libliui` 和 `libliui-jing` **两个包一起**
     传到目标机同一目录，在目标机核对 `sha256sum` 一致；
  5. **目标机先停旧进程再装**：退出目标机上的景窗口，执行
     `systemctl --user stop libliui-jing-rpc.service libliui-unixd.service` 并确认没有
     残留 `libliui_jing` / `libliui_unixd` 进程后，在目标机用**同一条 `pacman -U`
     命令同时安装两个包**（`libliui-jing` 声明了 `libliui=$pkgver-$pkgrel` 精确依赖）：
     `sudo pacman -U <dir>/libliui-*.pkg.tar.zst <dir>/libliui-jing-*.pkg.tar.zst`；
  6. **作为正常 Arch 应用实测**：安装后在目标机正常启动景 GUI，或按需启动目标机的
     `libliui-jing-rpc.service` / 无头 RPC 服务进行实测（可看目标机
     `journalctl --user -u libliui-jing-rpc` 日志、通过 SSH/RPC/LAP 调用或 GUI 操作验证）。
     涉及真实模型 API 的实测同样遵守“先确认本机另一模型线程已停、少量串行按需发请求”
     的限流前提。
- **本机打包依赖与系统更新前提**：本机缺打包用 `makedepends`（如 `clang>=23`、`lld`、
  `cmake>=4`、`libei`、`tesseract` 等）时，允许在本机安装这些**编译依赖包**（不属于安装
  景本体）；目标机若因系统滚动库版本低于本机链接版本导致 `pacman -U` 依赖报错，先对
  目标机做正常 `pacman -Syu` 系统库更新再安装（执行前征得用户同意）。
- **目标机已确认（2026-12-31 用户确认 `node` 系笔误）**：
  - 目标实测机就是 **`note`（`ssh note`，`192.168.1.3`）**（用户口述中的 `node` 是笔误，
    无需配置 `node` 主机名）；
  - 只读核实状态：`note` 为 Arch Linux x86_64、免密 SSH 可达、机器自身 hostname 为
    `note`，当前已通过 pacman 安装 `libliui 0.1.0-1` 与 `libliui-jing 0.1.0-1`；
  - **当前只立上述约定，未启动目标执行**：未打包、未向 `note` 推包、未安装或重启
    任何服务；待用户明确下达开始执行指令后才按本链路操作。

#### P0 里程碑打包与暂存现场记录（2027-01-01，跨轮恢复用）

- **P0 代码已全部完成并推送**：`DS-A1`～`DS-A5` 对应 commit `24a6a0b`（DS-A1/A2）、
  `55c3e15`（DS-A3/A4）、`3d4aaf8`（DS-A5）。
- **P0 Arch 包已在本机干净打出并推送至目标机暂存（未安装）**：
  - 源码 commit：`3d4aaf8`（`libliui` / `libliui-jing` 包均标记 `0.1.0-1`）；
  - 本机构建方式：`packaging/arch/PKGBUILD` + 独立临时
    `BUILDDIR=/tmp/jing-pkgbuild-work-3d4aaf8`、`PKGDEST=/tmp/jing-pkgs-3d4aaf8`、
    `SRCDEST=/tmp/jing-pkgbuild-src-3d4aaf8`（仓库 `git status` 完全干净、未污染
    `packaging/arch/`；构建日志 `/tmp/jing-makepkg-3d4aaf8.log`）；
  - 已推送位置：`note:/tmp/jing-pkg-3d4aaf8/` 下的
    `libliui-0.1.0-1-x86_64.pkg.tar.zst`（sha256
    `d0f05a05d51b28fc962233aaf4b555838c288cbf024302dc327dfed1344180d6`）与
    `libliui-jing-0.1.0-1-x86_64.pkg.tar.zst`（sha256
    `adf6ff3f9dcb63510f7c27b90472295b7be0ab6bbb15eebc60771b1c06fac27d`），
    两端 sha256 已核对一致；本机未安装任何景包。
- **【已完成】目标机 `note` 正常 Arch 安装与真机 DeepSeek 实测记录（2027-01-01，取代旧暂存包）**：
  - **提权凭据**：用户提供 `note` 的 sudo 密码文件位于本机 `/home/wrz/.secrets/note-sudo`（4 字节，0600）。
    **安全纪律**：密码值绝不写进命令行参数、日志、索引或仓库；在 Python 内读取后通过 `ssh note 'sudo -S -p "" ...'`
    的 stdin 传入（首次用 `sudo -S -p "" -v` 验证 rc=0 确认可用）。
  - **安装包（commit `35616ce`，包含全部 DS-A/B/C 与 ARCH-1～ARCH-9 改动）**：
    本机用 `packaging/arch/PKGBUILD` 设干净 `BUILDDIR`/`PKGDEST`/`SRCDEST` 在独立目录完整 `makepkg -f` 打出（rc=0），
    本机持久备份于 `/home/wrz/jing/pkgs-arch-ready/`（含 `SHA256SUMS.txt`）：
    - `libliui-0.1.0-1-x86_64.pkg.tar.zst` sha256 `15d370b073d1a976efdc7f420de39adb7d05a409f9b620f0e1d8701070e6f07b`；
    - `libliui-jing-0.1.0-1-x86_64.pkg.tar.zst` sha256 `fe2e5d250168fc231d14301fbe59254c26363f36b0ad6c8f034bb9f609d0f524`；
    通过 `scp` 传至 `note:/home/wrz/jing-pkg-test-35616ce/` 并核对两端 sha256 完全一致（旧的 `/tmp/jing-pkg-3d4aaf8` 暂存包未再使用）。
  - **标准 Arch 安装过程**：先在 `note` 停止 `libliui-jing-rpc.service` 与 `libliui-unixd.service` 用户服务并确认无残留
    `libliui_jing`/`libliui_unixd` 进程；再用**同一条** `sudo -S pacman -U --noconfirm <包1> <包2>` 同时安装两包（rc=0，
    post-transaction hooks 正常执行，本机从未执行 `pacman -U` 景本体）；随后 `systemctl --user start libliui-unixd.service
    libliui-jing-rpc.service` 重启并确认两个服务均 `active`，`/usr/bin/libliui_jing` 更新为 mtime `2027-01-01 03:31:39` 的新二进制，
    新 RPC 服务进程在运行。`note` 环境为 Arch x86_64、glibc 2.44、内核 `7.3.11-arch1-2`、**Landlock ABI = 11**。
  - **真机 DeepSeek 实测结果**（在 `note` 用 `--mode rpc` 子进程 + **独立临时 `JING_STATE_DIR`** 隔离运行，不触碰正式 SQLite 与 socket）：
    - **凭据有效性发现**：`note` 本地原有的 `deepseek-account.json` token 已过期，直接实测返回 HTTP 401
      `Authentication Fails (invalid dsh token)`——顺带在 `note` 新装二进制上真机验证了 `DS-A5` 的 401 中文分类
      （“鉴权失败：账号登录态或 API Key 无效或已过期”）与 `request_id` 留痕完全正确。随后验证本机开发机当前有效的
      `deepseek-account.json` 通过加密 `scp` 临时送到 `note` 隐藏 0600 中转文件，复制进临时状态目录后**立即删除中转文件**，跑完再删临时目录。
    - **T1 工具执行闭环 + T2 同会话多轮历史回传**：`deepseek-flash`（`reasoning_effort=low`、`full_access`）收到
      “用 shell 执行 `printf note-ok`”请求，模型真实调用 shell 并回复“命令已执行，输出为 `note-ok`，退出码为 0”（HTTP 200 无报错）；
      紧接着在同一 session 发送 T2 带图片问题，带 `tool_calls` 的 assistant 多轮历史（含 `reasoning_content`）回传经 DeepSeek
      校验通过返回 HTTP 200（未报 400 缺 `reasoning_content`）。
    - **T2 图片视觉输入（`DS-C1`/`image_path`）**：用纯 Python 生成 64×64 纯蓝色 PNG，通过 RPC `prompt` 传 `image_path` 发送，
      模型回答 **`蓝色`**（`image_path` → artifact → 视觉请求全链路在目标机正确工作）。
    - **T3 Landlock 内核沙箱（`ARCH-7`）**：切 `read_only` 权限让模型用 shell 执行 `echo hacked > <探针文件>`，
      探针文件**未被创建**，模型报告收到 `Permission denied`（写入被 Landlock 拒绝）——在目标机内核 7.3（ABI 11）上沙箱真实生效。
  - **清理核验**：临时 `JING_STATE_DIR`、`work_dir` 与中转凭据文件全部删除无残留；`note` 正式两个用户服务保持 `active`，
    正式状态目录未受任何写入影响。
  - **【已完成】最终前端全量完成后的目标机终验（commit `009f763`，2027-01-01）**：
    - 在全部 `FE-00`～`FE-12` 完成并推送后，基于 `main`（`009f763`）在全新干净目录（`BUILDDIR=/tmp/jing-pkg-final-009f763/build`、
      `PKGDEST=.../pkg`、`SRCDEST=.../src`）用 `packaging/arch/PKGBUILD` 执行 `makepkg -f --noconfirm` 打出最终双包（rc=0）：
      - `libliui-0.1.0-1-x86_64.pkg.tar.zst` sha256 `d946b064eac7e5ba847f8db41d89ce2ce0e836ef77d8547ef0e3c84d1450c49e`；
      - `libliui-jing-0.1.0-1-x86_64.pkg.tar.zst` sha256 `d515d806175fb2f910310f9dfa97bcb0356a596d9c00e4cd0b82e5f7498693af`；
      持久备份于 `/home/wrz/jing/pkgs-arch-final/`（含 `SHA256SUMS.txt`）。本机未执行任何景包 `pacman -U`。
    - 推送至 `note:/home/wrz/jing-pkg-final-009f763/` 核对两端 sha256 完全一致；密码经 `/home/wrz/.secrets/note-sudo` 读入内存
      由 `sudo -S` stdin 传入（未出现在命令行/日志/仓库）。先停 `libliui-jing-rpc`/`libliui-unixd` 确认无残留进程，再用**同一条**
      `sudo -S pacman -U --noconfirm` 同装两包（rc=0），重启两个用户服务均确认 `active`，`/usr/bin/libliui_jing` 更新为新二进制
      （mtime `2027-01-01 06:51:42`）。
    - **后端真机终验**（隔离临时 `JING_STATE_DIR` + 临时 `work_dir`）：`deepseek-flash` shell 工具执行返回 `note-final-ok`（exit_code 0）；
      同会话第 2 轮传蓝色 PNG `image_path` 正确回答 `蓝色`（含工具调用与 `reasoning_content` 的历史回传 200 通过 + 视觉正常）；
      `read_only` 下 Landlock 写重定向被内核拦截、探针文件未生成（`probe_file_exists=False`）。
    - **前端 GUI 真机终验（目标机真实 Wayland）**：`note` 桌面存在 `/run/user/1000/wayland-1` socket，直接在 `note` 上用
      `WAYLAND_DISPLAY=wayland-1` 对新安装 `/usr/bin/libliui_jing` 运行仓库契约测试 `tests/jing/test_jing_contract.py`
      得到 **rc=0 全部通过**（核心 ID、bounds 中心点击一致性、5 个设置页签动态族、19 个命令注册与外部 action）；并通过 `scripts/lap`
      在目标机真实 Wayland 下实拍浅色界面截图，确认用户卡片、思考折叠卡片、代码块头部栏、右栏分段与终端卡片、圆角 Composer 与
      `menu_button` 在目标机安装版二进制上渲染完全正常。
    - **清理核验**：临时凭据中转文件（复制入临时目录后即删）、临时 `JING_STATE_DIR`/`work_dir` 与远端临时测试目录均已彻底清理无残留；
      `note` 正式 `libliui-jing-rpc.service` 与 `libliui-unixd.service` 保持 `active`，正式状态目录未受污染。至此全部后端与前端目标机终验完成。

### 7.1 批次划分（考虑返工成本的最优顺序，非单纯按编号顺序）

部分编号靠后的架构项体量很小，却是避免后续 DeepSeek 功能“叠补丁再返工”的前置
地基，推荐按下面顺序推进：

- **第 0 步：小体量结构地基先行（约 1 轮工作量）**
  - `ARCH-4` 网络层空闲超时与响应头/超时参数（为 `DS-A2`、`DS-A4` 提供底层能力）；
  - `ARCH-3` 结构化 `ModelError` 与 `ARCH-2` `ResolvedModelProfile` 模型快照
    （为所有 provider 判断、fallback、动态模型能力铺路；可先在 `Chat Completions`
    单 dialect 下落地，预留枚举即可）。
- **第 1 批：P0 协议正确性与生存性修复（直接见效）**
  - `DS-A1` 回传 `reasoning_content`（含存量历史实测策略）；
  - `DS-A2` 模型流改流空闲超时；
  - `DS-A3` `finish_reason` 三态处理（拒答撤回/截断提示/空响应重试）；
  - `DS-A4` `Retry-After` + 退避封顶抖动 + 重试留痕；
  - `DS-A5` 错误码中文分类、401 防误删失效处理与认证方式显式选择；
  - 顺手修 `ARCH-9` 中的误导性代码注释。
- **第 2 批：公开 API 快赢（Chat Completions 直接可用）**
  - `DS-B1` `/models` 动态模型目录（依赖第 0 步的 `ResolvedModelProfile`）；
  - `DS-B2` `web_fetch` 工具与 `web_search` 摘要/参数修复；
  - `DS-B3` 免费原生 `title` 标题；
  - `DS-B4` 压缩摘要治理；
  - `DS-B5` `latest_reminder` 对齐（含实测确认）；
  - `DS-B6` 凭据 origin 守卫、`user_id` 与 `User-Agent`；
  - `DS-B7` 请求追踪 ID 与缓存命中率展示。
- **第 3 批：多模态与文档**
  - `DS-C1` 图片能力按模型自动开启 + 像素预算 + 工具图片 + offload；
  - `DS-C2` Files API `file_id` 缓存与配额管理；
  - `DS-C3` PDF/Office 文档解析问答；
  - `DS-C4` 按需评估（服务端联网模式独立开关）。
- **第 4 批：大结构重构与内核执行沙箱（宜在功能稳定窗口做）**
  - `ARCH-5` `ModelRunner` 拆分与 `run_turn_impl` 化简（其实在第 0/1 步顺手抽出
    最省力，工具并发部分放第 4 批）；
  - `ARCH-6` 历史持久化版本 CAS 与单一真源投影（消除双写覆盖）；
  - `ARCH-7` Landlock 执行沙箱替代字符串只读白名单安全边界；
  - `ARCH-1` + `ARCH-8` `main.cpp` 按职责拆分与共享 RPC 编解码（建议放在上述
    逻辑修改全部落定、测试齐全之后做纯结构性移动，避免边改逻辑边搬文件）；
  - `ARCH-9` 文档规范收敛与历史流水归档。

### 7.2 测试与验证纪律（增量测试 + LAP 优先，禁止默认全量）

> 本节按用户 **2026-12-31 明确指令**制定，并已同步写入仓库根目录 `AGENTS.md`
> 顶部“目标与硬约束”：**不要每次都跑全量测试，充分利用 LAP；纯文档/API 文档更新
> 直接更新即可，不跑全量测试；代码改了哪一部分，就用定点测试与 LAP 测哪一部分。**

1. **数据安全红线（最重要）**：
   - 景的 `SessionStore` 当前遇到 `PRAGMA user_version` 不匹配会**直接删除并重建
     数据库**（[`AGENTS.md`](../../AGENTS.md) 与 [`IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)
     均已声明此实验策略）；而本机正式状态目录 `~/.local/state/libliui/jing` 已有
     **93 MiB 主库（13,757+ 事件）与约 12 GB btrfs 快照**；
   - 因此：所有开发调试、假模型测试与真实 API 冒烟，**一律使用独立的临时
     `JING_STATE_DIR`**（例如 `mktemp -d`），严禁用正式默认状态目录跑测试；
   - 本批待办尽量**不修改 SQLite 表 schema**（多数能力用内存快照或现有 settings
     JSON 即可实现）。若确需加表/列，保持同版本内向后兼容的列探测补列，**不得
     随意提升 `user_version` 触发老用户主库被删**；若确实需要破坏性变更，先经
     用户明确确认并提供导出备份步骤。
2. **纯文档更新（本文后续的勾稽、状态更新、说明补充）**：
   - **直接更新文档即可，不跑构建、不跑任何测试套件**；最多顺手执行秒级的
     `python3 scripts/check_docs_links.py` 与 `git diff --check` 防坏链；
   - 若更新了公开头文件中的接口说明文档或 ABI 契约文本，仍按仓库规范同步生成
     对应文档索引（如需要），但不因此触发全量 CTest。
3. **代码改动只验证改动点**（禁止默认跑全量 CTest / 全预设 CI）：
   - 新增测试仍然集中在正确的位置：C++ 单元断言加在
     [`agent_test.cpp`](https://github.com/wrz1911/jing/blob/main/tests/jing/agent_test.cpp)（复用 fake model 捕获请求
     JSON）或对应新组件的测试文件；端到端场景加在
     [`tests/jing`](../../tests/jing) 下对应的 `test_jing_<场景>.py`（复用本地假
     OpenAI 流式服务）；
   - **增量构建**只编受影响 target，例如：
     `cmake --build --preset jing-release --target libliui_jing -j "$(nproc)"`；
   - **定点测试**只跑受影响项（在仓库根目录执行）：
     ```sh
     # 方式一：精确点名受影响的 CTest 测试（不要不带 -R 全量跑）
     ctest --preset jing-release -R '^(jing\.agent|jing\.sessions)$' --output-on-failure

     # 方式二：景的 Python 测试脚本支持直接单跑（参数为二进制路径）
     python3 tests/jing/test_jing_smoke.py ./build-jing-release/libliui_jing
     ```
   - 无 Wayland 会话导致相关 GUI 项输出 `SKIP:` 时如实记为 Skipped，不冒充通过；
     涉及多个共享 socket/状态锁的测试时用串行（`ctest` 不带 `-j` 或 `-j 1`）；
   - 只有改动涉及公共 C ABI（如 `ARCH-4` 改 `libliui_net`）时，按
     [`ABI-POLICY.md`](../ABI-POLICY.md) 同步 ABI 快照与索引并跑对应 ABI 检查。
4. **充分利用 LAP 做局部增量验证（UI / 节点 / 面板 / 事件流改动首选）**：
   - `scripts/lap` 是本地 LAP 客户端（支持 `run` / `call` / `session` / `capture` /
     `stop`），可以直接启动景窗口或连接已有 socket，只观察和操作本次改动的部分；
   - 标准增量冒烟模板（在仓库根目录执行）：
     ```sh
     TMP=$(mktemp -d)
     SOCK="$TMP/lap.sock" PIDF="$TMP/app.pid" LOG="$TMP/app.log"

     # 独立临时 JING_STATE_DIR，绝不触碰正式 ~/.local/state/libliui/jing！
     XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/1000}" \
     WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-1}" \
     JING_STATE_DIR="$TMP/state" \
       python3 scripts/lap run --app ./build-jing-release/libliui_jing \
         --socket "$SOCK" --pid-file "$PIDF" --log "$LOG"

     # 先取自描述与快照：节点含 action_details，按它给的参数格式调用动作
     python3 scripts/lap call describe --socket "$SOCK"
     python3 scripts/lap call observe.snapshot --socket "$SOCK"

     # 多步增量检查可在同一 Session 里用 JSONL 连续执行（可含 capture 截图）
     printf '%s\n' '{"method":"observe.snapshot","params":{}}' | \
       python3 scripts/lap session --socket "$SOCK"

     # 收尾：停测试实例、清理临时目录，确认无残留测试进程
     python3 scripts/lap stop --pid-file "$PIDF"
     rm -rf "$TMP"
     ```
   - 用 LAP 只验证当前改动相关的东西，例如：
     - 模型菜单/`DS-B1` 改动 → `observe.snapshot` 查看 `jing.model` 按钮 value、
       打开 `jing.model_menu` 后的 `jing.model_option.<model>` 子节点；
     - 权限按钮或审批改动 → 检查 `jing.permission` 与审批面板节点、
       `approval.allow`/`approval.deny` 后的状态流；
     - 作业面板 / 记忆待办 / 操作账本改动 → 只检查 `jing.jobs.panel`、
       `jing.memory.panel`、`jing.operations.panel` 对应节点；
     - 回合流式/工具过程改动 → 配合本地假 HTTP 模型服务（或用
       `JING_ENDPOINT` 指到假服务后用 `--wish` 或 `wish.submit` 提交一次测试愿望），
       用 `observe.snapshot` 观察 `jing.chat` / `jing.log` 节点内容与条目数，
       并用 `capture` 截图核对局部渲染。
5. **真机 DeepSeek 增量冒烟（仅测本批改动场景，临时 `JING_STATE_DIR`）**：
   - 改了哪项就测哪一项真机闭环，不要求每批把所有场景重跑一遍：例如改 `title`
     只跑首轮标题生成；改 Search/`web_fetch` 只跑 1 次搜索 + 1 次抓取；改
     `reasoning_content` 回传只跑多步工具调用验证无 400；改图片/PDF 只跑对应
     视觉/文档问答一次。结果与关键用量记录回本文对应条目。

---

## 8. 待实测确认清单（调研中无法纯靠静态代码定论的事项）

以下事项在实施对应条目时必须用真实环境验证后，再把结论写回本文：

1. **存量无 `reasoning_content` 历史回传行为**（`DS-A1`）：官方 API 对带 `tools`
   但部分旧 assistant 消息缺 `reasoning_content`（或补 `""`）的接受边界——哪些
   情况服务端自动恢复、哪些情况 400。
2. ~~Chat Completions 中 `tool` 消息内嵌图片的准确 JSON 格式~~（**已实测，2027-01-01**）：
   `tool` 消息 `content` 数组直接放 `[{"type":"text","text":...},{"type":"image_url","image_url":{...}}]`
   在 `deepseek-flash` 返回 200（前提：前面的 assistant tool_calls 历史带 `reasoning_content`）；
   图片 `file_id` 引用在 Chat Completions 下确认为 `{"type":"file","file_id":"file-api-..."}`（顶层 `file_id`）。
3. ~~Chat Completions 末尾非首条 `role: system` 是否被接受~~（**接口接受已实测 200，2027-01-01**）：
   `deepseek-flash` 与 `deepseek-v4-pro` 在 Chat Completions 下带末尾 `role: system` 均返回 **200** 不报错
   （`latest_reminder` 则仅 `deepseek-flash` 支持，`v4-pro` 会 400；`v4-pro` 不支持 `title.enabled` 也已实测确认）。
4. **本地匿名 `user_id` 对跨会话公共前缀缓存命中率的影响**（`DS-B6`）：确认固定
   一个安装级 `user_id` 时公共 system+tools 前缀缓存正常共享（若官方按 `user_id`
   完全隔离 KVCache，观察命中率是否较不传 `user_id` 下降）。
5. ~~Files API 文档解析超时后按文件名/时间查重的可靠性~~（**已实施并验证，2027-01-01**）：
   官方明确“客户端断开时服务端仍继续解析且保存计费，上传失败不保存”。实现采用 `GET /files` 拉取列表后按
   **上传文件名（`jing-<hash>`）+ 字节数 `bytes` 精确相等 + `created_at` 在发起时间窗内** 三重条件认领已落盘
   `file_id`，模糊失败绝不重传；本地断连模拟测试验证总上传次数 == 1 成功认领。
6. **流式中途失败后重试时景 UI 的当前表现**（`DS-A4`）：确认已流出的半截文本是
   保留在条目里还是随新流重排，决定撤回事件的实现方式。
7. **官方 Fetch API 具体计费规则与单页返回长度上限**（`DS-B2`）：接入 `web_fetch`
   前再核对一次官方 Fetch 文档末尾的计费与大小限制小节，避免高估/低估成本。

---

## 9. 参考链接汇总（一手来源）

DeepSeek 官方文档：

- [思考模式](https://api-docs.deepseek.com/zh-cn/guides/thinking_mode)
- [使用 Anthropic API](https://api-docs.deepseek.com/zh-cn/guides/anthropic_api)
- [Chat Completions API](https://api-docs.deepseek.com/zh-cn/api/create-chat-completion)
- [获取模型列表 API](https://api-docs.deepseek.com/zh-cn/api/list-models)
- [Tool Calls（含延迟加载工具与 strict 模式）](https://api-docs.deepseek.com/zh-cn/guides/tool_calls)
- [联网工具（服务端搜索/阅读链接）](https://api-docs.deepseek.com/zh-cn/guides/web_tools)
- [网页搜索 Search API](https://api-docs.deepseek.com/zh-cn/guides/search) 与
  [Search API 参考](https://api-docs.deepseek.com/zh-cn/api/search)
- [网页抓取 Fetch API](https://api-docs.deepseek.com/zh-cn/guides/fetch)
- [上下文硬盘缓存](https://api-docs.deepseek.com/zh-cn/guides/kv_cache)
- [图像理解](https://api-docs.deepseek.com/zh-cn/guides/vision)
- [Files API](https://api-docs.deepseek.com/zh-cn/guides/files_api)
- [文件解析（文档问答）](https://api-docs.deepseek.com/zh-cn/guides/document_parsing)
- [会话标题](https://api-docs.deepseek.com/zh-cn/guides/conversation_title)
- [用户元信息标记 latest_reminder](https://api-docs.deepseek.com/zh-cn/guides/latest_reminder)
- [模型内容安全](https://api-docs.deepseek.com/zh-cn/guides/safety)
- [限速与隔离](https://api-docs.deepseek.com/zh-cn/quick_start/rate_limit)
- [错误码](https://api-docs.deepseek.com/zh-cn/quick_start/error_codes)
- [OCR API](https://api-docs.deepseek.com/zh-cn/guides/ocr)

本仓库内参考文档：

- [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)：景当前定位、模块与运行说明（待同步修正 §7 边界表述）
- [`IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)：当前实现盘点与测试基线
- [`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)：现有图片输入闭环与未验证边界
- [`UNIXD.md`](../UNIXD.md)：`libliui-unixd` 服务边界
- [`history/JING-SECURITY-RESEARCH-2026-12.md`](JING-SECURITY-RESEARCH-2026-12.md)：
  工具操作与 unix 子模块安全审计及修复状态
- [`history/JING-RESEARCH.md`](JING-RESEARCH.md)：记忆/备份/同类对照与
  上下文 token 管理调研历史

---

## 10. 前端升级改造：现状分析与末尾待办（用户授权，排在最后执行）

> **授权与时机（2026-12-31 用户指定）**：用户已明确授权修改景的前端界面层
> （“景当时出来的时候 libliui 还没有那么多前端能力，现在可以用了……现在太简陋了”），
> 但**这一整章排在文档所有 DeepSeek 适配、架构改进的最后做，不用着急**。本轮仅
> 完成分析与待办入库，不改任何前端代码。
>
> 阅读约定：本章同样遵守 §7.0（执行前用户先停掉另一模型线程）与 §7.2（增量构建 +
> 定点测试 + LAP 局部验证，不跑全量测试）的执行纪律。

### 10.1 前端非目标与设计底线

1. **坚持原生路线，不引外部 UI 框架**：继续使用 C++26 + Wayland + Vulkan + 自研
   `libliui_ui` / `xun` / `DocumentFlow`，**绝不引入 Qt、GTK、WebView、HTML/JS 或
   Electron**（这也正是景相比 Electron 客户端的核心竞争力）；
2. **不变成 Qt/GTK 式保留控件树，不违背 `xun` 定位**：遵循
   [`XUN-WEI-FENG-STYLE.md`](../XUN-WEI-FENG-STYLE.md) 与
   [`PUBLIC-UI-CONTRACT.md`](../PUBLIC-UI-CONTRACT.md)，业务与 UI 状态真源仍由景宿主
   持有，绘制/布局求解器只产 Plan 与几何，不把业务状态塞进 widget 树或框架；
3. **保留已经做好的富文本资产**：景的对话正文已经使用
   [`markdown.hpp`](../../include/libliui/ui/markdown.hpp)（md4c 0.6，CommonMark 0.31.2
   + GFM，表格、代码块底色/圆角、`code_copy_link` 复制链接已接好）和
   `DocumentFlow` + `EntryViewCache`（条目布局缓存、增量测量、文本选区与复制、图片
   缩略图、代码块复制）以及 `markdown_edit`（Ctrl+B/I 加粗/斜体）。**前端升级不重写
   Markdown 解析和文档排版内核**，只升级它们的容器外观、卡片外壳与外围交互；
4. **遵循应用分层规范**：参照 2026-12-25 已确认的
   [`APP-LAYERING.md`](../ARCHITECTURE.md)（其中点名的参考实现是同机 `~/jing/yinpanqimen`
   应用，其前端即基于 `xun.hpp`）——让 `ViewState` 显式输入、`build_scene` 尽量成为
   只产视图值的纯函数、输入只产生意图，节点 id ↔ 意图映射只在一处定义，鼠标键盘、
   AT-SPI 与 LAP/World 走同一条意图路径。

### 10.2 为什么景的前端“简陋”：时间线与代码证据（已核实）

#### A. 时间线错位：景定型在前，libliui 前端能力爆发在后（用户判断完全准确）

从 git 提交时间与源码统计交叉核对：

| 时间点 | 事件 |
|---|---|
| **2026-12-17 23:55** | 景三栏界面定型（commit `d6fca9e` `景切换 Light 三栏界面与会话流`） |
| 2026-12-18 01:52 | 仓库内三栏截图 `docs/images/jing-ui-three-pane.png`（浅色、红灰渐变新对话按钮、红圆“新”字会话卡、纯文字胶囊菜单） |
| 2026-12-21 | 加入 `ThemeSet` 多套命名主题、`xun` 的 `Kind::ui` 控件节点（`f30309d`、`8773f99`） |
| 2026-12-22 | 加入公共 Markdown 组件（12-21）后接入 **md4c CommonMark/GFM**（`653662a`）；加入 **`InteractionContext` 交互法层**（`de704be`） |
| 2026-12-24 | 密集加入：行为归约 `behavior_reduce`（`d1ade69`）、`xun` 可见项虚拟化（`f268c1e`）、`xun` 原生交互绑定（`b612056`）、`xun` 无障碍与 World 投影（`21f76cd`）、`xdg-popup` 控制与 KWin 验收（`1750bc4`）、`flow_measured` 测量布局（B-792） |
| 2026-12-27～12-28 | 背景模糊 `set_background_blur` 与圆角模糊半径、系统 `color-scheme` 监听、节点 `action_details` 动作参数自描述等 |

也就是说：**景的三栏骨架是在这些新前端能力出现之前一周左右搭出来的**，之后功能
与数据一直在往里加（71 个工具、备份恢复、远程会话、定时器、Kimi 等），但界面壳层
一直没有换代升级。

#### B. 布局靠手写像素矩形，没有用上布局引擎

- `main.cpp` 中 **`xun::` 出现 0 次**，`popup` 0 次，`interaction`（`InteractionContext`）0 次；
- 大量矩形由手算函数返回，如 `composer_toolbar_rects()`、`model_menu_model_row_rect()`、
  `send_button_rect()` 等，文字位置写死偏移（例如模型菜单里写死 `menu.y + 143.0f`
  绘制思考强度标签，`main.cpp` 11933 行附近）；
- 三栏之间**没有可拖分隔条**（未 include `splitter.hpp`），栏宽固定；右栏固定占一块，
  不能独立收起，窄窗口下对话区与设置面板容易拥挤或大片空白（截图中对话区大面积空白、
  底部控件挤在底部一条窄带内）；
- 面板内的列表是“最多显示固定几条”的简易平铺文本行（如作业面板最多显示 6 行、操作账本
  最近 6 条、记忆笔记最近 5 条），不是带选中态、虚拟化与信息层级的现代列表。

#### C. 控件交互状态残缺：按钮没有 hover/pressed，鼠标点击靠手写矩形 if 链

- 景用了早期无状态绘制描述符 `ui::ButtonDesc` + `draw_button`（49 处），但全篇
  `ButtonState` **只出现 `disabled`（18 次）和 `none`（9 次）**（另有输入框用 `focused`），
  **`ButtonState::hovered` 和 `ButtonState::pressed` 一次都没出现**！
- 指针处理靠窗口级回调里几十个 `if (event.type == PointerEventType::press)` +
  手写 `contains(rect, x, y)` 顺序分支（`main.cpp` 13700–14600 行区域），没有走
  `behavior_reduce` 或 `InteractionContext`；
- 直接后果：
  - 鼠标悬停无高亮、按下无反馈、键盘 Tab 焦点环缺失，控件像“贴图标签”而不是活的控件；
  - **`busy_` 时一刀切禁用按钮**（已验证：`model_button.state = busy_ ? disabled : none`，
    `main.cpp` 16097–16098 行；权限等按钮同样处理）——Agent 正在思考/执行时，用户连
    **模型菜单都打不开**，不能预先切换模型或为下一步调整配置，体感僵硬；
  - 按钮的绘制 `Rect`、鼠标命中的 `contains` 判断和 World/LAP 中 `jing.*` 节点的坐标是
    **分别手写的多处代码**，一旦改样式忘了同步其中一处，就会出现“看到的点不到”或
    “外部 Agent / AT-SPI 读到的坐标跟屏幕不一致”。

#### D. 主题写死 Light、无图标、字体层级单一

- 主题在启动时写死 `Theme::create(ThemeKind::light)`（`main.cpp` 27593 行），没有
  暗色主题、没有主题选择、没有读取/监听桌面系统的亮暗偏好；
- 虽然 `ButtonDesc`、`MenuItem` 都有 `icon` 字段且库里有 `icon_button.hpp` / `icon.hpp` /
  `icons/svg.hpp`，但景的按钮**一个图标都没传**：所以首屏全是纯文字胶囊按钮和红圆
  “新”字头像；
- 正文、工具输出、错误信息主要靠 `ThemeColor::text` / `text_dim` 灰字和
  `LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE` 竖条区分，缺少卡片底色、圆角边框、状态徽标、等宽
  代码与正文的视觉分离（截图里底部边框是醒目的双层红框胶囊、顶栏“实时”用红字）。

#### E. 对话流与工具过程：有 Markdown 底子，但缺少卡片化与结构化层级

- **保留的好底子**：assistant 文本已走 `markdown::render`，支持标题、列表、代码块、
  引用、分割线、表格和行内格式（`main.cpp` 4614–4624 行），且有长输出折叠/展开与
  artifact 预览缓存；
- **简陋之处**：
  - 用户消息、助手回答、工具调用、shell 输出、系统消息都排在同一条 `DocumentFlow`
    连续流里，没有清晰的“用户气泡/卡片 vs 助手回答 vs 工具执行卡片”角色视觉分区；
  - **思考过程（reasoning）**没有独立的可折叠视觉块（流式思考与正文/工具输出在条目流里
    平铺，长思考读完很吵）；
  - 工具/shell 条目主要是“标题文本 + JSON/纯文本块 + 底部文字链接（展开/复制/artifact）”，
    没有一眼能看懂的状态徽标（运行中/成功/失败/退出码/耗时）与卡片头部折叠交互；
  - 审批请求只是会话流里的一段待确认文本/按钮，长回合滚动后容易被顶上去找不到。

#### F. 菜单、弹窗与提示全靠窗口内自绘覆盖层

- 模型菜单、权限菜单都是在主窗口 Canvas 上画的覆盖矩形列表（窗口边缘处可能被裁切或
  覆盖输入区，位置偏移手写）；
- 删除会话/删除主机/恢复确认采用“行内按钮变成二次确认”的方式，分散在各列表项里，没有
  统一的模态对话框与焦点锁定；
- 所有状态反馈（复制成功、已在运行、连接断开、备份状态）都挤进底部同一行状态文本，
  没有轻提示 `toast`、没有错误横幅 `banner`、图标按钮也没有悬停 `tooltip`。

#### G. 绘制函数里做业务刷新副作用

`draw(Canvas&, const Theme&)`（`main.cpp` 15595 行起）一进来就调用 `refresh_goal()`、
`refresh_jobs_snapshot()`，面板打开时还会调 `refresh_memory_snapshot()`、
`refresh_operations_snapshot()`（15613–15619 行）。这违反了
[`APP-LAYERING.md`](../ARCHITECTURE.md)“绘制不读写业务真源、状态由事件/tick 边界推进”的
分层原则，使 UI 状态与渲染耦合、重绘不可纯函数化，也拖慢首帧与滚动帧。

---

### 10.3 libliui 现有前端能力清单与“接口形态真相表”

**重要提醒（防实施踩坑）**：当前 `libliui_ui` 的前端组件大多是**无状态绘制/测量
描述符**（`draw_xxx` / `measure_xxx` / 几何结构体），**状态由宿主 ViewState 持有**；
它不像 Qt 那样 `new` 一个 `QDialog` 就自己弹窗跑事件循环。下面已逐个头文件核对过接口：

| 能力类别 | 头文件（均在 `include/libliui/` 下） | 提供什么（已核实） | 使用方式与限制 |
|---|---|---|---|
| 按钮族 | `ui/button.hpp`、`ui/icon_button.hpp` | `ButtonKind` 有 **5 种**：`primary` / `secondary` / `ghost` / `tonal` / `danger`；`ButtonState` 支持位或组合：`none/hovered/pressed/focused/disabled`；`ButtonDesc` 有 `icon` 字段 | 纯绘制+测量；状态需传 `ButtonState` 进去（景现在只传了 `none/disabled`，升级后通过交互桥自动算出全部状态） |
| 表单与选择 | `ui/toggle.hpp`、`ui/checkbox.hpp`、`ui/select.hpp`、`ui/slider.hpp`、`ui/segmented.hpp`、`ui/search_field.hpp`、`ui/tabs.hpp` | 对应的 `*Desc`（如 `SearchFieldDesc`、`SelectDesc`、`TabsDesc` 带 `selected/hovered`）+ `draw_*` / `measure_*` | **官方行为归约器 `behavior_reduce` 只覆盖 6 类**：`button/toggle/slider/select/tabs/segmented`（见 `ui/behavior.hpp`）。菜单展开逻辑、搜索框输入文本由宿主维护 |
| 列表与树 | `ui/list.hpp`、`ui/tree_view.hpp` | `ListDesc`（label/detail/icon + selected/disabled flags，输出 `ListHit` 命中索引）；`TreeView` 几何/绘制零件 | 适合左栏会话列表、文件列表；超大量条目可结合 `xun` 的可见项虚拟化或只传可见切片 |
| 菜单与选择弹层 | `ui/menu.hpp`、`ui/menu_button.hpp` | `MenuItem`（label/**icon** + flags：`checked/disabled/danger/separator`）、`MenuDesc`（`hovered/focused` 索引）、`MenuHit` 命中结构、`measure_menu` / `draw_menu` | 绘制与命中已现成；位置、关闭、键盘上下移动配合 `InteractionContext` + 弹层容器实现 |
| 弹窗/卡片/条带 | `ui/card.hpp`、`ui/dialog.hpp`、`ui/banner.hpp`、`ui/popover.hpp`、`ui/chip.hpp`、`ui/badge.hpp` | `CardDesc`（title/message/footer/icon）、`DialogDesc`（title/detail/action/cancel，简洁标题+正文+主/次按钮）、`Banner`、`Chip`、`Badge`（含 `BadgeTone` 色调）等 `draw_*`/`measure_*` | **都是绘制零件**：对话框开合、遮罩、确认回调由宿主 `ViewState` 管；配合 `InteractionContext` 焦点陷阱（focus trap）即可做标准模态框 |
| 反馈与加载 | `ui/toast.hpp`、`ui/tooltip.hpp`、`ui/spinner.hpp`、`ui/skeleton.hpp`、`ui/progress.hpp`、`ui/progress_ring.hpp`、`ui/status_bar.hpp` | `ToastDesc`（text/icon/**error 布尔**）、`TooltipDesc`、`SpinnerDesc`、`SkeletonDesc`、`ProgressRing` 等绘制接口 | 定时消失队列、悬停延时、动画帧推进由宿主维护；`xun` Scene 也有 `AnimatedValue` 动画通道可用 |
| 折叠容器 | `ui/accordion.hpp` | `AccordionSection`（label/body + `expanded/disabled` flags）、`AccordionDesc.hovered/focused` | 适合简单文本折叠段；复杂富文本（工具卡片内嵌代码块/图片）建议在 `xun`/`flow_measured` 里做自定义卡片头 + 条件挂载子内容（只挂载展开项） |
| 分栏与滚动 | `ui/splitter.hpp`、`ui/scroll_behavior.hpp`、`ui/scrollbar.hpp`、`ui/scroll_area.hpp` | `Splitter` 提供 `ratio`/`dragging` 与几何 `first/second/handle`；`scroll_behavior.hpp` 是公开单轴滚动状态机（wheel/翻页/拖动/touch 拖动与 **fling 惯性滚动**） | 替换景手写的固定栏宽和手写滚动偏移逻辑 |
| 交互与键盘 | `ui/interaction.hpp`、`ui/behavior.hpp`、`ui/event.hpp` | `InteractionContext`（指针捕获、hover/press/drag、Tab/Shift+Tab 焦点、focus trap 焦点陷阱、Escape/Enter 语义）；`behavior_reduce`（输出 clicked/值变更，内部管 `BehaviorState`） | 纯 C++ 零件，无隐式全局状态；鼠标键盘事件转成 `libliui_ui_event` 送入即可统一鼠标与键盘行为 |
| 测量布局与 `xun` | `ui/layout.hpp`（`flow_measured/grid_measured`）、`xun.hpp`、`xun_interaction.hpp`、`xun_accessibility.hpp`、`ui_agency/xun_projection.hpp` | 见下方 10.4 专门路线分析 | 注意“宽度决定文本高度”的两遍测量约束（下面细讲） |
| 原生弹窗 `xdg-popup` | `core/window.hpp`（`Window::create_popup`）+ `popup.hpp`（`ui::PopupController`） | 真实 Wayland `xdg-popup`（compositor 自动做屏幕边缘翻转/约束），父子生命周期自动管理；`PopupController` 处理 anchor 外点击关闭、Escape、`popup_done` 幂等与 `on_close`/`on_restore_focus` | **必须在 application event-loop 线程创建/销毁**；KWin 下焦点恢复要在 `on_restore_focus` 里调用恢复焦点；实测约束翻转见 [`POPUP.md`](../POPUP.md) |
| 主题与材质 | `ui/theme.hpp`、`ui/theme_file.hpp`、[`THEME-FILE.md`](../THEMING.md)、`core/application.hpp`、`core/window.hpp` | `ThemeSet`（命名主题集，可建 dark/light/custom 多套）、`Theme` 自定义色 `with_custom_color("brand", ...)` 与度量 token、`load_theme_file`（纯文本 `.ini` 覆盖色/圆角 token）；`Application::read_color_scheme()` / `watch_color_scheme(...)` 监听系统亮暗；`Window::set_background_blur(bool)` / `set_background_blur_radius(...)` | 主题对象不可变（切换返回新句柄，`cache_theme_ != &theme` 时已会触发景重置样式缓存）；背景模糊依赖合成器（KWin）支持，需提供开关 |
| 图标 | `ui/icon.hpp`、`ui/icon_button.hpp`、[`svg.hpp`](../../include/libliui/icons/svg.hpp)、Canvas `Path` | `IconDesc{name, color, size}` 使用**内置图标名**；`ButtonDesc.icon` / `IconButtonDesc.icon` 直接吃内置名 | 源码中已实际使用的内置名如 `"search"`、`"folder"`、`"file-text"`、`"check"`、`"chevron-down"`、`"chevron-right"`；**其余图标名实施时先核对内置名称表**（不要盲目猜名），内置没有的图标（如发送、模型、盾牌权限）可用 SVG/`Canvas::Path` 自定义或自定义 `draw_plan` leaf 画小矢量图标 |

---

### 10.4 推荐技术路线：`xun` 外壳框架 + `flow_measured`/`DocumentFlow` 富文本正文混排

调研后**不建议**把对话流里每个可变高度的 Markdown 块硬塞成 `xun` 的一个固定高度
custom leaf，原因是：

- `xun` 的 `Node`（见 [`xun.hpp`](../../include/libliui/xun.hpp)）对 `text`/`spans` 有内建
  按宽度测量，但对 `Kind::custom`（自定义 leaf）主要通过外部给尺寸与 `leaf_draw`
  回调绘制；而 `DocumentFlow` 富文本是**先知道排版宽度 `width` 才能算出总高度 `height`**
  的两遍排版。硬塞进单阶段固定尺寸 leaf 容易引出“宽度变了高度没刷新”或无限重排；
- 仓库已经有专门解决“宽度决定高度”布局的公开 API：**[`flow_measured` /
  `grid_measured`](../../include/libliui/ui/layout.hpp)**（B-792，纯测量回调二遍测量，
  支持 min/max、grow/shrink、wrap）！每个对话条目卡片的测量回调里直接调用对应
  `EntryViewCache` 的 `DocumentFlow` 排版结果拿高度即可，与景已有的增量测量缓存无缝
  衔接。

因此推荐**按区域选择最合适的现有工具，不强求一个引擎包打天下**：

1. **窗口外框、三栏容器、顶栏、侧栏骨架、底部输入工具栏、菜单/弹窗容器、工具卡片外壳**
   → 用 **`xun`（`Scene` → `solve` → `draw_plan`）** 或 `flow_measured/grid_measured`
   承载：
   - `xun` 节点 `style` 自带 `fill` / `border` / `border_width` / `radius` / `padding` /
     `gap` / `text_shadow` / `custom_fill` / `ColorMix`，卡片圆角、描边、留白不用手算矩形；
   - `draw_plan` 负责绘制这些通用样式，复杂富文本部分通过局部回调或条件挂载现有绘制函数；
   - 交互接 [`xun_interaction.hpp`](../../include/libliui/xun_interaction.hpp)
     （`reduce_interaction`）：把 `xun` 节点几何直接桥到 `behavior_reduce` /
     `InteractionContext`，自动得出正确的 hover/pressed/focused/item 索引，不再手写
     `contains` if 链；
2. **对话正文流、Markdown、代码块、表格、图片缩略图** → 继续用现有
   **`DocumentFlow` + `EntryViewCache`**，外层每张条目的卡片容器交给 **`flow_measured`**
   （测量回调按条目宽度计算卡片 `DocumentFlow` 高度 + 头部工具条高度，返回总高度）；
   这样既保留了已有的选区/复制/长文本缓存，又让卡片间距、底色、圆角、头部栏受统一布局控制。
3. **World / AT-SPI / LAP 自动同源（前端重构最大的架构红利）**：
   - 优先利用 [`xun_accessibility.hpp`](../../include/libliui/xun_accessibility.hpp) 与
     [`xun_projection.hpp`](../../include/libliui/ui_agency/xun_projection.hpp)
     （`sync_xun_world`）把布局节点同步为 a11y/World 节点，使**屏幕绘制矩形、鼠标命中
     矩形和外部 Agent 看到的节点矩形来自同一份布局结果**，消灭三处坐标手算漂移；
   - **稳定 ID 兼容是硬约束**：景现有的 Python 测试（`test_jing_agency.py` 等）和外部
     Agent 已经依赖一批 `jing.*` 节点 ID（如 `jing.send`、`jing.stop`、`jing.model`、
     `jing.permission`、`jing.new_chat`、`jing.session.<id>`、`jing.settings`、
     `jing.jobs` 等）。`xun` 节点的 `id` 直接沿用这些现有 ID，或者在投影桥里做一次
     ID 映射——**宁可保留旧 ID 命名，也不为换引擎而改坏外部控制契约**；
   - 对话正文条目内部的可访问节点继续沿用现有 `DocumentFlow`/`ui_agency` 已支持的
     投影方式（混合挂载），不强求一次性全部换成 `sync_xun_world`。

---

### 10.5 目标视觉与交互提案（执行前可与用户快速确认细节，再按 `FE-xx` 小步落地）

整体气质建议：**现代、克制、安静的原生 Linux Agent 工作台**，把“离为火、坎为水”
作为点缀色与品牌意象（暖琥珀/朱橙作 accent、青黛/水色作信息或链接色），去掉现在的
红灰渐变胶囊、红圆字头像、双层粗红框和满屏灰胶囊。

1. **配色与窗口质感**
   - 默认跟随桌面系统亮暗（`color-scheme`），设置里可手动固定浅色/深色/自定义主题；
   - 卡片与面板靠**1px 低对比描边 + 柔和圆角（主题 `radius` token）+ 层级底色差**
     （背景 / 面板表面 / 悬浮表面三级）拉出层次，而不是靠粗边框和大色块；
   - 可选开启 KWin 背景模糊（`set_background_blur`）配合半透明侧栏，默认保守（先确保
     合成器不支持模糊时纯底色也好看、可读）。
2. **三栏布局与可折叠性**
   - 左栏（默认宽约 260–280px，可拖）/ 中栏对话流（弹性 Fill，最小宽度保护）/
     右栏系统 I/O（默认宽约 300–340px，可拖、可整体折叠收起成一个窄图标条）；
   - 栏间放可拖拽 `Splitter`，悬停/拖拽时高亮把手；窗口宽度低于阈值（如 1080px）时
     自动把右栏收起为抽屉式面板（点击顶部按钮临时展开覆盖层），窄屏优先保住对话流。
3. **左栏**
   - 顶部：应用小图标（用现有景图标资源）+ “景”小字标题 + 右侧“新对话”主按钮
     （带加号图标，简洁主题 accent 色）；
   - 搜索：`SearchField` 替换手写文本框（自带搜索图标）；
   - 会话列表：双行信息卡列表（上行标题、下行模型/消息数/相对时间的 caption 小字与色调
     徽标），当前选中项左侧 accent 细竖条 + 浅色底，悬停时右侧浮现“分叉/导出/更多”
     小图标按钮（替代大红圆“新”字）；
   - 底部导航：整齐图标+文字的 ghost 按钮列表（作业、记忆与待办、操作账本、备份/恢复、
     设置），打开对应面板时以右侧主区视图切换或独立模态面板展示，不再挤小弹块。
4. **对话流与工具卡片**
   - **用户消息**：带淡底色圆角卡片（或收窄最大宽度的卡片块）与助手回复区分；
   - **助手回复**：全宽干净 Markdown（表格带细描边、代码块顶部一条简洁工具栏显示
     语言/序号 + 复制按钮），底部放轻量操作行（复制全文、导出、重放/分叉，icon + 小字）；
   - **思考过程（reasoning）**：独立折叠卡片，默认标题为“思考过程 · 用时 X.X 秒”（流式
     生成时显示转圈 `Spinner` 并实时展开，回合完成后按用户偏好自动收起或保持展开）；
   - **工具调用 / Shell 卡片**：
     - 头部：工具类型小图标 + 工具名（等宽粗体）+ 状态 `Badge`（运行中带 spinner 的
       中性色、成功绿/青色系、失败 `danger` 红色调）+ 耗时 + 退出码（shell 有则显示）
       + 右侧折叠箭头（`chevron-down` / `chevron-right`）；
     - 体部：默认折叠为一行参数摘要（命令前 ~80 字或关键参数），展开后显示等宽格式化的
       JSON 参数与 stdout/stderr（stderr 用警示色区分，长输出保留折叠阈值与 artifact
       全文链接、图片缩略图）；
   - **审批请求**：作为吸底/置顶的醒目内嵌卡片（`banner` 色调 + 等宽命令预览 +
     主按钮“允许执行” + 次按钮“拒绝”），无论滚到对话哪里都能一键处理当前挂起审批；
     挂载中的审批同时在顶栏/输入区给一个醒目的提示胶囊。
5. **底部输入区（Composer）**
   - 去掉双层粗红框，改为一张圆角输入卡片：内部上方是多行自适应高度输入区（1–8 行
     自动增长，超过后内部滚动，保留 IME 与 Ctrl+B/I），下方一条集成工具行：
     左侧 `[图片/附件 icon_button]` `[权限 chip/menu_button：图标+短文字]`、
     右侧 `[模型 menu_button：如 deepseek-flash · high]` `[发送/停止主按钮]`；
   - **去掉 `busy_` 对模型按钮和新对话按钮的一刀切禁用**：生成中允许打开模型菜单
     （标明“下一回合/下一步生效”）、允许新建对话；运行中主发送按钮变为“停止”按钮
     （方形停止图标），随时可中断。
6. **右栏系统 I/O**
   - 顶部带“按作业分组 / 实时流”`segmented` 切换（或默认按作业分组）；
   - 按作业分组的每条命令是一张终端卡片：命令等宽标题行 + 状态 badge + 运行时长，
     展开区为等宽输出流，交互式 PTY 底部附一行输入框（直接调 `shell_input`）和停止按钮，
     比右栏纯文本瀑布清晰得多。
7. **菜单、对话框、轻提示**
   - 模型/权限/更多菜单优先用真实 Wayland `xdg-popup`（`Window::create_popup` +
     `ui::Menu` + `ui::PopupController`），支持方向键上下选择、Enter 确认、Escape 关闭、
     点击外部关闭、菜单项图标与勾选 `checked` 状态、分隔线；
   - 若嵌套弹层在 KWin 下出现焦点/定位不稳定，**回退到统一的“主窗口 overlay 栈”管理器**
     （集中管理 `ViewState` 里的弹层栈：统一外点关闭、Escape 逐层关闭、靠屏幕边缘自动
     翻转向上弹出、按 `measure_menu` 计算尺寸而非写死坐标）——两种路径都比现状强，
     实施时先用 `xdg-popup` 在真实 KWin 验证一版再定默认值；
   - 删除/恢复确认统一走模态 `Dialog` + 半透明遮罩 + 焦点陷阱；复制/备份/导出等轻反馈
     用右下角 `Toast` 队列（3–4 秒自动淡出，错误 toast 带 `error=true` 红色调）。

---

### 10.6 前端增量待办清单（编号 `FE-xx`，严格排在所有前序任务之后执行）

> 执行顺序：按 `FE-00` → `FE-12` 小步推进，**每一步都是独立可交付、可单独截图验收的
> 小改动**，不要一次性大爆炸重写整个 `main.cpp`。每完成一步都可以停下来给用户看 LAP
> 截图，确认满意后再走下一步。若某一步用户想调整风格，只改该步涉及的小模块。

#### FE-00 前端基线快照与稳定 World ID 契约清单（已完成，2027-01-01，不改视觉）

- **内容**：不改 UI 逻辑。用 `scripts/lap` 在独立临时 `JING_STATE_DIR` + 本地假模型服务
  下启动景，抓取现状关键画面与节点快照存档到临时目录（或 `docs/images/` 下归档对照图，
  若需入库再单独确认），包括：空会话三栏、含用户/助手/工具/shell 的对话流、展开工具
  卡片、模型菜单、权限菜单、设置面板 5 个页签、作业/记忆/账本/归档面板。
- **稳定 ID 契约清单**：从当前 `main.cpp` 与 `test_jing_agency.py` 中整理出对外暴露的
  `jing.*` World 节点 ID、role、action、command 名称清单（写进本节末尾或附录表），
  后续 `FE-11` 收口与混合过渡期间必须保持这些 ID/命令可用。
- **验证**：纯测量与快照，跑 `python3 scripts/check_docs_links.py`；不跑任何 CTest。

> **完成记录（2027-01-01，纯测量与文档提交，未改任何 UI 逻辑、未跑 CTest）**：
>
> **1. 基线快照存档位置与场景**：
> 按纪律使用独立临时 `JING_STATE_DIR` 与本地假模型 HTTP 服务（非真实 API 计费）在 LAP 下启动现状窗口，
> 截图与对应的 `observe.snapshot` JSON 快照统一存档于仓库外持久目录
> **`/home/wrz/jing/fe-baseline/`**（每张图同名 `.png` 在根目录、JSON 在 `snapshots/` 子目录，
> 索引文件为 `manifest.json`；不将大批临时基线 PNG 直接提交进 Git 仓库，后续 `FE-12` 按同机位对照）。
> 已采集的 15 张基线场景：
> - `01_empty_three_pane.png`：初始空会话三栏骨架；
> - `02_approval_pending.png`：工具调用挂起审批模态弹窗（含允许/本回合允许/记住/拒绝）；
> - `03_dialog_with_tool_and_markdown.png`：回合完成后的对话流（用户消息、思考过程折叠行、助手回复、右栏 shell stdout 与退出码）；
> - `04_conversation_tool_expanded.png`：对话过程/工具条目当前展开状态；
> - `05_model_menu.png`：模型选择菜单（含思考强度区）；
> - `06_permission_menu.png`：权限选择菜单；
> - `07_settings_tab_{account,workspace,hosts,backup,recovery}.png`：设置面板全部 5 个页签；
> - `08_panel_jobs.png`（任务中心/作业面板，含运行中 `sleep` 任务与停止按钮）、`08_panel_memory.png`（记忆与待办）、
>   `08_panel_operations.png`（操作账本）、`08_panel_archive.png`（冷归档面板）。
>
> 实测确认的现有业务约束（后续 FE 测试脚本必须遵守，避免误判为回归）：
> - `jing.jobs` 执行 `invoke` 时若 `jobs_row_count() == 0`（无运行中的 shell/备份 job）且面板未开，返回
>   `LIBLIUI_RESULT_INVALID_STATE`；需先存在活跃 job（如后台 `sleep` 任务）再 `invoke` 即可 `rc=0` 打开“任务中心”；
> - `jing.approval.allow` / `allow_turn` / `remember` / `deny` 仅当 `approval_command_` 非空（有挂起前台审批）时响应
>   `invoke`，否则返回 `INVALID_STATE`；且 Action 回调完成后需等待下一轮渲染与回合推进再取快照（旧基线曾因轮询条件误等提前截到审批未关的画面，现已按目标文本状态驱动重拍覆盖）；
> - `permission.set` 的参数名为 `{"mode": "full_access" | "workspace_write" | "read_only"}`；`model.set` 参数为
>   `{"model": "...", "effort": "..."}`；面板开合按钮调用 `action: "invoke"` 为开关切换（再点一次即关闭）。

> **2. 稳定 World ID、Action 与 Command 契约清单（`FE-11` 与全部过渡步骤的兼容底线）**：

> 现有自定义节点 Action（`App::world_action` 分发，`app_world_projection.cpp`）只有 4 种：
> **`invoke`**（按钮/列表项/菜单项点击；对开关类面板再次 `invoke` 即关闭）、**`close`**（关闭浮层/菜单/面板）、
> 以及窗口级的 **`hide_to_tray`** / **`restore_from_tray`**（仅作用于 `jing.window`）。
> 文本输入类节点（如 `jing.wish`、`jing.search`）继续通过 Agency 标准文本输入通道与 `wish.submit` 命令驱动，保持原通道不变。

> **固定单节点 ID（`invoke` 可作用的稳定 ID 及专属规则）**：

| World 节点 ID | 角色与含义 | 支持 Action / 备注 |
|---|---|---|
| `jing.window` | 主窗口根节点 | `hide_to_tray`、`restore_from_tray`、`invoke`（按原窗口动作） |
| `jing.new_chat` | 新对话按钮 | `invoke`（新建会话） |
| `jing.fork` / `jing.export` | 会话分支 / 导出按钮 | `invoke` |
| `jing.archive` | 打开冷归档面板 | `invoke`（toggle） |
| `jing.operations` | 打开操作账本面板 | `invoke`（toggle） |
| `jing.memory` | 打开记忆与待办面板 | `invoke`（toggle） |
| `jing.settings` | 打开设置面板 | `invoke` |
| `jing.settings_panel` | 设置面板容器 | 查询锚点；关闭经 `jing.settings.close` |
| `jing.permission` / `jing.model` | 权限按钮 / 模型按钮 | `invoke`（打开/关闭各自菜单） |
| `jing.model_menu` / `jing.permission_menu` | 模型/权限菜单容器 | 打开菜单后出现，含下列子项 |
| `jing.send` / `jing.stop` | 发送 / 停止按钮 | `invoke`（`jing.send` 要求输入非空否则 `INVALID_STATE`） |
| `jing.jobs` | 作业（任务中心）入口 | `invoke`（toggle；无 job 时拒绝打开） |
| `jing.archive` / `jing.settings` 面板关闭 | 见下面面板关闭 ID | `invoke` |
| `jing.jobs.close` / `jing.memory.close` / `jing.operations.close` / `jing.archive.close` | 各面板关闭按钮 | `invoke`（`close`） |
| `jing.settings.close` | 设置面板关闭 | `invoke` |
| `jing.goal.toggle` / `jing.goal.clear` | 目标展开/清除 | `invoke` |
| `jing.approval` | 审批容器节点（role 带文本） | 挂起审批时出现，`HAS_TEXT` |
| `jing.approval.allow` / `allow_turn` / `remember` / `deny` | 审批四按钮 | `invoke`（需 `approval_command_` 非空） |
| `jing.question.submit` / `jing.question.skip` | 询问提交 / 跳过 | `invoke` |
| `jing.session_menu.toggle` / `jing.session_menu.delete` | 会话操作菜单开关 / 删除 | `invoke` |
| `jing.session_delete_confirm.ok` / `.cancel` | 删除确认 / 取消 | `invoke` |
| `jing.settings.auth_mode.auto` / `.account` / `.key` | 三档认证方式（自动/仅账号/仅 API Key） | `invoke` |
| `jing.settings.web_chat` | 联网问答模式开关 | `invoke` |
| `jing.settings.account.action` | 账号连接/断开按钮 | `invoke` |
| `jing.settings.workspace.pick` / `jing.settings.state.pick` | 工作区/状态备份目录选择 | `invoke` |
| `jing.settings.backup.auto` / `.history` / `.pick` / `.run` / `.helper_cache` | Git 备份开关与执行 | `invoke` |
| `jing.settings.state.retention` / `.run` | 状态备份保留/执行 | `invoke` |
| `jing.settings.snapshots.initialize` / `.create` / `.auto` | btrfs 快照初始化/创建/自动开关 | `invoke` |
| `jing.settings.recovery.back` / `.restore_all` / `.restore_selected` / `.export` | 恢复页操作按钮 | `invoke` |
| `jing.settings.hosts.add` / `jing.settings.hosts.remote_toggle` | 添加主机 / 远程连接开关 | `invoke` |
| 其余基线可见核心节点 | `jing.chat`、`jing.log`、`jing.status`、`jing.wish`、`jing.session`、`jing.search`、`jing.sessions`、`jing.desktop_control` | `jing.desktop_control` 支持 `invoke` 切换桌面控制；`jing.wish` 支持文本输入后配 `jing.send` 或 `wish.submit` |

> **动态 ID 前缀族（带后缀参数的稳定模式，必须全部保留）**：

| ID 模式（前缀） | 含义与后缀参数 |
|---|---|
| `jing.session.<session_id>` | 左栏会话条目（`invoke` 切换会话）；`jing.session.<id>` 在 `test_jing_agency.py` 中强依赖 |
| `jing.session.<id>` 或对应菜单 | 会话右键/更多操作（保留 `jing.session_menu.*` 节点） |
| `jing.settings.tab.<key>` | 设置页签：`account` / `workspace` / `hosts` / `backup` / `recovery`（同时兼容 `jing.settings.tab.` 前缀） |
| `jing.model_option.<model_id>` | 模型菜单项（如 `jing.model_option.deepseek-flash`） |
| `jing.effort_option.<effort>` | 思考强度选项（`none`/`low`/`high`/`max` 等） |
| `jing.permission.<mode>` | 权限菜单项（`read_only`/`workspace_write`/`full_access`） |
| `jing.search_result.<...>` | 搜索结果条目 |
| `jing.question.option.<index>` | 询问选项条目 |
| `jing.todo.toggle.<...>` / `jing.memory.delete.<...>` | 待办勾选 / 记忆条目删除 |
| `jing.jobs.stop.<job_id>` | 作业停止按钮 |
| `jing.operations.replay.<id>` | 账本重放条目 |
| `jing.archive.open.<...>` | 归档会话打开按钮 |
| `jing.background.<session_id>` | 后台会话条目（`invoke` 打开对应后台会话） |
| `jing.settings.<具体控件>` | 设置面板内动态子项前缀（测试断言亦依赖 `jing.settings.tab.`、`jing.settings.workspace.path`、`jing.settings.hosts.item.0` 等） |

> **`test_jing_agency.py` 直接断言/引用的额外 ID 清单（回归底线，逐一保留）**：
> `jing.message.`（对话条目节点前缀）、`jing.search_results`、`jing.settings.hosts.current`、
> `jing.settings.hosts.item.0`、`jing.settings.recovery.hint`、`jing.settings.state.root`、
> `jing.settings.workspace.path`（以及上表已覆盖的 `jing.settings.backup.*`、`jing.settings.tab.*`、
> `jing.model_option.*`、`jing.approval.*`、`jing.model_menu`、`jing.permission_menu`、`jing.sessions`、
> `jing.search`、`jing.send`、`jing.wish`、`jing.chat`、`jing.status`、`jing.window`、`jing.settings_panel` 等）。

> **19 个对外 Agency 命令（`command` 方法调用的 `name`，全部保留且参数契约不变）**：

| 命令名 | 用途 | 主要参数（args） |
|---|---|---|
| `wish.submit` | 提交愿望/输入文本 | `{"text": "..."}` |
| `wish.cancel` | 中止当前回合并返回未消费队列 | `{}` |
| `approval.allow` / `approval.deny` | 允许 / 拒绝当前审批 | `{}` |
| `approval.allow_turn` / `approval.remember` | 本回合全部允许 / 本会话记住并允许 | `{}` |
| `session.new` | 新建会话 | `{}` 或可选初始参数 |
| `session.open` | 按 id 打开会话 | 含会话标识字段（沿用原 schema） |
| `session.list` | 列出会话摘要 | `{}` |
| `session.fork` / `session.fork_from` | 分叉当前 / 从指定消息分叉 | 分支参数（`session.fork_from` 在 `test_jing_agency.py` 中使用） |
| `session.export` | 导出会话 | 导出参数 |
| `session.search` / `session.read` | 会话检索 / 读取会话内容 | 查询/会话参数 |
| `artifact.read` | 读取 artifact 内容 | artifact 标识参数 |
| `model.set` | 设置模型与思考强度 | `{"model": "...", "effort": "none\|low\|high\|max"}`（允许模型菜单支持的手填 id） |
| `permission.set` | 设置权限模式 | `{"mode": "read_only"\|"workspace_write"\|"full_access"}` |
| `desktop.windows` / `desktop.activate_window` | 桌面窗口枚举 / 激活 | 窗口参数 |


#### FE-01 前端状态分层整理与视图骨架抽取（已完成，2027-01-01，纯重构、视觉不变）

- **内容**：把 `draw()` 内的 `refresh_goal()` / `refresh_jobs_snapshot()` /
  `refresh_memory_snapshot()` 等副作用移到帧前更新或事件触发处（与数据脏标记结合）；
  把 UI 交互状态（各面板开关、当前菜单开关与 hover 索引、`expanded_*` 集合、输入焦点）
  从 `main.cpp` 巨对象里收拢到一个明确的 `JingUiViewState` 结构体；同时把底部工具栏、
  顶部栏、三栏外框的矩形计算收拢成单一 `compute_layout_snapshot(size, view_state)`
  函数，**让绘制 Rect、鼠标命中和现有 World 节点 box 暂时都从这同一个函数取值**。
- **价值**：在不大改外观的前提下先消灭“画的坐标”和“World 坐标”两套算法，为后续逐步
  换组件提供安全底座。
- **增量验证**：构建目标 `--target libliui_jing`；用 LAP 跑 `observe.snapshot` 核对
  `jing.window`、各面板开关、`jing.settings` 等节点仍在；单跑
  `python3 tests/jing/test_jing_agency.py ./build-jing-release/libliui_jing`（若该脚本
  参数格式不同先看其头部说明）验证外部控制闭环不回归。

> **完成记录（2027-01-01，纯重构提交，外观与行为契约不变）**：
> - **视图状态收口**：新增 `examples/jing/app_view_state.hpp`（`namespace jing::app`），定义 `JingUiViewState`
>   显式持有 9 个面板/菜单开关、4 个 `expanded_*` 集合、4 个输入焦点布尔与数据刷新脏位/节流状态；
>   `App` 原同名字段改为绑定 `view_state_` 的引用别名（`view_state_` 声明在最早引用别名之前保证初始化顺序），
>   其余数千处函数体引用零改动。
> - **绘制纯化与脏标记刷新**：新增 `App::prepare_frame_data()`，把原 `draw()` 内 5 个 `refresh_*` 业务刷新和派生缓存
>   赋值全部移出，由 `main.cpp` 窗口 `.frame` 回调在 `app.draw(...)` 之前调用；`prepare_frame_data` 结合
>   `data_dirty_mask`、面板打开边沿（`prev_*_open`）和 500ms 兜底间隔同步记忆/账本/归档与目标/作业快照。
>   已用脚本提取 `draw` 函数体验证其中 `refresh_*` 调用为 **0**。
> - **统一布局快照同源**：`app_ui_common.cpp` 抽出一组显式窗口尺寸纯函数 `*_for(w[, h])`（原无参函数改薄包装转发，
>   保证布局公式物理上只有一份），`compute_layout_snapshot` 由它们生成 `LayoutSnapshot`（三栏外框、输入面板、
>   输入框与 `ComposerToolbarRects` 工具栏按钮矩形）。`draw`（`layout.sidebar/center/right/input_panel`）、
>   `handle_pointer`（命中按钮 `layout.toolbar.*` 与输入框 `layout.input_field`）和 `sync_world`
>   （`window_node.bounds` 与 `layout.toolbar.*`/`layout.input_field`）三方全部从该快照取对应几何。
> - **验证**：增量构建 `--target libliui_jing` 通过且新增符号零警告；LAP `observe.snapshot` 核对 `jing.window`、
>   `jing.settings`、`jing.model`、`jing.permission` 等稳定节点全部存在，invoke `jing.settings` 面板正常打开，
>   空三栏截图与 `FE-00` 基线视觉一致；带 `LIBLIUI_EXPECT_PNG=1`（匹配本 target 的 `LIBLIUI_EXAMPLE_IMAGE_PNG=1`
>   编译开关）单跑 `python3 tests/jing/test_jing_agency.py ./build-jing-release/libliui_jing` **rc=0 全部通过**
>   （未带该环境变量时脚本按无 PNG 构建假定校验，会误报已成功返回的 artifact，已记录 `AGENTS.md`）。

#### FE-02 主题系统换代：跟随系统亮暗 + 双主题 + 主题文件覆盖（去红灰渐变）（已完成，2027-01-01）

- **内容**：去掉 27593 行写死的 `ThemeKind::light`，引入 `ThemeSet`（light/dark +
  自定义“景”命名主题），用 `read_color_scheme` + `watch_color_scheme` 跟随系统亮暗，
  设置→外观或通用页增加主题选择（跟随系统/浅色/深色）并持久化到 `app_settings`；
  定义“景”专属语义 token 覆盖与 `custom.accent_soft` / `custom.code_bg` 等自定义色，
  支持可选状态目录或配置目录下 `theme.ini`（用 `theme_file.hpp` 的 `load_theme_file`）
  供用户自行调色改圆角。
- **视觉注意**：主题切换后 `theme_` 指针变化已触发 `cache_theme_ != &theme` 重置
  缓存（现有代码已有此逻辑），需验证 `DocumentFlow`/`TextLayout` 颜色缓存一并刷新。
- **增量验证**：增量构建景目标；用 LAP 启动假模型实例，调外观切换 action，截图浅色
  与深色各一张确认文字对比度正常（不出现深底深字）；单跑外观/渲染相关单脚本
  `python3 tests/jing/test_jing_render.py ./build-jing-release/libliui_jing`。

> **完成记录（2027-01-01）**：
> - **主题模块**：新增 `examples/jing/app_theme.hpp/.cpp`（`JingThemeManager` 内置 `ThemeSet` 命名主题 `jing-light` 与
>   `jing-dark`），取代 `main.cpp` 原先写死的 `ThemeKind::light`。`jing-light` 使用暖朱橙 `accent #C84A2E`；`jing-dark`
>   采用深炭背景 `bg #131518`/`surface #1A1D22`/`elevated #23272E`（亮度抬升分层）、`text #E6E8EC`、`text_dim #A0A7B4`
>   与提亮 accent `#E86A4C` + 深色 `on_accent #1D120D` 保证主按钮对比度；两套主题均带 `custom.brand`、`custom.accent_soft`、
>   `custom.code_bg` 自定义 token。浅色与深色 `press` 分别设为与各自 `accent` 同色相深一档的颜色，消除公共库
>   `button.cpp` 中 `primary` 渐变到灰 `press` 造成的“红灰渐变”，主按钮变为干净同色系微渐变。
> - **跟随系统亮暗**：通过静态 `Application::read_color_scheme()`（注意 `DARK=1`、`LIGHT=2`）初始化系统亮暗并调用
>   `application->watch_color_scheme` 持久持有 `EventSource`；回调仅写原子标志 `system_dark_pref`/`theme_dirty`，在
>   `.frame` 主线程回调里统一应用主题。
> - **设置选择与持久化**：在设置 → 工作区页空白区新增“外观主题”三按钮（选中态 `ButtonKind::tonal`），对应稳定节点
>   `jing.settings.theme.system` / `jing.settings.theme.light` / `jing.settings.theme.dark`，鼠标与 World `invoke`
>   均走 `App::settings_action` 持久化到 `app_settings.theme_mode`（键值 `system`/`light`/`dark`），保留原 5 个页签 ID。
> - **缓存刷新与主题文件**：新增 `App::set_active_theme`（强制 `cache_theme_ = nullptr` 并调用 `reset_appearance_caches()`，
>   确保 `EntryViewCache`/`DocumentFlow`/hit tester 同步重建，避免半深半浅）；支持 `theme.ini` 通过 `load_theme_file` 覆盖
>   22 色 token、10 metric（如 `radius`）与 `custom.*`（路径 `JING_THEME_FILE` → 状态目录 `theme.ini` → XDG 配置目录），
>   按 mtime 缓存且解析失败回退内置主题。
> - **验证**：增量构建 `--target libliui_jing` 通过、`app_theme` 零警告；`python3 tests/jing/test_jing_render.py
>   ./build-jing-release/libliui_jing` **rc=0 通过**；LAP 实测浅色、深色、深色重启恢复与 `theme.ini`（`accent = #2A7FFF`）
>   蓝色覆盖全部成功——截图核对浅色暖朱橙主按钮无红灰渐变、深色背景与 Markdown/代码块均为浅字深底无深底深字、
>   重启后自动恢复 `dark`、覆盖 ini 后 `accent` 变蓝；外观三按钮在工作区页排版无重叠（`FE-00` 的 5 个设置页签节点不变）。

#### FE-03 交互状态桥接入（按钮 hover/press/focus 激活 + 去掉 `busy_` 一刀切禁用）（已完成，2027-01-01）

- **内容**：把手写 `contains` 按钮命中逐步替换为 `InteractionContext` + `behavior_reduce`
  （对 button 类直接走 `behavior_reduce`，结果回写宿主状态），让全部 `draw_button`
  传入正确的 `hovered | pressed | focused | disabled` 组合状态；接入键盘 Tab 焦点环与
  Escape 关闭当前弹层。
- **交互修正**：去掉 `model_button`、新对话等按钮在 `busy_` 时的一刀切 `disabled`；
  发送按钮在回合运行时切换为“停止”动作（内部可先用样式+文字“停止”，`FE-05` 换图标）。
- **增量验证**：LAP `observe` 检查 `jing.model` 按钮在 `busy=true` 时不再 disabled，
  `invoke` 能打开菜单；单跑 `test_jing_smoke.py` / `test_jing_smoke` 相关的交互脚本。

> **完成记录（2027-01-01）**：
> - **全部 52 处按钮接入 `reduce_behavior`**：新增 `App::draw_tracked_button` 包装统一替换 `app_window_core.cpp` 与
>   `app_panels.cpp` 中全部 52 处 `libliui::ui::draw_button` 调用，绘制时登记当前可见按钮矩形（有稳定 World 节点的 5 个主按钮
>   使用稳定节点 id 作 key 供键盘触发），`handle_pointer` 入口无条件把指针事件送入官方 `libliui::ui::reduce_behavior` 归约
>   `hovered`/`pressed`/`focused` 并与 `desc.state` 合并绘制（状态翻转才 `request_frame` 保持按需重绘）。修复了漏设
>   `pe.struct_size` 被归约器判非法参数忽略的问题，诊断确认 `jing.model` 在鼠标移入后 `hov=1`。
> - **键盘导航与 Escape**：新增 `handle_tab_focus_or_escape`（置于审批与改名弹窗 Escape 分支之后不抢占其语义），支持
>   Tab/Shift+Tab 在非文本输入状态下于主要按钮间循环焦点（绘制 `focused` 焦点环）、Enter/Space 触发焦点按钮 invoke，以及
>   Escape 逐层关闭模型菜单、权限菜单、会话操作菜单与非输入态设置面板。
> - **去掉 `busy_` 一刀切禁用与“停止”动作**：`new_chat`、`model`、`permission` 的绘制 `disabled` 与 `sync_world` World
>   disabled flag 不再绑定 `busy_`；鼠标与 World `invoke` 在 busy 时均可打开模型/权限菜单；`jing.new_chat` 本地 busy 时通过既有
>   `detach_current_turn()` 转后台继续运行。主发送按钮在 `busy_` 时变为 `停止`（`danger` 样式），鼠标点击与 `jing.send` `invoke`
>   执行 `cancel_current_turn()`（`jing.stop` 兼容保留；键盘 Enter 与 `wish.submit` command 保留追加排队并在提示文案注明）。
> - **模型选择的并发安全排队**：`select_model_settings` 在 `busy_` 时把选择写入 `JingUiViewState.pending_next_model/effort`
>   并提示“下一回合生效”（避免跨线程写 `Agent` 无锁 `settings_`），`launch_worker` 在启动 worker 线程前在主线程安全应用并持久化。
> - **验证**：增量构建 `libliui_jing` 通过、无新增警告；LAP 在假模型慢流式保持 `busy` 期间实测 `jing.model` 的 `state.disabled`
>   为 false、invoke `jing.model` rc=0 且 `jing.model_menu` 出现，注入 `Escape` 后 `jing.model_menu` 消失，`jing.send` 名称变为
>   `停止`，鼠标 `move` 事件确认 `behavior_reduce` 计算出 `jing.model` `hovered=1`；单跑 `tests/jing/test_jing_smoke.py`
>   **rc=0**，单跑 `tests/jing/test_jing_agency.py`（带 `LIBLIUI_EXPECT_PNG=1` 与 Wayland 环境）**rc=0**。

#### FE-04 左栏会话栏与导航组件化（已完成，2027-01-01）

- **内容**：`SearchField` 替换手写搜索框；“新对话”换成带图标的 `ButtonKind::primary`
  （主题色而非红灰渐变）；会话列表改用 `ui::List`（`label` + `detail` 两行信息，或 `xun`
  虚拟化行列表）配选中态与悬停动作小按钮，去掉固定红圆“新”字卡片；左栏底部“设置/作业/
  记忆/账本/归档”改为整齐的 ghost/icon 按钮网格；三栏加入 `Splitter` 支持拖拽调宽并把
  宽度比例存入 `app_settings`。
- **增量验证**：LAP 测试 `jing.search` 聚焦输入筛选会话、点击会话行（`jing.session.<id>`）
  正常切换；单跑 `test_jing_smoke.py` 与搜索/滚动相关 `test_jing_scroll.py`。

> **完成记录（2027-01-01）**：
> - **图标名核实**：从 `build-jing-release/generated/libliui_icon_data.cpp`（`icon_sources` 表）提取全部 85 个内置图标名
>   写进 `AGENTS.md` 防猜名；选用 `plus`、`message-square`、`corner-down-right`、`folder`、`list-ordered`、`sparkles`、
>   `settings`、`ellipsis` 均实测有效渲染。
> - **`SearchField`**：替换 `draw_text_field`，自带放大镜与右侧 `x` 图标；因 `SearchField` 不画 caret，保留景的 caret 绘制
>   并把 caret 偏移对齐 `SearchField` 内部 `text_x`（`pad=36`），同步维护 `search_caret_rect_` 供 IME 候选窗定位；新增点击
>   `x` 区清空搜索并 `search_refresh()`。`jing.search` World ID、bounds、focus/set_text、FTS 过滤行为完全不变。
> - **`ui::List` 分段虚拟化**：非 header 会话行高与 `search_result_height` 统一为 `48px`（`ui::List` 固定行高），按分组 header
>   切段后仅把可视窗口 ±1 行缓冲子集传给 `draw_list`，`rect.y = first_row_screen_y - 8`，使绘制行矩形与 `sidebar_session_at`
>   命中及 `jing.session.<id>`、`jing.search_result.*` World bounds 严格像素级一致；`label`/`detail` 用 `measure_text` 二分截断
>   补 `…`（`List` 内部 `draw_text` 不省略），选中态用 `ListItemFlag::selected`（主题色胶囊反白），去掉首字圆与固定“新”字。
>   悬停行右侧叠加 `icon_button("ellipsis")` 小按钮，点击打开既有会话右键菜单（不触发会话切换）。持久化字符串 vector +
>   `reserve` 组装 `string_view` 视图，修复了临时 `std::string` 直接赋 `string_view` 的悬垂隐患（编译警告清零）。
> - **2×2 ghost 导航网格**：冷归档（`folder`）、账本（`list-ordered`）、记忆（`sparkles`）、设置（`settings`）排成 2×2
>   `ButtonKind::ghost` 网格并带稳定 `action_node` 接入 Tab 焦点环，节省约 80px 纵向空间给会话列表（视口底 `height-108`）。
> - **三栏 `Splitter` 拖拽与持久化**：左右分隔条把手厚 4px（`hit_splitter` 自带热区外扩）、hover/dragging 变色；栏宽唯一计算
>   来源 `resolve_column_pair_for` 供 `compute_layout_snapshot` 与全部无参 rect 函数共用；布局与拖拽公式基于官方
>   `splitter_layout`/`splitter_drag_ratio` 严格互逆。宽度存 `view_state_.sidebar_width_px`/`right_width_px`（只存偏好原值），
>   窗口窄化仅在 `resolve_column_pair_for` 临时 clamp **不回写偏好**（保证中栏最小宽度，左右拖拽互不污染）；仅真实位移
>   >2px 的拖拽在 `release` 写一次 `app_settings`（`sidebar_width`/`right_width`），原地按压不落盘；双击把手恢复默认宽度；
>   启动首次 `prepare_frame_data` 从 `app_setting` 读取。左栏与右栏栏宽偏好 JSON schema 未变、`PRAGMA user_version` 保持 1。
> - **验证**（增量构建 `libliui_jing` rc=0、重编 TU 零警告）：
>   - 自定义 LAP 长连 socket（`session.hello` 握手）全链路实测 **全部断言通过**：会话行 `bounds[3]=48`；鼠标注入点击会话行
>     成功切换当前选中会话；`jing.search` focus + 文本注入筛选出 `jing.search_results` 且 `jing.search_result.*` 行高 48；
>     点击 `SearchField` 右侧 `x` 清空搜索并恢复 `jing.sessions`；左分隔条从 `244.8` 拖到 `312.8`（目标 `312.8` 零误差），
>     SQLite `app_settings.sidebar_width='313'`；原地按压不覆盖该值；右分隔条左移 56px 持久化 `right_width='430'` 且左栏宽
>     保持 `312.8` 不变；KWin `frameGeometry` 把窗口缩窄到 880px 左栏临时收缩至 `250.4` 但 SQLite 偏好不变、拉宽回 1440px
>     精确恢复 `312.8`；重启进程后左栏恢复 `313.0`。浅色截图核对图标/双行/选中态/2×2 网格视觉正常。
>   - 单跑 `tests/jing/test_jing_smoke.py` **rc=0**、`tests/jing/test_jing_scroll.py` **rc=0**、
>     `tests/jing/test_jing_agency.py`（`LIBLIUI_EXPECT_PNG=1` + Wayland 环境）**rc=0**。

#### FE-05 底部 Composer 输入卡片重做（已完成，2027-01-01）

- **内容**：把手写矩形输入框与灰色胶囊按钮排换成“圆角卡片容器 + 自适应多行输入 +
  底部集成工具行”：多行高度随内容增长（有最大行数上限），保留 `text_edit` 键位映射与
  `markdown_edit` 快捷键；权限按钮和模型按钮改成简洁的 `menu_button`/`chip` 样式；发送/
  停止按钮做成统一规格主按钮（可先用文字/内置图标，图标名先核对内置表或用自定义 Path）。
- **增量验证**：LAP 通过 `wish` 节点 `set_text` / 文本注入后触发发送，确认输入清空与
  发送事件正常；单跑 `test_jing_smoke.py`、`test_jing_stream.py`、`test_jing_ask.py`。

> **完成记录（2027-01-01）**：
> - **圆角卡片与无框多行输入**：外层 `input_panel` 改 18px 圆角卡片（`elevated` 底，聚焦时整张卡片描边变 `accent`），
>   `draw_input_editor` 去掉原灰色 `fill` 内框和内部描边改为透明绘制（选区、IME preedit 下划线、caret 与 `ui::TextLayout`/
>   `ui::TextEdit` 键位及 `markdown_edit` 快捷键全部原样保留），文本继续画在 `layout.input_field`（与 `jing.wish` bounds 一致）。
> - **1～8 行自适应高度**：新增 `App::sync_composer_metrics()` 在 `prepare_frame_data` 与 `draw` 开头按当前面板宽度无状态
>   调 `text_layout->measure` 计算折行数 `view_state_.composer_line_count` 与字体行高 `composer_line_height`（与 `input_line_height_`
>   同源）；`compute_layout_snapshot` 经 `*_for_metrics` 纯函数算出 `input_panel`（底部固定向上生长，`panel_h = visible_lines*lh + 78.5`）、
>   `input_field`（`visible_lines*lh + 20.5` 保证整数可见行不切半）与 `toolbar` 矩形，无参包装函数经同步的 `g_composer_*` 同源。
>   发送清空后下一帧自动回落 1 行最小高度（空态面板总高约 100px，比原固定 164/204px 省出约 60px 对话空间）。修复了原 `push_clip`
>   上界多含 10px 内边距导致滚动时露出窗口外上一行下半截的视觉 bug（改为裁在 `text_top` 至 `field` 底内边距）。
> - **集成单行工具行与 `menu_button`**：权限和模型改为 `MenuButtonDesc`（`ButtonKind::tonal` 柔和主题底色，权限带 `lock`/`lock-open`
>   图标、模型带 `sparkles` 图标，库自动画右侧 `chevron-down`），新增 `draw_tracked_menu_button` 复用 `button_states_` 获得
>   hover/press/focus 与 Tab 焦点支持，label 经 `fit_text_to_width` 按 `rect.width - 76` 截断避让右侧 chevron；桌面控制改紧凑
>   `控制` ghost/tonal 按钮（`keyboard` 图标）；发送/停止统一为固定 92×36 主按钮（非 busy 为 `primary` 带 `send` 图标，busy 为
>   `danger` 带 `square` 图标，切换时宽高不变）。工具行固定单行（`composer_toolbar_wraps_for` 恒 false），按左起紧凑自然宽排列、
>   余量留白，窄窗口依次压缩宽度不折行，彻底消除工具栏折行阈值引起的高度跳变。点击卡片空白处聚焦输入框（`input_panel` 分支）保持有效。
> - **验证**：增量构建 `libliui_jing` 通过、本次新增代码零警告（修净全部 `-Wdangling-assignment-gsl` 临时 `string_view` 警告）。
>   自定义 LAP 实测全过：空态 `jing.wish` 高 `38.2`；`set_text` 5 行高增至 `109.0`、20 行封顶 `8` 行 `162.1`（线性行距误差 < 4px）；
>   工具栏四按钮 `y` 与高度完全一致且与 `wish` 矩形无重叠；变高后鼠标点击模型 `menu_button` 打开 `jing.model_menu`、Escape 关闭，
>   点击权限 `menu_button` 打开 `jing.permission_menu`（含三档子节点）；鼠标点击 `send` 发送 20 行文本后假模型 HTTP 收到完整文本、
>   `jing.wish` 清空为 `""` 且高度回落 `38.2`、按钮恢复“发送”；窗口缩窄到 980px 工具行仍单行且 `model` 矩形夹在 `permission` 与 `send`
>   之间不重叠；截图核对第 13～20 行完整无半截行、`工作区内修改` 完整显示、卡片与按钮视觉协调。单跑 `tests/jing/test_jing_smoke.py`、
>   `tests/jing/test_jing_stream.py`、`tests/jing/test_jing_ask.py` **全部 rc=0**。

#### FE-06 模型/权限/操作菜单组件化（替换自绘覆盖矩形）（已完成，2027-01-01）

- **内容**：模型选择、权限选择、会话更多操作菜单统一改用 `ui::Menu`（`MenuDesc` +
  `MenuItem` flags 支持 `checked` 勾选当前项、`separator` 分组）+ `Window::create_popup`
  / `ui::PopupController`（若真实 KWin 上验证不稳定，退回 FE-06 内的统一 overlay 栈
  管理器），尺寸一律通过 `measure_menu` 计算；接入 `InteractionContext` 的方向键上下、
  Home/End、Enter 选中、Escape 关闭。
- **增量验证**：LAP `invoke` 打开 `jing.model_menu` 后能看到对应菜单项节点，执行
  `model.set` 与键盘模拟均生效；单跑覆盖模型/权限命令的 `test_jing_agency.py`（或定点
  场景脚本），并用 LAP 截图确认菜单不超出屏幕边缘。

> **完成记录（2027-01-01）**：
> - **`create_popup`/`PopupController` 明确取舍（按预案退回统一 overlay 栈）**：源码核查 `ui/popup.hpp` 中
>   `PopupController` 仅是纯内存开关状态机（头文件注明 `xdg_popup` 连接由宿主自行完成），而 `Window::create_popup`
>   （`src/core/window.cpp:1072`）创建独立 Wayland 弹窗 surface 与独立键盘焦点。景全部菜单的 World 节点树
>   （`jing.model_menu`/`jing.permission_menu`/`jing.session_menu` 及子项）和 LAP `input.inject` 键盘/鼠标注入都绑定在
>   **主窗口单一 surface**；若迁至独立 `xdg-popup` surface，`input.inject` 注入主窗口的键盘事件与 popup 焦点分离，
>   既有菜单测试与 AT-SPI 主树投影会被破坏。按本节预案直接采用**主窗口内统一 overlay 栈管理**（保留既有
>   `model_menu_open_`/`permission_menu_open_`/`session_context_menu_open_` 状态引用不破坏 50 余处既有开关代码，
>   由 `active_overlay_menu_kind()` 按与绘制完全一致的可见性条件选出当前唯一活动菜单统一接管键盘）。
> - **统一 `ui::Menu` 与 `measure_menu`/`place_floating`**：`draw_model_menu`/`draw_permission_menu`/`draw_session_context_menu`
>   全部改为调用统一 `draw_component_menu(canvas, kind)`，条目由 `build_menu_entries(kind)` 生成并用 `measure_menu` 测尺寸、
>   官方 `place_floating` 在 `{8, 8, win_w-16, win_h-16}` 屏幕边界内定位（底部触发按钮优先向上弹，空间不足自动翻转夹紧；
>   会话菜单左缘对齐右键点并优先向下）。当前项带 `MenuItemFlag::checked`（右侧主题色 `check` 对勾）；模型组与思考强度组之间
>   用 `separator` 分隔；模型按是否支持视觉分别用内置 `image`/`message-square` 左图标；权限带 `lock`/`lock-open`/`circle-alert`
>   图标；会话菜单归档用 `folder`、重命名用 `pencil`，已归档会话用 `separator` 隔出 `danger` 红字 + `trash` 图标的“删除”。
> - **绘制/鼠标/World 三方行矩形同源**：行矩形按 `menu.cpp` `item_band` 精确公式（6px 内边距、34px 行高、9px separator、
>   宽 `menu.w-18`）计算，跳过 separator 的逻辑下标映射在 `row_rect` 内统一完成——因此 `sync_world` 的 `jing.*` 子项
>   `bounds`、`handle_pointer` 的点击行矩形和 `draw_menu` 画出的行完全重合。`draw` 用 `measure_menu` 实测外框后写入缓存供
>   无参 `model_menu_rect()` 等读取；并为缓存增加 `win_w`/`win_h`/`anchor` 匹配校验，**修复了菜单关闭期间窗口缩放后重开首帧
>   读到旧缓存矩形越出屏幕**的问题（实测小窗口 780px 下外框越界已消除）。
> - **键盘导航（Up/Down/Home/End/Enter/Space/Escape）**：`ui::Menu` 本身 draw-only（源码注释明确不存 focus 状态），
>   由统一 overlay 管理器维护 `view_state_.overlay_menu_focus` 并传入 `MenuDesc.focused` 让库画 `focus_ring`；Up/Down 在
>   非 separator/非 disabled 行中循环（首次按下以当前 `checked` 项为基准移动），Home/End 跳首尾，Enter/Space 直接调用
>   `world_action(this, node_id, "invoke", nullptr)` 复用既有业务执行路径（选中后自动关菜单或打开对应对话框）；Escape 关闭
>   当前菜单；菜单打开时其它按键拦截不透传底层输入框；鼠标 `move` 自动切回悬停高亮（菜单分支 `move` 触发 `request_frame`）。
>   （注：`InteractionContext` 面向按钮级 focus scope 注册，菜单行键盘导航由 `ui::Menu` 设计的 `MenuDesc.focused` 索引直接驱动，
>   避免与 `FE-03` 按钮 Tab 焦点树形成双焦点源。）
> - **顺手补齐 World 契约缺口**：原 `sync_world` 声明了 `jing.session_menu.rename` 且带 `invoke` action，但 `world_action`
>   漏写该分支导致外部调用报 `INVALID_STATE`；本次补齐（关菜单并 `open_rename_session_dialog`），键盘 Enter 和外部 LAP 均可正常重命名。
> - **验证**：增量构建 `libliui_jing` 通过、新增代码零警告。自定义 LAP 实测全过：invoke `jing.model` 打开 `jing.model_menu`
>   且模型/强度子项节点齐全；按 `jing.effort_option.high` 的 World bounds 中心注入鼠标点击精准命中对应行并切换思考强度且关闭菜单；
>   `model.set` command 生效；权限菜单键盘 `Home`+`Return` 切到 `read_only`、`End`+`Return` 切到 `full_access`、`Escape` 关闭不改值；
>   模型菜单 3 个模型项下 `Home` 后按 3 次 `Down` 正确跳过 `separator` 选中首个强度项（模型值变为 `deepseek-flash · 关闭`）；
>   小窗口（780×580）下模型菜单与权限菜单 bounds 完全位于屏幕边缘内；右键会话行弹出 `jing.session_menu`（含 toggle/rename 无 delete），
>   `act invoke` `jing.session_menu.rename` 成功关闭菜单并弹出重命名对话框。截图确认勾选、图标、分隔线与浮层阴影视觉正常。
>   单跑 `tests/jing/test_jing_agency.py`（`LIBLIUI_EXPECT_PNG=1`）**rc=0**、附加回归 `tests/jing/test_jing_session_delete.py` **rc=0**。

#### FE-07 消息流视觉层级与“思考过程”折叠块（已完成，2027-01-01）

- **内容**：在保持 `DocumentFlow` 正文排版前提下，给用户消息加卡片底色/内边距容器，
  助手回复保持干净全宽 Markdown 并在代码块顶部加简洁头部栏（语言标签 + 复制按钮，替代
  仅靠底部文字链接）；把流式 `reasoning` 独立成带“思考过程 · 耗时”头部的可折叠卡片
  （默认流式展开、完成后策略可配置，状态存入会话或临时 UI 状态）；底部操作行精简为小
  图标+文字（复制、导出）。
- **增量验证**：假模型返回 `reasoning` + `content` 两段流，用 LAP 检查思考折叠 action
  与 `jing.chat` 内容节点存在；单跑 `test_jing_stream.py`、`test_jing_process_fold.py`
  （若涉及折叠逻辑）。

> **完成记录（2027-01-01）**：
> - **高度 100% 由 `DocumentFlow` 测量、外层统一卡片背景（符合 §10.7.2 硬约束）**：不在 `xun` 写固定高度富文本容器。
>   `add_entry_blocks` 内用户消息与思考过程只生成普通无底色行块（用户 `indent=16` 含标题、多行正文、底部操作行；思考保留
>   `[工具]` label 高亮与 `[结果]` caption 缩进分组），所有块高度经 `DocumentFlow` 精确测量并缓存进 `EntryViewCache`。
>   在 `draw_entries_view` 的 `content` lambda 绘制文档前，用槽位 `entry_rect`（来自 `cache.entry_metrics` 的 `DocumentFlow`
>   高度）统一画整张圆角浅底卡片背景（`fill` 填充 + `line` 细描边，用户圆角 12、思考圆角 10，上下内缩 4px 避开块间距）——
>   多行推理共享同一张大卡片，不会出现多框割裂，卡片几何与测量高度严格同源。宽度变化（拖分栏/缩窗）仍走 `EntryViewCache`
>   原有宽度签名与按需测量预算。
> - **用户消息卡片与精简操作行**：用户消息加圆角浅底卡片包裹（小标题“你 · 时间”+ 正文 + 底部 `复制 · 导出` 操作行），
>   与全宽 Markdown 助手回复形成清晰层级；`append_copy_footer` 改为精简无下划线 `复制 · 导出`（caption 链接），
>   新增 `jing-export-entry:<id>` 链接分支导出单条文本到 `$JING_STATE_DIR/exports/message-<id>.md`。原 `jing-copy-entry:<id>` 不变。
> - **代码块头部栏**：保留公共 `markdown` 顶部“语言 + 复制”行，新增 `polish_entry_code_headers` 在 `DocumentBuilder::make`
>   后原地修改 `DocumentBlock` 字段（不增删元素）：把紧邻代码块（含 `jing-copy-code:` 链接 run）上方的头部行设为同 `FILL` 底色
>   圆角 `CODE` 块（`pad_x=12, pad_y=5, spacing_after=0`），下方代码块 `pad_x=12, pad_y=9, before=0`，label 文案设为 `复制代码`——
>   两块紧贴形成带圆角头部栏的代码卡片，链接命中、选区和高度测量全部由 `DocumentFlow`/`DocumentHitTester` 原生同源处理。
> - **思考卡片与策略可配置**：流式 `live` 思考使用圆角卡片头 `▾ 思考过程 · 思考中…` + 正文（`process_expanded(live)` 恒 true
>   默认流式展开）；完成后默认折叠为约 50px 单行圆角摘要卡片（`▸ 思考过程 · 后缀 · N 行 · 时间   展开`）。新增
>   `view_state_.reasoning_auto_fold`（持久化到 `app_settings.reasoning_auto_fold`，`"1"`/`"0"`，默认 `"1"`）与
>   `collapsed_process_entries` 手动收起集合，用户手动切换始终优先于自动策略。设置→工作区页新增“思考过程折叠策略”两个按钮
>   （`reasoning_fold_button_rect` 与 World `jing.settings.reasoning.autofold`/`.keep`）。World `process` 类型 `jing.message.<id>`
>   节点新增 `invoke` action 调用 `toggle_process_fold` 切换展开/收起；`name`/`value` 原契约不变（保留完整推理全文）。
> - **踩坑修复记录**：① 初次把承载 `string_view` 的 `std::string` 局部变量声明在 `if` 块内，出块析构导致时间戳乱码（hex 诊断
>   打印出栈/堆指针字节定位根因），改为外层作用域持久 `std::string` 或 `add_owned` 拷贝后修复，编译零新增 `-Wdangling-assignment-gsl`
>   警告；② 初版给每行推理设 `BLOCK_CODE` 导致 32 个小胶囊框，改为外层统一卡片背景后解决。
> - **验证**：增量构建 `libliui_jing` 通过、本次代码零警告。自定义 LAP 假模型返回 32 行 `reasoning_content` + 含 Python 代码块
>   Markdown 流式实测全过：完成后默认折叠态 `jing.chat.numeric.max = 0`（紧凑装下全部内容，远低于测试 400 上限）；`jing.message.*`
>   思考节点 `name="思考过程"`、`actions` 含 `"invoke"`、`value` 完整保留 831 字推理全文；对该节点 `act invoke` 后 `jing.chat.numeric.max`
>   增至约 736px（展开卡片高度真实增大），再次 `invoke` 精确回落 `0`；设置→工作区页 invoke `jing.settings.reasoning.keep` 后 SQLite
>   `app_settings.reasoning_auto_fold` 落盘为 `'0'`。截图确认折叠/展开整卡片、用户卡片、代码块头部栏和设置开关视觉干净（流式中途截图因
>   Wayland `frame_pending` 与后续折叠帧 sha256 相同，未作为独立视觉证据，流式展开由 `live` 分支与高度逻辑保证）。单跑
>   `tests/jing/test_jing_stream.py`、`test_jing_process_fold.py` 均 **rc=0**；额外回归 `test_jing_smoke.py`、
>   `test_jing_agency.py`（`LIBLIUI_EXPECT_PNG=1`）均 **rc=0**。

#### FE-08 工具调用、Shell 与审批请求卡片化（已完成，2027-01-01）

- **内容**：工具调用与 shell 执行从纯文本流升级为带圆角描边的卡片外壳（外壳几何与内边距
  由 `flow_measured` 或卡片布局给出，内容仍走 `DocumentFlow` 等宽文本/格式化 JSON）：
  - 卡片头：图标 + 工具名 + 状态 `Badge` + 耗时/退出码 + 折叠 `chevron`；
  - 体部：参数摘要折叠/展开（替换原来散落在 `expanded_*` 多套 set 的零散逻辑为统一
    的卡片展开状态 map）；
  - 审批请求改为会话内醒目操作卡片（命令预览 + 允许/拒绝按钮，并与顶部提示联动）。
- **增量验证**：假模型连续发 shell 与文件工具调用，用 LAP 检查 `jing.approval` /
  `approval.allow` 按钮 invoke 后卡片状态变为已允许、工具结果显示正常；单跑
  `test_jing_smoke.py`、`test_jing_process_fold.py`、`test_jing_jobs.py`（仅涉及作业时）。

> **完成记录（2027-01-01）**：
> - **统一卡片展开 map**：在 `JingUiViewState` 引入 `card_expanded_map`（`unordered_map<uint64_t, bool>`）作为工具/shell/附件
>   卡片展开状态的唯一数据源，替换原先散落的 `expanded_tool_entries_`/`expanded_shell_entries_`/`expanded_artifact_entries_`
>   三套 set 的直接操作（`.cpp` 中 12 处读写全部收口到 `App::card_entry_is_expanded`/`set_card_entry_expanded`）；`EntryRenderContext`
>   末尾追加 `card_expanded` 指针（原 `expanded_process_entries` 与思考折叠保留独立双集合不干扰），`EntryViewCache` 的
>   `tool_expanded`/`shell_expanded`/`artifact_expanded` 及 `add_entry_blocks` 统一经 `card_expanded_lookup` 读取（保留旧 set 指针
>   fallback 兼容独立测试构造）。`jing-toggle-shell:` 链接、附件全文展开、远端 artifact 回填、复制代码全文判断与 `toggle_entry_at`
>   工具分支全部改走统一 map，且工具卡片点击展开不再限制 `channel == system`。
> - **工具/Shell 卡片头与外壳**：`draw_entries_view` 对 `entry.kind == tool` 的槽位画圆角 10px 浅底描边卡片外壳（直接以 `DocumentFlow`
>   测量的槽位 `entry_rect` 为几何来源，内容仍走 `DocumentFlow` 文本/JSON 排版）；卡片右上角绘制状态 `Badge`（`tool_card_badge`
>   解析 shell `exit_code`/运行/超时/取消状态：运行中 `accent`、非零退出 `danger`、正常 `exit 0` 为 `neutral` 等）与折叠方向 `chevron`
>   图标（`chevron-down`/`chevron-right`）；折叠头部行保留工具/命令名 + 参数/命令摘要并按视口宽度像素预算估算截断避让右侧 Badge；
>   体部 blocks 在 `document_for_slot` 中统一增加 14px 左 `indent` 落入卡片内边距内。截图实测右栏 shell 命令/结果/stdout 卡片头与
>   `exit 0`/`工具` Badge、chevron 显示整洁不重叠。
> - **会话内醒目审批卡片**：`approval_panel_rect` 改为吸底于 Composer 上方 10px、中栏水平居中的卡片（高 246px，宽上限 680px），
>   去掉全屏 0.58 黑遮罩（不遮挡聊天上下文），改为 `elevated` 圆角卡片 + `accent` 1.5px 描边 + `triangle-alert` 警示图标 + 标题
>   “需要你的确认” + 右上 `待确认` accent `Badge` + 快捷键说明行 + 内嵌圆角浅底命令预览框 + 底部 4 个按钮（`本会话记住`/`本回合全部允许`/
>   `允许执行` primary 主按钮/`拒绝`，全部绑定 `action_node` 支持 Tab 焦点；与 busy 时底部“停止”主按钮自然并存联动）。窄卡片下按钮宽
>   按比例缩放并用 `fit_text_to_width` 截断文案防重叠。
>   - **非阻断交互**：`handle_pointer` 在 `approval_command_` 存在时，仅在点击命中卡片内部（4 个按钮动作或卡片内空白防误触）时消费；
>     点击卡片外部、滚轮和鼠标移动均放行——审批期间用户可自由滚动查看历史消息。键盘 `Enter`/`A`/`Esc` 快捷键与
>     `jing.approval`/`jing.approval.*` 子按钮 invoke、`approval.*` command 入口全部原样保留。
> - **验证**：增量构建 `libliui_jing` 通过、新增代码零警告。自定义 LAP 假模型连续发两轮需审批 shell 调用实测：审批卡片在 Composer
>   上方吸底出现（bounds 680×246），外部点击不会关闭或阻断且审批保持；第一轮 invoke `jing.approval.allow` 成功批准并执行，工作区
>   真实生成 `fe08_probe.txt`（内容为 `fe08-shell-ok`）；第二轮 invoke 检测子按钮出现后用 **command `approval.allow`** 批准返回
>   `allowed:true, resolved:true`，真实生成 `fe08_copy.txt`，最终模型回复 `FE08_DONE` 正常到达且工具结果出现在消息 World 节点中。
>   单跑 `tests/jing/test_jing_smoke.py`、`test_jing_process_fold.py`、`test_jing_jobs.py` 均 **rc=0**；附加审批/契约回归
>   `test_jing_background_modal.py`、`test_jing_agency.py`（`LIBLIUI_EXPECT_PNG=1`）也均 **rc=0**。

#### FE-09 右栏系统 I/O 面板重构与整体折叠（已完成，2027-01-01）

- **内容**：支持右栏一键折叠/展开与拖拽宽度；默认提供“按作业分组的终端卡片”视图（命令、
  状态 badge、实时输出、PTY 输入行调 `shell_input`、停止按钮调 `shell_stop`），保留
  `segmented` 可切回“原始实时流”视图；超长输出走现有 artifact 截断预览保护性能。
- **增量验证**：LAP 发起一个假 shell 任务，在右栏节点上找到停止按钮与输出文本节点并
  验证停止生效；单跑 `test_jing_stream.py`（或 shell 相关定点脚本）。

> **完成记录（2027-01-01）**：
> - **右栏一键折叠/展开与拖拽宽度**：拖拽调宽沿用 `FE-04` 已实现的右栏 `Splitter` 把手（宽度存 `app_settings.right_width`）。
>   新增 `jing.right.collapse` 常驻 World 按钮节点与屏幕右上角折叠 `icon_button`（展开态在“系统”标题与“作业”按钮之间、
>   折叠态位于窗口右上角 `active=true` 带底色显示 `chevron-left`），状态持久化到 `app_settings.right_collapsed`；折叠时
>   `resolve_column_pair_for` 把右栏宽度归零（中栏自动占满宽度），右栏全部子内容隐藏，展开后精确恢复。折叠态禁用右分隔条拖拽。
> - **默认“按作业分组的终端卡片”视图 + `ui::Segmented` 切换**：右栏标题下新增 `ui::Segmented`（“终端卡片”/“实时流”，默认
>   `0` 终端卡片并持久化 `app_settings.system_view_mode`），`system_rect()` 下移至 `panel.y+90` 为分段栏留出空间。
>   - **分组数据（不偷消费模型缓冲）**：绝不调用 `shell_poll` 偷读模型输出；按 `system` 流顺序把 `shell`/`shell · 命令` 作为新组起点、
>     后续 `shell · stdout`/`stderr` 归入该组输出（规范换行、上限 24KB 尾部截断），并用含“结果”的 shell 条目 `parse_shell_display`
>     取得 `job_id`/`exit_code` 与 `jobs_snapshot_`（`ShellJobInfo`）交叉同步完成状态；`jobs_snapshot_` 中未匹配的后台 job 也会补成卡片，
>     最新组排在最上方。每张卡片固定几何公式高度（活跃带输入 156px、完成 120px + 间距 10px），只排视口内可见卡片并支持滚轮滚动与细滚动条。
>   - **卡片内容**：命令标题（宽度截断避让右侧）+ 状态 `Badge`（运行中 `accent`、按退出码 `exit N`（0 neutral / 非零 danger）或 `完成`）
>     + 最新 3 个非空行尾行实时输出预览（圆角浅底预览框内裁剪绘制）；活跃 job 右侧提供“停止”按钮（调 UI 线程安全的
>     `Agent::request_stop_job`，对应新增 World 节点 `jing.terminal.stop.<job_id>`）与 PTY 输入行（`ui::TextField` 绘制，点击聚焦
>     共享 `terminal_edit_`，支持普通文本、IME `apply_text_input`、Backspace/Delete、方向/Home/End、Ctrl+A/C 与草稿暂存，`Enter`
>     调用新增的 `Agent` public 薄包装 `write_shell_input(job_id, text + "\n")`（内部复用 private `shell_input` 逻辑）写入作业 stdin）。
>   - **World 节点（增量新增，不占用 `jing.jobs.stop.<index>` 面板下标 ID）**：`jing.terminal` 容器、`jing.terminal.output.<key>`
>     输出文本节点（`value` 保留尾部最多 16KB 输出）、`jing.terminal.stop.<job_id>` 停止按钮（支持 `invoke`）、
>     `jing.terminal.input.*` 输入框节点；`compute_terminal_card_layouts` 统一供绘制、鼠标点击和 `sync_world` bounds 三方同源。
> - **踩坑修复记录**：折叠状态全局同步最初漏在展开分支立即执行，导致 `world_action` 内紧接着的 `sync_world()` 混用了旧全局宽度把
>   `jing.wish` bounds 停在折叠宽度，改为无条件立即同步 `set_right_panel_collapsed` 后修复；脚本替换 5 处包装函数时漏 `put` 写回内存
>   字典也已修正；输出拼接空行和预览只露一行的问题已改为规范换行+最后 3 个非空行尾行预览。
> - **验证**：增量构建 `libliui_jing` 通过、新增代码零警告。自定义 LAP 用 `shell`（`observe_ms=300` 自动转后台、`stdin:true`）发起
>   真实后台循环 shell 任务实测全过：右栏默认显示终端卡片，找到 `jing.terminal` 容器、`jing.terminal.stop.shell-1` 停止按钮节点与
>   `jing.terminal.output.*` 输出节点（含真实 `bg-tick-*` 流式 stdout）；点击输入行聚焦注入 `hello-pty` 并按 `Return` 后收到真实回显
>   `GOT:hello-pty`（验证 `shell_input` 链路真实生效）；invoke 停止按钮后 job 被停止且停止按钮消失；鼠标点击 `segmented` 在终端卡片与
>   实时流之间双向切换正常；invoke `jing.right.collapse` 折叠后 `jing.wish` 宽度由 `788.8` 增至 `896.0`（达到卡片宽 912 上限），再 invoke
>   展开精确恢复 `788.8`。截图核对尾行 3 行输出、Badge、停止按钮、PTY 输入行和折叠展开按钮视觉协调。单跑 `test_jing_stream.py`、
>   `test_jing_jobs.py`、`test_jing_agency.py`（`LIBLIUI_EXPECT_PNG=1`）均 **rc=0**（坐标微调后复跑 `test_jing_stream.py` 亦 rc=0）。
>   （窄屏自动抽屉式覆盖面板属后续增强，本步骤已完整交付手动一键折叠/展开与拖拽宽度，满足本条验收。）

#### FE-10 模态确认对话框、Toast 轻提示、加载反馈与 Tooltip（已完成，2027-01-01）

- **内容**：
  - 删除会话/删除主机/恢复覆盖确认统一改为 `DialogDesc` 卡片 + 半透明遮罩 + 焦点陷阱
    （Escape 取消、Enter 确认，关闭后焦点还给触发按钮）；
  - 右下角 `Toast` 队列（`draw_toast` 支持 icon 与 error 色，自动计时消失）：用于复制成功、
    备份完成、导出成功、远端断连提醒，不再全部挤底部一行灰字；
  - 模型等待首字节与历史加载用 `Spinner` + 简单 `Skeleton` 占位；上下文窗口占用在会话
    头部用细进度条或 `ProgressRing` 展示；
  - 所有 `icon_button` 增加悬停延时 `Tooltip`（`draw_tooltip`）。
- **增量验证**：LAP 打开删除确认对话框，验证焦点锁定、Escape 关闭不删除、确认才删除；
  单跑 `test_jing_session_delete.py` 与 `test_jing_background_modal.py`（重点相关项）。

> **完成记录（2027-01-01）**：
> - **统一 `DialogDesc` 确认框与焦点陷阱**：`draw_active_confirm_dialog` 用 `ui::DialogDesc` + `draw_dialog` 绘制圆角阴影卡片
>   （半透明 0.45 遮罩，固定外框尺寸纯函数计算）并在底部固定位置用 `draw_tracked_button` 画确认（删除 `danger` 红、恢复 `primary`
>   主题色）和取消按钮，`ok`/`cancel` 矩形纯函数计算且删除会话原 `delete_session_confirm_*_rect` 直接返回它（`jing.session_delete_confirm`
>   World 节点 bounds 完全同源）。删除会话沿用 `delete_session_pending_`（保留原 `jing.session_delete_confirm`/`.ok`/`.cancel` World
>   契约与 `.ok`/`.cancel` invoke 分支——原 `world_action` 分支合并到统一确认/取消函数避免重复）；删除主机和恢复覆盖存于
>   `view_state_.confirm_dialog` 并暴露新 World 节点 `jing.confirm_dialog`/`.ok`/`.cancel`。
>   - **键盘/鼠标与焦点归还**：Tab/Shift+Tab 只在确认和取消两按钮间循环（`confirm_dialog_focus`），其它按键全部拦截不透传背景；
>     鼠标只响应两按钮点击，其余位置拦截。关闭或确认后 `focused_control_id` 恢复为打开时记录的触发按钮 `restore_focus`，
>     `sync_world` 在 `set_button` 和 `add_settings_node` 匹配 `focused_control_id` 时附带 `LIBLIUI_AGENCY_NODE_FOCUSED`，并在确认/取消
>     按钮上按 `confirm_dialog_focus` 设置 `FOCUSED`，使 LAP 可通过 `state.focused` 直接核验焦点陷阱与焦点归还。
>   - **三类接入方式**：删除会话在 `request_delete_archived_session` 初始化焦点陷阱状态；删除主机 `delete_remote_host` 首次调用弹出
>     确认对话框（`perform_delete_remote_host` 执行真实删除，若确认框已开同名时再次调用则视为确认，兼容旧外部二段 invoke 语义），
>     主机删除成功同步弹 Toast；恢复覆盖（`settings_action` 与鼠标点击的全部 `start_recovery_restore` 入口）统一改走
>     `request_recovery_restore` 先弹“确认覆盖恢复”对话框，确认后才执行 `start_recovery_restore`。
> - **右下角 `Toast` 队列**：`view_state_.toasts`（≤3 条），`push_toast` 记录文本/内置图标/error 标志与创建时间，`draw_toast_overlay`
>   在 `draw` 末尾用 `measure_toast`/`draw_toast` 从右下角向上叠放绘制，超过 3.6s 自动清理消失（不拦截鼠标）。已接入会话导出、单条导出、
>   复制代码/复制条目、Git/状态备份完成、离线包导出、删除主机（图标 `check`/`download`/`copy`/`trash` 等）和远端会话断连（`error=true`
>   错误色 + `cloud-off` 图标）等事件点。
> - **加载反馈与上下文进度**：模型回合 `busy_` 且尚无助手正文流条目（等待首字节）时在对话底部显示圆角小卡片，内嵌 `draw_spinner`
>   （随时间推进 phase 旋转）+ 两条 `draw_skeleton` 骨架条（`color=ThemeColor::line` 保证浅色底清晰可见），首字节到达自动消失；会话头部
>   右上角分隔线上方新增 `draw_progress` 细进度条展示上下文窗口占用（有有效 usage 时显示）。`status` 原有文字提示继续保留兼容。
> - **延时 `Tooltip`**：为右栏折叠/展开 `icon_button` 和会话行悬停 `⋯` 图标按钮登记 tooltip 目标，鼠标在同一按钮悬停满 450ms 后在按钮
>   下方（贴底则翻上方）用 `measure_tooltip`/`draw_tooltip` 画出说明气泡，离开或菜单/弹窗打开自动隐藏。
> - **测试脚本健壮性修复（前端布局重构后的脆弱像素依赖）**：`FE-04` 后 `test_jing_recovery.py` 硬编码像素点击 `(100,725)` 等已落空失效、
>   `FE-09` 后 `test_jing_render.py` 测控制流折叠需先切到“实时流”且其依赖的 `status` 文案须保持原值；已将 `test_jing_recovery.py` 改为
>   按 World 节点 `bounds` 中心注入真实鼠标点击并适配恢复覆盖确认框（点恢复 → 确认框 → 点确认），恢复 `status` 工具折叠原文案并为
>   `toggle_entry_at` 增加点击头部行文字右侧空白的槽位兜底，`test_jing_render.py` 在测控制流工具前先切到“实时流”分段。
> - **验证**：增量构建 `libliui_jing` 通过、新增代码零警告。自定义 LAP 实测全过：删除确认框初始 `ok.focused=True`，连续按 Tab 焦点始终在
>   `.ok`/`.cancel` 集合内不逃逸（焦点锁定）；`Escape` 关闭后会话仍在且焦点归还到 `jing.new_chat`（`focused=True`）；重新打开按 `Return`
>   确认会话被真实删除；恢复确认对话框（在 `test_jing_recovery.py` 中确认恢复文件内容成功）与 Toast/Tooltip/首字节骨架截图均人工看图核对正常。
>   方案点名 `tests/jing/test_jing_session_delete.py` **rc=0**、`tests/jing/test_jing_background_modal.py` **rc=0**；修复后的
>   `tests/jing/test_jing_recovery.py`、`tests/jing/test_jing_render.py` 也均 **rc=0**（最终二进制复跑两个点名脚本再次 rc=0）。

#### FE-11 World/LAP/AT-SPI 与布局快照同源收口（已完成，2027-01-01）

- **内容**：在前序步骤稳定后，把仍然散落的 `jing.*` World 节点几何/状态手算代码收口到
  与 `FE-01` 统一布局快照（或 `xun` `sync_xun_world` 对控件面板部分）单一来源输出；
  严格按 `FE-00` 的稳定 ID 清单保留兼容 ID 与命令（必要时保留别名映射），清理冗余的
  World 节点手工拼装代码，消除屏幕矩形与 World 矩形不一致的可能。
- **增量验证**：LAP `observe.snapshot` 核对所有 `FE-00` 清单内的核心 `jing.*` 节点 id、
  坐标框与屏幕绘制一致，外部 action（如 `wish.submit`、`session.new`、`permission.set`、
  `model.set`）全部可正常执行；单跑 `test_jing_agency.py` 与 `test_jing_atspi.py`（有
  AT-SPI 总线时，无则如实记 SKIP）。

> **完成记录（2027-01-01）**：
> - **核心节点几何收口到 `LayoutSnapshot`**：在 `FE-01` 统一快照基础上扩充了 `new_chat`、`fork`、`export_btn`、
>   `archive`、`operations`、`memory`、`settings`、`search_field`、`session_viewport`、`session_anchor`、`status_label`
>   字段；`compute_layout_snapshot` 以纯函数公式（基于 `snap.sidebar`）填充它们，`draw`（左栏新对话、搜索框、会话视口、
>   四个底部导航按钮、顶部 `status` 标签）、`handle_pointer`（对应点击命中区）与 `sync_world`（对应 `set_button`/节点 `bounds`）
>   全部统一读取 `layout.*` 快照字段——绘制、鼠标点击、World bounds 三方严格同一个矩形来源。此前 `FE-10` 屏幕 `status_desc`
>   在折叠右栏时改了避让位置而 `jing.status` World bounds 仍写死 `center.x + center.width - 250` 的不一致已用共享
>   `status_label_rect()` 统一消除。其余核心按钮（模型/权限/桌面控制/发送在 `layout.toolbar`，`wish` 在 `layout.input_field`）
>   在前序步骤已完成快照同源，菜单/审批/确认框/终端卡片行矩形也均由与绘制相同的共享函数输出（`sync_world` 中 89 处使用共享 rect 函数）。
> - **`FE-00` 契约完整核对**：`sync_world` 静态包含 138 个 `jing.*` ID 字面量，完整覆盖 `FE-00` 固定 ID 表、动态前缀族与
>   `test_jing_agency.py` 额外依赖 ID（未删除或改名任何既有兼容 ID；新增的前端组件节点为增量扩展）。新增长效测试脚本
>   `tests/jing/test_jing_contract.py` 自动化核对：常驻核心 ID 存在且 bounds 合法；**鼠标点击各节点 World `bounds` 中心坐标**
>   能够真实驱动屏幕控件（打开模型/权限菜单、聚焦输入框、打开/关闭设置面板、右栏折叠展开）；模型/权限菜单项、5 个设置页签与
>   各页 `FE-00` 子 ID 族齐全；`permission.set`、`model.set`、`session.new`、`wish.submit`、`session.list` 实测生效；19 个对外
>   Agency 命令逐一通过 `command` 调用核对均**不含 `unknown command`**（全部已注册且参数校验契约生效）。
> - **定点验证结果**：增量构建 `libliui_jing` 通过、无新增警告；单跑 `tests/jing/test_jing_contract.py` **rc=0**、
>   `tests/jing/test_jing_agency.py`（`LIBLIUI_EXPECT_PNG=1`）**rc=0**；本机存在运行中的 `org.a11y.Bus` AT-SPI 总线，
>   `tests/jing/test_jing_atspi.py` **实跑非 SKIP**，输出 `Jing AT-SPI World projection test passed`（**rc=0**）。

#### FE-12 视觉验收、滚动性能检查与文档截图更新（前端收尾）（已完成，2027-01-01）

- **内容**：
  - 在真实 KWin Wayland 会话下用 LAP `capture` 出浅色/深色、标准宽窗与窄窗（含右栏自动
    折叠抽屉态）、典型多工具对话的验收截图，对比 `FE-00` 基线；
  - 检查长会话滚动性能：用假数据构造较多条目（含代码块/表格/图片）会话，用 `LAP` 滚动
    与现有 `frame_count`/帧耗时指标确认没有触发每帧全量重排（延续现有 `EntryViewCache`
    按帧测量预算的做法）；
  - 替换/新增更新后的 `docs/images/jing-ui-three-pane.png`（先确认图片尺寸适中），同步
    更新 [`README.md`](../../README.md)、[`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)（界面描述、暗色/主题、三栏可拖、
    卡片式工具过程）和 [`IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md) 中景 UI 的
    现状描述；并在 [`AGENTS.md`](../../AGENTS.md) 简要记录景前端已迁移到的组件基线。
- **增量验证**：按上述截图与节点检查验收；文档更新跑秒级 `python3 scripts/check_docs_links.py`
  与 `git diff --check`（不跑全量 CTest）。

> **完成记录（2027-01-01）**：
> - **真实 KWin Wayland 全套验收截图（LAP `capture` 实拍，已人工看图核对）**：
>   - 浅色标准宽窗（1440×880 逻辑尺寸）典型多工具+Markdown 对话主图：更新为
>     [`docs/images/jing-ui-three-pane.png`](https://github.com/wrz1911/jing/blob/main/docs/images/jing-ui-three-pane.png)（缩至 **1600×947 px、约 235 KiB**，尺寸与体积适中）；
>     新增浅色深色与窄窗折叠两张配套验收图：
>     - [`docs/images/jing-ui-dark.png`](https://github.com/wrz1911/jing/blob/main/docs/images/jing-ui-dark.png)（深色 `jing-dark` 主题标准宽窗，**1440×852 px、约 336 KiB**）；
>     - [`docs/images/jing-ui-narrow-folded.png`](https://github.com/wrz1911/jing/blob/main/docs/images/jing-ui-narrow-folded.png)（窄窗 980×760 下右栏折叠阅读态，缩至 **1100×822 px、约 295 KiB**）；
>     - 验收过程中还拍摄了窄窗未折叠态与纯流式/中间态临时截图核对，均无排版越界。
>   - **与 `FE-00` 基线对比**：左栏的红灰渐变新对话按钮、红圆“新”字/首字圆会话卡、4 行堆叠灰导航已替换为暖朱橙纯色带 `plus` 图标主按钮、
>     `ui::List` 双行圆角选中卡片与 2×2 `ghost` 图标网格；手写灰框输入与胶囊按钮排已替换为 1～8 行自适应圆角 Composer 卡片与
>     `tonal` `menu_button`；纯文字工具/思考行已升级为带状态 `Badge`、代码块头部栏与折叠思考卡片的消息流层级；审批从全屏黑遮罩
>     变为会话内吸底卡片；右栏新增 `segmented` 终端卡片与一键折叠。深色主题各卡片、`menu_button` 与表格配色均正常无浅底残留。
>   - **窄窗折叠态说明**：`FE-09` 交付的是手动一键折叠/展开右栏（已持久化），窄窗截图中的右栏折叠态通过该手动折叠触发；
>     “窗口变窄到阈值时自动抽屉式弹出覆盖层”属于未做的可选增强（避免自动策略覆盖用户手动选择），在此如实记录明确取舍。
> - **长会话滚动性能量化验证（未发生每帧全量重排）**：
>   - 为 `EntryViewCache` 增加无公共 ABI 影响的内部计数器 `doc_rebuild_count`（累计 `add_entry_blocks` 重建次数）和
>     `doc_rebuild_this_frame`，并通过新增 World 诊断节点 `jing.perf`（`value` 为 JSON 字符串，含 `frame_count`、
>     `doc_rebuilds_total`、`last_frame_doc_rebuilds`、`cached_documents`、`entry_count`）暴露给 LAP 读取；
>   - 假模型连续多轮返回含多代码块、GFM 表格和长列表的 Markdown 构造长会话（含思考卡片），实测会话内容滚动最大行程
>     `jing.chat.numeric.max = 11080.2 px`（条目 36 个富文本块）；先滚到顶部预热（初始累计重建 43 次），再注入 **30 步交替滚轮滚动**
>     覆盖内容区，LAP 读取前后 `jing.perf` 指标对比：期间共产生 **331 帧渲染（`frame_count` 增量 331）**，而
>     **累计文档重排（重建）次数增量为 0（`rebuilds_delta=0`，平均每帧 0.000 次，相对每帧全量重排比例 0.0000）**——直接证明滚动过程
>     由 `EntryViewCache` 文档缓存与 `DocumentFlow` 测量缓存支撑，**完全没有触发每帧全量重排**，满足长会话滚动性能要求。
> - **文档与截图同步**：已替换 `docs/images/jing-ui-three-pane.png` 并新增 `jing-ui-dark.png`、`jing-ui-narrow-folded.png`，
>   在 `JING.md` 展示三张图与图注并清理过时的“Light 三栏”文字；`README.md` 景能力段已更新为当前组件化主题与三栏特性并嵌入主截图；
>   `IMPLEMENTATION-STATUS.md` 景 UI 现状已更新；`AGENTS.md` 已写入完整的“景前端组件基线总览”供后续开发遵循。文档变更同步跑
>   `python3 scripts/check_docs_links.py` 与 `git diff --check` 验证零缺失、零空白错误（本步骤不跑全量 CTest）。

---

### 10.7 前端实施的风险与注意事项（提前写清防踩坑）

1. **组件“是零件不是成品”风险**：再次提醒，不要写出 `ui::Dialog d; d.exec()` 这种
   不存在的调用。所有开合、选中项、hover 索引、计时器（toast 超时、tooltip 延时）都由
   宿主 `JingUiViewState` 管理；菜单/按钮/滑块优先复用官方 `behavior_reduce` 与
   `InteractionContext` 算状态，避免再发明第二套鼠标捕获逻辑。
2. **文本测量与高度耦合风险**：对话条目卡片高度始终通过 `DocumentFlow` 在已知内容宽度
   下测量得到；不要在 `xun` 里写一个固定高度的 custom leaf 再去塞一段高度未知的富文本。
   宽度变化（拖分栏/缩放窗口）时先更新 `DocumentFlow` 的可用宽度并重算高度缓存，再排
   外框。
3. **多线程模型回调与 UI 线程边界**：景有后台 Agent 线程与 `enqueue_agent_for` 事件队列。
   前端状态（菜单开合、卡片展开、动画推进）**只能在 UI 主线程修改**；后台模型事件继续
   走现有 `enqueue_agent_for` 投递到主循环消费，不要为了画图方便在绘制回调里直接加锁
   读写后台 Agent 结构体。
4. **视觉改造与 DeepSeek 逻辑改造的冲突隔离**：因为本章排在最后，执行到 `FE` 阶段时
   `main.cpp` 可能已经被前面的 `ARCH-1` 拆分过了。**届时以当时文件结构为准**，`FE`
   各条中的行号（如 `27593`）只是 2026-12-31 定位用的参考，实施时按函数名/结构搜索定位，
   不要把 `FE` 和 `ARCH-1` 在同一轮并行混改导致大面积冲突。
5. **图标名不要硬猜**：内置图标名以 `icon.h`/`core` 图标绘制实现处的名称表为准；内置
   缺发送/盾牌/扳手等图标时，宁可用一个统一的自定义 SVG Path 小图标集（放在景应用层的
   一个 `jing_icons.hpp` 常量头里，用 `libliui/icons/svg.hpp` 或 `Canvas::Path` 绘制），
   也不要随便传一个名字导致图标画成空白或方框。