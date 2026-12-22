# 功能待改善清单（当前剩余）

> 状态：活跃工作清单（2026-12-22 创建，2026-12-23 整理）。它不是契约、
> 不是路线图，也不改变 README/PRINCIPLES 的定位。每项可以独立成一个
> B-xxx 轮次与提交；完成一项后同步更新 `IMPLEMENTATION-STATUS.md`、
> `DECISIONS.md` 和本页。
>
> **2026-12-23 整理**：2026-12-22 的原始工单完整内容和历史记录已归档到
> [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
> 归档包含 IMP-01..11、13..15、17..28、32..40、43 的已完成记录，以及
> IMP-41/42 的评估结论；这里不再重复已完成条目。当前待办、未来方向和
> 对应的历史链接仍保留如下。

## 当前待办

- [ ] **IMP-12（P1，剩余项）Markdown P1 扩展**
  - 已归档：P0（CommonMark + GFM 核心）与 IMP-43 输入编辑辅助已完成
    （B-758，提交 `653662a`），详见
    [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
  - 剩余：inline code 底色/圆角、脚注/admonition（按需开启 md4c 扩展）、
    专门表格布局、真实图片渲染。当前不阻塞现有 Markdown 使用，按真实消费
    需求决定是否继续；若继续，补外观/布局测试并同步 XUN/Document 文档。

- [ ] **IMP-16（P2）远端 fs_watch / process_* 边界**
  - 现状：远端模式不支持 `fs_watch`（本机 inotify 机制），`process_*` 只观测
    本机。B-770 已把远端 `process_*` 改为明确拒绝（fail-closed），并给
    `fs_watch` 错误补充 `fs_list`/`fs_stat`/远端 shell 替代提示。
  - 剩余：决定是否实现 unixd 侧 inotify/轮询事件和远端进程观测；若不实现，
    保持工具描述/文档与错误一致并给出替代；若实现，补 unixd 协议与回归测试。

- [ ] **IMP-30（P2）真实 KWin/EIS 验收脚本化**
  - 旧工单位置：[`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
  - 已归档：mock portal + libeis fixture 与 `desktop.portal_eis` 自动化已完成
    （B-769，提交 `33b1ff7`），覆盖 pointer/button/keyboard/UTF-8 text/touch
    注入和 EIS ready/mapping 校验。
  - 剩余：真实 KWin portal 授权后的半自动 smoke（操作员确认 portal 对话框后
    自动捕获/注入/收集诊断）；不进入 CI，失败时输出诊断，文档写清前置条件
    和命令。

- [ ] **IMP-31（P2）libliui_image：JPEG/WebP/GIF**
  - 状态：**当前暂缓/不承诺**，保持 PNG-only；只有出现真实消费需求时才按
    格式增加，不提前建设多格式解码（B-771）。
  - 验收：至少 JPEG/WebP 解码（含错误处理、颜色空间、尺寸限制），按需补
    编码；测试、ABI/索引/文档；不引入非必要依赖。

## 已评估、当前不做（已归档）

- **IMP-41（P2）Path 布尔运算/变形**：B-781 评估为当前不做；Canvas 仿射
  变换、Path 现有构造/填充规则/bounds/contains 和 Text outline 已覆盖现有
  需求，无真实布尔或 morph 消费者。重新评估触发条件与完整理由见
  [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)
  和 [`CANVAS-ROADMAP.md`](CANVAS-ROADMAP.md)。
- **IMP-42（P2）World 多 Session 写事务/乐观并发**：B-782 评估为当前不做；
  一个 World 单一所有者，同一 server 的 Session 串行处理，`seq` 用于顺序与
  过期判断；多写者事务/冲突拒绝需求出现前不增加 `expected_seq`。理由见
  [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)
  和 [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md) §8。

## 未来方向（当前不承诺，不与当前待办混排）

- **原生多模态（视觉/视频/音频接入）**：当前不做、不承诺；产品范围与
  验证方式留到未来原生多模态实现时一起决定；见 [`MULTIMODAL.md`](MULTIMODAL.md)；
- **IMP-29（DMA-BUF 捕获/传输）**：与原生多模态同批评估，当前不做、不承诺；
- **IMP-38（桌面音频捕获源）**：与原生多模态同批评估，当前不做、不承诺；
- MCP 客户端以后再做；MCP server / 跨平台 / X11 / 旧 GUI 框架已明确不做；
- 景默认加密、法律告知/数据主体请求/删除工具按 B-445 不重新列为待办；
- 运行期授权 UI 推广到全部参考应用需另行决定（当前最小入口在 Notepad/景）。

完整原始验收文字、逐项 B 编号、提交 hash、验证命令和已完成的
IMP-01..43 记录见
[`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
