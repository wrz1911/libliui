# 功能待改善清单（当前暂缓项）

> 状态：当前只保留经用户确认**暂缓、不主动推进**的事项（2027-01-01 精简整理）。
> IMP-01..63 的优先项与 Review 待办均已闭合，完整盘点、验收命令、提交 hash 与
> 原始 IMP-49 记录已归档到 [`history/IMPROVEMENTS.md`](history/IMPROVEMENTS.md)；
> 2026-12-22 的最初工单快照在
> [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
> 本页不是契约；现行契约见 [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)、
> [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)、[`ABI-POLICY.md`](ABI-POLICY.md) 与
> [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)。新增需求按
> [`ARCHITECTURE.md`](ARCHITECTURE.md) 由真实使用驱动进入，未定方向见
> [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)。

以下事项经评估**暂缓、不主动推进**，出现真实需求或作者明确开启后再做：

- [ ] **IMP-30（暂缓，原 P2）真实 KWin/EIS 验收脚本化**
  - 旧工单位置：[`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
  - 已归档：mock portal + libeis fixture 与 `desktop.portal_eis` 自动化已完成
    （B-769，提交 `33b1ff7`），覆盖 pointer/button/keyboard/UTF-8 text/touch
    注入和 EIS ready/mapping 校验。
  - 复核（2026-12-23）：`tests/desktop/test_desktop_portal.py` 的 eis 模式与
    `test_desktop_eis_fixture.cpp` 仍只提供 mock/fixture 自动化；`scripts/`
    中没有真实 KWin portal 授权后的半自动 smoke 脚本。本条仍成立。
  - 剩余：真实 KWin portal 授权后的半自动 smoke（操作员确认 portal 对话框后
    自动捕获/注入/收集诊断）；不进入 CI，失败时输出诊断，文档写清前置条件
    和命令。

- [ ] **IMP-31（暂缓，原 P2）libliui_image：JPEG/WebP/GIF**
  - 状态：**当前暂缓/不承诺**，保持 PNG-only；只有出现真实消费需求时才按
    格式增加，不提前建设多格式解码（B-771）。
  - 复核（2026-12-23）：`src/image/image.cpp` 仍只有 PNG 解码路径，
    `tests/image` 也只覆盖 PNG；暂缓状态未变。
  - 验收：至少 JPEG/WebP 解码（含错误处理、颜色空间、尺寸限制），按需补
    编码；测试、ABI/索引/文档；不引入非必要依赖。

- [ ] **IMP-45（暂缓，原 P1，真实输入验证）IME 高级状态端到端验收**
  - text-input-v3 的 content purpose/hint、`text_change_cause`，以及 v2 的
    action/language/preedit hint 已有实现；当前 KWin 手测只确认基础回归、
    字段切换和 preedit 范围。cause、action/language、available actions 与
    OSK/输入面板仍只是“代码已接入”，不能写成实机已验证。
  - 复核（2026-12-23）：`src/core/detail/wl/input.cpp`、`src/core/window.cpp`
    仍保留上述发送与事件路径，`tests/core/test_input_wayland.cpp`、
    `tests/ui/test_text_edit.cpp` 覆盖的是注入/公共状态，不涉及真实合成器
    + IME 链路；`docs/INPUT-STATE.md` 仍逐项标注“只实现，未实际测试/
    未验证”。本条仍成立；serial 完整同步、大选区与多 seat 属同一 P2 边界，
    不另立条目。
  - 下一步：准备可重复的输入法/OSK 前置条件与操作脚本，保存事件序列和
    实际合成器/IME 环境；无法触发的能力明确记录环境限制，不伪造通过。
  - 参照：[`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md) 与
    [`history/IME-RESEARCH.md`](history/IME-RESEARCH.md) §9。

- **IMP-48（已并入 IMP-53）** 颜色/位图字形的轮廓/纹理替代路径。

- [ ] **IMP-49（暂缓，极窄剩余尾巴）非 DeepSeek 自定义外部 `media_encoder` 端点图片联调**
  - IMP-49 主体早已闭合（2027-01-01 `DS-C1`）：图片输入已默认按模型目录 `input_modalities` 自动开启，
    DeepSeek 官方视觉（内联 base64 与 Files API `file_id`）在真实模型与目标机 `note` 均实测通过。
    完整验收记录见 [`history/IMPROVEMENTS.md`](history/IMPROVEMENTS.md) 与 [`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)。
  - 本条仅保留尚未验证的极窄尾巴：非 DeepSeek 的自定义 OpenAI-compatible provider 若注入外部
    `media_encoder`，在无真实消费者前不预先联调，也不把未验证外部端点写成默认支持。

## 已评估、当前不做 / 已被新实现取代（历史评估存档）

- **IMP-41（P2）Path 布尔运算/变形**：B-781 评估为当前不做；Canvas 仿射
  变换、Path 现有构造/填充规则/bounds/contains 和 Text outline 已覆盖现有
  需求，无真实布尔或 morph 消费者。重新评估触发条件与完整理由见
  [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)
  和 [`history/CANVAS-ROADMAP.md`](history/CANVAS-ROADMAP.md)。
- **IMP-42（P2）World 多 Session 写并发控制**：原 B-782「当前不做、需求出现前不增加 `expected_seq`」
  的评估**已被 R11 落地超越（2027-01-01）**：多自动化客户端并发写同一 World 已由 LAP 0.2 **写租约
  （`lease_token`）+ 可选 `expected_seq` 乐观并发**解决（非租约持有者写返回 `-32003`、`expected_seq` 不符返回
  `-32009` 且零副作用，见 [`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)）。
  本条不再作为「不做 `expected_seq`」的依据；尚未实现的跨多字段「World 多 Session 写事务」原子批接口
  仍按真实需求驱动（当前无消费者）。历史评估原件见
  [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。

## 未来方向（当前不承诺，不与当前待办混排）

- **原生视频/音频多模态**：当前不做、不承诺；图片输入闭环已由 B-790 与 DS-C1 完成（RPC 文件/artifact、
  按 `input_modalities` 自动开启与真实模型实测），视频抽帧、音频降采样、DMA-BUF 与真实模型默认能力
  仍不伪报；见 [`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)；
- **IMP-38（桌面音频捕获源）**：与原生多模态同批评估，当前不做、不承诺；
- MCP 客户端以后再做；MCP server / 跨平台 / X11 / 旧 GUI 框架已明确不做；
- 景默认加密、法律告知/数据主体请求/删除工具按 B-445 不重新列为待办；
- 运行期授权 UI 推广到全部参考应用需另行决定（当前最小入口在 Notepad/景）。

完整原始验收文字、逐项 B 编号、提交 hash、验证命令和已完成的
IMP-01..43 记录见
[`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
