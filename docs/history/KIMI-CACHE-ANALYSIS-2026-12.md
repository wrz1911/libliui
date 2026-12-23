# Kimi 前缀缓存计费分析与景的请求策略（2026-12）

本文记录 Kimi/Moonshot API 上下文缓存的规则、景当前请求前缀的结构、已做的
命中率优化和仍然存在的边界。官方来源：

- [上下文缓存最佳实践](https://platform.kimi.com/docs/guide/context-caching.md)
- [Chat Completions API — 上下文缓存（Cache Write）](https://platform.kimi.com/docs/api/chat.md)
- [模型推理定价](https://platform.kimi.com/docs/pricing/chat.md)

## 1. 官方规则

- 缓存按**请求前缀**匹配；前缀任何一处变化，该位置之后的内容都不能复用。
- 稳定的 system prompt、工具定义、参考资料/代码库应放在请求前部；用户问题、
  工具结果、任务状态等每轮变化内容应放在后部；同一会话中固定内容的顺序和
  文本必须完全一致。
- `kimi-k3.1-pro`、`kimi-k3` 支持 Cache Write；Chat Completions 通过顶层
  `prompt_cache_options` 设置 `{"mode":"implicit","ttl":"5m"|"1h"}`，不传默认
  `5m`，不支持显式断点（`prompt_cache_breakpoint` 会被拒绝）。
- TTL 写入时锁定：5m 与 1h 是两个不互通的缓存；同一前缀在有效期内命中后
  按原 TTL 免费续期；要切换 TTL 需等旧条目完全过期。缓存按组织隔离，不支持
  手动清除，按块存储，不足一整块的尾部无法写入缓存。
- Chat Completions 的用量字段：
  - `usage.prompt_tokens` 是总输入；
  - `usage.prompt_tokens_details.cached_tokens` 是缓存读取；
  - `usage.prompt_tokens_details.cache_write_tokens` 是缓存写入；
  - 三者中的缓存读取、缓存写入、未缓存输入互斥，合计等于总输入；
  - 流式请求需 `stream_options.include_usage=true`，完整 usage 在最后一个
    chunk。
- 以 `kimi-k3.1-pro` 为例（每 1M tokens，官方页面口径）：
  - 未命中输入 ¥13；
  - 5m 缓存写入 ¥13；
  - 1h 缓存写入 ¥26；
  - 缓存命中 ¥1.3（未命中价的 1/10）。
  
  1h 相比 5m 多付一次 ¥13/M 写入费；每次命中节省 ¥11.7/M。按官方算例，
  同一前缀在 1 小时内命中 2 次，1h 才比 5m 净划算（命中 1 次仍多付）。

## 2. 景当前请求的结构

景的每次模型请求大致是：

1. 静态 system prompt（含启动时固定的环境/工作区/备份说明）；
2. 静态工具定义（基础工具 + 会话启用时的动态工具，顺序稳定）；
3. 会话历史（user / assistant / tool，追加写入，不重写已存在消息）；
4. 尾部的会话目标状态和实时状态（当前时间、上下文用量、待办）。

当前实现刻意把第 4 项放在历史之后，避免时间等每步变化的内容出现在前缀里；
历史不重写，工具定义在会话内稳定；上下文截断使用低水位起点，避免频繁改变
请求开头。

## 3. 本次优化

- Kimi K3 请求发送
  `prompt_cache_options: {"mode":"implicit","ttl":"1h"}`；默认 1h 面向交互式
  会话的人类停顿，`JING_KIMI_CACHE_TTL=5m` 可切回更便宜的连续调用档。
  K2 等不支持 Cache Write 的模型不发送该字段。
- 压缩摘要请求复用 system prompt、工具定义和较早历史前缀，并带相同的缓存
  TTL；Kimi 摘要请求开启 usage 返回。
- Kimi 流式回复保留 `reasoning_content` 到助手历史，符合 K3 Preserved
  Thinking 的多轮要求，并保证下一轮请求前缀与上一轮完整助手消息一致；切换
  到非 Kimi provider 时只在请求副本中移除该字段，避免把 Kimi 推理内容发给
  DeepSeek。
- usage 事件归一化 `cache_write_prompt_tokens`；界面统计显示缓存命中与缓存
  写入 token，而不是只显示命中。
- 测试覆盖：Kimi 请求带 `prompt_cache_options`、TTL 在轮次间稳定、system /
  用户前缀与工具定义稳定、Kimi 助手 reasoning_content 保留、Batch usage
  汇总。测试仍使用假模型/本地假服务，未用真实 Kimi key 做端到端计费验证。

## 4. 仍有缓存失效的边界

- 上下文压缩或截断会改变历史开头，之后的缓存前缀必然失效；压缩完成后新的
  system+摘要前缀会重新写入缓存。
- 每个请求尾部的当前时间、上下文用量、待办等动态状态不进入历史，因此每次
  都是未缓存输入；这是为了避免更严重的前缀失效。
- Kimi 按块存储，尾部不足一块的部分仍按未命中计费；景无法控制服务端块边界。
- 同一前缀从 5m 切到 1h 前需要等待旧条目过期；TTL 一旦写入无法就地改写。
- Batch API 并发执行，缓存命中是 best-effort；Batch 的 60% 折扣与缓存字段
  已汇总，但未做真实账单对账。

## 5. 建议的使用方式

- 连续工具调用、间隔稳定小于 5 分钟：`JING_KIMI_CACHE_TTL=5m`。
- 人工停顿可能超过 5 分钟、但一小时内还会继续同一会话：保持默认 `1h`，并
  确保同一会话中 system prompt、工具定义和已有历史不变。
- 不要在 system prompt 或历史前缀中插入时间戳、随机 ID 或每轮变化的配置；
  需要动态信息时放在尾部状态或工具结果。
