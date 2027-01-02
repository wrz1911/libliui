# 后台剪贴板模块（libliui_clipboard）

> 状态：可选模块，共享库 `libliui_clipboard`（当前仅共享库，无静态归档）。
> 公开 C ABI 在 `include/libliui/clipboard/clipboard.h`，C++26 封装在
> `include/libliui/clipboard/clipboard.hpp`。

## 1. 职责与边界

`libliui_clipboard` 提供**无窗口、无 Vulkan 依赖**的进程对 Wayland 后台
剪贴板（selection）的通用访问：

- 探测当前连接可用的后台 data-control 后端；
- 读取当前 selection 的文本（UTF-8）或 PNG；
- 写入 selection 并在调用进程退出后由独立持有者继续持有，直到被新的
  selection 替代或显示会话结束。

它**不**负责：同步策略（设备组、版本、过期、上传、加密）、输入法业务格式、
权限界面、内容记录或落盘。模块不读取用户数据以外的内容，也不把内容写入
日志或文件。

当前协议实现：`ext-data-control-v1`（KWin 提供，`wl_seat` 必需）。没有该
协议时探测返回 `backends = 0`，读写返回 `LIBLIUI_RESULT_UNSUPPORTED`，
不会回退到普通 `wl_data_device`。

## 2. 授权与默认关闭

后台访问是敏感能力。模块只提供机制，授权策略由宿主/调用方决定：

- 每次 `libliui_clipboard_read` 必须携带 `LIBLIUI_CLIPBOARD_ACCESS_READ`；
  每次 `libliui_clipboard_own` / `libliui_clipboard_serve` 必须携带
  `LIBLIUI_CLIPBOARD_ACCESS_WRITE`；
- `flags == 0` 或缺位一律返回 `LIBLIUI_RESULT_PERMISSION_DENIED`；
- 模块不弹授权界面、不持久化授权、不自动开启，调用方每次操作显式传入
  其当前授权状态，因此撤销授权就是停止传对应标志；
- 消费者（如输入法）必须默认关闭后台剪贴板功能，首次开启需要用户明确
  确认；这是应用层约束，模块不提供默认开启路径。

## 3. API 摘要

```c
libliui_result libliui_clipboard_probe(
    uint32_t timeout_ms, libliui_clipboard_capabilities *out);
libliui_result libliui_clipboard_read(
    const libliui_clipboard_access *access, libliui_clipboard_item **out_item);
void libliui_clipboard_item_destroy(libliui_clipboard_item *item);
uint32_t libliui_clipboard_item_kind(const libliui_clipboard_item *item);
const uint8_t *libliui_clipboard_item_data(const libliui_clipboard_item *item);
uint32_t libliui_clipboard_item_size(const libliui_clipboard_item *item);
libliui_result libliui_clipboard_own(
    const libliui_clipboard_access *access, uint32_t kind,
    const uint8_t *data, uint32_t size);
libliui_result libliui_clipboard_serve(
    const libliui_clipboard_access *access, uint32_t kind,
    const uint8_t *data, uint32_t size);
```

- `libliui_clipboard_access` 第一字段必须是 `struct_size`，`flags` 为访问位，
  `timeout_ms` 缺省 3000，其余 0 表示模块默认上限。
- `libliui_clipboard_read` 成功时 `*out_item` 一定非空；没有可识别内容时
  `kind == LIBLIUI_CLIPBOARD_KIND_EMPTY`。PNG 优先于文本。
- 读取文本只接受合法 UTF-8；空文本视为 `EMPTY`。
- PNG 只做结构校验（签名、IHDR、chunk 边界、IEND、字节和像素上限），
  **不解码**；需要解码时调用方使用 `libliui_image`。
- `libliui_clipboard_own` 在后台 fork 出持有者（双 fork，调用方不会留下
  僵尸子进程），返回 `OK` 表示 selection 已在合成器设置；**必须在单线程
  辅助进程中调用**（内部 fork）。`libliui_clipboard_serve` 不 fork，由调用方
  自行启动独立进程并阻塞持有。
- `libliui_clipboard_probe` 在没有可连接显示服务器时返回
  `LIBLIUI_RESULT_PLATFORM`；协议存在但没有 seat 或缺少管理器时读写返回
  `UNSUPPORTED`。

### 错误结果

| 结果 | 含义 |
|---|---|
| `OK` | 成功 |
| `INVALID_ARGUMENT` | 参数/结构尺寸/内容校验失败 |
| `PERMISSION_DENIED` | 未提供所需访问授权 |
| `LIMIT_EXCEEDED` | 超过文本/图片字节或像素上限 |
| `UNSUPPORTED` | 缺少 `ext-data-control-v1` 或 seat |
| `TIMEOUT` | 等待合成器/持有者就绪超时 |
| `PLATFORM` | 显示连接失败或合成器行为异常 |
| `INVALID_STATE` | selection 中的内容全部无效 |

## 4. selection 生命周期

1. `own()` / `serve()` 设置 selection 后，持有者持续响应数据请求，直到：
   - 另一个客户端设置新的 selection（持有者收到取消事件并退出）；
   - 显示会话结束或持有者所在进程被杀。
2. 调用方进程退出不影响已经启动的持有者（`own()`）。
3. 协议不提供 selection 的来源标识，模块**不识别自身写入**；消费者若需要
   “跳过自己写入”的语义，应按自己的最近写入内容摘要（如 SHA-256）比较后跳过。
4. 同一时间只支持一个普通 selection；主选区（primary）不在当前范围内。

## 5. 测试

- `clipboard.logic`：参数、授权拒绝、内容校验（UTF-8、PNG 结构、上限、
  结构化错误码），不连接真实显示；
- `clipboard.abi_symbols` / `clipboard.abi_headers`：C ABI 符号与头快照门禁；
- 真实协议集成（KWin 下读写文本/PNG、自身跳过、selection 生命周期、协议
  缺失）需要支持 `ext-data-control-v1` 的合成器，在部署环境或桌面会话中
  验证；模块会在没有协议时明确返回 `UNSUPPORTED`。

## 6. 消费者示例

输入法剪贴板辅助进程可以仅链接 `libliui_clipboard`（不链接
`libliui_core`/Vulkan）：启动后以 `own()` 写入文本或 PNG；读取时以 `read()`
读取并交给上层做同步/去重。默认关闭与授权确认保留在输入法应用设置中。
