# 功能待改善清单（当前剩余）

> 状态：活跃工作清单（2026-12-22 创建，2026-12-23 功能盘点与实测复核）。它不是契约、
> 不是路线图，也不改变 README/PRINCIPLES 的定位。每项可以独立成一个
> B-xxx 轮次与提交；完成一项后同步更新 `IMPLEMENTATION-STATUS.md`、
> `DECISIONS.md` 和本页。
>
> **2026-12-23 整理**：2026-12-22 的原始工单完整内容和历史记录已归档到
> [`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
> 归档包含 IMP-01..11、13..15、17..28、32..40、43 的已完成记录，以及
> IMP-41/42 的评估结论；IMP-44 的多动作验收修复（B-783）和 IMP-12 的
> P1 完成记录（B-784..786）、IMP-16 的远端能力（B-787）、IMP-46/47 的
> journal/构建修复（B-788/B-789）也已追加到该归档。
> 这里不再重复已完成条目。
> 当前待办、未来方向和对应的历史链接仍保留如下。
>
> **2026-12-23 复核**：按最新代码、测试与文档重新核对后，IMP-30、IMP-31、
> IMP-45 三项事实未变，均继续保留；另按本轮盘点新增 IMP-48、IMP-49 两项。
> 本轮 `ctest --preset jing-release -j 4`（无 Wayland 会话）为 116 通过、
> 53 按机制 Skipped、0 失败（退出码 0）；有 Wayland 会话的既有完整基线为
> 168/169，唯一失败仍是外部环境项 `core.primary_selection`。

## 当前待办

- [ ] **IMP-30（P2）真实 KWin/EIS 验收脚本化**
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

- [ ] **IMP-31（P2）libliui_image：JPEG/WebP/GIF**
  - 状态：**当前暂缓/不承诺**，保持 PNG-only；只有出现真实消费需求时才按
    格式增加，不提前建设多格式解码（B-771）。
  - 复核（2026-12-23）：`src/image/image.cpp` 仍只有 PNG 解码路径，
    `tests/image` 也只覆盖 PNG；暂缓状态未变。
  - 验收：至少 JPEG/WebP 解码（含错误处理、颜色空间、尺寸限制），按需补
    编码；测试、ABI/索引/文档；不引入非必要依赖。

- [ ] **IMP-45（P1，真实输入验证）IME 高级状态端到端验收**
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

- [ ] **IMP-48（P2）颜色/位图字形的轮廓/纹理替代路径**（2026-12-23 盘点新增）
  - 现状：`libliui_core_text_outline`/`Text::outline` 对颜色/位图字形返回
    UNSUPPORTED，`outline_supported`（B-759）只提供查询与 `text_draw`
    回退；`docs/LLM-LEXICON.md` §6 仍将其列为“尚未实现，不要对模型承诺”，
    `docs/CANVAS-ROADMAP.md` P3 将真实轮廓/纹理替代列为未完成项。
  - 下一步：在出现真实消费场景（缩放/描边/矢量导出）时，为颜色/位图字形
    提供位图轮廓近似或纹理绘制路径，并保持 `outline_supported`、轮廓、
    绘制与文档一致；不提前扩大 ABI，不做位图字形的假矢量轮廓。
  - 来源：[`CANVAS-ROADMAP.md`](CANVAS-ROADMAP.md) P3、
    [`LLM-LEXICON.md`](LLM-LEXICON.md) §6。

- [ ] **IMP-49（P2，真实模型验证）景图片输入的真实第三方视觉模型端到端验证**（2026-12-23 盘点新增）
  - 现状：B-790 已实现图片输入闭环（RPC/artifact/`run_turn_with_media`/
    `image_url` adapter）并有可控模型回归，但真实第三方视觉模型未调用，
    `JING_MODEL_IMAGE=1` 的 provider 兼容性与计费汇总只在本地假服务验证。
  - 下一步：在真实 API key 环境以单图请求验证 PNG/JPEG/WebP 编码、
    provider 错误路径与 usage 计费合并；验证通过前不把能力报告中的相关
    modalities/implementation 标为 true，也不写成默认支持。
  - 来源：[`MULTIMODAL.md`](MULTIMODAL.md)、B-790 记录。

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

- **原生视频/音频多模态**：当前不做、不承诺；图片输入闭环已由 B-790 完成
  （RPC 文件/artifact、provider adapter、错误与纯文本兼容测试），视频抽帧、
  音频降采样、DMA-BUF 与真实模型默认能力仍不伪报；见
  [`MULTIMODAL.md`](MULTIMODAL.md)；
- **IMP-29（DMA-BUF 捕获/传输）**：与原生多模态同批评估，当前不做、不承诺；
- **IMP-38（桌面音频捕获源）**：与原生多模态同批评估，当前不做、不承诺；
- MCP 客户端以后再做；MCP server / 跨平台 / X11 / 旧 GUI 框架已明确不做；
- 景默认加密、法律告知/数据主体请求/删除工具按 B-445 不重新列为待办；
- 运行期授权 UI 推广到全部参考应用需另行决定（当前最小入口在 Notepad/景）。

完整原始验收文字、逐项 B 编号、提交 hash、验证命令和已完成的
IMP-01..43 记录见
[`history/IMPROVEMENTS-2026-12-22.md`](history/IMPROVEMENTS-2026-12-22.md)。
