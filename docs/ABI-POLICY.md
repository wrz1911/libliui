# ABI 策略（实验期 · 零兼容直接重构）

> 状态：**实验性，当前生效契约**（最近修订：2027-01-02，统一此前「只能追加」与「允许重排」并存的矛盾表述）。
> 作者（wrz）于 2026-12-20 推翻 B-465 的 v0.1 ABI 冻结（认定过早冻结是错误决策），
> 并于 2027-01-01～2027-01-02 进一步明确**实验期零兼容包袱**与 **AI First** 根定位。
> 本文与 [PRINCIPLES](PRINCIPLES.md)「工程公理」、[DEVELOPMENT](ARCHITECTURE.md)、
> [TESTING](TESTING.md) 保持一致；历史冻结审计与旧维护清单见
> [history/ABI-COMPATIBILITY-AUDIT.md](history/ABI-COMPATIBILITY-AUDIT.md) 与
> [history/MAINTENANCE.md](history/MAINTENANCE.md)，仅作考古材料。

## 0. 为什么有 ABI 政策：为了 Agent 正确性，不是为了冻结

在 libliui，ABI 政策、快照测试和版本检查**不是为了把接口锁死、保护旧二进制永久可用**。
它们的唯一目的是**维护使用者和维护者（尤其是 LLM / Agent）的正确性**：

- **不让 Agent 费脑子猜、不浪费算力**：接口变更后如果还要兼容旧分支、旧 shim、旧布局回退，
  Agent 读代码时会面对多套互相矛盾的逻辑路径，花大量 token 猜「现在到底走哪条路」。直接改成唯一的新形态，
  代码路径单一、真值唯一，Agent 不用猜。
- **把静默内存错位变成显式报错**：如果改了 C 结构体布局或函数签名却不重编所有调用方、不升 `SOVERSION`，
  动态链接器照样能加载 `.so`，但调用方会按旧偏移读错字段——产生随机、诡异、极难复现的静默 bug。
  升 `SOVERSION` + 全仓重编 + ABI 快照比对，能把这种「静默错位」变成**立刻可见的 SONAME 不匹配、
  链接错误或测试失败**。
- **提供容易复现问题的环境**：所有机器、所有新构建面对的是同一套头文件、同一种结构体布局、
  同一个协议版本，不存在「这台机器是旧布局、那台机器是新布局」的环境分叉。

一句话：**接口随便按最合适的架构改，但改完必须让所有边界显式对齐，绝不留下需要猜测的暗坑。**

因此本文说的「ABI 相容性」指的是**公共契约相容性**——人与 LLM 只依据当前公开头、文档、
[LLM-API-INDEX](LLM-API-INDEX.md)、契约与示例，能够编译、链接、运行并通过测试；
它**不是**「旧二进制不重编也能继续跑」的承诺。`0.1.0` 是实验性基线，不构成兼容承诺。

## 1. 公共二进制边界是 C ABI，C++26 封装是源码级 API

> **实现和主要调用方式是 C++26；公共二进制边界是 C ABI；C++26 封装是源码级 API。**

- Linux 使用 Itanium C++ ABI，C++ 标准库类型、内联代码与编译器版本都会影响二进制稳定性，
  因此 `include/libliui/**/*.h` 的纯 C 接口才是跨动态库边界的公共 ABI；
- `include/libliui/**/*.hpp` 是 C++26 封装（RAII、`std::expected` 等），属于**源码级 API**：
  改 `.h` 时同步改 `.hpp`，仓库内调用方随全仓重编一起更新，不承诺旧 `.hpp` 源码不改即兼容；
- 公共 C 头不得暴露 Wayland、Vulkan、systemd 或编译器专属类型，必须同时能被 **C11** 与 **C++26** 编译；
- 适用范围包括 `libliui_core`、`libliui_ui`、`libliui_agency`、`libliui_agency_host` 及所有公开可选模块。

## 2. 实验期变更规则：允许直接破坏性重构

架构遇到较大问题时，**直接用最合适的方式重构**，不打兼容补丁、不做旧布局兼容层：

- **允许**：删除、重命名、修改类型、重排字段、改变字段语义、修改函数签名、删除导出符号；
- **`struct_size` 与追加字段是「默认首选风格」，不是硬禁令**：
  - 新增独立可选参数/字段时，优先放进带 `uint32_t struct_size` 的描述结构末尾（通常配 0 值默认语义），
    这样改动局部、调用点清晰；
  - 但当架构调整需要重排字段、改类型或改变既有字段语义时，**直接改**，不必为了「只能追加」硬塞别扭字段；
  - 若函数保留 `struct_size` 字段，实现应按传入的 `struct_size` 安全读取（或明确校验最小尺寸），
    但这属于健壮的接口工程习惯，**不代表承诺旧二进制无需重编**。
- **零兼容铁律（当前实验期硬约束）**：
  1. **不留旧符号 shim / 旧包装函数**：旧符号直接删，所有调用方改成调新接口；
  2. **不留双协议栈 / 双解析路径**：协议升级直接换协议版本串，在 `hello` 强校验协议版本与能力位/features，
     不符明确报错拒绝，不静默降级协商；
  3. **不写旧数据库迁移 / 补列代码**：存储表结构变更直接递增 `session_schema_version`（主库）或
     `archive_schema_version`（归档库）并删旧库重建（详见下文 §6），不写 `ALTER TABLE` 补列历史链。

> 本节的「零兼容」针对的是**代码中的旧形式包袱**（shim、双栈、SQL 迁移），
> **不**放松运行时数据不变量（如 `tool_calls` 配对、事务原子性、崩溃恢复），两者不可混为一谈。

## 3. SOVERSION 铁律：只升单库，绝不改 `project(VERSION)` major

`CMakeLists.txt` 第 3 行当前为 `project(libliui VERSION 0.1.0 LANGUAGES C CXX)`，因此 `PROJECT_VERSION_MAJOR = 0`。

- 大多数公共库在 `CMakeLists.txt` 中写 `SOVERSION ${PROJECT_VERSION_MAJOR}`（这是 CMake 变量引用，当前展开为 **0**）；
- **严禁通过修改 `project(VERSION)` 的 major 来升版本**——那会把所有跟随 `PROJECT_VERSION_MAJOR` 的库
  一次性全部改掉 SONAME（几十个库同时从 `.so.0` 跳到 `.so.1`），造成大面积无辜 ABI 变动；
- **正确做法**：哪个库发生了破坏性的 C ABI 变更（删/改导出函数签名、改公共结构体布局、改导出 C 枚举数值语义等），
  就**只把该库自身 target 的 `SOVERSION` 属性递增 1**（在 `CMakeLists.txt` 该 target 处直接写数字，如 `SOVERSION 1`）。

### 当前公共库 SOVERSION 速查（2027-01-02 核准 `CMakeLists.txt`）

| `SOVERSION` | 库 target |
|---|---|
| `2`（破坏性 C ABI 升至 2） | `libliui_agency`（0.3 批次：result 回调尾部新增 `char **out_error_message`、新增 `libliui_agency_world_set_error_message`） |
| `1`（已从 0 单独升过） | `libliui_agency_host`、`libliui_net`、`libliui_unix` |
| `0`（跟随 `PROJECT_VERSION_MAJOR`） | `libliui_core`、`libliui_ui`、`libliui_agency_atspi`、`libliui_ui_agency`、`libliui_canvas_agency` 以及 image、icons、desktop、tray、media_*、ui_calendar、ui_file_picker 等其余公共库 |

注意：这些库的 `SONAME` 文件名形如 `liblibliui_<name>.so.<N>`（CMake target 名 `libliui_xxx` 本身已带 `libliui_` 前缀，
加上 CMake 默认 `lib` 前缀后呈双 `lib`）。改 `SOVERSION` 后，链接它的仓库内其它 `.so` 与可执行文件必须一起重编，
否则会因找不到旧 SONAME 或混用新旧头布局而出错。

### IPC 协议当前版本（同样强校验、零旧栈）

- 本地能力服务协议（`libliui-unixd`）：**`libliui-unix/0.2`**——32 字节定长小端二进制帧头（magic `JUN2`）
  + JSON 控制体 + 裸 payload（去 base64），支持 `mux` / `raw_payload` / `resume`；0.1 NDJSON 明确拒绝。
- 代理与世界协议（Agency / LAP）：**`libliui-agency/0.3`**——支持 `push` / `lease` / `diff` / `blob_chunk` features；
  `hello` 强校验协议串与声明 features，0.2、0.1 或未知 feature 返回 `-32602`，不留旧版解析路径。

## 4. 保留的 ABI 方法论：快照、验证、索引、变更说明

取消冻结不等于取消可观察性。以下方法全部保留并作为测试门禁，因为它们正是「让变化显式、防静默错位」的工具：

- **快照**：公共导出符号清单（`tests/**/expected_*_abi.txt`）与公共头布局快照
  （`tests/**/expected_*_abi_headers.txt`，含结构体大小、对齐、字段类型与偏移）；
- **验证**：公共 C 头 C11 / C++26 双编译、共享/静态构建、安装消费者 smoke、ASan/UBSan 测试；
- **索引**：[LLM-API-INDEX](LLM-API-INDEX.md)（自动生成，勿手改）、[LLM-LEXICON](LLM-LEXICON.md)、契约文档；
- **变更说明**：有意改变公共接口时，同步更新契约文档、示例与测试，并在 commit message 及相关契约文档中
  写明**改了什么、为什么改、调用方如何同步改**。
  - 注意用词：这里的「变更说明」是**文档与提交记录说明**，**不是**数据库迁移脚本、SQL `ALTER` 或旧代码兼容层。

## 5. 公共 C ABI 变更标准操作步骤（Agent 照着做即可）

1. **同步改三处代码**：公共头 `include/libliui/<surface>/*.h`、对应 C++ 封装 `*.hpp`、实现文件；
   若是导出符号或可见性调整，同时检查 `src/<mod>/*.map` 与 `visibility("default")`
   （CMake `-fvisibility=hidden` 下内部符号即使在 `.map` 写通配也不会导出）。
2. **升对应库 SOVERSION**：仅修改发生破坏性 ABI 变化的库在 `CMakeLists.txt` 中的 `SOVERSION`（+1），不动 `project(VERSION)`。
3. **全仓改调用方并重编**：全仓搜索旧符号/旧字段（`examples/`、`tests/`、其它 `src/` 库都要查）同步修改；
   重编受影响的库及链接它们的目标（包括测试 target，避免只编应用导致测试链旧 `.so` 假失败）。
4. **更新快照与索引**（在仓库根目录执行）：
   - **头布局快照**：对受影响 surface 运行
     `python3 tests/core/abi_header_snapshot.py --root . --clang clang --surface <surface> --write <对应 expected_*_abi_headers.txt>`
     （`--surface` 取值见脚本 `--help`：`core`/`ui`/`agency`/`agency_host`/`ui_agency`/`canvas_agency`/`image`/`net`/`unix`/`desktop`/`tray`/`icons`/`media` 等，
     输出路径对照 `tests/core/CMakeLists.txt` 中 `abi_header_snapshot.py --check` 的参数）；
   - **符号快照**：重编对应 `.so` 后，按 `tests/core/check_abi_symbols.cmake` 的规则更新对应 `tests/**/expected_*_abi.txt`
     （即 `nm -D --defined-only <lib.so>` 中类型字段为大写或小写导出字母符号的符号名排序去重列表，一行一个，无注释行）；
   - **公开 API 索引**：运行 `python3 tests/core/check_llm_api_index.py --write` 重新生成 `docs/LLM-API-INDEX.md`。
5. **跑定点检查**：`ctest --preset <preset> -R 'abi_symbols|abi_headers|abi_inventory|llm_api_index' --output-on-failure`
   加上该模块自身的功能测试。**按增量纪律不需要为此跑无关 GUI 全量套件**。
6. **写变更说明**：在 commit message（中文）和对应契约文档（如 `AGENCY-PROTOCOL.md`、`UNIXD.md`）写明 ABI/协议变化与原因。

## 6. 数据库 Schema 版本与 ABI 的边界

- `libliui` 公共 C ABI 中不暴露任何上层应用的私有 SQLite 表结构；例如已拆分为独立仓库的景应用，其 schema
  （`session_schema_version` 与 `archive_schema_version`）属于应用内部存储格式（见景仓 [JING](https://github.com/wrz1911/jing/blob/main/docs/JING.md)）；
- 实验期上层应用改私有 schema 的原则是：直接改定义、递增版本号、版本不符删库重建，不写 SQL 迁移代码（具体以各应用仓库契约文档为准）；
- 但无论 schema 如何演进，已写入运行期库的数据完整性、事务原子性与崩溃恢复属于**运行时安全底线**，
  任何时候都必须严守（详见 [PRINCIPLES](PRINCIPLES.md)；景应用的备份/对账细则见其仓
  [JING-OBSERVABILITY](https://github.com/wrz1911/jing/blob/main/docs/JING-OBSERVABILITY.md)）。
