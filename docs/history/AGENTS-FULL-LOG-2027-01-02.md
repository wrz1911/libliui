# AGENTS 全量历史日志归档（截至 2027-01-02）

> **状态：history（历史归档，非当前生效契约）**。本文件是 2027-01-02 文档大整理前根目录 `AGENTS.md`
> （711,873 字节）的完整原件备份，包含 B-465~B-820 与景后端审计 R1~R12 各批次的完整实现细节、踩坑记录、
> 实测数据与前人调研链接。正文中保留当时语境下的历史判断与已被后续批次取代的旧口径（如早期 schema 版本、
> 补列迁移设想、单客户端假设等），**请勿直接当作当前规则执行**。
> 当前生效的项目记忆与硬约束请读根目录 [`AGENTS.md`](../../AGENTS.md)；哲学与 AI First 总纲见
> [PRINCIPLES.md](../PRINCIPLES.md)；后端审计 R1~R12 原始路线图与逐批验收结果见同目录
> [JING-BACKEND-AUDIT.md](JING-BACKEND-AUDIT.md) 与 [JING-BACKEND-HANDOFF.md](JING-BACKEND-HANDOFF.md)。

---

> 以下为原 `AGENTS.md` 正文原样存档：

# libliui 项目记忆

## 目标与硬约束

- GitHub 远端为 `wrz1911/libliui`（`origin`，分支 `main`）。用户授权
  **每轮完成后直接提交并推送**，无需再询问；提交前仍必须构建、测试、更新相关
  文档并保证不是半成品。**测试与验证范围按下方 2026-12-31 新规则执行（增量测试 +
  LAP 优先，不默认跑全量）**。
- **增量测试与 LAP 验证纪律（2026-12-31 用户明确指定，长期有效，优先于旧文里的
  “全量回归/全量 CTest”习惯）**：
  - **纯文档 / 文档类更新**（`docs/*.md`、`README.md`、`AGENTS.md`、文档链接与说明
    文字、代码注释/文档字符串等，不改运行行为）：**直接更新文档并提交，不跑构建，
    不跑任何全量或局部测试套件**。最多顺手跑秒级的
    `python3 scripts/check_docs_links.py` 和 `git diff --check` 防止坏链与空白问题。
  - **代码改动**：改了哪一部分就只验证哪一部分，**禁止默认跑全量 CTest、
    `scripts/ci.sh` 全预设矩阵或 `cmake --workflow --preset verify-jing-release`
    全量流程**（仅当用户明确要求全量验证，或跨模块公共 ABI 大改且已说明理由时
    才跑）：
    1. **增量构建**：只构建受影响的 target 及必要依赖，例如
       `cmake --build --preset jing-release --target libliui_jing -j "$(nproc)"`；
       改了哪个库/模块就 `--target <对应目标>`，不要不带 `--target` 全量编所有目标。
    2. **定点测试**：只跑直接覆盖改动点的测试：
       - CTest 用 `-R` 精确点名相关测试，如
         `ctest --preset jing-release -R '^jing\.agent$' --output-on-failure`（多个
         相关项用 `-R '^(jing\.agent|jing\.sessions)$'`），不要用无过滤的全量 `ctest`；
       - 景的 Python 测试脚本支持直接单跑，参数是二进制路径，例如
         `python3 tests/jing/test_jing_smoke.py ./build-jing-release/libliui_jing`；
       - 依赖 Wayland 的项在无会话下输出 `SKIP:` 时如实报告 Skipped，不记为已通过；
       - 只有改到 `libliui_net` 等公共 C ABI 时，按 `docs/ABI-POLICY.md` 同步 ABI
         快照/索引并跑 ABI 检查，但同样不需要顺带全量跑无关模块的 GUI/集成测试。
    3. **充分利用 LAP 做增量冒烟（涉及景 UI、面板、菜单、World 节点、交互、RPC/事件
       流、模型回合表现时首选）**：LAP 协议语义见 `libliui_agency`，本地客户端是
       `scripts/lap`（支持 `run` / `call` / `session` / `capture` / `stop` / `probe`）。
       标准增量冒烟流程（在仓库根目录执行）：
       ```sh
       TMP=$(mktemp -d)
       SOCK="$TMP/lap.sock" PIDF="$TMP/app.pid" LOG="$TMP/app.log"
       # 给景传独立临时状态目录，绝不触碰正式 ~/.local/state/libliui/jing！
       XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/1000}" \
       WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-1}" \
       JING_STATE_DIR="$TMP/state" \
         python3 scripts/lap run --app ./build-jing-release/libliui_jing \
           --socket "$SOCK" --pid-file "$PIDF" --log "$LOG"

       # 读取自描述与快照（节点快照含 action_details，先查动作参数再调用，不要猜字段名）
       python3 scripts/lap call describe --socket "$SOCK"
       python3 scripts/lap call observe.snapshot --socket "$SOCK"
       # 多步操作可在同一 Session 里批量发 JSONL（也可含 capture 截图）：
       printf '%s\n' '{"method":"observe.snapshot","params":{}}' | \
         python3 scripts/lap session --socket "$SOCK"

       # 收尾：停掉测试应用并清理临时目录（确认没有残留测试子进程）
       python3 scripts/lap stop --pid-file "$PIDF"
       rm -rf "$TMP"
       ```
       - 用 `act`/节点 invoke、文本注入或 `input` 系列方法时，先根据 `describe` 或
         `observe.snapshot` 返回的节点 `id` 与 `action_details` 构造参数；
       - 若景的回合需要模型返回，优先配本地假 OpenAI-compatible HTTP 服务（参考
         `tests/jing/test_jing_smoke.py` 的 `JING_ENDPOINT` 假服务方式）做确定性
         LAP 验证；需要真机 DeepSeek 时也只测当前改动场景，不跑无关用例。
- **环境与角色（2026-12-20 用户指定，长期约定）**：
  - **本机**（此处，`~/jing/libliui`，Arch + KDE Wayland）是**开发机**：
    改代码、Debug/Release 构建、GUI/Wayland 测试、`packaging/arch/makepkg`
    打包含在内都在这里做。
  - **`ssh note`**（192.168.1.3，用户 wrz，免密）是**真实用户平台**：
    Arch + KDE Plasma/Wayland，用于按下方 2026-12-31 目标机打包实测约定安装验证
    （`packaging/arch` 的 `libliui` + `libliui-jing` 两个包，服务器常驻的无头 RPC
    服务端也部署在这里，见“无界面服务端”）。**打包只保留项目里的 Arch PKGBUILD**
    （`packaging/arch/`），当前不提供其他发行版的打包配置，不要新增
    deb/rpm/Flatpak/容器镜像等打包文件。
- **目标机打包与实测流程约定（2026-12-31 用户指定；后续已执行多轮安装实测并完成最终终验）**：
  - **核心分工**：景的打包实测在另一台 Arch 机器（正常 Arch 运行环境）上做，
    **本机（开发机）不做 `pacman -U` 安装 `libliui` / `libliui-jing`**。本机只做
    代码修改、增量编译/验证与打包；打好包后推送到目标机安装实测。
  - **目标实测机已确认**：目标就是 **`note`（`ssh note`，`192.168.1.3`，用户 wrz
    免密）**——Arch Linux x86_64 正常滚动环境，已安装 `libliui` / `libliui-jing`
    0.1.0-1（用户口述中的 `node` 经确认是笔误，不解析 `node`）。首次建立约定时
    **不启动执行**，待用户明确说开始后才进入打包与推送实测。
  - **打包规则与防坑**：
    1. 只使用项目已有的 `packaging/arch/PKGBUILD`（split 产出 `libliui` 与
       `libliui-jing` 两个包），不新增 deb/rpm/AppImage 等其它打包格式；
    2. **PKGBUILD 的 `source` 是本地 git `main` 分支**（`git+file://...#branch=main`）：
       **未 commit 的工作区改动不会被打进包**！打包前必须先把本次要实测的代码改动
       commit 到本地 `main`；
    3. **版本号恒为 `0.1.0-1` 同名覆盖坑**：当前 `pkgver()` 写死 `0.1.0`、`pkgrel=1`，
       且 `packaging/arch/` 下已有 2026-12-22 的旧 `.pkg.tar.zst` 同名文件！打包时
       必须用干净的输出目录（如 `PKGDEST=/tmp/jing-pkgs-$(git rev-parse --short HEAD)`）
       或先移走旧包，打完后核对新包修改时间并记录 `sha256sum`；严禁直接拿目录里
       现成的旧包上传（会装到旧包白测）；
    4. 本机若缺 `makedepends`（`clang>=23`、`lld`、`cmake>=4`、`libei`、`tesseract`
       等打包编译依赖），可在本机补装**打包依赖包**，但这不等于在本机安装
       `libliui`/`libliui-jing` 本体。
  - **推送与目标机安装步骤（执行期按此做，不是现在做）**：
    1. 用 `scp` 把本次新打出的 **`libliui` 和 `libliui-jing` 两个 `.pkg.tar.zst` 一起**
       推到目标机临时目录（如 `/tmp/jing-pkg-<commit>/`），在目标机核对 `sha256sum`
       与本机一致（`libliui-jing` 依赖精确等于 `libliui=$pkgver-$pkgrel`，必须两个
       一起安装）；
    2. 安装前在目标机先停掉正在运行的旧进程，避免共享库替换时新旧混跑：
       退出目标机上的景 GUI 窗口、`systemctl --user stop libliui-jing-rpc.service
       libliui-unixd.service`（确认无残留 `libliui_jing` / `libliui_unixd` 进程）；
    3. 在目标机用一条命令一起安装：
       `sudo pacman -U /tmp/jing-pkg-<commit>/libliui-*.pkg.tar.zst /tmp/jing-pkg-<commit>/libliui-jing-*.pkg.tar.zst`
       （`--noconfirm` 仅在确认无文件冲突交互时使用；若系统库过旧导致依赖版本不满
       足，先让目标机正常滚动更新系统库再装）；
    4. **把目标机当正常 Arch 环境实测**：安装后重新启动目标机上的景 GUI（桌面会话）
       或按需启动 `systemctl --user start libliui-jing-rpc.service` / 无头 RPC，在
       目标机上按本次改动验证实际运行表现（可从本机经 SSH/RPC 触发检查，也可看目标机
       `journalctl --user -u libliui-jing-rpc` 日志）。涉及真实模型 API 的实测同样
       遵守“先停另一模型线程、少量串行按需发请求”的限流前提。
  - **`ssh libliui-ci`**（192.168.1.1:2222，root，路由器上的 Arch Linux
    容器，4 核 8 GiB，无 `/dev/dri`、无 Wayland 显示会话；`~/.ssh/config`
    有别名，免密可用，能访问 GitHub 与 Arch 镜像）是 **CI 容器**：以后与
    GitHub Actions（`.github/workflows/ci.yml` → `scripts/ci.sh` 预设矩阵 +
    文档链接/World 覆盖检查 + `scripts/install_smoke.sh` + ASan 预设）**一样
    跑测试**。容器里没有 Wayland/GPU，`jing.*` GUI 测试脚本会打印
    `SKIP: no Wayland session` 并返回 0（by design）；纯 C++ 单元测试
    （core/ui/agency/canvas/net/icons/…）照常跑，是提交前回归的基线。
    2026-12-20 在容器补齐了 jing 预设所需依赖并验证全过：
    `pacman -S --needed nlohmann-json tesseract tesseract-data-eng rsync
    dbus python-gobject`（tesseract-data-eng 为 `desktop.ocr`、rsync 为
    `jing.backup_agent` 的 drill、python-gobject 为 portal/tray/
    jing.desktop_control 的 gi 导入、dbus 提供 dbus-run-session；nlohmann-json
    为编译依赖）。容器无 `/etc/machine-id` → `jing.sessions`/`jing.rpc` 曾因
    `local_machine_id()` 为空失败；代码已加 hostname fallback（与 unixd
    `read_host_identity()` 一致）。容器 source 拷贝：`git archive HEAD |
    ssh libliui-ci 'tar -x -C /root/libliui-ci'`（容器内 git clone github
    很慢/会卡），然后 `cmake --preset jing && cmake --build --preset jing
    -j 4 && ctest --preset jing`（150 tests 全过，ctest 约 1 分钟，4 核首次
    编译十几分钟）。`.github/workflows/ci.yml` 依赖列表已同步补上
    `tesseract tesseract-data-eng rsync dbus python-gobject`。
- 源码位置（2026-12-20 迁移）：`libliui` 源码与 `libqimen`、`daojiayinpan`、
  `yinpanqimen-qt`、`tyme4cpp` 同在 `~/jing/`（工作区 btrfs 子卷，也是景的
  默认工作区与 Git 备份范围），不再位于 `~/Src/`；`~/Src/` 只留其他无关项目。
  迁移后各 `build*` 的 CMake 缓存路径已改为新位置，改代码前确认构建目录
  仍指向 `~/jing/libliui`。
- **总纲**：`libliui`（离为火）是 Vulkan 原生图像与交互框架。World 是语义
  中心；Canvas 是像，Agency 是义，Time 是脉，Grant 是礼。权威文档：
  `README.md`、`docs/PRINCIPLES.md`、`docs/ARCHITECTURE.md`、
  `docs/AGENCY-PROTOCOL.md`、`docs/CANVAS-CONTRACT.md`。
- **当前叙事与阶段**：README 以“离为火，坎为水；景是离火烧出的真实投影”为
  入口。景是随 libliui 共同成长、持续维护、可验证的真实应用段，不是 demo 或
  第二产品线；项目长期优先添薪、打地基，不把更多视觉或更多应用当作进度本身。
  Canvas 既定路线 P0–P4 已于 2026-12-25 全部完成（原 A-33 路线
  文档已归档至 `docs/history/CANVAS-ROADMAP.md`），后续按真实需求驱动演进：
  不做 Qt/GTK 式控件或布局库，ImGui 只在即时绘制/设计层面构成参照，不引入依赖。公共 ABI/API 现为
  **实验性**：作者（wrz）于 2026-12-20 明确推翻 B-465 的 v0.1 ABI 冻结并
  认定其为错误决策，也推翻 B-448/B-449 中把稳定维护建立在 ABI 冻结前提上
  的部分。当前采用 ABI 方法论（快照、验证、索引、差异），不设冻结目标；
  当前没有其他应用依赖 0.1 API；0.1.0 不构成兼容承诺。这里的“相容性”是
  人与 LLM 依据公开材料可编译、可运行、可测试的公共契约相容性，不是旧二进制
  永久可用。旧的稳定维护/冻结材料为实验性或历史记录
  （`docs/history/MAINTENANCE.md`、`docs/history/`）；功能范围仍按作者目标，不要借
  ABI 实验性自行扩大模块功能。
- **文档与提交语言（2026-12-23 用户指定）**：后续新增或修改的文档、说明文字
  与 commit message 尽量使用简体中文；已经提交的历史内容不追溯改写。
- 景后端审计改进实验期「零兼容包袱」与 LAP 优先铁律（2027-01-01 用户当面拍板，**本条优先级高于下文所有历史条目中关于迁移/补列兼容/保留旧库回退/旧符号 shim/0.1 协议兼容的表述**）：
  - **唯一用户与数据可丢弃性**：本项目为纯实验项目，除作者本人外没有任何用户；`jing.sqlite3`（含 `-wal`/`-shm`/`-journal`）里的全部会话、历史、事件、索引、归档数据**可以随时直接删除，没有保留价值**（唯一保留 `deepseek-account.json` 登录凭证文件，它不是库数据）。用户原话：「那个数据库可以随便删，那里面根本没有重要数据。因为你改了存储结构，必然要动数据库，不要搞兼容，而是直接删。这个项目全是实验性质的，没有用户的，除了我。」
  - **Schema 直接删库重建**：改表结构/FTS/索引即递增 `session_schema_version`（`PRAGMA user_version`），利用 `SessionStore::open` 已有的版本不符直接删除 `jing.sqlite3*` 重建分支换新库；**禁止**编写 `ALTER TABLE` 历史补列迁移、旧数据搬迁 SQL、保留旧表只读回退、迁移前备份等兼容代码（`ensure_schema`/`migrate_legacy` 中旧有补列代码在 R5 动存储结构时顺手清理）。
  - **C ABI 与 IPC 协议同样去旧兼容包袱**：允许直接破坏性修改 `include/` 公共 ABI 与 IPC 协议，仓库内全部目标一起重编；**不留 0.1/0.2 双协议栈解析、不留旧 NDJSON shim、不留旧符号 shim 包装**。协议升级直接换版本串并在 `hello` 强校验版本与能力位（不符明确报错拒绝）；破坏性 C ABI 升对应库 `SOVERSION` 并在 commit message 写明。`docs/JING-BACKEND-AUDIT.md` 第 0 节第 5 条与 2.3 节已按此同步更新（实验期豁免 `docs/ABI-POLICY.md` 中旧符号保留 shim 条款）。
  - **区分「不兼容旧库文件」与「运行时不变量」**：删旧数据绝不等于放松运行时产生的配对不变量（取消/超预算/length 截断实时产生的孤儿 `tool_calls` 仍须 R1 RAII/repair 兜死）。`repair_tool_pairing` 注意 id 唯一性只在**单个 assistant 的 `tool_calls` 数组作用域内**处理，绝不跨 assistant 全局改 id（跨轮复用同一 id 时全局改名会使紧邻 tool 对不上号被误删真实输出，已实测踩坑并加回归测试）。**线上真实 DeepSeek API 已验证（HTTP 200）**：历史 tool_calls 使用未声明的兜底 name（如 `unknown_tool`）+ 配对补齐 tool 返回 200；跨不同 assistant 复用相同 `tool_call_id` 各自紧邻配对也返回 200。
  - **善用 LAP 调试与验证**：用户明确要求「善用 lap 调试」。凡涉及后端回合状态、工具执行/取消、会话切换、事件流或 UI 状态投影的批次，除定点 CTest 与虚拟 KWin Python 基线外，必须在**独立虚拟 KWin + 独立临时 `JING_STATE_DIR`**（绝不碰默认正式库与用户桌面 KWin）下用 `scripts/lap`（`run`/`describe`/`observe.snapshot`/`call`/`session`/`capture`/`stop`）驱动真实景 GUI 做增量调试与冒烟；确定性时序优先配本地假 OpenAI HTTP 服务（`JING_ENDPOINT`），再上真实 DeepSeek API 验证。
- 景后端审计 R2（会话隔离与异步归属）实现口径与测试时序经验（2027-01-01，已推送）：
  - **异步任务归属**：后台 `ShellJob` 在创建时快照不可变 `owner_session_id`（后续运行期绝不回读可变的 `tag->id`/`store.current_id()`）；job 的 `tool_output`/`job_finished` 事件显式携带归属 sid（`Agent::emit` 第 6 个默认参数），RPC/GUI 下游用现成的 `SessionStore::append_to(sid, …)` 定向写入归属会话 `events`（这两类事件本就不进模型 `history_`，定向写零历史冲突且不污染当前会话 `entries_`/界面）；模型工具 `shell_jobs` 按会话过滤，`shell_poll/stop/input/signal` 统一校验属主（不符返回普通工具文本供模型理解）。UI 任务中心聚合视图保持可见全部本机任务。
  - **排队消息归属**：`QueuedPrompt` 创建时记 `session_id`，放行若与当前 `store.current_id()` 不等走完整 `switch_to` + `apply_session_settings` 切回归属会话执行；`session.new/open/fork` 在 `running` 或 `!queued_prompts.empty()` 时拒绝；RPC `running.store(false)` 只在 worker 线程体完全收尾后、push `wake` 前执行（不在 `turn_finished` 回调提前置位，消除 CC-01 的「队列非空但 running=false 被切走」窗口）。
  - **定时器归属**：`timer_load(sid)`/`timer_save(sid,val)` 必须显式传 sid（禁止在 lambda 里动态读 `store.current_id()`/`tag->id`）；`Timer` 带 `session_id`，内存多会话分桶驻留、切会话只替换当前 sid 桶不卸载其它会话定时器；`persist_timers_for(sid)` 只写被改动的那个 sid 键（防 N 会话写放大与误覆盖，非空 sid 空桶写空列表防复活已删 timer）。非当前会话定时器到期用 `append_to` 写归属会话触发记录，不偷切当前会话跑模型（完整多会话并行回合留待 SessionActor 多实例）。
  - **测试时序经验（实测确认）**：`assistant_message` 早于 `turn_finished`，两者又早于 worker 完全收尾——客户端/测试判断服务端已空闲必须轮询或等待 `get_state` 的 `data.busy == false` 状态广播，收到 `turn_finished`/`assistant_message` 立即查一次 `busy` 会撞收尾窗口（`test_jing_rpc_clients.py` 已按此修正）。另：Fake RPC 测试若默认权限弹审批而不回 `{"type":"approval","allow":true}`，会永久卡在审批上（`session_state` 尚未写入属正常现象）。
- 景后端审计 R3（回合状态机与并发安全）核心纪律与踩坑（2027-01-01，已推送）：
  - **history_ 锁铁律**：`Agent` 用 `mutable std::recursive_mutex history_mutex_` 保护 `history_`/游标/`last_prompt_tokens_`，`history()` 返回加锁 json 值快照（去 noexcept）；`compact_context` 在入口锁内拷 `hist_local` 快照后无锁跑摘要网络请求，写回段原子加锁、emit 在锁外。**绝不持 history_mutex_ 调 emit/模型网络/工具**（emit 会同步进 RPC 回调导致重入或 AB-BA）。
  - **running 与 turn_loop_active 两状态分离（解决收尾窗口吞消息）**：实测 worker 从 turn_finished 广播发出到 running.store(false) 只差约 **0.14ms**，但紧凑客户端收到 turn_finished 立即回发 prompt 有极高概率撞进这 0.14ms 被当 enqueue_message 塞进已结束回合的 pending_messages_ 永久石沉大海。定稿解法是 `turn_loop_active_` 在 emit(turn_finished) **第一行**（早于广播）置 false、新回合开头置 true；RPC prompt/compact/settings.set 用 `reap_if_turn_loop_finished()` 仅在 running && !turn_loop_active() 时先 join 那 0.14ms 再清 running。保留正常回合内 enqueue 追加与 enqueue_message 原行为。RPC history 持久化放在 worker 自身 turn_finished 回调里（客户端收到广播时历史已落盘），running.store(false) 留在 worker 尾部。
  - **GUI 收尾与泵安全**：GUI 收到 turn_finished 只置 turn_finish_pending_，drain 尾部确认 worker_state_->finished.load() 后先 join 再执行收尾函数（persist/清 busy_/退回排队输入框/快照）；App::agent 用 shared_ptr + timer_pump_mutex_ 锁内拷副本供泵线程使用，timer_generation_ 代际 + timer_save 调 notify_timer_changed() 立即唤醒 CV。
  - **RPC 异步回包与池/连接上限**：compact 与 artifact.read 在工作线程执行，回包通过 post_to_main_loop 在主循环用 `respond_to(捕获的请求方 client, reply_id, ...)` 发给正确连接（**切勿在 post lambda 中用依赖可变 current_client 的 response()**）；spawn_background 为固定 4 线程/容量 64 队列，JingRpcHub 默认最多 64 连接（JING_RPC_MAX_CLIENTS 可调）。
  - **测试客户端并发写法教训**：压测客户端多线程共用连接时必须「单一 reader 按 response.id 路由到字典 + Condition 通知」，send 的「自增 id + 组包 + sendall」必须在同一把锁内原子完成（否则两线程发出同 id 请求互相覆盖 response）；makefile 阻塞读时主线程切勿直接 f.close()（会死锁，应先 sock.shutdown(SHUT_RDWR)）；假 HTTP 服务写响应要吞 BrokenPipeError（abort 取消模型连接的正常现象）。
- 景后端审计 R4（网络流式、重试门控与用量台账）核心纪律与踩坑（2027-01-01，已推送）：
  - **schema v2 与零迁移清理**：`session_schema_version=2`（`PRAGMA user_version=2`），旧库直接删重建；主库 `ensure_schema` 历史 `ALTER` 补列死块、`migrate_legacy`（不再导入旧磁盘 `sessions/*.json`）、`compress_legacy_histories` 已全删。**归档库 `ensure_archive` 仍有历史 `ALTER` 且无独立 `user_version`**（不受主库删库管辖），R5 动归档结构前必须先给归档库加版本不符删库重建机制。
  - **usage_ledger 与摘要不污染上下文口径**：新增 `usage_ledger` 表与 `SessionStore::record_usage_ledger`（单事务批量 INSERT、显式 sid、不读 `current_id_`），Agent 经 `ModelRunner::Hooks.on_attempt_result`（每次尝试回调，含摘要/联网重试尝试）采集、`record_usage` 回调在回合/compact 末尾 RAII 冲刷，RPC/GUI 均已接固定 sid。摘要 `include_usage` 恒 true、走 `ModelRunner` 统一重试（绕过 `model_` 直走 HTTP，测试数摘要次数要用本地 HTTP 服务而非 `model_` lambda）；摘要 token 通过 `usage` JSON 的 `summary_prompt_tokens`/`summary_completion_tokens`/`summary_cached_tokens` **距上次 usage 的增量**（emit 后清零）传给 GUI 累加进回合统计与缓存命中率，**绝不并入 `prompt_tokens`/`last_prompt_tokens_`**（否则污染上下文占用条）。
  - **http.cpp 非 2xx 隔离与主动短路**：`Capture` 查 `CURLINFO_RESPONSE_CODE` 判非 2xx → 只收完整错误 body 绝不喂 `on_chunk`（防 429/502 伪装成 `text/event-stream` 时错误文本闪进正文预览）；`on_chunk` 主动返 false 短路造成的 `CURLE_WRITE_ERROR`（如 `[DONE]`/流内 error 短路）在 `http.cpp` 归正常完成返回。SSE 缓冲改 `line_pos_`+`memchr` 去 O(n²) `erase`。
  - **断流保全严格排除空闲超时**：只有非用户取消且**非 `idle_timed_out`** 的真断流（对端断开/Content-Length 未满 EOF），才把已收到纯文本剥掉 `tool_calls` 保全为 `finish_reason="length"`（`partial_stream_preserved=true`）并提示未盲目重烧；**空闲超时必须保留超时失败契约**（`jing.agent` 的 `stalled SSE stream fails instead of hanging` 强制要求）。
  - **CV 退避取消必须 notify + 门控只拦同 provider 400/401/402**：`condition_variable::wait_until` 谓词只在 `notify` 或超时时评估，光改原子标志不唤醒！`ModelRunner` 退避由 `cancel_backoff()` 在锁内置 `backoff_cancelled_` 后 `notify_all`（三个退避成员均 `mutable`），`Agent::cancel`/`request_abort` 经 `active_runner_` 触发。`same_provider_route` 只拦同 provider 400/401/402 盲切候选；**503 切换（含同 provider 503）绝不能拦**（`test_jing_fallback.py` 依赖 503 主切备用）。`Retry-After` 支持数字秒与三种 HTTP-date（封顶 120s）。`web_search`/`web_fetch` 已接取消回调，`CURLOPT_CONNECTTIMEOUT_MS` 封顶 10s。
  - **NT-08 RPC 慢客户端合并与测试方法**：droppable 队列满先合并队尾同 event 相邻 delta（新建 `shared_ptr` 替换 `back()`，禁原地改广播共享串）才 `dropped++`；writer 每批取 ≤64 条/≤256KB 拼批一次 `write_line`。测合并时**不能让慢端完全不读**（writer 卡 `write_line` 不 pop，行数恒 4096，随后非 droppable `assistant_message` 触发 overflow 把慢端踢掉是正常防 OOM 设计）；要用「慢端持续慢速读 + 假服务分批持续供流」触发合并并断言实收 delta 帧数 < 总段数。日志 `min_level` 已原子化且 warn/error 先判级再格式化（异步队列留 R12）。
- 景后端审计 R5（存储异步、fsync 治理与归档安全）核心口径与踩坑（2027-01-01，已推送）：
  - **版本与双库 schema**：主库 `session_schema_version=3`（`user_version=3`），归档库独立 `archive_schema_version=3`（`ensure_archive` 检查不符直接删归档库重建，无 `ALTER`；主库删库时也同步删归档库）。归档业务 SQL 全写显式 `archive.` 前缀；**FTS5 的 `MATCH`/`bm25`/`snippet` 参数不能带 `archive.` 前缀或表别名**（会报 `no such column`），要用子查询 `FROM archive.xxx_fts` 内写裸表名；`UNION ALL` 分支带 `ORDER BY...LIMIT` 必须套 `SELECT * FROM (...)` 派生表再 UNION。
  - **external-content FTS 与 preview 列**：`events`/`archived_events` 的 `text` 存全文、新增 `preview` 列存展示预览；展示读取用 `COALESCE(NULLIF(preview,''),text) AS text` 保持 `Entry.text` 不变。4 张 FTS 全是 external-content + `WHEN` 触发器自动同步（更新 `finished_at` 不触发重建），**严禁手动 INSERT/普通 DELETE `*_fts`**（用 `'rebuild'`/`'optimize'`/`'integrity-check'` 命令）。`search` 已改为过滤下推内层+分支 LIMIT 下推包裹；≥3 字走 trigram FTS 全文（FTS 空结果不再全表 LIKE 重扫），**1~2 字中文**因 trigram 不支持 <3 字查询（实测 `MATCH '"后端"'` 为空）改走 `(ts DESC,id DESC)` 索引倒序+`instr` 搜全文（不 `lower`、不 `LIKE '%..%'`）。
  - **StorageActor 生命周期与持锁禁忌**：`StorageActor` 单后台维护线程（`post(key,fn)` 同 key 去重、`run_barrier`、析构自动 `stop` join），必须先停/析构 actor 再析构它引用的 `SessionStore`（GUI `~App` 显式 stop 且成员声明在 `session_store` 后；RPC `rpc_storage_actor` 紧跟 `store` 声明后利用逆序析构）。后台 lambda 只捕获 `SessionStore*` 不捕获 `App` 调 UI 函数。GUI 回合末冷归档×2、`automatic_snapshot`（syncfs/btrfs）及启动 git/备份清理、RPC 对应维护均已在 `StorageActor` 后台跑；`archive_idle_sessions` 收候选后放 `store_lock` 逐会话短事务且 blob 文件 IO 在锁外，`automatic_snapshot` 锁外跑 btrfs 子进程。
  - **历史落盘与写合批降 fsync**：`synchronous=NORMAL` + `PRAGMA auto_vacuum=INCREMENTAL` + `wal_autocheckpoint=1000`（`VACUUM` 改 `incremental_vacuum`）；新增 `SessionStore` prepared Statement 语句缓存（挂 `sqlite3_set_clientdata`，析构 reset 归还，关库前先清缓存再 close）与 `run_write_batch` 同事务合批（`write_batch_depth_` 嵌套守卫，失败整体 ROLLBACK 并自动重载 `entries_`/`history_` 内存缓存）。`save_history_snapshot_for(sid, hist, &needs_resync)` 在**锁外**做 `dump`/配对/ZSTD 压缩（`level 1`）、锁内只写已压缩 blob 且不碰 store 全局 `history_`；GUI 回合 worker 在 `finished=true` 前调它落盘并置 `AgentWorkerState::history_persisted`，UI `persist_agent_history` 见标志直接跳过（UI 空闲时历史已落盘、UI 主线程存储 P95 实测 **0.0513ms**）。禁忌：切勿把 `dump`/压缩放回锁内，也别让 `StorageActor` 高频背靠背跑 `storage_stats()` 全表 `sum(length)` 触发锁抢饥饿。
  - **归档两阶段/删除/合并新契约**：冷归档「先写归档库（`INSERT OR IGNORE`+COUNT 校验）提交→后主库单事务删源+插映射+置 `archived=1`」，thaw 反向（先写回主库保留 `history_version` 提交→后删归档），`reconcile_archive_state` 启动无损去重清孤儿；`delete_session_tree` 现在会**清光** `archive.archived_*`、映射与全部 FTS（`backups` 保留），`set_archived(false)` 对已冷归档自动 thaw，`reload_sessions` 的 `archived` 取 `MAX` 保持视图一致。`session_merge_json` 走 `SessionStore::merge_events_atomic`（单事务写 events+`app_settings` 幂等键+追加带 `merged_context:true` 的 user 参考消息进模型 `history_` 并 `repair_tool_pairing`，不写多余 event 行）。24 个原无锁公开方法已补 `store_lock`；`summaries_` 缓存有 `PRAGMA data_version` 失效检测。
  - **前人调研参考**：SQLite FTS5 官方文档 <https://www.sqlite.org/fts5.html>（trigram 少于 3 字符不匹配、external-content 触发器维护与 `'delete'` 命令）；SQLite WAL `synchronous=NORMAL` 与单写者并发经验 <https://www.sqlite.org/forum/info/ae41cf11fa83ce80?t=h#1>（WAL 下 NORMAL 只牺牲掉电最后事务持久性而不损库，进程崩溃不丢已提交事务，是 R5 把 `FULL` 降 `NORMAL` 的依据）。
- 景后端审计 R6（工具链输出、进程回收与自建工具稳定）核心口径与踩坑（2027-01-01，已推送）：
  - **进程树回收防 setsid 逃逸**：`run_shell` 设 `PR_SET_CHILD_SUBREAPER` + 维护本 shell `tracked`（pid+start_time）集合，发信号核对 `start_time` 防 PID 复用误杀，`reap_tracked_pids` 只 `waitpid` 具体 tracked pid 绝不 `waitpid(-1)` 误收并发 job 子进程；循环以管道 EOF 为准、超时/取消即使 `reaped` 也 SIGTERM→SIGKILL 升级；**`Capture.truncated` 只表示字节超上限截断，强关读端绝不误标 truncated**。管道统一 `pipe2(O_CLOEXEC)`（含沙箱）。unixd 远端 shell 回收与 TL-03 队列/属主留 R7/R8。
  - **工具表前缀缓存靠 append-only + 去 (vN) 而非硬冻结**：`ToolStore::reload` 保留旧顺序、新工具追加末尾（mtime/size 签名缓存短路），描述去掉 `(vN)`，`dynamic_tools` 按 revision 缓存。这样保留「同回合下一 step 新建工具可见」契约（测试依赖）同时改脚本 schema 零变化、新增工具只末尾追加——真实 DeepSeek API 实测改脚本/新建字典序第一工具后下轮前缀命中率均 **97.7%/97.4%**（>90% 指标）。
  - **审批 label 与信任绑脚本内容**：`approval_` 回调参数只作展示和 `trusted_approval_commands_` 匹配、不被执行，故 `run_tool_script` 通过 `pending_tool_approval_label_`（RAII 清除）让 `approval_` 收到「工具名+脚本哈希+入参+脚本正文」固定串（不含自增 args 路径），实现审批见正文、同脚本信任命中不重复弹窗、改脚本信任自动失效。自建脚本默认超时 60s；入参校验补齐嵌套 required、数组 items、`additionalProperties:false` 与深度 >32 拒绝。
  - **统一 24K 输出预算与两层格式桥**：`shell_result_text` 与 `tool_result_preview` 阈值统一 24000（8K~24K 原文不折叠）。`shell_result_text` 输出带 `\nartifact_id: <id>` 的纯文本头尾（只存 1 份原文 blob）；`tool_result_preview` **先判已带 `artifact_id` 再判 `size<=24000`**（顺序颠倒会让 ~23.6KB 定型文本绕过 JSON 封装导致 RPC 大结果测试失败），对已有 `artifact_id:` 只提取 id 封装 `{"artifact_id","preview_head","preview_tail"}` JSON **不重复 put_artifact**（兼容 `agent_test` 文本断言与 `test_jing_rpc.py` JSON 断言）。`inline_text_limit=32KiB`，新写 blob 补目录 fsync。
  - **后台 job 落库与锁禁忌**：`reap_idle_jobs()` 回收完成超 5 分钟/超 32 个的已完成 job（绝不删运行中 job），`job->result` 读取改 `std::move` 免深拷贝，`ensure_utf8` 改线性 UTF-8 清洗不再 json dump+parse。后台 job 经 `job_store_*` 回调落库 `jobs` 表（`kind="shell"`、`call_id=内存 job.id`），`shell_jobs` 返回附 `persisted_jobs`；UI 任务面板 `refresh_jobs_snapshot` 已过滤跳过内存仍在的 DB shell 行防重复计数（重启后仍显示历史 shell 记录）。**严禁在 `jobs_mutex_` 锁块内调用 `reap_idle_jobs()`（非递归 mutex 会自死锁）**。
  - **fs/进程列表/备份队列**：本地 `replace_in_directory` 在 `renameat` 前紧贴 `fstatat` 末检（含工作区外 `replace_checked`），`fs_write` 非空未显式 `offset` 拒绝（远端 socket 复用与远端 rename 窗口留 R8）。`scan_recent_processes` 先按新 pid 截 limit 再读详情，PATH 查找加缓存。备份队列先去重再算 config、空醒 1500ms、>8MiB 结果存 artifact 引用不丢弃。
  - **前人经验参考**：NVIDIA NemoClaw supervisor 用 `PR_SET_CHILD_SUBREAPER` 收养并清理后代（<https://github.com/NVIDIA/NemoClaw/blob/cb82e2b9b2e041da4eb9edb78fc8abfb5166f7ed/agents/langchain-deepagents-code/dcode-session-supervisor.py>）、AgentOrch #84 指出 `PDEATHSIG`/`killpg` 漏掉 `setsid` 逃逸孙进程（<https://github.com/femboy2112/AgentOrch/issues/84>）、MCP 官方工具规范要求工具列表确定性顺序以保 prompt cache（<https://modelcontextprotocol.io/specification/2026-07-28/server/tools.md>）——分别对应本项目 TL-01 孙进程逃逸漏杀与 TL-04 自建工具插中段断前缀缓存现象。
- 景后端审计 R7（unixd 稳定性急修与沙箱修正）核心纪律与实测结论（2027-01-01，已推送）：
  - **编号对齐**：UX-01=flock 锁、UX-02=`accept4` 退出、UX-03=取消/cgroup、UX-05=`fs_open` FIFO、UX-06=`shell.input` 与 sweep 锁、UX-10=unit 沙箱/journal/procfs（UX-04 断连保活与 UX-07/08/09/11/TL-03 全部在 R8）。
  - **flock 可重入与非阻塞（UX-01）**：`RemoteFileSet` 用 `locks(handle->key)` + `locks_by_key(key->{fd,count})` 做连接内可重入计数（每 fd 只关一次）；`flock(LOCK_EX|LOCK_NB)` 20ms 重试、默认 5s `timeout_ms` 超时返回 EBUSY、每轮查 `peer_closed(fd)` 断连即 `close` 退出（handler 返回 false 断连接）。**R8 改多路复用时同一连接请求并发处理，`RemoteFileSet` 各 `unordered_map` 不再天然串行必须加锁**。
  - **accept drain 铁律（UX-02 踩坑）**：监听 socket（`create_listener` 里 `const int fd = ::socket(...)`，非前面的 probe socket）改 `SOCK_NONBLOCK`+`backlog=128` 后内层 `for(;;)` drain 到 EAGAIN 才不会卡主循环（曾误改 probe socket 导致 drain 卡死在阻塞 accept4 使 sweep/TTL 不执行）；EMFILE/ENFILE 指数退避 10~1000ms 回外层继续绝不退出，仅信号退出；`LimitNOFILE=65536` 已入 unit 和启动 setrlimit。
  - **FIFO 与 procfs（UX-05）**：`src/unix/file.cpp` `open_file` 统一 `O_NONBLOCK` 打开 + `fstat` 只放行 `S_ISREG`/`S_ISDIR` 后 `fcntl` 清 NONBLOCK（恢复同步 IO 零 ABI 变化）；procfs `st_size==0` 时 EOF 按 `received==0` 判。
  - **input 与会话锁（UX-06）**：`shell.input` 用 `F_DUPFD_CLOEXEC` dup fd 后放 `session->mutex` 在锁外写（RAII close）；`sweep_finished_sessions` 快照+`try_lock`（`sessions_mutex` 内只用 `try_lock` 绝不阻塞等会话锁）。实测慢 input 下其它请求 <1ms（指标 <50ms）。
  - **cgroup 与 unit 实测结论（UX-03/10，推翻原推测）**：正常完成 `release_shell_cgroup(cgroup, false)` **不写 `cgroup.kill`**（把残留守护 pid 迁回父 `cgroup.procs` 再 rmdir 防误杀后台守护），只在超时/取消/stop 时 kill。本机 `systemd-run --user` 实测**证伪 `/home` EROFS 推测**（`ProtectSystem=strict` 下 `/home` 可写，保留 strict）；真正的坑：① `ProtectControlGroups=yes` 会覆盖 `Delegate` 使 cgroupfs 只读，必须改 `Delegate=yes` 且去 `ProtectControlGroups=yes`；② `ProtectSystem=strict` 下若 `PrivateTmp=no` 则 `/tmp` 只读，须配 **`PrivateTmp=no` + `ReadWritePaths=/tmp`** 才能共享宿主真实可写 `/tmp`（已实测验证远端写 `/home` 和 `/tmp` 均成功且宿主立即可见）。journal `priority` 已用同字段 `add_match` OR 下推，`timeout_ms=0` 封顶默认 5000ms 不再无限。
  - **前人经验参考**：`open(2)` 官方 `O_NONBLOCK`+`fstat` 类型检查模式（<https://manpages.debian.org/unstable/manpages-dev/open.2.en.gz>）与 safefs 实践（<https://github.com/mikkelchokolate/Veil/pull/1391>）；libev/nsq accept 错误分类与 `EMFILE` 退避经验（<https://errors.standardbeagle.com/nsqio/nsq/listener-accept-error-s/>、Red Hat fd 耗尽不退出教训 <https://bugzilla.redhat.com/show_bug.cgi?id=2547127#1>）；systemd.exec `ProtectSystem`/`Delegate` 与 cgroup v2 delegation 文档（<https://chromium.googlesource.com/chromiumos/third_party/systemd/+/refs/tags/upstream/v252-rc3/docs/CGROUP_DELEGATION.md>）。
- 景后端审计 R8（unixd 0.2 多路复用协议、连接池与断线续传）核心口径、踩坑与前人经验（2027-01-01，已推送）：
  - **协议与握手**：`libliui-unix/0.2` 用 **32 字节定长小端头**（magic `'JUN2'` u32、ver u16=2、type u16 1=req/2=resp/3=event/4=cancel、flags u32、req_id u64、json_len u32、body_len u64，`src/unix/wire_protocol.hpp`）+ JSON 控制体 + 裸 payload（去 base64）。首帧必须 `hello` 且强校验 `protocol` 与客户端 capabilities 含 `mux/raw_payload/resume`（客户端同样强校验服务端返回值）；0.1 NDJSON 发 `{` 开头首字节即识别回一行 `unsupported protocol` 后关闭连接，不留 0.1 业务栈/NDJSON shim。文件读写、shell 输入输出、poll 事件、目录名全走裸 body（响应按 offset/length 切片，用裸 body 拼接文件名可支持非 UTF-8 文件名不炸 json.dump）。
  - **单库 SOVERSION 与符号导出铁律**：`libliui_unix` 单独升 `SOVERSION 1`（SONAME `liblibliui_unix.so.1` 双 lib 前缀），**绝不能改 `project(VERSION)` major**（会把 32 个库 SOVERSION 全升掉）。CMake `-fvisibility=hidden` 下内部导出函数 `libliui_unix_internal_*` 即使在 `.map` 加通配也导不出来，**声明必须显式加 `__attribute__((visibility("default")))`**。改导出符号/头文件后同步 `tests/unix/expected_unix_abi.txt`（精确匹配 nm 符号集）和 `abi_header_snapshot.py --write`，并跑 `python3 tests/core/check_llm_api_index.py --write` 更新 `docs/LLM-API-INDEX.md`（有 `core.llm_api_index` 和 `core.abi_inventory` CTest 校验）。
  - **C++ 客户端多路复用纪律（`src/unix/client.cpp`）**：单 reader 线程按 `req_id` 路由 `PendingRequest`（shared_ptr 保活 + 各自 mutex/CV），`write_mutex` 原子写整帧，多线程可同时调同一个 `libliui_unix_client`。**超时不是连接毒化**：超时或 cancel 帧只取消对应 `req_id`（从 pending erase + 发 `CANCEL`），迟到响应找不到 pending 直接丢弃，连接继续可用；只有坏 magic/version/帧方向/写失败/EOF 才 `mark_client_broken` 关闭 fd 下次请求前自动重连。**重入锁死教训：`perform_call` 发送失败分支绝不能在持有 `pending_mutex` 或 `write_mutex` 时调 `mark_client_broken`（它内部会加同两把非递归锁自死锁）——必须在锁外调用并事先保存 errno**（曾因锁内调用在 send 超时测试卡死 25s）。流式取消发 CANCEL 等服务端最终结果（超时兜底），不再 `shutdown(SHUT_RDWR)` 毁连接。
  - **服务端多 worker 与帧写安全（`src/unixd/main.cpp`）**：通过 `thread_local RequestContext *t_req` + `t_reply_payload` + `t_reply_sent` 让原有 handler 的 `send_error`/`send_result` 原样返回带 req_id 的帧（改动小风险低）。出站帧统一走 `ConnectionState::send_frame_raw`（`write_mutex` 内 `encode_frame` + 非阻塞 send/poll 原子写完整帧，绝不跨线程交错）。快 op 用每连接 4 worker 线程，`file.lock`/`shell.*`/`journal.query`/`fs.watch_poll` 用独立慢线程（响应 cancel），退出清理必须先 join 完所有 worker 再析构 `RemoteFileSet`（关闭文件/锁/inotify fd）。文件句柄 `next_handle` 初始化为 `(conn_tag << 40) | 1`，高 24 位编码连接号，**跨连接旧句柄绝不会撞上新连接同号句柄误读文件**。
  - **会话属主/grace/游标/三级缓冲**：属主凭证改随机 128-bit `resume_token`（`constant_time_equal` 校验），`shell.poll/input/signal/stop/resize` 全查 token（不知道 token 只知 job_id 一律拒）；连接断开只从 `attached_conns` 移除 conn_id 记 `orphan_since` 进 grace（默认 60s，`LIBLIUI_UNIXD_SESSION_GRACE_MS`），超 grace 才 stop 并 erase，grace 内重 attach 续跑。`shell.poll` 非破坏按 `offset`（= seq）读取，只有客户端下次请求把 `offset` 推进到 `next_offset` 才释放 `<offset` 的数据（ack-and-release，重试幂等不重复）；finished 结果保留至 TTL 不再首拉即删。三级缓冲 L1 内存环（4MiB）→ L2 1MiB 分段 spill 文件（128MiB 限额，ack 后整段 unlink）→ L3 `libliui_unix_internal_shell_run_gated` 的 `read_gate` 不把暂停的 fd 放进 poll（内核管道背压阻塞子进程 write，不杀任务；ack 降到半水位恢复读；10s 无消费兜底停止）。
  - **原生 inotify 与池化（UX-07/③）**：unixd `fs.watch`/`fs.watch_poll`/`fs.watch_close` 用 `inotify_init1(IN_NONBLOCK|IN_CLOEXEC)`，处理 `IN_Q_OVERFLOW` 重建 watch 返回 `overflow/resync` 不静默丢，新目录动态 add watch 时补报已存在子项 create（防 mkdir 后立即写文件漏报）。`fs.stat_path` 批量 stat、`fs.list_batch` 一次 RPC 整目录列表替代 N+3 次 next。景 `RemoteFileProvider` 池默认 4 条连接（`JING_REMOTE_UNIXD_POOL_SIZE` 4~8），文件/锁/stage 句柄绑定具体池连接（shared_ptr 保活），无状态路径级操作 round-robin。
  - **本地/内部 UX-09/11 要点**：`run_shell` 内置默认 cgroup（4GiB/512，env `LIBLIUI_UNIX_SHELL_*` 可调，BFS `/proc/<pid>/task/<tid>/children` 迁移后代不全扫 `/proc`），unixd 通过 `libliui_unix_internal_set_cgroup_hooks` 把 unixd 自己的 cgroup 注入 `run_shell` 统一管（非 PTY session 不再重复自建 cgroup），景本地因自管 settings_ cgroup 在 `Agent` 构造里调 `libliui_unix_internal_set_builtin_cgroup_enabled(0)` 防双套。正常结束 cgroup 不写 `cgroup.kill`（迁守护回父 cgroup）。cgroup 迁移两份代码都已改 BFS children。`read_host_identity` 静态缓存只读一次；commit 元数据五项全中跳过 ≤64MiB hash 读。
  - **测试编写踩坑经验**：①C++ raw string `R"(...)` 若 JSON 文本内含 `)"`（如 `(xxx)` 后紧跟引号）会提前闭合 raw string，解析报诡异 unknown type——含括号字符串统一用普通转义字符串。②`WireClient`（`tests/unixd/wire02.py`）有后台 reader 会自动消费数据，测服务端 send 超时阻塞必须用纯原生 `socket.socket`；且 0.2 首帧强校验 hello，`hello=False` 的连接首帧发 `environment` 会被拒绝断连。③景 `shell` 工具默认 `shell_observe_ms=2000ms`，超过 2s 前台未完成会转后台 job 返回部分输出——测远端长命令完整前台输出要在 arguments 里显式传 `observe_ms`（如 20000）。④景远端 `fs_edit` 的 root 取 `file_workspace_root`（远端 unixd `environment` 的 cwd），测试里 unixd 要 `cwd=workspace` 启动且工具 path 在其下。⑤Python 补丁脚本 `t.replace(a,b)` 不命中时静默返回原串，**所有关键替换必须写 `assert s.count(old)==expected`**；且严禁用 bash heredoc 改 Python 脚本（`"` 与 `\n` 会被二次转义吃掉导致缩进/引号语法错），改脚本一律 `tools.read`+`tools.edit`。
  - **前人经验参考**：OpenSSH 官方 `PROTOCOL.mux` 复用协议（首包版本握手、客户端拒绝不支持版本、每消息带 `request id` 回传匹配响应 <https://github.com/openssh/openssh-portable/blob/master/PROTOCOL.mux>）；HTTP/2 RFC 9113 区分 **Stream Error（RST_STREAM 只终止单流/请求不影响连接）与 Connection Error（连接级帧错误才关连接）**（对应本项目按 `req_id` CANCEL 与 poisoned 边界 <https://httpwg.org/specs/rfc9113.html>）；Mosh SSP 以接收方已确认状态序号裁剪发送方重传缓冲（对应 `shell.poll` 按 `offset` ack-and-release <https://mosh.org/mosh-paper-draft.pdf>）；Linux `inotify(7)` man（`IN_Q_OVERFLOW` 处理与事件缓冲尺寸 <https://man7.org/linux/man-pages/man7/inotify.7.html>）。
- 景后端审计 R12（可观测性、异步日志与全量压测基线）核心口径、踩坑与前人经验（2027-01-02，已推送）：
  - **AI First 根定位（作者明确拍板，高于旧文档冲突表述）**：本项目是人与 LLM 共同协作的世界，定位 AI First——人提供愿望（许愿即编程），Agent 负责实现，且 Agent 自身要用得顺手；整个 libliui（不只是景）要提供原生支持 Agent First 的转换层环境（让 Agent 觉得够直接：语义直接、不绕有损像素翻译），至于上层用户怎么用框架不强行规定（如 Qt/GTK 各用法并存）。约束（ABI/测试/口径）的本质是维护 Agent 正确性、少猜少费算力、提供容易复现问题的环境，不是传统工程把 ABI 冻结写死；架构大改直接用最合适方式重构，不打兼容补丁/旧迁移。删库重建只是架构未收敛时对测试数据的简单迭代手段，不是不重视数据安全，存储稳定后自然不删。
  - **零公共 ABI 边界**：异步日志在 `src/core/detail/core/log.{hpp,cpp}`（内部 C++ 接口，不在 libliui_core.map 导出列表），session_store/state_backup 新增方法是应用层 C++ 类成员非公共 C ABI，session_schema_version 保持 5。log.cpp 被各消费目标通过 CMake INTERFACE 库 `libliui_log_internal` 自包含编译（因为 libliui_core_internal_objects 是 CXX_VISIBILITY_PRESET hidden，跨 .so 链接不到内部符号）。
  - **异步日志纪律（NT-09）**：Vyukov 有界 MPMC 环（8192 槽）acquire/release 同步；未达级别在模板入口先查 min_level 零格式化；队列满只丢 DEBUG 计 dropped_low，INFO/WARN/ERROR 先短等腾槽（INFO 1ms/WARN/ERR 2ms）再同步兜底写 stderr 零丢失；令牌桶按模块限流且 ERROR 永不吞。默认启用 sd_journal_sendv 必须同时满足 LIBLIUI_LOG_JOURNAL=1 或（sd_booted>0 且 JOURNAL_STREAM 非空且 **fstat(2) 是 S_ISSOCK**）——DSH/systemd shell 环境常继承 INVOCATION_ID/JOURNAL_STREAM 但 stderr 已重定向到 pipe/file，只查环境变量会把压测日志偷灌进系统 journal。ContextScope 用 thread_local 存 sid/turn/req 嵌套恢复；ModelRunner::run_once 用 thread_local ModelLogScopeGuard 只让最外层打 start/ttft/stream_broken（因景 GUI run_bridge_model 内部又 new ModelRunner 调 run_once，不去重会同一 req=mr-1 打两条 total_ms 不同的 ttft）。
  - **台账对账与 compact_now 陷阱**：record_usage_attempt 每次尝试 push 到 pending_ledger_，flush_usage_ledger 写失败必须放回队首重试（上限 8192 防爆内存）+ record_usage_ledger 失败打 warn 日志；**compact_now 必须用 RAII ScopeGuard flush_usage_ledger**（compact_context 体积未缩小返回 false 时摘要 token 已真实消耗，漏 flush 且后续空闲会永久丢这 1 条台账致对账 missing=1）。假模型对账法：服务端仅在完整发完 usage 且未 BrokenPipe 时记入 completed_usage（带 x-request-id 头），非 2xx 与断流不发 usage，对账按 request_id 双向匹配正 token 行 + 总量差严格为 0（COUNT(DISTINCT request_id) 会把空字符串 '' 也算 1 个 distinct 值，别被误导）。假模型返回的 usage.prompt_tokens 必须随请求实际字节规模估算（如 len(raw)//4），否则 prompt_tokens 恒几十导致 last_prompt_tokens_ 不触发自动压缩、history_ 涨到上万条 msgs 撑爆 RSS 碎片。
  - **RPC 压测会话锁注意**：--serve --headless 下 shutdown 只断开当前 socket 不退出守护进程（stop 脚本需 SIGTERM 兜底再 SIGKILL）；非 owner 客户端在他人持锁 running 时发 session.open/compact 会被「客户端 X 正在工作中（会话已锁定）」拒绝——压测 admin 需先在无 busy 时自己发 prompt 成为 owner，积累足够超预算历史（可设 JING_CONTEXT_BYTE_BUDGET 小预算）后先 compact 再 session.open，并统计 admin_open_ok/admin_compact_ok 确认多会话与压缩真实压到。测试间清理临时目录**绝不用 rm -rf /tmp/prefix-*** 通配**（曾误删同时运行的 TSan 测试目录导致假 OperationalError），杀进程只用 pgrep -x + PID（ps|grep 命令行会匹配 bash 自身自杀）。
  - **压测抓出的五个真实缺陷（修复已验证）**：① spawn_turn_worker 前主循环同步 mark_turn_loop_starting 消除 reap_if_turn_loop_finished 误 join 未起跑新 worker 的审批死锁；② SessionStore::create_new 改 INSERT 成功后再更新内存 current_id_ 等状态（ENOSPC 失败保留原会话可恢复写）；③ ShellJob::control->started 改 weak_ptr 打破 job→control→lambda→job 环（修 LSan ShellJob 泄漏与 TSan 171 线程 jthread 未析构 join 的 thread leak）；④ session_store thread_local ZSTD_CCtx/DCtx 裸指针改 RAII holder 线程退出自动 free；⑤ compact_now RAII 全出口 flush + flush_usage_ledger 写失败重试。
  - **1h 负载实测结论**：release 真实 3600s 连续不重启 soak 跑满：RPC 主进程 180388/180388 请求对账 0 差（prompt 总量 3131143772 完全一致）、多 Agent 39/39 波共 1778884 请求全部零误差；多会话切换 346 次、压缩提交 325 次（summary 台账 6257 行全对账）、定时器触发 6111 次；timeouts=0、http400=0、integrity_check=ok；fd 恒 15、残留子进程 0；后半程 30 分钟 RSS 仅 +12.6MB（斜率 0.317MB/min）、后 20 分钟 +7.6MB（0.119MB/min）稳态无泄漏（判据取后半程 t>=50% 稳态窗口，避免把前 28 分钟 arena 冷启动爬坡当泄漏）。 ASan+LSan(detect_leaks=1) 与 TSan 独立目录全套压测与定点单测 7 个退出码全 0、0 sanitizer 报告（ASan 88.42s/TSan 92.32s，各自 RPC 1393/1393 与 1084/1084、多 Agent 1090/1090 与 889/889 对账误差 0）。
  - **前人经验参考**：systemd sd_journal_sendv 字段规范与 sd-journal man <https://man7.org/linux/man-pages/man3/sd_journal_print.3.html>、journald 限流配置 RateLimitIntervalSec/RateLimitBurst <https://manpages.debian.org/unstable/systemd/journald.conf.5.en.html>、Clang ThreadSanitizer 文档 <https://clang.llvm.org/docs/ThreadSanitizer.html>（含 thread leak 与 pthread_create 检测）、ASan/LSan 文档 <https://github.com/google/sanitizers/wiki/AddressSanitizer>（含 LSan 不支持 ptrace/gdb 调用与 thread_local 裸指针泄漏模式）、UBSan <https://clang.llvm.org/docs/UndefinedBehaviorSanitizer.html>、Dmitry Vyukov 有界 MPMC 无锁队列算法 <https://www.1024cores.net/home/lock-free-algorithms/queues/bounded-mpmc-queue>、libfiu POSIX ENOSPC 故障注入模拟 <https://sources.debian.org/src/libfiu/0.13-3/doc/posix.rst/>、SQLite 结果码 SQLITE_FULL(13) 与事务回滚 <https://www.sqlite.org/rescode.html>。
- 景后端审计 R11（Agency/LAP 0.2 真推送、背压、租约与虚拟化）核心口径、踩坑与前人经验（2027-01-01，已推送）：
  - **协议与 SOVERSION**：线协议切 `libliui-agency/0.2`（全仓 61 处含 `scripts/lap` PROTOCOL 与测试同步改；hello 强校验版本与可选 features [push/lease/diff/blob_chunk]，0.1 或未知 feature 一律 -32602，不留 0.1 双栈）。`libliui_agency`、`libliui_agency_host` 各自 SOVERSION 0→1（未动 project(VERSION)），新增 C API（set_fd_listener/flush_notifications/world_remove_nodes_batch/world_set_desktop_observe_async_handler、host_server）已同步 4 份 ABI 快照与 LLM-API-INDEX。session_schema_version 仍为 5。C 头用 bool 记得 #include <stdbool.h>。
  - **推送/背压/游标铁律**：每连接 resp_q/note_q 分离 + 偏移读替代 erase(0,n)；4MiB 是**单条响应**上限（超限只把该条换成 -32002 错误响应不断连，通知不受 4MiB 单条限）；16MiB 高水位暂停该 fd POLLIN/recv、4MiB 低水位恢复内核背压；游标只在 peek→入 note_q 后 commit 推进；journal 溢出必发 observe.event（params.type=events.dropped、changes 带 snapshot_required:true，**别改顶层 method 名以免撞 core.agency_world**）。close_after_flush 写完响应后 shutdown(SHUT_WR) 半关读到 EOF 或超时（5s 无进展/15s 绝对）才 close。ServerWake 用 mu 锁同步「写 wake_fd」与「destroy 置 fd=-1 再 close」，防 fd 复用误写；fd_listener 先报消失 active=false 再报新增。
  - **租约语义**：默认无人持租约不限制写（保旧单客户端零摩擦）；有人持有效租约时非持有者写方法须 params **顶层**带匹配 lease_token/token 否则 -32003（零副作用拒绝）；可选 params.expected_seq 不符报 -32009（data 带 expected_seq/current_seq）；~Protocol()（断连）自动释放租约。
  - **景侧循环/异步/批删踩坑**：删除 16ms agency_pump_ 与 scroll_pump_ 线程；server fd 经 set_fd_listener + application->watch_fd 挂进 sd_event，**fd 回调内只原子合并 post agency_poll_task，绝不在 EventSource 回调栈内 cancel 自身 source（自析构 UB）**；agency_poll_task **先 if(world_dirty_) sync_world() 再 host_tick**；add_timer 周期相位 next_due += period 时 source 已 move 进 map 必须用裸指针 raw->next_due（解引用移空 source 曾致 SIGSEGV）；process_posts 单轮上限 512 防饿死 Wayland IO。observe.desktop 异步化：后台只等帧（lifetime_token_ 弱引用）→ post 回 UI 线程用 thread_local 预取帧编码/存库 → AsyncMailbox 投递（不碰已析构 Protocol）；desktop_session_close 等 active_waits==0 再 delete。消息视口窗口投影只投尾部约 window_cap 个（500/5000 历史均 33 节点）；remove_nodes_batch 一遍 compaction 一次建索引（实测比单删快 400~506 倍）；World 变更字段名存 changed_fields 算 diff 不塞 changes JSON（不改 8MiB journal 裁剪字节）。
  - **RemoteSessionLink 与测试修正**：writer 队列线程 + reader poll(100ms) 非阻塞切行（防孙进程持管道写端 getline 永不 EOF）；stop 关写 fd 发 EOF→join writer→SIGTERM 500ms→SIGKILL→join reader→关 read fd；fork 改 posix_spawnp。修掉 R9 configure_remote_session 误问远端 host.list 拿本地 remote_hosts 的 bug（改本地 SQLITE_OPEN_READONLY+query_only 读 app_settings）。0.2 推送下测试客户端必须后台 reader 按 id 路由响应；测试别手动 export LIBLIUI_EXPECT_PNG=1；canvas_agency 原 1350x780 断言是旧 1.5x 残留（demo 固定 900x520）已按比例校验，preview 的 wait(7) 临界超时已放宽到 10s。
  - **前人经验参考**：Chubby 锁服务与租约超时 <https://www.usenix.org/legacy/events/osdi06/tech/full_papers/burrows/burrows_html/index.html>、Kleppmann 分布式锁 fencing 与时钟假设分析 <https://martin.kleppmann.com/2016/02/08/how-to-do-distributed-locking.html>、etcd lease 授时与续约设计 <https://github.com/etcd-io/etcd/blob/release-3.5/client/v3/lease.go>（对应本地 steady_clock TTL 租约与断连释放）、Kubernetes API resourceVersion 乐观并发与过期 410 重同步 <https://kubernetes.io/docs/reference/using-api/api-concepts/>（对应 expected_seq 冲突 -32009 与 events.dropped 重同步快照）、MCP transports 请求/通知分流与取消 <https://modelcontextprotocol.io/specification/2025-06-18/basic/transports>、LSP 3.17 消息/取消规范 <https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/>（对应双队列与按 id 路由）、send(2) 非阻塞部分写与 EAGAIN <https://man7.org/linux/man-pages/man2/send.2.html>、libuv uv_shutdown 半关写语义 <https://docs.libuv.org/en/v1.x/stream.html>（对应 close_after_flush 先写完再半关）。
- 景后端审计 R10（常驻 CURLM 连接池、高速 SSE 词法解析与 delta 合批）核心口径、踩坑与前人经验（2027-01-01，已推送）：
  - **常驻 CURLM reactor 模型（`src/net/http.cpp`）**：进程级单例 reactor 线程独占 `CURLM*`（连接缓存、DNS、SSL session 缓存默认在同一 CURLM 的 easy handle 间共享），另配 `CURLSH`（带分槽锁回调）显式共享 `DNS` 与 `SSL_SESSION`；跨线程只往 `inbox_`（mutex）投 `shared_ptr<Job>` 并写 non-blocking `eventfd`（作为 `extra_fds` 传 `curl_multi_poll`）唤醒，**绝不在跨线程调 `curl_multi_add_handle/remove_handle`**，也**不给 `curl_multi_poll` 传负 timeout（返回 `CURLM_BAD_FUNCTION_ARGUMENT` 导致空闲忙转，曾踩）**；`curl_multi_wakeup` 受 `ENABLE_WAKEUP` 编译宏约束故用 eventfd 更稳。`remove_handle` 只在 reactor 主循环（非 libcurl 回调栈内）调用；`CURLMsg*` 先拷 `msg->data.result` 再 remove/getinfo；easy handle `curl_easy_reset` 入池复用（≤32）。HTTP/2 用 `CURL_HTTP_VERSION_2TLS`（本机 libcurl 8.24 已确认开启 HTTP2 与 AsynchDNS）、`CURLOPT_TCP_NODELAY=1`、`Expect:` 空头禁 100-continue、`CURLOPT_DNS_CACHE_TIMEOUT=300`、`NOSIGNAL=1`。
  - **回调线程与结果语义**：同步 `perform`/`http_stream` 的 `on_chunk`、`on_headers`、`cancel` 全部在**调用者线程**执行（reactor 只 push 字节进 `job->items` 队列，调用线程 swap 后按序回调；CV 每 5ms 超时检查 cancel 谓词）——所有用户代码零跨线程跑在 reactor 上。结果码：`aborted_by_cancel` 返回 `LIBLIUI_RESULT_PLATFORM`（非 OK）；纯 `caller_stop`（`on_chunk` 返 false 短路）返回 `LIBLIUI_RESULT_OK` 带已收 status/headers。`capture_body=false` 仅跳过 2xx SSE 的 `response->body` 缓存（非 2xx 错误体与非 SSE JSON 保留，`perform_openai_stream` 已设 `capture_body=false`）。`libliui_net` 单独 `SOVERSION=1`（SONAME `liblibliui_net.so.1`），`http.h` 新加 `connect_timeout_ms/idle_timeout_ms/capture_body/on_headers` 与 eventfd 异步句柄 API `libliui_net_async_start/event_fd/read_event/cancel/destroy`（事件 1=chunk、2=done、3=header，队列与 eventfd 计数在锁内严格配对，fd 在 `~AsyncState` 关闭）。
  - **踩坑红线（R10 实测验证）**：① **保留 `perform_openai_stream` 收到 `[DONE]` 立即 `return false` 短路**——R4 测试 `R4 [DONE] short-circuits stream immediately without hanging for server close` 硬要求不等 close（H2 下 remove 单流本就不关连接，真实线上 3/3 `new_connects=0` 全复用 H2 连接）；② 16ms/4KB 合批放在 `examples/jing/delta_coalescer.hpp` 接 `run_bridge_model`（`run_once` 后立即 `flush_now()`），**不能放进 `perform_openai_stream`**（`agent_test` 有 `content_deltas == 2` 直连次数断言）；合批必须是 **throttle 而非 debounce**（窗口起点 `last_flush_` 固定不随新 delta 顺延），leading 首条直发 TTFT 零损，切勿在 flush 时误清窗口状态导致下一条又直发；③ SSE 词法快路径 `process_event_fast` 必须先用局部变量收齐再一次性提交，遇 `usage/error/title/server_tool_*` 返回 false 无副作用回退原 DOM；④ `usage_ledger` 19 列占位符 `?` 必须精确 19 个（曾少写 1 个导致所有台账 INSERT 静默失败），schema `session_schema_version=5` 加 `dns_us/tcp_us/tls_us/ttfb_us/total_us/new_connects` 六列，web_search（每 query 一行）与 web_fetch 也记 `pending_ledger_` 随回合末 flush；⑤ `web_search` 多 query 已改 `std::async` 并发，测试并发加速时假服务器必须支持多连接并发（单线程 accept+sleep 会把客户端并发变串行假象）。
  - **前人调研参考**：libcurl 官方 `curl_multi_add_handle` man（CURLM 拥有共享连接缓存、跨 easy handle 共享 DNS）<https://curl.se/libcurl/c/curl_multi_add_handle.html> 与 `CURLSHOPT_SHARE` man（单 CURLM 内建共享 DNS）<https://curl.se/libcurl/c/CURLSHOPT_SHARE.html>；`curl_multi_remove_handle` man（绝不可在回调内 remove）<https://manpages.debian.org/experimental/libcurl4-doc/curl_multi_remove_handle.3.en.html> 与 Daniel Stenberg 官方回信（`CURLMsg*` 在 remove/cleanup 后失效须先拷字段）<https://curl.se/mail/lib-2007-01/0001.html>；`curl_multi_wakeup` man（只唤醒 poll 对 wait 无效）<https://manpages.debian.org/bookworm/libcurl4-doc/curl_multi_wakeup.3>；NVIDIA kvikio `MultiPollReactor` 架构 <https://docs.rapids.ai/api/libkvikio/26.08/classkvikio_1_1detail_1_1multipollreactor.html>；openai-python `_streaming.py`（H1 drain 与 H2 关流保连接差异）<https://github.com/openai/openai-python/blob/main/src/openai/_streaming.py>、eventsource-parser（跨 chunk 边界处理）<https://github.com/rexxars/eventsource-parser>、async-openai PR #543（`[DONE]` 需在 JSON parse 前判断）<https://github.com/64bit/async-openai/pull/543>。
- 景后端审计 R9（增量事件溯源历史、artifact 引用 GC 与单写者收口）核心口径与踩坑（2027-01-01，已推送）：
  - **schema v4 与增量历史**：`session_schema_version=4`、`archive_schema_version=4`（版本不符删库重建时同步删 `blobs/` 与 `archive/blobs/` 防孤儿 blob；归档库版本不符删归档时也清 `archive/blobs`）。新增 `session_messages`（append-only，`PK(session_id,msg_seq)`，含 `msg_id` UUID、`is_barrier`/`barrier_kind`）、`history_snapshots`（`base_history` 存 ZSTD 压缩后的**完整目标历史**快照）、`artifact_refs` 三表与归档对应表；`session_state.history` 只写 `"[]"` 占位，`base_snapshot_id`/`head_msg_seq` 作游标。`append_or_barrier_tx` 纯追加只插新行，compact/截断写屏障行+完整目标历史快照并切 `base_snapshot_id`（因 compact 会原地改写尾部保留 tool content，不能只存前缀增量）；重放 = 基线完整快照 + `msg_seq > snapshot.msg_seq AND is_barrier=0` + `repair_tool_pairing`。**指纹缓存必须绑 `persisted_hash_version_ == cur_version`**，否则跨实例写入后拿旧指纹 diff 会分叉；hash 在 `store_lock` 外预计算（10MB 历史 P95 实测 0.0478ms，锁内算曾 81.31ms）。冲突保留 disk 用 `force_version_bump` 只升版本不插行；内容不变零写入不升版本。Python 测试用 `tests/jing/history_replay.py` 重放读取（本机有 `zstandard` 模块可解 JZ2）。
  - **跨进程 flock 与写者锁铁律**：`examples/jing/file_locks.hpp` `FlockGuard` 进程内按路径共享 fd 防同进程自死锁、fd 带 `O_CLOEXEC`，**registry 必须核对 `owner_pid == getpid()`**（否则 fork 子进程继承缓存误判已持锁绕过跨进程 flock！）。`SessionStore::open` 在**任何 `sqlite3_open_v2` 与删库重建之前**取 `<root>/jing-writer.lock`，析构/移动赋值先 `close_session_db` 再释放 `writer_flock_`。抢 `jing.lock` 前的设置探测必须走 `SQLITE_OPEN_READONLY` + `PRAGMA query_only=ON`（`main.cpp` `read_setting_readonly`），绝不能 `SessionStore::open` probe（否则后来者撞写者锁提前退出走不到原实例锁分支）。后来者路由：`run_rpc_mode` 撞 `single writer lock held` 且有 `rpc-server.sock` 自动 `run_rpc_server_relay` 接入 owner（`test_jing_shared_state.py` 已断言 local 进程 `/proc/<pid>/fd` 无 `jing.sqlite3*` 句柄）；若普通 GUI 直写先开（无 socket）且无 daemon socket 可 relay，后来进程明确报错退出不双写。
  - **artifact_refs 与备份**：`artifact_refs` 在 `append_or_barrier_tx` 同事务登记（扫 JSON `artifact_id`/`artifact.id`/嵌 JSON 串/`artifact_id: <32hex>` 且先查 `artifacts` 存在）；`delete_artifact`、宽限 GC（`gc_unreferenced_artifacts(grace_ms)`，挂 `archive_idle_sessions` 入口 10min 节流，env `JING_ARTIFACT_GC_GRACE_MS` 默认 1h，unlink 在锁外）与冷归档 `hot_refs` 全部查 `artifact_refs`+`events`+`archived_events`（删会话只删本 sid 的 refs 行，多会话共享引用互不误删）。已删 GUI/RPC 启动截屏只留 2 张的硬删逻辑；配额满不再把 text 列砍成预览（保留全文可 FTS 搜，仅 preview 放提示），text 去重先于配额检查。Git 备份与轮转共用 `<repo>.lock` 跨进程 flock（`git_repo_flock_path` 在同级固定路径防 bare rename 移锁），`before_tool` 改 `tool_checkpoint_merger.hpp` 后台 jthread 合并提交（回合线程只投递）；state 备份独立 `.state-backup.lock` 并用 `sqlite3_backup_init` 从同一连接导出 main+archive 后同临界区克隆 blobs（`FICLONE` reflink 替代按 size 硬链接）+ `manifest.json`。
  - **前人调研参考**：SQLite Online Backup API 一致读事务（`sqlite3_backup_init`/`step` 在单一源连接快照内拷贝，不阻塞并发读、不能在已有写事务中混用备份目标写锁）<https://www.sqlite.org/backup.html> 与 SQLite 论坛对备份/在线复制一致性的讨论 <https://sqlite.org/forum/forumpost/326afb0db6ee38e2>；Linux `flock(2)` 以 open file description 为单位、fork 后父子共享同一 OFD 锁、同进程两次独立 `open` 会互相排斥的语义（对应 FlockGuard 进程内共享同一 fd + `O_CLOEXEC` + fork PID 校验设计，参考 flock 进程边界分析 <https://github.com/Mikedan37/BlazeDB/issues/412>）；`FICLONE` reflink 克隆与 `copy_file_range` 的语义差异（reflink 不共享后续写入块，独立于跨备份按 size 硬链接导致的互相污染风险）实践参考 <https://github.com/stablyai/orca/issues/19856>。
- 景存储/工具健壮性（2026-12-23）：会话主库以 `PRAGMA user_version` 标识
  实验 schema，版本不匹配直接删除重建（不做迁移兼容）；ToolStore 新建先写
  隐藏临时目录再整体 rename，更新先归档再提交脚本/manifest；jobs 的
  `start_job` 校验 owner，结果超过 8 MiB 拒绝持久化。当前只做实验项目，
  后续 schema 变更允许直接丢弃旧数据。
- 景功能提议批次（2026-12-23）：已实现 tool_rollback/tool_test、统一任务
  中心（shell + 备份/恢复 jobs）、记忆与待办面板、操作账本时间线/只读重放、
  backup_compare 双备份比较、周期/暂停/恢复/编辑定时器、
  session_search 的 channel/kind 过滤、session_compare 分支比较和冷归档
  管理面板（提交 16688d8..185502c）；完整 Debug 166 项与 Release 相关 8 项
  通过，UI 相关测试在无 Wayland 环境按机制 Skipped。
- Kimi/Moonshot 兼容（2026-12-23）：按 OpenAI Chat Completions 与 Kimi Batch
  API 官方文档实现。模型切换到 `kimi-*` 时使用 `kimi_endpoint`/Bearer
  `kimi_api_key`，不发送 DeepSeek 账号头；设置“账号”页在 DeepSeek 登录下方
  保存 `app_settings.kimi_api_key`；usage 归一化
  `prompt_tokens_details.cached_tokens` 与 `cache_write_tokens`，Kimi 摘要
  使用 `low` 并开启 usage。Batch 客户端（`examples/jing/kimi_batch.*`）支持
  JSONL 上传 `/v1/files`、创建 `/v1/batches`、查询、下载输出/错误文件；
  `kimi_batch` Agent 工具汇总 usage 并标记 `batch=true`、
  `billing_multiplier=0.6`。官方来源：
  <https://platform.kimi.com/docs/guide/use-batch-api>、
  <https://platform.kimi.com/docs/pricing/batch>、
  <https://www.kimi.ai/zh-hans/academy/best-practices-for-context-caching>。
  已知边界：Batch 异步且缓存命中 best-effort；输入去掉 stream 字段；未做真实
  Kimi key 端到端调用，当前用本地假服务回归协议与计费汇总。
  Kimi 缓存（2026-12-23）：官方说明缓存按请求前缀匹配，system/tools/历史
  保持完全一致，动态状态放末尾；命中价为未命中价 1/10，5m 写入同未命中价、
  1h 写入约两倍，命中免费按原 TTL 续期，TTL 一旦写入锁定、5m 与 1h 不互通，
  按组织隔离、按块存储、不支持显式断点。实现 `prompt_cache_options`
  `{"mode":"implicit","ttl":...}`，默认 1h（`JING_KIMI_CACHE_TTL=5m` 可调），
  K3 才发送；摘要请求复用 system/tools/历史前缀并带相同 TTL。
- 景模型思维链回传与流超时（2027-01-01，`DS-A1`/`DS-A2`）：DeepSeek 与 Kimi 的
  历史 assistant `reasoning_content` 均保留在 `history_` 并在后续带 tools 请求中
  完整回传（SSE 解析器统一写入 `message.reasoning_content`，主循环
  `rebuild_messages` 不再按 provider 剥离；仅纯文本压缩摘要请求剥离）。模型流请求
  不再使用 `http_timeout_ms` 作 120s 总时长硬顶，改用首字节前活性超时（默认 600s，
  `JING_MODEL_FIRST_BYTE_TIMEOUT_MS` 可调）与流空闲超时（默认 300s，
  `JING_MODEL_STREAM_IDLE_TIMEOUT_MS` 可调，按收到响应体字节含 keep-alive 计时），
  总兜底上限 1 小时；`http_timeout_ms` 仍用于非流式短请求。零公共 ABI 变更。
  真机 DeepSeek 存量无思维链历史回传边界尚待在临时状态目录实测确认。
- 景模型终止语义与重试韧性（2027-01-01，`DS-A3`/`DS-A4`）：主循环读取
  `finish_reason`：`content_filter` 先报计费 usage，再发 error 事件（UI/窗口在 error
  分支清理 `live_assistant_` 撤回未落盘流式预览，会话只写拒答提示 error 条目，不入
  模型 `history_`、不执行工具、不盲重试）；空响应 `EMPTY_RESPONSE` 作为可重试失败
  处理且不写空 assistant 历史；`finish_reason=length` 时纯文本保留已生成部分并提示
  截断，残缺 JSON 参数工具调用不执行（`before_tool` 也不触发）但按 `tool_call_id`
  补齐“未执行”配对 tool 结果供模型下步修正（最多自动重试 2 次防循环）。重试优先用
  `ModelRequestDiagnostics`（`perform_openai_stream` 第 5 个可选指针参数传出 HTTP
  状态码/`Retry-After`/`request_id`/`trace_id`/传输错误类型，`main.cpp` 模型 lambda
  调用后经 `record_model_diagnostics` 写回本 Agent，fake `ModelFn` 不写诊断时回退
  旧文本判断以保持兼容）判定是否重试，不再纯靠扫错误字符串数字；尊重 `Retry-After`
  （≤120s 封顶），本地退避封顶 `model_retry_max_backoff_ms`（默认 15s）+ 10% 随机
  抖动；重试前 UI 发 `model_retry` 事件清理 `live_assistant_` 防止半截回复叠加。
  `model_retry_limit` 默认仍为 2（可用 `JING_MODEL_RETRY_LIMIT` 调高）。
- 景错误码中文分类与认证方式选择（2027-01-01，`DS-A5`）：模型非 2xx 错误在保留
  `模型 API 返回 HTTP <code>` 前缀下附中文原因（401 鉴权失败、402 余额不足、403 权限、
  400 审核拦截/参数、429 限流、5xx 服务异常）与有界详情/`request_id`。`ModelRequestDiagnostics`
  内存记录 `used_account_token`（禁写日志）；模型 lambda 收到 401 时调用
  `DeepSeekAccount::invalidate_rejected_token`（锁内比对当前 token 与被拒 token 完全一致
  才清除内存与持久化 token，防旧请求迟到 401 误删新登录；写入 `auth_invalid_reason`，
  重新登录/退出时清除），UI 账号页与 World `jing.settings.account.error` 在无其它错误时
  展示该失效提示。新增认证方式设置键 `app_settings.deepseek_auth_mode`
  （`auto`/`account`/`api_key`，UI 在设置→账号提供“自动/仅账号/仅 API Key”按钮，
  World 按钮 ID 为 `jing.settings.auth_mode.auto` / `.account` / `.key`，`value="当前"`
  标记选中项），模型 lambda 每次请求前读取填入 `AgentSettings.auth_mode`，由
  `build_model_request` 统一过滤凭据（`api_key` 模式绝不发账号 token 头，`account` 模式
  无凭据本地拒绝不发请求并给明确中文提示）。为支持模型 worker 线程读取设置，给
  `SessionStore::app_setting` 补上了与 `set_app_setting` 一致的 `recursive_mutex` 读锁。
- 景网页抓取与搜索增强（2027-01-01，`DS-B2`）：新增内置工具 `web_fetch`
  （POST `fetch_endpoint`，默认 `https://api.deepseek.com/v1/tools/fetch`，环境变量
  `JING_FETCH_ENDPOINT` 可覆盖；参数 `url` 必填、可选 `max_bytes` 默认 20000/范围
  1000–100000；独立 60s 超时、关重定向、复用 `append_auth_headers`，返回干净
  Markdown 与不可信提示，不需 shell 审批；校验 http(s)、≤8192 字符且禁止 userinfo
  `@` 凭据）。`web_search` 新增可选参数 `count`（1–50 默认 10）、`ori_question`
  （原始问题意图提示）、`need_content`（true 时附正文节选 ≤4000 字节），`summary`
  截断从 800 字节改为 2400 字节（修复 600–800 字中文长摘要被砍成约 260 字的问题），
  合并来源上限为 `max(10, count)`；工具描述补充 `site:` 等搜索语法说明。
- 景原生会话标题与摘要治理（2027-01-01，`DS-B3`/`DS-B4`）：`ChatCompletionStream` 解析
  最后一个 chunk 的 `delta.title` 写入 `result["title"]`；`Agent::run_turn_impl` 仅在
  **首轮且历史中尚无 assistant 消息的首个模型请求**设置 `request["title"]={"enabled":true}`
  （工具循环后续 step 及后续轮次均不重复开启），拿到非空 `title` 后通过可选回调
  `AgentSettings.native_title` 通知上层调 `SessionStore::rename_session`（内部带
  `recursive_mutex` 锁、自动同步 `current_title_` 并截断单行 80 字节），RPC 用
  `store.current_id()`、窗口工厂按各 Agent 的 `tag->id` 绑定避免后台会话串改标题；
  未返回标题（如拒答）时不回调沿用原 24 字占位兜底。压缩摘要（DS-B4）**保留与主请求
  一致的 `tools` schema 以维持 `system+tools` 前缀缓存命中**（原设计刻意如此，不能删
  tools），但改为 `tool_choice: "none"` 强制模型在摘要时不调用工具，并将 `max_tokens`
  从硬编码 2048 改为可配置 `summary_max_tokens`（默认 8192，环境变量
  `JING_SUMMARY_MAX_TOKENS` 1024–65536 可调）。
- 景 `latest_reminder`、凭据 origin 守卫、匿名 `user_id` 与客户端 UA（2027-01-01，
  `DS-B5`/`DS-B6`）：`latest_reminder` 内容格式为 `YYYY-MM-DD,星期X,,App,中文`（本地
  `localtime_r` 日期，无秒时间戳）。**只有 `model_supports_latest_reminder` 为真的模型**
  （白名单 `deepseek-flash` 与 `deepseek-flash-*`）才在新增真实 `user` 消息（含排队追加
  消息）写入 `history_` 时紧前方配对持久化一条 reminder，字符串在该轮创建时固定
  （跨天不改写历史 reminder 以保前缀缓存）。`context_history` 字节预算自动计入 reminder，
  并扩展跳过开头后一条非 `user` 的孤儿 reminder；`rebuild_messages` 按当前 `active_model`
  动态过滤（Kimi、`reminder_disabled_for_turn` 回合开关、不支持 reminder 的 `active_model`
  含 fallback 切换场景、以及后一条非 `user` 的孤儿一律跳过）。内层重试循环若收到错误文本
  含 `latest_reminder` 且含 `400`/`unavailable`，置 `reminder_disabled_for_turn=true` 并
  重建 `request["messages"]` 立即 `continue` 重试一次，不消耗 `model_retry_limit`。
  **线上真实 API 实测结论（2027-01-01）**：`deepseek-flash` 带 reminder + 末尾 `role: system`
  返回 200；`deepseek-v4-pro` 带 reminder 返回 **400**（`The latest_reminder message is
  unavailable for model deepseek-v4-pro`），不带 reminder 仅末尾 `system` 返回 200（故末尾
  动态 `system` 状态块保留不改）。凭据 origin 守卫 `endpoint_allows_account_token`（`agent.hpp`
  导出纯函数）：仅 `https` 下 `deepseek.com` 或 `.deepseek.com`（长度 13 后缀比较，剥离端口）
  或 `http` 下 `127.0.0.1`/`localhost` 放行，拒绝任何 `@` userinfo 与明文非回环 http；
  `build_model_request` 非 Kimi 路径对携带 `account_token` 但不满足 origin 的 endpoint 在
  本地直接返回中文错误（不发网络包，提示改“仅 API Key”或网关专用 key）。模型与 `web_search`
  请求 `User-Agent` 统一改为 `libliui-jing/0.4 (Linux; Wayland)`（移除伪装 Chrome UA）。
  稳定匿名 `anonymous_user_id`（`"jing-"` + 32 hex）持久化在 `app_settings.anonymous_user_id`
  （`ensure_anonymous_user_id` 在 RPC `run_rpc_mode` 与窗口 `app.session_store` 就绪后统一
  赋给外层 `settings.anonymous_user_id`，保证窗口模型 lambda 拷贝外层 `settings` 也能拿到），
  非 Kimi 请求顶层发送 `request["user_id"]`，Kimi 绝不携带。另实测确认：`delta.title` 确实在
  最后一个 SSE chunk 的 `delta.title` 返回（值为中文标题字符串），`user_id` 顶层字段线上 200
  接受，`x-ds-request-id` 响应头与 `usage.prompt_cache_hit_tokens`/`prompt_cache_miss_tokens`
  线上真实存在（供 `DS-B7` 使用）。
- 景可观测性与缓存命中率口径（2027-01-01，`DS-B7`）：`perform_openai_stream` 一开始
  即预填 `diagnostics->used_account_token`（覆盖传输失败/超时等无 HTTP 响应头的提前返回路径，
  仅内存使用），`request_id` 依次提取 `x-ds-request-id` → `request-id` → `x-request-id` →
  `x-deepseek-request-id`，`trace_id` 提取 `x-ds-trace-id`（后备 `x-trace-id`）；非 2xx 错误
  附 `request_id` 与 `trace_id`。`Agent` 内新增 `turn_attempts_`（`last_turn_attempts()` 只读
  访问）与 `turn_failed_attempts_`：每次 `model_(request)` 后保存一份清空 `used_account_token`
  的诊断快照（含成功、重试与最终失败），回合开始清空。`usage` 事件 JSON 新增 `request_id`、
  `trace_id`、`turn_attempts`、`turn_failed_attempts`，且 `cached_prompt_tokens` 优先取
  `prompt_cache_hit_tokens` 再回退 `prompt_tokens_details.cached_tokens`；`model_retry` 文本
  附 `request_id`/`trace_id`；最终失败 `error` 事件文本兜底补齐 `request_id`/`trace_id`。
  GUI `App` 回合统计 meta 条目：缓存命中率分母优先用 `hit + miss`（有 `prompt_cache_miss_tokens`
  时），否则回退 `prompt_tokens`，显示 `缓存命中 X (Y%)`，并在有失败尝试时附 `失败尝试 N 次`、
  末尾附 `request_id <最后一次 usage 的 ID>` 方便用户复制报障。
- 景 `/models` 动态模型目录与模型能力快照（2027-01-01，`DS-B1` 与轻量 `ARCH-2`）：新增内部
  模块 `examples/jing/model_catalog.hpp/.cpp`（已加入 `libliui_jing` 与
  `libliui_jing_agent_test` 源列表）。`ModelCatalog` 拉取 `GET /models`（URL 由聊天
  `endpoint` 去掉末尾 `/chat/completions` 推导 `/models`，或环境变量 `JING_MODELS_ENDPOINT`
  覆盖；鉴权带 `x-dsh-auth-token` 账号头或 `Authorization: Bearer` API key，UA 为
  `libliui-jing/0.4`，超时默认 5s 可通过 `Options.timeout_ms` 调），解析 `id`、`name`、
  `context_window`、`max_output_tokens`、`input_modalities`（含 `image` → `supports_image`）、
  `effort.supported_levels`/`default_level` 及 `api_capabilities.anthropic_messages`。
  缓存以 `credential_cache_key`（FNV-1a 64 位不可逆哈希 `ck_<16hex>`，**绝不存明文 token**）
  分桶隔离不同凭据；TTL 默认 10 分钟（`Options.max_age`），失败/空列表保留原缓存，失败冷却
  默认 30s 防高频重试；磁盘缓存写 `<JING_STATE_DIR>/model_catalog_cache.json`（临时文件
  rename 原子替换、`0600` 权限、`version:1` JSON，仅含哈希键与模型元数据）。后台刷新由
  `CatalogRefreshWorker`（`std::jthread` RAII，`cancelled` 绑 `stop_token`）异步执行，GUI 在
  `drain_events` 30s 节流触发，RPC 启动触发一次，主线程绝不阻塞。`ResolvedModelProfile`
  （`resolve_profile`）按远端缓存 > 内置目录（`deepseek-flash` 带视觉/1M，`deepseek-v4-pro`
  纯文本/1M，内置 Kimi `kimi-k3.1-pro`）> 保守默认解析能力，未知手填模型 `context_window=0`。
  `AgentSettings.context_window_provider` 把目录 `context_window` 接入 `Agent`（私有方法
  `effective_context_window()` 替代原 `settings_.context_window_tokens` 全部 9 处直接使用，
  返回 0 回退用户配置）。模型菜单改为 `App::available_models()` 动态渲染（目录模型 + 内置
  Kimi + 当前选中模型去重保序，支持视觉的模型右侧带“视觉”角标；菜单矩形按 `model_count`
  动态伸缩，分组间距遵循标签距上组 28px/距下组 24px），World 节点 ID 保持
  `jing.model_option.<model_id>` 稳定不变，删除写死 `kDeepSeekModels` 数组；World `model.set`
  与 `jing.model_option.*` 以及 RPC `settings.set` 统一用 `jing::is_valid_model_id` 校验
  （非空、≤128 字节、仅 `[A-Za-z0-9_.:/-]`），允许显式手填目录外合法 id。`fallback_models`
  切模型修复：`Agent` 切 `active_model` 时同步 `request["messages"] = rebuild_messages(true)`
  按新模型过滤消息（如切到 Kimi 剥离 `latest_reminder`），RPC 与窗口两处模型 lambda 按
  `request["model"]` 校正 `current.provider`（`kimi-` 前缀 → `kimi` 否则 `deepseek`），
  使 `build_model_request` 同步切换 `kimi_endpoint`/`kimi_api_key` 或 DeepSeek endpoint 凭据。
- 景图片按模型能力开启、像素预算与量子 offload（2027-01-01，`DS-C1`）：`AgentSettings`
  新增 `image_input_mode`（`"auto"` 默认按 `image_capability_lookup`（接 `ModelCatalog`
  `resolve_profile().supports_image`）判断模型视觉能力，`"on"`/`"off"` 强制开关，由环境变量
  `JING_MODEL_IMAGE=auto/1/0` 对应控制）、`image_detail`（默认 `"high"` 实测识别准确；
  `JING_MODEL_IMAGE_DETAIL` 支持 `low/high/auto`，`auto` 不传 detail 字段）、`image_max_side`
  （默认 **1302**，`image_budget_dimensions` 等比缩放绝不放大，总像素 ≤1302² 对应官方约
  1024 token 网格且满足 15 张以上 <4096 边长限制）、`image_keep_recent_max=20`/
  `image_offload_quantum=10`/`image_inline_byte_budget=20 MiB`/`image_max_single_bytes=32 MiB`
  与 `tool_result_images=true`。`Agent::encode_media_messages(messages, model)` 改为公开
  方法（只改发送副本不改 `history_`）：支持 `user` 与 `tool` 消息 `media` 转标准
  `image_url` content parts（保留 `tool_call_id`）；**绝不向 `assistant` 消息放图**（有 `media`
  直接剥离）；纯文本模型或 `off` 模式统一把图片转成固定模板文本占位（含 `artifact_id`、
  尺寸、`mime` 与原因说明，content 保持字符串）；artifact 已被清理或读取失败**不再报错卡死
  回合**，优雅降级为文本占位。内置编码路径（`settings.media_encoder` 未设置时）对 ≤2 MiB 且
  未超 `image_max_side` 的 PNG/JPEG/WebP **原字节直传**（零重编码字节完全不变），超大图或
  `image/bgra8` 用 libpng/turbojpeg 解码（PNG alpha 按白底合成）再调公开 C API
  `libliui_desktop_encode_bgra8`（box filter 缩放 + turbojpeg quality 85 JPEG）得到确定性字节，
  结果缓存在 `media_part_cache_`（跨请求 part JSON 字节级一致）；显式设置了 `media_encoder`
  时尊重外部自定义 adapter。分阶量子 offload 维护单调集合 `offloaded_images_`：未 offload
  图片数超 20 张时一次批量 offload 最旧一批使剩余降至 `W-Q=10` 张（后续追加到再次超 20 张前
  保留集不变、不逐张抖动，已 offload 的绝不回退），字节超预算时从旧到新释放至 75% 水位。
  工具循环中 `desktop_observe` 返回含 `artifact_id` 与 `media.mime` 的图片时自动给 `tool` 消息
  挂上 `media` descriptor 引用（持久化只存引用不含 base64），`desktop_observe` 工具结果里的
  图片现在能直接喂给视觉模型看。RPC `prompt_image_attachment` 读取图片时解析 PNG/JPEG/WebP
  文件头填入 descriptor `width`/`height`（占位显示真实尺寸而非 `0x0`）。CMake 为
  `libliui_jing`/`libliui_jing_agent_test` 链接 `PNG::PNG`、`libliui_desktop` 与
  `PkgConfig::DESKTOP_TURBOJPEG`。**线上真实 API 重大发现与补充**：`deepseek-v4-pro` 不仅不
  支持 `latest_reminder` 和视觉，**也不支持 `title.enabled` 原生标题**（二分实测：v4-pro 裸
  文本 200，仅加 `title.enabled` 返回 400 `title generation feature ... unavailable`，报错
  文案虽并列 `deepseek_web_search` 但景并未发送该工具）。新增 `model_supports_native_title`
  白名单（`deepseek-flash` 系）控制首轮 `title.enabled`，并在重试循环加入收到 `title` 相关
  400 `unavailable` 时移除 `title` 立即重试一次（不耗 `model_retry_limit`）的兜底自愈。
- 景 Files API 上传与 `file_id` 复用治理（2027-01-01，`DS-C2`）：新增应用层模块
  `examples/jing/deepseek_files.hpp/.cpp`（已加入 `libliui_jing` 与 `libliui_jing_agent_test`）。
  `DeepSeekFileStore` 用 `libliui_net`（已支持 `DELETE` 与 `POSTFIELDSIZE_LARGE` 二进制 body，无需改底层 ABI）
  手写 `multipart/form-data`：字段顺序严格为 `expires_after[anchor]=created_at` →
  `expires_after[seconds]`（默认 7 天 604800 秒，合法 3600–2592000）→ `purpose` → **`file` 最后**
  （满足官方 `purpose` 必须在 `file` 前的硬约束）。`files` 地址由 chat endpoint 去掉
  `/chat/completions` 推导并拼 `/files`（或环境变量 `JING_FILES_ENDPOINT` 覆盖）。本地索引持久化在
  `<JING_STATE_DIR>/deepseek_files_index.json`（`0600` 权限、原子 rename），缓存分桶 `scope` 为
  `file_scope_key`（对 `/files` URL + 凭据算 SHA-256，**不含明文 token/key**），条目键为
  `sha256(bytes) + ":" + purpose`（`content_key_for`），实现**不同 endpoint/凭据/purpose 绝不混用缓存**。
  本地复用期在到期前 `refresh_margin_seconds`（默认 **3600 秒 = 提前 1 小时**）主动重传；并发同一
  `(scope, content_key)` 上传通过 `InFlight` 条件变量做 **singleflight** 合并（锁外等待、leader 内二次查缓存）。
  上传策略（借鉴 DSH `llm-deepseek`）：配额错误由 `is_files_quota_error` 按 detail 中 `quota/storage/...`
  关键词识别（不死绑 HTTP 码），触发 `reclaim_oldest_owned` 只删除**本地索引记录过且文件名以 `"jing-"` 开头**
  的最旧 `quota_cleanup_batch`（默认 50）个文件（远端 404 也清本地记录，绝不删用户其它来源文件）后重试；
  429 按 `Retry-After` 头（封顶 15s）与 `upload_retry_delay_ms` 较大值有限等待重试；每次上传总尝试次数
  严格 ≤ `1 + upload_max_retries`（默认共 3 次）。连续网络超时达阈值后启动 **1,2,4,8…（封顶 64）指数退避
  跳过窗口**（`should_skip_upload_by_backoff` 消耗跳过名额），上传成功清零退避。
  `Agent` 侧集成：`settings.file_store` + `file_upload_context()`（每次上传回调读取最新凭据与
  `deepseek_auth_mode` 认证模式过滤、非官方 origin 拦截账号 token）与 `image_file_mode`（`"auto"` 默认启用、
  `JING_IMAGE_FILE_MODE=inline` 强制内联）。`encode_media_messages` 改为**两遍式装配**：先生成每图确定性
  内联 part（缩放编码结果与 C1 一致），再对保留图片统一 `ensure_uploaded`——**只有全部图片上传成功才统一
  使用 `{"type":"file","file_id":"..."}` 块**（OpenAI Chat Completions 官方格式，顶层 `file_id`），
  **任一张上传失败/退避跳过/不支持 `/files` 则整份请求统一回退内联 base64（绝不混用）**。模型请求若返回
  `is_stale_file_id_error`（file 词根 + 不存在/过期/invalid 关键词），`run_turn_impl` 调用
  `invalidate_rejected_files`（**错误文本点名哪个 `file_id` 就只失效哪个，未点名失效本次用过的全部**），
  重新 `rebuild_messages` + `encode_media_messages` 重传并整份重试**一次**（每 step 一次，不耗重试配额）。
- 景文档解析问答（2027-01-01，`DS-C3`）：`deepseek_files` 新增 `infer_file_purpose`/`document_mime_for_filename`/
  `max_upload_bytes_for_purpose`/`validate_document_file_input`/`owned_remote_filename` 与
  `DeepSeekFileStore::list_remote_files`（`GET /files?limit=1000&order=desc&purpose=...` 分页）、
  `ensure_parsed_document_uploaded`（文档专用防重复计费上传：本地缓存按 `content_key` 含 `purpose`
  命中直接复用；未命中最多发 **1 次**实际上传请求，`upload_max_retries` 只对 **429** 额外重试至多 1 次；
  遇网络超时/断流/408/5xx/客户端取消等“服务端可能仍在后台解析”的模糊失败**绝不盲目重传**，而是等 1s 后
  调 `GET /files` 按 **`filename` 完全一致 + `bytes` 字节数相等 + `created_at >= attempt_started - 120s`** 三重条件
  认领最新匹配记录写入本地索引，返回 `recovered_from_remote_list=true`；认领不到才返回中文失败说明，
  明确 4xx 上传失败直接报错不查重）。远端上传文件名统一规范为 `"jing-<hash12>.<ext>"`（保证 `jing-` 前缀
  纳入配额所有权追踪，非 ASCII 名安全转写）。purpose 推断规则：`PDF/DOC/DOCX/PPT/PPTX` 默认
  `text_recognition`（禁止对 PDF/Office 用 `user_data`，本地直接拦截防 400）；纯文本/代码/CSV/JSON/Markdown/
  `XLSX/XLS/EPUB/MOBI` 默认 `user_data`（官方免费转 Markdown）；显式 `rich_layout_recognition` 支持 PDF/Office/
  图片。大小上限预检：PDF/Office/解析类 100 MiB，`user_data` 文本/表格/电子书 32 MiB、图片 64 MiB。
  `Agent::prepare_document_media(file_path, purpose)` 读取原始字节并额外通过 `settings_.store_artifact`
  **把原始文件字节持久化保存到本地 artifact**（因官方远端原始文件与解析结果不可下载，本地必须可追溯），
  返回 `kind=AgentMediaKind::file` 的 descriptor（`metadata` 含 `file_id`/`filename`/`purpose`/`bytes`/`local_path`）。
  `agent_media_descriptor_json` 序列化非空 `metadata` 以持久化文档引用元数据。内置新工具 **`document_parse`**
  （参数 `path` 必填、`purpose` 可选 `auto/text_recognition/rich_layout_recognition/user_data`；默认开启，
  `document_parse_tool`/`document_upload_timeout_ms=300000` 即 **300s 超时**覆盖上传+解析 120s 上限）：
  工具内调 `prepare_document_media` 成功后将 descriptor 推入 `pending_document_media_` 并返回含 `file_id`
  的 JSON 说明，**不直接在工具内写 user 消息**（防止插在 `assistant(tool_calls)` 与 `tool` 结果中间导致 400）；
  工具循环在 `(void)append_pending_messages()` 之后、所有 `tool` 结果已配对完毕时再统一把队列合并为一条
  `role:"user"` 消息（`content` 为中文说明、`media` 为文档引用列表）`append_history_message` 入 `history_`
  （不 emit 用户气泡打扰 UI）。`encode_media_messages` 开头**先前置抽出 `kind=="file"` 项**单独生成
  `{"type":"file","file_id":...}` 块（与图片管线完全解耦），装配时放在 `content` parts 数组**最前**、text 在后
  （与官方示例顺序一致）；`provider=="kimi"` 或 model 以 `kimi-` 开头时转为文本占位（保留 file_id/文件名提示）；
  非原生图片的 DeepSeek 纯文本模型（如 `deepseek-v4-pro`）对 `text_recognition` 文档 `file` 块**仍然发送**
  （线上实测 v4-pro 读 `text_recognition` 文档返回 200）。单请求文档引用块数量上限 **16 个**（官方上限 20），
  超出时把最早的旧文档引用降为含 `file_id` 的文本说明防 400。RPC `prompt` 新增可选参数 **`file_path`** 与
  **`file_purpose`**：主循环先用 `validate_document_file_input` 做本地轻量预检（非法立即 RPC 报错），
  真正的上传解析放到 `spawn_turn_worker` 工作线程内执行（不阻塞 RPC 主循环），`QueuedPrompt` 携带这两个
  字段支持排队串行执行；上传失败发 `error`（title `文档解析失败`）与 `turn_finished` 事件并正常清理 `running` 状态，
  成功则将文档 descriptor 与图片 media 合并进 `run_turn_with_media` 首轮 user 消息发出。
- 景独立联网问答模式与云端 OCR 取舍（2027-01-01，`DS-C4`）：**A. 独立联网问答模式已完整实现**
  （不与传统 71 个本地工具混跑，因为官方硬规定 `deepseek_web_search`/`deepseek_read_url` 不能与其它
  `tools` 或 `title` 同开否则 400）。新增 `ModelDeltaKind::server_tool` 与 `AgentEventKind::server_tool`
  （枚举放末尾，`rpc_event_name` 映射 `"server_tool"`，RPC switch 持久化为 `process` 条目，窗口事件 switch
  追加到对话流 `Kind::process` 并更新状态栏，RPC/窗口两处 `delta_callback` 显式分支处理）。
  `ChatCompletionStream` 解析 `choice.server_tool_event`（`call_started`/`call_completed` 转人类可读进度如
  “正在联网搜索：query1、query2”/“正在读取网页：url”/“已完成联网检索：page.title”，`step_reasoning_done`
  不刷屏），并在带 `finish_reason` 的末帧 `delta.server_tool_calls` 与 `delta.annotations` 读取后写入
  `message` JSON（`ChatCompletionStream::response()`）。`AgentSettings.web_chat_mode`（持久化
  `app_settings.web_chat_mode` `"on"/"off"`，env `JING_WEB_CHAT_MODE=1` 可开启初始值）开启时
  `run_turn_impl` 顶部转入 `run_web_chat_turn_impl`：模型白名单 `model_supports_web_chat_tools`
  （仅 `deepseek-flash` 系，Kimi/v4-pro 本地拦截中文提示）；请求 `tools` **只放**
  `[{"type":"deepseek_web_search","name":"deepseek_web_search"},{"type":"deepseek_read_url","name":"deepseek_read_url"}]`，
  **不传本地工具、`title`、`tool_choice`、`web_search_options`、`response_format`**，带 `reasoning_effort`
  （`none` 走普通搜索/阅读链接，`low/high/max` 走深度思考搜索）与 `user_id`；历史取最近 40 条 user/assistant
  消息原样保留 `server_tool_calls`（含 `signature` 供服务端还原网页）并持久化回传（线上实测带
  `server_tool_calls` 的 assistant 历史无论是否声明联网 tools 均返回 **200**，联网与普通对话可安全共存）；
  UI 展示文本为原始 `content` 拼接按 URL 去重的 `url_citation` → Markdown `**参考来源**` 链接列表
  （**历史 `content` 保持原始干净文本，引用链接列表只用于 UI 展示**）。入口：设置→账号面板“联网问答模式”
  按钮（World 节点 `jing.settings.web_chat`）、RPC `settings.set` 布尔/字符串字段 `web_chat_mode`。
  **B. 云端 OCR API 取舍结论（明确不单独加 `ocr_document` 工具，保留接口规范备查）**：官方 OCR
  （`POST /v1/tools/ocr`）是独立**付费**工具（1.5 元/千页按成功页计费），不存 Files API、不喂模型，
  返回带 `<｜ref｜>`/`<｜box｜>` 坐标的原始文本；景桌面截屏已由**本地 Tesseract 离线免费 OCR**覆盖（不替换），
  视觉理解由 `deepseek-flash` 原生看图承担，文档文字/图表问答已由 `DS-C3` Files `text_recognition`/
  `rich_layout_recognition` 完整覆盖。为避免重复入口与付费混淆当前不新增独立 OCR 工具；未来若有“批量古籍/
  扫描档案纯文本导出与坐标裁剪（不需模型理解）”明确需求时再按备查规范实现：multipart **仅允许 `purpose` 和
  `file` 两个字段**（多传字段返回 400，`purpose` 同样建议置于 `file` 前），值 `text_recognition`（无图 Word/PPT
  直接抽文字，其余逐页识别）或 `rich_layout_recognition`（全部逐页识别）；上限 ≤100 MiB、≤1000 页，上传
  需 ≤120s 且停顿 ≤30s，总时长 ≤180s，超时设 ≥200s；识别中服务端持续发换行符保活（响应用 JSON 直接解析即可，
  前导换行属于合法 JSON 空白）；**HTTP 200 也可能是错误对象**，解析后必须先检查是否含 `error` 字段再取
  `pages[].text`（按 `index` 排序，`finish_reason="length"` 表示该页不完整），失败/超时不计费，客户端断开仍
  继续识别并计费且占用并发名额（每账号上限 15）。
- 景 Linux Landlock 执行沙箱（2027-01-01，`ARCH-7`）：新增内部模块
  `examples/jing/landlock_sandbox.hpp/.cpp`（已加入 `libliui_jing` 与 `libliui_jing_agent_test` 源列表，
  纯 syscall 零外部依赖、不改公共 ABI）。**实现要点（经官方内核文档与同类开源经验核实）**：
  - 同一 ruleset layer 内路径上多条规则**取并集**（kernel.org 官方文档），跨多次 `restrict_self`
    的不同 layer 之间才取交集；因此 `/` 只读可执行（`READ_FILE|READ_DIR|EXECUTE`）+ `/dev/null` 与
    `/dev/zero` 单独授 `WRITE_FILE` 可让 shell `2>/dev/null` 重定向正常而其它路径不可写；
  - `landlock_create_ruleset` 的 `size` 只传 `sizeof(attr.handled_access_fs)`（8 字节，仅首成员
    `handled_access_fs`），避免新头文件 `landlock_ruleset_attr` 尾部 `quiet_*` 字段在旧内核触发 `E2BIG`；
  - 可用性门槛 **`ABI >= 3`**（`LANDLOCK_CREATE_RULESET_VERSION` 探测）：ABI < 3 不支持
    `LANDLOCK_ACCESS_FS_TRUNCATE`，存在 `O_RDONLY|O_TRUNC` 截断绕过风险，低于 ABI 3 一律走保守回退。
    本机内核 7.3 实测 **ABI = 11**；
  - **多线程 fork 安全**：`prepare_landlock_ruleset` 在 fork 前父进程完成 ruleset fd 和 `argv`/`envp`
    分配；子进程只做 `setpgid`/清信号掩码/`dup2`/`chdir` 与 `enforce_landlock_fd_in_child`（仅
    `prctl(PR_SET_NO_NEW_PRIVS,1)` + `landlock_restrict_self` 纯 syscall，零 malloc）后 `execve`；沙箱
    施加失败子进程写 stderr 后 `_exit(126)` 绝不裸跑命令；
  - 非 PTY 非交互执行（stdin=`/dev/null` 防 `TIOCSTI`），父进程非阻塞管道实时转发 `stream`，支持
    `started(pid)`（Agent 挂载 cgroup v2 资源限制）、超时 SIGTERM→SIGKILL 进程组清理与 150ms 排干窗口；
  - **权限策略**（`AgentSettings.landlock_sandbox_enabled` 默认 true，env `JING_LANDLOCK_SANDBOX=0` 可关）：
    非 TTY 非交互 stdin 时 `read_only` 模式 shell 在只读沙箱内免审批执行（不再以字符串白名单作安全证明）；
    `workspace_write` 白名单免审批命令进只读沙箱（白名单仅作额外收窄），非白名单仍弹 `approval_`，批准后走
    原 `shell_run_stream` 路径（保留写 `/tmp`、stdin 交互、后台 job 与 `shell_signal` 完整语义）；`full_access`
    不套沙箱。关闭或 ABI < 3 回退原分类器策略；另提供 `workspace_write` 沙箱原语可直接调用；
  - **沙箱边界**：只限制文件系统写入类操作，不限制读取（数据保密不在此边界）、网络连接，内核也未覆盖
    `chmod`/`chown`/`utime`/`setxattr` 等元数据；
  - 参考：`https://www.kernel.org/doc/html/v7.2-rc4/userspace-api/landlock.html`、
    `https://manpages.debian.org/unstable/manpages/landlock.7.en.html`、zeroclaw #8973 与 openskills #18
    （`/dev/null` 写坑）、agent_sandbox #47（ABI < 3 `TRUNCATE` 绕过）。
- 景模型历史版本化 CAS 持久化（2027-01-01，`ARCH-6`）：`session_state` 表新增列
  `history_version INTEGER NOT NULL DEFAULT 0`（新建表直接带上，已有库在 schema 初始化里用
  `PRAGMA table_info(session_state)` 探测并 `ALTER TABLE ... ADD COLUMN` **同版本平滑补列，
  `PRAGMA user_version` 保持 1 不变、绝不重建库**）。`SessionStore` 维护 `history_versions_`
  记录各会话最近从磁盘加载或已保存的版本基准（在 DB 加载 `history_`、新建会话、move 构造处同步维护）。
  `save_agent_history()` / `save_agent_history_for()` 内部调用 `save_history_cas_merge`：在
  `std::lock_guard(recursive_mutex)` 内开启 SQLite **`BEGIN IMMEDIATE`** 写事务，读取磁盘当前版本
  `cur_version` 与本地基准 `expected` 比较——相等直接写入 `history` 并令 `version = cur_version + 1`；
  不相等（说明其他进程/实例并发推进了历史）则**在同一写事务内**执行 `merge_diverged_histories`
  合并双方分叉尾部（磁盘为基，本地未出现的 user/assistant 追加、`tool` 按 `tool_call_id` 去重防重复
  配对；`disk` 为 `local` 前缀时直接写 `local`、反之前缀相同时保留 `disk`）后原子提交，更新版本缓存
  与当前会话内存 `history_` 为合并结果。`BEGIN IMMEDIATE` 串行化使“检测冲突+合并+提交”一次原子完成，
  无需循环重试。新增严格乐观锁接口 `save_agent_history_cas(session_id, history, expected_version,
  out_new_version)`（版本不符立即 ROLLBACK 返回 false、绝不改盘）与查询接口 `current_history_version`。
  `main.cpp` 窗口 `persist_agent_history()` 在 `save_agent_history()` 成功后比较
  `session_store->agent_history()`（可能已被合并更新）与本地 `agent->history()`，不同则
  `agent->set_history(effective)` 回同步给 Agent，防止下轮再用旧内存覆盖。归档恢复写回
  `session_state` 的版本显式置 1。
  **（R1 更新：上文 `merge_diverged_histories` 指纹合并与「合并双方新增尾部」逻辑已于 2027-01-01 R1 彻底废除——现改为版本一致直写、纯追加取更长者、真分叉保留 disk 已提交时间线，全路径 `set_history` 回灌收敛内存，详见顶部「实验期零兼容包袱」条目与审计报告 R1。）**
- 景结构化模型错误分类（2027-01-01，`ARCH-3`）：新增 `enum class ModelErrorKind`（`cancelled`、
  `missing_credential`、`auth`、`quota`、`rate_limit`、`context_length`、`invalid_request`、
  `content_risk`、`refusal`、`empty_response`、`server`、`timeout_idle`、`network`、`protocol` 等），
  `ModelRequestDiagnostics` 增加 `error_kind` 与有界 `error_detail_excerpt`。纯分类函数
  `classify_model_error(http_status, body, transport_error, idle_timeout, cancelled)` 与重试判定
  `model_error_kind_retryable(kind, http_status)`（定义在 `namespace jing` 非匿名命名空间，供测试直接调用）：
  优先看结构化 `http_status` 与解析 JSON 的 `error.code`/`error.type` 字段——429 直接判 `rate_limit`
  （除非 `error.code` 明确 `insufficient_quota` 才归 `quota`），401 为 `auth`、402 为 `quota`（**余额不足
  不盲目重试**）、5xx 为 `server`；400/413/422 中若 JSON `error.code`/`type` 明确超长才归 `context_length`，
  若 JSON 给出了其它 `error.code` 则确定归 `invalid_request`（即便 message 里出现 `context_length` 字样也不
  触发误压缩）。`perform_openai_stream` 在所有失败分支（取消、本地凭据/参数构建失败、传输失败/空闲超时、
  非 2xx、流内错误、非 SSE 响应非 JSON）均填充 `error_kind`。`run_turn_impl` 在 `diag.populated` 时上下文超长
  与重试**只读 `diag.error_kind`/`http_status`**，不再扫错误文案；原 `model_error_retryable` 里手写的
  逐字符 `while` 扫数字解析 `HTTP <code>` 循环已彻底删除，仅在 `!diag.populated`（外部测试桩未提供诊断）
  时回退固定字面量子串匹配。**取舍记录**：为兼容现有大量返回 `std::expected<json, std::string>` 的
  `model_` 测试 lambda，`model_` 回调返回签名保持 `std::string` 错误消息不变，结构化 `ModelErrorKind`
  统一经 `ModelRequestDiagnostics` 通道传递（控制流 100% 走结构化字段，`std::string` 仅作展示文本）。
- 景相邻只读工具并发与 `execute_tool_calls()` 拆分（2027-01-01，`ARCH-5` 阶段一）：
  - **前人经验调研来源与结论（动手前调研，非撞墙后补救）**：
    - OpenAI Codex 官方 PR #52245《Enable parallel execution for read-only tools》
      （<https://github.com/openai/codex/commit/c9e0fffbbc05c36478686444f6ab1edbadfe2768>）：
      一句话结论是“用**显式工具级只读白名单**（会话检索/读取、记忆检索、读 skill 等）放行并发，
      目标创建/更新（create_goal/update_goal）保持串行，测试用 barrier/在飞计数断言两个读真正重叠”，
      对应本项目现象：`Agent` 工具循环原先纯串行，而白名单并发证明不能靠测总耗时（易受负载抖动误判），
      要靠 `max_in_flight >= 2` 断言真实重叠；
    - Codex 并发机制解析（`core/src/tools/parallel.rs` RwLock 读写锁 +
      `supports_parallel_tool_calls` 工具级判定，<https://github.com/giraffe-tree/agent-base/blob/main/docs/codex/questions/codex-tool-call-concurrency.md>）
      与 PR #23750（MCP `readOnlyHint` 也需显式资格判定，
      <https://github.com/openai/codex/pull/23750>）：一句话结论是“不能只看模型层并行开关，工具自身
      是否只读无副作用必须逐一核实”，对应本项目现象：`fs_read` 虽名为读但访问无锁的 `files_` 句柄表、
      `todo`/`goal`/`memory` 名字相近却有写分支，因此一律不入白名单；
    - Claude Code `toolOrchestration` 批处理编排拆解（<https://cloud.tencent.com.cn/developer/article/2654979>）
      与 Anthropic 官方 Parallel tool use 文档（<https://platform.claude.com/docs/en/agents-and-tools/tool-use/parallel-tool-use>）：
      一句话结论是“按连续相邻只读块分批、批内并发批间按序，且**每个 tool_call 必须按序配对一个 tool 结果**，
      乱序或孤儿会导致下一轮模型 API 400”，对应本项目现象：若把 `finish_reason=length` 残缺参数的补齐
      notice 混进待结算 worker 批、或残缺项在主线程先 append 而前序 worker 结果后 append，都会打乱
      `history_` 中 tool 消息顺序——因此本实现**遇到 length 残缺项立即截断当前只读批次，交给紧随的串行分支
      即时配对**，使最终 append 顺序与 `tool_calls` 100% 一致；
    - Codewhale 授权顺序文档（<https://github.com/codewhale-hq/codewhale/blob/431c4c6c3d9be1e85d0399f2be1ea8bfedce8110/docs/zh_hans/AUTHORIZATION_ORDER.md>）：
      一句话结论是“准入/审批钩子必须在执行前按确定顺序完成，拒绝也是确定结果”，对应本项目现象：
      `before_tool` 必须在**主线程按原始顺序串行调用**后再派发 worker。
  - **实现落点**：`AgentSettings.readonly_tool_concurrency`（默认 `3`，`0`/`1` 关闭并发走纯串行，内部上限钳制 8）；
    `is_parallel_safe_readonly_tool(name)`（导出纯函数）白名单仅含经源码核实**函数体内零 `emit`、不写
    `Agent` 无锁成员、底层走带锁 `SessionStore` 或 `timers_mutex_`/`jobs_mutex_`** 的 10 个只读工具：
    `session_search`/`session_read`/`session_compare`/`artifact_read`/`memory_search`/`todo_read`/
    `get_goal`/`list_timers`/`shell_jobs`/`operation_search`；`fs_open`/`fs_read`/`fs_list`（`files_` 无锁句柄表）、
    `shell`、写文件、记忆/待办/目标写入、`web_*`（外部限流）等一律串行。
    `run_turn_impl` 原 130 行内联工具循环拆为成员方法 `Agent::execute_tool_calls(tool_calls, finish_reason,
    turn_tool_calls, length_tool_skips)`（返回 `true` 继续下一 step、`false` 终止回合，行为与原控制流等价）。
    并发批收集阶段在主线程按原顺序做预算检查、`emit(tool_call)`、`before_tool`；worker（主线程+工作线程合计
    `min(batch, concurrency, 8)` 路，`std::atomic<size_t>` 领任务）只调 `run_tool` 把结果写入预 `resize`
    的 `vector<string>` 独立下标，全程异常不外抛；join 后主线程严格按 `0..k-1` 原始顺序执行
    `tool_result_preview`、构造 tool 消息、`append_history_message`、`emit(tool_result)`。批内遇到取消/预算
    触顶时先把**已派发并已实际执行完的本批结果全部配对落历史**再终止回合，避免半截孤儿 `tool_calls` 触发 400。
  - **状态**：阶段一已完成（commit `5ca6bf5`）；阶段二 `ModelRunner` 组件抽取与 `run_turn_impl`
    重试/候选循环收口已于 2027-01-01 完成（见下条）。
- 景独立 `ModelRunner` 模型请求生命周期组件（2027-01-01，`ARCH-5` 阶段二收口）：
  - 新增内部翻译单元 `examples/jing/model_runner.hpp/.cpp`（已加入 `libliui_jing` 与
    `libliui_jing_agent_test` 源列表，无新增公共 C ABI）。`ModelRunner` 负责单次流式请求执行
    （`run_once`：默认直调 `perform_openai_stream`，汇总 `ModelTurnResult { ok, response, message,
    usage, finish_reason, title, resolved_model, error, error_kind, request_id, trace_id,
    last_diagnostics, last_elapsed_ms, attempts }`；`attempts` 快照一律清除 `used_account_token`）
    与完整候选+重试退避生命周期（`run_with_retries`：Retry-After 优先、指数封顶加 [0.9,1.1] 抖动、
    EMPTY_RESPONSE 重试、可中断退避等待、候选耗尽自动切换下一候选并回调 `apply_candidate_route`）。
  - **纯函数可测**：`model_retry_delay_ms(base_ms, cap_ms, attempt_1_based, diag, rng_state)`
    使用确定性 `splitmix64` 推进种子产生 `[0.9, 1.1)` 抖动（替代原内联 `mt19937_64`），测试可用固定种子
    精确断言确定性、封顶上限与 `Retry-After` 优先；`is_empty_model_completion(response)` 与原空响应
    判定（`finish != content_filter`、字符串正文空、无 tool_calls）逐字等价。
  - **双模兼容与钩子注入**：`ModelRunner` 不传 `Hooks.invoke` 时直接走 HTTP 传输（供不拉起 `Agent`
    的独立单测使用）；`Agent::run_turn_impl` 传入 `model_` 适配器与 `reset_diagnostics`/`get_diagnostics`
    读写 `last_model_diagnostics_`（兼容全部既有测试桩与 `main.cpp` 路由组装 lambda），并把
    `turn_attempts_`/`turn_failed_attempts_`/`model_retry` 事件通过 `on_attempt`/`on_failed_attempt`/
    `on_retry_notice` 回调即时同步；原内层 4 个非配额自愈块（`file_id` 过期刷新、`title` 400 剥离、
    `latest_reminder` 400 剥离、上下文超长压缩/预算减半）原代码逐字放入 `on_recoverable_failure`
    钩子（仅把块内 `continue;` 改为 `return true;`），`on_recoverable_failure` 返回 `true` 时
    `ModelRunner` 立即重试且不消耗 `model_retry_limit` 配额。原匿名 namespace 的
    `model_error_context_overflow`/`model_error_retryable`/`model_error_retryable_diag` 移到非匿名
    `namespace jing` 并在 `agent.hpp` 声明，供 `ModelRunner` 共用。
  - **`run_turn_impl` 状态与 `TurnContext` 取舍**：工具执行循环已抽成 `execute_tool_calls`（阶段一），
    210 行候选+重试三层嵌套循环与碎片计时局部 `last_request_elapsed_ms` 已收进 `ModelRunner`；
    `run_turn_impl` 行数由阶段二前（`5ca6bf5`）的 841 行降至 745 行（比原始老版本 650 行多的部分是
    后续 `DS-B`/`DS-C` 加入的多模态/联网/角色组装代码）。**`TurnContext` 取舍**：`rebuild_messages`
    与前缀预算计算闭包高度依赖局部缓存命中与增量字节统计，把捕获列表整体改写为跨函数 `TurnContext`
    结构体属于纯机械重命名且会触碰前缀缓存确定性逻辑，收益低于风险，故保留当前命名步骤函数
    （`ModelRunner` + `execute_tool_calls`）+ 局部职责 lambda 边界，不再做纯形式化的 `TurnContext` 搬迁。
- 景共享 RPC 编解码模块 `rpc_messages.hpp`（2027-01-01，`ARCH-8` 协议共享层完成）：
  - **前人经验来源与结论**：OpenAI Codex App Server 官方工程文章（<https://openai.com/zh-Hant-HK/index/unlocking-the-codex-harness/>）
    与社区共享 typed SDK `codex-codes`（<https://crates.io/crates/codex-codes>）将 server 与 client 的 JSON-RPC 消息类型收敛到同一份定义；
    对照本项目现象：`main.cpp` 原来 server 解析、server 响应构造、client 构造、client 解析四套各写各的字符串，漏改客户端解析会静默丢字段。
    协议帧分类经验（请求/通知/响应三类帧严格按 id 关联，<https://raw.githubusercontent.com/hishamkaram/codex-agent-sdk-go/main/docs/wire-protocol.md>）
    提醒测试客户端自己实现 `wait_for` 时必须缓存先到的非目标帧（`prompt` 的 `response` 在 `turn_finished` **之前**发送，测试若边等事件边丢弃非目标帧会误等超时）。
  - **实现**：新增 header-only 内部头 `examples/jing/rpc_messages.hpp`（命名空间 `jing::rpcmsg`，零公共 ABI、无需新增 `.cpp` 源文件）。
    所有常量用 `inline constexpr char[]` 声明（与字符串字面量同类型，避免 `std::string_view` 在 nlohmann `initializer_list` 中触发数组推导歧义）：
    22 个命令 `kCmd*`（`kCmdPrompt`…`kCmdShutdown`）、7 个帧类型 `kType*`（`kTypeResponse`/`kTypeEvent`/`kTypeApprovalRequest`/
    `kTypeQuestionRequest`/`kTypeState`/`kTypeSession`/`kTypeLinkClosed`）与 4 个常用事件名 `kEvent*`。
    共用编解码：`encode_response`/`encode_event`/`encode_link_closed`、`encode_prompt`/`decode_prompt`、
    `encode_approval`/`decode_approval_allow`、`encode_question`/`decode_question`、`encode_approval_request`/`encode_question_request`、
    `encode_session_open`、`encode_session_entries`/`decode_session_entries`（共用 `normalize_session_entries_limit` 2000/10000 规则）、
    `encode_artifact_read`/`decode_artifact_read`（共用 16 MiB `max_bytes` 归一化规则），以及不抛类型异常的 `read_string`/`read_bool`/`read_u64`。
    `main.cpp` 在 include 后设命名空间别名 `namespace rpcmsg = jing::rpcmsg;`：RPC 的 `type == "<字面量>"` 与 `{"type", "<字面量>"}`
    已全部清零并替换为上述常量（保留桌面输入等子协议非 RPC 字面量不动），server 与 client 上述载荷全部改走共用函数。
    `ARCH-8` 目标 2 的 `JingRpcHub` 多客户端 hub 拆类按原文“与 `ARCH-1` 协同推进”留待 `ARCH-1` 拆 `main.cpp` 时移入独立 TU（复用本头）。
    `JING.md` §13.1 已附完整命令-字段-方向-编解码函数对照表，约定改协议必须同步改 `rpc_messages.hpp` 与该表。
  - **`ARCH-9` 第 3 点收口**：`agent.cpp` 3730 行 `reasoning_content` 注释经核实已是正确现状（DeepSeek/Kimi 均回传、不再按 provider 剥离）；
    在 `shell_command_read_only` 前补充注释明确 Landlock 开启时字符串白名单只是额外收窄层而非唯一安全边界。`ARCH-9` 三点全部完成。
- 景 `ARCH-1` 第一批拆分：`JingRpcHub` 独立 TU `app_rpc_server.hpp/.cpp`（2027-01-01，同时收口 `ARCH-8` 目标 2）：
  - **重要结构事实**：`main.cpp` 原 107–27695 行整体包在一个巨型匿名 namespace 内，`class App`（原 5744–24261，
    约 1.85 万行）占单文件六成以上；匿名 namespace 内类型/函数无法跨 TU 链接，拆成员函数前必须先把类型声明
    移入具名 namespace（如 `jing::rpcserver`）并在头文件暴露声明。
  - **纯移动零手抄方法**：用配对花括号切片程序从 `main.cpp` 提取原 `RpcClientConn`/`RpcClientEvent`/`RpcServerHub`
    struct 与 9 个局部 lambda 的**函数体原文**生成 `app_rpc_server.cpp` 的 `JingRpcHub` 成员函数；成员函数开头绑定
    `const auto hub = hub_;` 或注入同名局部转发 lambda（如局部 `report_client_closed` 捕获 `[this]`），使原 lambda
    内层 `std::thread([hub, conn, report_client_closed]() {...})` **捕获列表零改写**。`main.cpp` 保留同名类型
    `using` 别名、`hub = jrpc_hub->state()` 与薄转发 `emit`/`emit_to`/`retire_client` lambda，使 `run_rpc_mode`
    其余数百处调用点零改动。主线程 `join_accept` 前仍由 `run_rpc_mode` 对 `listen_fd` 做 `shutdown` 唤醒 `accept4`（原顺序不变）。
  - **前人经验印证**：独立每客户端 writer 线程 + 有界队列 + `write_timeout_ms` + 可丢弃 delta（`droppable`）避免
    单个不读 socket 的客户端阻塞全局（对照 okou #11745 <https://github.com/vm0-ai/okou/issues/11745> 共享锁阻塞写卡死与
    elle #967 stop pipe <https://github.com/elle-lisp/elle/issues/967>：reader `poll` 同时监听 `wake_read_fd` 停止管才能打断阻塞 poll）——
    景原实现已具备这些机制，本次**逐字保留不改动网络并发模型**。
  - **协议规则备忘（测试脚本踩坑）**：`--serve --headless` 下 socket 客户端发 `shutdown` 按协议**只关闭该客户端连接**
    并返回 `shutting_down:true`，守护进程保持常驻（`JING.md` 与代码注释明确“守护进程不因为最后一个客户端说再见而退出”）；
    停止无头守护须发 SIGTERM/SIGINT（`proc.terminate()`），实测走 `JingRpcHub` 清理后 rc=0 且 `rpc-server.sock` 删除。
  - **规模**：`main.cpp` 由 29111 行降至 28643 行，新增独立编译 `app_rpc_server.cpp`（仅编入 `libliui_jing`，不编测试 target）。

  - **第二批纯移动（`app_common` 与 `app_remote_client`）**：新建 `examples/jing/app_common.hpp/.cpp`
    （`jing::app` 命名空间：`env_or`、`is_kimi_model`、容错 `json_string_field`/`json_int_field`/`json_bool_field`）
    与 `examples/jing/app_remote_client.hpp/.cpp`（`jing::app::RemoteSessionLink`，ssh 子进程/本地 `--mode rpc --serve`
    中继客户端 JSONL 连接类，324 行类声明与 `.cpp` 定义分离，默认参数只保留在头文件声明中避免
    `redefinition of default argument`）。`main.cpp` 在原匿名 namespace 之前的全局作用域用
    `using jing::app::...;` 引入原名，原匿名 namespace 内外调用点全部零改动。`main.cpp` 进一步降至
    28292 行（两批累计减少约 820 行）。
  - **第三批 `app_model_bridge`（模型回调装配收口，非纯移动而是去重收敛）**：新建 `examples/jing/app_model_bridge.hpp/.cpp`
    （`namespace jing::app`：`ModelBridgeOptions { agent_getter, external_cancelled, auth_mode_getter }`、纯函数
    `build_bridge_settings` 与 `run_bridge_model`），统一替代 `main.cpp` 原 RPC 与 GUI `agent_factory` 两处重复约 80 行的
    “抄 settings→刷 token/provider/kimi key→is_kimi_model 推导 provider→读 deepseek_auth_mode→perform_openai_stream→
    record_model_diagnostics→401 invalidate_rejected_token”手写 glue。`run_bridge_model` 内部直接复用已抽出的
    `ModelRunner::run_once`（底层仍走 `perform_openai_stream`），`agent_getter` 每次现取指针（兼容 `tag->agent.load()`
    动态变化）与实时 `stop_requested()` 检查，与原取消/回写语义一致。`main.cpp` 中原两处 `perform_openai_stream` 调用清零，
    并清理了拆分后未使用的 `using RpcServerHub` 别名警告。
  - **第四批共享状态与远程/附件辅助扩充**：新建 `examples/jing/jing_app_state.hpp/.cpp`（`namespace jing::app`：
    `session_root`、`InstanceLock`（析构定义在 `.cpp`）、`RemoteHostConfig` 及其 JSON 解析序列化与
    `resolve_ssh_target`、`RemoteHostProbeOutcome`），仅将 `jing_app_state.cpp` 加入 `libliui_jing` 源列表；
    往已独立编译的 `app_remote_client.hpp/.cpp` 并入 `SshTunnel`（拆 `.cpp` 定义）、`RemoteControlLink`、
    `make_remote_shell_runner` 与 `resolve_exec_host`（无需改 CMake）；往 `app_model_bridge.hpp/.cpp` 并入
    `configure_landlock_sandbox`、`configure_native_image_adapter`、`image_dimensions_from_bytes`（PNG/JPEG/WebP
    字节头尺寸解析）与 `prompt_image_attachment`；把 `base64_encode_main`/`base64_decode_main` 并入 `app_common`。
    `main.cpp` 仍通过匿名 namespace 前的全局 `using` 引入原名，调用点零改动，行数降至 27613（累计减少约 1,500 行）。
    **切片坑记录**：对 `std::pair<...>
func(...)` 跨行返回类型的函数做字符串切片时，必须以返回类型行首为起点
    或用配对括号找函数体 `{` 后向前扩展包含返回类型，否则上一行返回类型会残留成孤儿声明导致语法错误。
  - **第五批关键铺垫：`app_ui_common.hpp/.cpp`（布局/文本/条目渲染前置层整体搬出）**：用严格字符状态机
    （跳过字符串、字符字面量如 `'{'`、注释与带反斜杠续行的预处理逻辑行；struct/class 整体配对跳过）枚举
    `main.cpp` 匿名 namespace 内 `class App` 之前的 292 个顶层语句块（189 个函数 3,806 行、20 个 struct 857 行、
    45 个常量、19 个 `using`、枚举与前向声明），按原文件物理顺序与注释间隔重排为 `app_ui_common.hpp` 与
    `app_ui_common.cpp`（`namespace jing::app`）：非 inline 函数在 `.hpp` 放原型（默认参数留声明处）、`.cpp` 放
    去默认参数的原定义；`inline`/`constexpr` 函数放 `.hpp` 完整定义；20 个 struct、常量、枚举与别名原样入 `.hpp`；
    `window_width`/`window_height` 在 `.cpp` 定义并在 `.hpp` `extern` 共享；3 个 `#embed` 静态图标数组放 `.cpp`
    （保持 `#` 在第 0 列，直接复用 `libliui_jing` target 已有的 `--embed-dir` 选项）。`.hpp` 头部合并原 `main.cpp`
    前 110 行全部头文件与 `JING_BACKUP_HELPER_PATH` 宏保护块。`main.cpp` 在全局作用域 `using namespace jing::app;`
    引入原名，剩余调用点零改动。**关键坑**：`inline`/`constexpr` 函数原在匿名 namespace 隐式内部链接，移入具名
    namespace 后若只写进 `.cpp` 不会发出外部符号（链接报 undefined），必须放 `.hpp` 内联或去掉 `inline`；后处理
    花括号配对必须跳过字符串/字符字面量，不能写朴素 `s[k]=='{'` 计数。`main.cpp` 由 27,613 行降至 **22,451 行**
    （较 `ARCH-1` 起点累计减少 6,660 行），`app_ui_common.hpp` 已聚齐 `App` 类内联函数体所需的外部自由函数原型
    与前置类型，可直接 `#include "app_ui_common.hpp"` 供后续 `app_window.hpp` 使用。
  - **第六批（`ARCH-1` 收口）：`class App` 拆出类外与成员函数四职责 TU**：新增 `app_window.hpp`
    （`namespace jing::app` 的 `class App` 纯声明 + 21 个 <=2 行的小 getter/转发内联，283 个函数体移出类外），
    `main.cpp` 在 `app_ui_common` 基础上把 22,451 行中的整个 `App` 类搬走，最终 **`main.cpp` 仅 3,982 行**
    （从起点 29,111 行累计减少 **25,129 行 / 86%**，收敛为命令行解析 + 模式分发（GUI / 本地 RPC / 远程 RPC）+
    顶层装配），成员函数定义按职责拆入 4 个独立编译单元（共用 `app_window.hpp` 类声明）：
    - `app_world_projection.cpp`（World/Agency 投影与 action/外部窗口控制入口，10 个函数）；
    - `app_panels.cpp`（设置/账号/备份恢复/快照/记忆/作业/桌面控制面板逻辑，76 个函数）；
    - `app_composer.cpp`（Composer/输入与搜索编辑器/菜单/文本选择/滚动交互，69 个函数）；
    - `app_window_core.cpp`（其余窗口生命周期、回合/后台会话、事件分发与绘制核心，128 个函数，含 `sync_world`/`draw`）。
    同时新定义独立声明的嵌套 struct（`BackgroundTurn` 等 4 个）保留在类内原位，访问标签 `public:`/`private:`
    原位不动以保证可见性不变；`inline`/`static` 关键字只保留在类内原型（`static` 类外定义写 `static` 会报
    `'static' can only be specified inside the class definition`）。
    **类外拆分的两个致命词法陷阱（已踩并彻底解决，务必记录）**：
    1) **C++14 数字千分位分隔符 `'`**（如 `60'000`、`0xFF'00`）会被只看引号的扫描器误判为字符字面量起始 `'`，
       导致后面几十个函数的 `{}` 全被吞进前一个函数体（本例把 15 个成员函数 4,615 行吞进 `desktop_observe_result`）；
       必须在识别 `'` 时先判断**前后相邻字符是否都是十六进制数字字符**，若是则为数字分隔符直接跳过 1 字符；
    2) **`R"delim( ... )delim"` 原始字符串字面量**内部含 `"` 与 `{}`（如 `R"({"error":...})"`），`skip_str` 必须识别
       前缀 `R"`（含 `u8R`/`LR` 等编码前缀）并跳到 `)delim"` 结束标记，不能按普通 `"..."` 遇到内部 `"` 就停；
    3) 类内签名判定“内联函数定义”须先 `match_pair` 配对参数圆括号再向后找函数体 `{`（跳过 `)` 后构造初始化列表），
       且类内声明必须剔除构造初始化列表与默认参数只在 `.hpp` 保留、`.cpp` 去默认参数。
- 景 `FE-01` 前端状态分层与统一布局快照（2027-01-01，纯重构、视觉不变）：
  - 新增内部头 `examples/jing/app_view_state.hpp`：`struct JingUiViewState` 显式持有纯 UI 视图状态
    （9 个面板/菜单开关、4 个 `expanded_*` 展开集合、4 个输入焦点布尔、`data_dirty_mask` 脏位与节流时间戳），
    以及 `LayoutSnapshot` 与纯函数 `compute_layout_snapshot(win_w, win_h, view_state)`。
    `App` 内原同名成员改为引用别名（如 `bool &jobs_panel_open_ = view_state_.jobs_panel_open;`），
    **注意初始化顺序：`JingUiViewState view_state_;` 必须声明在最早引用别名成员之前**（放在首个输入焦点引用之前），
    保证 `entry_render_context_` 等取地址成员也全部指向已构造的 `view_state_` 内字段；引用成员不影响已禁拷贝的 `App`。
  - 副作用外移：`App::draw` 开头的 `refresh_goal`/`refresh_jobs_snapshot`/`refresh_memory_snapshot`/
    `refresh_operations_snapshot`/`refresh_archive_snapshot` 及派生缓存赋值全部移入新的 `App::prepare_frame_data()`，
    在 `main.cpp` 窗口 `.frame` 回调的 `app.draw(canvas, *theme)` **之前一行**调用（`draw()` 内已 0 次业务刷新调用）。
    `prepare_frame_data` 结合 `data_dirty_mask`、面板开启边沿（`prev_*_open`）与 500ms 兜底间隔刷新记忆/账本/归档快照，
    目标与作业按脏位或 500ms 节流刷新，不丢实时性且把状态修改挡在渲染函数外。
  - 统一布局快照：`app_ui_common.cpp` 为依赖窗口尺寸的布局根函数抽出显式尺寸纯函数重载 `*_for(w[, h])`
    （`sidebar_rect_for`/`center_rect_for`/`right_rect_for`/`composer_panel_width_for`/`composer_inner_width_for`/
    `composer_toolbar_wraps_for`/`composer_height_for`/`input_panel_rect_for`/`input_field_rect_for`/
    `composer_toolbar_rects_for`），原无参函数改为薄包装调用 `*_for(window_width, window_height)`（**公式仍只有一份**，
    不影响全项目上千处原无参调用点）。`compute_layout_snapshot` 直接调用这组 `*_for` 函数产出三栏外框、输入面板、
    输入框与底部 `ComposerToolbarRects`；`draw`、`handle_pointer`、`sync_world` 三方均已接线从该快照取这三类矩形。
  - 测试环境坑（务必记住）：直接跑 `python3 tests/jing/test_jing_agency.py ./build-jing-release/libliui_jing`
    默认 `LIBLIUI_EXPECT_PNG` 未设，脚本会假定不支持 PNG `render.snapshot` 并在成功拿到 artifact 时误判失败；
    当前构建开了 `LIBLIUI_EXAMPLE_IMAGE_PNG=1`，运行该脚本必须带 `LIBLIUI_EXPECT_PNG=1`（`rc=0` 全过）。
  - 前人经验参考来源：ImGui/Vulkan GUI 渲染职责分离（<https://github.khronos.org/Vulkan-Site/tutorial/latest/Building_a_Simple_Engine/GUI/>）
    与 immediate-mode 绘制纯函数/脏标记同步原则（<https://raw.githubusercontent.com/tachyon-beep/skillpacks/refs/heads/main/plugins/lyra-tui-designer/skills/using-tui-designer/rendering-and-redraw-discipline.md>）：
    对应本项目现象——原 `draw()` 内直接查 `SessionStore` 并改 `jobs_panel_open_`，重绘既读写业务又放大每帧 SQL 开销，故外移到帧前边界。
- 景 `FE-02` 主题系统换代（2027-01-01，`ThemeSet` 双主题 + 系统亮暗 + `theme.ini` 覆盖 + 去红灰渐变）：
  - 新增内部模块 `examples/jing/app_theme.hpp/.cpp`（`namespace jing::app`，加入 `libliui_jing` CMake 源列表）：
    `ThemePreference { system, light, dark }`（键名 `system`/`light`/`dark`）与 `JingThemeManager`（内部持有
    `libliui::ui::ThemeSet` 存 `"jing-light"`/`"jing-dark"` 两套不可变 `Theme`）。构建用 `Theme::create(ThemeKind::light/dark)`
    后链式 `with_color`/`with_custom_color`（返回 `std::expected<Theme>`，辅助函数按值 move 链式传递避免 `Theme` 拷贝限制）；
    自定义色含 `"brand"`、`"accent_soft"`、`"code_bg"`。
  - **青瓷双主题色板与扁平按钮（2027-01-01 起替代原临时朱橙 `#C84A2E`/`#E86A4C`）**：用户明确原红色只是开发期临时色，
    现 `jing-light` 为「清纸·青瓷」（`bg #F1F4F6`/`surface #F8FAFB`/`elevated #FFFFFF`、`accent #0D7A72`、`on_accent #FFFFFF`、
    `accent_soft #E0F2EF`、`hover #E2EBEF`、`fill #EDF2F5`），`jing-dark` 为「墨渊·青瓷」（`bg #10151A`/`surface #161C22`/
    `elevated #1D252D`、`accent #53BFB3`、`on_accent #0B1F1D` 深字高对比、`accent_soft #193633`、`hover #232F39`、`fill #232D36`），
    `radius` 统一 metric 8.0f（按钮/搜索框圆角改取 `radius` 本身而非 `radius*2` 药丸形）。
    **公共 `src/ui/public/button.cpp` 已改（零 ABI 变更）**：去掉按钮投影与 primary/secondary 渐变（纯色填充）、仅 secondary 画
    1px `BORDER` 边；修复旧版对全部 kind 在 hover/press 铺不透明 `HOVER`/`PRESS` 导致 primary 白字落浅底失读、tonal 丢雾底的缺陷——
    现 primary/danger 叠半透明黑（hover 0.08 / press 0.16），tonal 叠同色相 `ACCENT` 雾度，ghost/secondary 用 `HOVER`（press 再叠 0.05 黑）；
    `icon_button` pressed 底色改用 `HOVER`（不再用深 `PRESS` 配深图标）。`test_button_wayland` 已实跑通过。
    前人经验来源：暗色非反色与语义 token 设计（<https://zeroheight.com/learn/implementing-dark-mode-with-design-tokens/>、
    <https://m3.material.io/styles/color/system/how-the-system-works>）。
  - **关键接口参数易错点**：`Application::read_color_scheme()` 是 **static** 返回 `std::expected<uint32_t>`；宏值是
    **`LIBLIUI_CORE_COLOR_SCHEME_DARK = 1`、`LIGHT = 2`、NO_PREFERENCE = 0**（不是直觉的 1=light，千万别写反）；
    `application->watch_color_scheme(cb)` 是非静态成员方法，返回 `std::expected<EventSource>`，必须**把 `EventSource`
    保存在栈上的 `std::optional<libliui::core::EventSource>` 里存活**（析构自动取消监听）；回调里只写原子量
    `system_dark_pref` 与 `theme_dirty` 标志，在主线程 `.frame` 回调里消费（不跨线程直接操作 `Theme`/重绘）。
  - **缓存刷新正确做法**：不能依赖“新 `Theme` 地址不同才触发 `cache_theme_ != &theme`”（同一槽位地址可能不变导致半深半浅）；
    提供 `App::set_active_theme(const Theme &t)`：设置 `theme_ = &t`、`cache_theme_ = nullptr`（强制不等）并主动调用
    `reset_appearance_caches()`（它清空 `conversation_view_cache_`/`system_view_cache_`/`trajectory_view_cache_`/`hit_tester_`，
    因此 `DocumentFlow`/Markdown 颜色缓存一并重排）。
  - **设置面板入口（保留 5 个页签契约不变）**：不新增第 6 页签，在设置→`workspace`（工作区）页“外观主题”分组卡片行内（由 `theme_mode_button_rect(i)` 纯函数定位，原 `panel.y+312` 旧坐标已于 2027-01-01 重排作废）
    放置“外观主题”三按钮（选中态用 `ButtonKind::tonal` 淡色底主题字无渐变），对应稳定 World 节点 ID
    `jing.settings.theme.system` / `jing.settings.theme.light` / `jing.settings.theme.dark`；鼠标（`handle_pointer`）与
    `world_action`（`jing.settings.*` 前缀统一转发）共用 `App::settings_action`，写 `app_settings.theme_mode` 并通过
    `App::on_theme_preference_change` 回调通知 `main.cpp` 的 `JingThemeManager`。
  - **`theme.ini` 覆盖**：`libliui::ui::load_theme_file(base, path)`（头文件内联实现，键支持 22 色名、`radius` 等 10 metric 名
    及 `custom.<name>`，颜色格式 `#rgb`/`#rrggbb`/`#rrggbbaa`）。文件查找顺序：环境变量 `JING_THEME_FILE` 指定路径 →
    状态目录 `<session_root>/theme.ini` → `$XDG_CONFIG_HOME/libliui/jing/theme.ini`（或回退 `$HOME/.config/libliui/jing/theme.ini`）。
    仅在该路径文件存在时加载；`JingThemeManager` 按“主题名+文件路径+mtime”缓存解析结果避免每帧读盘；解析出错时回退内置主题
    并在 `last_file_error()` 中记录行号与错误原因，不影响窗口启动。`theme.ini` 覆盖同样调用 `App::set_active_theme` 强制重绘。
- **景前端组件基线总览（`FE-00`～`FE-12` 全部完成后的当前基线，2027-01-01）**——后续开发新界面或改动景 UI 请直接沿用这套基线，不要再退回手写矩形+裸 bool 拼装：
  - **状态与布局**：UI 状态集中在 `JingUiViewState`（`app_view_state.hpp`）；数据快照在帧前 `prepare_frame_data()` 按脏位/边沿刷新；三栏外框、Composer 和常用核心控件矩形统一由纯函数 `compute_layout_snapshot(win_w, win_h, view_state)` 输出，供 `draw`、`handle_pointer`、`sync_world` 三方读取同源。
  - **主题**：`JingThemeManager`（`app_theme.hpp/.cpp`）管理 `jing-light`/`jing-dark` 两套 `ThemeSet`，`theme_mode`（`system`/`light`/`dark`）跟随桌面 `color-scheme` 或手动设置并持久化到 `app_settings.theme_mode`；`theme.ini` 支持颜色/圆角覆盖；按钮 `primary` 的 `press` 已同色化消除红灰渐变。
  - **交互与键盘**：按钮统一走 `App::draw_tracked_button`（`ButtonKind` primary/secondary/ghost/tonal/danger，内部用官方 `reduce_behavior` 归约 hover/press/focus，注意 `pe.struct_size` 必填）和 `draw_tracked_menu_button`；支持 Tab/Shift+Tab 焦点环（`focused_control_id`）、Enter/Space 触发、Escape 关闭菜单/浮层/对话框；`busy_` 时模型/权限/新对话不锁死（模型选择存 `pending_next_model/effort` 在 `launch_worker` 前应用），主按钮变“停止”调 `cancel_current_turn()`（Enter 仍可追加排队）。
  - **左栏**：`ui::SearchField`（`pad=36` caret 对齐、右侧 `x` 清空）、`ui::List` 双行卡片分段虚拟化（行高 48 与 `jing.session.*` bounds 同源，`fit_text_to_width` 截断防文字溢出，字符串视图必须绑持久 `std::string` 局部变量）、带 `plus` 图标的 `primary` 新对话、2×2 `ghost` 导航网格、悬停 `ellipsis` 菜单按钮。
  - **三栏宽度与右栏**：`Splitter` 拖拽调宽存 `app_settings.sidebar_width`/`right_width`（偏好原值不被窄窗临时 clamp 覆盖、松手且位移 >2px 才落盘、双击恢复默认）；右栏可一键折叠/展开（`jing.right.collapse`），分段 `ui::Segmented` 在“终端卡片”（默认，分组终端卡片含 Badge/停止按钮 `request_stop_job`/PTY 输入行 `write_shell_input`）与“实时流”间切换。
  - **Composer**：18px 圆角卡片外框承载 focus 描边，内部 `draw_input_editor` 透明绘制，`TextLayout` 折行数驱动 1～8 行自适应高度（行高用字体 `input_line_height_`，`push_clip` 上界必须取 `text_top` 防露上一行残影），底部固定单行集成工具行（`tonal` `menu_button` 权限/模型，label 按 `width-76` 截断避让右侧 chevron）。
  - **菜单**：`ui::Menu`（`checked`/`separator`/`danger`/`icon`）+ 主窗口内统一 overlay 管理（不用独立 `xdg-popup` 以保 World/`input.inject` 同源），`measure_menu`+`place_floating` 防越屏（缓存带窗口/anchor 有效性校验），支持方向键/Home/End/Enter/Space/Escape。
  - **消息流与工具/审批**：`DocumentFlow` 文本排版不变，整张圆角卡片背景在 `draw_entries_view` 里用 `entry_rect`（`DocumentFlow` 测得高度）画在 `draw_document` 之前包住用户消息与思考折叠卡片；思考默认完成后折叠、手动覆盖优先，策略存 `reasoning_auto_fold`；代码块头部栏用 `polish_entry_code_headers` 原地后处理；工具/shell 卡片带状态 `Badge`+`chevron`、展开状态统一在 `card_expanded_map`；审批是 Composer 上方无全屏黑遮罩的会话内吸底卡片（非阻断鼠标外部）。
  - **反馈组件**：`ui::Dialog` 确认框（`active_confirm_kind()` 统一管理删除会话/删除主机/恢复覆盖，Tab 焦点陷阱、Escape 取消、Enter 确认、焦点归还）、`ui::Toast` 右下队列、`Spinner`+`Skeleton` 首字节占位、`draw_progress` 上下文细进度条、延时 `draw_tooltip`。
  - **性能与契约基线**：`EntryViewCache` 按内容签名缓存文档并受帧预算约束，`jing.perf` World 节点暴露 `frame_count`/`doc_rebuilds_total`/`last_frame_doc_rebuilds` 供 LAP 量化检查无全量重排；契约回归脚本 `tests/jing/test_jing_contract.py` 核对 `FE-00` 稳定 ID/19 命令/bounds 中心点击一致性；仓库宣传与验收截图位于 `docs/images/jing-ui-three-pane.png`（浅色主图）、`jing-ui-dark.png`（深色）、`jing-ui-narrow-folded.png`（窄窗折叠右栏），均由真实 KWin Wayland LAP 实拍生成。

- 景 `FE-11` World 与布局快照同源收口（2027-01-01 已完成）：
  - `LayoutSnapshot`（`app_view_state.hpp`）在原有 `sidebar/center/right/input_panel/input_field/toolbar` 基础上扩充了 `new_chat`/`fork`/`export_btn`/`archive`/`operations`/`memory`/`settings`/`search_field`/`session_viewport`/`session_anchor`/`status_label` 字段；`compute_layout_snapshot` 用纯公式（基于 `snap.sidebar` 推导左栏子矩形）填充它们，`status_label_rect()` 抽成共享函数（折叠时 `window_width-60` 避让展开按钮，修复了 `FE-10` 屏幕 `status_desc` 改了位置而 `jing.status` World bounds 仍写死旧坐标的不一致）。`draw`、`handle_pointer` 和 `sync_world` 对这些核心控件统一读取 `layout.*` 字段。
  - 新增长效契约测试 `tests/jing/test_jing_contract.py`（1 个二进制参数，需 `WAYLAND_DISPLAY`）：核对常驻核心 ID 与有效 bounds、按各节点 World `bounds` 中心注入鼠标点击验证驱动对应屏幕控件（模型/权限菜单打开、wish 聚焦、设置面板打开）、核对 5 个设置页签与模型/权限菜单动态子 ID 族、执行 `permission.set`/`model.set`/`session.new`/`wish.submit`/`session.list` 并用 `command` 空参调法区分 `"unknown command"` 核对全部 19 个命令已注册。以后改前端布局或 World 投影后应顺手跑它。

- 景 `FE-10` Dialog/Toast/Tooltip/Spinner/Progress 落地要点与测试纪律（2027-01-01）：
  - **`DialogDesc` 用法**：`draw_dialog(canvas, rect, desc)` 铺满传入 `rect` 画阴影圆角卡片 + title + 按 `\n` 分行的多行 detail；当 `action`/`cancel` 传空字符串时不画默认按钮且 `measure_dialog` 不加按钮行。我们传固定高 `264` 的外框（宽 `min(420, win_w-32)`），底部按钮区用 `draw_tracked_button` 画自己的按钮（删除 `danger` 主按钮、恢复 `primary`），`confirm_dialog_ok_rect`/`confirm_dialog_cancel_rect` 纯函数固定宽高（action 104、cancel 80、右距 24、底距 24、高 40），`delete_session_confirm_*_rect` 直接返回它们保证原 `jing.session_delete_confirm.ok`/`.cancel` bounds 同源。
  - **三类统一确认框**：`delete_session_pending_`（删除会话，兼容原 `jing.session_delete_confirm` World 树与 action）+ `JingUiViewState.confirm_dialog`（`kind` 为 `delete_host` / `restore_overwrite`，World 节点 `jing.confirm_dialog` / `.ok` / `.cancel`）。`active_confirm_kind()` 统一判活，键盘 Escape 取消、Enter 确认、Tab 焦点陷阱在确认/取消两键间循环（`view_state_.confirm_dialog_focus`），其它键全拦截；鼠标仅认两按钮，其它位置全拦截。关闭/确认后 `view_state_.focused_control_id` 恢复为打开时记录的触发按钮 `restore_focus`；`sync_world` 中确认/取消按钮与 `set_button`/`add_settings_node` 在 `focused_control_id` 命中时附带 `LIBLIUI_AGENCY_NODE_FOCUSED`，供 LAP 直接检查 `state.focused` 验证焦点锁定与焦点归还。
  - **删除主机**：原 `host_delete_pending_` 是二段点击确认，现改为 `Dialog` 确认框；`delete_remote_host` 若发现同名确认框已开则视为确认执行（兼容外部旧二段 invoke 调用），真实删除逻辑在 `perform_delete_remote_host`。恢复覆盖：鼠标与 `settings_action` 的 `start_recovery_restore` 调用全部改走 `request_recovery_restore` 先弹确认框，确认后才调 `start_recovery_restore`。
  - **像素坐标脆弱测试维护纪律**：`test_jing_render.py` 用 `status` 文案 `"已展开工具条目"` 当动作信号（勿乱改 `status` 既有文案！`FE-08` 改成“工具卡片”导致失败已恢复原文案）；且它测控制流工具折叠依赖右栏“实时流”，在 `FE-09` 默认终端卡片视图下需先点 segmented 右半切到实时流再点工具。`test_jing_recovery.py` 硬编码旧像素 `(100,725)` 点设置在 `FE-04` 网格化后失效，已改为用 `observe.snapshot` 找 `jing.settings`/`jing.settings.tab.recovery` 等节点 bounds 点击中心，并在恢复确认框弹出后点击确认完成恢复（保留真实鼠标 `input.inject` 链路）。
  - **FE-10 落地补充细节（已完成验证）**：① `SkeletonDesc.color` 默认色在浅色 `elevated` 卡片上太淡几乎看不见，需显式 `sk.color = ThemeColor::line`（spinner 默认暖色可见）。② `test_jing_render.py` 卡工具点击的深层原因：一是右栏默认成了终端卡片需先切实时流，二是 `FE-08` 改了 `status` 文案成“工具卡片”（恢复为“已展开工具条目”后立刻通过——诊断日志显示卡片 `card_exp` 一直在正常切换，只是文案不匹配测试导致测试反复点击交替切换！），另加了 `toggle_entry_at` 头部行文字右侧空白兜底（按 `cache.entry_metrics` 槽位 y 区间定位 entry，点击卡片头部任意位置可切换）。③ 通用确认框按钮 invoke 由 `world_action` 的 `jing.confirm_dialog.ok`/`.cancel` 处理，原 `jing.session_delete_confirm.ok`/`.cancel` 旧分支已合并替换为统一的 `confirm_active_confirm_dialog`/`close_active_confirm_dialog`（避免重复分支）。④ `export_conversation` 成功末尾有 `push_toast("已导出会话 JSONL/HTML", "download", false)`，LAP 点左栏导出按钮即可验证 Toast。
  - **Toast/Tooltip/Spinner/Skeleton/Progress 接口**：`ToastDesc{text, icon, error}`（`measure_toast`/`draw_toast`，`error=true` 用错误色，`icon` 如 `copy`/`download`/`cloud-off`/`check`）；`TooltipDesc{text}`（`measure_tooltip`/`draw_tooltip`）；`SpinnerDesc{thickness, phase}`（`draw_spinner` 需每帧推进 phase 并 `request_frame`）；`SkeletonDesc{radius}`（`draw_skeleton`）；`draw_progress(canvas, rect, value)`（value 0..1 细进度条）。Toast 绘制在 `draw` 末尾（队列 ≤3 条、3.6s 自动过期清理，不拦截鼠标）。

- 景 `FE-09` 右栏折叠/终端卡片/segmented 事实与坑（2027-01-01）：
  - **停止与 PTY 输入 UI 线程安全入口**：`Agent::request_stop_job(job_id)` 是专为 UI 线程设计的安全停止方法（jobs 面板停止按钮与 `world_action` 用它，绝不调 `shell_stop` 工具同步阻塞）；PTY 输入用 `Agent::shell_input(json)`（JSON `{"job_id": "...", "data": "...\n"}` 写入 stdin）。
  - **不可偷用 `shell_poll` 拉输出**：`shell_poll` 会消费模型待读缓冲，终端卡片绝不能调它。`ShellJobInfo`（`agent.hpp:683`）只含 `id/command/pid/tty/finished/background/exit_code/has_exit_code` 无输出正文；`AgentEvent`（`kind/title/text/history/call_id`）无 `job_id` 字段、`tool_output` 的 `entry.text` 是纯 stdout 文本。因此终端卡片分组按 `system` channel 流顺序解析：`shell · 命令`（或 `shell`）开新组 → 后续 `is_shell_stream_entry`（`shell · stdout`/`stderr`）累计进该组 `output`（有界尾部 24KB）→ 含 `结果` 的 shell 标题用 `parse_shell_display(entry)` 取 `job_id`/`exit_code` 标记完成与 job 归属，再与 `jobs_snapshot_`（`ShellJobInfo`）交叉更新运行状态。最新命令组排在最上方，每组输出预览显示**尾部最近几行**（终端尾行语义）。
  - **旧 `jing.jobs.stop.<index>` 不可占用**：它是 jobs 面板行下标 ID 且 `world_action` 要求 `jobs_panel_open_==true`。右栏终端卡片用全新独立 `jing.terminal.*` 节点族：`jing.terminal`（容器）、`jing.terminal.stop.<job_id>`、`jing.terminal.output.<key>`、`jing.terminal.input.<job_id>`，配 `jing.right.collapse`（右栏折叠/展开 toggle）。卡片矩形统一由纯函数 `compute_terminal_card_layouts` 计算供绘制、点击和 `sync_world` 三方共用。
  - **布局联动**：`view_state_.right_panel_collapsed` 持久化 `app_settings.right_collapsed`；`resolve_column_pair_for` 加默认参数 `right_collapsed=false`（true 时 `right_out=0`，中栏自动占满剩余宽），无参函数读 `set_right_panel_collapsed` 同步的全局 `g_right_collapsed`（`prepare_frame_data` 每帧同步）。折叠时隐藏右栏全部内容只画右上角 `right_collapse_button_rect()` 展开 `icon_button`（`chevron-left`/`chevron-right` 内置图标）；右栏拖拽分栏在折叠时禁用右把手。`system_rect()` 下移到 `panel.y+90`（高 `panel.height-106`）给 `y+50`（高 30）的 `segmented`（两等分 `cell_width=rect.width/2`，`proportional=false` 时点击按 x 半分判断索引）让位（右栏副标题 `控制 · shell I/O` 已省略以免与 segmented 重叠，标题“系统”在 `y+36` 基线）。分段模式 0=终端卡片（默认）、1=原始实时流（`app_settings.system_view_mode` 持久化）。
  - **落地补充与同步坑（已踩并修）**：① `toggle_right_panel_collapsed` 必须把 `set_right_panel_collapsed(view_state_.right_panel_collapsed)` 放在 `if` **外无条件立即调用**（不能只折叠时调 true 就等下一帧 `prepare_frame_data`）——因为 `world_action` 的 `finish()` 会立即调 `sync_world()`，而 `compute_layout_snapshot` 里 `snap.center` 读 `view_state` 但 `snap.input_field` 经 `center_rect_for` 读全局 `g_right_collapsed`，两者不一致会把错误宽度写进 `jing.wish` bounds！② 给 `Agent` 的 public UI 区加了薄包装 `write_shell_input(job_id, data)`（`agent.hpp`/`agent.cpp`），内部调 private `shell_input` JSON 入口复用本地加锁写 stdin 与远端 `control->input` 全部逻辑。③ PTY 输入焦点在 `view_state_.terminal_focus_job_id`（key 形如 `"job:<id>"` 或 `"g<n>"`），`terminal_edit_` 共享单 `TextEdit` 实例切换时暂存草稿到 `terminal_drafts`；键盘在 `handle_key` 搜索框分支前拦截，IME 在 `input_event` `apply_text_input` 段前拦截。④ `terminal_cards_total_height` 按固定公式（活跃带输入卡 156、完成卡 120、间距 10）算高度，`system_rect` 内的滚轮事件在终端模式下单独滚 `terminal_scroll`（不受 `system_view_cache_` 高度限制）。⑤ 折叠态展开按钮 `cb.active=true`（带柔和底色醒目），且中栏顶部 `status_desc` 标签右边缘在折叠态左移至 `window_width-60` 避让按钮。

- 景 `FE-08` 工具/Shell/审批卡片化设计事实（2027-01-01）：
  - **World/命令契约（不可删改）**：审批容器节点 `jing.approval`（支持 action `allow`/`deny`/`allow_turn`/`remember`），子按钮节点 `jing.approval.allow`/`allow_turn`/`remember`/`deny`（分别对应 rect 函数 `approval_allow_rect()`/`approval_allow_turn_rect()`/`approval_remember_rect()`/`approval_deny_rect()`）；另有 command `approval.allow`/`approval.deny`/`approval.allow_turn`/`approval.remember`。这些名称全部保持不动，只改矩形位置和卡片视觉样式即可让屏幕/点击/World 三方同步跟随。
  - **审批改会话内吸底非阻断卡片**：原审批为全屏 0.58 黑遮罩居中模态（挡住上下文且吞掉滚轮/外部点击）。`FE-08` 改为位于 Composer 上方 10px 的中栏吸底卡片（`approval_panel_rect` 高 246，宽 min(680, composer.width-8) 夹紧在中栏内），去掉全屏黑遮罩，用 `elevated` 卡片 + `accent` 1.5px 描边 + `triangle-alert` 图标 + `Badge("待确认")` + 内嵌圆角命令预览框 + 底部 4 按钮（`remember`/`allow_turn`/`allow`/`deny`）。`handle_pointer` 中只在点击落在卡片内部时消费（防穿透误点卡片下文字/按钮），**点卡片外部和滚轮事件放行**，使用户审批时可滚动查看聊天上下文；键盘 Enter 允许/A 本回合/Esc 拒绝保持原逻辑不动（兼容 `test_jing_background_modal.py` 等）。
  - **统一卡片展开 map（`card_expanded_map`）**：`JingUiViewState.card_expanded_map`（`unordered_map<uint64_t,bool>`）替代原先 `expanded_tool_entries_`/`expanded_shell_entries_`/`expanded_artifact_entries_` 三套分散 set 作为工具/shell/附件唯一展开状态源；`EntryRenderContext` 末尾追加 `const unordered_map<uint64_t,bool>* card_expanded`（原结构体的旧 set 指针字段保留为 nullptr 并作为 fallback 兼容独立测试构造），`EntryViewCache` 的 `artifact/shell/tool_expanded` 与 `add_entry_blocks` 统一经 `card_expanded_lookup` 读取；App 侧统一用 `card_entry_is_expanded(id)`/`set_card_entry_expanded(id, expanded)` 读写，不再散落操作 set。
  - **工具/shell 卡片外壳**：在 `draw_entries_view` 对 `entry.kind == tool`（含 `shell ·`、工具结果等）画圆角浅底描边卡片外壳（复用 FE-07 `entry_rect` 同源机制），右上角用 `measure_badge`/`draw_badge` 画状态 `Badge`（运行中 `accent`、退出码 `exit N`（0 为 neutral，非零为 `danger`）、超时/取消 `danger`），Badge 左侧画 `IconDesc{"chevron-down"/"chevron-right"}` 折叠箭头；体部文本由 `document_for_slot` 中对 `entry.kind == tool` 的 blocks `indent` 统一加 14px 内缩落入卡片内边距内，折叠头部行摘要用像素预算估算截断避让右上角 Badge（`chevron` 图标用 `libliui::ui::draw_icon(canvas, rect, IconDesc)`（需 `#include <libliui/ui/icon.hpp>`）或 `canvas.draw_icon(name, rect, color)` 成员）。
  - **落地完成与测试关键坑（已验证）**：`jing.approval` 是 `set_node` **常驻 World 节点**（无审批时也存在、`value=""`、无子按钮），**只有 `approval_command_` 非空时才挂载 4 个 `set_dynamic_node` 子按钮（`jing.approval.allow` 等）**。所以 LAP 脚本判断“有待批审批/审批已消失”**必须看 `jing.approval.allow` 子按钮是否存在（或 `jing.approval.value` 非空），不能只看 `jing.approval` 是否存在**（否则会误判审批一直在而超时或错误调用 `approval.allow` 报 invalid state）。
  - **已落地**：统一展开状态 `view_state_.card_expanded_map`（`unordered_map<uint64_t,bool>`）+ `App::card_entry_is_expanded`/`set_card_entry_expanded`；`EntryRenderContext` 末尾 `card_expanded` 指针指向它（旧 3 个 set 引用成员已删除，旧指针字段在结构体中保留为 `nullptr` 仅作独立测试 fallback）；`toggle_entry_at` 工具卡片分支对两个 channel 都生效；审批按钮传了 `action_node`（`jing.approval.allow` 等）支持 Tab 焦点。定点 `test_jing_smoke.py`/`test_jing_process_fold.py`/`test_jing_jobs.py`/`test_jing_background_modal.py`/`test_jing_agency.py` 全部 rc=0。

- 景 `FE-07` 消息流卡片化与思考折叠的前人经验及排版机制（2027-01-01）：
  - **思考折叠 UX 前人经验（检索来源）**：
    - [happyclaw PR #505](https://github.com/riba2534/happyclaw/pull/505)：主流模式是**流式思考默认展开 → 完成后折叠为“思考过程 · 行数/耗时”摘要条**，**用户手动切换过状态必须尊重其选择不再自动折叠**；折叠后必须保留可点击展开入口（整块消失会让用户失去回看推理的入口，还导致下方内容向上猛跳）。
    - [DeepSeek Harness 思考尾行笔记](https://raw.githubusercontent.com/deepseek-ai/deepseek-harness/47f943859bef60e4160492346772ded9b24f765a/.agents/notes/implemented/feature/2026-08-02-web-thinking-tail-scroll.md)：折叠态若只显示首行摘要，流式 delta 更新时摘要静止会让用户误以为模型卡死——活跃流式思考需展示实时内容或跟随最新非空行。
    - [atomic-chat ADR](https://raw.githubusercontent.com/atomicbot-ai/atomic-chat/d47e998e98b68855e8a921d3bffe773a6c4b8050/docs/decisions/2026-09-17-reasoning-stream-layout-stability.md) 与 [pi-agent-dashboard 折叠计时器提案](https://github.com/BlackBeltTechnology/pi-agent-dashboard/blob/9524d80b1cac176dbac9139029f580cc6bc8f4ac/openspec/changes/archive/2026-07-04-reasoning-auto-collapse-timer/proposal.md)：折叠态与展开态切换要注意阅读位置滚动稳定（景的 `EntryViewCache` 已有 `sync_view`/`flow_scroll` 滚动锚点保护）；折叠策略可配置（默认完成后折叠，可切保持展开）并存入 `app_settings`。
  - **不破坏 `DocumentFlow` 高度同源实现卡片/容器的方法（无需改公共 ABI）**：
    - `LIBLIUI_UI_DOCUMENT_BLOCK_CODE`（`document.cpp:755`）**只画 `FILL` 浅底圆角 6px 矩形 + `LINE` 1px 描边，不强制 mono 字体**（等宽由 run 自己的 flag 决定），文本内缩 `pad_x`/`pad_y` 且 `box_height = pad_y*2 + text_height` 计入 `measure_document`/`DocumentFlow` 高度；底层 `measure_text_runs`/`draw_text_runs` 支持单 run 内含 `\n` 多行换行。
    - 因此用户消息正文块、思考折叠头部/正文块直接用 `BLOCK_CODE` style + 合适 `pad_x/pad_y` 作为**圆角卡片容器**，高度完全由 `DocumentFlow` 测量，`EntryViewCache` 正常缓存高度，`point.block == 0` 点击切换逻辑保持有效（头部恒为 entry 的第 0 个 block）。
    - **代码块头部栏景侧后处理**：公共 `markdown::end_code` 本就在代码块上方输出一行 `language` + `copy_text`（带 `jing-copy-code:<n>` 链接）block，紧跟一个 `CODE` block。在 `EntryViewCache::document_for_slot` 的 `cached.desc = cached.builder.make(cached.blocks)` **之后**，调 `polish_entry_code_headers(cached.blocks)` **只原地修改 `DocumentBlock` 的 `style`/`pad_x`/`pad_y`/`spacing_*` 字段（绝不 insert/erase/push 改变 vector 大小）**：把“下一个 block 是 CODE 且自身含 `jing-copy-code:` 链接 run”的头部 block 设为 `CODE` style、`pad_x=12, pad_y=5, spacing_after=0`，下方代码块 `pad_x=12, pad_y=9`——两块同色圆角块紧贴（交界处 1px 线自然成为头部栏分隔线），`cached.desc` 的 span 自动看到新样式，测量/绘制/链接命中/选区全部同源，且不改公共 `markdown.cpp` 与 ABI。
  - **思考折叠状态与契约底线**：默认策略由 `app_settings.reasoning_auto_fold`（默认 `"1"` 自动折叠）控制；用户手动展开/收起用 `view_state_.expanded_process_entries` 与新增 `collapsed_process_entries` 两个集合互相排斥维护，覆盖默认策略。`toggle_entry_at` 与 World `jing.message.<id>`（process 节点新增 `invoke` action）统一调 `App::toggle_process_fold(entry_id)`。`jing.message.<id>` 的 `name`（`entry.title`）和 `value`（`world_message_preview` 全文）保持不变，`test_jing_process_fold.py` 要求折叠后 `jing.chat` `numeric.max <= 400`（我们折叠卡片总高约 50px 实测 `numeric.max=0` 全在视口内）。
  - **FE-07 血泪坑复盘（时间戳乱码的最终根因与正确卡片方案）**：
    1) **原代码注释警告过的坑真的会再踩**：为了消除 Clang `-Wdangling-assignment-gsl` 警告把 `const std::string s = ...` 声明进 `if (timestamp > 0) { ... }` 内层块里，出了 `if` 花括号 `s` 立即析构，外层 `head_runs` 里的 `string_view` 随后传给 `add_owned_runs` 时读的是已释放内存（hex 打印出来是 `0x55cd...` 堆指针字节 → 屏幕显示彩色乱码方块+半截残留字符）。**正确做法**：持久 `std::string` 局部变量必须声明在与 `add_owned_runs` 调用**同一个外层块作用域**（如原代码 `std::string time_text;` 声明在 `if` 外）或者干脆用 `builder.add_owned`（内部拷入 `owned_text_` deque 零悬垂，逐行加还带 `indent`）。
    2) **多行文本绝不能逐块都设 `BLOCK_CODE` style**：`DocumentBuilder::add` 会按 `\n` 把字符串拆成 N 个独立 paragraph，全设 `BLOCK_CODE` 会画成 32 个互不相连的小胶囊框（截图巨丑）！**正确方案（已落地）**：内部全部用普通无底色文本行（用户标题/正文/操作行用 `indent=16`，思考分组行用 `indent_base=14` 并保留 `[工具]` label 高亮和 `[结果]` caption +14 缩进），**整张圆角卡片背景在 `draw_entries_view` 的 `content` lambda 里 `draw_document` 之前画**：`card_bg = {entry_rect.x+2, entry_rect.y+4, entry_rect.width-12, entry_rect.height-8}`（`entry_rect.height` 由 `cache.entry_metrics` 即 `DocumentFlow` 测量得到），填 `ThemeColor::fill` + `line` 细描边，用户消息圆角 12、思考卡片圆角 10。这样多行文本共享一张完整卡片、上下内边距对称、选择/链接/高度缓存全部原生工作。
    3) 设置开关：设置→工作区页 `reasoning_fold_button_rect(0/1)`（`y = panel.y+436`），World 按钮 `jing.settings.reasoning.autofold` / `jing.settings.reasoning.keep`（`settings_action` 处理），`app_settings.reasoning_auto_fold` 存 `"1"`/`"0"`。单条导出链接 `jing-export-entry:<id>` 写到 `session_root()/exports/message-<id>.md`。

- 景 `FE-06` 菜单组件化（`ui::Menu` + 统一 overlay）源码事实与取舍（2027-01-01）：
  - **为什么选统一 overlay 栈而非独立 `xdg-popup` `Window::create_popup`**：`PopupController`（`ui/popup.hpp`）本身只是纯内存 bool 状态机（头文件注明 xdg_popup 回调需宿主自行连接）；而 `Window::create_popup`（`src/core/window.cpp:1072`）创建**独立 Wayland surface 窗口与独立事件回调**——键盘焦点会被 popup surface 接管，而景的 LAP `input.inject`（`window->inject_key`/`inject_pointer`）与 World 菜单树都在**主窗口单一 surface** 上。改用独立 xdg-popup 会导致 `input.inject` 键盘测试与主窗口 World 投影脱节。方案 §10.6/§10.7 明确允许“退回 FE-06 统一 overlay 栈管理器”，故菜单全部在主窗口内 overlay 绘制，键盘/指针仍在主窗口处理。
  - **`ui::Menu` 几何与绘制事实（`src/ui/public/menu.cpp`）**：`menu_padding=6`、`item_height=34`、`separator_height=9`；面板画双层阴影 + `elevated` 圆角底 + 描边并 `push_clip(rect)`。支持 flags：`checked`（在**右侧尾部**画主题色 `"check"` 对勾）、`danger`（`danger` 色文字）、`separator`（画分隔线，**允许 `label` 为空字符串**，占 9px 高）、`disabled`、左侧 `icon`（有任一非空 icon 时整列文本起点 `row.x + 36`，否则 `row.x + 12`）；label 内部有 `push_clip` 防越界，宽由 `measure_menu` 算（`clamp(max_label_w(+18 if checked) + (has_icons?64:40), 136, 320)`），高度精确公式 `12 + Σ(普通行 34 / separator 9)`。
  - **官方无状态几何与浮动定位 API**（`menu.hpp` / `layout.hpp`）：`measure_menu(canvas, desc)` 测宽高；`menu_item_rect(desc, rect, idx)`（行外框 `{rect.x+6, y, rect.width-18, h}`）；`hit_menu(desc, rect, x, y)`（自动跳过 separator 返回 ui 下标）；`libliui::ui::place_floating(anchor, LayoutSize{w,h}, bounds, gap, prefer_below)` 水平居中于 anchor 并 clamp 在 bounds 内、垂直按 prefer_below 尝试优先侧不足自动翻转再不行选大侧并夹紧。我们 bounds 统一传 `{8, 8, win_w-16, win_h-16}` 保证菜单不超出屏幕边缘。
  - **含 separator 的下标映射**：`MenuItem` 数组包含 separator（模型菜单在 `model_count` 下标插 1 个 separator 分隔“模型组”与“思考强度组”；会话菜单在已归档时于 ui 下标 2 插 separator 把“删除”独立分组并标 `danger`）。映射规则：模型逻辑 `i`→ui `i`；强度逻辑 `j`→ui `model_count + 1 + j`；会话逻辑 `0/1/2`→ui `0/1`（未归档）或已归档 `0→0, 1→1, 2→3`（跳过 ui 2 separator）。行矩形统一按 `menu.cpp` `item_band` 公式算，绘制（`draw_menu` 传同一外框 rect）、`handle_pointer` 点击（`row_rect`）、World `sync_world` 子项 bounds（同一 `row_rect`）三方像素级同源；外框 rect 由 `draw_component_menu` 用 `measure_menu`+`place_floating` 算好后通过 `set_cached_overlay_menu_rect(kind, rect)` 缓存，`model_menu_rect()` 等无参函数优先读该缓存保证三者完全一致。
  - **键盘导航**：景 `ui::Menu` 是 draw-only（`menu.h` 明示不存 open/focus 状态），键盘高亮索引由宿主 `JingUiViewState.overlay_menu_focus` 管理并传给 `MenuDesc.focused`（库画 `focus_ring`）；`menu_key_nav` 区分键盘导航与鼠标 hover（鼠标 `move` 自动清回鼠标 hover 模式）。方向键 Up/Down 在可选行（跳过 separator/disabled）中循环、Home/End 跳首尾，Enter/Space 直接调 `world_action(this, node_id, "invoke", nullptr)` **复用既有业务逻辑**；Escape 关闭菜单；菜单开着时其它按键一律拦截不透传底层输入框。
  - **顺手修复既有 World 契约缺口**：原 `sync_world` 暴露了 `jing.session_menu.rename`（带 `invoke` action）但 `world_action` 漏写该分支（外部调用会报 INVALID_STATE），本次补齐 `jing.session_menu.rename` invoke 分支（关闭菜单并 `open_rename_session_dialog`）。
  - **落地补充（已完成并验证）**：`draw_model_menu`/`draw_permission_menu`/`draw_session_context_menu` 函数体统一调 `draw_component_menu(canvas, kind)`（在 `app_composer.cpp`），条目数据由 `App::build_menu_entries(kind)` 生成（含 `node_id` 对应 World 稳定节点 ID）；外框矩形 `measure_menu`+`place_floating` 算出后调 `set_cached_overlay_menu_rect(kind, rect)` 写入 `app_ui_common` 缓存。
  - **陈旧缓存越界坑（已踩并修）**：菜单关闭期间窗口被缩放，重开菜单的**首帧** `sync_world` 在 `draw` 之前执行，若 `model_menu_rect()` 无脑返回上次缓存矩形会拿到旧窗口坐标（实测 `y+h=750` 超出新窗口高 `552`）。修复：`MenuOuterCache` 同时记录缓存时的 `win_w`/`win_h`/`anchor`（触发按钮矩形），`model_menu_rect`/`permission_menu_rect` 只有当这三者与当前值匹配才用缓存，否则现场用 `place_overlay_outer`（`place_floating` + 精确高度公式 `12+N*34+9` 等，宽度沿用最近测量宽）重算——与 `draw` 下一帧算出的矩形完全一致。
  - **`input.inject` 键盘测试键名坑**：`input_event` 的 `"key"` 字符串走 `xkb_keysym_from_name`（XKB 大小写敏感符号名），**`"Enter"` 会报 `invalid argument`，必须传 `"Return"`**（或 `"KP_Enter"`），方向键传 `"Up"`/`"Down"`、`"Home"`/`"End"`、`"Escape"` 均有效。

- 景 `FE-05` Composer 多行自适应输入卡片经验与底层事实（2027-01-01）：
  - **前人 auto-size 踩坑经验（动手前调研）**：
    - [agent-zero #1873](https://github.com/agent0ai/agent-zero/issues/1873)：只在“输入事件”时重测高度，遇到分栏拖拽/侧栏开关/窗口缩放等非输入宽度变化会把瞬时高度冻结（框迟迟不回弹直到下次敲键）。**本项目对策**：`sync_composer_metrics()` 在 `prepare_frame_data` 与 `draw` 开头按**当前真实文本宽度**调 `input_text_layout()->measure` 无状态重算 `line_count` 与 `line_height` 写 `view_state_`，绝不靠文本脏标记触发重测；`FE-04` 的分栏拖拽调栏宽时 Composer 高度逐帧跟随。
    - [omnigent #5394](https://github.com/omnigent-ai/omnigent/pull/5394)：Web auto-size 先塌陷再测 scrollHeight 引起闪烁。原生对策：测量纯只读（`measure` 不改布局状态），高度由 metrics 直接计算。
    - [t3code #11987](https://source.tanstack.com/@pingdotgg/t3code/issues/11987)：固定 2 行高把最后一行切半、工具按钮叠在文字上导致文字从按钮下穿过。**本项目对策**：`input_field` 矩形高度取 `visible_lines * line_height + 20`（`visible_lines = clamp(line_count, 1, 8)`，`20` 正好对应 `draw_input_editor` 内部 `field.height - 20` 的上下内边距，使 `input_visible_lines_` 精确等于整数 `visible_lines` 不切半行）；工具行 `y` 比 `input_field` 底边再低 `6px`（零重叠），`draw_input_editor` 的 `push_clip(field)` 严格把文本裁在 `input_field` 内。
    - 发送后 `input_edit_` 清空 → 下一帧 `sync_composer_metrics` 自动把高度降回最小 1 行（约 100px 卡片总高），无需手工重置高度代码。
  - **`MenuButton` 源码事实（`src/ui/public/menu_button.cpp`）**：`MenuButtonDesc` 支持 `label`/`icon`/`kind`（推荐 `ButtonKind::tonal` 柔和主题色底替代灰胶囊）/`state`（复用 `ButtonState`）/`height`；其绘制是先在**整个 `rect`** 上调 `draw_button`（icon+label 整体居中），再在右侧画 `"chevron-down"` 图标——**没有给 chevron 预留 label 偏移**！因此 `MenuButton` 的 `label` 必须先按 `rect.width - 76` 用 `fit_text_to_width` 截断，否则窄按钮下文字会撞到右侧 chevron 上。原生最小高度由库内 `button` 处理，外层可写 `App::draw_tracked_menu_button` 复用 `button_bridge_frame_`/`button_states_` 获得 hover/press/focus 与 Tab 焦点环。
  - **统一工具行不折行原则**：景原 `composer_toolbar_wraps_for` 双行阈值会在窗口/分栏宽过阈值时突然让 Composer 跳高 40px；`FE-05` 改为**固定单行工具行**（从左到右紧凑自然宽排列：`desktop_control`（84px，`label="控制"` `icon="keyboard"` ghost/ready 时 tonal）→ `permission` tonal `menu_button`（理想 162 最小 116）→ `model` tonal `menu_button`（理想 232，窄窗先压它）→ 右侧贴右固定 92px 宽 `send` 主按钮（`icon="send"` / busy 时 `icon="square"` `kind=danger`），余量留白在 model 与 send 之间，只有空间不足才收缩并 `fit_text_to_width(label, rect.width-76)` 截断，永不折行；`composer_toolbar_wraps_for` 恒 false 兼容旧签名）。
  - **高度计算与裁剪两个已踩并解决的坑**：
    1) **行高口径必须统一用字体 `input_line_height_`**（`draw_input_editor` 里 `font_metrics->line_height`），不能用 `layout->measure` 的 `metrics->height / line_count`（行框总高口径偏小会算出错误行高导致可见行数与 `caret_line` 错位）；`field.height` 取 `visible_lines * lh + 20.5f`（`20` 对应 `draw_input_editor` 的上下内边距，多 `0.5f` 防浮点除法向下取整少算 1 行），卡片总高 `field.height + 78.5 - 20`（即 `composer_height_fixed_extra = 78.5`，公式为 `6 + (v*lh+20.5) + 6 + 36 + 10` 化简常数 78.5 对应 `field.height = v*lh + 20.5` 时 `panel_h = 6 + field.height + 6 + 36 + 10` = `v*lh + 78.5`，两者一致）。
    2) **滚动截半行根因在 `push_clip` 上界**：`draw_input_editor` 原 `push_clip` 用 `field.y + 1`，包含了上方 `10px` 的 `text_top` 内边距，导致滚动后**可见窗口外的前一行**底部伸进这 10px 空隙露出半截笔画；把 `push_clip` 上界改为 `text_top`、高度改为 `field.height - 20`（严格限定在可见行框区）后彻底消除半截残行。
  - **所有 `string_view` 字段（`ListItem`、`ButtonDesc`、`MenuButtonDesc`、`ChipDesc` 等）禁止赋 `std::string` 临时返回值**：Clang `-Wdangling-assignment-gsl` 报 `-Wdangling-assignment-gsl` 警告时必须立刻修，把临时结果先存 `const std::string` 局部变量再接 `string_view`，否则分号结束即悬垂 UB。
  - **同源接线**：`compute_layout_snapshot` 显式调 `input_panel_rect_for_metrics`/`input_field_rect_for_metrics`/`composer_toolbar_rects_for_metrics(win_w, win_h, view_state.composer_line_count, view_state.composer_line_height)`；无参 `input_panel_rect()`/`input_field_rect()`/`composer_toolbar_rects()` 读 `g_composer_lines`/`g_composer_lh`（由 `sync_composer_metrics()` 内调 `set_composer_metrics` 更新，`prepare_frame_data` 与 `draw` 开头都调用）；`draw()` 里画输入编辑器传 `layout.input_field` 与 World `jing.wish` bounds 完全一致；`draw_tracked_menu_button` 复用 `button_states_`/`button_bridge_frame_` 支持 hover/press/focus 和 Tab 焦点环。

- 景 `FE-04` 左栏组件化与三栏 Splitter 落地事实（2027-01-01 已完成）：
  - **左栏结构**：`new_chat` 改为 `label="新对话"`、`icon="plus"`、`ButtonKind::primary`；搜索框换 `draw_search_field`
    （保留 `search_edit_` 编辑模型与 caret 绘制，caret `pad=36`、右界 `field.right-34`，`x` 清除区点击在 `handle_pointer` 搜索框
    分支内清空文本并 `search_refresh()`，外层 `push_clip(field)`）；底部导航改为 **2×2 `ghost` 网格**：第 0 行（`y=height-94`）
    `archive`（`folder`，label 冷归档）、`operations`（`list-ordered`，label 账本），第 1 行（`y=height-52`）`memory`
    （`sparkles`，label 记忆）、`settings`（`settings`，label 设置），四个都传了 `action_node`（`jing.archive`/`jing.operations`/
    `jing.memory`/`jing.settings`）供 Tab 焦点 invoke。`sidebar_session_viewport()` 高度改为 `max(80, sidebar.height-314)`。
  - **`ui::List` 分段虚拟化**（2027-01-01 青瓷打磨起左栏已改应用层 `draw_sidebar_row` 扁平自绘、不再调 `draw_list`，以下 `lrect`/`ListItem` 细节仅留作历史与库级 `ui::List` 参考；行高 48、header 30 的步距与命中/World bounds 口径仍有效）：非 header 会话行 `SidebarSessionItem.height` 改为 `48.0f`（`sidebar_session_at` 与 World `jing.session.*`
    bounds 都按 `item.height` 累加自动同步）；`search_result_height` 改为 `48.0f`（`sidebar_search_result_at`、`sidebar_max_scroll`
    与 `jing.search_result.*` bounds 自动同步）。绘制按 header 切段，每段只把可视范围 ±1 行缓冲子集传给 `draw_list`，
    `list_rect = {session_view.x-4, first_row_screen_y-8, session_view.width+8, n*48+16}`（第 k 行屏幕 y = `first_row_screen_y + k*48`）。
    **血泪坑已修**：`fit_line` 返回的临时 `std::string` 绝不能直接赋给 `ListItem.label`（`string_view` 会悬垂，Clang
    `-Wdangling-assignment-gsl` 会报警）——必须先 `push_back` 进 `reserve` 过的持久 `std::string` vector，循环结束后再组装 `ListItem`。
  - **三栏 `Splitter` 拖拽**：`JingUiViewState` 持有 `sidebar_width_px`/`right_width_px`（0=默认）与 `splitter_left/right_*` 状态；
    `app_ui_common` 的 `resolve_column_pair_for(w, left_pref, right_pref, l, r)` 是所有三栏矩形（`sidebar_rect_for`/`center_rect_for`/
    `right_rect_for` 与 `compute_layout_snapshot`）的唯一宽度来源（`prepare_frame_data` 帧首用 `set_column_width_overrides` 同步无参
    函数）。把手厚 4px，布局 `ratio=(left_w-2)/(area.w-4)` 与 `splitter_drag_ratio` 严格互逆。拖拽中只改内存偏好，`release` 且
    `moved`（位移 >2px）时才 `session_store->set_app_setting("sidebar_width"/"right_width", px)` 落盘；双击把手清偏好为 `"0"` 回默认宽；
    首次 `prepare_frame_data` 从 `app_setting` 读取（`try/catch` 防脏值）。拖拽中 move/release 在 `handle_pointer` 顶部拦截处理，
    非拖拽左键 press 在 `press left` 门槛后第一行处理，hover 更新在非拖拽 `move` 分支。
  - **悬停 `ellipsis` 动作**：`session_hover_ellipsis_rect()` 在当前鼠标所在会话行右侧给出矩形区域并画 `icon_button("ellipsis")`，
    点击它打开与右键完全相同的 `session_context_menu_`（不切换会话）。

- 景左栏扁平融合与青瓷主题打磨事实（2027-01-01，已完成定点验证）：
  - **前人经验来源（调研后采用，非撞墙后查）**：① Linear 官方 UI 重设计 <https://linear.app/now/how-we-redesigned-the-linear-ui>
    （Line over depth：结构面用低对比 1px 分隔线而非阴影，阴影只留给真正浮动的菜单；Sidebar alignments：label/icon/button 垂直水平
    严格对齐，壳层安静不抢内容注意力）——对应本项目侧栏 `ui::List` 硬编码阴影+elevated 托盘在灰底上像浮层、选中橙色大胶囊过抢的根因；
    ② VS Code 官方 Color Theme Reference <https://code.visualstudio.com/api/references/theme-color>（`list.hoverBackground`、
    `activeSelectionBackground` 以背景色区分选中、文字保持前景灰阶而非反白）——对应把选中标题从 `on_accent` 反白改回 `text`、
    副标题保持 `text_dim`；③ Zed `project_panel` PR #23403 <https://github.com/zed-industries/zed/pull/23403>（非聚焦项边框与背景
    同色不画可见边框）——对应「导出」「分支」改 `ghost` 无边框与列表行无描边。
  - **左栏绘制事实**：非搜索与搜索态统一调 `app_ui_common` 的 `draw_sidebar_row`（扁平静默融入侧栏、选中填自定义 `accent_soft`
    + `accent` 16px 图标 + `text`/`text_dim` 字、hover 填 `hover`），分支行按 `min(depth,4)*14` 缩进（`corner-down-right` 图标）。
    可视背景矩形纯函数 `sidebar_session_row_visual_rect`（`view.x+4`、宽 `view.width-8`、高 44、`row_top+2`，左右恰与
    `new_chat`/`search_field` 的 `sb_x+14` 对齐），ellipsis 矩形 `sidebar_session_ellipsis_rect`（22×22 垂直居中于可视行，
    `vis.right-26` 起）供绘制、`session_hover_ellipsis_rect` 与 hover 文字避让宽度三方共用；**逻辑步距仍 48、header 仍 30，
    `LayoutSnapshot` 坐标未动**，所以契约 bounds 点击测试全过。搜索 scope「全部/当前」去描边改透明/柔雾底，「会话」标题基线按
    `button.cpp` 的 `y+(h-lh)*0.5+ascent` 公式与右侧按钮文字像素级共线；Composer 权限/模型菜单常态改 `secondary`。
  - **LAP 抓图慢一拍的坑（已实证，勿再误判为绘制 bug）**：`AgencyFrameSnapshot`（`examples/common/agency_frame_snapshot.hpp`）
    按契约返回最近缓存帧并异步触发下一帧刷新；`scripts/lap capture` 只调一次 `render.snapshot` 不等代次，因此动作后单发一次
    `lap capture` 拿到的是**上一次抓图时刻的旧画面**。正确做法（脚本内用 `SourceFileLoader` 导入 `scripts/lap` 的 `LapClient`）：
    动作后在同一 Session 里先调一次 `render_snapshot` 记 `g0=result["frame_generation"]`，循环间隔 ~80ms 再调直到
    `frame_generation > g0` 再保存该响应像素（`set_frame` 在 `render_window` 的 `app.draw` 之后回调，代次增大必含最新绘制）。
  - **不弹窗打扰用户桌面的后台 GUI 测试/截图环境**：用 `kwin_wayland --virtual --width 1800 --height 1150 -s <唯一socket名>
    --no-lockscreen --no-global-shortcuts --no-kactivities --exit-with-session <可执行脚本>`。**包装脚本里绝不可硬编码覆盖
    `WAYLAND_DISPLAY`**（KWin 会自动给 session 注入正确 socket，硬编码会连错导致秒退）；设 `XDG_RUNTIME_DIR=/run/user/1000`、
    `DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus` 后，`ui.button_wayland`、`ui.document_image`、`test_jing_contract.py`、
    `test_jing_agency.py`（正常通过时 0 字节输出、rc=0，勿误判异常）、`test_jing_atspi.py`（连真实 org.a11y.Bus）均可实跑 rc=0。
- 景设置页重排的前人经验与改造基线（2027-01-01，UI 精致化长期目标第 1 批）：
  - **前人经验来源（官方 HIG 原文核实）**：① GNOME HIG Boxed Lists <https://developer.gnome.org/hig/patterns/containers/boxed-lists.html>
    ——「按语义分组为多个带 heading 的列表卡片；每行一般只放 1 个、最多 2 个控件；SwitchRow（标题+副标题+开关）、ActionRow（标题+副标题+单个动作按钮）、
    PropertyRow（属性名+值）、Editable List（删除按钮放行尾）；多段文字用字号/字重/颜色区分；开关行点击行背景即触发控件」——对应本项目原设置页把 4 个
    134px 按钮硬挤一行、开关用「：开/关」文字假扮、说明与标题不分组的问题；② Apple HIG Sidebars <https://developer.apple.com/design/human-interface-guidelines/sidebars.md>
    ——「侧栏导航项用熟悉符号图标标识、选中态清晰」——对应把顶部裸文字下划线 tab 改为左侧带内置图标的竖向分组导航栏（沿用左栏会话列表的 accent_soft
    选中风格，World `tab` 角色与 selected 不变）。
  - **布局同源铁律**：设置页 `handle_pointer` 命中已 100% 走 `xxx_rect()` 纯函数，World 按钮/输入框/tab bounds 也走同一批 rect 函数；
    重排时只改 `app_ui_common.cpp` 中的 rect 函数与纯函数行几何，draw 文字直接读行 title/sub 槽位纯函数（基线 = `r.y + r.height - 4`），
    World label 节点 bounds 也改读同一槽位函数，杜绝旧版 draw 文字坐标与按钮 rect 两套硬编码导致的重叠（旧版 `web_chat` 按钮曾与底部 `account_action` 重叠 14px）。
  - **重排实施结果（已验证并推送）**：面板放大为 `min(800,w-40) × min(600,h-40)`（最小窗口 1024×600 下 800×560），左侧导航宽
    `kSettingsNavWidth=168`（`settings_tab_rect` 为 36 高竖行、内置图标 user/folder/cloud/history/rotate-ccw）；右侧画布填 `bg`、
    分组卡片 `settings_card_rect`/`settings_col_card_rect` 填 `elevated` + 10px 圆角 + `line` 细边（三层表面对比清晰）；关闭按钮移到右上角
    `account_close_rect`（68×30）。所有开关行用 `draw_settings_switch_row` 画 40×22 真开关（`draw_toggle`）并返回整行 rect 作点击/World bounds
    （点行任意处可切换），`toggle.cpp` 修 off 轨道补 1px `BORDER` 描边、on 态 hover 叠半透明暗层、knob 加细边（`ui.toggle_c/cpp` Passed）。
    World 21 处 label bounds 与 draw 共用 `settings_row_slot`/`settings_*_slot`；备份页两栏卡片底边对齐，hosts 列表行扁平化（选中 `accent_soft`+右侧“当前”标记）。
    **两个过时测试同步修正**：`test_jing_recovery.py` 末尾硬编码像素点 tab/按钮改为 `click_node("jing.settings.tab.backup"/"jing.settings.state.run")`；
    `test_jing_host_add.py` 删除旧 `status`“再次点击确认删除主机”等待（FE-10 已改统一确认框）改为等 `jing.confirm_dialog.ok` 出现并 invoke 它。
    定点实测（虚拟 KWin + 真实 org.a11y.Bus）：contract、agency(PNG)、atspi、recovery、host_add、host_windows 与 toggle CTest 全过。

- 景通用列表弹层与确认对话框青瓷统一（2027-01-01，UI 精致化长期目标第 2 批）：
  - 原先内联在主 draw 的四个面板抽为独立成员函数 draw_jobs_dialog_panel / draw_archive_dialog_panel /
    draw_operations_dialog_panel / draw_memory_dialog_panel（app_window.hpp 内部声明），共享 draw_list_dialog_chrome /
    draw_list_dialog_footer / draw_list_card_box；外框统一 14px 圆角 bg 底 + line 细边 + 轻阴影 + 0.38 遮罩、
    右上角 68×30 关闭按钮（各 *_close_rect 移右上角）与底部左对齐页脚提示。
  - 行几何同源：新增 archive_row_box / operations_row_box / memory_note_row_box / memory_todo_row_box / jobs_row_box 与对应
    *_text_box 纯函数；draw 文字 draw_settings_row_text 的 reserve 参数必须与 *_text_box 完全一致。冷归档/账本卡高随可见行数
    收缩；记忆改左右等高双栏卡（memory_notes_card_rect / memory_todos_card_rect，互不依赖行数）；World 5 组行 label bounds 同步。
  - 确认对话框：440×232，底部 72px 按钮栏配分隔线、32 高按钮（cancel secondary / ok danger 或 primary），detail 逐行像素截断；
    dialog.cpp 阴影 blur 由 56/4 调轻为 28/6。定点实测 8/8 全 rc=0（jobs、session_delete、recovery、host_add、goal、contract、agency(PNG)、atspi）。
  - 血泪坑（string_view 生命周期）：libliui::ui::DialogDesc.detail 是 std::string_view！曾把内层 {} 块局部 std::string fitted
    赋给 dd.detail 导致块结束析构、确认框正文乱码（实拍抓到）——缓冲字符串必须与 draw_* 同外层函数作用域，且避免 std::move 让 Clang 可检。
  - 血泪坑（脚本必查退出码）：曾因 Python 修改脚本中途抛异常但只看了 stdout 未查 exitCode/stderr，编译出「几何新版+绘制旧版」
    的错位画面——凡脚本改文件必须显式检查 exitCode == 0 与 stderr 无 Traceback，函数切片用配对花括号匹配。另确认 lap 模块的
    LapClient.call 直接返回解包后的 result（observe.snapshot 直接读 d[nodes]，勿再二次取 result）。


- **UI 精致化长期目标第 45 批调研与踩坑（菜单键盘首键落点与跨菜单脏焦点继承）**：
  - 前人经验来源：WAI-ARIA Menu Button / Radix DropdownMenu 键盘惯例：菜单已打开但尚无键盘焦点项时若存在 `checked` 选中项，首次方向键先将焦点置于当前选中项供用户确认位置（Select 控件打开即聚焦 selected item），无选中项才按 ↓/↑ 落首/末项；切换打开不同菜单应重置上一次的键盘导航状态，不应继承脏焦点。
  - **两个连环根因（靠临时 `fprintf(stderr)` 运行时打印真值破除非理性猜谜）**：① 模型/权限菜单原 `!in_selectable(focus)` 分支 `next_pos = cur_pos + 1` 让首次按 ↓ 直接跳过当前 `checked` 项——权限菜单从「工作区内修改」一下跳到「完全权限」。改为有 checked 先落 `checked` 本身。② 改完后模型菜单测试仍落偏，加临时打印抓到 `focus_before=2`：原因是**所有菜单打开入口都没重置 `overlay_menu_focus` 和 `menu_key_nav`**，上一个权限菜单按方向键留下的 `overlay_menu_focus=2` 被下一个打开的模型菜单直接继承，`in_selectable(2)` 为真走 `+1` 分支串台。修法：新增 `App::reset_overlay_menu_keyboard_state()`（声明在 `app_window.hpp` public 段因为 `view_state_` 在 972 行 private 段，World `world_action` 无法直接改私有 `view_state_` 需走公共方法）并在 6 处菜单打开入口统一调用。
  - **排查方法论教训（诚实纠错）**：中途两次看到截图不符合推演，先后猜了「测试脚本只发 press 未发 release 触发 key repeat」——加 release 后两张图 sha256 完全相同当场证伪了这个猜测；若继续靠脑内推演会一直在错的方向打转，**及时加一行 stderr 打印真实运行时变量值（`focus_before=2`）10 秒定案**，打印验证完立即删除并确认源码无残留。
  - **审计结论**：模型/权限菜单的 `handle_overlay_menu_key` Enter 和会话菜单 `world_action`（`session_menu.*`）都是先拷贝 `node_id` / `id` 到局部变量再关闭菜单执行动作，不存在第 44 批文本右键菜单那种「先清 target 再 action」的顺序问题。`tests/` 零 `Down`/`Up` 菜单落点断言，修改安全。
  - **第 45 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 跨菜单序列实测：权限菜单 1 次 ↓ + Enter 权限保持「工作区内修改」，2 次 ↓ 正常移到下一项（Esc 不改权限），紧接打开模型菜单 1 次 ↓ 准确落在第 1 项 `deepseek-flash`；6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 61 批调研与踩坑（中栏跨分辨率宽度自适应 + Markdown 表格 STRETCH 封顶 + LAP 断连根因破案）**：
  - 公开规范/同类项目来源：① WCAG SC 1.4.8 Visual Presentation（https://www.w3.org/WAI/WCAG21/Understanding/visual-presentation.html）：文本行宽建议 ≤80 字符、CJK 中文 ≤40 glyphs，过长行眼睛回扫易串行。② Anthropic `claude-code` Issue #63813（https://github.com/anthropics/claude-code/issues/63813）：宽屏下聊天面板文本拉满全宽（edge-to-edge）导致可读性下降，用户要求设 chat max-width cap——印证「一刀切拉满 1800px」不可取。③ Chrome 插件 Roomy/Wider Gemini（https://chromewebstore.google.com/detail/roomy-wider-ai-chats/...）：用户需要给表格更宽空间——印证表格想宽但短列小表不能无上限拉宽的平衡需求。
  - 放宽 Markdown 宽度的源码级安全边界（实测源码确认）：① 安全不变量：`EntryViewCache::measure_flow` 缓存键比较 `measured_width == content_width`（宽度变必重测），measure/draw/hit 全走 `entry_doc_layout_width` 与 `libliui_core_canvas_measure_text_runs(text_width)`，所以不会因放宽产生高度错位或选区偏移；`image_extent` 用 `scale=min(1.0f, available_width/img.width)` 只缩不放，图片绝不拉伸。② 表格变形根因：`src/ui/public/markdown.cpp:997` 把 `widths` 全部初始化为 `1.0f` 并在 1062 行设 `LIBLIUI_UI_DOCUMENT_TABLE_STRETCH`，`document_table.cpp:69` 列宽公式 `available_width * column_widths[c] / total` 使所有列严格等比拉满全宽。③ 表格安全封顶位置：在 `src/ui/public/document.cpp` 的 `table_descriptor` 把 STRETCH 的 `desc.available_width = min(max_width - block.indent, 1200.0f)`——因为 `document.cpp` 的 **measure（515 行）、draw（699 行）、position/hit（955 行）以及 `measure_table_block_offscreen` 全部经 `table_descriptor` 取宽**，改这一处测量高度、绘制宽度和命中全部自动同源，零 ABI 改动；且 `STRETCH` 全仓库只被 Markdown 表格设置，`tests/ui/test_document.cpp` 的 STRETCH 测试值只有 300px 不受影响。
  - 跨分辨率连续上限公式（避免分段跳变）：`conversation_max_width_for_center(center_width) = min(1440.0f, max(1280.0f, center_width * 0.5f + 640.0f))`——`center_width=1280` 时结果恰为 1280，`center_width=1600` 时恰为 1440，中间纯线性过渡（窗口拖拽宽度时无任何阶跃），再与 `center.width - 32` 取 min 后整条曲线完全连续。三档全屏实测：1440 屏 center=821 → chat 宽 788.8（不变）；1920 屏 center=1200 → chat 宽 1168（+288）；2560 屏 center=1840 → chat 宽 1440（+560，两侧空白各从 480 降至 200）。Composer 上限取 `该上限 + 32` 保持原设计输入框比消息视口左右各宽 16px 的包裹对齐关系。
  - 测试环境控制窗口全屏的正确姿势（踩坑记录）：① KWin `--virtual --width W --height H` 只在窗口默认 1180×760 大于输出时把窗口钳小，**不会把比输出小的窗口撑大**；② KWin D-Bus Scripting `loadScript` 加载 JS 后用 `qdbus6 .../ScriptN run` 在本环境未触发窗口属性变更且 `print` 无输出，`kglobalaccel` 也没有 `invokeShortcut` 方法；③ CMake 开启 C++ Modules（CXX_SCAN/dyndep）时临时改 `.cpp` 字符串再秒级恢复，ninja 可能不重编对应 `.o`；④ **正解：景自带官方启动参数 `--fullscreen`**（`main.cpp` 解析 `--fullscreen` 调 `window->set_fullscreen(true)`），在 `kwin_wayland --virtual --width W --height H` 下直接以 `--fullscreen` 启动景即可拿到真实 `[0,0,W,H]` 全屏几何，无需任何 hack。
  - **重大排障突破：彻底查明历批偶发 `ConnectionResetError` / `BrokenPipeError` 的根因（非 UI 崩溃）**：此前 P54/P57/P61 多次在测试高频循环里遇到 LAP socket 断连但 `coredumpctl` 永远无新 core、gdb 下永不复现。本轮源码铁证在 `src/agency/agency.cpp:171` 的 **`kServerOutputLimit = 4u << 20`（4 MiB）**：`read_client` 在单次 `recv` 循环里连续处理客户端发来的多行请求并把 response + notifications 塞进 `client.output`（服务端 `server_poll_once` 是**先 `read_client` 处理完所有输入、之后才统一 `flush_server_client` 发送**），只要处理过程中 `client.output.size() > kServerOutputLimit` 就直接 `return false` 关闭 socket（1119/1126 行）——若超过上限是在 `process_line` 内单个超大响应，会收到 `-32002 response exceeds server output limit` 错误；但**多请求/大快照在同一批内积压超 4MiB**时直接断连。CPU 批处理负载高或测试脚本高频 `click`+`observe.snapshot` 时客户端消费跟不上服务端写入速度就会触发；gdb 拖慢生产速度故不复现。**经验结论：测试遇偶发断连先查 `coredumpctl` 无 core 后单独重跑该脚本确认，不要误判为 UI 代码段错误去改源码。**
  - 验证：三档 `--fullscreen` 实测 chat 宽度精确匹配公式；CTest `jing.markdown`、`ui.document_flow`、`ui.canvas_c`（含 `test_document.cpp` STRETCH 断言）、`ui.canvas_cpp` 4 项全 Passed；8 项 Python 定点（contract、render、scroll、smoke、process_fold、agency(PNG)、background_modal、atspi）中 7 项批内 `rc=0`，`render` 批内因上述 4MiB 限流断连（BrokenPipe）后**单独连跑 2 次均 `rc=0` 且零 SKIP**。
- **UI 精致化长期目标第 60 批调研与踩坑（终端卡展开/收起高度同源 + shell 命令执行固定优先 bash）**：
  - 公开规范/同类项目来源：① Warp 终端 block collapse/expand 模型（https://www.guvi.in/blog/warp-terminal-tutorial/ 与 warp `tui_shell_command_view.rs` 的 `collapsed` 状态 https://github.com/warpdotdev/warp/blob/044ab38f0349c32b0c42d4293596abed8796846d/crates/warp_tui/src/tui_shell_command_view.rs）及 VS Code 终端输出自动折叠设计（https://github.com/microsoft/vscode/pull/289496）：命令输出默认折叠成紧凑概览保持主界面清爽，提供显式一键展开查看完整输出。② 大模型 shell 语料分布与 bash 事实标准：模型预训练中 shell 脚本绝大多数是 bash/POSIX sh 语法，极少 fish 方言；Linux 主流发行版（含默认 zsh/fish 的发行版如 Manjaro/Fedora Sway 等）均默认附带 bash → 用户明确要求「景固定用 bash，检测不到 bash 才回退其他的」，完全契合模型输出习惯。
  - 终端卡布局/命中/World 严格同源的要点：① 不要把展开行数写死在绘制端而让布局端另算一套——抽出共用纯函数 `terminal_card_height_for(g, expanded, out_w, ascii_w, cjk_w, mono_lh, ...)`，同时供 `compute_terminal_card_layouts` 与 `terminal_cards_total_height` 调用，展开后 `l.input`（运行中任务底部输入框）用 `l.output.y + out_h + 8` 计算而非写死 `card.y + 112`；折叠时 `out_h=68` 代入后卡片高仍是 `156/116` 与原几何逐像素一致。② **帧外 canvas 句柄悬垂禁区**：`handle_pointer` 鼠标事件在非 draw 帧回调里也会调 `compute_terminal_card_layouts`，绝不能解引用 `frame_core_canvas_`（canvas.h 明示 core canvas 仅在 frame callback 内有效）！正确做法是 draw 里用 canvas 实测 mono `'0'`/`'中'` 字宽和 `mono_lh` 存入普通 float 成员缓存（变化 >0.05 才写并 `request_frame()` 一次，之后稳定不再触发），布局函数只读这些数值成员即可精确还原绘制折行。③ 头部放「展开/收起」按钮（而非只放在展开后的底部）的好处：展开几十行后卡片顶部依然在屏幕内随手可收起；Badge 位置 `bx` 在 `l.show_expand` 时取 `l.expand.x - bs->width - 6`，`right_cluster_left` 同步取 `min(..., l.expand.x)` 保证命令文字自动缩短避让。④ 提示行点击热区 `l.expand_hint`（output 顶部 22px）在 `compute_terminal_card_layouts` 中生成，鼠标与折叠提示位置同源。
  - shell 执行路径全景（改 bash 优先必须覆盖全部 4 条 `-c` 路径，缺一不可）：景 `Agent` 跑 shell 工具在 `agent.cpp` 分四支：① 本地普通流式 `libliui::native::shell_run_stream` → `src/unix/unix.cpp` 535 行 `shell_path(*user)`（原来用 `user.shell` 即登录 shell `/usr/bin/fish`）；② 本地 PTY `shell_run_pty`（`tty=true` 或后台 PTY）→ `unix.cpp` `run_pty_result` 928 行 `pty_shell_path()`（原来用 `$SHELL`=fish），子进程 `execl(shell, shell, "-c", command)`；③ Landlock 沙箱 `run_shell_sandboxed`（`sandbox_on` 非 tty 时）→ `examples/jing/landlock_sandbox.cpp` 203 行原用 `getpwuid()->pw_shell`（也是 fish）；④ 远端 `shell_` 回调 → `src/unixd/main.cpp` `pty_shell_path()`（远端 tty `-c` 执行）。**注意区分**：`unix.cpp` 1302 行通用 PTY spawn 在 `desc.program == nullptr` 时默认打开的交互式终端程序可保留 `$SHELL`（交互终端默认用户 shell 是合理库契约），但所有 `-c` 跑命令字符串的入口（含 380 行告诉模型的环境信息 `shell: <path>`——必须与真实执行器一致，否则模型看到 fish 又写 fish 语法！）统一改为 `find_executable("bash")` → `/bin/bash` → `/bin/sh`。
  - 测试踩坑：① **景 `shell` 工具跑的是系统 shell**：在本机未改前默认 fish，测试脚本里写 POSIX `i=1; while [ $i -le 20 ]; do ...` 会直接报 `fish: 不支持使用 '='`（这恰好成了验证 bash 修改前后的天然对照：改前报 fish 错，改后在 `SHELL=/usr/bin/fish` 环境下输出 `$BASH_VERSION = 5.3.20` 跑通循环）。② 用 `ps -p $$ -o comm=` 探测 shell 名不可靠（`$$` 经过包装层可能被展开成空导致 `ps` 报「进程 ID 列表语法错误」），**检测 bash 最干净的探针是直接打印 bash 专有变量 `$BASH_VERSION`**（bash 下必为版本号如 `5.3.20`，sh/dash/fish 下为空或报错）。③ ctypes 直接验证 C ABI 回退分支时，注意 `liblibliui_unix.so` 内还有 `/bin/bash` 第二顺位兜底：只清 PATH 找到的是 `/bin/bash`（本机装了 bash），验证回退 `/bin/sh` 需理解这个优先级顺序。
  - 验证：`SHELL=/usr/bin/fish` 下执行含 `i=1` 赋值与 `$((i+1))` 的 20 行循环，实测 `$BASH_VERSION=5.3.20` 无 fish 报错；终端卡 6 组断言 `exit=0`（默认 `output.height=68` 原样、展开高 `346.9` 贴合 20 行且按钮原位变「收起」、收起复原 68、点「上方省略 N 行」提示行直接展开、外部 `act` invoke 同源翻转、Tab 聚焦展开按钮后按 Enter 展开）；CTest `unix.shell` Passed；`libliui_unixd` 编译通过；8 项 Python 定点脚本（render、jobs、process_fold、parallel、contract、smoke、agency(PNG)、atspi）在虚拟 KWin 下全部 rc=0、零 SKIP。
- **UI 精致化长期目标第 59 批调研与踩坑（二次确认框 Z 序被业务弹层盖住 + 开关 off 边界与 danger 对比度 + 确认框折行增高）**：
  - 公开规范/同类项目来源：① WCAG 1.4.11 Non-text Contrast（https://www.w3.org/WAI/WCAG22/Understanding/non-text-contrast.html）：交互控件边界/状态指示的非文本对比度至少 3:1 → 对应本项目关闭开关轨道边界只有约 1.2:1 几乎融进卡片底色。② Fluent 设计规范 MessageBar/Dialog Reflow（https://fluent2.microsoft.design/components/web/react/core/messagebar/usage/）：『The container ... is flexible, allowing growth in both height and width to accommodate the content ... Message bar content never truncates』及 GNOME GtkMessageDialog secondary text 折行实践（https://mail.gnome.org/archives/commits-list/2021-June/msg02862.html）→ 对应本项目确认框对每行 `fit_text_to_width` 砍省略号丢掉长主机名/路径后缀的问题，改为自动折行 + 面板弹性增高。
  - **重大模态 Z 序 Bug（实测抓出，World 测试长期漏检的典型原因）**：`draw_active_confirm_dialog` 原在 `App::draw` 第 8380 行执行，设置面板在 8856、任务/归档/账本/记忆面板在 8823–8838、提问卡在更前面附近绘制——凡是从这些弹层里弹出的二次确认框都会被后画的业务面板铺遮罩再盖不透明面板而彻底挡住！而确认框鼠标路由在 `handle_pointer` 4461 行最前端拦截、键盘在 6051 行优先处理，于是出现「屏幕只见背景变灰、看不见确认框，但鼠标键盘却被看不见的确认框拦截」的危险状态。以前测试（`session_delete`、`contract`、删除主机等）全用 `act` invoke `jing.confirm_dialog.ok` 走 World 节点，所以即使屏幕上完全看不见确认框测试也全绿！**教训：模态框相关验收除断言 World 节点与 invoke 外，必须至少拍一张截图确认卡片本体像素真实浮在最上层可见**（本轮测试一开始只看 `find('jing.confirm_dialog')` 和 bounds 就以为通过，看全图才发现画在下面被盖住！）。
  - 修复后的标准 Z 序：主界面基础 UI → 业务弹层（任务/归档/账本/记忆/菜单/提问/设置 `account_panel`）→ **`draw_active_confirm_dialog`（自带 0.38 冷青灰模态遮罩 + 卡片）** → `draw_toast_overlay` / `draw_tooltip_overlay` → `sync_text_input_state` / `sync_world`。`draw_dialog` 内部 `push_clip(rect)` 只在自己矩形内填底，遮罩画在它之前全屏铺不会盖住确认框自己。
  - 确认框折行与高度同源机制：全局 `float g_confirm_dialog_height = 232.0f`（默认 232），`delete_session_dialog_rect()` 统一用它算 height（并上限 `min(max(160, wh-24), max(232, g_h))`）。在 `draw_active_confirm_dialog` 中：先用静态面板宽 `min(440, ww-40) - 48` 作折行宽把 `dd.detail` 折成多行（UTF-8 字素步进 1/2/3/4 字节遍历，超宽时优先回退 `find_last_of(' ')` 断英文词否则按字断，保留原始空行 `
`），统计行数 `L = count('\n') + 1`（与公共 `libliui_ui_dialog_draw` 内部按 `
` 循环行号完全同构），从 `canvas.text_style(label, text_dim)` 的 `text_metrics` 取真实 `line_height`，令 `g_confirm_dialog_height = max(232, 138 + L*line_h)`（`<=4` 行时 `138 + 4*~21 ≈ 222 < 232` 保持 232 原高不变！），再重取 `delete_session_dialog_rect()` 传给 `draw_dialog`。因 `delete_session_confirm_ok/cancel_rect` 和 World `delete_session_dialog_rect` 都调同一函数，按钮矩形和 World bounds 自动同步新高度（分隔线在 `bottom-72`、按钮在 `bottom-52` 本就相对高度计算）。
  - 开关 off 描边的公共代码结构（不改公共 C ABI 的精细绕过）：公共 `src/ui/public/toggle.cpp` 对 off 轨道画 `toggle_track_off` 底色后用 **`LIBLIUI_UI_THEME_COLOR_BORDER`** 画 1px 描边、圆钮用 `SURFACE_EDGE` 画 1px 描边。由于全局 `border` 是 line-over-depth 安静细线（对白卡仅 1.28:1），绝不能为开关把它调深到 3:1。解决办法是在景层 `draw_settings_switch_row` 调完 `draw_toggle` 后，对 `!on` 的轨道补画一圈自定义 token `toggle_track_edge_off` 的同圆角（`sw.height*0.5f` 药丸半径）1px 细描边覆盖原淡描边；自由函数里用公开 struct 字段 `canvas.native_handle()->theme` 和 `->core` 调 `libliui_ui_theme_custom_color` 与 `libliui_core_canvas_stroke_rect(cc, rect, color, radius, width)`（注意参数顺序是 rect, color, radius, width）。
  - WCAG 对比度计算与像素实测法：相对亮度按 sRGB 线性化 `s<=0.04045 ? s/12.92 : ((s+0.055)/1.055)^2.4` 加权和 `0.2126R+0.7152G+0.0722B`，对比度 `(L_hi+0.05)/(L_lo+0.05)`。注意理论选色后要核对**实际卡片背景像素色**：深色设置卡片实底像素是 `fill #232D36`（不是 `elevated #1D252D`），所以首版深 token `0x5E7180` 在 `fill` 上理论只有 2.78（实测 2.76），微调到 `0x657985` 后对 `fill` 3.08、`elevated` 3.42，实测像素对比度达 3.04:1。像素实测采样点：开关轨道左直边中点 `x = track_x0` 相邻 3 列像素（避开圆角抗锯齿弧线，取最暗/最亮的描边像素）与轨道外左 8px 处的卡片背景像素算 CR。
  - 主机列表「删除」是行内两段式确认：`has_del = (index > 0 && !remote_session_)`，行内「删除」按钮点击调 `open_confirm_dialog("delete_host", ...)`（详情首行含完整主机名 `name`）。预造主机配置写 SQLite `app_settings` 表 `key='remote_hosts'`（JSON `[{"name":"...","ssh":"..."}]`），冷启动景即被 `configured_hosts()` 读取；切深色主题 World invoke 链：`jing.settings` → `jing.settings.tab.workspace` → `jing.settings.theme.dark` → 切目标页签。
  - 验证：虚拟 KWin 实拍双主题——开关 off 轨道边界像素 CR 浅 `1.28→3.02`、深 `1.19→3.04`（全部 ≥3:1）；长主机名确认框高度 `232→244.2` 弹性增高、主机全名后缀 `:2222` 完整可见不省略、确认框卡片本体清晰浮在设置面板之上（Before 截图里完全被设置面板盖住只见变灰）、Esc 正常关闭；8 项定点回归（session_delete、recovery、background_modal、contract、smoke、agency(PNG)、render、atspi）在虚拟 KWin 下全部 rc=0、零 SKIP。
- **UI 精致化长期目标第 58 批调研与踩坑（提问卡片选项区防误触重叠 + 滚轮窗口与键盘 reveal 全覆盖）**：
  - 公开规范/同类项目来源：① WCAG 2.2 SC 2.5.8 Target Size (Minimum)（https://www.w3.org/WAI/WCAG22/Understanding/target-size-minimum.html）与 Technique C42（https://www.w3.org/WAI/WCAG22/techniques/css/C42.html）：目标须满足最小尺寸或有足够间距，避免激活时误触邻近目标（AA 要求指针目标 ≥24×24 或等效间距）→ 对应本项目提问卡旧版步距托底 28px（框高仅 20px）且溢出时第 7 个选项与「跳过」按钮重叠 18px，点跳过误触发选项。② Nano-Collective/nanocoder PR #684（https://github.com/Nano-Collective/nanocoder/pull/684）`SelectInput` 全部选项一次性渲染撑高溢出屏幕的教训，及 Ink 官方 Issue #765「Support overflow="scroll"」（https://github.com/vadimdemedes/ink/issues/765）：仅 `overflow="hidden"` 裁掉超出行不够，必须提供滚动能力并向用户明确指示滚出屏幕的内容量 → 对应本项目用窗口 `vis_n` 只渲染可见槽位行 + 滚轮翻页 + 底部提示「滚轮/↑↓ 翻看 · 第 A–B/N 项」明确告知位置与总量。
  - 实测事故铁证（非理论推断）：在 `720×360` 虚拟 KWin 小窗口下，模型发起 7 个带 description 的选项 + `allow_free_text: true` 提问：旧版 `pitch=28`，最后选项底边 320 与 skip 顶边 302 **重叠 18px**，自由文本框底边 368 **超出面板底边 344 达 24px**；真实注入鼠标点击 skip 按钮内部坐标 `(skip_center_x, skip_top + 5)`，工具返回 `{"selected":"方案七：全量蓝本替换","skipped":false}`（`question` 鼠标循环先测 `option` 后测 `skip`，重叠区优先执行选项）。
  - 提问卡几何不重叠的两个数学不变量（务必同时满足）：① `vis_n * pitch <= avail_opts`（其中 `avail_opts = panel.height - kQHeaderH - (allow_free_text ? kQFreeRowH : 0) - kQFooterH`），保证选项区底边绝不越过 `kQHeaderH + avail_opts`；② `question_option_rect` 的 `row.height <= pitch` 恒成立（取 `min(max(8, pitch-8), pitch)`），保证第 `slot` 行底边 `kQHeaderH + pitch*slot + rh <= kQHeaderH + pitch*(slot+1)`。自由文本框 y 必须按 `pitch * vis_n`（可见窗口行数）而非全量 `options.size()` 计算——无滚动时 `vis_n == options.size()` 与旧公式完全等价。
  - 键盘 reveal 必须覆盖所有修改焦点索引的键盘分支（本轮踩坑）：`question_focus_index_` 在键盘分支里有两条改变路径——(a) `if (q_free && question_focus_index_ < 0)`（输入框内按 Up/Shift+Tab 直接进入最后一项 `q_opts - 1`）内部有独立的提前 `request_frame(); return;`；(b) 普通 `cur` 移动分支末尾统一 `request_frame()`。只在 (b) 加 reveal 会漏掉按 Up 直接跳末项的场景（现象：焦点数据索引已到 6 但可见窗口停在 `[0,1]`，World 只发布可见节点故查不到 `option.6` 的 focused）。两条路径都要在 `request_frame` 前调 `reveal_question_option_in_window`。
  - 保持契约兼容的要点：① 节点 ID 后缀用全局数据下标 `index` 而非槽位 `slot`，`world_action` 里 `jing.question.option.<index>` 的 invoke 解析（直接 `resolve_question(false, index)`）零改动；② 可见序号 `num_str = std::to_string(index + 1)` 显示全局编号（如滚到底显示 `6`、`7`），与键盘数字键 `1`–`9` 直选数据下标 `0`–`8` 的语义保持一致；③ `question_focus_index_` 始终以数据下标存储（`is_active` 比较与 Enter `resolve_question(false, question_focus_index_)` 不变），保证键盘 Enter 和鼠标点击同一行行为完全一致。
  - 工具测试脚本写法注意：模拟多轮提问的假 OpenAI handler 判断「当前这轮是否已回复 tool 结果」时，按**最后一条以触发词开头的 user 消息位置 `trigger_idx` 之后是否已有 `role=='tool'` 消息**判断（景发给模型的 messages 末尾会动态插入 `role:'system'` 块，不能用 `msgs[-1]['role']=='user'` 判断）；测量返回结果从 handler 捕获最新 `role=='tool'` 的 `content` 解析 JSON `selected` / `skipped` 字段最精确。
  - 验证：虚拟 KWin `720×360` 小窗口下，Before 复现重叠 18px、溢出 24px、点 skip 上部返回 `selected:方案七`；After 5 组硬断言 `exit=0`（初始 `[0,1]` 零重叠、滚轮 `[0,1]→[2,3]→钳制 [5,6]` 且槽位矩形不动、点屏幕底行精确返回 `selected:方案七`、点 skip 中心返回 `{"skipped":true}`、键盘 Up 自动 reveal 出 `[5,6]` 且 `option.6` `state.focused` 后 Enter 精确返回 `方案七`）；8 项定点回归（ask、remote_session、contract、background_modal、agency(PNG)、render、smoke、atspi）在虚拟 KWin 下全部 rc=0、零 SKIP。
- **UI 精致化长期目标第 57 批调研与踩坑（设置页小窗口右侧内容独立滚动 + Tab reveal + 虚拟 KWin 尺寸控制法）**：
  - 公开规范/同类项目来源：① solo-ist/prose Issue #154「Settings dialog overflows viewport on small windows — add scrollable tab content」（https://github.com/solo-ist/prose/issues/154）：前人总结『Go straight to scrollable tab content (not whole-dialog scroll). Keep the header, tab bar, and Save/Cancel buttons pinned; only the active tab content scrolls.』② phase-rs/phase PR #3407（https://github.com/phase-rs/phase/pull/3407）：『left navigation sidebar remains fixed while only the right content panel scrolls』→ 对应本项目设置弹层高度被 `window_height-40` 压缩而内部卡片写死偏移，不能把整个面板内容一起滚（否则左侧页签与右上关闭按钮会滚没），必须固定 chrome 只滚右侧内容。③ WAI-ARIA Authoring Practices 焦点可见性要求（https://www.w3.org/TR/2013/WD-wai-aria-practices-20130307/）：焦点移动到某控件时须确保该元素在可视区域内（in view）→ 对应本项目 Tab 聚焦时自动 reveal 滚入视口。
  - 对应本项目根因链（静态审计 + 实测双重确认）：`account_panel_rect().height = min(600, window_height-40)`，但 `draw_account_panel` 内所有卡片 y 都经 `settings_card_rect(top_offset, card_h)` 算（固定页头 `panel.y+43/52`、左侧 `settings_tab_rect`、右上 `account_close_rect` 除外——全文件只有这 3 个函数直接用 `account_panel_rect()` 且都不经 `settings_card_rect`）；原内容区无 `push_clip` 裁剪，且鼠标 `press` 在 `contains(account_panel_rect())` 外会执行 `account_panel_open_ = false`——小窗口下底部按钮画出面板外时，用户点它会命中「点击面板外」把弹层关掉！
  - 零破坏同源实现架构（改 1 个几何源头 + 1 层视口裁剪，胜过逐处改几百行坐标）：在 `settings_card_rect` 中把 `panel.y + top_offset` 改为 `panel.y + top_offset - g_settings_content_scroll`（全局 float，与 `window_width/height` 同文件同命名空间同步模式）。因为绘制（`draw_account_panel` 内所有 `Rect{` 的 y 全是 `card.y`/`row.y`/`field.y` 派生）、鼠标命中（所有 `contains(xxx_rect(), event.x, event.y)` 全走几何函数，无手算 `panel.y+`）、World `bounds`（`app_world_projection.cpp` 设置节点直接调 `auth_mode_button_rect` 等同族函数）三方共用这一族函数，所以改这一个源头三方自动严格同源；`settings_col_card_rect` 内部也调 `settings_card_rect` 自动继承偏移。
  - 视口裁剪与「关闭」按钮的层级细节：`draw_account_panel` 的 `switch (settings_tab_)` 结束 `}` 之后、`btn(close_r, ...)` 之前天然是内容区与固定 chrome 的分界——在 `switch` 前 `push_clip(settings_content_viewport_rect())`、在 `btn(close_r...)` 前 `pop_clip()`，只裁右侧滚动内容，右上角「关闭」按钮在 clip 外绘制永不被裁。视口顶取 `panel.y + 96` 的依据：首卡片组标题画在 `card.y - 11`，最小首卡偏移为 118（账号）与恢复提示槽 112，组标题最低 y=107 > 96，故默认 `scroll=0` 时组标题与首卡片 0 像素被裁；视口底取 `panel.y + panel.height - 14` 留 14px 圆角底呼吸边距。
  - 恢复页双层滚动的冲突规避：`max_scroll == 0`（正常窗口）时原 `recovery_scroll_` 文件列表内部滚动分支**一字不动**；只有小窗口 `max_scroll > 0` 时，鼠标在文件列表卡片 `settings_recovery_file_card()` 内滚 `recovery_scroll_`（翻更多文件行），在其它区域滚整个内容区 `g_settings_content_scroll`（把底部恢复按钮滚出来）——既保留文件列表翻看能力又让底部按钮可达。
  - Tab reveal 自动滚动位置（关键作用域）：弹层 Tab 分支里 `const ModalTabCandidate &next = scoped[next_idx]` 定义在 `if (!scoped.empty())` 块内，reveal 代码必须插在 `if (next.kind == 1) {...} else if (kind==2) {...} else {...}` 之后、`if (!scoped.empty())` 闭合 `}` **之前**（出块 `next` 就销毁了）。reveal 算法分上溢（`next.rect.y < vp.y+2` → 往上移 `g_settings_content_scroll -= (vp.y + 8 - next.rect.y)`）与下溢（底边超 `vp.bottom - 2` → 往下移使其对齐 `vp.bottom - 8`），随后 `clamp_settings_content_scroll()`：这样 Tab 向下走到底部聚焦项会贴在视口底部，下一次 Tab 选它的下一个屏幕相邻项正好接在后面，一路平滑下滚到底不跳序。
  - 实测技巧：用 `kwin_wayland --virtual --width W --height H` 启动虚拟合成器即可让 KWin 把超出输出工作区的景窗口真实钳制为 `W×H`（实测 `--width 900 --height 500` 时 `jing.window.bounds = [0,0,900,500]`，`860×480` 时 panel.height=440）——无需 wmctrl/KWin 脚本就能测任意小窗口/分屏尺寸布局！对比 Before 可用 `git stash push -- examples/` 编译备份二进制到 `/tmp` 后 `git stash pop` 恢复，同一虚拟 KWin 下先后起两个二进制各跑独立 `JING_STATE_DIR` 对比，干净可靠。
  - 偶发测试连接断开排查记录（如实记录，未谎报根因）：首次非 gdb 小窗口测试在连按 Tab 阶段遇到 1 次 LAP `ConnectionResetError`（与第 54 批记录过的偶发断开相似）。排查证据：`coredumpctl list` 无新增景 core（仅 12:12 旧记录），`journalctl -k` 无 OOM kill；`libliui_agency_server_disconnect_all` / `disconnect_client` 在景业务代码中无调用方；随后 gdb 下跑同序列 1 轮、非 gdb 连跑 2 轮共 3 次全部 `exit=0` 未复现。倾向为测试时序/宿主环境偶发断开而非确定性代码段错误，留档备查。
  - 验证：`860×480` 小窗口下 Before 二进制实测备份页 `state.retention` 底边 548 超出面板底边 460 达 88px 且滚 5 次轮坐标不变；After 二进制 6 组硬断言连续 3 轮（gdb 1 + 非 gdb 2）全过（滚 6 次把底边收入视口 380..432 且再滚 10 次 clamp 不动、左导航与 `close` bounds 完全不变、点击滚入视口的 `state.retention` 开关 `checked` True→False 翻转且弹层保持打开、滚后视口上方裁剪区的 2 个按钮热区点击不误触不关窗、切页签后 bounds 回到初始 y、连续 30 次 Tab 每次右侧内容焦点按钮 bounds 均完整在视口内且覆盖到底部 `state.retention` 等 7 个控件）；8 项默认窗口定点脚本（contract、recovery、jobs、agency(PNG)、smoke、render、atspi、background_modal）在虚拟 KWin 下全部 rc=0、零 SKIP。
- **UI 精致化长期目标第 56 批调研与踩坑（任务中心滚轮翻页 + 为何刻意不做浏览期实时重排）**：
  - 公开规范/同类项目来源：① Windows Task Manager 设计者 Mark Russinovich 对「jumping list」的著名解释（https://www.makeuseof.com/the-man-who-built-windows-task-manager-says-most-people-never-learned-its-best-trick/）：进程列表若随指标/状态实时重排，用户正要点目标进程时行跳走会点中另一进程（Task Manager 后来专门提供暂停刷新快捷键）→ 对应本项目任务中心「停止/取消」是改变进程状态的危险操作，绝不能让行在用户点击前跳位。② Firefox `about:processes` Bug 2090241（https://bugzilla.mozilla.org/show_bug.cgi?id=2090241）：用户手动滚动时进程列表实时 re-sort 触发非预期的滚动跳动（scroll anchoring 与用户滚动目标冲突）→ 进一步支持「窗口位置只在用户滚轮时变化，不因任务状态刷新自动跳行」。③ Qt `QSortFilterProxyModel::mapToSource` 索引映射准则：代理视图按显示行号绘制，但读写底层数据与选中态必须经过 source 索引映射（此处即显示槽位 `slot` 算屏幕矩形、合并数据索引 `index = jobs_scroll_ + slot` 取数据/拼节点 ID 后缀）。
  - 为什么任务中心不改 `shell_job_snapshot()` 排序也不改 `jobs_snapshot_` 顺序：① `Agent::shell_job_snapshot()` 按 `job-id` 字典序（`std::map`）返回全部任务（含已结束）是 `agent.hpp` 注释与 `agent_test.cpp` 明示的公共契约；② `jobs_snapshot_` 同时被右栏终端分组交叉核对（`app_composer.cpp` 按 `job_id` 匹配）和外部 invoke 解析（`jing.jobs.stop.<index>` 以 `index < jobs_snapshot_.size()` 区分 shell 与备份）绑定，保持「`index` = 合并快照整数下标」作为节点 ID 后缀可让 `world_action` 的停止分支零改动，彻底消除索引错位风险。
  - 任务中心特有细节：`refresh_jobs_snapshot()` 在 `jobs_row_count() == 0` 时会自动关闭弹层（无需像笔记那样在 0 条时保持空弹层，只需将 `jobs_scroll_` 同步归零）；状态徽标（Badge）的横向避让位置计算 `badge_right = active ? (jobs_row_stop_rect(slot, rows).x - 10.0f) : ...` 必须随槽位 `slot` 走——若误写成数据索引 `index`，滚轮向下翻页后徽标会按超出屏幕下方的 `y` 或错误的行去对齐（横向虽只差 rect.x，但统一用 `slot` 才是严格同源）。
  - 测试与外部 Agent 交互发现（固化正确预期）：`act` RPC 对当前未发布在 World 中的节点会直接报 `unknown node (code -32001)`（不会进入 `world_action`）。因此窗口化滚动后，外部 Agent 只能 invoke **当前屏幕上可见**的 `jing.jobs.stop.<index>`——这是对人有利的安全特性（外部 Agent 无法盲点滚出视口的后台任务），写测试时不要尝试去 `act` 不可见节点并期望成功，而应断言「不可见节点 invoke 被拒且状态不变 + 可见节点 invoke 精确作用于对应数据行」。
  - 测试数据生成技巧：真实后台 shell 任务可用本地假 OpenAI 首轮返回多个 `tool_calls`（`name='shell'`，`arguments={'command': 'sleep 90 # bg-task-marker-XX', 'observe_ms': 120}`，`observe_ms` 让命令观察 120ms 后自动转后台 job），配合 `command permission.set {mode:'full_access'}` 免审批与 `command wish.submit` 发送，几秒即可拉起 10 个带唯一标记的真实后台进程（清理用精确命令特征 `pkill -f 'sleep 90 # bg-task-marker-'`，绝不宽泛 `pkill`）；任务运行数通过 `jing.jobs` 节点 `value`（`"<running>/<total>"` 如 `10/10` → `9/10`）和 `jing.jobs.row.<i>` 的 `value`（`"shell-4 已结束"`）精确断言，比单纯看进程数更贴近 UI 语义。
  - 补丁纪律复盘：本轮回归使用 `JSON.stringify` 生成 Python 双引号字符串字面量 + 整段闭合代码块一对一 `s.count(old) == 1` 替换（连旧 footer 语句整体包含在 `old` 内替换），彻底避免第 55 批半开区间保留 `end_m` 导致的 footer 叠印问题；4 个弹层 `draw_list_dialog_footer` 调用次数复核各为 1。
  - 验证：虚拟 KWin + 假 OpenAI 真实拉起 10 个后台 `sleep 90` 任务，5 大组断言全部 `exit=0`（初始 0..5、滚 4 变 4..9 且槽位矩形不动、聚焦 `stop.0` 滚走后按 Return 运行数保持 10/10 未误停、点屏幕首行停止精确停 `index=4` 使运行数变 9/10 且 `row.5` 仍运行、重开归零、屏幕外 `stop.0` invoke 被 unknown node 拒绝、可见 `stop.5` invoke 精确停 `index=5`）；8 项 Python 定点脚本（jobs、contract、render、parallel、smoke、agency(PNG)、background_modal、atspi）在虚拟 KWin 下全部 rc=0、零 SKIP。
- **UI 精致化长期目标第 55 批调研与踩坑（列表弹层滚轮翻页窗口映射 + 幽灵焦点与假焦点描边）**：
  - 公开规范/同类项目来源：① VS Code PR #330945（https://github.com/microsoft/vscode/pull/330945）「Fix virtual list active descendant ordering」：键盘焦点移到视口外虚拟行时，在 `reveal()` 渲染目标行之前就发布 `aria-activedescendant`，会引用不存在的元素导致读屏与动作错位 → 对应本项目「先 Tab 聚焦按钮再滚轮滚出屏幕，`focused_control_id` 残留旧 ID，按 Enter 误触发不可见按钮」；修法是滚轮改变偏移时清理已不在可见窗口内的按钮焦点，World 只发布当前可见行。② Uno Platform 虚拟化无障碍规范（https://github.com/unoplatform/uno/blob/da217df2312e9e39676880f9cb4b8d519cc297e0/specs/002-wasm-a11y-advanced/spec.md）：无障碍树只包含当前已实现（realized/可见）的列表条目，滚出视口的条目从树中移除 → 本项目绘制/鼠标/World 遍历同一可见窗口 `[scroll, scroll+visible)`，未可见行不进 bridge、不进 World。③ GTK `gtk_list_view_scroll_to`（https://gitlab.zrythm.org/zrythm/gtk/-/commit/b64dc75e3a92a739556bf5d397df67fe5443e9ee）：把滚动定位（scroll）与选中/聚焦（select/focus）拆为独立 flag，纯滚动不强抢焦点或改选中 → 本项目滚轮只移动窗口偏移，不自动转移键盘焦点。④ 微软 Fluent FocusVisuals（https://learn.microsoft.com/en-us/windows/apps/design/input/focus-visuals）：焦点视觉指示器用于键盘导航焦点，不应在鼠标点击后永久挂在多个按钮上 → 对应本项目焦点描边只看 `view_state_.focused_control_id == key`。
  - 窗口映射同源公式（关键）：槽位 `slot`（0..visible-1）只用于算屏幕矩形（`*_row_box(slot)`、按钮 `*_rect(slot)`、分隔线 `slot > 0`）与 World `bounds`；数据索引 `index = scroll + slot` 只用于取 `snapshot[index]` 与拼 World 节点/按钮 `action_node` ID 后缀（`jing.archive.open.<index>` 等）。因为弹层 Tab 候选直接来自当前帧 `draw_tracked_button` 注册的 `button_bridge_frame_`，且 `world_action` invoke 解析直接 `snapshot[index]`，故 Tab/Enter、鼠标点击、World `act` invoke 三方对同一屏幕行操作的数据索引必然一致，滚动后 ID 也不漂移。
  - 快照定时刷新与滚动偏移的关系：三个弹层在 `App::sync_world`/帧前同步里每 500ms（`tick_due`）会调 `refresh_*_snapshot()`，所以 `refresh_*_snapshot()` 里对滚动偏移**只能 clamp 到 `[0, max_scroll]`，绝不能清零**（否则用户滚下去的位置每半秒被重置回顶部）；删除最后一条笔记等减少条数的操作由 clamp 自动回退页码填满视口。而「重新打开弹层归零偏移」直接在 6 个打开动作分支（鼠标左栏 3 处 toggle-open 与 `world_action` 3 处 toggle-open）写 `scroll = 0`，不依赖 `prev_*_open` 跨帧缓存边沿。
  - 踩坑 1（补丁 `span` 切片保留 `end_m` 哨兵导致文字叠印重影）：`s[:st] + new_block + s[en:]` 中 `en = s.index(end_m, st)`，**`end_m` 原文会被保留在 `new_block` 后面**！本轮 `new_block` 末尾写了新版 `draw_list_dialog_footer`，而 `end_m` 又是旧的 `draw_list_dialog_footer` 调用行，导致新版 footer 画完后紧接着又把旧 footer 画在同一坐标，两段互斥文案叠印重影（卡片列表因被不透明白底覆盖没事，footer 直接画在面板背景上叠印极明显）。教训：`end_m` 哨兵要选后续保留块的起始行，且 `new_block` 末尾**绝不能重复包含 `end_m` 的语句**；改完务必目视核对 footer 等直接画在底框上的区域。
  - 踩坑 2（鼠标点击按钮永久残留假焦点描边）：`src/ui/public/behavior.cpp` 的 `reduce_pointer` 在左键 `PRESS` 时执行 `state.focused = true; state.pressed = true;`，而 `MOVE` 只更新 `hovered` 不清 `focused`；`App::feed_pointer_to_behavior` 用这份事件流喂 `button_states_[key]`，其中 `focused` 只在 Tab 处理块里被统一清 false。原 `draw_tracked_button` 与 `draw_tracked_menu_button` 判断 `if (st.focused || view_state_.focused_control_id == key)` 画焦点描边，导致**用户用鼠标先后点过几个按钮，就有几个按钮永久同时挂着焦点描边**（只有按一次 Tab 才消失），且与 World `set_dynamic_node` 只按 `view_state_.focused_control_id == node.id` 设 `FOCUSED` flag 不一致。已统一改为 `view_state_.focused_control_id == key`；像素断言确认鼠标连点按钮后外圈青色描边像素为 0、按 Tab 后全窗口 `focused` 节点数恰为 1。
  - 踩坑 3（滚动归零别靠 `prev_*_open` 边沿）：初版把偏移归零放在 `App::draw` 里 `arc_opened = archive_panel_open_ && !prev_archive_open` 处，实测 Escape 关闭重开后未触发归零（关闭帧未跑该段更新 `prev_*_open` 导致标志滞留 true）。改到 6 个打开动作赋值点立即归零后 100% 可靠。
  - 踩坑 4（LAP `input.inject` 键名与预造待办会话）：`key` 字段走 `xkb_keysym_from_name`，回车键名必须是 `"Return"`（传 `"Enter"` 返回 `XKB_KEY_NoSymbol`，报 `input handler failed: invalid argument`）；`Tab`/`Escape` 可直接传。判断弹层内按钮键盘焦点可直接查 `observe.snapshot` 节点 `state.focused`。另外预造待办 `session_todos` 必须插到景启动后实际当前会话 `cur_session()`（`jing.session` 节点的 `description`）下——`SELECT id FROM sessions LIMIT 1` 拿到的会话不一定是景默认打开的 `current_id()`，插错会导致 `todo_snapshot_` 为空。
  - 踩坑 5（`render.snapshot` 代次同步）：`input.inject` 仅投递输入，事件后立刻调 `render.snapshot` 会拿到上一帧甚至绘制中途的半帧（表现为标题与列表错位、footer 局部残留）。标准截图流程：先 `lap.render_snapshot(c, deadline)` 读 `frame_generation` 记为 `before` → 发无害 `move` 推动帧 → 轮询直到 `frame_generation > before`（可再推进一代 + 0.15s 间隔确保渲染提交）→ 用 `lap.render_snapshot` 取 `bgra8` 原始像素以 `Image.frombytes('RGBA', (w,h), data, 'raw', 'BGRA', 0, 1).convert('RGB')` 存 PNG。
  - 验证：虚拟 KWin 预造 14 个归档会话、12 条记忆笔记、9 条待办、25 条只读 `ls` 操作，全量行为断言与焦点描边像素断言连续两轮 `exit=0`（初始窗口 0..5 → 滚 4 变 4..9 且槽位 0 矩形不动、关闭重开回 0..5、Tab 聚焦 `open.0` 滚走后按 Return 不误开会话不切会话、滚到 `[8..13]` 点屏幕首行精确打开数据 index=8 的 `arc-session-05`、记忆左右栏滚轮互不干扰、右栏猛滚 12 次钳在 `[5..8]`、点屏幕底行切换精确改 DB position=8 的待办、滚到底点末行删除精确删最老笔记、删至 5 条自动回退 `[0..4]` 填满视口、账本猛滚 40 次钳在 `[19..24]`、连点重放按钮无焦点环残留且 Tab 后仅 1 个 `focused`）；8 项 Python 定点脚本（contract、jobs、background_modal、recovery、agency(PNG)、render、smoke、atspi）在虚拟 KWin 下全部 rc=0、零 SKIP。
- **UI 精致化长期目标第 54 批调研与踩坑（左栏会话/搜索结果行 World 有节点但键盘 Tab 全跳过 + 选中与焦点区分）**：
  - 前人经验/公开规范先调研：WAI-ARIA Authoring Practices「Listbox Pattern」与 Focus/Selection 概念区分（https://www.w3.org/WAI/ARIA/apg/practices/keyboard-interface/ 中 Focus vs Selection 章节）：列表项的**当前选中项（当前打开的会话）**与**键盘焦点当前所在项（用户 Tab 浏览到哪一行）**是两个独立概念，键盘在列表中移动焦点（浏览）时不应强制立刻改变选中会话（否则用 Tab 路过一串会话会连续触发加载切换闪烁），只有按 Enter/Space 激活时才切换。对应本项目现象：左栏会话行只画鼠标选中浅青底，键盘 Tab 根本到不了会话行；修复后支持「Tab 把焦点环移到任意非当前会话行（不切换中栏消息）→ 看准后按 Enter 才打开会话」，符合原生桌面列表浏览习惯。
  - **根因与最小改法**：会话行和搜索结果行都由纯绘制函数 `draw_sidebar_row` 画（内部用 `sidebar_session_row_visual_rect(view, row_top)` 画 44px 高圆角卡），没走 `draw_tracked_button` 也没 push 到 `button_bridge_frame_`，而 World 早已发布了同 ID 的 `jing.session.<sid>` / `jing.search_result.<sid>.<seq>` 按钮节点（role=button、flags=FOCUSABLE、actions=invoke）且 `world_action` 的 `action_view == "invoke"` 段（821 行起）1304/1322 行已实现对应打开逻辑。只需新增 `register_sidebar_row_focus(canvas, vis, node_id)` 在 `draw_sidebar_row` 后把同一 `vis` 矩形 push 到 bridge（key=node_id、action_node=node_id、disabled=false），并在 `focused_control_id == node_id` 时画 `ThemeColor::focus_ring` 外框——**零新增 World 节点、零鼠标点击改动、自动纳入现有主界面视觉行列排序 Tab 循环和 Enter/Space invoke 分发**！同帧 draw 内 bridge 项已就位，下一帧主界面 Tab 即可循环到（注意：当前帧 push 进 bridge 要在下一次按 Tab 时已生效，正常按键间隔一帧以上毫无问题）。
  - **排查与测试诚实记录**：① 预造 SQLite sessions 测试数据时若改 `updated_at` 比默认会话新，景启动会自动选中最近更新的会话作为当前会话（非测试脚本假设的那个）——断言初始当前会话时要显式把期望的初始会话 `updated_at` 设为最大；另预造 events 只插消息不更新 sessions 计数列时副行仍显示旧 entry_count（预造数据小瑕疵非 UI bug）。② 首轮完整脚本在「Tab 聚焦会话 B + Enter 切到 B + 切回 S1 + 搜索 + 按 Tab」序列中遇到过一次 LAP socket `ConnectionResetError`（连接被重置导致 Python 异常进 finally 主动 terminate 了景），`coredumpctl` **无新增崩溃 core**；随后用 gdb -batch 跑同样完整序列 1 次 + 非 gdb 连跑 2 次**共 3 次全部通过未复现**（且单独搜索后连按 35 次 Tab 跨 3 个完整循环也全过）。诚实结论：非确定性代码崩溃（无段错误栈、后续三次同序列 100% 通过），推测为首次运行时的测试 IPC 瞬时连接重置（外部因素未完全锁定，已如实记录不隐瞒）。③ 搜索结果行步距 `search_result_height = 48px` 但 `draw_sidebar_row` 内卡片固定 44px 高（与上/下各留 2px 边距的普通会话卡完全一致的视觉设计），bridge 焦点矩形取 `sidebar_session_row_visual_rect` 而不是整行 48px 才能精准贴合画出来的圆角卡。
  - **第 54 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 多会话与搜索两组键盘断言连跑 3 次全过（焦点环截图精确贴合会话行与搜索结果卡）；7 项 Python 定点脚本（contract、agency(PNG)、parallel、session_delete、render、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 53 批调研与踩坑（欢迎页卡片视觉像按钮却点不动 + 合成 move 不驱动 hover）**：
  - 前人经验/公开规范先调研：Nielsen Norman Group「Affordance, Signifiers, and Feedback」（https://www.nngroup.com/articles/affordance-signifiers-learnability/ ）：指示符（signifier）必须如实传达交互可供性——三个并排圆角卡 + 图标 + 加粗标题在桌面聊天 UI 中的指示符语义就是可点击卡片，开发者注释写「这是非按钮信息块、不误导点击」并不能阻止用户按视觉语义理解它并点击。对应本项目现象：景空会话欢迎页三张能力卡（编写与修改/执行与调试/检索与阅读）画得像快捷模板卡却完全点不了。修法参照 Claude / ChatGPT 官网欢迎页 starter prompts 的安全交互：**点击卡片把提示模板填入输入框并聚焦光标到末尾，不直接发送**，让用户可继续补充修改后再按 Enter 发出；World 同步暴露为 button 节点（`jing.welcome.starter.0/1/2`）支持键盘与 Agent invoke。
  - **布局三方同源落地模式（可复用）**：对画在 `draw_entries_view` 内部匿名函数（如 `draw_empty_state`）里的装饰块，要升级成可交互控件且保持「绘制/命中/World 三方同源」：① 把矩形几何公式抽成文件级非静态纯函数（`welcome_starter_card_rects(viewport)` 声明到 `app_ui_common.hpp`），**绘制函数自身也改为调用该纯函数**（只抽外部函数给命中用而绘制仍抄一份公式迟早漂移）；② 在 draw 画完 `draw_entries_view` 后紧接调用 `App::draw_welcome_starter_overlay`：用缓存当帧状态（`conversation_view_cache_.entry_count()==0` 与 draw_empty_state 的 `no_entries` 完全同判据）记录 `welcome_starter_visible_frame_` 和矩形数组到成员变量，并 push 进 `button_bridge_frame_` 让既有 Tab 焦点循环与 Enter invoke 机制零改动接管；③ 鼠标左键 press 命中放在所有弹层/右键菜单拦截分支之后、文本拖拽 `handle_text_selection_drag` 之前（弹层打开天然走不到，不穿透）；④ World 在 `sync_world` 里读刚更新的 `welcome_starter_rects_frame_`（draw 末尾先调 sync_world 同帧同步）用现成 `set_button(...)` 发布，invoke 与鼠标点击调同一个 `apply_welcome_starter(i)`。契约测试 `test_jing_contract.py` 只查必需 ID 存在性（`must_exist`），新增非冲突子节点安全。
  - **测试踩坑：景 LAP `input.inject {'type':'pointer','phase':'move'}` 不触发 UI hover 高亮**：本想用注入 move 到卡片中心对比前后像素验证 hover 反馈，结果无差异；用系统原有左栏「设置」按钮做**对照组**测同样 move，发现设置按钮的 hover diff 也是 `None`（frame_generation 会 +1 推进帧，但合成 move 只作外部帧驱动 nudge——见 `test_jing_render.py:213` 注释）！教训：**验证一个测试手段本身是否有效先做对照组**，别在没验证手段有效前怀疑自己刚写的功能；改用确定走 `handle_pointer` 的 `press+release` 点击和走 `handle_key` 的 Tab/Enter 做行为断言。另验证「绘制与 World bounds 同源」可直接在截图上按卡片底色 RGB（如浅色 FILL #EDF2F5=(237,242,245)）扫描像素包围盒与节点 bounds 比较（实测 (270,348,172,86) vs [270,347.92,172,86] 像素级重合）。
  - **第 53 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 四组断言全过（bounds 像素重合、点击填词聚焦不发送、二次点击空格追加不丢草稿、外部 act invoke 同源、Tab 聚焦第 2 张卡画出青瓷焦点环并按 Enter 填入对应提示）；7 项 Python 定点脚本（contract、agency(PNG)、render、scroll、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 52 批调研与踩坑（完全权限放权态与普通菜单选中同色缺乏警示 + 自定义 RGB 图标/文字绘制 API）**：
  - 前人经验/公开规范先调研：VS Code 官方 UX 指南「Status Bar」（https://code.visualstudio.com/api/ux-guidelines/status-bar ）指出状态栏/常驻状态指示区提供专门的 **warning/status warning 背景色**，用于需要用户特别注意的运行模式或环境状态（区别于普通的选中/激活态高亮）；同类终端 Agent（Claude Code `--dangerously-skip-permissions` / Codex `danger-full-access`）在底部常驻状态栏会对免审批放权模式做醒目的暖色警示提示。对应本项目现象：景 Composer 权限按钮在 `full_access` 时只切到普通 `tonal` 浅青瓷色，跟「菜单临时打开」的高亮完全一致——用户开着完全权限跑任务时界面安静得像普通模式。
  - **自定义 RGB 文字与图标绘制 API（不动公共 ABI 的景层自绘法）**：公共 `ui::MenuButtonDesc` 和 `libliui_ui_canvas_draw_icon / draw_text` 只接受 `libliui_ui_theme_color_token` 枚举色，而景主题的 `ThemeColor::fire` 已用于 JSON 布尔语法高亮（`app_ui_common.cpp:3217`）、wood 已用于字符串高亮——不能随便改这些公共 token 的 RGB！正确做法：① 用 `put_custom` 在 `app_theme.cpp` 添加景私有自定义色（如 `warn_soft/warn_hover/warn_fg/warn_edge`），用现成的 `jing_theme_custom_color(*theme_, key, fallback)` 读成 `libliui::core::Color{r,g,b,a}`；② 背景用 `libliui_core_canvas_fill_rect(cc, rect, {r,g,b,a}, 8.0f)`、细边用 `libliui_core_canvas_stroke_rect(cc, rect, color, radius, 1.0f)`；③ 文字用 `canvas.text_style(TextRole::label, ThemeColor::text)` 取 style 后转 `public_text_style(*stp)` 并把 **`style.color = lc`** 覆盖为自定义色再调 `libliui_core_canvas_draw_text`；④ 图标用 `libliui_core_canvas_draw_icon(cc, name, len, rect, color)`（第 5 参直接收 `libliui_color` 自定义色！），基线按同一 `tm.line_height/ascent` 公式对齐。⑤ 键盘焦点环保留：warn 分支自绘后不再自动享有公共 draw_button 焦点框，需在 `desc.state & BS::focused` 时补画外扩 2px 的 `LIBLIUI_UI_THEME_COLOR_FOCUS_RING` 圆角描边。
  - **两个小坑**：① 给函数抽取 `if (...) { ... } else { 原代码 }` 时，若原代码尾部在 `else` 块之后还有引用局部变量（如 `st_ok`）的空 `if` 块，替换到 chevron 截止会报 `use of undeclared identifier 'st_ok'`——替换前先 grep 函数结尾确认所有跨段局部变量引用（本例那只是一个纯注释空 if 块，删掉即可）。② 景 GUI 的 LAP `command` 切权限模式用的是 `permission.set {mode: 'full_access'}`（测试里可直接调），不是 RPC 的 `settings.set`。③ World 节点改 `description` 前先 grep `tests/` 确认无精确断言（`name`/`value`/`id` 不动最安全）。
  - **第 52 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 实拍常态/浅色放权/深色放权三态对比与 Tab 聚焦焦点环截图确认清晰无冲突；7 项 Python 定点脚本（contract、agency(PNG)、render、smoke、process_fold、background_modal、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 51 批调研与踩坑（终端卡长行拦腰截断 + 省略提示挤正文 + 死代码警告清理）**：
  - 前人经验/公开规范先调研：真实终端模拟器（xterm / Konsole / GNOME Terminal）与 VS Code 集成终端的输出折行行为是按列宽硬折视觉行（wrap columns）而非对长单行做「首尾各留一段中间打省略号」；VS Code / Xcode 控制台在截断更早输出时把 `… N lines hidden / older output omitted` 作为**独立一行的弱提示**显示在保留内容上方，绝不与日志正文行拼在同一行尾部（拼同行既让正文少一截宽度又与代码混排难辨）。对应本项目现象：景右栏终端卡 `fit_mono` 把 90 字符的 echo 单行折成 `ok: depl…nd all artifacts verified` 拦腰截掉主语，`省略前 N 行` 与首行代码拼在同一基线互相挤压。
  - **实现要点**：在 `draw_terminal_cards_view` 的 `l.output` 绘制段内部把逻辑行按 `measure_mono` 像素宽折成视觉行（UTF-8 步进 1/2/3/4 字节边界安全：非 ASCII 首字节 ch 按 <0xE0 取 2、<0xF0 取 3、否则 4，并 `std::min(step, size-pos)` 防越界），保留尾部视觉行；省略行数用**视觉行**数计数（折行产生的段数，比逻辑行更诚实反映屏幕上行数）；有省略时提示行占 18px、正文画 2 行 mono（总高 36+18=54px + ascent 精确居中于 68px 框内），无省略画 3 行 mono（block_h = ascent + 2*mono_lh，避免旧公式写死双 ascent 导致的偏上）。删旧 lambda 时顺手删干净并检查 `assert 'fit_mono' not in s` + 重编 grep `warning:`（首轮编译出现 `unused variable 'fit_mono'`，删除后 `ZERO_WARNINGS_IN_BUILD_LOG` 确认连编译日志里任何警告都无——比只 grep 过滤旧警告更严）。
  - **终端卡既有设计边界（核查确认不动）**：① 终端卡最新作业组排最上是显式设计（`build_terminal_groups` 末尾注释 `// Reverse so the most recent job group appears first in the pane.`），别误当倒序 Bug 改回正序；② 卡片高度固定 116px（交互运行中 156px）与输出框 36/68 坐标在 `compute_terminal_card_layouts`（同时供滚动、鼠标命中与 World bounds），只改绘制内部折行不动布局即可保持三方严格同源；③ 景 GUI 的 LAP `command` 不含 `settings.set`（那是 headless RPC 命令，GUI 调用报 unknown command）——GUI 内切深色主题应走设置面板 World 节点 invoke：`jing.settings` → `jing.settings.tab.workspace` → `jing.settings.theme.dark` → `jing.settings.close`。④ 造真实终端卡数据最干净的方法：起本地假 OpenAI 服务 + `command permission.set {mode:'full_access'}` + `wish.submit` 让模型发 `shell` 工具调用执行 `printf ...`，景自身就会产出标准 `shell · 命令 / stdout / 结果` 系统流事件与终端分组（比手写 SQLite events 猜 title/kind 真实得多）。
  - **第 51 批验证**：重编零警告（含零 unused 变量），`jing.markdown` CTest Passed；虚拟 KWin 浅色/深色实拍确认折行与居中效果；7 项 Python 定点脚本（contract、agency(PNG)、jobs、render、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 50 批调研与踩坑（右下角 Toast 压发送主按钮 / 远离中栏操作视线焦点）**：
  - 前人经验/公开规范先调研：Google Material Design「Snackbars」组件指南（https://m2.material.io/components/snackbars ）：Snackbars/Toast 出现在界面底部时不得遮挡主要操作按钮（FAB、发送键等主 CTA），必须位于主要控件上方或与之保持间距；桌面聊天应用（Telegram Desktop / Discord / 微信桌面版）的轻量操作反馈（已复制、已发送等）习惯放在 Composer 输入框正上方、消息流内水平居中——既贴近用户操作时的视线落点，又彻底避开底部主按钮和侧栏底部。对应本项目现象：景 `draw_toast_overlay` 把 Toast 固定在窗口右下角（`window_width - tw - 24, window_height - 20`）：右栏展开时落在右栏最底角离中栏复制操作很远，右栏折叠或窄窗时右下角直接盖住 Composer 的「发送」按钮（虚拟 KWin 实拍 Before 图明确看到 Toast 盖掉「发送」下半截）。
  - **修法（用现成 layout 矩形同源，不写死像素偏移）**：直接取现成 `conversation_rect()`（其公式 bottom = input_panel_rect().y - 14 本身就精确代表输入框上方对话流底界）作为停靠区域：底部锚点 `conv.y + conv.height - 10`、水平居中 `conv.x + (conv.width - tw)*0.5f`；宽度上限同时受 `conv.width - 16` 约束防窄窗溢出；堆叠封顶从写死 `90.0f` 改为 `conv.y + 8`（若有 Goal 条则不低于 goal_strip_rect().bottom + 8）；审批卡激活（`approval_command_`）时底部锚点再与 `approval_panel_rect().y - 10` 取 `min` 抬到审批卡上方。原有 3 条队列上限、3.6s 过期、文本截断与「Toast 不注册鼠标命中（鼠标穿透不挡下层点击）」全部保持不动。
  - **踩坑备忘（kwin --exit-with-session 传参与无选区右键菜单槽位）**：① 起虚拟 KWin 用 `['kwin_wayland', ..., '--exit-with-session', script, arg]` 传参时，额外参数会被 KWin 会话命令行解析拆丢（本轮实测脚本收到 `sys.argv[1] == ''` 导致文件名变成双连字符）——**参数化测试场景请把参数写死在专属 wrapper .sh 里**，别靠 KWin 命令行转发位置参数。② 无选区右键消息时首项「复制」是 disabled，键盘菜单循环会跳过 disabled 项——所以按 `Down` 1 次落「复制此条」，按 2 次会落到「导出此条」（第 44 批有选区时 Down×2 才是「复制此条」，前提不同别混用）。③ 验证 Toast 不遮审批按钮这类「浮层叠加避让」判据，可用「叠加前后对底层关键控件矩形区域做 `ImageChops.difference` 统计像素变化数 == 0」的硬断言（比肉眼量坐标更严格，也不受浮层自身位置测量误差干扰）。
  - **第 50 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 实拍右栏展开与折叠两场景 Before/After（发送按钮由被盖一半变为完整露出、Toast 居中偏差 < 2px）及审批卡叠加像素零差异断言；7 项 Python 定点脚本（contract、agency(PNG)、render、smoke、process_fold、session_delete、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 49 批调研与踩坑（开关行无 Tab 焦点桥 + ghost hover 底色盖轨道 + 焦点框偏左不居中）**：
  - 前人经验/公开规范先调研：W3C WAI-ARIA Authoring Practices「Switch Pattern」（https://www.w3.org/WAI/ARIA/apg/patterns/switch/ ）：Switch 是一个独立 Tab 停靠点（Tab / Shift+Tab 移入移出），`Space` 切换开关状态（Enter 也常见支持），焦点指示清晰围绕开关控件自身；Apple HIG「Switches」同样建议开关与其说明标签共处一行、焦点框贴合开关本体而非横跨整行长条。对应本项目现象：景设置页 7 个布尔开关用 `draw_settings_switch_row` 画 40×22 开关，但除 `web_chat` 外其余 6 个都没进按钮 bridge（Tab 走不到），唯一做了桥的 `web_chat` 又沿用了旧文字按钮的 104×30 矩形（开关贴在最右、左空 64px，焦点框偏心）。
  - **根因与修法**：① 开关在绘制侧只调 `draw_settings_switch_row`（它只画轨道圆钮不注册 `button_bridge_frame_`），而 World 投影和 `settings_action` 其实早已为全部 7 个开关发布了 `jing.settings.web_chat` / `hosts.remote_toggle` / `backup.auto` / `backup.history` / `state.retention` / `snapshots.auto` / `backup.helper_cache` 按钮节点和 invoke 分支。修法：在 `app_panels.cpp` 的 `switch_row` lambda 加默认参数 `const char *action_node = nullptr`，7 处调用全部传入各自已有 World ID（不新增任何 World 节点），桥矩形统一取 `Rect{row.right - 64, row.y + (row.height - 32)*0.5f, 56, 32}` 紧凑居中包住轨道，disabled 传给 `wb.state` 使禁用开关不进 Tab。② **绘制顺序坑**：公共 `ui::draw_button` 对 `ButtonKind::ghost` 在 hover 时会实色填充 `THEME_COLOR_HOVER`（见 `src/ui/public/button.cpp:199-205`）——若像原先 web_chat 那样先画开关再画 ghost 桥，鼠标 hover 时灰底色块会直接盖在开关轨道上把开关染灰！本次改为「先调 `draw_tracked_button` 画 ghost 桥垫底（焦点环在 56×32 最外圈），后调 `draw_settings_switch_row` 画开关本体（40×22 在中间不碰外圈焦点线）」，兼顾 hover 底衬、开关鲜亮与焦点环完整。③ 鼠标点击与 World bounds 仍保持整行 `row` 不变（点标签文字也能切换开关），仅键盘焦点环画紧凑居中框。
  - **测试 diff 测量教训**：按 Tab 把焦点从底部 Composer 移入弹层时，底部 Composer 外框会由 accent 青边变成灰边——若在全屏范围对「打开时基线」做 `ImageChops.difference` 求 bbox，会把远处输入框边界变化与开关焦点框合并成一个 600×400 的假大框！必须把 diff 搜索窗口裁剪到目标控件行右侧 ±100px 局部区域再求 bbox（本次局部测得焦点框精确为 61×37px，与 56×32 设计加抗锯齿外扩完全吻合）。另外验证开关可逆切换时，SQLite `app_settings` 中布尔值「从未设置过（键不存在 None）」与「显式关闭（'0'）」语义等价但字符串不同，断言应判关闭语义（`reverted.get(k, '0') == '0'`）而不是字典严格相等。
  - **第 49 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 实测 `backup.auto` Tab 第 3 步聚焦并按 Space 写入 `git_backup_enabled` '1'、再 Space 还原 '0'，`web_chat` 焦点框宽 55px 居中，`hosts.remote_toggle` 第 2 步 Tab 可达；提问卡（ADR 0124）经审计契约与提示自洽未硬改；8 项 Python 定点脚本（contract、agency(PNG)、web_chat、recovery、remote_hosts、render、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP（注意：`test_jing_remote_hosts.py` 签名是 `<jing> <unixd>` 两个二进制参数，只传 jing 会按 usage 约定退出码 2，需追加 `./build-jing-release/libliui_unixd` 调用，已补跑实测 rc=0 passed）。
- **UI 精致化长期目标第 48 批调研与踩坑（审批卡片键盘吞输入误放权 + 高亮拒绝却执行允许 + Tab 死键）**：
  - 前人经验/公开规范先调研：W3C WAI-ARIA Authoring Practices「Dialog (Modal) Pattern」对 non-modal dialog 的定义（https://www.w3.org/WAI/ARIA/apg/patterns/dialog-modal/ 与 https://www.w3.org/WAI/ARIA/apg/practices/keyboard-interface/ ）：非模态对话框不阻塞用户与窗口其余部分交互，键盘输入归属当前拥有焦点的控件，仅当焦点位于对话框内部或其明确快捷键上下文时才由对话框消费；「焦点可见项与激活项必须一致」（focus indicator 所在元素即 Enter/Space 激活目标）。对应本项目现象：景审批卡片 UI 注释与鼠标实现都声明「FE-08 非阻断吸底卡」（4637 行注释），但键盘却写成了全局模态抢占器——不仅吞掉 Composer 输入，还把按钮焦点环上的 Enter 强制映射成「允许」。
  - **根因三联（同在键盘分发链上互相掩盖）**：① `handle_key` 第 5908 行 `if (approval_command_)` 排在 `handle_tab_focus_or_escape`（5924 行）和 `input_focused_` 输入框分支（6280 行）之前，对 `Enter` 无条件 `resolve_approval(true)`、对 `a/A` 无条件 `resolve_approval(true, true)`（本回合全部允许），最后无条件 `return`——导致输入框聚焦时连普通打字、Tab、Ctrl+V、方向键都全被吞掉，且打字敲 a 就误批本轮全部命令。② 即便 Tab 想聚焦到「拒绝」，Enter 也会被该前置分支抢走执行 allow（Space 才走后面焦点分支，造成 Enter/Space 对同一高亮按钮行为分裂）。③ `handle_tab_focus_or_escape` 主界面分支的 `other_text_input = kimi_input_focused_ || host_input_focused_ || approval_command_.has_value()` 把审批误判为文本输入态而 `return false`，下游又无 Tab 处理分支，导致审批打开时 Tab 彻底失效（实测连按 14 次 Tab `focused_ids=[]` 全空）。
  - **修复原则（快捷键保留但限定上下文，焦点环优先）**：审批副标题原本就印着 `Enter 允许 · A 本回合允许 · Esc 拒绝`，所以裸键快捷键不能一删了之（否则文案与行为脱节），而是限定只在「输入框未聚焦 + 无上层弹层/菜单 + 无按钮键盘焦点」时激活；输入态下打字/Enter 发补充消息/Esc 退出输入框（6453 行原本就是 `set_input_focus(false)` 不取消回合）各司其职，副标题提示也随 `input_typing_now` 动态切换为「输入中 Enter 发消息 · Tab 选按钮」。有按钮焦点时 Enter 一律交给标准焦点 invoke 执行高亮按钮（`world_action` 中 `jing.approval.deny` invoke 即 `resolve_approval(false)`），Esc 先清按钮焦点（`handle_tab_focus_or_escape` 6753 行，且它特意不在审批存在时把焦点自动塞回输入框）实现逐层退出。
  - **测试防坑（本轮连踩三个测试自身乌龙，全部靠截图/打印实证纠偏）**：① `jing.approval` 空壳节点常驻 World——无审批时也发布 id=`jing.approval` 且 `value=""` 的节点，激活判据必须像 `test_jing_background_modal.py:180` 那样判断 **`str(node.get('value','')).strip()` 非空**，只查节点存在会假阳性！② 景发给模型的 messages 末尾带动态 `role: system` 状态块，假模型不能用 `messages[-1].role == 'user'` 判最后用户消息（会漏触发工具调用直接回文本）；应用 `handled` 集合按最后一条 user 消息文本对每个触发词去重只发一次 tool_call——否则测试中途补充消息排队，拒绝第一张审批卡后排队消息发给假模型又因历史含触发词而弹出第二张同名审批卡，造成「按拒绝没生效」的假象（其实第一次拒绝已成功，看到的是新卡）！③ World 按钮节点的键盘焦点在快照 `node['state']['focused']`（由 `flags |= LIBLIUI_AGENCY_NODE_FOCUSED (1<<0)` 经底层映射）可读到，按钮矩形 bounds 也可直接用于裁剪卡片区域截图。
  - **第 48 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 假模型真实审批四组断言全过（输入态敲 a+补充说明进输入框不批准且文件未生成、输入态 Enter 提交补充不批准、Esc 退输入态不拒批且副标题切回快捷键、Tab 6 步到「拒绝」按 Enter 真拒绝文件未生成、非输入态按 Enter 快捷键真允许并生成文件）；7 项 Python 定点脚本（contract、agency(PNG)、background_modal、render、smoke、atspi、process_fold）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 47 批调研与踩坑（设置面板 btn 漏传 action_node 致 World 节点与绘制桥脱节 + 输入框焦点双态分裂）**：
  - 前人经验/公开规范先调研：W3C WAI-ARIA Authoring Practices「Dialog (Modal) Pattern」（https://www.w3.org/WAI/ARIA/apg/patterns/dialog-modal/ ）定义 Tab 在对话框内 **tabbable elements** 间移动——tabbable 同时包含文本输入框（input/textarea）与按钮，顺序遵循文档/视觉阅读顺序；W3C WAI 表单可访问性实践（https://www.w3.org/WAI/tutorials/forms/ ）要求表单控件均可通过键盘直接到达并在获得焦点后立即可输入。对应本项目现象：景弹层 Tab 原先只收集 `button_bridge_frame_` 里带 World `action_node` 的按钮，把弹层内文本输入框全部排除在外；设置面板绘制侧又因默认参数漏传 `action_node` 导致大批 World 已发布按钮也不在 Tab 序列。
  - **根因 1（绘制侧 btn 默认参数第 5 参漏传导致桥断层）**：`app_panels.cpp` 的局部 lambda `btn(r, label, kind, disabled, action_node=nullptr)` 在 19 处调用没传第 5 参，而这些位置在 `app_world_projection.cpp` 中早已用相同 rect 发布了 `jing.settings.*` 按钮节点，`settings_action` 也实现了对应 invoke。后果双杀：(a) `ButtonBridgeItem.action_node` 为空串，Tab 候选 `item.action_node.empty()` 过滤把它们全删掉；(b) `draw_tracked_button` 在 `action_node==nullptr` 时把状态 key 设为 `"r:x_y_w"` 而非 World ID，导致确认框关闭后的焦点恢复（如 `restore_id = "jing.settings.hosts.delete.N"`）永远匹配不上按钮（第 6570 行 `view_state_.focused_control_id == key` 为假）。修法：逐一核对 World 投影节点 ID + 矩形函数 + `settings_action` 分支与鼠标点击动作等价性后，给 19 处 `btn` 补传已有 World ID。注意下标偏移陷阱：`host_delete_rect(index)` 的 index 含「本机」行（0 为本机），而 World `jing.settings.hosts.delete.<N>` 后缀是 `index-1`（直接索引 hosts 数组）——补绑时必须读 World 拼接处的原文核准，不能想当然。`
  - **根因 2（输入框焦点与按钮 focused_control_id 双轨并存）**：设置输入框有自己的布尔焦点标志（`kimi_input_focused_` / `host_input_focused_`），键盘路由（`handle_key` 5945/5996 行）排在 `handle_tab_focus_or_escape`（5922 行）之后。原状态按下鼠标点进输入框再按 Tab：Tab 分支设置 `focused_control_id` 给按钮却不关 `kimi_input_focused_`，造成屏幕按钮亮焦点环但敲字仍进输入框；更危险的是输入框聚焦时若 `focused_control_id` 非空，按 Space/Enter 会在 5922 行被提前拦截当成按钮 invoke（在输入框里连空格都打不出来！）。修法三件套：(1) Tab 候选把当前页输入框作为 kind=1/2 项与按钮统一排序循环；(2) 聚焦输入框时调用 `set_kimi_input_focus(true)`（内部互斥关其它焦点 + `sync_text_input_state()` 同步 IME）并令 `focused_control_id` 为空；聚焦按钮时调 `set_kimi_input_focus(false)` / 清 `host_input_focused_` 并退出 preedit；(3) Enter/Space 拦截分支显式加 `!kimi_input_focused_ && !host_input_focused_` 守卫。
  - **验证与测试技巧**：① LAP 注入文本（含空格）要用 `{'type':'text','text':...}`（对应 Wayland text-input-v3 commit_string 通道，也是现有测试输入字符的标准方式），`{'type':'key','key':'space'}` 只发 keysym 不带 UTF-8 text，适合单独验证「空格键是否被按钮焦点拦截」（看弹层是否被误关）而非输入空格字符。② 输入框聚焦外部判据：Kimi 输入框聚焦时显示明文（`shown = kimi_edit_->text()`），退出聚焦自动变回 `••••••` 掩码——截图里明文变掩码即铁证焦点已退出；焦点框宽度（输入框 ~448px vs 按钮 76~172px）配合与基线的 ImageChops diff 包围盒可精确区分。③ 测试 bash 包装器里**绝不使用 `pkill -f '子串'` 杀临时目录前缀**——`pkill -f` 会匹配当前执行 bash 自身的 -c 命令行字符串导致自杀（exit=null 无输出），清理景测试残留用 `pgrep -x libliui_jing`。
  - **第 47 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 三组端到端断言全过（工作区页 8 个可 Tab 目标完整循环、Kimi 输入框 Tab 聚焦回车入库 `'sk-p47-abc tail'`、移出后输入框像素变化 0）；6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、atspi、session_delete）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 46 批调研与踩坑（弹层 Tab 游标重置卡首项 + jing.todo 前缀被过滤 + 跨弹层白名单过宽）**：
  - 前人经验/公开规范先调研：W3C WAI-ARIA Authoring Practices Guide「Dialog (Modal) Pattern」（https://www.w3.org/WAI/ARIA/apg/patterns/dialog-modal/ ）明确规定 Modal 焦点陷阱（focus trap）键盘交互：`Tab` 将焦点移动到对话框内下一个可聚焦元素（在末尾折返到首个），`Shift+Tab` 移动到上一个可聚焦元素（在首个折返到末个），焦点绝不逸出到背景页面；首次进入对话框焦点落在对话框内某初始可聚焦元素。对应本项目现象：景弹层 Tab 实现只做了「限制在弹层内」，却把「移动到下一个/上一个」错写成了「每次重置回首项/末项」——必须保留 prev_focus 并在有序候选列表上推进游标；且 Enter/Space 触发校验必须和 Tab 候选收集复用**同一个作用域判定函数**，否则会出现「Tab 能聚焦到但按 Space 被拒绝」的割裂状态。
  - **根因 1（先 clear 丢游标再取 front）**：原弹层 Tab 分支（`handle_tab_focus_or_escape` 的 `modal_panel_open` 分支）先 `view_state_.focused_control_id.clear()` 再取 `scoped.front()`/`back()`，把当前焦点抹掉后永远停在首项（或末项），5 个弹层（jobs/archive/operations/memory/settings）内第 2 个起的控件键盘完全走不到。修法：先存 `prev_focus`，候选按视觉行列 `(floor(rect.y/24), rect.x)` 稳定排序去重，从 prev_focus 的 `cur_idx` 做 `(cur_idx ± 1 + n) % n` 循环；cur_idx < 0（刚打开首次按 Tab）才落 `front`（正向）或 `back`（Shift+Tab）。
  - **根因 2（弹层内子控件 World ID 前缀超出 scope_prefix）**：记忆与待办弹层的待办切换按钮 World ID 是 `jing.todo.toggle.N`（第 31 批引入），而 Tab 过滤只认 `jing.memory.` 前缀把右栏待办按钮全排除；Enter/Space 分支的 `belongs_to_active_panel` 又是跨 5 个弹层共用的大前缀并集白名单。修法：引入按当前打开的具体弹层精确判定的 `in_active_panel_scope` lambda（memory 弹层同时匹配 `jing.memory.` 与 `jing.todo.`），Tab 候选收集与 Enter/Space 归属检查共用这一个 lambda。
  - **排查与验证技巧**：景的按钮焦点环由公共 `draw_tracked_button` 读取 `view_state_.focused_control_id == key` 绘制 accent 外框，可用 PIL 扫描弹层内 accent 像素包围盒（浅主题 accent=(13,122,114)，取 r<35,g>105 可避开被 0.38 遮罩压暗的背景色）做不依赖内部私有变量的端到端位置断言。实测正向 Tab 顺序为「关闭(右上角) → 左1删除 → 右1待办完成 → 左2删除 → 右2待办完成 → 回到关闭」，Shift+Tab 从末项逐格反向推进；Tab×3 + Space 后 SQLite `session_todos.status` 从 pending 变 completed；6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。`
- **UI 精致化长期目标第 44 批调研与踩坑（右键菜单键盘复制顺序 Bug 与空壳菜单拦截）**：
  - 前人经验来源：Apple HIG / Windows 桌面右键菜单惯例：在无任何选中内容且未命中可交互项的空白处右键不弹出空壳菜单（无可用项的菜单不显示）；菜单键盘导航（↑↓/Tab 跳过 disabled 与 separator、Enter 执行高亮项、Esc 关闭且不穿透到输入框发送）。
  - **潜伏的真实键盘顺序 Bug（靠 wl-paste 对比测试揪出）**：文本右键菜单键盘 `Enter` 分支先写 `text_context_menu_target_ = TextContextMenuTarget::none` 再调 `text_context_menu_action(action_idx)`，而鼠标点击分支是先调 action 再清 target——第 0 项「复制」用 `selected_text_for_target(text_context_menu_target_)` 读当前菜单通道，target 被提前清成 `none` 导致 `matches` 全 false 返回空串、复制静默不执行！而其它项（复制此条/导出此条用 `text_context_menu_entry_id_`）不依赖 target 所以正常，极易漏测。**测试时还差点被剪贴板残留骗了**（B 步复制了整条消息留在剪贴板，C 步复制没执行所以读出来仍是整条消息，看起来像「执行成了复制此条」——截图看焦点框明明在第 1 项才识破）。修法：键盘与鼠标分支执行顺序统一为「先调 action，后清 `text_context_menu_target_` 与 `text_context_menu_focus_`」。
  - **空壳菜单源头拦截（别忘了隐形键盘拦截副作用）**：非 input 文本右键菜单若所有项都不可用（`selected_text_for_target(t).empty()` 且 `branch_entry_==0 && entry_id_==0`），必须在打开菜单时直接把 `text_context_menu_target_` 设为 `none`（同时 `focus_=-1`），**不能只让 `draw` 不画**——否则 `target_ != none` 会让 `handle_key` 里的右键菜单拦截块照样吞掉后续键盘按键（隐形模态陷阱）。源头置 `none` 后屏幕、键盘、焦点状态一致干净。
  - **槽位映射验证结论**：`text_context_menu_focus_` 存的是 slot 下标（`0..slots.size()-1`），`Down/Up/Tab` 构建的 `avail` 数组过滤了 `slots[s] < 0`（分隔线）和 `!enabled`（禁用项），Enter 经 `slots[focus_idx]` 转 `action_idx` 已正确——实测有选区菜单 Down×2 跳过中间分隔线执行「复制此条」、Down×1 执行首项「复制选区」均 100% 正确。
  - **第 44 批验证**：增量编译零新增警告，`jing.markdown` CTest Passed；虚拟 KWin 三组断言全过（空白右键像素差 0、Down×2 复制整条、Down×1 复制精确选区 7 字）；6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 43 批调研与踩坑（右键菜单快捷键提示叠加绘制法）**：
  - 前人经验来源：Apple HIG《Menus and context menus》与桌面原生菜单惯例（快捷键提示右对齐显示于菜单项右侧、弱色 `text_dim`/`faint` 不抢 label 主视觉，菜单 label 本身保持纯命令名不带快捷键后缀）。
  - **公共 MenuItem 无 shortcut 字段时的零 ABI 做法**：`include/libliui/ui/menu.hpp` 的 `MenuItem` 只有 `label/icon/flags`。不改公共库前提下，在景层 `draw_text_context_menu` 调完 `libliui::ui::draw_menu` 后循环 `slots` 用 `text_context_menu_item_rect(slot)`（与公共 item_band 同公式：`x=menu.x+6, w=menu.width-18`、行高 34、分隔线 9）拿到精确项带矩形，叠加画 `TextRole::caption` + `ThemeColor::faint` 右对齐快捷键文字（`tx = band.right - 10 - tw`，基线照抄 `menu.cpp` 公式 `round(band.y + (h - lh)/2 + asc)` 与 label 严格同线）。**切记不要改菜单 `label` 字符串拼快捷键**——那会让 World 节点 `name` 或菜单命中文本变脏；叠加纯绘制文字完全不影响 label 与 bounds。
  - **标注前先核实代码真支持该快捷键**：景输入框重做既支持 `Ctrl+Shift+Z` 也支持 `Ctrl+Y`，选紧凑的 `Ctrl+Y`（宽仅 ~40px，188px 宽菜单与左侧 label 留 80px 间距不挤）。剪切 `Ctrl+X`/粘贴 `Ctrl+V`/全选 `Ctrl+A` 均在 `handle_key` `input_focused_` 块有真实绑定（grep 核对后才标注）。
  - **截图裁剪菜单位置注意 `place_floating`**：右键菜单经 `place_floating` 弹出位置不一定在点击点的右侧正下方（本次点击 x=360 菜单实际落在 `x≈268` 起），裁剪菜单图前先按菜单实际矩形 `menu.x`（可用 PIL 找白卡圆角块边界或 World 菜单 bounds）裁剪，避免两次裁偏左边没截全。
  - **第 43 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 实拍输入框 6 项编辑菜单快捷键右列对齐与选区菜单「复制 `Ctrl+C`」清晰无重叠；6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、atspi、session_delete）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 42 批调研与踩坑（工具 JSON 键序保留与 system/conversation 通道差异）**：
  - 前人经验来源：Lody《An expanded tool step is one sheet》（第 27 批已读：`formatToolCommand` 保留命令语义、JSON 结果原样以 mono 呈现、文本结果紧凑 Markdown，不为了好看把 JSON 语法拆坏）+ VS Code / DSH 工具参数展示惯例（保留调用者传入的字段顺序，`path`/`command` 等主参数通常在首，不应被按字母序重排）。
  - **景工具条目的两个展示位置（预造数据时别再搞错）**：`channel='system'` 的 `kind='tool'` 条目显示在**右栏「实时流」**（折叠胶囊 `读取 …/app_theme.cpp > [工具]`，切实时流可点右上角 `(1090,76)`）；而中栏对话流展示的是聚合后的 **`kind='process'`（`channel='conversation'`）思考/过程折叠卡**（展开后是第 29 批分层排版的 `[工具]`/`[结果]` 行）。预造几条 `channel='system'` 工具数据在中栏找它们是找不到的（只显示 assistant 消息）。
  - **`nlohmann::json` 默认按字母重排 key 的隐藏坑**：`display_pretty_json` 用 `nlohmann::json::parse` 会把字段按字母排序（`bytes` < `content` < `path`），导致 JSON 参数里排第一的 `path` 被挤到长文本 `content` 后面，展开后半天看不到文件路径。改成 **`nlohmann::ordered_json::parse(trimmed)`**（底层 `std::vector` 保留插入顺序，`src/core/detail/agency/world.hpp` 已有 `using Json = nlohmann::ordered_json` 证明工具链支持）后保留原始键序，配合 `.dump(2, ' ', false)` 中文原文，展开首行即 `path`。`tests/` 对 `display_pretty_json` 键序零断言，安全。
  - **第 42 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 同数据对比实拍确认展开首行为 `path`、头行「文件 · 读取 · 点击收起」中点分隔清晰；6 项 Python 定点脚本（contract、agency(PNG)、render、process_fold、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 41 批调研与踩坑（Goal 目标条与工具参数中文 \uXXXX 乱码根治）**：
  - 前人经验来源：① CherryHQ/cherry-studio #25785《目标模式缺少状态可视化——看不到目标内容、执行进度和预算》（`https://github.com/CherryHQ/cherry-studio/issues/25785`）：用户必须能看到完整 objective、当前轮次/总预算与状态（active/paused/blocked/complete）。② hermes-agent PR #72244 persistent /goal indicator（`https://github.com/NousResearch/hermes-agent/pull/72244`）与 DSH 官方 composer 目标上下文栈规范（`https://github.com/deepseek-ai/deepseek-harness/commit/d0e387dfdc554b5f9eff88cd04a88174ec883d29`）：目标条承载于输入区上下文中，长目标悬停显示全文、状态徽标与预算清晰。
  - **重大顺带发现：工具参数 JSON 中文全部变 \uXXXX 乱码**：实拍 Goal「处理目标」工具卡时发现参数区显示 `{"objective": "\u957f\u671f..."}` 满屏转义天书，而同卡结果区中文正常！根因是景层 `display_pretty_json`（`app_ui_common.cpp:2759`）调用 `parsed.dump(2)`（nlohmann::json 默认 `ensure_ascii=true`），它用于 `add_entry_blocks` 展开工具参数（`entry.text`）的格式化。改为 **`parsed.dump(2, ' ', false)`**（保持 2 空格缩进，第三参 `ensure_ascii=false` 输出 UTF-8 原文）后所有工具参数中文（写文件内容、提问、目标等）全部恢复可读。`tests/` 零 `display_pretty_json` 转义断言，安全通过。
  - **Goal 条三件套（只改绘制不动 `goal_` 数据）**：① 副行 `desc_shown != goal.objective`（仅真截断）时 `tooltip_targets_frame_.emplace_back(Rect{strip.x+24, strip.y+30, ..., 22}, "goal_objective_tip", goal.objective)`（key 固定字符串，复用第 23 批 Tooltip 机制，坐标注意 `strip.y` 约为 `goal_toggle_rect().y - 15`）；② `is_blocked && !goal.blocked_reason.empty()` 时在轮次后画具体原因（`danger` 色 caption，`fit_text_to_width` 用 `right_buttons_left - 14 - cursor_x` 精确避让右侧「继续」按钮）；③ `draw_tracked_button` 补传 `action_node` `"jing.goal.toggle"` / `"jing.goal.clear"` 与已有 World 节点对齐。
  - **预造 Goal 测试数据的方法（勿直接改 DB 列）**：Goal 存在 `session_settings.goal` 列（注意表名是 `session_settings` 不是 `session_state`），启动加载按当前激活会话 id 读入 `SessionStore` 内存 `goal_`（`goal_setting()` 只读内存缓存）——直接 `UPDATE` `LIMIT 1` 的会话常常不是当前激活会话（更新 0 行没反应）。**最稳方式：假模型 HTTP 返回 `create_goal` 工具调用让景真实创建 Goal，再 `jing.goal.toggle` invoke 切暂停，`update_goal` 工具切 `blocked`**（`update_goal` 参数 `action: "blocked"` + `blocked_reason`）。注意 Goal 自动推进：若假模型每次秒回短文本而不调 complete/pause，景会在 2 秒内自动连跑 50 轮耗尽预算自动变 `blocked`（第 50/50 轮）——想保持 `active` 态拍摄要让假模型在后续回合**延时 12~22 秒慢响应**。另外鼠标悬停副行时 y 坐标要对准**副行文字**（约 `goal_toggle.y + 23` 而非 `goal_toggle.y - 1` 的标题 Badge 行），否则热区不含鼠标点导致误判 Tooltip 不弹！JS 校验字符串也要与写入串严格一致（别把 `（第 41 批，参照` 断言成 `（第 41 批）`）。
  - **第 41 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 实拍确认工具参数 JSON 中文完整可读、长目标悬停弹出完整深色 Tooltip、blocked 行右侧显示具体阻塞原因；6 项 Python 定点脚本（contract、agency(PNG)、render、process_fold、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 40 批调研与踩坑（三击选段与鼠标选区完整体系闭环）**：
  - 前人经验来源：Apple HIG 选择内容惯例与 KDE Kate《triple clicks》（`https://invent.kde.org/websites/kate-editor-org/-/blob/c7e89ecec716c57c7f3f195dac53b4721c7410ed/content/post/2006/2006-06-30-triple-clicks.md`）/ 桌面编辑器与浏览器惯例：双击选词（double-click selects word）、三击选段/段落（triple-click selects paragraph）。聊天阅读区一段自然段常折成多视觉行，三击应选**整个 paragraph block** 而非单个视觉行。
  - **分支优先级陷阱**：原双击分支写的是 `if (event.click_count >= 2 || event.double_click)`——若直接在其前面加三击且不改双击条件，三击若走不到新分支会被 `>=2` 吞掉；正确做法是**把 `click_count >= 3` 放在最前独立处理，双击改为 `event.click_count == 2 || (event.click_count < 3 && event.double_click)`**，两个条件严格互斥。
  - **共用拼接函数防代码膨胀**：三击取整段字节长复用与双击完全同一个「由 `TextPoint` 取该块拼接文本」逻辑（抽成 `EntryViewCache::block_joined_text_for_point`），`word_range_at_point` 和 `paragraph_range_at_point` 都调它——避免复制两份 `slot` 查找与 `desc.blocks` 拼接代码导致日后改一处漏一处。实测在三击段落第 2 视觉行三击后，`Ctrl+C` + `wl-paste` 剪贴板 78 字符与整段原文 100% 相等、下一段未受影响。
  - **第 40 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 三击第 2 视觉行剪贴板全段精确匹配断言通过；6 项 Python 定点脚本（agency(PNG)、render、contract、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 39 批调研与踩坑（主动停止任务状态语义与取消中间态）**：
  - 前人经验来源：ArcReel ADR《cancelling-intermediate-state》（取消 running 任务通过 `cancelling` 中间态收敛 race、单一状态转移，UI 需有取消中反馈）与 CI/CD Cancelled vs Failed 惯例（GitHub Actions / GitLab CI 中被取消的 job 显示中性 Cancelled 而非红色 Failed）。
  - **主动停止误报红的根因与区分信号**：被停止的后台 shell 进程退出码为非零（`-1` 或信号码），景原来两处 Badge（终端卡 `exit N` 与任务中心 `exit N`）只看非零就画 `danger` 红；且 `status` 设为 `"正在停止 " + job_id`（带内部 ID 的半截话）后再无事件把它改回「待命」导致顶栏卡在「正在停止 shell-1」。两个可靠主动停止信号：① `ShellJobInfo.stop_requested`（在 `agent.hpp` 定义，请求停止置 true 且**结束后仍保留**，而 `TerminalGroup` 原只交叉同步了 `finished/exit_code` 漏了它）；② 后端结果头含 `cancelled: true`（`parse_shell_display` 已有 `ShellDisplay.cancelled`）。在私有 `TerminalGroup` 加 `stop_requested`/`cancelled`（`app_window.hpp` 非公共头）由这两处同步后，主动停止结束的 Badge 统一画中性 `neutral`「已停止」，真正失败仍 `exit N` danger 红。
  - **防重复点击与同源幂等**：原停止按钮 `active = !finished`，发出停止请求到进程退出之间按钮依然可点。现 `stop_requested` 期间按钮文字改「停止中」并设 `ButtonState::disabled`，同时在鼠标点击 `contains` 分支和 `world_action` invoke 分支都加 `!stop_requested` 幂等判断（绘制 disabled 与点击拦截一致，三方同源）。测试红线：`test_jing_jobs.py` 断言 World `jing.jobs.row.N` 的 `value` 含「已结束」，故只改屏幕副行 `detail_line`（显示「已结束（手动停止）」），World `value` 不动。
  - **JS 与 C++ 两个小坑记录**：① **JS 的 `str.replace("旧串", "新串")` 当第一个参数是字符串时只替换第一处**（不像 Python `.replace` 默认全换）——用 JS 批量改脚本里的多处文件名前缀时要用 `.replaceAll()` 或正则 `/g`，否则第二、三处没改导致覆盖掉原 Before 图！② 替换含局部变量声明的代码块时别把仍在后续分支复用的 `std::string exit_label;` 删掉（编译器立即报错，补回即可）。
  - **第 39 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 真实后台 `sleep(120)` 长任务点击停止实测：终端卡与任务中心同步变中性「已停止」、`（任务已手动停止）`、`已结束（手动停止）`，`status` 为「已请求停止后台任务」，右上「作业」计数清零，World row value 保持「已结束」；6 项 Python 定点脚本（jobs、agency(PNG)、contract、render、smoke、process_fold）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 38 批调研与踩坑（双击选中单词与 TextPoint.entry 语义陷阱）**：
  - 前人经验来源：macOS HIG / 桌面文本控件（NSTextView、编辑器）双击选词惯例（double-click selects word，标点与空白为词边界，双击后不进入拖拽而是保留词选区；按住 Shift 双击通常扩词——本轮基础版双击选中所在词，ASCII 字母数字 `_` 与非 ASCII 汉字序列作为词单位）。
  - **关键坐标语义（本轮踩坑一次就修对）**：`TextPoint.entry` **不是 `entry.id`，而是 `entries` 向量里的下标 `index`**！证据链：`EntryViewCache` 里 `indices.push_back(index)` 存的是 `entries` 下标，`position_at` 里 `point.entry = indices[position->entry]` 因此 `point.entry` = 原始 entries 下标（与 `document_selection_for_entry` 里 `entry_index < start.entry` 把 `start.entry` 当 `entry_index` 完全一致）。在 `word_range_at_point` 里第一次写 `e.id == point.entry` 导致找不到 entry 返回 false（Ctrl+C 没复制、剪贴板为空使 `wl-paste` 返回 exit 1 报 CalledProcessError）；改为 `(*entries)[point.entry]` 后立刻精确选中！而 `slot`（`document_for_slot` 的槽位参数）是满足 `indices[slot] == point.entry` 的槽位下标 `i`，两者不同勿混。
  - **复用渲染同源 `document_for_slot` 取块文本**：词边界扩展不要另起 `add_entry_blocks`（参数 `live`/`continuation` 不同会导致 paragraph 下标错位），直接在 `EntryViewCache` 内部调用已有的 `document_for_slot(slot, entry).desc.blocks[point.block].runs` 拼接字符串（与 `extract_document_selection` 的 `joined.append(run.text)` 规则一致），这样 `point.byte` 与复制/高亮用的字节坐标天然 100% 对齐。词字符判定按 UTF-8 首字节（`>=0x80` 为汉字等非 ASCII 词字符，`step_back` 跳过 continuation 字节防切断多字节码点）。
  - **测试工具细节**：`wl-paste` 在剪贴板无任何内容时返回非零退出码 1——测试 `get_clipboard()` 必须 `try/except` 捕获返回空串，否则第一次未选中就会把测试脚本提前炸停，掩盖后面的成功样本；双击注入用 `input.inject` 发两次完整 press/release（第二次带 `'click_count':2, 'double_click':True`）。脚本按像素找文字行时扫描起点不要越过首行基线（本轮从 y=135 起扫结果跳过了 y≈128 的首行正文误扫到第二段，改从 115 起即一次命中）。
  - **第 38 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 真实双击+Ctrl+C+wl-paste 隔离剪贴板断言：`accent_soft`（含下划线 10 字符）、英文 `keepme`、中文词组「测试结束标记」均逐字精确匹配；6 项 Python 定点脚本（agency(PNG)、render、contract、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 37 批调研与踩坑（选区 Ctrl+C 复制、Shift 扩选与剪贴板硬核验证）**：
  - 前人经验来源：Apple HIG《编辑菜单》（`https://developer.apple.com/cn/design/human-interface-guidelines/edit-menus`）与桌面浏览器/编辑器文本选择惯例：拖选或点选文本后 `Ctrl+C` 复制选区、`Shift+点击` 扩展选区（锚点不动光标移动）、`Esc` 取消选区；右键菜单第一项「复制」在有选区时复制选区、无选区时禁用（景原本右键菜单已正确实现 `selected_text_for_target` 复制选区与 `text_context_menu_enabled` 非空判断，命名「复制 / 复制此条」区分合理无需改）。
  - **「鼠标选中消息后 Ctrl+C 无效」根因**：`handle_text_selection_press` 在拖选开始时会 `if (input_focused_) set_input_focus(false)` 主动让输入框失焦；而景的全局 `Ctrl+C` 处理写在 `if (input_focused_)` 输入框键盘块内（`handle_key` 6218 行起），输入框失焦后 Ctrl+C 根本到不了输入框复制分支，下方也没有针对 `text_selection_` 的 Ctrl+C 处理（全局 grep `XKB_KEY_c` 仅 search 与 input 两处）。修法：在 `handle_key` 搜索框块结束之后、输入框 preedit/`input_focused_` 块之前插入 `!account_panel_open_ && text_selection_.active` 分支处理 Ctrl+C 与 Esc（此处重命名、confirm、pending_question、approval、search_focused_ 模态均已提前 return，不会串扰）。
  - **景自定义修饰键位掩码（非标准 X11 值！）**：`app_ui_common.hpp` 定义 `key_mod_shift = 1u`、`key_mod_ctrl = 2u`、`key_mod_alt = 4u`、`key_mod_super = 8u`（**注意 Ctrl 是 2 不是 X11 习惯的 4**，Alt 是 4 不是 8）。通过 `input.inject` 模拟组合键时必须用这套景内部值：`Ctrl+C` 传 `{'type':'key','key':'c','phase':'press','mods':2}`（key 解析器读 `phase` 字符串默认 `'press'`、`mods` 整数、`key` 用 `xkb_keysym_from_name` 解析）。鼠标注入也支持 `'mods': 1` 触发 Shift+点击。
  - **硬核剪贴板验证法（不碰用户桌面剪贴板）**：本机有 `/usr/bin/wl-paste`。外层 Python 用 `-s <虚拟socket名>` 启动虚拟 KWin 时，把该 socket 名写入临时文件传给内层脚本；内层脚本用 `subprocess.check_output(['wl-paste', '-n'], env=dict(os.environ, WAYLAND_DISPLAY=<虚拟socket名>, XDG_RUNTIME_DIR='/run/user/1000'))` **只连虚拟 KWin 的剪贴板**读取真实复制内容断言（本轮实测第一次 Ctrl+C 剪贴板精确为 8 字 `'：景的前端主题使'`、Shift 扩选后增长为 63 字）。
  - **第 37 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 真实鼠标拖选+键盘组合键端到端断言全过（Ctrl+C 改 status 为「已复制选区」且剪贴板精确匹配、Shift+点击高亮像素 1339→9168、Esc 后高亮清零至 190）；6 项 Python 定点脚本（agency(PNG)、render、contract、smoke、process_fold、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 36 批调研与踩坑（深色开关 off 槽隐形根因与主题自定义色回退法）**：
  - 前人经验来源：W3C WCAG 2.1/2.2 对比度标准（普通/小字文本 AA ≥4.5:1，非文本 UI 组件边界 ≥3:1，禁用控件豁免对比度但需视觉可辨不可用）。深色 UI 开关规范：off 态轨道应为「内凹暗槽」或明确描边与卡片表面拉开层次，不能轨道色与卡片底色完全相等只靠一颗亮圆钮表达开关。
  - **深色开关「只剩一颗白球」根因（PIL 横向像素扫描铁证）**：景深色 `ThemeColor::fill` 是 `#232D36`，而设置页深色内卡 `jing_dialog_card_token` 底色也是 `#232D36`；公共 `toggle.cpp` 的 off 轨道填充用 `FILL` 导致轨道内部像素与卡片背景像素 100% 相同（实测都是 `(35,45,54)`），只剩 `BORDER` `#2D3944` 一圈仅亮 10 点的暗边在 AA 下近乎隐形。浅色下内卡是白 `elevated` 所以 `fill` 槽能看见。修法零 ABI：仿照 `toggle.cpp` 已有的 `toggle_knob_off` 写法，在非 disabled off 轨道处先调已有公共 API `libliui_ui_theme_custom_color(canvas->theme, "toggle_track_off", sizeof(...)-1u, &color)`（自定义色用 `libliui_core_canvas_fill_rect` 画 `libliui_color`，回退色才走 `ui_canvas_fill` token），未设置该自定义 token 的外部主题保持原行为零变化。
  - **精算对比度再动手**：用 Python WCAG 相对亮度公式（sRGB 去 gamma 后 `0.2126R+0.7152G+0.0722B`）先算：深色选中 `accent #53BFB3` on `accent_soft #193633` 原本就有 **5.86:1**（很好不用改）；浅色 `accent #0D7A72` on `accent_soft #E0F2EF` 是 **4.48:1** 差 0.02 不到 AA 4.5，微调 `#E3F4F2` 后为 **4.572:1** 达标且视觉几乎无差；深色新槽 `#161D24` 配 `#BCC8D2` 圆钮对比度 **9.98:1**（圆钮与槽亮度比 1.21:1 显内凹）。
  - **脚本编写纪律再次踩坑记录**：不要拿 `str.replace('print(\'DONE\')', 新代码)` 往旧截图脚本末尾追加动作——旧脚本 `print('DONE')` 之前往往已经写了 `c.close(); p.terminate()`，追加代码对已关闭 socket 发请求会报 `OSError: Bad file descriptor` 且让前面的截图逻辑根本没跑到（本轮深色图第一次就这样漏拍）。**每次截图写独立干净完整的 Python 脚本**；断言像素位置若靠手猜坐标容易搜错区域（本轮把开关 y 猜在 240..310 实际在 370 附近导致误报 0 像素），**统计全图目标颜色像素数或用特征定位包围盒更稳**。
  - **第 36 批验证**：`liblibliui_ui.so` 与测试目标全部重链，4 项离线 CTest（`ui.canvas_c`、`ui.document_flow`、`ui.core_state`、`jing.markdown`）Passed、零新增警告；虚拟 KWin 浅色/深色 3 倍放大实拍确认 off 开关槽边界清晰，深色全图 `#161D24` 槽色像素实测 840 个生效；虚拟 KWin 下 `ui.button_wayland`/`ui.canvas_c`/`ui.core_state`/`jing.markdown` CTest（rc=0）与 5 项 Python 定点脚本（contract、agency(PNG)、host_add、recovery、smoke）全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 35 批调研与踩坑（多段落引用连续贯穿竖线拼接）**：
  - 前人经验来源：CSS 原生 `blockquote { border-left }` 整容器包裹多段落的语义（quilldown / CommonMark blockquotes 规范示例 `https://github.com/sethjuarez/quilldown/blob/a79858f7c8ad795343e09dd0b4ddb708e2b9b0de/examples/features/blockquotes.md`）：一个引用块内无论多少个自然段，左侧引用指示线是一个整体的连续竖条，段间间距属于块内部距，引用与外部正文之间才有外间距；rumdl MD065 强调 `---` 分隔线前后留白用于章节分隔。
  - **与第 24 批代码块「耳朵」同源的相邻块拼接法**：`markdown.cpp` 把多段落引用解析成多个 `QUOTE` 块（`spacing_before/after` 各 6px），而 `document.cpp` 每块各画一根 `box_height` 竖条，实测 3 段引用断成 3 根短竖条（2 倍放大铁证）。修法照搬第 24 批 CODE 链思想：定义 `is_same_quote(b)`（QUOTE 非 TABLE/IMAGE 且 **`b.indent == block.indent`** 保证只连同层级段、不跨层级串线），相邻满足即同链；`!prev_quote_joined` 的链首块向后累加后续同链块的 `nb.spacing_before + bh`（`bh` 用同款 `measure_text_runs` 实测 `nin.top + nl.height + nin.bottom` 与绘制循环 `box_height` 同源）得到 `chain_h`（**不加链末块 `spacing_after`**，让竖线精确止于末段文字框底），画一根宽 `document_quote_bar`、圆角 `bar*0.5` 的竖线；链内后续块**只跳过竖条绘制**，`draw_inline_code_backgrounds` 和 `draw_text_runs` 完全不动。`measure` 零改动，单块 QUOTE 链长为 1 时 `chain_h == box_height` 与 `test_document.cpp` 的 `QUOTE block adds pad_y` 断言 100% 兼容。
  - **polish 调引用段距的安全边界**：只原地改 `spacing_before`/`spacing_after`（不改 `pad_y` 与 `box_height`），链首 `before=8`、链内 `before=after=4`、链末 `after=10`；`measure` 与 `draw` 的 `y` 累加都是 `spacing_before + box_height + spacing_after`，两者自动一致（实拍确认竖线精确包裹整组无悬空）。
  - **工具链铁律复核有效**：本轮严格执行上一轮写入 AGENTS 的四条虚拟 KWin 纪律（Node `fs.writeFileSync` + `chmodSync` 755 写 wrap、外层独立 `.py` 驱动 KWin 且 `stdin=subprocess.DEVNULL`、唯一时间戳 socket 名、Python `p.wait(timeout=25)` 远小于 bash `timeoutMs:45000`），一次顺利出图零黑盒超时（注：`kwin_wayland --exit-with-session` 的返回码就是内层会话脚本的退出码——内层 Python 异常退出 rc=1 会让 KWin 返回 1。本次深色图漏拍正是内层 `shot()` 8s 超时**静默返回不写文件**且未抛异常，随后裁切时报 FileNotFoundError；根因是浅色拍摄后鼠标已停在 `(700,720)`，切深色后又 move 到**同一坐标**，坐标未变不产生 motion 不触发新帧，导致 `frame_generation` 不涨空等超时。**铁律：截图前注入微移鼠标每次交替坐标 ±1px 保证产生 motion，`shot()` 超时必须 raise 异常绝不能静默返回**）。
  - **第 35 批验证**：`liblibliui_ui.so` 与测试目标全部重链，4 项离线 CTest（`ui.canvas_c`、`ui.document_flow`、`ui.core_state`、`jing.markdown`）全 Passed，零新增警告；浅/深主题 2 倍放大实拍确认多段引用一根贯穿竖线；6 项 Python 定点脚本（render、process_fold、agency(PNG)、contract、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 34 批调研与踩坑（Markdown 列表层级精修与虚拟 KWin 工具链三大坑根治）**：
  - 前人经验来源：① W3C WCAG 2.2《F73》与《G183》（`https://www.w3.org/WAI/WCAG22/Techniques/failures/F73.html` / `general/G183`）：正文内超链接若只靠颜色而无下划线等附加标识区分，在色觉障碍用户下属于 1.4.1 失败用法（除非链接色与正文对比度 ≥3:1 且有充分视觉提示）。因此**正文 Markdown 超链接保留下划线 + accent 色是正确无障碍行为，不要为了界面无下划线一刀切去掉正文超链接下划线**（界面按钮/复制/导出控件链接无下划线是另一码事）。② CommonMark 悬挂缩进概念。
  - **列表折行悬挂缩进的取舍（守住折行核心稳定性）**：公共 `document.cpp` 用 `libliui_core_canvas_measure_text_runs(..., max_width)` 按单一宽度排版整段，`libliui_ui_document_block` 无 `hanging_indent` 字段（底层 `core/text_layout.h` 也无首行缩进参数）。若强行在 `document.cpp` 做首行左移悬挂需同时改 `measure`/`draw`/`link_at`/`position_at`/`selection` 等 8~9 处 `measure_text_runs` 调用点，极易导致链接点击或文字选择错位；且 `cached.desc = builder.make(cached.blocks)` 在 `polish` **之前**生成，`polish` 里**绝不能 push_back/insert/erase `blocks` 改变 vector 大小**（`desc.blocks` 指针会悬垂！）。故本轮只做零折行结构风险的景层视觉锚点精修（`•`/序号青瓷色锚点、静态字面量加空格呼吸、组首 6px/组内 4.5px/子项 3px 节奏、嵌套 `indent +6`），`polish` 原地改 `cached.blocks` 字段对 `desc` 立即可见（第 8、25 批已验证机制）。
  - **虚拟 KWin 工具链本轮连踩三大坑（务必逐条内化，别再浪费十几分钟）**：
    1. **`sed ... > wrap.sh` 重定向生成的脚本默认权限 644 没有 `+x`**——KWin `--exit-with-session` 直接 exec 失败（Permission denied），session 不启动导致 **KWin 空转永不退出**！wrap 脚本必须用 Node `fs.writeFileSync(path, content, {mode:0o755})` 写入并 `fs.chmodSync(path, 0o755)` 双保险；
    2. **`python3 - <<'PY'` stdin heredoc 驱动外层脚本会被子进程 KWin 抢读 stdin 管道**：KWin 继承 stdin 把 Python 还没读出的后半截脚本吃掉，导致外层 Python 提前 EOF 以退出码 0 结束（看似成功实则后面代码一行没跑）。**外层驱动脚本一律写成 `.py` 文件用 `python3 /tmp/xxx.py` 执行，且 `Popen` 必须加 `stdin=subprocess.DEVNULL`**；
    3. **外层 Python `p.wait(timeout=80)` 若大于外层 `tools.bash` 的超时（默认约 60s），超时工具会杀掉 bash 并丢弃全部已捕获 stdout，返回 exitCode=0 + 空 stdout 的假成功假象**！外层 `p.wait` 超时必须显著小于传给 `tools.bash` 的 `timeoutMs`（如 bash `timeoutMs:60000` 配 Python `p.wait(timeout=25)` 并 `os.killpg` 清理），任何异常都能及时打印出来；
    4. 另外：**绝不直接 `bash xxx_wrap.sh` 跑景**（wrap.sh 只设环境变量不起 KWin，会直接开在用户桌面 `wayland-1` 打扰用户！必须由外层 Python 起 `kwin_wayland --virtual`）；同名 `-s` socket 若前次异常退出会在 `/run/user/1000/<name>.lock` 留陈旧锁文件导致同名重跑秒退，**每次测试用带时间戳的唯一 socket 名最稳**；JS 的 `String.raw` 模板里出现任何反引号（如 Markdown 行内代码 `` ` ``）都会提前闭合模板报 `Expected a semicolon`（用 `BT=chr(96)` 拼接）！
  - **第 34 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 浅色与深色实拍确认青瓷圆点/序号锚点、符号呼吸间距与二级列表缩进分层清晰；6 项 Python 定点脚本（render、process_fold、agency(PNG)、contract、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 33 批调研与踩坑（顶栏状态分级与消息头时间降噪）**：
  - 前人经验来源：① Radix UI Select / Menus 规范与公共 `menu.cpp` 核对（景公共 `draw_menu` 已是左侧 icon 36px、右侧 trail 勾选 `checked` 26px 右对齐、当前模型与档位 `✓` 同列不重叠，权限菜单同样规整——实测 2 倍放大后确认**无需为改而改**）；② 主流桌面/移动聊天工具（Slack / Discord / iMessage / 微信）时间戳惯例：当天消息头只显示 `HH:MM` 时分，跨天才带日期（代码内 `unified header` 注释本就把时间定位为 noise 放在末尾 `faint` 色）；③ 模型/引擎顶栏层级规范（persona `DESIGN_SYSTEM.md`）：顶栏重复展示底部已有的模型名属信息冗余。
  - **两个排查后「不改」的虚惊（PIL 采样定位，省得后续再误判）**：① 鼠标点过权限/模型按钮后按钮外圈出现 1px 深青圆角线——那是 `draw_tracked_menu_button` 内 `draw_button` 因 `st.focused` 画的**正常焦点环保留**（刚启动未点过按钮时没有外圈线），不是多余描边 bug；② 菜单 `✓` 勾与 icon 上下对齐经放大验证本来就在同一右竖线上，无需改 `menu.cpp`。
  - **时间戳改格式务必隔离调用方**：原 `entry_time_label` 写死 `%m-%d %H:%M:%S`，若直接改它会让实时流 `app_ui_common.cpp:3974` 的 `full_t.substr(full_t.size()-8)`（硬取末 8 字符）越界/截错（string_view 越界抛异常），还会影响导出文本、冷归档和备份时间。正确做法：**新增独立 `entry_message_time_label`**（用 `tm_year`/`tm_yday` 判本地当天：`is_today` 时 `%H:%M`，否则 `%m-%d %H:%M`），只替换用户卡、错误卡、过程卡、通用消息头这 4 处调用，`entry_time_label` 原样保留。
  - **顶栏状态去重不改 `status` 契约**：World `jing.status` 的 `value` 被测试断言（如 `value == "待命"` 判断回合结束），因此**绝不能改 `status` 变量字符串本身**；只在 `draw` 顶栏绘制局部派生 `std::string_view top_status_view(status)`（以「模型 」开头且含 ` · ` 时截取 `sep_pos + model_sep.size()` 后半段——中点分隔符长度用 `std::string model_sep = " · "` 的 `.size()` 计算绝不手数 UTF-8 字节），并同步把 busy Spinner 的 `sw` 宽度测量从 `status` 改为 `top_status_view` 防图标错位。另外再次踩了 `string_view` 赋 `std::string(...)` 临时变量的坑（`status_desc.text` 也是 `string_view`！靠 `-Wdangling-assignment-gsl` 警告当场发现改为直接赋 `top_status_view`）——**遇到 `string_view` 字段，直接赋已存活的 `string` 或 `string_view` 或字面量，绝不临时构造 `std::string`！**
  - **工具链执行防坑**：本环境 bash 工具里 `L=$(grep ...); sed -n "${L},$((L+70))p"` 的 `$((...))` 算术嵌套会静默失效无输出；也不要把 `python3 - <<'PY'` heredoc 套进 `python3 -c "..."` 双引号字符串里（引号 EOF 报错）。**统一做法：Node `fs.writeFileSync` 写成独立 `.py` 或 `.sh` 文件，再 `bash /tmp/xxx.sh` 执行**。另外 `--exit-with-session` 的参数必须是可执行的 shell 包装脚本（里面调 `python3 xxx.py`），不能直接传 `.py` 路径（无执行权限会静默跳过脚本，用旧截图造成假图！）。
  - **第 33 批验证**：增量编译零新增警告（`ZERO_NEW_WARNINGS`），`jing.markdown` CTest Passed；虚拟 KWin 实拍未配置态顶栏 `info` 图标 + 深色提示、消息头 `HH:MM` 时间、延时假模型忙碌态 Spinner 紧贴思考文字左侧均通过；6 项 Python 定点脚本（contract、agency(PNG)、render、process_fold、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 32 批调研与踩坑（设置页全 5 tab 横向体检与选中态主次倒挂根治）**：
  - 前人经验来源：① Daintree `.claude/rules/settings-pages.md`（`https://github.com/daintreehq/daintree/blob/f4d6978b88e48d40c9fbab5ea49c67ceb21e8131/.claude/rules/settings-pages.md`）：每个设置页同一套 Page→Section→Group→Row 语法不自创行；`switch for an instant boolean`（布尔即时生效项一律用 switch 而非文字切换按钮）；`Descriptions add information — consequence, scope, default, requirement. A description that restates its label is deleted.`；短互斥 2–5 项用分段选择器而非零散瓦片。② Cherry Studio `.agents/skills/cherry-settings-ui/SKILL.md`（`https://github.com/CherryHQ/cherry-studio/blob/3df932e5b1285945ccaee97179ee26eab21a3034/.agents/skills/cherry-settings-ui/SKILL.md`）：右栏控件对齐同一右缘、相似长度选项共享宽度预设、说明文字简短且 placeholder 用短提示。
  - **`tonal` 在白卡上「选中倒挂」根因（第 31 批已发现白卡隐形，本轮扩大到设置选择器）**：`src/ui/public/button.cpp` 的 `LIBLIUI_UI_BUTTON_TONAL` 非 disabled 时只调 `fill_tint(..., ACCENT, 0.13f)`——即 13% alpha 薄雾填充且**不画 stroke 边框**；而未选中项 `ButtonKind::secondary` 有浅灰底+边框，视觉上**选中项反而更没存在感**。景设置页 `btn` lambda 内统一拦截 `kind == tonal`（已 grep 确认设置页内 tonal 100% 为互斥选中态）：先画 `accent_soft` 实色底 + 1px `accent` 描边，再调传**空 label 的 ghost `draw_tracked_button`**（`ghost` 非 hover 时 `has_background=false` 不盖底色，同时完整保留 `button_bridge_frame_` 点击/Tab 焦点桥/焦点环），最后居中画 `accent` 文字在最上层。此「先画底 → 空 label ghost 走桥接 → 最后画字」三明治法可在不改公共库、不动矩形几何的前提下给任何自定义按钮做专属皮肤，强烈推荐复用！
  - **设置页布尔项换 switch 的「热区同源」技巧**：「联网问答模式」从「已开启/已关闭」按钮换成 `draw_settings_switch_row` 标准开关（画在 `settings_row_in_card(card_c,54,54)` 行槽内，`x` 在 `card.right-56..card.right-16`），经验算其完全落在原鼠标点击矩形 `web_chat_button_rect()`（`card.right-120..card.right-16, y+66..y+96`）内部——**因此不改任何纯函数矩形或鼠标 contains 分支**，点击位置与绘制位置天然同源（虚拟 KWin 实测点击开关中心 `b.right-36` 后 World `jing.settings.web_chat` name 从「联网问答：已关闭」变为「联网问答：已开启」）。同时保留一次空 label `draw_tracked_button(..., "jing.settings.web_chat")` 使该控件仍在 Tab 键盘焦点链中。
  - **设置页契约红线核查记录**：`test_jing_contract.py:177-205` 精确断言 5 个 tab 及子节点 ID 存在（`auth_mode.auto/account/key`、`web_chat`、`account.action`、`workspace.pick/path`、`hosts.add/remote_toggle/current`、`backup.auto/history/pick/run/helper_cache`、`recovery.hint` 或 `restore_all`）；`test_jing_agency.py:670` 断言 `jing.settings.snapshots.create`、`state.root` 等。改视觉时**只改绘制不删/改名节点，不改 invoke 后端行为**，World `name`/`value` 文字若非必要不碰（`web_chat` World `name` 保持「联网问答：已开启/已关闭」）。
  - **第 32 批验证**：增量编译零新增警告，`libliui_jing` 重链，`jing.markdown` CTest Passed；虚拟 KWin 实拍 5 个 tab 浅深色确认三组选中态清晰可辨、web_chat 开关与其他页开关样式与位置统一、备份说明无省略号，鼠标点击开关实测切换通过；6 项 Python 定点脚本（contract、agency(PNG)、host_add、recovery、web_chat、smoke）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 31 批调研与踩坑（四个列表弹层横向一致性精修）**：
  - 调研说明：外部 `silo/docs/modal-design.md` 因 IPv6 `raw.githubusercontent` 连接超时与跨域重定向限制未拉取成功（**经验：并发 `Promise.all` 里任何 `web_fetch` 失败抛错会让整批本地 bash 一起取消，网络 fetch 必须用 `try/catch` 包裹隔离**）；改用此前已验证的同源规范作锚：① 第 27 批终端卡 / Lody 信号色契约（状态色只给状态胶囊，元数据保持灰阶；非零退出用 danger、运行中用 accent）；② 第 16 批任务列表层级（`☑` 青瓷勾 + 正文 `text_dim`）；③ 第 7 批三级明度与 `BadgeTone::neutral/accent/danger` 既有 token 体系。
  - **视觉对照后推翻的「假问题」与确认的「真问题」**（再次证明放大+PIL/源码核对比肉眼看缩略图靠谱）：冷归档 `submit`/`skip` 右缘其实纯函数已对齐（勿改）；记忆「恢复/完成」按钮文字没偏左，而是 **`ButtonKind::tonal` 在白色内卡上填充极淡近乎隐形（无框）**，跟旁边 `secondary` 细框按钮混排显突兀——改 `secondary` 后整列一致；`shell_command_read_only("git log ... --stat")` 未过参数白名单，而 `ls -la` 能过（安全白名单既定策略，不是 UI bug）。真正修的：冷归档与账本外框写死 600px 高留白过多（改为与 `jobs_panel_rect` 相同的 `108 + card_h + 52` 自适应）、账本非重放行仍预留 112px 空白、任务中心无 Badge 且运行中整串含 pid 全绿/非零 exit 只灰字、备份副行裸拼英文 `status` 字符串、记忆按钮 26px 与全站 30px 不齐。
  - **C++ 与几何细节坑（编译器帮你把关才没出运行时问题）**：① 景使用的 `libliui::core::Rect` **只有 `x/y/width/height`，没有 `.right` 成员**（`r.x + r.width`）；② 公共 `BadgeDesc.label` 是 **`std::string_view`**（跟 `DocumentRun.text` 一样），赋 `"exit " + std::to_string(...)` 这类临时字符串会产生 `-Wdangling-assignment-gsl` 警告并悬垂崩溃——必须用块作用域内存活的 `std::string label_s` 变量承接后 `bd.label = label_s`；③ 在 `app_ui_common.cpp` 加文件级静态 hint 变量时注意声明顺序（`operations_panel_rect` 在 592 行、`archive_panel_rect` 在 623 行，变量要放它们两者之前），并用 `set_list_dialog_row_hints` 在 `refresh_*_snapshot()` 末尾同步以保证 `sync_world` 读 `*_panel_rect()` 与 draw 一致；④ 用 `indexOf('\n}\n')` 匹配 `app_panels.cpp` 的函数结尾会失败（**该文件函数体内大括号缩进为 4 空格 `    }` 不顶格**，顶格 `}` 是别的函数），差点截坏中间函数——用 `git checkout` 恢复单文件后用完整内部语句锚点替换，绝不用脆弱的闭合括号位置猜测。
  - **测试与数据源技巧**：`jing.jobs` invoke 在 `jobs_row_count()==0` 时返回 `INVALID_STATE`；`backup_jobs_snapshot_` 直接来自 `session_store->recent_jobs(40)`（即 SQLite `jobs` 表），**预造任务中心行直接 INSERT `jobs` 表最快，但景启动时会把非本 boot 的 `running`/`queued` 记录标记为 `failed: interrupted by process restart`（安全恢复机制）——要拍「运行中 + 取消按钮」必须在景启动后再 UPDATE `jobs` 表状态并触发 `refresh_jobs_snapshot`**。World `jing.jobs.row.N` 的 `value`（含「已结束」）与顶栏计数 `value`（如 `1/1`）有 `test_jing_jobs.py` 断言，本轮保持完全不变。
  - **第 31 批验证**：增量编译零新增警告（`NO_NEW_WARNINGS`），重链 `libliui_jing`，`jing.markdown` CTest Passed；虚拟 KWin 实拍确认归档/账本紧凑外框、有/无重放按钮行空间自适应、记忆统一 28px 按钮与青瓷勾、任务中心运行中 Badge 与取消按钮间距 10px 无重叠且深色可读；6 项 Python 定点脚本（jobs、agency(PNG)、contract、render、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 30 批调研与踩坑（提问卡键盘/鼠标双层焦点模型）**：
  - 前人经验来源：① `agent-clarifier`《learnings》（`https://github.com/Marigameo/agent-clarifier/blob/main/process/00-research/learnings.md`）对 Claude `AskUserQuestion` 卡片的源码/截图拆解：Numbered options（数字即快捷键）、**Active row = Filled background + → arrow（明示 Enter 将选中哪一行）**、Hint bar 写 `↑↓ to navigate · Enter to select · Esc to skip`、自由文本作为 escape hatch 包含在上下导航内。② `agentes-chat` ADR 0124 Choice cards（`https://github.com/agentes-chat/agentes-chat/blob/795687a823b41c56f247069586cede2a4abda4a5/docs/adr/0124-choice-cards.md`）Keyboard 契约：数字键选对应项（1~9），↑↓ 在行（含最后一行自由回答）间移动，Enter/Space 选中当前聚焦行。
  - **提问卡两个已实测确认的真实交互 Bug（本轮根治）**：① 键盘 `handle_key` 中 `if (pending_question_->allow_free_text && question_edit_)` 分支在最前，任何按键交给 `question_edit_->handle_key` 后无条件 `return`——导致后面的 `XKB_KEY_1..9` 数字选择分支**在自由文本卡中完全不可达**，而底栏却画着「数字键选择 · Enter 提交 · Esc 跳过」假提示（虚拟 KWin 实测按 `1` 后 `question` 仍 open）；② 鼠标 `press` 分支只判选项/skip/submit 三个矩形后**无条件 `return`**，点击 `question_text_rect` 内部完全不改变 `question_edit_` 选区（实测设文本后点左侧 caret 不动）。
  - **修复架构（`question_focus_index_` 单状态收口）**：`-1`=输入框聚焦，`>=0`=选项索引；打开新卡时 `allow_free_text ? -1 : 0`（保住自由文本卡默认即可打字 + 纯选项卡默认 Enter 选第 0 项）。鼠标点击输入框/World `focus`/`set_text` `jing.question.text` 置 `-1`；输入框聚焦按 `↑`/`Shift+Tab` 进入最后选项；选项聚焦按 `↓` 到底进输入框，`Enter`/`Space` 选择，`1..9` 直选，敲普通字符自动切回 `-1` 并交文本框输入（type-to-input）。**光标点击定位不要用 `frame_core_canvas_` 测宽**——`frame_core_canvas_` 只在绘制帧内非空，鼠标回调里是 `nullptr` 会走 fallback 返回文本末尾（第一次实现就踩了这个坑导致 caret 仍返回 30）！正确做法是复用 `input_text_layout()` 的持久 `TextLayout` 引擎 `layout->position_at(*question_edit_, TextRole::label, inner_w, local_x, local_y)`，字节偏移精确到 3 字节（1 汉字）。
  - **测试与工具调用坑（务必牢记）**：① 景的 `ask_user_question` 工具参数是**扁平** `{header, question, options:[{label,description}], allow_free_text}`，不是 Claude SDK 的 `{questions:[...]}`（传错会被工具返回「需要字符串参数 question 和 options 数组」让假模型疯狂重试刷屏）；② 景发给模型的 OpenAI `messages` 末尾会追加 `role:'system'` 动态状态消息，且历史一直带旧 `role:'tool'`——mock server 判断「是否刚收到新工具回答」**既不能用 `any(role=='tool')`（永远 True）也不能用 `messages[-1].role == 'tool'`（末尾是 system 永远 False）**，正确做法是记录上次见过的 `role=='tool'` 消息总条数 `seen_tool_count`，`len(all_tools) > seen_tool_count` 即为新回答并切片取增量！③ `input.inject` 的 `{'type':'key','key':'1'}` 只注入 keysym，`event.text` 为空，不会作为字符插进文本框（测字符插入用 `set_text` 或 `type:'text'` 支持方式）；④ 脚本 assert 失败退出会跳过 `p.terminate()` 留下孤儿景进程，测试 wrapper 脚本末尾务必加兜底 kill（按 `--agency /tmp/<专属前缀>` 精确匹配，绝不误杀其它 rpc headless 进程）。
  - **第 30 批验证**：增量编译重链 `libliui_jing`，`jing.markdown` CTest Passed；虚拟 KWin 假模型实测：点击输入框左侧 caret 从 30 变 3、按 `↑` 切入选项 Active row 后按 `1` 假模型收到 `扁平细边框`、纯选项卡按 `2` 收到 `轻量双层柔和阴影`、深色 Active row 序号 `on_accent` 反色且输入框焦点环/光标隐藏；6 项 Python 定点脚本（ask、agency(PNG)、contract、render、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 29 批调研与踩坑（审批辅助按钮 World 同源、自适应展开高度与过程分层）**：
  - 前人经验来源：Nomi《Agent 对话交互微细节研究：消息解剖 / 状态机 / 确认 / 错误 / 追问》（`https://github.com/aqm857886159/Nomi/blob/main/docs/research/2026-09-09-agent-chat-interaction-detail-study.md`，OpenChatCut 源码直读）：确认卡四键「Allow（本次）/ Allow all…（卡面写明范围）/ Deny / 调整」、快捷键与作用域标签明确、工具结果行标签与摘要分离；此前已读 Lody《An expanded tool step is one sheet》（分区纸面、输出保留上下文与截断提示）。
  - **审批卡「展开全部 / 复制命令」曾只画屏不进 World（第 19 批遗漏）**：当时 `draw_tracked_button(canvas, approval_expand_rect(), eb)` 漏传第 4 参 `action_node`，World 树里只有 `.remember/.allow_turn/.allow/.deny`，辅助功能无法找到展开/复制按钮。本轮补齐三处同源：`app_world_projection.cpp` 的 `add_approval_button` 增加 `jing.approval.expand`（name 随态在 `展开全部`/`收起` 切换）和 `jing.approval.copy`（bounds 用纯函数矩形），`world_action`（`node_view` 分支）加 `expand`/`copy` invoke（复制时 `status="已复制完整命令"` 与鼠标一致，`return finish()` 自带 request_frame+sync_world）；绘制端 `draw_tracked_button` 传上对应 `action_node`。**注意 `set_approval_expanded` / `approval_expanded_state` 是 `app_ui_common.cpp` 的自由函数（不是 `App` 成员，在 `app_world_projection.cpp` 里直接调用不加 `app->`）**。
  - **「展开全部」短命令大片空白修复（纯函数高度读取前备好偏好值）**：原 `approval_panel_rect()` 展开态硬取 `min(476, avail_h)`，4 行命令展开后底部空 250px 灰底。现加文件内静态 `g_approval_expand_pref_h`（默认 476）和 `set_approval_expand_pref_height(h)`（在 `app_ui_common.hpp` 声明，非公共 include/），`App::draw` 的 `if (approval_command_)` 块内**先**用 `measure_document(canvas, doc_d, text_w)` 测出完整命令在 `w_est - 64` 宽度下的真实折行高 `m->height`，换算 `need_h = m->height + 188`（68 顶栏 + 16 上下留白 + 24 余量 + 72 底栏）写入偏好，**再**调 `approval_panel_rect()` 取高度（`min(cap_h, max(232, pref_h))`）——保证同帧 draw、点击命中 `approval_*_rect()` 读到的 `y` 坐标一致。实测短命令展开高度 253.4px 紧凑贴合，底栏按钮原位不动。
  - **过程卡 `[工具]`/`[结果]` 保留字面的分层与抗锯齿误读提醒**：`test_jing_render.py:283` 断言 World `jing.message.*`（`name` 以 `思考过程` 开头）的 **`value` 字段**含 `[工具]`/`[结果]`，渲染 runs 拆分本就不影响它，但仍保持两 run 拼接字节与原行完全一致（`line.substr(tag.size())` 自带前导空格）更稳妥。另外排查时又一次因 11px 小字抗锯齿把青瓷 `accent` 浅色笔画误认成灰字——PIL 采样确认像素 `(79,138,132)` 本来就是 accent，**凡怀疑颜色没生效先采像素 RGB 算 G-R 差值，别凭肉眼猜**。
  - **第 29 批验证**：增量重链 `libliui_jing` 零错误，`jing.markdown` CTest Passed；虚拟 KWin 假模型审批卡实测 World invoke `expand`（高度变化、name 变收起）与 `copy`（status 与 Toast 出现）通过，过程分层与深浅审批卡实拍通过；6 项 Python 定点脚本（render、agency(PNG)、contract、jobs、smoke、atspi）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 28 批调研与踩坑（非胶囊控件圆角收口与分段控件同心圆角）**：
  - 前人经验来源：① DSH《unified corner-radius standard》（`https://github.com/deepseek-ai/deepseek-harness/blob/main/docs/ui-radius.md`）：按组件角色定圆角，普通控件保持 token 圆角，**保留刻意胶囊（status dot、pill、full-round track）但『Do not turn every button into a capsule just because its height is small』**；同心内嵌规则 `Inner R = max(0, outer R - inset)`（其 Shared SegmentedControl 正是外 R、4px inset、内 R-4）。② hds PR #1470《SegmentedControl: selected pill concentric with the rail》（`https://github.com/hirobius/hds/pull/1470`）：选中滑块与外轨道必须同心（例：外 12px、inset 5px → 内 7px），不能内外各自写死或各自取 min(h/2,…)。③ astryx PR #725：Radius 应为外圆角减 padding 的动态计算值。
  - **第 27 批遗留 `radius*2` 清单的本轮收口结论**：`toast.cpp`、`tooltip.cpp`、`text_area.cpp` 的 `rounded_radius` 全部改为 `min(height*0.5f, max(0, radius))`（景 theme radius=8 → 8px 微圆角）；`text_area.cpp` 同样删掉内层 `stroke(accent)` 只留末尾 `draw_focus_ring`（它也有与 `text_field` 相同的内外双环）；`segmented.cpp` 外轨道 `rounded_radius` 改 8px，**内滑块 thumb 单独算 `thumb_radius = max(0, min(thumb_h/2, background_radius - 3.0f))`（inset=3px 由 `thumb={x+3,y+3,w-6,h-6}` 硬编码而来，改 inset 时两处必须同步！）**。保留不动的刻意胶囊：`slider`（细长轨道）、`chip`（Chip 胶囊）。`checkbox.cpp` 仍是 `radius*2`（复选框方框 16px 圆角），景自绘设置开关未走它，后续若用到需单独评估（建议 R4~R6）。
  - **切片替换教训（第二次踩）**：在 `text_area.cpp` 用 `s.index('    if (focused && !disabled) {')` 找内层描边，结果匹配到了文件中靠前的**另一个** `if (focused && !disabled)` 块把函数截坏（靠严格编译 `|| { tail log; exit 1; }` 当场拦下，测试零假阳性）。铁律：**任何切片替换必须用带紧随内部语句的完整多行块并断言 `count==1`，或先 `assert '{'} 计数相等`**。
  - **第 28 批验证**：`liblibliui_ui.so` 与测试目标全部重链，4 项离线 CTest（`ui.canvas_c`、`ui.document_flow`、`ui.core_state`、`jing.markdown`）Passed；虚拟 KWin 3 倍放大实拍确认分段控件外 8 内 5 同心、Toast 白卡 8px、Tooltip 深牌 8px 均生效；虚拟 KWin 下 `ui.button_wayland`（`CTEST_RESULT rc=0`）与 6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、atspi、process_fold）全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 27 批调研与踩坑（终端 stderr 证据链、窄栏省略、text_field 药丸与双环根治）**：
  - 前人经验来源：① Lody《An expanded tool step is one sheet》（`https://github.com/LodyAI/Lody/blob/a8f89bc7a2fe12c5322d2787f524e90201a37b17/.agents/notes/implemented/feature/2026-09-26-tool-step-detail-sheet.md`）：输出只展示尾部预览时必须给出前文被截断的提示（a caption when earlier output was cut）；非零退出码 `Exit N` 是卡上唯一值得用红色的信号（支持景 `exit 0` 用 neutral、非零用 danger，比 compozy 全绿 success pill 更克制）。② compozy《Integrated terminal design notes》（`https://github.com/compozy/compozy/blob/06c329851a7f1e9881f1a3a56b0bd2a66ae8873f/docs/design/opendesign/_done/integrated-terminal/DESIGN-NOTES.md`）：省略截断须在表面明示 trim caveat；不要给普通流输出过度上色。
  - **公共 `radius*2` 药丸陷阱全库分布**：`src/ui/public/` 下 `slider`、`chip`（本就胶囊语义，保留）以及 `text_field`、`text_area`、`checkbox`、`segmented`、`tooltip`、`toast` 的 `rounded_radius` 都写了 `std::min(height*0.5f, radius*2.0f)`——`theme.radius=8` 时产生 16px 半圆药丸！第 27 批先把与本批及全局输入框直接相关的 **`text_field.cpp`** 改为 `min(h/2, radius)`（8px 微圆角），其余 `text_area`/`segmented`/`toast`/`tooltip` 是否统一留待后续专项评估（注意别误改 `slider`/`chip`）。
  - **输入框「双青环夹 1px 白缝」根因（读文件务必读到最后）**：`text_field.cpp` 第 190 行在 `focused` 时画一道 1px `accent` 内描边，文件末尾（约 308 行）又调 `libliui_ui_canvas_draw_focus_ring` 画外扩焦点环——两个青环曲率不同（一个 `radius*2` 一个同心 `radius+offset`）中间夹白缝。删掉内层 `stroke(accent)` 只留末尾公共焦点环后，所有输入框（重命名、终端、host、Kimi）聚焦只剩一圈贴合的 8px 系同心环（PIL 水平线扫描验证单点 `[401]`）。**教训：sed 分段读源码漏读文件最后 10 行导致多查了好几轮，定位函数必须读到闭合 `}`。**
  - **终端卡 stderr 证据链与窄栏省略**：`build_terminal_groups` 原只取 `sh->stdout_text` 填 `g.output`，导致 GCC 报错（全在 stderr）显示「(无标准输出)」。现 `g.output` 为空时合并 stdout+stderr，非空但缺本次 stderr 时去重追加。超宽 mono 行从「右端一刀切」（切掉 `PASSED`/`error:`）改为 **26% 短前缀 + `…` + 剩余像素全部给 tail**（先精确量 head 实际像素宽再扣减，零头全给 tail），既保留路径上下文又完整露出 `PASSED [ 84% ]` / `-Werror=return-type`。超出 3 行时右上角画 `省略前 N 行`（`ThemeColor::faint`）并从首行 `max_w` 中扣掉提示宽+10px 防重叠，卡片高度与 World bounds 零变动。
  - **stderr ≠ error 标签分级**：`stderr` 通道承载编译 warning、git 进度、curl 进度条，一律红标签制造焦虑。`stderr_label_tone(text)`（`app_ui_common.cpp` 内部匿名空间）仅匹配 `error:`/`error[`/`fatal`/`FAILED`/`Traceback (most recent call last)`/`panic:` 时返回 `danger`，否则返回 `text_dim`，同时应用于实时流 stderr 标签与中栏 shell 展开卡 stderr 标签。
  - **第 27 批验证**：`liblibliui_ui.so` 及测试目标全部重链，4 项离线 CTest（`ui.canvas_c`、`ui.document_flow`、`ui.core_state`、`jing.markdown`）Passed；虚拟 KWin 实拍确认 stderr 报错可见、省略提示无重叠、单环 8px 输入框与 warning/error 标签灰红区分；虚拟 KWin 下 `ui.button_wayland`、`ui.canvas_c`、`ui.core_state` CTest 全部 Passed（rc=0），6 项 Python 定点脚本（host_add、contract、agency(PNG)、render、atspi、session_delete）全部 rc=0 零 SKIP。
- **UI 精致化长期目标第 26 批调研与踩坑（Composer 多行滚轮解耦与细滚动条）**：
  - 前人经验来源：trick77/loom PR #155《feat(ui): auto-grow composer with capped height and scrollbar》（自动增高的输入框必须有最大高度上限，且超过上限后必须配可感知、可操作的纵向滚动条，否则用户失去长文本位置感）；桌面文本编辑器通用交互规范（VS Code / Chrome textarea / macOS NSTextView）：鼠标滚轮只滚动视口**不移动光标**，因此滚轮翻阅时必须临时挂起「保持光标可见（caret follow）」，直到下一次键盘光标移动、文本编辑或鼠标点选光标才恢复 caret follow。
  - **修复的真实交互 Bug（Before 实拍 sha256 完全相同、像素差=0 铁证）**：景 Composer `composer_max_lines=8`，20 行文本时原 `draw_input_editor` 每帧 `if (input_focused_)` 把 `input_scroll_line_` 强制拉回 `caret_line` 可见范围，而滚轮 handler 只改 `input_scroll_line_` 不改这个状态——导致**只要光标不在滚动目标视野内，鼠标滚轮怎么滚都被瞬间吸回光标行（完全失效）**，且原编辑器没有任何滚动条绘制。修法：新增私有成员 `input_wheel_detached_` 与 `input_max_scroll_line_`（绘制时顺手记录 `max_scroll` 供滚轮零测量开销收敛上下限），滚轮步进从 ±1 行改为标准 3 行并在聚焦时置 `input_wheel_detached_=true`；所有光标/编辑入口（`input_set_cursor`、`input_insert_text`、`input_insert_key_text`、`input_delete_*`、`input_undo/redo`、`input_select_*`、点击定位与文本拖选、`input_clear_state`、`set_input_focus(false)`）统一重置 `input_wheel_detached_=false` 恢复跟随。
  - **细滚动条不改折行宽铁律**：滚动条绝不能画进 `inner_width`（否则滚动条出现/消失会改变 `layout->measure` 折行宽度导致行数与光标抖动）。景文本右界在 `field.right - 14`，4px 滑块轨道放在 `field.right - 11`（留 3px 净距），命中热区 16px（`input_scrollbar_track_rect` / `input_scrollbar_hit_rect` 放 `app_ui_common` 纯函数保证绘制/命中同源）。滑块颜色用 `elevated` 与 `text_dim` 按 0.30/0.48（激活/拖拽态）CPU 预混成 `a=1.0` 不透明色（避免低 alpha 离屏累加），深浅双主题自适应。
  - **测试断言踩坑**：不要拿「每行后缀 95% 相同的多行测试文本」做滚动前后的全图 `pixel diff > 5000` 断言——滚 12 行后 90% 汉字像素位置完全重合，实测 diff 只有 688（只有序号数字变化），会误判「没滚动」！应断言**滚动条滑块像素包围盒中心位置**（`thumb_span`），既与文案内容无关又能量化精确到 0.5px（本轮实测滚轮 2 格后滑块中心 591.0 vs 理论 591.43）。注意 `jing.wish` 就是输入框 World 节点（支持 `focus` / `set_text` / `set_text_selection(caret,anchor)`），`input.inject` 文本注入不是 `type:'text'` 而是键盘 key/IME 或 `set_text`，滚轮注入格式为 `{'type':'pointer','phase':'scroll','x':..,'y':..,'scroll_y':±120.0}`（正数往下看）。
  - **第 26 批验证**：增量编译重链 `libliui_jing` 零新警告，`include/` 零改动，`jing.markdown` CTest Passed；虚拟 KWin 滑块位置断言（顶部→4格到底→2格到正中→点击拖拽上移→按 Down 恢复 caret 跟随回顶）全过并拍深浅主题实拍；6 项 Python 定点脚本（contract、agency(PNG)、render、smoke、atspi、process_fold）在虚拟 KWin 下全部 rc=0 零 SKIP。
- **上下文压缩缓存经济性与裁剪游标持久化改进（第 63 批 · 非 UI 后端批次；用户明确「本地硬件开销不用管、优先利用本地计算」，只算模型 token 账单，授权删库与真实 API 测试）**：
  - **核心公式与结论**：DeepSeek 输入成本（折全价未命中等价）∝ `0.1·P(总prompt) + 0.9·M(未命中)`（命中约为 1 折价）。缓存命中率高不等于省钱——压缩的一次性代价主要是压后新前缀 `P'` 第一次全量 miss 重建缓存，收益是每轮少付 `0.1·(P−P')` 重读底数。旧默认 80% 触发→压到 60% 窗口（只削 20% 底数）回本需约 35–40 轮；改为 **65% 触发→25% 目标**（回本缩到约 8–10 轮，且距下次触发有 40% 窗口缓冲更不连压），不建议压到极端 5%（模型丢上下文重复查文件反而费 token）。
  - **第 1 档零副作用修正**：① `history_message_bytes`/`history_bytes_` 改为 `model_visible_message_bytes`（剔除 `reasoning_content` 字节；服务端实测不计它 token，发送仍原样带），消除长思考链撑爆字节预算的假超预算；② 裁剪省略提示挪到 `trailing_messages` **之后**（请求尾部），不再插在头部 system 与历史之间（旧位置一旦出现/消失就截断整段前缀缓存）；③ `context_prefix_start` 与 `context_bytes_per_token` 存 `session_settings` 新列（含 PRAGMA 迁移），在 GUI（`app_window_core.cpp` usage/compaction 事件）和 RPC（`main.cpp` event）四处落库，经 `Agent::restore_context_window_cursor` 在 `App::apply_session_settings` / RPC 启动恢复（越界归 0、tool 起点回退到配对 assistant `tool_calls`）；`set_history` 在前 `start+1` 条未变时保留游标；④ `summary_payload_cap` 在 `context_byte_budget==0` 默认模式改为窗口安全容量（扣 `summary_max_tokens + 24576` 后 × bpt × 0.9），显式 `context_byte_budget>0` 保持 `max(64K, budget/2)` 兼容老的小预算分块测试；摘要两条 prompt 末尾加 2000 字篇幅目标。
  - **意外抓到并修复的连环二次压缩 Bug**：`rebuild_messages` 内 `context_truncated` 触发的 `compact_context` 成功后原先没清 `last_prompt_tokens_`（只有 token 阈值分支清了），导致压缩后下一步循环拿残留旧 `prompt_tokens` 又压一遍；现已补 `last_prompt_tokens_ = 0;` 并用单测锁死「一次触发只压一次」。
  - **测试夹具教训**：用假模型测「单次摘要容量」时，若压缩后假模型返回的 `usage.prompt_tokens` 仍写死高于阈值（如 70000 > 65%），代码会按设计在下一步再触发 token 阈值压缩（不是代码 bug，是假 usage 违背压缩后占用变小的物理事实）——模拟 usage 必须反映压缩后的真实上下文规模。
  - **命名与接线坑**：`agent.hpp` 新增公有 getter `context_bytes_per_token()` 会与 `agent.cpp` 匿名 namespace 常量 `context_bytes_per_token = 3` 冲突（类作用域优先遮蔽外部常量），常量需改名 `default_context_bytes_per_token`；`session_store.cpp` 的 `Statement` 没有 `bind_double`，用 `sqlite3_bind_double(statement.get(), idx, val)`。`main.cpp` 分 `main()`（GUI/`--agency`，走 `App::apply_session_settings`）与 `run_rpc_mode`（独立 `agent` 与 `apply_session_settings` lambda）两套 agent 生命周期，加持久化字段时两边都要接。
  - **env 旋钮**：`JING_COMPACTION_THRESHOLD_PERCENT`（5–95，默认 65）、`JING_COMPACTION_TARGET_PERCENT`（1–90 且须 < 阈值，默认 25，违反则 main 报错退出 2）、`JING_COMPACTION_KEEP_RECENT_BYTES`（0–100000000）、`JING_COMPACTION_ENABLED`（0/false/off 关，1/true/on 开）、`JING_CONTEXT_BYTE_BUDGET`（0–200000000）。`JING_CONTEXT_WINDOW_TOKENS` 故意没加（`context_window_provider` 会覆盖 `context_window_tokens`），测试触发压缩用 `JING_CONTEXT_BYTE_BUDGET` + `JING_COMPACTION_KEEP_RECENT_BYTES` 最稳。
  - **重大附带发现：RPC 路径 `session_state.history` 被空数组覆盖（已修复）**：`SessionStore::history_` 从不随 `append()` 更新，只有 `set_agent_history()` 才写。GUI 靠 `App::persist_agent_history()` 同步，而 `main.cpp` 的 `run_rpc_mode`（`--mode rpc` 与 `--mode rpc --serve` 共用）原来零调用 `set_agent_history`，`turn_finished` 直接 `save_agent_history()` 把 `[]` 写库（`history_version` 照样递增）！后果：RPC 重启后模型历史全丢、`history` 无 assistant 导致 `want_native_title` 重新为 true 把标题刷成下一句用户短输入（实测 `景自我介绍` 被改成 `收到`）。修复：`turn_finished`、`turn_cancelled`、`compact` 命令、`stop_worker` 四处先 `set_agent_history(agent->history())` 再 `save_agent_history()`。回归断言挂在 `tests/jing/test_jing_rpc_headless.py`（无头 `--mode rpc --serve --headless`，自带假模型，直接裸跑无需虚拟 KWin；ctypes 解压 zstd blob 验证含 assistant 消息）。
- **DeepSeek token 统计排查与互斥口径精修（第 62 批 · 非 UI 批次，后端/可观测性专项；用户授权真实 API 与清空旧库重测）**：
  - 参考来源：① 本地 DSH 源码 `/home/wrz/Src/dsh-zhcn/src/deepseek-harness-master/packages/llm/llm/src/types.ts:187`（`TokenUsage` 定义注释）：`Counts are DISJOINT: inputTokens is uncached input only; cached input is reported separately as cacheReadTokens/cacheWriteTokens ... Adapters whose providers fold cache hits into a total prompt count (DeepSeek's prompt_tokens) subtract them out.` ② DSH `llm-deepseek` 主适配（`packages/llm/llm-deepseek/src/adapter.ts`）走 Anthropic 兼容 **Messages API（`/messages`）**，`input_tokens` 天然不含 `cache_read_input_tokens`；景走 **OpenAI `/chat/completions`**，`prompt_tokens = hit + miss` 包含命中——两套协议字段含义不同是口径误读的根源。
  - 真实 API 实测结论（账号 token 走 `x-dsh-auth-token` 头 + `x-client-version: 0.3.0-rc.2`，endpoint `https://api.deepseek.com/chat/completions`；`deepseek-account.json` 存于 state 目录）：① 返回 usage 同时含 `prompt_tokens`、`prompt_cache_hit_tokens`、`prompt_cache_miss_tokens`、`prompt_tokens_details.cached_tokens`、`completion_tokens_details.reasoning_tokens`；`prompt_tokens == hit + miss`、`total_tokens == prompt + completion`、**`completion_tokens` 已含 `reasoning_tokens`**；流式（`stream_options.include_usage=true`）与非流式 usage 字段完全一致。② **缓存以 64 tokens 为最小块**：31 tokens 的短 prompt 连发两次 hit 都是 0（不足一块不缓存）；25,563 token 的请求第二次 hit=25,344（64×396 整除，99.14%）。③ **主请求里删掉全部历史 `reasoning_content` 后 `prompt_tokens` 完全不变（25,563）且缓存命中不变**——服务端主请求不计历史 reasoning token（景每轮仍全量上传它仅耗上行带宽，保留是为了多轮契约兼容不报错）。④ `title.enabled=true` 是 HTTP body 顶层参数不影响前缀缓存。⑤ 只要从第 N 块往后序列变化（如窗口起点挪动一组消息），DeepSeek 只命中前 N 块、后面全 miss。
  - 用户 16:44 缓存命中率孤立掉到 0%（命中 2.6K/311.2K）的真实根因（已用分块大小与时间线铁证闭环）：16:38 改的 bash 优先把 `environment_text()` 中第 7 行 `shell:` 从 `/usr/bin/fish` 改为 `/usr/bin/bash`；`build_system_prompt` 把 `environment` 拼在长 system prompt **最末尾**，固定 prompt + `environment` 前 6 行长度恰好在 `shell:` 前凑满第 40/41 个 64-token 块（2560/2624，显示 `2.6K`），16:43 重启新二进制后 `shell:` 起断链 → 只命中前 2.6K（0.84% 显示 0%）；后续同版本重启前缀不变故恢复 98%。教训：改 `environment_text()` / system prompt 内任何字段都是一次全局前缀缓存失效点，非必要不要在头部放易变环境字段。
  - 官方上下文窗口核实更正：`deepseek-flash` / `deepseek-v4-pro` 官方 `/models` 返回与 DSH `llm-deepseek/src/models.ts` 的 `OFFICIAL_CONTEXT_WINDOW` 都是 **`1_048_576`**（`defaults.ts` 的 `1_000_000` 只是通用 fallback）——景的 `1048576` 是对的不要改。模型目录缓存里还有官方能力字段 `system_prompt_update: "in-history"`、`tool_update: "addition-only"`（deepseek-flash 支持历史内 system 更新与工具追加）。
  - 修复落点：UI 回合统计未命中输入优先取 `turn_cache_miss_tokens_`（受 `turn_cache_miss_reported_` 控制）并 clamp 到 `turn_prompt_tokens_` 内，未上报 miss 时回退 `max(0, turn_prompt_tokens_ - turn_cached_tokens_)`；百分比用 `(hit*1000 + denom/2)/denom` 算千分比再拆整数与小数位显示 1 位小数。同步更新了 `tests/jing/test_jing_render.py` 的回合统计断言（要求 `未命中输入 500` 与 `缓存命中 1.5K (75.0%)` 且不含 ` · 输入 `）。`main.cpp` 单实例 `native_title` 回调改用带锁的固定 `session_id` 结构并在 `apply_session_settings` 中同步更新，消除动态读 `store.current_id()` 的写错会话竞态。
  - 验证：假模型 8 项定点（render、observability、contract、smoke、jobs、process_fold、agency(PNG)、atspi）全 `rc=0` 零 SKIP；CTest `jing.agent`、`jing.markdown` Passed；旧测试库归档后全新库连真实 DeepSeek API 从头 4 轮断言 `exit=0`（冷首轮未命中 13.4K/命中 0，重启工具轮未命中 540/命中 26.6K (98.0%) 重算 98.01%，再重启 hi 未命中 244/命中 13.4K (98.2%) 重算 98.21%，标题归属与落库全部正确）。
- **UI 精致化长期目标第 25 批调研与踩坑（焦点环同心圆角、删除确认安全焦点、原地复制反馈）**：
  - 前人经验来源：① WordPress Gutenberg《Copy to Clipboard》（`https://github.com/wordpress/gutenberg/blob/trunk/storybook/stories/design-system/patterns/copy-to-clipboard.mdx`）与 Daintree #802：留在原地的按钮可直接在按钮自身确认复制，右下角 Toast 与点击位置存在空间脱节；菜单关闭场景保留 snackbar/Toast 作辅助确认。② Carbon Design System Modal/Dialogs 指南与 WAI-ARIA Modal Dialog Pattern（`https://www.carbondesignsystem.com/building-blocks/core/components/modal/guidelines`）：破坏性确认初始焦点应放在「取消」等非破坏按钮上，Enter 激活当前焦点控件而非固定执行主操作。③ Nested Radius Rule（同心圆角规则）：外圆角 = 内圆角 + 间距偏移（offset），而不是内圆角的固定倍数。
  - **焦点环「药丸形」真凶不在 button.cpp**：`draw_dialog` 对空 label 正确返回宽度 0 不会画底层按钮，`button.cpp` 圆角也是 `min(h/2, theme.radius)` 正常 8px；真正画成大胶囊的是 `src/ui/public/canvas.cpp` 的 `libliui_ui_canvas_draw_focus_ring` 里 `control_radius = min(h/2, radius*2.0f)`——`radius=8` 被放大成 `16px` 半圆角环套在 8px 按钮外。改为 `radius + ring_offset`（8+2=10px）后焦点环与按钮外轮廓严格平行。以后遇到按钮外出现「多一圈药丸」先查焦点环绘制器与 PIL 量红底像素包围盒（红底 104×32 正常即说明是外环问题）。
  - **确认框键盘安全（务必保持）**：原 `handle_active_confirm_key` 中 `Return` 无条件调 `confirm_active_confirm_dialog()`，用户 Tab 到「取消」再按 Enter 也会执行删除！现默认焦点 `confirm_dialog_focus=1`（取消，`focused_control_id` 同步为 `.cancel` 节点 ID），`Left`/`Right`/`Tab` 切换焦点并同步 `focused_control_id`，`Return`/`KP_Enter` 与 `space` 共用按焦点分发（1 关取消、0 确认），`Esc` 取消。World `jing.session_delete_confirm.cancel/.ok` 不变，测试全走 invoke 不受影响。
  - **原地复制反馈的缓存与单槽设计（防串扰防不恢复）**：不能直接在绘制时判断瞬时状态（`polish_entry_code_headers` 只在文档缓存重建时跑）。正确做法：单槽全局 `g_copy_feedback_token`（值如 `code:<entry_id>:jing-copy-code:N` 或 `entry:<entry_id>`）+ `steady_clock` 1.8s 到期时间，在 `document_for_slot` 的 `signature` 里混入 `active_copy_feedback_token()`（未到期返回 token 串，到期返回空串——切不同代码块、到期恢复都会改变签名精确触发对应缓存重建）；主 `draw` 里 `if (is_any_copy_feedback_active()) request_frame();` 保证到期瞬间自动重绘。run 文本用字符串字面量（`"  ·  已复制"` / `"已复制"`）赋 `string_view` 无悬垂。`status`（「已复制代码」）与 Toast 原样保留守测试契约。
  - **第 25 批验证**：`libliui_ui`/`libliui_jing` 及测试目标重链，4 项 CTest（`ui.canvas_c`、`ui.document_flow`、`ui.core_state`、`jing.markdown`）真 Passed；虚拟 KWin 实拍与行为断言确认默认 Enter 保留会话、Right+Enter 删除目标会话、代码块与消息底部「复制」点击后原地变青瓷「已复制」并于 1.8s 后自动恢复；6 项 Python 定点脚本（session_delete、recovery、host_add、contract、render、agency(PNG)）在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景一体式 Markdown 代码块圆角拼接与头栏分隔精修（2027-01-01，UI 精致化长期目标第 24 批）：
  - **前人经验来源（动手前调研）**：Streamdown 代码块样式指南与 Corner Radius Rules（Nested Radius Rule：嵌套元素圆角需满足 外圆角 = 内圆角 + Padding，分块拼接忌各自独立圆角）及 omnigent/hermes 等代码块卡设计讨论——对应景第 8 批 `polish_entry_code_headers` 把头栏也设为 `CODE` 样式并设 `spacing_after=0` 后，在 `document.cpp` 里上下两个独立 `CODE` 块各自画 6px 圆角矩形 + 一圈 1px `line` 细边，导致 2 倍放大实拍可见**接缝两侧各鼓出一个半圆「耳朵」缺口、中间叠两条细线**，头栏与代码体不像一张卡。
  - **无缝一体卡实现（零测量改动、零 ABI 新增）**：`document.cpp` 的绘制循环中识别「连续紧贴的普通 CODE 块链」（相邻两块 `spacing_after==0` 且下一块 `spacing_before==0`）：链起点一次性计算链总高（含链内各块实测文字高，仅用于绘制外框高度）并用 `fill_rect` + `stroke_rect` 画**一张 8px 圆角、1px `line` 细边的外卡**（`document_code_radius` 由 6 提为景统一的 8px 微圆角）；链内各块（`prev_joined=true`）**跳过重复画背景和描边只画文字**——文字 `box_top` 坐标与 `measure` 代码完全不动，`test_document` 宽高断言零影响、非链式独立代码块照常画各自圆角卡（7 批 shell 输出单段 CODE 卡无链式邻居也不受影响）。
  - **头栏「语言 · 复制」分隔**：景 `jing_markdown_options` 的 `code_copy_label` 从 `复制代码` 精简为 `复制`（grep 确认 tests 对 `复制代码` 文案零断言）；`polish_entry_code_headers` 把 copy run 的 `text` 规范为**静态字符串字面量** `"  ·  复制"` 或 `"复制"`（`string_view` 指静态字面量永不悬垂，避开给 `string_view` 赋局部临时 `std::string` 的坑），与全站 `复制 · 导出` 中点分隔风格统一。
  - **重大 shell 与切片排错铁律（本轮真踩到假 Passed！）**：
    1. **严禁裸跑 `cmake --build ... | grep ... && ctest ...` 不带 `pipefail`**：编译失败时 `grep` 因匹配到 `error:` 行退出码为 0，导致 `&& ctest` **用旧二进制跑出「100% tests passed」假象**！正确做法：`set -e` 或 `cmake --build ... > build.log 2>&1 || { tail -45 build.log; exit 1; }`，并显式构建测试 target（`libliui_ui_canvas_test libliui_jing_markdown_test`）确认日志里真的 `Linking` 了它们。
    2. **切片替换 `src/ui/public/document.cpp` 时用 `s.index('if (... BLOCK_CODE ...) {')` 匹配到了 `measure` 循环里的同名 if 而非绘制循环**，把测量代码截坏；定位绘制循环必须用带紧随内部语句的完整上下文锚点（如 `if ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_CODE) != 0) {\n                libliui_color fill{};`），保留 `} else if` 自带的闭合括号并写盘前断言全文件 `{` 与 `}` 数量相等；调用内部函数先查签名（如 `block_inset` 要 `BlockStyle` 用现成 `block_style(block)` 转换，`block` 本身含 `pad_x/pad_y` 解析）。
    3. `String.raw` 模板字符串里只要含 Markdown 代码围栏 ``` 反引号就会提前闭合 JS 模板——测试数据里需要 ``` 一律用 `BT = chr(96)` 在 Python 里拼接。
  - **第 24 批验证**：严格重编并确认 `liblibliui_ui.so`、`libliui_jing`、`libliui_ui_canvas_test`、`libliui_jing_markdown_test` 全部重新链接，3 个定点 CTest（`ui.canvas_c`、`ui.document_flow`、`jing.markdown`）真 Passed；2 倍放大实拍确认代码头身无缝一体圆角卡与 `cpp · 复制` 分隔清爽干净；6 项 Python 定点脚本（render、process_fold、contract、smoke、atspi、agency(PNG)）在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景左栏搜索高亮/结果片段/无结果空态与长标题 Tooltip 精修（2027-01-01，UI 精致化长期目标第 23 批）：
  - **前人经验来源（动手前调研）**：① NousResearch hermes-agent PR #85161《show full session title in a tooltip when it truncates》<https://github.com/NousResearch/hermes-agent/pull/85161>——「仅当被截断的会话标题在桌面侧栏悬停时显示完整标题 Tooltip；完整可见标题绝不弹出冗余 Tip」——直接作为本批左栏标题 Tooltip 触发准则；② Chrome Modern Web Guidance《Highlight text ranges》<https://developer.chrome.com/docs/modern-web-guidance/guides/ui-behaviors/highlight-text-ranges>（通过自定义高亮强调范围而不破坏文本排版结构）——对应景原 `highlight_run` 把搜索命中子串设为五行土黄色 `ThemeColor::metal` + `underline=true`，既与青瓷主题冲突又破坏全站无下划线一致性。
  - **四合一改造（均零 World ID / 契约字段变更）**：① 搜索命中 run 改为 `color = accent`、`underline = false`（不加粗不改字宽，原测量折行 100% 不变；PIL 实测高亮字像素为青色系 `(101,148,144)` 对比普通正文灰 `(71,76,81)`，因小字抗锯齿纯中心像素少属正常视觉呈现）；② 搜索结果行第二行由「`MM-DD HH:MM:SS · 聊天 · snippet`」（长日期+类型占满整行导致 snippet 被省略成 `…` 看不见）改为「`HH:MM` + 单行 snippet 片段」，让匹配上下文直接可见，`row_in.icon` 按 `channel` 用 `message-square`/`keyboard` 区分来源；③ 普通会话行在 `draw_sidebar_row` 后用完全一致的 `text_x/max_w` 公式调 `fit_text_to_width` 判定 `cut != label`（确实截断）时才把完整 `label` 加入 `tooltip_targets_frame_`（key 用 `session_title:<id>`，复用现有 450ms 延时高反差胶囊机制；目标矩形右界在悬停 `⋯` 按钮左缘 `vis.right-26` 之前 8px，绝不与按钮 tooltip 冲突）；④ 左栏搜索无结果由左上角一行小字改为居中的 `search` 圆角图标徽章 + 原文字「没有匹配结果」（字符串原样保留）+ 建议说明。
  - **时间字符串格式坑**：`entry_time_label` 对同日时间返回 `"HH:MM:SS"`（8 字符无日期），跨日才返回 `"MM-DD HH:MM:SS"`——第一版想取 `HH:MM` 直接 `substr(size-5)` 结果同日时截成了末尾秒数 `52:03`！正确写法先 `find_last_of(' ')` 取空格后的时间部分再 `substr(0, 5)` 得真正的时:分，兼容两种格式。
  - **Python 多行串写 C++ 字符转义坑**：Python `"""..."""` 中写 `ch == "\n"` 会被 Python 解释成真实换行嵌进 C++ 双引号里造成断行编译错误（`missing terminating '"'`）；在多层字符串嵌套里写 C++ 特殊字符判断直接用 ASCII 整数常量（如 `ch == 10 || ch == 13 || ch == 9`、`ch = 32`）最稳妥零转义。
  - **第 23 批验证**：增量构建零新增警告、`include/` 零改动；After 实拍确认青瓷高亮无下划线、搜索行片段可见、无结果空态精致，长标题悬停弹出完整标题高反差胶囊而短标题悬停不弹 Tip；6 项 Python 定点脚本（agency(PNG)、render、contract、smoke、atspi、process_fold）在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景会话与消息右键菜单信息架构与同源收口（2027-01-01，UI 精致化长期目标第 22 批）：
  - **前人经验来源（动手前调研）**：Apple HIG《Context menus》<https://developer.apple.com/design/human-interface-guidelines/context-menus>（「按相关性分组、在不同位置对同类对象提供一致的上下文菜单支持、控制菜单项数量」）与 Nested Radius Rule 参考（顺带核查外框/内边距同心规则）——对照发现景用户消息右键首项是不可点的「复制（选区）」灰字而缺真正可用的「复制此条」，会话行菜单只有「归档/重命名」两项，缺少左栏顶栏已有的「导出/分支」能力。
  - **Before 实拍抓到的三处同源/数据根因**：① 右键消息菜单缺「复制此条/导出此条」：`entry_id_at_point` 只调 `text_position_at`（要求点在精确字符行盒内），没有左键点击（`app_window_core.cpp:3536`）已有的「槽位垂直区间兜底」，点在气泡内边距或行间距时返回 `entry_id=0`，菜单退化成「复制（灰）+ 分支 + 编辑重发」3 项；② 会话菜单鼠标点击按硬编码下标 `hit==0/1/2` 执行动作，而键盘 Enter 走 `node_id → world_action`，两条执行路径分裂；③ **会话菜单绘制外框与命中/World 外框宽差 16px**：`draw_component_menu("session")` 画出的宽是 `max(measure_menu.width, 168)=168px`，而 `session_context_menu_rect()` 写死 `width=184`（点击行 `item_rect` 和 World bounds 都按 184 算）；④ `session_context_menu_item_rect` 还硬编码「分隔线只可能出现在第 2 项后」（`sep && index >= 2`），菜单一加新分组立刻错位。
  - **One Source 收敛方案**：让 `build_menu_entries("session")` 成为会话菜单唯一数据源（含 separator 的 `JingMenuEntry` 列表，带 `node_id`）：菜单分为「重命名/分支此会话｜导出此会话/归档或取消归档｜（已归档）删除」，保留原 World ID `.rename`/`.toggle`/`.delete`（`test_jing_session_delete.py` 用 invoke 全兼容），新增 `.fork` 和 `.export`（在 World invoke 分支里若目标会话非当前会话先 `open_conversation(id)` 切过去，再调与顶栏按钮完全相同的 `fork_conversation()`/`export_conversation()` 后端）。`session_context_menu_count`/`_rect`（宽定 196、高按 entries 槽位 9/34 精确累加）/`_item_rect(slot)`（与 `item_band` 同公式）全部按 entries ui 槽位推导；`draw_component_menu` 的 session 分支直接用 `session_context_menu_rect()` 作为绘制外框；World 子节点循环遍历非 separator 项发布；鼠标点击与键盘 Enter 一样调 `world_action(this, entry.node_id, "invoke")`——绘制、点击矩形、World bounds、执行后端四方 100% 同源。`entry_id_at_point` 补齐与左键相同的槽位区间兜底后，消息右键菜单第 18 批设计的三组（复制选区｜分支与编辑重发｜复制此条与导出此条）完整呈现。
  - **脚本装载防坑**：JS 数组字面量装载 Python 脚本时若某行漏逗号会报 `Expected ',', got 'string literal'` 且难定位；固定改用 `const L = []; L.push('...');` 逐行独立语句（行内用双引号避免转义冲突），或 Python 文件用独立 `fs.writeFileSync` 落盘。
  - **第 22 批验证**：增量构建零警告、`include/` 零改动；After 实拍确认消息右键完整三组与会话菜单两组带分隔线精美呈现，World `jing.session_menu` bounds 精确为 `196×157`；真实鼠标点击菜单「导出此会话」行中心成功导出 `.jsonl` 与 `.html` 并关菜单，World invoke `jing.session_menu.fork` 成功创建带 `parent_id` 的分支会话；6 项 Python 定点脚本（session_delete、contract、smoke、render、atspi、agency(PNG)）在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景设置备份开关与恢复空态精修（2027-01-01，UI 精致化长期目标第 21 批）：
  - **前人经验来源（动手前调研）**：Vykar 备份桌面应用设计原则 <https://github.com/borgbase/vykar/blob/b661ca68d01da4a23801cb502765fc795792fc73/crates/vykar-gui/DESIGN.md>（「Give each page one job：用户打开备份/恢复页是为了确认状态、恢复文件或改变后续行为，页面任务要一眼可辨」）与 cutweave Settings framework（统一 SettingRow 与控件原语）——对应景恢复页空态只有一行小灰字、没有下一步去创建备份的引导入口，以及深色下开关圆点对比突兀的问题。
  - **Before 实拍发现与根因**：① 深色备份页「自动快照/授权缓存」关闭态开关圆点呈刺眼纯白，而「历史轮换」呈灰色——源码查明并非两套开关函数，而是公共 `toggle.cpp` 对 disabled 用 `FAINT` 圆点、对可用未开启（off, enabled）**硬编码 `white`** 圆点配深色 `FILL` 暗轨道导致反差过强；② 恢复页空态只有一行孤儿灰字提示。
  - **非侵入开关优化**：`toggle.cpp` off 非 disabled 分支优先读自定义 token `toggle_knob_off`（`sizeof` 编译期长度），非 OK 回退原 `white`（默认主题 `ui.canvas_c` 等公共行为零变化），景 `app_theme.cpp` 设 `dark ? #BCC8D2 : #FFFFFF`（浅色保持纯白不变；PIL 实测深色圆点中心 RGB 从 255 变为 `(188,200,210)` 精确生效）。
  - **恢复空态引导与切 Tab 同源收口**：空态卡高用 `kRecoveryEmptyCardH=108`（非空列表行高不变），卡片上方 `settings_recovery_hint_slot()` 与 World `jing.settings.recovery.hint` 节点**原样保留**（硬契约：`test_jing_contract.py:206` 断言空态存在 `recovery.hint` 或 `restore_all`；`test_jing_agency.py:672` 断言切到 recovery 后存在 `recovery.hint`）；卡片内画 `accent_soft` 徽章 + `rotate-ccw` 图标 + 主/次两行说明 + 右侧 `tonal`「去备份」按钮。提取 `App::set_settings_tab(SettingsTab)` 统一清理 `snapshot_delete_pending_`、`host_input_focused_`、`host_delete_pending_` 与 Kimi 焦点，左栏鼠标点 tab、World `jing.settings.tab.*` invoke 与新增「去备份」按钮三处全部调用同一函数；新增 World 按钮节点 `jing.settings.recovery.go_backup`（复用 `add_settings_button` 和 `app_panels.cpp` 的 settings action 分发，支持 Tab 聚焦与 invoke），鼠标点击 `recovery_go_backup_rect` 也调 `set_settings_tab(SettingsTab::backup)`——绘制矩形、点击命中、World bounds 三方同源。
  - **工具经验**：`app_panels.cpp` 与 `app_composer.cpp` 一样未包含 `IconDesc` 头，画图标直接用 `canvas.draw_icon(name, rect, color)` 成员方法（第二次犯同类错，务必记牢：只有 `app_ui_common.cpp` 当前引入了 `IconDesc`）。装载 Python 补丁脚本若遇 JS 解析报错，固定用「Python 多行串用双三引号、JS 数组元素用单引号」的零转义冲突装载法。
  - **第 21 批验证**：增量构建零新增警告、`include/` 零改动；定点 CTest `ui.canvas_c`、`ui.document_flow` Passed；LAP 实测浅深色下「去备份」鼠标点击按钮中心与 World invoke 均成功切到备份 tab（`in_backup_tab=True`）且空态按钮卸载；`recovery`、`contract`、`smoke`、`atspi`、`agency(PNG)` 共 5 项 Python 定点脚本在虚拟 KWin 下全部 rc=0。
- 景会话标题 UTF-8 截断重大根因修复与后台任务条带精修（2027-01-01，UI 精致化长期目标第 20 批）：
  - **前人经验来源（动手前调研）**：Orbita PR #488《输入框旁的后台任务状态位》<https://github.com/xuanji-lab/orbita/pull/488>（固定状态位一眼看清后台几件事在跑、做到哪步）、Windmill PR #9982《AI chat background jobs tray》<https://www.cubic.dev/pr/windmill-labs/windmill/pull/9982>（长任务后台化后在输入框上方会话栏可见）与 Persona DESIGN_SYSTEM 的 `RunningStatusBar`（输入框上方一行紧凑运行状态条）——指导后台任务条带层级与紧凑布局。
  - **重大存量 Bug（中文首行超 23 字必触发，导致全量快照 RPC 报错）**：拍长中文标题后台并行 Before 图时 `observe.snapshot` 抛 `json.exception.type_error.316 incomplete UTF-8 string; last byte: 0xE6`；用 `sqlite3`（`text_factory=bytes`）直读数据库铁证：`sessions.title` 恰为 70 字节（23 个完整汉字 69B + 下一字首字节 `0xE6`）非法 UTF-8，使含该标题的所有 World `jing.session.<id>` 节点 `name` 非法，一调 `observe.snapshot` 整个 RPC 失败。根源在 `session_store.cpp` 的 `session_title_from`：`title.push_back(character)` 在循环开头，而 `count++` 与 `count>=24 break` 在 push 之后——第 24 个汉字的首字节刚 push 就 break，丢掉后 2 个 continuation 字节，从上线起污染了所有 >23 字首行会话标题。
  - **双层根治**：① 源头修 `session_title_from` 为先判 continuation、非 continuation 先查 `count >= 24` 在 push 前 break，末尾再过 `trim_incomplete_utf8_tail`；② 新增 `trim_incomplete_utf8_tail` 清洗函数（从末尾退 continuation 字节定位 `b[i-1]` 首字节，校验 `cont+1 == need`，残缺则从 `s.erase(i-1)` 截掉），**只包在读取纯文本 title 的三处（summary.title / current_title_ / hit.title），绝不放入 `column_text` 通用出口以免损坏压缩 history BLOB 尾部字节**！老库已存坏标题自动恢复为干净的 23 个完整汉字。
  - **单测防坑实战记录**：① 清洗函数初版下标 off-by-one（`b[i]` vs `b[i-1]`）把正常短标题「第一个愿望」删坏，被现有 `jing.sessions` 单测当场拦截；② 新增单测误猜方法名 `create_session`（真名 `store.create_new()`，且未建会话时 `current_id_` 为空 append 直接失败）及不能改主 `store` 会话数（后面有 `sessions().size()==2` 断言）——最终用独立临时目录 `SessionStore::open(sub_root)` 隔离测试，并用脚本对原字符串精确切片生成期望 24 字串（手数汉字会数成 26 个）+ `size()==72u` 断言；③ 多行 bash/JS 嵌套写文件后必须重新读盘断言锚点文本存在（JS `s.replace` 找不到锚点会静默原样返回，严禁不检查就打印 OK）。
  - **后台任务条带精修**：行高 30、步距 34（间距由 2px 提至 4px），`background_tasks_strip_height = 34*rows - 4` 纯函数同时驱动视口扣高、绘制与 World bounds；行卡改 `elevated` 细边白卡，左侧青瓷小 `Spinner` 旋转指示，右侧「切回」改为 `accent_soft` 浅雾圆角胶囊；左侧文案改用 `fit_text_to_width` 按像素宽省略（替代 `ellipsize_utf8(label, 56)` 长中文压右侧胶囊问题），「+N 个」独立右置不混入标题。
  - **第 20 批验证**：`jing.sessions` CTest（含新增 24 字完整 UTF-8 边界单测）Passed；长中文 `--wish` + 双后台并行慢回合实测 `observe.snapshot` 恢复 100% 正常、World `name` 完整合法；浅深色实拍条带精致无重叠，World invoke 切回后台会话成功；7 项 Python 定点脚本（parallel、background_modal、session_delete、contract、smoke、agency(PNG)、atspi）全部 rc=0 零 SKIP。
- 景审批卡长命令展开/复制审阅与提问卡极限多选几何修复（2027-01-01，UI 精致化长期目标第 19 批）：
  - **前人经验来源（动手前调研）**：① Paradev PR #11503《simplify command approvals and copy the full command》<https://www.cubic.dev/pr/ParadevAI/Paradev/pull/11503>——「长 shell 审批把警告与决策按钮推到滚动脚本下方；紧凑卡片让警告与操作始终一起可见，即使脚本折叠也提供 Copy 完整命令」；② ironclaw issue #5078《Approval modal becomes difficult to review when displaying large tool commands》<https://github.com/nearai/ironclaw/issues/5078>——长命令主导审批弹窗、难以审阅后半段；③ mecatui ADR 0222 <https://raw.githubusercontent.com/stacklok/mecatl/refs/tags/v0.0.31/docs/adr/0222-mecatui-ask-args-view.md>（长 Bash 参数可读视图）。
  - **Before 实拍抓到的两个真实崩坏（用假模型真实 tool_calls 触发）**：① 审批长命令 `cmd_box` 仅约 70px 净高却用 14px `body` 字，第 4 行被 `push_clip` 从字腰硬切出「半行残影」，而后半段的 `chmod -R 755` 与 `rm -f` 完全被截在可视区外且无展开/复制入口（审批人看不到要批准的完整风险命令）；② `ask_user_question` 原生允许 1–8 个选项，8 个带描述选项（步距 68）+ `allow_free_text` 时理想高 788 被 `window_height-32=728` 钳短，但子控件仍按原步距排版导致 `submit`「使用此回答」（x=772..876）与 `skip`「跳过」（x=788..876）**重叠 88px**，输入框 placeholder 与底栏快捷键提示**两行字叠印**，选项 8 距底栏分隔线仅 4px！
  - **审批卡修复**：标题行右侧 Badge 左侧加「展开全部/收起」和「复制命令」两个 `ghost` 按钮（纯函数 `approval_expand_rect`/`approval_copy_rect` 与点击 `contains` 共用同一矩形，不传空 action_node 不干扰 Tab 焦点隔离），状态存于 `app_ui_common` 的 `g_approval_expanded`（与 `g_right_collapsed` 同模式供无参纯函数 `approval_panel_rect` 读取），新审批命令入队（`approval_command_ = queued.command`）时重置收起。展开态卡片向上生长（最高 476，不超顶栏 `c.y+78`），底部按钮栏始终在卡片底原位。命令预览改 `approval_command_display_preview`：按 `box_height` 以 18px 保守行距算可完整容纳的 `max_lines`，装得下就原样全显，否则显示前 `max_lines-1` 行 + 单行短提示（超长行先截断防折行），`crun.role` 改 `caption` 等宽，消灭半行硬切；「复制命令」`window->copy_text(*approval_command_)` + `status = "已复制完整命令"` + `push_toast`。
  - **提问卡自适应几何（纯函数一改绘制/点击/World 三方同步）**：固定三段开销 `kQHeaderH=112`、`kQFooterH=52`、`kQFreeRowH=52`（自由文本行与底栏分为上下两行彻底隔离 submit/skip 与提示文字）；`question_panel_rect` 的 `ideal_h` 用常量 `question_ideal_row_height`（68/48）计算避免循环依赖；`question_row_height` 返回 `min(pitch0, max(28, avail_opts/N))` 均匀压缩步距使 N 个选项总占位严格 ≤ 可用选项区高度；选项卡文字在 `row.height >= 46` 画双行（标题 `min(24, h-28)`、描述 `min(45, h-10)`），过扁退化为单行垂直居中标题；序号块所有卡高都垂直居中；底栏提示基线与 `skip_rect.y + 21` 精确对齐。
  - **实测经验**：审批卡展开会向上改变标题行 y 坐标，测试脚本若用展开前缓存的 `d_y` 去点标题行「复制命令」会点到命令框里去——**点击随布局变化的按钮前必须重新 `observe.snapshot` 读最新 bounds**（重读坐标后实测 status=「已复制完整命令」且弹出 Toast、按钮焦点环清晰）。
  - **第 19 批验证**：增量构建零新增警告、`include/` 零改动；`ask`、`render`、`contract`、`smoke`、`atspi`、`agency(PNG)` 共 6 项 Python 定点脚本在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景文本右键菜单收敛公共 ui::Menu 与分组分隔线（2027-01-01，UI 精致化长期目标第 18 批）：
  - **前人经验来源（动手前调研）**：① SimplyLuma《The menu — context-menu-contract》<https://github.com/SimplyLuma/luma/blob/fcf48f48d0a3074c843c56e8b6703f9862da5942/docs/design/context-menu-contract.md>——「One menu serves the whole system: right-click、text view cut/paste、in-app context menu 都是同一种绘制的变体，绝不能某处差 2px 成为两套独立组件」；② Aira Desktop Context Menu Spec <https://github.com/mason173/aira-browser/blob/64a37851aaf92fbf0034fb35a06e5187e5966101/docs/aira-desktop-context-menu-design-spec.md> 与 Agentmux《menus that stand out from the background》<https://github.com/agentmuxai/agentmux/blob/813b3bb2d39b01e922582679a1d9856261ce2eb5/docs/specs/SPEC_MENU_SURFACES_STAND_OUT_2026_11_17.md>。对比源码发现景自绘文本右键菜单 `text_context_menu_item_rect` 行宽写 `menu.width - 12`，而公共 `ui::Menu` 的 `item_band` 写 `rect.width - 18`——**自绘 hover 行比公共菜单宽 6px**；且 6 个编辑项无分组分隔线。深色模型/权限菜单因走 `ui::Menu` 且用 `elevated` 底 + `surface_edge` 细边 + 双层阴影，实测在各种背景下分离度良好无需改色。
  - **One Menu 收敛实现（零 action 逻辑改动）**：文本右键菜单删掉整套手写自绘（双层阴影、圆角、文字 metrics 基线、focus_ring 等 ~70 行重复代码），直接构造 `vector<JingMenuEntry>`（字符串持有所有权活到函数结束，转 `vector<MenuItem>` string_view 绝不悬垂）+ `MenuDesc` 调公共 `libliui::ui::draw_menu`；高度公式精确对齐 `ui::Menu`（`12 + 普通行数*34 + 分隔线数*9`）。引入 `text_context_menu_slots()` 纯序列（元素 ≥0 为原 action index，-1 为分隔线槽位）：输入框在 action 2（剪切前）与 5（全选前）插 -1，非 input 菜单在 action 1 与 `text_context_copy_entry_index()`（>1 时）插 -1；`text_context_menu_item_rect(slot)` 与 `ui::Menu::item_band` 同公式（`x=menu.x+6, w=width-18`，分隔线高 9 普通行 34）；`text_context_menu_label/enabled/icon/action` 四个原函数入参仍是 action index **一行未改**，鼠标点击和键盘（`text_context_menu_focus_` 存 slot 下标）通过 `slots` 映射回 action index 并跳过 -1 与 disabled。
  - **验证方法与契约**：grep 确认无任何测试断言文本右键菜单的 label、顺序或像素坐标（也未断言模型菜单 `(none)` 文案，本批未动文案）。LAP 实测：① 浅深色文本菜单分组分隔线与公共菜单完全一致；② 键盘首次 Down 自动跳过 disabled 的撤销/重做/剪切/复制和两个分隔线，把焦点环精准落在第一个 enabled 的「粘贴」上；③ 真实鼠标点击含分隔线偏移后的最后一行「全选」，菜单立即关闭且输入框文字完整进入选区高亮（截图铁证）。注意 `observe.snapshot` 的 `jing.wish` 节点 dict 键名不是直接顶层 `caret`（打印被截断处是嵌套字段），验证选区优先看选区高亮像素或直接测 `input` 编辑行为，别误判 `n.get('caret') is None` 为全选失败。
  - **第 18 批验证**：增量构建零警告、`include/` 零改动；`contract`、`smoke`、`render`、`atspi`、`agency(PNG)`、`image_input`（需 `<bin> <png>` 双参数，首次误漏 png 报 rc=2 usage，补传后 rc=0）共 6 项在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景工具折叠胶囊「动作标签 + 主体摘要」与路径头省略精修（2027-01-01，UI 精致化长期目标第 17 批）：
  - **前人经验来源（动手前调研）**：① Compozy PR #716《render session tool calls as verb + object rows》<https://github.com/compozy/compozy/pull/716> 与 NextClaw《Chat 工具过程语义摘要与信息层级设计》<https://github.com/peiiii/nextclaw/blob/4fc8801046cd237f7ccc4ceb85c1dd58bec9ef95/docs/designs/2026-07-12-chat-tool-activity-semantic-summary.design.md>——「工具行应是 verb + object，摘要要说明做了什么与关键对象，不能只是类别名或空计数」；② TUI 信息密度规范 `information-density-and-progressive-disclosure`（Head ellipsis 模式：`…prod-api-7f9c` 适用于文件名/ID/路径等**有区分度的信息在末尾**的场景）——精准对应景右栏窄胶囊把 `shell · 命令` 用 label 大字放前面、真正命令挤成 caption 小灰字只剩 `git sta...`，以及 `文件 · 读取 · /home/wr...` 与 `文件 · 写入 · /home/wr...` 前缀全同无法区分文件、文件名单尾被截掉的问题。
  - **迭代教训（截图验收抓出 V1 失败并改进到 V2）**：V1 试图保留完整长前缀 `shell·命令` 让它与摘要分固定比例预算（前缀限 44% 且沿用旧 `fit_budget` 汉字 13px 高估常数），结果前缀自己被截成 `shell·命...`、路径尾部被拦腰截成 `…w_core.cpp`、且 `shell · 结果` 只有 `stderr:` 无 `stdout:` 时 `parse_shell_display` 直接返回 nullopt 导致摘要没提取出来。V2 改为：① `short_tool_verb_label` 提取**极简 2 字动作标签**（`命令/结果/读取/写入/搜索`），仅约 25px 预算固定完整不截断；② 校准字宽常数（label ASCII 6.2 / 汉字 12.6，caption 汉字 11.5），消除原预算虚高造成的「文字离 chevron 空 70px」浪费；③ 路径用 `fit_path_budget` **优先保住完整 basename 文件名**（有空间再补 `…/父目录/` 或 `…/` 前缀，连文件名都放不下时才截断文件名），彻底消灭半截文件名；④ `summarize_tool_entry_text` 依次尝试 `parse_shell_display`（含 stdout）→ 宽松 `stderr:\n` / `stdout:\n` 分段切分 → JSON `stdout/stderr/command/path` 字段 → 原单行压缩，非零退出优先 stderr 首行。
  - **UTF-8 字节偏移铁律（踩坑实测出豆腐块乱码）**：`" · "` 的字节长度是 **4**（空格 1 + 中点 `·` U+00B7 两字节 + 空格 1），`"shell · "` 是 **9**——V2 初版手写成 `sep + 5` 和 `substr(8)` 直接切进汉字「读」的 UTF-8 中间字节，界面上画出 `` 乱码方块！**严禁手写 UTF-8 分隔符字节偏移，必须写 `sep + sep_str.size()` 并用 `trim_copy` 去残留空格**（截图验收立即抓出）。
  - **点击测试兼容**：折叠胶囊全部 runs 仍由单次 `builder.add_owned_runs(..., 10.0f, 6.0f, 0)` 放入**同一个 block 0**，胶囊外框矩形、`card_bg` 与点击位置完全未动，`test_jing_render.py` 顶部 `lb[1]+10..42` 点击展开与点 `block==0` 收起行为不受影响（`summarize_tool_entry_text` 经 grep 确认仅此折叠胶囊一处调用，无外溢）。
  - **第 17 批验证**：增量构建 `libliui_jing` 零新增警告、`include/` 零改动；6 项 Python 定点脚本（render、process_fold、contract、smoke、atspi、agency(PNG)）在虚拟 KWin 下全部 rc=0 零 SKIP，浅深色实拍确认完整文件名与命令/报错首行清晰可读。
- 景 Markdown 标题垂直节奏、任务列表勾选态与分隔线精修（2027-01-01，UI 精致化长期目标第 16 批）：
  - **前人经验来源（动手前调研）**：① rome-os/rome PR #402《retune Markdown rhythm for headings, tables, and lists》<https://github.com/rome-os/rome/pull/402> 与 openclaw PR #195410（让聊天消息更安静易读）——典型问题「标题上方间距跟段落间距一样大，分节看着像换段，长回复像一整块无差别文字」；② omnigent PR #584/#721 与 paperclipai PR #2049（聊天 GFM 任务列表渲染为清晰复选框）——对应景原 `☑` 与 `☐` 项文字同色无已完成弱化反馈的问题。
  - **CommonMark Setext 陷阱（虚惊一场的根因排查，勿把测试串错误当库 bug 乱改）**：第一版测试 Markdown 写了「普通正文一行 + 紧跟 `---`（无空行）」，结果界面渲染出「粗体大字正文 + 无分隔线」，PIL 实测该行 ink 高度 14px、深色像素是正常正文的 3 倍——**CommonMark 规范里段落文本紧跟一行 `---` 会被解析为 Setext H2 标题并把 `---` 消耗为下划线**！补空行后正文恢复正常、分隔线正常画出。教训：验证 Markdown 渲染时测试样例必须遵守 CommonMark 空行规范（`---` 前后留空行），遇到「样式异常」先验证输入文本解析语义（Setext H2 与 `---` 冲突是最高频陷阱）。
  - **非侵入改造与契约规避**：① 任务列表 prefix 在公共 `markdown.cpp` 是**独立首 run**（`Run{prefix, kBodyRole, kTextDim, 0}`，`color` 与正文不同不会被 `append_text_to` 合并），且 `markdown_test.cpp:247` 硬断言 `paragraph_text == "☐ todo" / "☑ done"` —— 因此不改文本、不改公共 flags，只在景层 `polish_entry_code_headers`（仅 `EntryViewCache` 调用，`markdown_test` 不经过）原地 `const_cast` 改 `color`：`☑ ` 首 run 改 `accent`、其余非链接非 inline_code run 改 `text_dim`（PIL 实测正文 R=113 vs 未完成 R=72，41 级灰度差清晰且克制）；`☐ ` 首 run 保持 `text_dim`。② 标题间距在 `markdown.cpp` `begin_leaf` 改为 H1/H2 `14/5`、H3 `12/4`、H4+ `10/3`（先 grep 确认 `markdown_test.cpp` 无 `spacing_before`/`height` 数值断言）；RULE 细线在 `document.cpp` 走 `rule_line` 自定义 token（`sizeof` 长度）回退 `LINE`。
  - **构建纪律重申**：改 `src/ui/public/markdown.cpp` / `document.cpp`（属于 `libliui_ui`）时，增量构建命令**必须显式带上测试 target**（`--target libliui_jing libliui_ui_canvas_test libliui_jing_markdown_test`），否则测试二进制不重链新 `liblibliui_ui.so`（动态链接虽加载同 .so，但静态测试或断言库版本时需确保最新）且容易误以为测了新代码；本轮构建输出确认三个 target 均重新链接并 Passed。
  - **第 16 批验证**：增量构建零新增警告、`include/` 零改动；CTest `jing.markdown`、`ui.canvas_c`、`ui.document_flow` 全 Passed；6 项 Python 定点脚本（render、process_fold、contract、smoke、atspi、agency(PNG)）在虚拟 KWin 下全部 rc=0 零 SKIP。
- 景右栏实时流紧凑等宽网格与灰阶层级精修（2027-01-01，UI 精致化长期目标第 15 批）：
  - **前人经验来源（动手前调研）**：① Monoscope《Design System: The Instrument Panel / Color signal hierarchy》<https://github.com/monoscope-tech/monoscope/blob/b0c03ff6e69b18d747d430889617c5f6a09243c5/DESIGN.md>——「密度是尊重（density is a form of respect）、颜色是仪表而非油漆（color is a gauge rather than paint），颜色预算服务于信号层级而非到处上色」；② Figma 实时日志查看器与流式终端架构 <https://figmachina.com/articles/1794690359697>（Monospace Grid 等宽网格、日志等级分级、上下文展开）与 Runfusion/Fusion 窄终端日志响应式提交 <https://github.com/Runfusion/Fusion/commit/a6ddce1a1128eda8ff82b0cd9500fe2b35e357e0>（窄宽度下紧凑化、减少破坏列的折行）——对应景右栏实时流里 `shell · stdout/stderr`（`is_shell_stream_entry`）走通用大标题 + 14px `TextRole::body` 比例字裸排，5 行 `ls` 撑成 145px 高大卡且列输出错位折行，夹在 32px 工具折叠胶囊之间节奏断裂的问题。
  - **测试硬红线（必须先读测试再改）**：`tests/jing/test_jing_render.py:434` 切到实时流后直接在 `jing.log` bounds 顶部 `lb[1] + (10,14,18,22,28,34,42)` 循环点击，**必须点中一个折叠 tool 条目并依次触发 `status="已展开工具条目"` 与 `status="已收起工具条目"`**！因此本轮严格不改动折叠 tool 胶囊的位置/高度/点击矩形、不往实时流顶部加 Banner 留白、`system_rect()` 与 `jing.log` bounds 完全不变、`status` 文案不变。
  - **改造内容（仅 `app_ui_common.cpp` 排版层）**：在通用标题块之前新增 `is_shell_stream_entry(entry)` 专属分支提前 `return`：头部改为小标签 `stdout`/`stderr`（caption，text_dim / danger）+ `HH:MM:SS` 短时分秒时间戳（取 `entry_time_label` 末 8 字符，去日期前缀省宽），`indent=12` 对齐；正文改为单个多行 `mono=true`、`caption` 字号 run（先在 `display_clean_text` 去 ANSI 并去尾部空行，窄右栏等宽后列对齐恢复），保留原有 `shell_display_max_bytes=4000`/`shell_display_max_lines=40` 折叠阈值与真实接线的 `jing-toggle-shell:<id>` 展开链接（手写带 `.link` 的 run，避免调用尚未在下方声明的 `append_shell_toggle` lambda）；右栏非 tool 系统说明条目（如「上下文 · 压缩」）正文从 `body/text` 降为 `caption/text_dim` 灰阶小字退后一层。零公共库改动、零 World ID 变更。
  - **脚本与测试防坑铁律（本轮付出两轮超时才查明）**：
    1. **禁止用 `subprocess.run(..., capture_output=True)` 包 KWin 跑会派生子进程的景测试**：景 shell 工具 fork 的孙进程继承了 KWin 的 stdout 管道写端，即使 KWin 正常退出、主脚本已跑完，管道仍无 EOF，导致 `communicate()` 死等直到 timeout 且看不到已产出的 stdout！**正确做法**：stdout/stderr 一律**重定向到磁盘日志文件**（`open(path,'w')` 传给 `stdout`），并用 `start_new_session=True` + `p.wait(timeout=...)` 超时 `os.killpg(p.pid, signal.SIGKILL)` 回收整个进程组，跑完读日志文件。
    2. **拆编译与拍摄为独立步骤**：把增量编译（可能重编多文件超 60s）和 KWin 截图塞在同一个默认 `run_code`（外层默认 120s 超时）bash 里容易触发外层超时强杀，导致 bash **后半段才 `cat` 创建的 wrapper/py 脚本根本没写盘**，后续步骤拿不存在的 `--exit-with-session` 脚本路径导致 KWin 卡死！创建脚本统一用 `run_code` 里 `fs.writeFileSync` 立即落盘并在 bash 开头 `assert os.path.isfile(...)`，且编译/测试分开跑。
    3. 在 `add_entry_blocks` 中部插入提前 `return` 的新分支时，只能使用在其插入点**之前已声明**的 lambda/变量（`append_artifact_footer`/`append_image_thumb`/`append_shell_toggle` 均定义在通用标题块之后，在分支内手写对应 `DocumentRun` 或内联「展开全文」文本即可）。
- 景图片缩略图卡片外壳与占位同源精修（2027-01-01，UI 精致化长期目标第 14 批）：
  - **前人经验来源（动手前调研）**：① Persona DESIGN_SYSTEM <https://github.com/nwverse/persona/blob/331dd64aac1db70d56c2d26f4a9f2a327e7347a3/docs/design/DESIGN_SYSTEM.md>——「消息中的图片：单张图最大宽度、最大高度受限，保持宽高比（preserve aspect ratios），宽高比约束在合理区间」；Chatto DESIGN_SYSTEM <https://github.com/chattocorp/chatto/blob/2554bf9c6c5259102bdfebd1ab6dec1640928bb7/apps/frontend/DESIGN_SYSTEM.md>——「Preserve image aspect ratios, stable loading dimensions, overflow limits」；② Google RCS Rich Card 规范——媒体与文字说明组合成清晰卡片整体。
  - **Before 实拍抓到的三个真实缺陷**：① `append_image_thumb` 用 `LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE` 画 `" "` 占位块来腾高度，导致 `document.cpp` 在缩略图左侧画了一条比图片还高、离图片 170px 远的 3px 引用竖线（第 13 批把 quote_bar 改青瓷色后这条孤立竖线格外突兀）；② 1280×720 截图被固定 `draw_height=132` 限成约 235×132 小块并水平居中漂浮在 600px 宽卡片中间，四周空荡；③ caption 用 `indent=0` 且拼上 `· 附件 <hex_id>` 冗长噪音，与居中的图片左缘完全错开（同时 overlay 用估算的 `caption_line_height + 2*thumb_pad_y` 反推位置，存在近似误差）。
  - **精确同源几何方案（零公共 measure 改动）**：在 `app_ui_common.hpp` 定义共享常量 `kImageThumbIndent=12`、`kImageThumbFrameH=168`、`kImageThumbAfter=4` 和纯函数 `image_thumb_fit_size`（按原始宽高比 `min(max_w/src_w, max_h/src_h)` contain，不裁切不拉伸）。占位侧 spacer 用 `style=0` 普通样式不可见 `" "` run（**无背景、无边框、无引用竖线**）+ `spacing_before=kImageThumbFrameH` 撑出 168px 纯空白框；绘制侧（`draw_entry_image_overlay`）用完全相同的 spacer 参数构造单块 `DocumentDesc` 调 `libliui::ui::measure_document` 实测精确总高 `H_spacer`，由 `entry_rect.bottom - H_spacer` 精确得到图片框顶部 `spacer_top`（利用 `measure` 总高含末尾 `spacing_after` 的事实），`img_rect` 垂直居中于 `kImageThumbFrameH` 框内并**左对齐于 `kImageThumbIndent`**。caption 精简为 `图片 W×H · PNG`（去掉重复的长 hex artifact_id，保留 `图片 ` 前缀）同取 `indent=12`；图片加 8px 圆角与 1px `line` 细边（白截图边缘在白卡上清晰）；未解码完成/异步拉取时画带居中 `image` 图标和细边的圆角占位框而非空白。实测横图（1280×720）显示约 292×164、竖图（600×960）显示约 102×164，左缘严格对齐、无多余竖线。
  - **API 与脚本踩坑备忘**：LAP `render.snapshot` 不能传 `format:'bgra8', transport:'inline'`（原始像素 base64 超服务端单响应字节上限报 `-32002 response exceeds server output limit`），统一用 `format:'png', transport:'inline'` 再 PIL 读取；`measure_document` 返回的 `layout->height` **包含最后一个 block 的 `spacing_after`**（源码 `height += block.spacing_before + box_height + block.spacing_after`）；测试脚本里改点击坐标要改 `click(c, x, y)` 函数调用参数本身，别误去 sed 函数定义内部的 `'x':` 字面量（两次因此没点中目标卡片）。
  - **第 14 批验证**：增量构建 `libliui_jing` 零新增警告、`include/` 零改动；定点 CTest `ui.canvas_c`、`ui.document_flow`、`jing.markdown` 全部 Passed；`render`、`contract`、`smoke`、`process_fold`、`atspi`、`agency(PNG)` 共 6 项定点脚本在虚拟 KWin 下全部 rc=0 零 SKIP；额外尝试的 `test_jing_desktop.py`（测 Agent 可见的桌面 portal 权限开关，非缩略图测试）在该环境 rc=1 超时（expected desktop control state did not appear），经 `git stash` 基线未改动代码同环境对照复测亦为 rc=1，确认为当前虚拟环境 portal 状态预存在限制而非本批回归（对照后已 stash pop 恢复并重编最新二进制）。
- 景 shell stdout/stderr 等宽对齐与引用块青瓷竖条（2027-01-01，UI 精致化长期目标第 13 批）：
  - **前人经验来源（动手前调研）**：① Blaze PR #2670《render stderr & diagnostic cards in monospace with verbatim column alignment》<https://github.com/indexable-inc/blaze/pull/2670>——诊断/stderr 卡若用比例字体渲染会破坏逐列对齐；在景中得到实证：`add_shell_display_blocks` 对非 diff 的 stdout/stderr 调 `add_display_text(..., TextRole::body, ...)` 用比例正文字渲染（而同函数 diff 分支 `add_diff_text` 反而设了 `mono=true`），实拍展开工具卡可见 ps 表格列错位、GCC ^ 指针与 | 行号引导线散架指错位置；② doolittle PR #340《restyle chat blockquotes as quiet left-accent quotes》<https://github.com/doolittle-ai/doolittle/pull/340> 与 botchat PR #13——引用块应做「安静的左侧强调色引用」而非横幅底色块或过浅灰线：景原竖条用 `ThemeColor::line`（浅 #E3EAEF）在 `surface=#F8FAFB` 上几乎看不见。
  - **等宽代码卡正确姿势**：非 diff stdout/stderr 走新辅助 `add_mono_code_block`（先 `display_clean_text` 去 ANSI 控制序列并去尾部空行，构造**单个多行 DocumentRun**（`mono=true`、`role=TextRole::caption` 与 `markdown.cpp` 的 `end_code` 代码块字号一致、`color=text`），一次 `add_owned_runs({run}, 0, after, indent, LIBLIUI_UI_DOCUMENT_BLOCK_CODE, 10, 6)`）——关键是一个 `add_owned_runs` 调用只产生**一个 Paragraph/block**，`document.cpp` 因此只画一整张圆角代码底框，框内 `draw_text_runs` 负责换行和等宽对齐；若逐行各调一次 CODE style 会生成 N 个独立背景小框！标签与代码框左缘统一 `indent=12`（与工具卡展开标题 indent=12 对齐，`doc_rect` 宽已是 `content_width-16` 使框右缘距卡片右缘自然留 14px）。`DocumentBuilder::add_owned_runs` 会立即深拷贝 `run.text` 到 `owned_text_`，栈上局部字符串不会悬垂。
  - **公共 document.cpp 非侵入扩展模式（再次验证有效）**：引用块竖条颜色改为先 `libliui_ui_theme_custom_color(canvas->theme, "quote_bar", sizeof("quote_bar")-1u, &line)`，非 OK 回退原 `LIBLIUI_UI_THEME_COLOR_LINE`——外部默认主题和其它应用行为完全不变（`ui.canvas_c`/`test_document` 原样通过），景主题在 `app_theme.cpp` 设 `quote_bar`（浅 #8BBDB7 / 深 #467A74）。
  - **踩坑与验证铁律**：
    1. 辅助函数定义须放在调用点之前（曾把 `add_mono_code_block` 放在调用它的 `add_shell_display_blocks` 之后导致 undeclared 编译错误）。
    2. 对齐验证不要靠肉眼读缩放预览图：手写测试串本身空格数可能多打一格；用 PIL 测像素列坐标（实测三行 | 精确同落在 x=318）或用程序格式化生成测试数据最准。
    3. **Python 多行文本拼接严禁写 `'\\n'.join([...]).join('\\n')`**：尾部多写的第二个 `.join('\\n')` 会把刚拼好的整段长字符串当作分隔符去拼接单元素序列 `'\\n'`（结果恒等于一个换行符），导致**整段正文被静默吞掉只剩两个空行**！正确写法固定为 `'\\n'.join(lines_list) + '\\n'`，且写盘后必须立即重新读文件 grep 断言关键标题存在。
  - **第 13 批验证**：增量构建 `libliui_jing` 与 `libliui_ui_canvas_test` 零新增警告、`include/` 零改动；定点 CTest `ui.canvas_c`、`ui.document_flow`、`jing.markdown` 全部 Passed；7 项 Python 定点脚本（render、process_fold、contract、smoke、atspi、session_delete、agency(PNG)）在虚拟 KWin 下全部 rc=0 零 SKIP；浅深色实拍与局部裁剪确认表格列与编译器 caret 精确对齐、青瓷引用竖条温润可见。
- 景空态欢迎引导区与行内代码 chip 视觉层级精修（2027-01-01，UI 精致化长期目标第 12 批）：
  - **前人经验来源（动手前调研）**：① UN/ITU GENIE.AI 样式审查复盘 <https://opensource.unicc.org/un/itu/genie-ai/-/blob/1f0d2c0e2836751318bebb200bd99f43e4a41153/site/assets/scss/_callouts.scss>——「inline `<code>` chip 背景与容器底色对比度不足（暗色 1.06:1、浅色 1.00:1）时 chip 在背景上消失」与 Carbon《Code snippet》规范（容器 $layer 底 + 字色 $text-primary 保持可读）——精准对应景原 `document.cpp` 用 `FILL` 画 inline code 底：浅色 `surface=#F8FAFB` 与 `FILL=#EDF2F5` 仅差约 3% 亮度（中栏底上看不见），若出现在用户气泡 `fill` 上更是 1.00:1 完全隐形，且 `pad_x=2` 过挤；② 《Chat Empty State Unified Onboarding Design》<https://github.com/rmusser01/tldw_server/blob/c786f6fdd819a506df6bc33389e2435c99bfe2c7/Docs/superpowers/specs/2026-04-21-chat-empty-state-unified-onboarding-design.md>、优设《Slack 空状态 5 要点》<https://www.uisdc.com/slack-empty-states> 与 Setproduct《Designing AI chat interfaces》（「restraint 克制」原则）——聊天空状态不能只是一句孤立的灰字飘在角落（用户易误判系统空白故障），应整合为 cohesive 的引导区（图标/品牌标识 + 主标题 + 说明），避免过度复杂；③ Setproduct 的克制原则指导把三张起步信息块做成**无描边 `fill` 扁平信息块而非按钮**，避免「看着可点实则无响应」的假交互。
  - **Inline code 非侵入增强（公共默认主题零行为变化）**：`document.cpp` 的 `draw_inline_code_backgrounds` 优先读自定义主题 token `inline_code_bg`（长度用 `sizeof("inline_code_bg") - 1u` 编译期计算），非 OK 时回退原 `LIBLIUI_UI_THEME_COLOR_FILL`——因此 `ui.canvas_c`/`test_document` 使用的默认主题及 UI preview 等其它应用完全走原 `FILL` 路径，只有景主题（`app_theme.cpp` 设浅 `#D8E4EA` / 深 `#2E3C48`）启用新底色；`pad_x=4.0`、`pad_y=1.5`、圆角 `4.0` 仅作用于 `fill_inline_code_rect` 外扩绘制框，绝不进入 measure，满足 `test_document.cpp` 硬断言「inline-code background does not affect text layout」（`mono.width/height/line_count == inline.width/height/line_count`）；字色在景层 `polish_entry_code_headers` 中仅原地改 `inline_code` run 的 `color = ThemeColor::accent`、`underline=false`（沿用已有 `const_cast<DocumentRun&>` 模式不增删 `std::span` 元素，不碰 `mono`/`inline_code` 布尔标志，避开 `markdown_test.cpp` 断言），形成浅冷灰青底配深青瓷字、深灰蓝底配亮青瓷字的辨识度组合。
  - **空态统一绘制（零 World ID / 零 status 文案变更）**：`draw_entries_view` 在 `no_entries` 时 `height = viewport.height`（保持 `max_scroll=0` 不出滚动条），在原 `area.content` 分支直接调文件内 `draw_empty_state`（不再画左上角 `empty_document` 单行灰字）：中栏 conversation 画 `accent_soft` 徽章 + `sparkles` + 主标题「今天想做点什么？」+ 原 `empty_text` 副标题 + 三个自适应宽度 `fill` 扁平能力信息块（窄视口 <540 或高度 <360 自动省略信息块防挤压）；右栏 system 实时流画居中 `list-ordered` 徽章 + 按像素省略截断的原 `empty_text`。`app_composer.cpp` 右栏终端卡片空态在原三行**原封不动的文案字符串**上方加 `fill` 圆角徽章 + `keyboard` 图标（内置 84 个图标里**没有 terminal/square-terminal/activity/file-code**，画图标前必须先 grep `build/generated/libliui_icon_data.cpp` 确认存在，终端/命令语义可用 `keyboard` 替代），标题色升 `text`、说明保持 `text_dim`/`faint`。
  - **第 12 批验证**：增量构建 `libliui_jing` 与 `libliui_ui_canvas_test` 零新增警告、`include/` 零改动；定点 CTest `ui.canvas_c`（含 test_document inline-code 排版不变断言）、`ui.document_flow`、`jing.markdown` 全部 Passed（`ui.document_image` 为自身条件 Skip）；后台虚拟 KWin 下 render、contract、smoke、process_fold、atspi、session_delete、agency(PNG) 共 7 项定点脚本全部 rc=0 零 SKIP；浅深色实拍+PIL 像素实测确认 inline code 胶囊与青瓷字色清晰。
  - **小坑备忘**：`app_composer.cpp` 未引入 `libliui::ui::IconDesc` 头，直接用 `canvas.draw_icon(name, rect, color)` 成员方法（`include/libliui/ui/canvas.hpp:145`）即可画内置图标无需额外头文件；`ui.document_image` CTest 是测试自身条件 Skip（非失败），inline code 排版契约由 `ui.canvas_c`（链接 `libliui_ui_canvas_test`，内含 `test_document.cpp`）覆盖。
- 景中栏错误/提示语义分层、上下文进度收口与顶栏加载指示（2027-01-01，UI 精致化长期目标第 11 批）：
  - **前人经验来源（动手前调研）**：① 《ChatGPT 错误状态组件 —— 语义降级与情绪权重混乱》<https://cloud.tencent.com.cn/developer/article/2685170>——「问题不在用红过多，而在于红色仅传递情绪，缺失对错误性质（致命/可重试/临时/降级）、严重程度与用户行动的语义表达；视觉呈现应是语义的自然映射，而非默认容器」——精准对应景原先把 HTTP 401 硬故障、联网降级提示、输出截断提示、内容安全提示、远端断连、会话锁定全部硬编码标题为「注意」并画成无框红字标题+黑正文裸排的现象；② Apple HIG《Progress indicators》<https://developer.apple.com/design/human-interface-guidelines/progress-indicators> 与 AWS Builder Center《Stop Treating a Spinner as a Default》<https://builder.aws.com/content/3M2CqltW6KlyigfOOolCKaohj0D>——加载反馈要传达真实进行中的状态、避免无信息量的伪占位——对应原首字节浮在视口底部的 280px 宽 12px 圆角框里画两根 Skeleton 假灰条，且实际遮挡刚发出的最后一条用户消息。
  - **双级 Callout 语义卡**：`ErrorEntrySeverity { failure, notice }` 纯函数分级（`title` 含「提示」或正文含「联网模式提示/输出截断提示/会话已锁定/已自动降级」为 notice，兼容数据库里历史 `title=="注意"` 的旧记录）；`error_event_title` 在 4 处源头（前台、后台回合、远端断连、main.cpp）保留真实 `event.title`（空或「景」时按正文归类为「会话锁定提示/凭据未配置/出错了」，断连显式「连接已断开」）；`error_entry_display_title` 渲染兜底让历史「注意」记录也显示友好标题。排版在 `add_entry_blocks` 通用标题块之前独立分支提前 return，背景外壳在 `draw_entries_view` 用 `card_bg={entry.x+2, entry.y+4, w-12, h-8}` 8px 圆角 + 1px `line` 细边 + 左 3px 竖条 + 左上 14px 图标（`circle-alert`/`info`），文字列 `indent=36`、复制链接用现成 `jing-copy-entry:<id>`（`copy_entry_by_id` 本就不限 kind），`entry_doc_layout_width(error, w) = max(40, w-28)` 一处改动自动保证 measure_flow / position_flow / draw / link_at 四方同源。配色用自定义主题 token：`app_theme.cpp` 新增 `danger_soft`（浅 `#F9E8E7` / 深 `#382526`，与 `accent_soft` `#E0F2EF`/`#193633` 同明度阶梯，支持 ini 覆盖），提示卡复用 `accent_soft`。
  - **上下文进度与加载 Spinner 收口**：原 `y+66` 处悬空的 120×4 `Progress`（硬编码 `window_width-210`）删除，48×4 小进度条并入 Composer 页脚「上下文 X% · tokens」文字左侧（与左页脚文字宽度测量比较防重叠）；删除遮挡消息的首字节底部 Skeleton 浮框，改为 `busy_` 期间中栏顶栏 `status_label` 状态文字左侧画 14×14 `accent` Spinner 并 `request_frame()` 驱动旋转。
  - **踩坑与铁律（务必吸取）**：
    1. **`add_entry_blocks` 内通用标题块陷阱**：`if (tool_entry && ...) {...} else if (!stream_continuation) {通用标题}` 在函数中部，晚于其后的正文代码插入点；自定义条目类型若要独立排版并提前 `return`，分支**必须放在该通用标题块之前**（如 `meta` 分支附近），否则通用标题已先写进 builder，会出现「卡片外旧标题与图标重叠 + 卡片内第二份标题」的双标题错位（首版实测截图抓到）。
    2. **`libliui_ui_theme_custom_color` 长度参数严禁手数**：`"danger_soft"`/`"accent_soft"` 都是 **11** 字符，误传 `10u` 会把 key 截成 `"accent_sof"` 导致返回 `LIBLIUI_RESULT_UNSUPPORTED` 静默走 fallback，深色模式下画出浅色底导致浅色正文完全看不见！必须写 `std::char_traits<char>::length(name)`。
    3. **展示层清洗优于改 agent 错误契约**：假模型/真实 API 的 HTTP JSON 常含 `\uXXXX` 转义，`agent.cpp` 把原始 body 截断拼进「详情：」；在 `app_ui_common.cpp` 展示层用 `prettify_error_body_for_display`（`nlohmann::json::parse(..., nullptr, false)` 提取 `error.message`）即可显示干净中文，不动 `agent.cpp` 字符串契约、不动 `diagnostics->error_detail_excerpt`、不动数据库存储与复制原文（`agent_test` 零影响）。
    4. **LAP 与假模型复测要点**：`lap.attach_client` 返回 `(client, hello)` 元组需解包；景触发真实模型 HTTP 请求需同时给环境变量 `JING_ENDPOINT=http://127.0.0.1:<port>/chat/completions` 和 `JING_API_KEY=test-key`（否则本地直接报「未配置模型凭据」根本不发请求）。
  - **第 11 批验证**：增量构建 libliui_jing 通过且新增代码零警告，零公共头文件变更；jing.markdown CTest Passed；后台虚拟 KWin 下 render、auth_401、web_search、recovery、remote_session、contract、smoke、atspi、agency(PNG) 共 9 项 Python 定点脚本全部 rc=0（零 SKIP）；浅深色实拍确认历史「注意」自动归为提示卡、HTTP 401 真实落库为「出错了」并显示中文详情、顶栏 Spinner 零遮挡、页脚进度条与文字居中。
- 景键盘 Tab 焦点闭环与弹层焦点隔离（2027-01-01，UI 精致化长期目标第 10 批）：
  - **前人经验来源（动手前调研）**：① WAI-ARIA APG《Dialog (Modal) Pattern》<https://www.w3.org/WAI/ARIA/apg/patterns/dialog-modal/>——「模态对话框下方的窗口是惰性的（inert），用户不能与其交互」；② WCAG 2.2 SC 2.4.11 Focus Not Obscured（焦点组件不得被其他内容完全遮挡）与 web.dev《inert 属性》——对应本项目原 `handle_tab_focus_or_escape` 候选直接取全量 `button_bridge_frame_` 且位置排在菜单/弹层键盘分支之前，Tab 会把焦点移到遮罩背后的背景按钮上并可按 Enter invoke 触发背景操作。
  - **根因 1（输入框 Tab 被静默吞掉）**：原 `handle_key` 在 `input_focused_` 时处理完编辑快捷键直接走到底部，`Tab` 因 `event.text` 为空不插文本也不被处理，导致默认聚焦输入框的用户按 Tab 永远留在输入框（实测 `focused_ids` 恒为 `jing.wish`）。现改为输入框/搜索框内按 Tab（无 Ctrl/Alt/Super 修饰）释放文本焦点并移到 Composer 工具行起点（Shift+Tab 到工具行末端），普通 Tab 按 `(floor(y/24), x)` 视觉行列序循环可见按钮。
  - **根因 2（Tab 穿透弹窗与菜单）**：在 `handle_tab_focus_or_escape` 中：菜单/文本菜单打开时 Tab 直接 `return false` 放行给菜单自身键盘处理（在 `handle_overlay_menu_key` 与文本菜单分支中把 Tab 映射为菜单内循环，Shift+Tab 反向）；设置页/四列表弹层打开时 Tab 只收集对应弹层前缀（`jing.jobs.`/`jing.archive.`/`jing.operations.`/`jing.memory.`/`jing.settings.`，自动排除左栏同名不带点主按钮）的候选并在弹窗内循环，无候选时清空背景残留焦点；Enter/Space 若 `focused_control_id` 不属于当前打开弹层则拒绝 invoke 背景按钮。四列表弹层「关闭/停止/打开/重放/删除」与设置页「关闭」按钮补上其真实存在的 World 节点 ID 作为 `action_node`（世界 invoke 动作与鼠标行为同一后端）。
  - **根因 3（视觉焦点环与 World state.focused 不同源）**：手动构造的弹层关闭按钮在屏幕上画出了焦点环，但 World 节点 `state.focused` 为 false；且弹层打开时 `jing.wish` 仍带 `input_focused_` 的 focused flag。修法：`set_dynamic_node` 统一出口为 `id == view_state_.focused_control_id` 的节点注入 `LIBLIUI_AGENCY_NODE_FOCUSED`（所有动态节点经此出口，一处收口全覆盖）；`jing.wish` 的 focused 条件加 `view_state_.focused_control_id.empty()`；弹层内 Tab 时同时释放 `input_focused_`/`search_focused_`；Esc 在按钮焦点下清空 `focused_control_id` 并归还输入框。
  - **七组 LAP 实测全过**：输入框 Tab→`desktop_control`→`permission`→`model`；`model` 按 Enter 打开模型菜单；菜单内 Tab 焦点不穿透；Esc 关菜单焦点留 `jing.model`、再 Esc 归还 `jing.wish`；设置页连续 Tab 只有 `jing.settings.close` 且 Esc 可关；记忆弹层 Tab 只有 `jing.memory.close` 且按 Enter 经 World invoke 关闭弹窗。截图确认青瓷色焦点环在按钮上清晰可见。
  - **第 10 批定点测试**：session_delete（确认框焦点归还）、background_modal、contract、ask、jobs、recovery、smoke、agency(PNG)、atspi 共 9 项在虚拟 KWin 下全部 rc=0（零 SKIP），零公共头文件/ABI 变更。

- 景左栏搜索范围按钮与矩形同源收口（2027-01-01，UI 精致化长期目标第 9 批）：
  - **前人经验来源（调研）**：① UX Patterns Guide《Search scope selector》<https://uxpatternsguide.com/patterns/search-scope-selector/>——「提供可见的、带标签的范围选择器选择搜索语料，切换后即时更新结果摘要」——对应原「全部/当前」只是搜索框外右侧无背景无边框的裸文字块，像框里漏出的两个字；② Chrome《Single-line text overflow》<https://developer.chrome.com/docs/modern-web-guidance/guides/ui-atoms/single-line-overflow>——「单行视觉省略但可访问名保留全文」——已核实 World `jing.session.<id>` 的 `name` 用完整 `summary.title` 未截断，符合规范。
  - **双份矩形公式收口（同源纪律）**：`compute_layout_snapshot` 原来把 `new_chat/fork/export_btn/archive/operations/memory/settings/search_field/session_viewport` 手写了一遍 `Rect{sb_x+...}`，而 draw 与点击用的是另一组 `sidebar_*_rect()`（内部调全局 `sidebar_rect()`），两处公式一旦改一处漏一处就会造成绘制/点击与 World bounds 错位。现抽出 `sidebar_*_rect_in(const Rect &sb)` 纯函数族，无参版本委托 `*_in(sidebar_rect())`、`compute_layout_snapshot` 委托 `*_in(snap.sidebar)`，**共享唯一底层实现**，纯函数无副作用。
  - **窄栏真实重叠隐患修复（源码公式 + 实测验证）**：左栏拖拽最小钳制宽 200px（窗口压缩极限 `max(190,...)`）。旧 `fork`/`export` 宽 64、间距 8、右距 18 时，`export.x = left - 154`，在 left=190 时 `export.x=36` 与「会话」标题右缘约 42 **重叠 6px**（200 时仅余 4px 也很挤）。新几何改宽 56、间距 4、右距 14（右缘与搜索框右缘 `sb.right-14` 对齐），`export.x = left - 130`：200px 时 x=70（距标题 28px 净距）、190px 时 x=60（净距 18px）。`sidebar_search_field_rect` 宽度保持 `search.width-50` 不变（搜索框内 `×` 清除按钮右 28px 热区不受影响）；`scope` 范围按钮改与搜索框等高 34px（44×34）圆角细边胶囊，选中「当前」用 `accent_soft` 底，基线按 `text_metrics` 精确居中。
  - **实测证据**：持久化键名是 `app_settings.sidebar_width`（不是 `sidebar_width_px`）。在 `sidebar_width=190`（被钳制到最小拖拽 200px）实测 World `jing.export` bounds=`[70,130,56,26]` 与公式完全一致，真实鼠标点击其 bounds 中心成功生成 `.jsonl` 与 `.html` 导出文件且状态栏为「已导出会话 JSONL/HTML」；另实拍点击范围按钮中心成功切换「全部↔当前」；7 个定点 Python 脚本（contract、agency(PNG)、atspi、smoke、session_delete、parallel、render）在虚拟 KWin 下全部 rc=0 零 SKIP。

- 景中栏 Markdown 表格与代码块头栏精修（2027-01-01，UI 精致化长期目标第 8 批）：
  - **前人经验来源（动手前调研）**：① pi-agent-dashboard《Markdown table styling》提案与规范 <https://github.com/BlackBeltTechnology/pi-agent-dashboard/blob/9524d80b1cac176dbac9139029f580cc6bc8f4ac/openspec/changes/archive/2026-07-14-markdown-table-styling/proposal.md>——「对话流 GFM 表格像平文本：表头与正文背景太接近分不开、无斑马纹导致宽表难扫读；需表头抬升底色+偶数行 banding+8px 圆角裁剪外框」；② ChatGPT iOS DESIGN.md 代码块规范 <https://github.com/Meliwat/awesome-ios-design-md>——「8pt 圆角一体卡 + 顶栏弱灰语言标签 + 中性色 Copy 按钮，不让复制按钮抢眼」。
  - **对应本项目差异判断**：pi-agent 的表头用 elevated 是因它的消息气泡本身更深；景的助手回复直接在中栏 `surface`（浅 `#F8FAFB` / 深 `#161C22`）上无框绘制，故表头若用 `elevated`（纯白）在浅色下会隐形，必须选用 `ThemeColor::fill`（浅 `#EDF2F5` / 深 `#232D36`）——按自身场景选 token，不盲抄别家 token 名。
  - **重要渲染铁律（实测像素数据证实）**：在文档/表格绘制链路中**不要画低 alpha 半透明背景色块做条纹**！本次首版用 `TEXT` 色 `a=0.035` 画斑马纹并带圆角补方重叠，结果实拍 PIL 测得偶数行 1 为 `(52,56,60)`、偶数行 2 为 `(69,73,77)`——半透明色在文档离屏/缓存合成链路中被多次累加导致逐行不一致；而**不透明色（`a=1.0`）画多少次都不变**（表头 `fill` 实测 `(35,45,54)` 精确无误）。改为在 CPU 侧把 `SURFACE` 与 `FILL` 按 **0.55:0.45 预混成 `a=1.0` 不透明色**，实测深浅两行斑马纹像素均精确等于预混值（深 `(28,36,43)`、浅柔和灰）。
  - **实现（零公共头文件/ABI 变更）**：`src/ui/public/document_table.cpp` 的 `libliui_ui_document_table_draw` 在 `push_clip` 后、单元格内容与 `selected` 覆盖之前绘制表头底色与偶数行（r=2,4…）斑马纹（有纵向跨行合并时退化为按非覆盖单元格画表头底色防跨行错位），分隔线之后画 8px 圆角 `LINE` 细外框；`src/ui/public/markdown.cpp` 表格 `pad_x/pad_y` 从 8/4 调到 10/6，代码块「复制代码」run 颜色由 `kAccent` 弱化为 `kTextDim`（保留 run_count、`text`、`link` 字符串与公共 `underline` 契约完全不变；景界面无下划线继续由景层 `polish_entry_code_headers` 设置 `underline=false` 实现——注意 `markdown_test.cpp:352` 硬断言公共 `underline` 为 true，公共层不能直接去掉 underline）。
  - **第 8 批验证结果**：增量构建 `libliui_ui` 与 `libliui_jing` 通过零新增警告；定点 CTest `jing.markdown`、`ui.canvas_c`（含 `document_table_failures`）最终 Passed，Python 定点 `render`（最终二进制复测 rc=0）、`smoke`、`contract`、`process_fold`、`agency(PNG)` 全部 rc=0（零 SKIP）；浅深色实拍 + PIL 像素实测确认表头分离、斑马纹每行精确一致且复制链接弱灰无下划线。

- 景弹层双主题三级明度阶梯统一（2027-01-01，UI 精致化长期目标第 7 批）：
  - **前人经验来源（动手前调研）**：① cc-skills《Dark mode and theming》<https://raw.githubusercontent.com/samber/cc-skills/HEAD/skills/frontend-design-deslop/references/dark-mode.md>——「深色不是浅色的反色；绝不用纯黑底（L8–12%）与纯白字；**Elevation via lightness**：越深底层越暗，cards 抬升一档、modals 抬到更高档（每级明度 +3~4），阴影为辅；深色边框应比所在表面略亮」；② ai-toolkit《Design System Compliance Check》<https://raw.githubusercontent.com/ravnhq/ai-toolkit/main/skills/design/design-variations/references/design-system-compliance.md>（间距 4/8 尺度、内边距对称、同层级深度策略一致）。
  - **对应本项目真问题**：青瓷色板中 `bg=#10151A`、`surface=#161C22`（中栏主底）、`elevated=#1D252D`、`fill=#232D36`、`surface_edge=#2A3641`。第 2 批列表弹层、第 1 批设置页右画布与第 6 批提问卡外框都填了 `bg`，浅色下「外灰 `#F1F4F6` 内白 `#FFFFFF`」很美，但深色下弹层底色 `#10151A` 比它盖着的中栏 `#161C22` 还暗，实拍像凹下去的黑窟窿、内卡浮在黑坑上；且 `line=#222C35` 一旦内卡用更亮底色后分隔线会隐形。
  - **实现（只改色 token 不改任何几何矩形，draw/命中/World bounds 零变动）**：在 `app_ui_common.hpp` 加 `jing_theme_is_dark`（按 `theme.color(bg)` 实际 RGB 和 < 1.5 判定，兼容自定义 `theme.ini`）与三个 token 映射 `jing_dialog_bg_token`（深 `elevated` / 浅 `bg`）、`jing_dialog_card_token`（深 `fill` / 浅 `elevated`）、`jing_dialog_card_edge_token`（深 `surface_edge` / 浅 `line`）。应用于 `draw_list_dialog_chrome` / `draw_list_card_box`（四个列表弹层及其全部内卡、5 处内分隔线）、提问卡外框与选项卡及序号块（序号块底色用 `jing_dialog_bg_token` 保证在 `fill` 内卡上仍有对比）、设置页右侧内容画布（补一块 `jing_dialog_bg_token` 填充，左侧导航保留 `bg` 退后）与 `card_box` / `row_sep`。浅色像素完全不变；深色形成 `surface #161C22 → 弹层 elevated #1D252D → 内卡 fill #232D36` 的三级抬升阶梯。
  - **其他扫描确认项**：全项目 `canvas.fill/stroke` 圆角 >=14 处仅剩我们统一过的 14px 弹层外框（无 16/18/20 大圆角残留）；`core::Color{1,1,1,1}` 那处是 `draw_texture` 不染色乘子而非背景色；`hit.underline=true` 是搜索关键词命中高亮而非普通链接下划线，均保持不动。
  - **后台进程清理教训（勿用 `pkill -f 模式串` 杀当前 shell 所在组）**：`job_kill` 停后台任务只杀外层 bash 时，内部 `timeout kwin_wayland --exit-with-session` 子进程可能残留继续跑测试；清理时若写 `pkill -f "串"` 且该串也出现在当前 `bash -c` 命令行里，会把自己 shell 一并杀掉。安全做法：用 `pkill -f` 时把首字符放进字符类（如 `pkill -f "[j]ing-vk-p7tests"`）使命令行自身不匹配，或按精确 PID kill 并 `pgrep -a kwin_wayland` 复核（确认用户桌面 `wayland-1` 不受影响）。
  - **第 7 批验证结果**：增量构建通过零新增警告；contract、host_add、ask、jobs、recovery、session_delete、smoke、agency(PNG)、atspi 共 9 项在虚拟 KWin 下全部 rc=0（零 SKIP）；浅深色实拍确认浅色无退化、深色三级抬升成立。

- 景提问卡与重命名会话对话框收官精修（2027-01-01，UI 精致化长期目标第 6 批）：
  - **前人经验来源（公开规范调研）**：① Apple HIG《Alerts》<https://developer.apple.com/design/human-interface-guidelines/alerts.md>——「标题+可选说明+按钮栏，主按钮居右」——对应重命名框将「保存」放最右、「取消」紧邻其左、快捷键提示移到左侧按钮栏共线；
    ② AVI 2022《HotkeyOnTheLeft》快捷键 cue 位置与对齐研究 <https://hal.sorbonne-universite.fr/hal-03669928v1/file/AVI2022_HotkeyOnTheLeft%20%281%29.pdf>——「快捷键 cue 置于命令名左侧且左对齐更符合视觉搜索顺序」——对应选项序号小块放标题左侧 `row.x+12` 与「数字键选择」呼应，替代字符串 `1. ` 前缀；
    ③ Figure-Ground 层级线索原则（阴影/明度/对比多线索分离前景背景）——对应提问卡改 0.38 轻遮罩 + `bg` 浅灰画布底 + `elevated` 白选项卡 + `line` 细边的多线索分层，彻底淘汰 0.58 浓黑遮罩与 20px 大圆角。
  - **收官优先级②最后两块旧式浓黑模态**：至此全界面 `0.58` 浓黑自绘遮罩清零（此前确认框、四列表弹层已换 0.38）。重命名框 420×212、输入框 36 高、64px 底部分隔按钮栏（32px 按钮）且光标由写死 `+12` 改 `theme_->metric(field_pad_x)` 同源（修掉偏左 2px）；
  - **提问卡几何与绘制同源**：`question_row_height` 改为含 8px 间距的步距（有描述 68→卡高 60、无描述 48→卡高 40），选项卡 `question_option_rect` 同时驱动绘制行背景/hover、点击命中与 World `jing.question.option.i` bounds；根治原 38px 居中灰胶囊按钮下方夹缝 `row.y+52` 画描述字被下一行按钮挤住的问题。底部 `question_text_rect`（高 36）与 `question_submit_rect`（104×36 primary）同高对齐，「跳过」固定右下（88×32）不随其他状态位移。所有 `jing.question*` ID/value/action 与数字键/Esc/Enter 键盘行为不变。
  - **脚本纪律教训（切片替换误删相邻函数）**：用 `slice_rep(start_sig, end_sig)` 替换连续函数区时，start 与 end 之间若夹有其他不相关函数会被一并吞掉（本次误删了位于中间的 `delete_session_*` 四个确认框几何函数导致链接 undefined，已从 HEAD 精确补回并全测通过）。以后切片前必须先列出 `[start, end)` 区间内的全部函数签名核对，或将替换单元缩到单个完整函数的花括号配对区间。

- 景目标条、文本右键菜单与 Tooltip/Toast 精修（2027-01-01，UI 精致化长期目标第 5 批）：
  - **前人经验来源（动手前调研）**：① bisheng 组件库《文字提示 Tooltip》规范 <https://github.com/dataelement/bisheng/blob/main/src/frontend/packages/ui/docs/%E7%BB%84%E4%BB%B6-Tooltip%E6%96%87%E5%AD%97%E6%8F%90%E7%A4%BA.md>
    ——「Tooltip 应用高反差实色底配反色字，一眼认出是提示而非页面按钮/内容；单 icon 按钮应配 Tooltip」——对应原 Tooltip 白底 elevated + 细边浮在分段白按钮上像一个小按钮且盖住「实时流」标签的现象；
    本项目景内仅有的 2 个 `draw_icon_button`（右栏折叠、会话行 `⋯`）此前已配 Tooltip，覆盖良好；现改为 `fill=THEME_COLOR_TEXT`、`text=THEME_COLOR_BG` 的 token 反转高反差胶囊（浅色深墨底白字、深色浅灰底深墨字），尺寸公式不变。
  - **Siemens IX / SSW Toast 规范**：<https://github.com/siemens/ix-docs/blob/main/docs/components/toast/guide.md>——「Toast 占极小面积、数秒消失、不打断工作流」——保留右下角逐行向上 8px 叠放（不占 Composer 发送位），补长文本像素宽省略号截断（注意 `ToastDesc.text` 为 `string_view`，截断缓冲必须声明在循环体内活到 `measure_toast`/`draw_toast` 之后）。
  - **重大交互 Bug 根治（文本右键菜单按键穿透误发送）**：原 `handle_key` 文本菜单分支关闭菜单后未 `return`，按 Enter 会穿透到下方 `input_focused_` 分支执行 `send_wish()` 把草稿发出，按 Backspace/Ctrl+V 会直接改草稿；鼠标 move 也穿透到选区。现改为菜单打开期间所有按键隔离消费（Up/Down 跳禁用项循环、Enter/Space 执行焦点项或无焦点时仅关菜单、其它键仅关菜单绝不透传），鼠标 move 只刷新行 hover 并 `return`；已在虚拟 KWin 脚本实测 `draft preserved = True, status = 待命`。
  - **文本菜单视觉对齐 `ui::Menu`（自绘规格同步，不改公共 menu 组件）**：padding 6、行高 34（步距 34 无死缝）、`item_rect` 同时驱动行背景绘制/鼠标 hover/点击命中；圆角 10、双层阴影（y+6 blur24 / y+1.5 blur4）、`surface_edge` 细边、图标 `row.x+10` 16×16、文字 `row.x+36` label；用 `place_floating(prefer_below=true)` 在光标附近上下翻转，取代原硬 `clamp` 贴死屏幕底边。
  - **内置图标查证方法**：图标表在构建生成文件 `build/generated/libliui_icon_data.cpp` 的 `icon_sources[]`（共 84 个，非 `src/core/detail/text/icons.cpp`）；没有 `undo/scissors/paste/git-branch` 等图标，只有 `rotate-ccw`（撤销）、`refresh-cw`（重做）、`copy`、`square-check`（全选）、`corner-down-right`（分支）、`square-pen`（编辑）、`download`（导出）可用，无贴切图标的项留空让文字按同一 x 对齐，绝不传不存在的图标名。
  - **目标条精修**：`goal_strip_height` 52→58；标题行「状态小圆点 + 正文 label + 状态 `Badge` + `text_dim` caption 轮次」（去掉整行 accent/danger 彩字），副标题改 `caption` 并按右侧按钮实际位置像素截断；右侧 `toggle`（secondary）/`clear`（ghost）高 26→28 且用 `(strip.height-28)/2` 垂直居中，rect 改动被 draw/点击/World 自动同源。
  - **第 5 批验证结果**：增量构建 libliui_ui 与 libliui_jing 通过（新增代码零警告）；ctest 精确点名 ui.menu_geometry、ui.button_wayland（虚拟 KWin 内实跑 Passed 非 Skipped）与 goal、contract、smoke、render、agency(PNG)、atspi、background_modal、session_delete、process_fold 共 11 项全部 rc=0（日志核查零 SKIP）；虚拟 KWin 实拍验证 active/paused 目标条、文本菜单鼠标 hover 与键盘焦点环、Enter 不穿透误发送（draft preserved=True）、深浅色 Tooltip 与叠放 Toast。

- 景底部 Composer 与右栏终端卡片精修（2027-01-01，UI 精致化长期目标第 4 批）：
  - **前人经验来源（动手前调研）**：① ChatGPT 设计拆解 `trickster/.../ui.md`
    <https://github.com/stepzme/trickster/blob/5195bfa38d41421f1b0efdcae103a7fe530d2060/styles/68d5502dde17fa5397eda728/ui.md>
    ——「持久圆角输入卡 + 紧凑单色线性图标控件，颜色只承载状态不装饰外壳；placeholder 与快捷键提示用中灰」——对应原 Composer 工具行
    两个灰胶囊 + 一个透明按钮质感混杂、模型胶囊 232px 过宽、底部页脚把权限长句重复一遍且基线距窗口底边仅 10px（字底仅约 7px）。
    ② t3code PR #53826 <https://source.tanstack.com/@pingdotgg/t3code/pull/53826>——「短输入与动作紧凑同排、动作控件收敛」——对应 Composer 工具行改 30px 高紧凑按钮并按契约顺序「控制 → 权限 → 模型 …… 发送」排布。
    ③ Vela issue #1116 <https://github.com/glows777/Vela/issues/1116>——「Chat/Terminal 切换时底部 prompt 被裁切、布局尺寸变动引发滚动错位」——
    对应右栏调整 `system_rect()` 顶部偏移（`y+90→y+102`）时保持视口底边（`panel.bottom-12`）不变，且绘制/命中/滚动/World 全部共用 `system_rect()` 纯函数。
  - **顺手根治的 4 个真实几何/渲染缺陷（源码与放大实拍双重验证）**：
    1) 工具折叠卡摘要原先按 `right_width()` 虚高 40px 估算预算且未按 Badge 文案扣宽，「运行中」宽 Badge 时摘要 `…` 直接压到 `>` chevron 上——改为按
       真实视口宽 `view_w - scrollbar_thickness` + 实际 Badge 文案估算宽 + chevron 宽计算像素预算截断；
    2) 工具卡正文折行右边界比 `card_bg` 右边缘宽 10px（普通块右边界恒等于 `max_width`，只有左 `indent` 参数）导致满行顶到卡片右边框，且折叠标题 indent=12+14=26
       比正文 0+14=14 深 12px——新增 `entry_doc_layout_width(kind, content_width)` 纯函数统一 `measure_flow` / `position_flow` / `link_at` / `draw_document`
       四处折行宽度（tool 为 `content_width-16`），`card_bg` 左右对称缩 2px、文本 indent 统一为 14，左右内边距精确对称 12px，折叠/展开标题左缘一致；
    3) 终端输入框光标 x 写死 `l.input.x + 11`，而 `draw_text_field` 文字起点是 `field_pad_x`（默认 14，可用 `theme_->metric(ThemeMetric::field_pad_x)` 读真值）——已同源；
    4) 右栏分段控件原 y=`panel.y+50` 与标题 label 框（y+22 高 32 底为 y+54）**重叠 4px**，折叠按钮 `width-214` 漂在「系统」与「作业」中间，「实时」装饰字与 busy 停止位重叠——
       改为标题框 y+22、分段 y+62（净间距 8px）、列表视口 y+102；折叠按钮固定右上（`width-44, y+24`）、「作业」固定次右（`width-124, y+24`，不随 busy 位移），
       busy「停止」固定出现在「作业」左侧（Fitts 定律：常驻按钮位置不随临时状态移动），删除孤立亮青「实时」装饰字。
  - **其他统一**：Composer 外框圆角 18→12，工具行三辅助按钮统一 `ghost`（菜单打开或 `full_access` 权限用 `tonal` 高亮），发送按钮 30 高 80 宽；底部页脚去掉重复的权限长句与 `/compact`，
    只留 `Enter 发送 · Shift+Enter 换行`（busy 时 `Enter 追加排队 · Shift+Enter 换行`）弱化为 `faint`；终端输出改 `code_bg` 底 + `LIBLIUI_TEXT_STYLE_MONO` 等宽字 + 左 3px accent 状态竖条，
    命令标题把字面 `\n` 折叠为空格，空态改为视口内居中三行文案；所有 World 节点 ID、文案 action 与 invoke 行为不变，零公共 ABI 变更。
  - **二次实拍迭代补充（左对齐紧凑工具行落地）**：公共 `menu_button_draw` 把完整 `rect` 交给 `button_draw` 全宽居中后再在最右叠画 chevron，
    导致紧凑 ghost 按钮内容左缩约 36px、按钮间视觉间距失控；为此在应用层 `draw_tracked_menu_button`（仅模型/权限两处使用，未改公共组件）改为用空 label/icon 的
    `ButtonDesc` 调 `draw_button` 画原样背景与状态色，再自绘左对齐 icon（`x+12`）、文字（`x+34`，可用宽恒为 `rect.width-68`）与右侧 chevron（`x+width-26`）；
    按钮宽由 `sync_composer_metrics`（在 `draw` 中位于 `compute_layout_snapshot` **之前**执行，内部用 `frame_core_canvas_` 实测 label 宽）写入 `view_state_` 缓存，
    `composer_toolbar_rects_for_metrics` 按 `label_px + 72` 紧凑计算（文字可用宽 `rect.width-68` 比实测字宽多 4px 富余，避免 `fit_text_to_width` 在临界等宽时误截末字）。
  - **FE 契约红线（实测 test_jing_agency.py 拦截确认）**：工具行按钮左到右顺序必须保持「控制(desktop_control) → 权限(permission) → 模型(model)」，最右「发送(send)」；
    `test_jing_agency.py` 硬断言 `desktop_control.bounds.x < permission.bounds.x`。曾因把模型移到最左导致 agency rc=1，恢复契约顺序后重测通过。
  - **第 4 批验证结果**：增量构建通过；contract、smoke、render、scroll、agency(PNG)、atspi、process_fold、background_modal、jobs、stream 与 CTest button 共 11 个定点项全部 rc=0（零 SKIP）。

- 景中栏消息卡片与审批吸底卡片精修（2027-01-01，UI 精致化长期目标第 3 批）：
  - **前人经验来源（动手前调研）**：① yetone/alma 复盘 #653《The push did not say which command》
    <https://github.com/yetone/alma/blob/95894901c6fb24366683bb98f5c90a8e99a6aba4/postmortem/653-the-push-did-not-say-which-command.md>
    ——「审批提示只说需不需要确认而不突出具体命令会导致误批；审批主体必须让人一眼看清被阻塞的命令与后果」——对应本项目原审批卡用 1.5px 亮青
    全框描边与标题抢注意力、命令却用普通 body 小字放在 106px 空框里；② macOS HIG 按钮布局与 Claude Code 权限提示选项分层
    <https://code.claude.com/docs/zh-CN/permissions>（默认主操作放最右，次要/范围性授权放左侧）——对应原审批卡「拒绝」放在最右、「允许执行」挤在左边；
    ③ cmux《How chatgpt.com folds a finished turn》<https://github.com/manaflow-ai/cmux/blob/7200e98d1f0e6cde772873014dced052dc265c5e/docs/design/chatgpt-turn-fold.md>
    ——「完成的思考/回合折叠为安静的一行摘要」——对应思考折叠外壳从与气泡同色灰底改为 elevated 白卡细边，与用户浅灰气泡分层。
  - **实现要点（文案与 ID 全保留）**：审批卡高 232、去掉 1.5px accent 粗描边改 border 细边 + 左侧 3px accent 状态竖条；命令框用自定义 code_bg 冷灰底 +
    mono 等宽字体重心突出命令本身（DocumentRun.mono=true）；底部按钮栏 y 分隔线在 panel.bottom-64、按钮高 32 在 y+panel.height-48 精确居中；
    按钮顺序改为左「本会话记住」「本回合全部允许」…右「拒绝」「允许执行」（主按钮最右，k 缩放防窄窗重叠，所有 rect 引用仅 draw/hit/World 三处无 Tab 顺序依赖）。
  - **代码块与链接**：polish_entry_code_headers 恢复 spacing_after=spacing_before=0 无缝一体卡（head pad_y=7.5 使框下边缘不再贴字），复制代码保持无下划线；
    复制/导出链接与「展开完整输出」链接改无下划线、颜色 text_dim（link 点击保留，测试不按颜色定位）；工具卡片与思考折叠卡外壳从 fill 改 elevated 白卡，
    用户消息保持 fill 浅灰气泡——形成「用户灰气泡 / 白卡折叠与工具 / 无框正文」三级层次。严禁改 status 文案「已展开工具条目」（test_jing_render.py 依赖）。
  - **第 3 批验证结果**：增量构建通过；smoke、render（工具展开与像素链路）、process_fold、background_modal、contract、agency(PNG)、atspi 共 7 个脚本在虚拟 KWin 下全部 rc=0（无 SKIP）。
- 景前端侧栏/分栏改造的前人经验与内置组件/图标事实（2027-01-01 `FE-04` 前调研）：
  - **内置图标真实名称表在 `src/core/detail/text/icons.cpp` 引用的 `icon_sources`（构建产物
    `build-jing-release/generated/libliui_icon_data.cpp`）**，不在 `icon.h`（`icon.h` 无名称枚举）。共 85 个有效字符串名：
    `plus`、`search`、`x`、`settings`、`folder`、`list-ordered`、`sparkles`、`message-square`、`message-circle`、
    `corner-down-right`、`ellipsis`、`chevron-down`、`chevron-right`、`send`、`square`、`copy`、`check`、`pencil`、
    `trash`、`pin`、`history`、`clock`、`info`、`circle-alert`、`triangle-alert`、`refresh-cw`、`panel-bottom`、`panel-top` 等。
    **禁止猜名**（如 `git-branch`/`archive`/`wrench`/`shield` 不在内置表中！），缺图标时按方案 §10.7 在应用层自绘或运行时 SVG 注册。
  - **`ui::List` 源码事实（`src/ui/public/list.cpp`）**：行高固定 `48px`、面板 `list_padding=8px`、`row_padding=8px`、
    `icon_size=20px`、`icon_gap=10px`；面板自绘 `shadow`+`ELEVATED` 圆角底+描边并对整个 `rect` `push_clip`；选中行是
    **`ACCENT` 实心填充 + `ON_ACCENT` 文字**，hover 行用 `HOVER` 色；行内文本用 `libliui_ui_canvas_draw_text` **不做省略号截断**
    （超长会一路画到面板右边缘才被裁！），所以宿主必须按 `max_w = rect.width - 62`（有左 icon 时）自行测量截断补 `…`；
    `text_x` 相对 `rect.x` 偏移为 `8+8+20+10 = 46px`（有 icon 时）。`hit_list` 内部索引基于 `rect.y + 8` 起每 48px 一行。
    **虚拟化用法**：景会话列表含分组 header（30px）与分支树，采用“按 header 分段、每段只把可视窗口（含上下 1 行缓冲）的会话子集
    传给 `draw_list`”：令 `list_rect.y = first_visible_row_screen_y - 8`、`list_rect.height = subset_n*48 + 16`，则第 k 行屏幕 y
    恰好是 `first_row_screen_y + k*48`，与 `sidebar_session_at`（按 `item.height` 累加，`row.height` 改 48）和 `jing.session.<id>`
    World bounds **像素级一致**，同时不破坏 O(可视行数) 渲染复杂度。
  - **`ui::SearchField` 源码事实（`search_field.cpp`）**：自绘左侧 `search` 图标（16px）与有值时右侧 `x` 图标，文本起点 `text_x = rect.x + 12 + 16 + 8 = rect.x + 36`；**自己不画光标 caret**！宿主换 `SearchField` 时必须保留原 caret 绘制并把 caret 的 `pad` 改为 `36.0f`（同时保留 `search_caret_rect_` 更新，IME 候选窗定位 `app_composer.cpp` 依赖它）；外层套 `push_clip(field)` 防长文本越界。
  - **分栏/侧栏前人踩坑经验（必须遵守）**：
    - [Serein PR #1722](https://github.com/ViceVerse-cz/Serein/pull/1722)：① 分栏宽度只存内存不持久化会重启丢失；② **窗口拉窄再拉宽会丢失拖拽宽度**——根因是窄窗 clamp 后的值覆盖了偏好值；③ **原地按住不动不应覆盖保存值**。本项目对策：`view_state_.sidebar_width_px`/`right_width_px` 只存用户偏好原值，窄窗 clamp 只在纯函数 `resolve_column_pair_for` 返回临时生效值**绝不回写偏好值**；拖拽记录 `moved`（位移 >2px）且只在 `release` 时写一次 `app_settings`，拖动中不写 SQLite。
    - [Agentero PR #1346](https://github.com/poco-ai/Agentero/pull/1346)：左右分隔线拖拽必须按句柄隔离（拖左不改右偏好宽度），双击分隔条应回退真正默认宽度（我们双击 handle 置 override 为 0 并持久化 `"0"`）。
    - [NodeGX PNL-003](https://raw.githubusercontent.com/The-Low-Code-Foundation/NodeGX/e0bd5309e962a8399518c191fea7983b4f701ae8/dev-docs/tasks/phase-25-side-panel/PNL-003-NOTES.md)：宽度多 owner（组件 state / CSS min-width / splitter props）会导致点别处按钮宽度跳回。本项目对策：所有三栏矩形（`sidebar_rect_for`/`center_rect_for`/`right_rect_for`/`compute_layout_snapshot`）统一走 `resolve_column_pair_for`，`prepare_frame_data` 帧首把 `view_state_` 同步到 `set_column_width_overrides` 供无参布局函数读取，保证绘制、点击、World 三方严格同源。
    - [fibo 侧栏 ADR](https://raw.githubusercontent.com/majiayu000/fibo/refs/heads/main/docs/decisions/2026-11-06-sidebar-rows-scroll.md)：侧栏会话列表保持**整列单一滚动 owner**（不做分组内嵌滚动框导致滚轮卡框），只渲染视口内行。
    - `Splitter` 底层（`src/ui/public/splitter.cpp`）：`thickness` 默认 8（我们取 `4.0f` 细条），`hit_splitter` 自带 `half_slop` 热区外扩至至少 8px 宽；`splitter_drag_ratio` 公式为 `((x-area.x) - thickness/2)/(area.width-thickness)`（已对齐把手中心），与布局时 `ratio = (left_w - thickness/2)/(area.width-thickness)` 严格互逆，拖拽把手中心不跳变。
- 目标机 `note` 提权与打包实测现场（2027-01-01 已打通安装链路）：
  - `note` 的 sudo 密码文件在本机 **`/home/wrz/.secrets/note-sudo`**（同目录另有 `mac-wrz-sudo` 是 Mac 的勿混用）。
    用法：本机 Python `open('/home/wrz/.secrets/note-sudo').read().strip()` 后通过
    `subprocess.run(['ssh', 'note', 'sudo -S -p "" ...'], input=(pw+'\n').encode(), capture_output=True)` 传入 stdin；
    **绝不把密码写入 argv、stderr/stdout 打印、日志或仓库**。
  - **已完成一次标准安装实测**：用 commit `35616ce`（含全部 DS-A/B/C 与 ARCH）经 `makepkg` 干净打包两包，scp 到
    `note:/home/wrz/jing-pkg-test-35616ce/` 核对 sha256，停 `libliui-jing-rpc`/`libliui-unixd` 用户服务后同一条
    `sudo -S pacman -U --noconfirm` 同装两包（rc=0）并重启服务均 active。真机实测（独立临时 `JING_STATE_DIR`）：
    `printf note-ok` shell 工具执行成功、同会话第 2 轮发纯蓝 PNG `image_path` 回答 `蓝色`（验证含工具历史的回传 200）、
    `read_only` 下 Landlock 写重定向被内核拒绝未生成文件（`note` 内核 7.3.11、Landlock ABI=11）；清理了全部临时状态与凭据副本。
  - **注意凭据差异**：`note` 本地原有的 `deepseek-account.json` token 已过期（401 `invalid dsh token`，在 note 顺带验证了
    新二进制 `DS-A5` 的 401 中文提示准确）；本机 `/home/wrz/.local/state/libliui/jing/deepseek-account.json` 的 token 当前有效
    （本机实测回复正常），在 `note` 真机冒烟可通过加密 scp 临时复制本机该文件到临时目录使用、用完立即删除临时副本。
  - **【已完成最终终验】**前端 `FE-00`～`FE-12` 全部完成后，已用最终 `main`（commit `009f763`）在干净 `BUILDDIR`/`PKGDEST`/`SRCDEST` 下重新 `makepkg` 打出最终双包（持久备份于 `/home/wrz/jing/pkgs-arch-final/`），在 `note` 正常 `sudo -S pacman -U` 同装两包并重启服务（均 active），并在 `note` 完成终验：后端独立临时 `JING_STATE_DIR` 下 DeepSeek 工具闭环（输出 `note-final-ok`）+ 同会话图片视觉（`蓝色`）+ `read_only` Landlock 写拦截全部通过；并在 `note` **真实 Wayland（`/run/user/1000/wayland-1`）** 下用新装 `/usr/bin/libliui_jing` 运行 `tests/jing/test_jing_contract.py` **rc=0 全过**且用 `scripts/lap` 实拍 GUI 界面确认组件化浅色卡片界面在目标机正常渲染。临时凭据副本、临时状态与测试目录已全部清理，正式服务保持运行。
- 景 `FE-03` 交互状态桥与去 `busy_` 一刀切禁用（2027-01-01）：
  - **统一按钮行为桥**：在 `App` 增加 `draw_tracked_button(canvas, rect, desc, action_node = nullptr)`，把
    `app_window_core.cpp`（36 处）与 `app_panels.cpp`（16 处）全部 52 处 `libliui::ui::draw_button` 改走它；内部登记
    `button_bridge_frame_`（`draw` 开头清空、绘制时按序 push）并按 key（`action_node` 优先，否则按像素矩形拼 key）维护
    `button_states_`（`libliui::ui::BehaviorState`）。`handle_pointer` 入口最前面无条件调 `feed_pointer_to_behavior`
    把鼠标事件构造为 `libliui_ui_event{LIBLIUI_UI_EVENT_POINTER, &pe}` 交官方 `libliui::ui::reduce_behavior` 归约
    `hovered`/`pressed`/`focused`（变化时 `request_frame()`），`draw_tracked_button` 把这些状态位与 `desc.state` 合并后绘制。
  - **`reduce_behavior` 两个必知细节（踩坑已解）**：构造 `libliui_core_pointer_event` **必须设置 `pe.struct_size = sizeof(pe)`**
    （否则 `behavior.cpp:383` 判 `INVALID_ARGUMENT` 静默忽略全部事件！）；`LIBLIUI_CORE_POINTER_MOVE = 0`、ENTER = 1、
    PRESS = 3（用枚举名不要手猜数值）。 hover 测试脚本截图若 sha256 不变需排查 Wayland 遮挡下 `wl_surface.frame` 暂停或测试
    `input.inject` 返回内容。
  - **键盘焦点与 Escape**：`handle_tab_focus_or_escape`（在 `handle_key` 审批/改名 Escape 分支之后调用，不抢审批 Escape）：
    Tab/Shift+Tab 在带 `action_node` 的非 disabled 按钮间循环设 `view_state_.focused_control_id`（`draw_tracked_button` 叠加
    `ButtonState::focused` 使库自动画焦点环），Enter/Space 调 `world_action(this, focused_id, "invoke", nullptr)` 走既有节点动作；
    Escape 依次关模型菜单、权限菜单、会话菜单、非输入态设置面板。
  - **去 `busy_` 一刀切禁用**：`new_chat`/`permission`/`model` 按钮去掉绘制 `disabled` 与 `sync_world` `busy_` 禁用 flag；
    `handle_pointer` 与 `world_action` 的 `jing.model`/`jing.permission` `invoke` 去掉 `if (busy_) return`；`jing.new_chat`
    在本地 busy 时原 `new_conversation` 已支持 `detach_current_turn()` 转后台新建。
  - **busy 时主按钮变“停止”与模型排队**：`send` 在 `busy_` 时 label 为 `停止`、`kind` 为 `danger`（`FE-05` 换图标），鼠标点击与
    World `jing.send` `invoke` 在 busy 时调 `cancel_current_turn()`（保留原 `jing.stop` 节点兼容；键盘 Enter 与 `wish.submit`
    command 仍保留原“追加排队”能力并在提示文案写明）。模型菜单在 busy 时可选模型，因 `Agent::set_model` 写无锁 `settings_`，
    **绝不跨线程直接改运行中 Agent 字段**，而是存 `view_state_.pending_next_model/effort` 并在 `launch_worker` 起 worker 线程前
    在主线程应用持久化（安全生效于下一回合）。权限在 busy 时选择给出状态提示不并发改权限。
- 景统一模型路由快照 `ModelRouteProfile` 与 fallback 原子切换（2027-01-01，`ARCH-2`）：新增导出纯函数
  `resolve_model_route(model, configured_provider, configured_effort)`（`agent.hpp` 声明、`agent.cpp` 非匿名
  namespace 定义）返回 `ModelRouteProfile`（`provider`、`is_kimi`、`send_user_id`、`supports_reminder_role`、
  `supports_document_file`、`supports_web_tools`、`supports_native_title`、映射后的 `reasoning_effort`）。
  路由判定规则：模型 id 以 `kimi-` 开头恒为 Kimi；`configured_provider == "kimi"` 且模型非 `deepseek-` 开头时
  兼容不带 `kimi-` 前缀的自定义 Moonshot 模型 id；**模型 id 优先于旧 `configured_provider`**，使 fallback 在
  Kimi↔DeepSeek 间双向切换都不会被旧 provider 字段带偏（Kimi 的 `none` 思考档位自动映射为 `low`）。
  `build_model_request` 按 `request["model"]` 与 `settings.provider` 调 `resolve_model_route` 推导 `kimi`，
  从而 URL（`kimi_endpoint` vs `endpoint`）与鉴权头（Bearer `kimi_api_key` vs 账号 token/API key）始终与实际
  请求模型一致。`agent.cpp` 原 12 处 `settings_.provider == "kimi"` 裸比较已全部收敛到 `resolve_model_route`
  结构化字段或能力函数。`run_turn_impl` 抽出 `apply_route_request_fields(req, target_model, allow_title)`
  在初次构造请求与**每次 fallback 切换候选模型**时共用，原子设置/清理 `model`、`title`（fallback 不重开）、
  `user_id`、`reasoning_effort`、`prompt_cache_options` 并重建消息与媒体编码。
  Kimi API key 输入框使用统一的 `set_kimi_input_focus`：进入焦点前清除
  search/input/host 焦点，`sync_text_input_state` 必须为其设置独立
  field_id 与 surrounding/cursor，否则 Wayland text-input 焦点仍留在旧
  输入框，表现为无法输入。Kimi 按键分支必须在通用 `return` 前显式处理
  Ctrl+V（调用 `window->request_paste_text()`），否则粘贴快捷键会被吞掉。
- 景工具/unixd 安全调研（2026-12-23）：详见
  `docs/history/JING-SECURITY-RESEARCH-2026-12.md`。已验证 `read_only`/
  `workspace_write` 的只读 shell 自动审批可被恶意 Git 仓库的
  `core.fsmonitor`/`diff.external` 绕过执行命令；远端原子替换临时文件缺
  `O_EXCL`/`O_NOFOLLOW`，工作区/备份路径检查存在 TOCTOU；unixd 以同 UID
  为信任边界、没有路径沙箱，远端 shell 也没有本地 cgroup 限制。2026-12-23
  已按优先级修复：移除 git 只读自动审批；新增 EXCLUSIVE/NOFOLLOW 文件 flags；
  本地/远端原子替换、fsync、锁目录、fs_edit 版本检查与 unixd best-effort
  cgroup 加固；另有 NO_SYMLINKS 的 openat2 路径检查。第二轮已补工作区根
  fd 的 RESOLVE_BENEATH 锚定、服务端 file.stage/file.commit、内容哈希 CAS、
  PRIVATE 创建模式、可选 token gate 与 cgroup 失败关闭。token 是共享
  env token，不能替代不同 UID/网关隔离；不要暴露 unixd socket 给不可信客户端。
- **AT-SPI 多动作验收（2026-12-23，B-783）**：World 显式 `actions` 按顺序
  映射到 AT-SPI Action；不能假定 `do_action(0)` 是 click。UI 投影可能声明
  `focus, click`，测试和客户端必须先用 `get_action_name(index)` 找目标动作再
  调用对应索引；focus 不等于 activate。不要为修复旧测试而重排 World 公共
  动作列表或让显式索引路由到其他动作。
- **Document inline code（2026-12-23，B-784）**：`INLINE_CODE` 是 Document
  的 draw-only run 标志，不能传给核心 text style/shaper。它用原 run 字节范围
  生成逐行圆角底色，不改变布局/命中/选区；代码块仍只用 MONO，不能凭 mono
  同时给块级代码套 inline 背景。
- **Document 表格（2026-12-23，B-785）**：TABLE 是没有直接 run 的结构化块，
  不能落入 RULE 的空块分支；Document 的正常/离屏测量和链接命中必须共享
  DocumentTable 布局。STRETCH 下列宽是权重，available_width 由 Document 按
  当前视口覆盖；单元格居右/居中同时影响绘制和命中。Builder 必须深拷贝回调
  描述符，不能保存解析器临时指针。
- **Markdown 图片与可选扩展（2026-12-23，B-786）**：FOOTNOTES/ADMONITIONS/
  IMAGES 默认关闭。DocumentImage 只保存 source/alt/link 和应用 resolver，不做
  隐式文件/网络 I/O；离屏测量 canvas=null，绘制时返回借用核心 Image。普通段落
  的图片块必须保留前后文本；表格单元格仍走 alt/link 回退。`ui.document_image`
  用真实 Vulkan Image Paint 读回像素，不只检查 resolver 调用。
- **远端 watch/process（2026-12-23，B-787）**：远端 fs_watch 是 Provider 快照
  轮询，必须标记 polling=true，支持递归/create/modify/delete/超时/overflow；
  不冒充 inotify。process_* 通过 unixd process.list/inspect/tree 读取执行主机
  /proc；Agent 与 unixd 共用 `src/unix/process.cpp`。服务不可用或 provider 未实现
  时 fail-closed，不回退本机进程。`jing.remote_fs_edit` 同时覆盖真实 watch 和
  进程路径。
- **原生图片输入（2026-12-23，B-790）**：Agent 历史只保存图片 artifact 引用，
  发送请求副本时才读取并经 media_encoder 编码；base64 不得写入会话历史。
  RPC prompt 用 image_path/image_artifact_id，单图 16 MiB、PNG/JPEG/WebP；
  `JING_MODEL_IMAGE=1` 才启用当前 image_url adapter，未启用/读取失败不得调用
  模型或静默丢图。纯文本 content 保持字符串；真实视觉模型未验证时不得写成
  默认支持。视频/音频/DMA-BUF 仍不在本项范围。
- **功能盘点复核（2026-12-23）**：重新核对 `docs/IMPROVEMENTS.md` 的当前
  待办：IMP-30（真实 KWin/EIS 半自动 smoke）、IMP-31（image 多格式，暂缓）、
  IMP-45（IME 高级状态真实端到端）事实未变；本轮盘点新增 IMP-48（颜色/
  位图字形的轮廓/纹理替代路径）与 IMP-49（景图片输入的真实第三方视觉模型
  端到端验证）。无 Wayland 会话下 `ctest --preset jing-release -j 4` 为
  116 通过、53 按机制 Skipped、0 失败（退出码 0）；有会话的 168/169 基线
  不变，Skipped 不得记为已验证。同步修正 `docs/MULTIMODAL.md` 的重复标题
  与过时 Agent 适配段、`examples/jing/agent_media.hpp` 头注释。
- **底座基础能力优先（2026-12-24，用户调整）**：`docs/IMPROVEMENTS.md`
  优先项改为 IMP-50（UI 公开行为层：控件状态机、测量布局、滚动/手势、自动
  无障碍）、IMP-51（巽为风布局/样式收尾）、IMP-52（巽为风交互/World/AT-SPI/
  C ABI）、IMP-53（GFx 收尾，合并原 IMP-48）、IMP-54（xdg-popup 弹层窗口）。
  原 IMP-30/31/45/49 标为暂缓（当前做可有可无），保留验收文字与复核记录。
- **公开 UI 行为归约（2026-12-24，B-791）**：`ui/behavior.h/.hpp` 复用现有
  UI event，无分配 reducer 只更新调用方状态并返回动作/值变化；不引入第二套
  控件树或语义值副本。button/toggle/slider/select/tabs/segmented 共用状态结构，
  现有测量/绘制描述符不变。50b measured layout/scroll/gesture 与 50c 自动
  无障碍仍是独立后续批次。
- **公开滚动行为（2026-12-24，B-793）**：`scroll_behavior.h/.hpp` 是单轴、
  调用方持有状态的 reducer/advance；touch 通过独立输入指针进入，不改变
  `libliui_ui_event` ABI。wheel/键盘/滚动条即时更新，touch fling 由 advance
  推进；offset clamp 到内容范围，不伪造 overscroll/bounce，二维使用两个实例。
- **巽为风文本覆盖（2026-12-24，B-795）**：Node Style 与 TextSpan 共用
  `TextStyleOverride`，字段必须同步 merge/resolver/cache/JSON/schema。覆盖进入
  core::TextStyle，rich span 继承节点覆盖再应用自身字段；`no_text_style_overrides`
  已移除。flex/grid/虚拟化仍是 IMP-51 后续批次。
- **巽为风 min/max（2026-12-24，B-796）**：Layout 的 min/max Length 同时约束
  测量环境、forced 和最终 Measure；min 冲突优先，max 必须影响文本换行和子布局，
  并纳入 JSON/cache/schema。flex wrap 是独立 B-797，不把两者混成 CSS Flexbox。
- **巽为风 row wrap（2026-12-24，B-797）**：Layout.wrap 的测量与放置必须共用
  WrapLine 分组，gap 同时是主轴与行间距，原始子节点顺序和 layout_exempt 不变；
  不引入 CSS grow/shrink，wrap 行内 Fill 保持 unsupported。no_flex_wrap 已移除。
- **巽为风 grid 跨格（2026-12-24，B-798）**：只有使用 grid_row/grid_column/
  row_span/column_span 才进入独立占用矩阵，旧简单 grid 不变；测量与放置共用
  SpannedGridLayout。非法 span/位置与占用冲突要诊断并确定性回退，不能静默重叠。
- **巽为风 Hug 行高 Fill（2026-12-24，B-799）**：简单/跨格 grid 都先用 Hug
  探针测内容高度，再按行/跨行高度重测真实 Fill 子项；Hug 不创造额外高度，
  不再把这种情况一概报 unsupported。no_grid_fill_height_when_height_hug 已移除。
- **巽为风 scroll 虚拟化（2026-12-24，B-800）**：virtual_item_extent 是显式统一
  主项尺寸；只测量可见/overscan 范围并用 child_boxes 放置，完整 scroll extent、
  动画 offset 与 clamp 保留。非法 extent 回退全量并诊断，未启用时旧路径不变。
- **巽为风交互适配（2026-12-24，B-801）**：xun_interaction.hpp 只把借用的
  SolvedNode 几何、宿主语义值和 BehaviorState 接到公开 behavior/event 层；
  InteractionContext 状态可同步，dispatch 顺序由宿主决定，不创建保留控件树。
  Node/JSON binding、C ABI、World/AT-SPI/LAP 与 why/where 仍是后续批次。
- **巽为风原生交互绑定（2026-12-24，B-802）**：Node/SolvedNode 末尾的
  InteractionBinding 必须同步 cache、interaction_changed diff 和 JSON/schema；
  reduce_node_interaction 只负责归约，语义值与 BehaviorState 仍宿主持有。新增
  字段追加在结构末尾，保持聚合初始化兼容。
- **巽为风通用 C ABI（2026-12-24，B-803）**：`ui/xun.h/.hpp` 的 opaque session
  caller-serialized，持有 Engine/Theme 并统一进入 `xun::json::run_tool`，不复制
  solve/patch/inspect/measure/hit 语义。协议错误仍是 ok:false JSON，C 参数/分配
  错误走 libliui_result；输出由 json_free 释放，请求最多 16 MiB。
- **巽为风 Plan 无障碍/World 投影（2026-12-24，B-804）**：xun_accessibility.hpp
  只投影 Plan 中可见节点，稳定数字 id、父子/角色/动作和宿主状态共用一份快照；
  AT-SPI 与 sync_xun_world 不得各自解释语义。虚拟化 offscreen 不伪造节点，World
  动作继续走 ui_agency dispatch 回宿主。
- **全量复核（2026-12-24，B-791..B-804）**：IMP-50、IMP-51 已完成，IMP-52
  剩 validate why/where。`cmake --build --preset jing-release` 通过；本机无
  Wayland 会话下 `ctest --preset jing-release -j 4` 为 **177 项：124 通过、
  53 按机制 Skipped、0 失败**（修复 `core.llm_api_index` 索引后，退出码 0）。
  静态 review 仍存异议（未改代码）：tabs/segmented 默认等分命中与绘制不等宽/
  proportional 不一致；`InteractionBinding` 无 patch 入口且 item_count 不与
  children 校验；虚拟化压缩 SolvedNode.children 时 selected/item 索引可能
  错位；JSON `row_span` 无上限可触发放大占用矩阵；behavior 键盘未过滤 repeat。
- **以 Agent 判断为准（2026-12-24 用户确认）**：项目是新的、实验性的、
  传统编程未涉及的领域，目标是落地而非商业产品；评审与验收第一标准是
  Agent 能否实际用好（可发现→可执行→可自纠错→可观察→少歧义），兼容与
  稳定性只是方法论，不作冻结目标。solve/patch 能发现的问题不应拖到运行期；
  默认几何、索引、投影必须与绘制/命中的语义一致；为 Agent 好用可做必要的
  不兼容调整，同步快照/索引/契约/测试/文档即可。评审细则见
  `docs/LLM-NATIVE.md` §4.1。
- **巽为风 why/where（2026-12-24，B-805）**：validate、why、where 必须共用
  IndexedPlanNode 索引和可见区域计算；why 解释祖先链、相关诊断、裁剪与重叠，
  where 返回可见矩形交集并按深度排序。scroll 完全离屏不当作错误，交互命中区
  最小 28x28，重叠诊断不重复报告祖先/后代。
- **xdg-popup 基础（2026-12-24，B-806）**：wl::Window 双 role 复用现有渲染与
  输入，不另起 Popup renderer；positioner 默认 X/Y flip/slide/resize，最终位置以
  compositor configure 为准。父 Window 销毁先递归关闭子层，popup_done 走 close。
  B-807 才补 C++ 包装、外部点击/焦点/键盘桥和真实 compositor 验收。
- **xdg-popup 控制与验收（2026-12-24，B-807）**：C++ State 必须登记 popup
  父子关系，父销毁要使存活子对象 handle 失效，移动时更新 owner。PopupController
  只负责外部 press/Escape/popup_done 与焦点恢复回调，不吞菜单导航键。真实 KWin
  smoke 必须 --require-wayland 防止 SKIP 被当通过；默认和约束位置均有实测记录。
- **颜色/位图字形（2026-12-24，B-808）**：Atlas 已有 BGRA 颜色字形纹理与缩放，
  测试必须验证真实非透明、多颜色像素，不能只检查 text_draw 返回 OK。颜色位图
  没有矢量轮廓，outline_supported=false/UNSUPPORTED 是能力边界，不伪造 Path。
- **色彩管理边界（2026-12-24，B-809）**：输出编码测试、协议 image description
  和真实 HDR/ICC 准确度必须分开报告。当前 KWin 仅实测 Display P3 applied；ICC 无
  正向 applied 不伪报。tone mapping 由 compositor 负责，无 YUV 消费者不增加
  color-representation 死 API，set_color_icc 不等于客户端 ICC 像素转换。
- **Material 限制定案（2026-12-25，B-810）**：4 纹理、256B UBO、256 动态
  uniform slots、RGBA16F 单输出和 C4 per-draw 暂缓均有边界/窗口基准支撑；64 项
  负载通过不冒充 256 槽压力测试。没有真实消费者帧预算证据不扩大 ABI，重开条件
  和 LIBLIUI_WINDOW_BENCH_MODES 用法见 MATERIAL.md。
- **掩码与真实帧基准（2026-12-25，B-811）**：CPU record、整段 draw GPU、
  stencil mask GPU、present latency 和 frame interval 必须分开解读，median 与 p95
  都要记录，不能相加伪装总帧时间。当前 64 新几何 p95 未超帧预算，保持同步掩码；
  高分段微基准是重开预警，不把单次主机结果当普遍保证。
- **全量复核（2026-12-25，B-805..B-811）**：IMP-50..54 全部勾选完成，暂缓项
  IMP-30/31/45/49 未变。无 Wayland 会话下 `ctest --preset jing-release -j 4`
  为 **181 项：126 通过、55 按机制 Skipped、0 失败**（修 `core.llm_api_index`
  后，774 符号 / 248 头）。Review 异议：1) popup 的
  `anchor_width/anchor_height` 只拒 `<0`，0 仍可触发 xdg_positioner 协议错误，
  建议拒 `<=0`；2) 上一轮 5 项仍未处理（tabs/segmented 等分命中、
  `InteractionBinding` 无 patch、item_count 未校验、虚拟化索引错位、
  `row_span` 无上限），behavior 键盘仍未过滤 repeat；3) `docs/POPUP.md` 记录的
  真实 KWin 会话下 `core.window_state` `shadow_margin == 24` 失败，是测试对
  CSD 的环境假设，本无 Wayland 会话未复现。
- **Review 待办（2026-12-25）**：上述异议已整理为
  `docs/IMPROVEMENTS.md` 的 IMP-55..IMP-62（P0：交互绑定 patch、solve 期
  校验、虚拟化索引；P1：tabs/segmented 命中几何；P2：row_span 上限、
  behavior repeat、popup 参数校验、window_state 环境假设），按 Agent 闭环
  标准排序，待实现方后续处理。
- **交互绑定 patch（2026-12-25，B-812）**：SetInteraction 必须支持对象设置与
  null 清除，保持节点 id/children 和原子 revision；同步 patch op catalog/schema、
  diff 与失败 suggestions，不能让 Agent 为修绑定删树重建。
- **InteractionBinding 校验（2026-12-25，B-813）**：item_count=0 是 itemized
  控件的自动计数，不是零项；非零必须等于直接非 exempt 子项。parse/solve/patch
  都要给 interaction_invalid 与 suggestions，reducer/a11y 只使用同一 effective
  count helper，不能各自猜测。
- **虚拟化 source index（2026-12-25，B-814）**：SolvedNode.children 可以压缩，
  但 source_index/source_child_count 必须保留原始映射；reducer item_index、a11y
  selected 和 child_boxes 绘制只能使用同一来源，offscreen 仍不生成节点。新增字段
  同步 SolvedNode JSON/result schema，聚合字段继续追加在结构末尾。
- **控件项命中几何（2026-12-25，B-815）**：tabs/segmented 不得默认假设等宽；
  item_rects 优先，EQUAL_WIDTH 必须显式声明，缺几何时 behavior 用 item_index、
  a11y 拒绝生成。Xun 从 SolvedNode 子项传真实矩形，虚拟化稀疏项继续走 source
  item_index。ABI 字段只追加并同步 UI 头快照。
- **grid row_span 上限（2026-12-25，B-816）**：row_span 最大 1024，JSON parse
  必须给 grid_span_invalid/suggestions；C++ solver 也必须在 occupancy resize 前
  钳制并诊断，不能只保护 JSON 入口。极大值测试用于证明分配安全，不制造巨型矩阵。
- **behavior 键盘 repeat（2026-12-25，B-817）**：离散激活 Enter/Space/Escape
  必须在 reduce_key 入口忽略 auto-repeat，不能反复 clicked/toggle；方向/Home/
  End/Page 保留给 slider 连续调整和菜单导航。item_index 注释只承诺 select/
  tabs/segmented，其他 kind 使用 -1。
- **popup positioner 参数（2026-12-25，B-818）**：anchor width/height 必须
  >0，C/C++ 默认 1x1；公共入口和 wl 构造都在协议前拒绝零/负尺寸。不能依赖
  compositor 协议错误处理非法输入，纯 C 与真实 KWin smoke 都要覆盖。
- **Window 阴影环境假设（2026-12-25，B-819）**：set_shadow 断言必须读取同一
  时刻 decoration，CSD 期望 24、SSD 期望 0，模式未知失败；不能默认 CSD，也不能
  把环境差异/SKIP 写成通过。当前 KWin --require-wayland 已实测 client=24 通过。
- **全量复核（2026-12-25，B-812..B-819）**：IMP-55..62 全部完成；本机无
  Wayland 会话下 `ctest --preset jing-release -j 4` 为 **181 项：126 通过、
  55 按机制 Skipped、0 失败**（退出码 0）；LLM-API-INDEX 仍为 774 符号 /
  248 头，ABI/链接检查通过。残留异议（未改代码，记入 IMP-63）：itemized
  绑定的 `interaction_validation_error` 统计非 exempt 子项，但
  `SolvedNode.source_child_count` 与 a11y/reducer item_rects 含
  `layout_exempt` 子项；B-815 新增的 `item_rects`/`geometry_flags`
  （behavior/a11y）未写入 PUBLIC-UI-CONTRACT，`bounds coordinates` 注释
  有歧义。
- **itemized 公共契约（2026-12-25，B-820）**：itemized 绑定禁止 layout_exempt
  子项，指示条/装饰放控件外或 overlay；parse/solve/patch 给 interaction_invalid。
  item_rects 与 bounds 同绝对/surface 坐标，EQUAL_WIDTH 必须显式；缺几何走
  item_index/拒绝生成。repeat 与虚拟化 source index 规则集中在 PUBLIC-UI-CONTRACT。
- **全量复核（2026-12-25，B-820）**：IMP-63 完成；无 Wayland 会话下全量
  `ctest --preset jing-release -j 4` 为 **181 项：126 通过、55 按机制 Skipped、
  0 失败**（退出码 0）；LLM-API-INDEX 774 符号 / 248 头、ABI 库存与文档链接
  检查通过。此前 review 异议均已闭合，本轮无新增阻塞项。
- **缩放绘制辅助（2026-12-27，B-822）**：新增 header-only
  `include/libliui/ui/scaled_surface.hpp`（`ui::ScaledSurface`，无新 C ABI
  符号）：页面坐标按 `offset + page × scale` 映射到窗口坐标，`fill` 与
  `text_baseline`/`text_top`/`text_row` 复用 `core::Canvas` 与 `ui::Theme`
  的既有绘制/文字度量，`measure_width` 返回页面宽度，`text_style` 按页面
  字号乘 scale 并设置粗体，锚点 start/center/end；`create` 校验参数；
  非拥有、无状态，不做布局/裁切/输入，不改 Canvas 变换或主题。该能力由
  qizheng app 的 `app/src/paint.*`（`PageSurface`）下沉；`ui.scaled_surface`
  用轻量 Painter + 公共绘制观察器核对坐标换算、样式/宽度与文字锚点，
  ABI 头库存不变（仅新增 C++ 头）；`docs/LLM-API-INDEX.md`、
  `docs/PUBLIC-UI-CONTRACT.md` 与 `docs/LLM-LEXICON.md` 已同步。
- **民用日期时间工具（2026-12-27，B-821）**：`ui/civil_datetime.h/.hpp` 新增
  无状态民用日期时间工具：解析（`YYYY-MM-DDTHH:MM:SS` 或空格分隔，`T`/`t`/
  空格，秒可带小数）、格式化（小数秒保留三位）、按小时平移与 `localtime_r`
  当前本地时间；1582-10-15 前儒略历、之后格里历，1582-10-05..14 不存在。
  解析只做语法不校验字段，平移校验输入并限定年份 1..9999，不涉及
  UTC/UT1/TT/TDB、闰秒或 ΔT；字符串由库分配并以
  `libliui_ui_civil_datetime_text_destroy` 释放，C++26 封装用 `std::expected`。
  该能力由 qizheng app 的 `time_input` 下沉；ABI 符号/头快照、LLM-API 索引、
  `docs/PUBLIC-UI-CONTRACT.md` 与 `docs/LLM-LEXICON.md` 已同步，测试为
  `ui.civil_datetime_c`/`ui.civil_datetime_cpp`，新增 6 个 C 符号。
- **多翻译单元消费者兼容（2026-12-25）**：`xun.hpp` 的 `uses_grid_spans` 曾漏
  `inline`，导致同时包含 xun 头的消费者（yinpanqimen）在多 TU 链接时出现
  multiple definition；已补 `inline` 并把 `tests/core/test_xun_header_tu.cpp`
  并入 `core.xun` 目标，任何新增头文件顶层函数必须 `inline`/模板。
  用最新 Release 与 Debug libliui 重建 yinpanqimen 均通过，golden 18 例与
  `--selftest` 通过；yinpanqimen 源码本身不需因本轮 API 变化修改。
- **应用分层规范（2026-12-25，作者确认）**：新增 `docs/APP-LAYERING.md`：领域库
  （算法/规则/数据/持久化，不依赖 libliui 与 UI）← 应用层（ViewState、纯
  `build_scene`、意图映射）→ libliui 框架库（通用机制，无领域规则）。依赖单向：
  应用→框架、应用→领域，领域不依赖框架、框架不依赖领域；数据源/意图接口只用值、
  枚举和回调，不传 Widget/Scene/Window；业务状态在后端，UI 只持临时交互态；鼠标、
  键盘、AT-SPI、LAP 走同一意图路径；测试分层与升级检查、反模式见该文档。参考实现
  `~/jing/libqimen` + `~/jing/yinpanqimen`（`docs/BACKEND-HANDOFF.md`）。
- **当前模块架构**：公共机制层是 `libliui_core` / `libliui_ui`；World 由独立
  语义内核 `libliui_agency` 提供；UI、Canvas 与 AT-SPI 通过
  `libliui_ui_agency`、`libliui_canvas_agency`、`libliui_agency_atspi` 接入
  同一个 World。投影模块是正式模块。
- **历史位置**：路线图、长期清单、UI 调研、阶段决策、ABI 冻结审计、调研
  附录、UI 基础记录和逐轮记录统一归档在
  `docs/history/`。当前架构文档只描述当前结构；需要历史背景时查归档。
- **桌面入口与 Release 构建**：作者桌面入口（`~/.local/share/applications/libliui-jing.desktop`）指向
  `build-jing-release/libliui_jing`（`jing-release` preset，Release），不是 `build/` 的 debug 二进制。
  改完景的源码后除了 `ninja -C build`，还要 `ninja -C build-jing-release libliui_jing`，
  否则作者重启拿到的仍是旧程序（`scripts/install-jing-desktop.sh` 安装入口并优先指 release）。
- **文档口径**：景的当前行为、数据与法律边界以 `docs/JING.md` 为准；
  当前实现与测试证据以 `docs/IMPLEMENTATION-STATUS.md` 为准；调研、对比和
  阶段结论统一见 `docs/history/JING-RESEARCH.md`；历史决策见 `docs/history/DECISIONS.md`。
  AGENTS.md 只保留跨轮操作记忆，不是用户协议或合规声明。
- 景的法律/用户知情边界默认以中国法为参照，规范表述在 `docs/JING.md` §6。
  “不保证信息安全”只是限定产品能力，不是对法定安全/告知/留存/事件报告/
  合规审计义务的免除；不要在文档或宣传中写成合规或保密承诺。
- 用户已选定产品边界（B-445）：不提供首次运行法律告知/同意入口，不提供
  数据主体请求或全链路删除工具，也不修改状态目录 btrfs 自动快照可能包含
  账号凭据的现状；不要把这三项重新列为待办，适用时由部署者处理。
- 文本布局性能（B-446）：`wrap_paragraph` 先收集换行候选，再用指数探测+
  二分查找；短段整段快速测量；长单样式段落用一次整段 shaping 估算换行点，
  随后必须用旧 `build_line` 精确校验每条及下一候选，失败回退精确搜索。
  不要退回“每个候选都重新 build_line/shape 前缀”的实现，否则最大化和
  选区会再次卡顿。
- 增量布局（B-447）：`EntryViewCache` 在宽度变化时保留旧高度并标记条目失效，
  同步只重排可见前缀，其余由 `advance_background` 在后续帧按预算补齐；
  `scroll_to_bottom` 和搜索跳转需要显式全量。不要把全量重排放回 `update`
  或每帧 `ensure_visible`。视口位置较深时，视口以上条目仍需同步测量，最大化
  仍可能接近全量重排；后台完成前后台剩余条目的总高/滚动条是旧高度估算。
  发布/日常使用优先考虑 Release 构建。
- 阶段与边界（A-33 + 2026-12-20 ABI 实验性决定）：Canvas 按 A-33 继续补齐
  功能与性能；公共 ABI/API 采用方法论维护，不设冻结目标，0.1.0 是实验性
  基线。实验期允许必要的不兼容调整，但必须同步头文件、ABI 符号/头快照、索引、
  契约、示例、测试和文档；不要用旧的冻结声明阻止设计修正，也不要借机自行
  扩大非 Canvas 模块功能。
  不要做 Qt/GTK 式控件/布局库，也不要把 ImGui 当依赖或复刻对象。
- LLM-native 语言层（B-599）：把 LLM 当作一等使用者；LAP（Agency Protocol）
  是统一观察/操作入口，`scripts/lap` 只是本地客户端，不是第二协议。
  `llms.txt`、`docs/LLM-NATIVE.md`、`docs/LLM-LEXICON.md`、
  `docs/LLM-RECIPES.md` 是入口；新增能力按 LLM-first checklist（可说、正交、
  可组合、可观察、可纠错、明确 ABI 状态（当前实验性；以快照/编译/索引呈现，
  不设冻结目标））。
  不在库里做自然语言解析器，不把 recipe
  做成不可拆的控件树，不把 debug 模块塞进稳定核心 ABI。
- 统一与自由（B-600）：LAP、World 语义、身份/时间/授权、ABI 与可验证原则统一；
  配色、字体、布局、控件长相、recipe 的视觉呈现不统一，属于应用/创作者/LLM
  的作品。`libliui_ui` 控件和 `draw_*` 快速入口是 demo/reference，不是强制
  控件库；保持最大灵活性/创造力。LLM 生成也应有自己的风格，不复制统一审美。
- 可选 debug sidecar（B-601）：普通观察先走 LAP；需要原生层信息时用
  `scripts/lap debug --pid PID [--socket SOCKET] [--capture PNG]`，它读取
  `/proc` 基本信息并可调用 GDB `thread apply all bt`，输出结构化 JSON。它是
  外部可选脚本，不要求应用链接、不改核心 ABI/协议；GDB 缺失或 ptrace 被拒
  只记录错误，不影响 lap probe/call。
- 持久 LAP 入口（B-602）：`lap run` 保留应用/World；`lap session` 在同一
  LAP Session 中执行 JSONL 方法（可含 `{"capture":"path.png"}`）；`lap call`/
  `capture` 每次新 Session 但操作同一 World；`lap stop` 收尾。用于多步
  observe→act→observe，避免让 Agent 自己写 socket 客户端；不改变协议或核心 ABI。
  `capture` 每次新 Session 但操作同一 World；`lap stop` 收尾。用于多步
  observe→act→observe，避免让 Agent 自己写 socket 客户端；不改变协议或核心 ABI。
- 资源生命周期陷阱（第三轮隔离验收）：`Gradient`/`Image`/`Layer` 等资源必须
  活到引用它的绘制提交；渲染器在帧回调返回后提交，不要在辅助函数里创建后
  立即销毁。Fresh-Agent 曾因此触发 `VK_ERROR_DEVICE_LOST`；用帧作用域 arena
  或跨帧缓存，并把陷阱写进 recipe。详见 `AGENT-ACCEPTANCE` 第三轮记录。
  B-611 已把 Gradient/Image/Texture/Layer 的实际 GPU 销毁延迟到帧边界，
  上述局部销毁模式得到内核级修复；B-625 起 `Material` 句柄也可在最后一次
  绘制调用后销毁，uniform slot 按帧提交完成延迟释放；CPU 句柄销毁后仍不可
  再用，复用 Layer 前要清除/替换其 MaterialId。
- 冷启动/热运行（B-603）：真实景拥有完整会话和工程记忆，清缓存只用于
  “冷启动”自足性验收；日常是热运行，在同一 state/work 上继续迭代，不要用
  清缓存代替上下文/记忆管理。第四轮保持同一 state/work，验证了
  command/input/time 与时间动画；验收需同时覆盖两种形态。
- 强模型基准与持续学习（B-604）：目标模型是能力强的模型，不为弱模型牺牲
  词汇密度与表达力；冷启动只是盲测下限，真实景是热运行、完整记忆和持续
  迭代。把“越学越聪明”当目标/假设，不当自动事实；需检索、复用、纠错、
  上下文保真和 warm/cold 量化。第四轮热运行证明连续工作可行，但尚未证明
  学习效率提升。
- 公开最小 LAP starter（B-605）：`examples/lap-starter/` 只提供 LAP host、
  CanvasAgency、render provider 和空白场景；不规定视觉风格。target
  `libliui_lap_starter`，`core.lap_starter` 覆盖 probe/observe/render；它把
  验收用的临时脚手架变成“景愿的落点”，让真实景无需外部 starter 就能开工。
- 地基审计与加固（B-606）：LAP 的 `-32000` 错误分类、stale socket、非 LAP
  PID 保护、不透明帧 PNG 快路径已加固；公开 Gradient/Image 示例改为帧外持有
  或帧作用域资源，文档明确 renderer 在帧回调后才提交。未决项：CanvasAgency
  每帧 sync 分配、LLM 生成代码的静态资源缓存、真实窗口帧基准、socket/log
  清理。不要用新渲染功能代替这些成本/生命周期修复。
- 真实窗口同步基准与节点索引（B-607）：新增真实窗口
  `tests/benchmark/canvas_agency_bench.cpp` 与
  `scripts/bench-canvas-agency.sh`；World 用内部节点索引替代每次
  `set_node`/`node` 的全表扫描，删除时维护移位索引。1024/2048 对象同步约
  从 1.92/4.79 ms 降到 0.67/1.42 ms，`world_seq_delta=0`。测量口径：
  `wl_surface.frame` 是合成器 pacing，不是 GPU 完成时间（Vulkan present
  timing / Wayland frame-pacing 示例），所以 frame interval 不能代替路径
  GPU 基准；路径 GPU 成本仍需时间戳/present timing 或受控测量。未决项：
  路径/GPU 真实窗口基准（children 已由 B-608 线性化）。
- LAP observe 快照基准（B-608）：新增公开 ABI 的
  `tests/benchmark/agency_observe_bench.cpp`；`World::snapshot` 把逐节点
  扫描 children 改为每次一次 parent 映射。绑定 CPU 2、50 次迭代的中位数：
  1025 节点 4.77→4.26 ms，2049 节点 10.71→8.45 ms；65/257 节点基本不变。
  主要剩余成本是 JSON 构建/序列化（2049 节点约 646KB），不是 children
  查找。下一步应测 `node_json`/缓存，不要继续在同一条已线性化的路径上做
  微优化；`snapshot_at` replay 的线性查找由 B-609 接续处理。
- LAP replay 重建基准（B-609）：新增公开 Session 的
  `libliui_agency_replay_bench`；`snapshot_at` 的事件回放为 node/command
  建局部索引，删除维护移位索引。绑定 CPU 2、10 次迭代：1025 节点 +
  2000/8000 次更新，replay 约 7.19/10.82ms→6.08/9.93ms；剩余成本是
  `node_from_json` 与快照 JSON，不再把线性查找当主因。未决项：路径/GPU
  真实窗口基准、`node_json` 缓存/复用、UNIX 模块可靠性审计。
- UNIX fd/信号卫生（B-610）：`unixd` listener/accept、`libliui_unix` client、
  Agency 单客户端 accept 和 media OAuth loopback 都使用 `SOCK_CLOEXEC`/
  `accept4`；shell runner 在子进程关闭传入 stdin fd，清空子进程信号屏蔽并把
  `SIGPIPE` 恢复默认（PTY 子进程也清空屏蔽）；unixd 对已有 socket 先探测，
  live 拒绝启动，仅 stale 才 unlink。`unixd.protocol` 覆盖子进程无继承 socket
  和 live socket 拒绝；`unix.shell` 保持原覆盖。fish 自身忽略 SIGPIPE，
  不能作为信号继承的可靠测试载体（相关代码经审查修复，不伪造自动化覆盖）。
  后续已补 unix client 的 `set_timeout_ms` 请求超时和 unixd 客户端线程的
  shutdown+join（B-629）；OAuth 只在媒体预设跑了 `media.oauth` 回归（未做
  fd 继承专项测试）。调研来源见 `docs/UNIXD.md` 安全边界（POSIX posix_spawn、
  accept4 CLOEXEC、SIGPIPE 继承案例）。
- 资源 GPU 销毁延迟（B-611）：`Gradient`、`Image`、旧式 `Texture` 和 `Layer`
  的句柄销毁时改走 `Renderer::defer_destroy_texture`，在帧提交/读回后统一
  释放；修复了离屏瞬态 Gradient 触发的 `VK_ERROR_DEVICE_LOST`。CPU 句柄
  销毁后仍不可使用。B-625 起 `Material` 句柄也采用 GPU 完成后的延迟释放；
  公开文档已同步这一语义；
  静态资源仍应缓存以省成本。测试 `core.canvas_core_offscreen` 覆盖瞬态
  Gradient/Image/Texture，`core.canvas_wayland` 覆盖真实窗口瞬态 Gradient。
- Material 延迟释放（B-625）：公开 `Material` 句柄在最后一次绘制调用后即可
  销毁；uniform slot 按提交完成序号延迟释放，pipeline 仍由 renderer 缓存。
  `Layer` 保存 MaterialId，复用 Layer 前必须清除/替换材质。离屏瞬态
  Material 测试在旧实现下失败，修复后通过。
- LAP PID 身份（B-626）：`lap run` 写 JSON 状态文件（version/pid/
  start_time_ticks/socket/log，临时文件 + `os.replace` 原子替换）；
  `lap stop --pid-file` 在发信号前校验 `/proc/<pid>/stat` 的 starttime 与记录
  一致，PID 被另一个 LAP 应用复用时拒绝停止；旧整数 PID 文件仍兼容但只能
  退回命令行检查。`process_alive`/状态文件解析改为最后 `)` 后切分字段，
  不把 comm 中的空格当字段边界。`core.lap_robustness` 覆盖 starttime 不匹配
  时的拒绝且不误杀进程，`core.lap_persistent` 覆盖状态文件字段。
- unixd 并发连接上限（B-627）：主线程接收后先占用 `live_clients` 槽位，
  默认最多 64 个活动连接，`LIBLIUI_UNIXD_MAX_CLIENTS` 可覆盖（1..4096）；
  超限连接收到 `too many unixd clients` 错误后关闭，正常断开通过
  `LiveClientGuard` 立即释放槽位。`unixd.protocol` 以 2 连接上限验证拒绝与
  断开后重新接纳；客户端线程回收由 B-629 补齐，每连接一线程仍为已知限制。
- unixd 并发会话上限（B-628）：`shell.start` 在 `sessions_mutex` 下检查并
  插入，默认最多 256 个 session，`LIBLIUI_UNIXD_MAX_SESSIONS` 可覆盖
  （1..4096）；超限返回 `too many unixd sessions`，关闭 owner 连接会停止并
  移除该连接的 session 从而释放槽位。`unixd.protocol` 以 2 个 `sleep 30`
  会话验证拒绝与 owner 断开后重新创建；session map 计数包含未 poll 的结束项。
- unixd 客户端线程回收（B-629）：连接线程由 detached 改为 `ClientThread`
  跟踪，主循环 join 已结束线程；服务退出时 `shutdown` 全部活动客户端 fd
  后显式 join。`read_line` 改为 100ms poll 并检查 `shutting_down`；同步
  `shell.run` 改走 `stream_ex` + `continue_fn`，在服务退出或 peer 断开时
  终止进程组，所以 SIGTERM 不会被长同步命令拖住。`unixd.protocol` 验证
  SIGTERM 期间 `shell.run sleep 60` 的客户端线程完成 join 且子进程消失。
- unix client 写超时（B-630）：`send_line` 接受 `client->timeout_ms`，
  发送大请求时用 `poll(POLLOUT)` + `send(MSG_DONTWAIT)` 等待同一 deadline；
  发送阻塞与响应读取一样返回 `LIBLIUI_RESULT_PLATFORM`/`ETIMEDOUT`，
  `request`/`request_detailed`/`request_streaming` 全部传入该 timeout。
  假 unixd 只回 hello 后不读 2 MiB `request_json`，200ms 超时必须在
  deadline 附近失败，不能等服务端关闭；不改变 C ABI。
- World 快照 C ABI 缓存复用（B-631）：`libliui_agency_world_snapshot_json`
  改走 `World::snapshot_dump()`，不再每次 `snapshot()` 深拷贝 JSON 后
  `dump()`；返回字节不变，LAP/AT-SPI/公开 C ABI 共用预序列化缓存。
  同一 benchmark：未变 1025/2049 节点重复快照从约 4.26/8.45ms 降到
  0.0039/0.0071ms；新增 `mutate` 模式每次改 node-0 强制失效仍约
  4.05/8.06ms，说明剩余成本在 `node_json`/dump；基准用法
  `agency_observe_bench [nodes] [iterations] [mutate|time]`。
- World 节点 JSON 缓存（B-632）：World 按 node id 缓存 `node_json`；
  `set_node` 只失效被改节点，`remove_node` 删除缓存，`snapshot_at` 仍走直接
  重建；`snapshot_cached()` 用缓存节点复制后拼 children。`mutate` 基准每次
  只改 node-0：1025/2049 节点重建从 4.0494/8.0640ms 降到
  3.0300/6.0942ms；剩余成本是复制节点、拼 children 与整树 dump。缓存是
  World 内部状态，不改变 ABI/输出字段。
- LAP 临时目录清理（B-633）：`lap run` 未指定 `--socket` 时把自动创建的
  `temp_dir` 写入 PID 状态文件并在输出中返回；`lap stop --cleanup-temp`
  在停止成功或发现进程已退出时移除该目录（校验 /tmp 父目录和
  `libliui-lap-` 前缀，拒绝符号链接/非目录），默认保留日志。输出增加
  `temp_removed` 字段；`core.lap_persistent` 用自动临时目录跑 call/describe
 并验证 `--cleanup-temp` 删除整个目录。
- 公开 API 索引（B-634）：新增自动生成器
  `tests/core/check_llm_api_index.py`，从 `tests/**/expected_*_abi.txt` 和
  `include/libliui/**/*.h{,pp}` 生成 `docs/LLM-API-INDEX.md`（32 个共享库、
  719 个 C 符号、228 个头文件）；`core.llm_api_index` 检查文档与基线一致。
  索引明确是 C ABI/头文件清单、不是自然语言词表；LLM-LEXICON/README/
  LLM-NATIVE/llms.txt 已加入口链接。
- 真实窗口静态资源基准（B-635）：新增
  `tests/benchmark/window_resource_bench.cpp` 与
  `scripts/bench-window-resources.sh`；8 个面板、92x64 Image、5 帧预热 +
  30 帧：Gradient 复用/重建约 0.0049/0.0768ms，Image 复用/重建约
  0.0062/0.0168ms。当前小资源重建低于每帧新路径几何的约 20.8ms；结论是
  静态缓存仍有必要但不是主导成本，更大图片/mipmap/每形状资源需另测。
- World 快照时间推进缓存（B-636）：`snapshot_cached` 在
  `seq`/host_only 不变、只有 `time_ms` 变化时只更新缓存顶层 `time`，
  复用节点/children/命令树；`snapshot_dump` 仍按时间失效重建。
  `agency_observe_bench` 增 `time` 第三参数：1025/2049 节点仅推进时间
  从 2.9144/5.8951ms 降到 1.1773/2.3812ms；`mutate` 仍约 3.05ms。
  `core.agency_world` 新增 time-only raw/tree 快照一致性断言。
- World 快照时间字段增量序列化（B-637）：`snapshot_dump` 完整 dump 时记录
  顶层 `"time":` 字节区间，seq/host_only 不变且仅时间变化时只替换该区间，
  不重 dump 整树；time 基准 1025/2049 节点再降到约 0.0037/0.0081ms，
  `mutate` 节点变化仍约 3.02ms。`core.agency_world` 覆盖 step(5.0) 再到
  step(7.0) 的 raw/tree 字节一致性与时间字段长度变化。
- unixd 随机 job_id（B-638）：`shell.start` 的 `job_id` 改为
  `getrandom(16 bytes)` 的 `session-` + 32 位小写十六进制 token，删除
  `next_session_id` 单调计数器，插入时检查 map 碰撞并重试；随机源失败时
  清理已创建的 stdin/PTY 资源并返回 `cannot generate session id`。
  `unixd.protocol` 的会话上限测试校验两个 job_id 的格式和唯一性；同 uid
  知道 id 仍可访问的语义不变。
- unixd 服务端发送总超时（B-639）：`send_line` 用单一 deadline +
  `poll(POLLOUT)`（100ms 切片并检查 `shutting_down`）+ `send(MSG_DONTWAIT)`，
  默认 5000ms，`LIBLIUI_UNIXD_SEND_TIMEOUT_MS` 覆盖 1–60000ms；慢客户端
  停止读取时连接线程超时退出，不再无限阻塞在 send。测试用 2 MiB
  `shell.run` 输出、4KiB 接收缓冲和 `/proc/<pid>/status` 线程数确认断开，
  并验证其它连接仍可 hello。调研：
  [POSIX SO_SNDTIMEO](https://pubs.opengroup.org/onlinepubs/9699919799.orig/functions/V2_chap02.html#9)
  只约束单次 output operation，Linux 也按单次阻塞调用计算，因此没有用它
  充当总超时。
- 文本图集纹理退休（B-640）：`Atlas::clear` 在 sheet 增长或满尺寸清空时
  创建新纹理并 `defer_destroy_texture` 旧 sheet，不再立即销毁/复用；同一帧
  已记录的 glyph prims 仍引用旧纹理，旧纹理到 draw 结束时才回收。
  `ui.graphics` 用首帧早期 glyph prim 的纹理 ID 对比清空后纹理，覆盖
  1024→2048 增长与 2048 满 sheet 两条路径，确认旧 ID 不被复用。
- 路径掩码批量提交（B-641）：`queue_stencil_mask` 预建输出/临时资源并排队，
  `flush_stencil_masks` 在 `draw`/`render_offscreen_color` 开头把所有 pending
  mask 录进一个 command buffer、提交并等待一次；`PathMaskCache` 改走该路径，
  同步 `render_stencil_mask` 仅保留诊断。真实窗口 64 条新几何 callback 记录
  约 20.8→1.1ms（GPU 等待移出 callback，不可直接比较），帧间隔约
  23.2→9.6–11.2ms（调度观察）；仍非异步生成。
- `lap run` 失败清理（B-642）：启动/握手/写状态失败后，在 stderr 打印日志
  尾部，并仅在进程已退出或未能启动时删除自动创建的 `libliui-lap-*` 临时
  目录；显式 `--socket`/`--log` 不变，需要完整日志时传 `--log`。
  `core.lap_persistent` 用 `/bin/false` 验证失败返回且隔离 `TMPDIR` 下无遗留
  自动目录。
- 路径掩码 GPU timestamp（B-643）：`Renderer` 可选创建 timestamp query
  pool，`flush_stencil_masks` 在 batch command buffer 写 TOP/BOTTOM 两个
  时间戳，等待后 `vkGetQueryPoolResults`；`set_gpu_timing_enabled` 默认
  关闭，`last_stencil_gpu_ms()` 只有在开启且支持时返回。`canvas_stencil_bench`
  输出 GPU 中位数约 0.067/0.102/0.222/0.684ms（128/256/512/1024 路径，
  scale=4）；只测掩码 batch，不是完整帧或 present timing。
- 内部缓存/Layer 纹理延迟回收（B-646）：`PathMaskCache` 析构与
  `erase_oldest`、`Layer::begin_layer` 尺寸替换与 `end_layer` 滤镜纹理
  尺寸替换改用 `defer_destroy_texture`，避免本帧已记录的 prims/jobs 引用
  被立即释放或复用的 texture id；`core.canvas_wayland`/offscreen/graphics
  回归通过。
- 设计调研：巽为风 Style 引擎（设计草案与 Phase 1 prototype 见
  `docs/XUN-WEI-FENG-STYLE.md`）。取
  [W3C Design Tokens](https://w3c.github.io/cg-reports/design-tokens/CG-FINAL-format-20251028/)
  的类型/别名/循环检测思想；
  [agent-native prior art](https://raw.githubusercontent.com/gkoreli/nisli/ea43f23ad8f1f831f31b1edac8a133466889a53f/docs/research/nextgen/PRIOR-ART/04-AGENT-NATIVE-AND-GENERATIVE-UI.md)
  的 A2UI 闭合词汇/escape/机器读取证据；结论是闭合核心 + typed override +
  显式诊断，而不是 CSS/QML 或新协议；spacing/density 必须是 token 轴。
- 命名原则：巽为风取“风无处不在、通常不可见，木生火、火借风势”之意，是
  headless、纯值、可选、无强制运行时的求解层；不能因为加功能而变成可见
  框架、常驻服务、第二协议或第二个真源。Canvas/Existing widgets/应用是木
  与火，风只提供求解与诊断，不抢用户可见层；`draw_plan` 也只在调用时出现。
- 巽为风 Phase 1 prototype（B-647）：新增 header-only
  `include/libliui/xun.hpp`，实现 row/column/text、Hug/Fixed、Fill（B-647
  初版仅跨轴）、
  padding/gap、Role→Theme 样式解析、headless 文本测量、Plan/SolvedNode 与
  诊断；`core.xun` 覆盖基础布局、unbounded_fill、text_overflow。JSON 工具面、
  patch/diff/inspect、渲染适配器和其他节点仍未实现；不改变现有
  ABI/World/LAP。
- 巽为风主轴 Fill（B-648）：`row` 的宽度 Fill、`column` 的高度 Fill 现在
  按 weight 分配剩余主轴空间，支持 `SizeSpec::fill(weight)`；fill 子节点先
  按基础尺寸预留，再以最终主轴尺寸测量其内部，主轴 Fill 只在父轴有界时
  生效，无界仍报 `unbounded_fill`。`core.xun` 增加 row 权重 1:2 与 column
  高度 1:2 分配测试；仍不改变现有 ABI/World/LAP。
- 文本行盒公开 C ABI（B-649）：新增 `libliui_core_text_line`、
  `libliui_core_text_line_fn`、`libliui_core_canvas_text_runs_lines`、
  `libliui_core_text_context_text_runs_lines` 和 C++ `core::text_lines`；
  返回视觉顺序的 rect、绝对 baseline、UTF-8 半开字节范围；硬换行不计入前行
  范围，空段落也有一行。巽为风 `TextBlock::lines` 直接保存行盒；`core.xun`
  断言行盒与测得的行数一致，`core.cpp_application` 校验 Canvas/context 行盒和
  硬/软换行边界。新增 2 个 core C 符号（719→721），ABI 符号/头快照与
  LLM-API-INDEX 同步；不改变 World/LAP。
- 巽为风绘制适配器（B-650）：新增 `xun::draw_plan(canvas, plan)`，只调用
  公开 Canvas 的 fill_rect/stroke_rect/draw_text_runs，不新建渲染路径；
  `SolvedNode::text_content` 与 `TextBlock::wrap_width` 保存重绘文本所需的
  原文和折行宽度。`core.xun_draw` 用内部 Painter/Canvas 验证适配器返回成功
  且产生 Canvas prims；不改变 C ABI/World/LAP。
- 巽为风自检层（B-651）：新增 `xun::catalog()`（kind/role/size/diagnostic
  编码、features、limitations）、`xun::inspect(plan, id)`（节点副本 +
  该节点诊断）、`xun::validate(plan, min_contrast)`（复制布局诊断并追加
  sRGB 文本对比度 `contrast_low`）；`core.xun` 覆盖 catalog、inspect 命中/
  未命中与低对比度校验。不新增 C ABI/World/LAP；JSON/patch/diff 仍待后续。
- 巽为风不可变 patch（B-652）：新增 `PatchOp`（SetText/SetRole/SetSize/
  SetPadding/SetGap/SetStyle/InsertChild/RemoveNode）与 `xun::patch`；
  `expected_revision` 失配、节点缺失、目标非法、索引越界返回结构化诊断，
  失败不产生部分修改；成功后 revision+1 并校验 id/文本子节点。`core.xun`
  覆盖 set_text、insert/remove、revision 失配与非法目标；JSON/diff 仍待后续。
- 巽为风 Plan diff（B-653）：新增 `NodeDelta`/`PlanDiff` 与
  `xun::diff(before, after)`，按稳定 id 报告节点增删、kind/box/style/text
  变化及新增/消失诊断；本仓库同时将 `plan_diff` 加入 catalog features 并移除
  `no_diff` limitation。`core.xun` 覆盖文本变化、相同 Plan、插入节点和诊断
  增删；不改变 C ABI/World/LAP。
- 巽为风真实窗口示例（B-655）：新增 `examples/xun-card/main.cpp` 与
  target `libliui_xun_card_demo`，在真实 Wayland frame 回调里
  `Engine::solve` + `draw_plan`；在会话中用 spectacle 截屏验证标题/正文/
  两列 caption。该示例只是调用方，引擎仍默认隐形、headless、无新运行时。
- 巽为风 custom leaf（B-656）：新增 `Kind::custom`、`Node::leaf` 与
  `draw_plan` 的 `LeafDrawFn` 参数；custom 叶子要求显式 Fixed/Fill 尺寸，
  回调负责画已有 button/card 等；无回调返回 `UNSUPPORTED`，不静默丢弃；
  `core.xun` 覆盖布局、名称校验，`core.xun_draw` 覆盖回调委托与未处理拒绝。
  仍无叶子注册表/JSON 面。
- 巽为风 overlay 容器（B-657）：新增 `Kind::overlay`，子节点共享内容区并从
  内容原点叠放；宽高在 Hug 时取子节点最大值，Fixed/Fill 按既有约束；当前
  无 per-child 对齐/偏移。`core.xun` 覆盖两个子节点共享原点和 Fill 宽度；
  catalog kinds 5、limitations 加 `no_overlay_alignment`。
- 巽为风 grid 容器（B-658）：新增 `Kind::grid` 与 `Layout::columns`；
  行主序、`gap` 行列间距；宽度 Fixed/Fill 等分，宽度 Hug 按列内子最大宽度；
  子节点宽度 Fill 可占满单元格；子高度 Fill 暂不支持并报
  `fill_not_supported`。新增 `grid_columns_invalid`；`core.xun` 覆盖 2 列
  4 个子节点的列 x/行 y；catalog kinds 6、diagnostics 19、features 14、
  limitations 8。
- 巽为风显式状态（B-659）：新增 `State`、`StateStyle`、
  `Node::state`/`state_style`；状态覆盖在 role→node.style 后合并；单一逻辑
  状态，无 `:hover`/绑定/注册表；`SetState` 加入 PatchOp。`core.xun` 覆盖
  hover 覆盖 text_color；catalog 增加 states 与 `state_styles` feature，
  limitation 改为 `no_role_registry`。
- 巽为风 JSON 投影（B-660）：新增可选 `include/libliui/xun_json.hpp`，手写
  无依赖 JSON 解析/序列化；支持 Scene JSON 输入，Catalog/Plan/Validation
  JSON 输出；未知字段/枚举/类型严格报错；不新增 C ABI/World/LAP。公开头
  计数 230；catalog feature 增 `json_scene_plan`、limitation 改为
  `no_json_tool_dispatcher`；core.xun_json 覆盖解析、求值、输出、错误路径。
- 巽为风 JSON 工具分发（B-661）：`xun_json.hpp` 新增 `run_tool`，支持
  `xun.catalog/solve/inspect/validate/patch/diff`；请求/响应 JSON，
  patch ops 包含 set_text/set_role/set_size/set_padding/set_gap/set_style/
  set_state/insert_child/remove_node；`core.xun_json` 覆盖六种工具、patch/
  diff 和未知工具错误。无网络/进程/协议；catalog feature 增
  `json_tool_dispatcher`，limitation 改为 `no_measure_hit_tools`。
- 巽为风 measure/hit（B-662）：新增 `Measurement`/`Engine::measure` 与
  `HitResult`/`hit_test`；hit 返回最深层节点，文本节点附 line/begin_byte/
  end_byte；JSON 工具新增 `xun.measure`/`xun.hit`。`core.xun` 覆盖单文本
  measure、命中/外部 miss；`core.xun_json` 覆盖 JSON 工具。catalog feature
  增 `measure_hit_tools`、移除 `no_measure_hit_tools` limitation。
- 巽为风 radius/clip（B-663）：`Style::radius` 解析到 `ResolvedStyle` 并用于
  Canvas fill/stroke；`Layout::clip` 进入 `SolvedNode::clip`/Plan JSON，
  draw_plan 用公开 push_clip/pop_clip 裁剪内容区；JSON 同步 radius/clip；
  `core.xun(_draw|_json)` 覆盖。catalog feature 增 `clip_and_radius`、
  limitation 改为 `no_ellipsis`。
- 巽为风 overlay 对齐（B-664）：`Layout::align_x/align_y`（start/center/end）
  初始仅对 overlay 生效（B-673 扩展到 row/column）；catalog 增 `alignments`；JSON 同步；`core.xun` 覆盖
  root overlay 中 80x40 子节点在 200x100 内容区 x=60/y=60；limitation 移除
  `no_overlay_alignment`，feature 增 `overlay_alignment`。
- 巽为风 token 词表（B-665）：`Catalog`/`catalog()` 增加 22 个 ThemeColor、
  9 个 TextRole、6 个 spacing token 名称；catalog JSON 同步输出。`core.xun`
  校验计数，`core.xun_json` 校验 colors/text_roles；feature 增
  `token_catalog`。
- 巽为风 patch 覆盖面（B-666）：新增 SetLayout/SetStateStyle/SetLeaf
  PatchOp 及 JSON 对应 ops；`core.xun_json` 覆盖 layout clip/align、
  state_style fill、leaf 的联动 patch。保持所有作者字段可通过不可变 patch
  修复；仍无 app role registry。
- 巽为风 Scene role recipes（B-667）：新增 RoleRecipe（name/style/
  state_style）、Scene::roles、Node::role_name；role_name 解析在 role
  base/recipe state 之后接 node.style/state_style，缺失报 `unknown_role`；
  SetRoleName/json set_role_name 补齐 patch；JSON Scene roles 解析/输出。
  `core.xun(_json)` 覆盖自定义 role 与 missing role；feature 增
  `scene_role_recipes`，limitation 改为 `no_global_role_registry`。
- 巽为风真实窗口验收升级（B-668）：`examples/xun-card` 使用 Scene role
  recipe、grid（2 列 caption）、custom leaf 回调（accent pill）与 radius；
  在真实 Wayland 会话运行并用 spectacle 截屏验证。示例仍只是调用方，
  引擎默认隐形/headless。
- 巽为风 Phase 1 验收（B-669）：Debug/Release 8 项相关 CTest 通过
  （core.xun/xun_draw/xun_json/cpp_application/ABI 符号/头/清单/LLM API
  索引）；真实窗口示例截图验证；文档链接 123/822/0。明确剩余 limitation：
  no_global_role_registry、no_scroll_image、no_ellipsis、
  no_incremental_layout、no_custom_leaf_registry、no_grid_fill_height。
  当前长期目标按此验收范围完成，引擎仍是实验性 header-only，不改变
  ABI/World/LAP。
- 巽为风文本截断（B-670）：Layout 增加 max_lines/overflow；overflow=clip
  时截断行盒并置 text_clip（draw 走 Canvas clip），overflow=ellipsis 时用
  “候选前缀 + …”重测并二分选择最后可见行，原文本保留 text_content，
  显示替代串为 text_display/TextBlock.truncated；JSON 输出 truncated/
  text_display，catalog 增 text_ellipsis 并移除 no_ellipsis。
  调研：CSS Overflow 4 line-clamp 先限制行数、省略号附着最后可见行
  <https://drafts.csswg.org/css-overflow-4/>；Pango Layout.set_height 按
  可见行数 ellipsize <https://docs.gtk.org/Pango/method.Layout.set_height.html>。
  对应本项目：不把截断和省略号做成两次独立布局，避免行盒、命中和绘制
  不一致。
- 巽为风滚动视口（B-671）：新增 Kind::scroll、ScrollAxis
  vertical/horizontal、scroll_x/scroll_y；滚动轴无界测量、交叉轴保留有界，
  偏移按 scroll_extent_* clamp 并产生 scroll_clamped warning；Plan/JSON
  输出偏移与 extents，draw_plan 与 hit_test 在内容区 clip 内。catalog
  kinds 7、diagnostics 21、features 24、limitations 5（no_scroll_image 改
  no_image）。
  调研：CSS Overflow 3 的 scrollable overflow/scrollport 以 padding box 为
  视口 <https://www.w3.org/TR/css-overflow-3/>；Flutter SingleChildScrollView
  在滚动轴给子项无界约束
  <https://api.flutter.dev/flutter/widgets/SingleChildScrollView-class.html>。
  对应本项目：viewport 只裁剪内容区，滚动轴不因视口高度/宽度提前截断子项。
- 巽为风 grid 行高 Fill（B-672）：grid 宽高都 exact 时，高度 Fill 子项按
  所在行 fill 权重和参与剩余行高分配（先量非 Fill 行高，再分剩余，再强制
  行高）；至少一轴 Hug 时仍 fill_not_supported。catalog feature 增
  grid_fill_height，limitation 改 no_grid_fill_height_when_hug_axis；
  `core.xun` 覆盖 200x120/2 列权重 1/3 行高 35/75。
  调研：CSS Grid 的 fr 在非弹性 track 排完后分配剩余空间
  <https://drafts.csswg.org/css-grid-1/#4>；MDN grid-auto-rows 的 flex 份额
  <https://developer.mozilla.org/en-US/docs/Web/CSS/Reference/Properties/grid-auto-rows>。
  对应本项目：行高按行内 fill 权重和分配，避免 row-weight 语义与现有
  weighted Fill 混用。
- 巽为风 row/column 对齐（B-673）：复用 align_x/align_y；row 用 x 主轴
  组对齐、y 交叉轴子项，column 用 y 主轴组、x 交叉轴；overlay 继续双向；
  只做 start/center/end 且偏移 clamp 到非负。feature 增
  container_alignment；`core.xun` 覆盖 row 200x100 中 40x20/50x30 子项
  end/end -> (100,80)/(150,70)，column center/center -> (80,20)/(75,50)。
  调研：CSS Flexbox 将主轴 justify 与交叉轴 align 分开
  <https://drafts.csswg.org/css-flexbox-2/#6>；对应本项目不引入新的
  justify/align 两套字段，row/column 按轴向映射现有字段。
- 巽为风 LeafRegistry（B-674）：新增调用方拥有的 LeafRegistry，按 leaf 名
  保存 LeafDrawFn（add/remove/contains/find/draw/size/clear）；draw_plan
  增加 registry 重载，保留原 callback 形式。无全局注册表、不持 World；
  `core.xun_draw` 覆盖注册/命中/缺失/移除；catalog 增
  custom_leaf_registry、移除 no_custom_leaf_registry。文件头注释同步当前
  能力与限制。
- 巽为风 patch set_roles（B-675）：新增 SetRoles PatchOp 与 JSON
  set_roles，整体替换 Scene::roles；`core.xun` 验证未知 role 被替换后求解
  成功，`core.xun_json` 验证一次 patch 输出 roles；保持作者字段整体
  可修复。无新增 catalog feature/limitation。
- 巽为风 LayoutCache（B-676）：新增调用方拥有的 LayoutCache（Measure +
  diagnostics 条目、hits/misses、clear/size）；Engine::solve 末尾可选
  cache 指针，键包含节点子树签名、Env 约束、Scene roles、theme/engine
  指针；命中时复用测量并恢复诊断，默认不缓存。feature 增
  incremental_layout、移除 no_incremental_layout；`core.xun` 覆盖整树
  命中、兄弟节点局部复用与缓存诊断。
  调研：Compose TextMeasurer 的缓存键覆盖 text/style/constraints 等布局
  输入并采用容量上限
  <https://android.googlesource.com/platform/frameworks/support/+/abc86caf5de56f11d79f55da393fb11501ab36f4/compose/ui/ui-text/src/commonMain/kotlin/androidx/compose/ui/text/TextMeasurer.kt>；
  Bevy 增量 UI layout 用 dirty flags 标记输入变化
  <https://github.com/bevyengine/bevy/pull/25653>。对应本项目：当前用
  子树签名而非 dirty flag，缓存容量由调用方 clear 控制，保持无全局状态。
- 巽为风 grid 宽度 Hug 行高 Fill（B-677）：fill_rows 条件由宽高都 exact
  放宽为 height.exact；宽度 Hug 时先用无界宽度/fill_height unsupported
  探测 fill-height 子项列宽，再按行权重分配并强制行高；高度 Hug 仍不支持。
  catalog limitation 改 no_grid_fill_height_when_height_hug；
  `core.xun` 覆盖 width Hug 时行高 35/75、根宽 120。
- 巽为风精确文本命中（B-678）：HitResult 增加 byte_offset；Engine::hit_test
  在自由 hit_test 之后用 headless text context 的 text_runs_position 计算
  精确 UTF-8 字节偏移；ellipsis 用 text_display，clip 用 text_content；
  JSON xun.hit 改用 Engine::hit_test。feature 增 text_byte_hit；测试覆盖
  title 20,20 的 byte_offset 与 JSON 输出。
- 巽为风文本 caret/selection（B-679）：新增 CaretGeometry 与
  Engine::text_caret/text_selection，复用 headless text context 的
  text_runs_caret/selection 返回绝对坐标；JSON 工具新增 xun.caret /
  xun.selection。feature 增 text_caret_selection；`core.xun(_json)` 覆盖
  title 光标/选区与工具输出；无新文本实现。
- 巽为风 catalog token 数值（B-680）：catalog_value/catalog_to_json 增加
  可选 Tokens 参数，输出 space_values（none/xs/sm/md/lg/xl）；xun.catalog
  工具使用 engine.tokens() 自动附带。feature 增 token_values；
  `core.xun_json` 覆盖 space_values / lg:16。
- 巽为风收尾回归（B-681）：Debug/Release 各 8 项相关 CTest 通过；
  `libliui_xun_card_demo` 真实 Wayland 启停并截图；文档链接 123/822/0。
  当前保留 limitation 及理由：no_global_role_registry（Scene roles 是
  值，不走全局）、no_image（图像资源所有权归应用/Canvas，不用裸值节点
  持有）、no_grid_fill_height_when_height_hug（无给定高度时的剩余空间
  不可定义）。不改变 ABI/World/LAP。
- 巽为风工具自描述（B-682）：catalog JSON 增加 tools（xun.catalog 等 10
  个工具的名字/摘要/字段）；xun.inspect 只收 scene/viewport/id，
  xun.validate 只收 scene/viewport/min_contrast，拒绝额外字段。feature 增
  tool_catalog；`core.xun_json` 覆盖 tools 与 foreign parameter 错误。
- 巽为风诊断修复建议（B-683）：Diagnostic 增加 suggestions，add_diagnostic/
  contrast/patch 错误按 DiagnosticCode 填入；JSON diagnostics 输出
  suggestions；catalog 另列 patch_ops（14 个 op）。feature 增
  diagnostic_suggestions、patch_op_catalog；`core.xun(_json)` 覆盖
  unbounded_fill/contrast 建议与 patch_ops 输出。
- 巽为风工具 schema（B-684）：catalog tools 每个工具增加 required/
  optional/types（保留 fields 并集）；覆盖 10 个工具；feature 增
  tool_schema；`core.xun_json` 覆盖 required/types/min_contrast:number。
- 巽为风 patch op schema（B-685）：catalog 增加 patch_op_schema，14 个 op
  各有 required/types（含 set_size/set_padding/set_gap/set_roles/
  insert_child）；feature 增 patch_op_schema；`core.xun_json` 覆盖
  patch_op_schema 与 insert_child 输出。
- 巽为风工具错误上下文（B-686）：json::Error 增加 code/suggestions；
  xun.patch 语义失败携带 diagnostic code/suggestions；error_response
  输出它们；feature 增 tool_error_context；`core.xun_json` 覆盖
  revision_mismatch error code/suggestions。
- 巽为风 patch operation 定位（B-687）：Diagnostic 增加
  optional<size_t> operation_index；patch 失败填入 0-based 索引；JSON
  Error 增加 operation，path 改为 patch.ops[i]<node>。feature 增
  patch_error_location；`core.xun(_json)` 覆盖多 op 失败索引与路径。
- 巽为风工具 returns/错误上下文（B-688）：catalog tools 每条增加 returns；
  missing_tool/unknown_tool/inspect node_not_found 错误带 code 与
  suggestions；feature 增 tool_returns；`core.xun_json` 覆盖 returns 与
  三类错误上下文。
- 巽为风 scene schema（B-689）：catalog 增加 scene_schema，描述
  Scene/RoleRecipe/Node/Layout/Style/StateStyle/SizeSpec 的 required/
  optional/fields 类型；Length/Insets 用说明对象；feature 增
  scene_schema；`core.xun_json` 覆盖 scene_schema/SizeSpec。
- 巽为风 catalog 诊断建议（B-690）：catalog diagnostics 条目增加静态
  suggestions（由 diagnostic_suggestions 生成）；feature 增
  diagnostic_catalog；`core.xun_json` 覆盖 suggestions 与 unbounded_fill
  文案。
- 巽为风修复闭环测试（B-691）：`core.xun` 覆盖 unbounded_fill → 读取
  suggestions → patch 修改根宽度 → 重新 solve 后诊断消失；验证建议可执行，
  不是纯文案；无新增 feature/limitation。
- 巽为风结果 schema（B-692）：catalog 增加 result_schemas，覆盖 Plan/
  SolvedNode/Box/TextBlock/TextLineBox/ResolvedStyle/TextStyle/
  TextShadow/Rgba/Diagnostic/Validation/NodeInspection/PlanDiff/NodeDelta/
  Measurement/HitResult/CaretGeometry；feature 增 result_schemas；
  `core.xun_json` 覆盖 result_schemas/SolvedNode/HitResult。
- 巽为风工具 envelope schema（B-693）：catalog 增加 tool_envelopes
  （success/error/ToolError 的 required/optional/fields）；feature 增
  tool_envelope_schema；`core.xun_json` 覆盖 tool_envelopes/ToolError。
- 巽为风 schema 一致性测试（B-694）：`core.xun_json` 用内部 Parser 解析真实
  catalog/plan 输出，对照 result_schemas 的 required/optional，验证 Plan 与
  SolvedNode 实际字段集合无缺失、无未声明；无运行时变化。
- 巽为风输入/包装 schema 一致性（B-695）：同一测试继续解析真实 Scene
  JSON 与成功/错误响应，验证 scene_schema.Scene/Node、tool_envelopes.
  success/error 与 ToolError 字段集合一致；无运行时变化。
- 巽为风工具错误码索引（B-696）：tool_envelopes.ToolError 增加
  code_values（missing_tool、unknown_tool + 全部 diagnostic codes）；
  feature 增 tool_error_codes；`core.xun_json` 覆盖 code_values 输出。
- 巽为风 catalog 自检（B-697）：`core.xun_json` 校验工具 fields ==
  required∪optional、types 键 == fields、required/optional 不重叠、
  patch_ops 名称集合 == patch_op_schema 键；无运行时变化。
- 巽为风 role recipe 校验（B-698）：solve/patch 增加 validate_roles，
  空名产生 empty_role_recipe_name、重名产生 duplicate_role_recipe
  warning；新增诊断码及 suggestions；`core.xun` 覆盖两条诊断。
- 巽为风 image 节点（B-699）：新增 Kind::image、Node::image/
  SolvedNode::image、ImageRegistry（应用拥有纹理）与 DrawResources；
  image 尺寸必须 Fixed 或有界 Fill，solve 不访问 GPU；缺失 image 名/
  子项/尺寸产生诊断；JSON/schema/catalog 同步；feature 增 image_node，
  移除 no_image limitation。调研：Figma ADR 以 registry 引用图片资源
  <https://github.com/DirectedEdges/specs/blob/66779dd8bf7bc299c1d8dfa21fa0cb60f75730d6/adr/063-image-content.md>；
  Dear ImGui 用应用持有的 texture id 交给渲染器，不替应用管理纹理
  <https://skia.googlesource.com/external/github.com/ocornut/imgui/+show/a2a3d80f0460287b4ebb09491eb8b2e46b1e6a7c/docs/FAQ.md>。
  对应本项目：节点只存资源名和尺寸，纹理所有权留在应用 registry。
- 巽为风 image schema 一致性（B-700）：`core.xun_json` 对 image Scene/
  Plan 继续对照 scene_schema.Node 与 result_schemas.SolvedNode，验证新增
  image 字段无缺失/无未声明；无运行时变化。
- 巽为风 card demo image 接入（B-701）：`examples/xun-card` 首帧用
  `Canvas::create_texture` 生成 64x32 纹理，注册到 `ImageRegistry` 的
  `card.artwork`；`DrawResources` 同时携带 badge leaf callback；Scene 增加
  Fill 宽/Fixed 88 高的 image banner，Window 高 340；真实 Wayland +
  `spectacle` 截图确认 image 可见。
- ABI 方法论口径整理（B-702，文档）：明确 ABI 是快照/验证/索引/差异的
  方法论，不把冻结作为目标；“ABI 相容性”统一为人类+LLM 从公开材料出发的
  公共契约相容性（可编译/运行/测试），不是旧二进制永久可用。README、
  PRINCIPLES、ABI-POLICY、API-STYLE、DEVELOPMENT、ARCHITECTURE、
  PUBLIC-UI-CONTRACT、MAINTENANCE、LLM 入口/词表与 AGENTS 同步；历史
  冻结记录保留在 docs/history，不改代码。
- 巽为风 hit_transparent（B-703）：Node/SolvedNode 增加 hit_transparent；
  hit_test 跳过该节点及子树（不影响布局/绘制）；JSON 解析/输出、
  scene_schema/result_schemas 与 LLM 词表同步；feature 增 hit_transparent；
  `core.xun(_json)` 覆盖遮挡节点与序列化。
- 巽为风 leaf 错误隔离（B-704）：新增 DrawIssue/DrawReport；leaf 失败只跳过
  该节点并记录 id/result/message，兄弟与后续子树继续画；无 report 旧重载
  仍返回首个错误；`core.xun_draw` 覆盖失败+成功 leaf 组合；feature 增
  draw_report（48）。
- 巽为风命中链（B-705）：HitResult 增加 chain（最深层→祖先→根）；
  hit_transparent 节点不进入链；JSON xun.hit 输出 chain；`core.xun`
  覆盖普通/透明遮挡链，`core.xun_json` 覆盖 hit 输出；feature 增
  hit_chain（49）。
- 巽为风文本对齐（B-706）：Style/ResolvedStyle 增加 text_align
  （start/center/end）；文本 content 盒按对齐收窄，绘制/hit/caret/
  selection 同坐标；JSON/scene_schema 同步；feature 增 text_align（50）。
- 巽为风对齐缓存键（B-707）：`cache_append_style` 加入 text_align，避免
  LayoutCache 复用旧对齐测量；`core.xun` 覆盖同一缓存下切换 center 后
  content 坐标变化。
- 巽为风 layout_exempt（B-708）：Node/SolvedNode 增加 layout_exempt；
  不占父级 flow/gap/溢出，父级定尺寸后按父内容盒测量/放置，child 顺序保留；
  Measure/helper/cache/JSON/schema 同步；`core.xun(_json)` 覆盖 Hug column
  中正常 text + Fill overlay；feature 增 layout_exempt（51）。
- 巽为风文本 span（B-709）：Node 增加 spans（text + 可选 text_color）；
  SolvedNode 输出 text_spans（解析颜色）；颜色不改文本几何，measure/
  hit/caret/selection 仍按整段；JSON/schema/cache/diff 同步，SetText 清空
  spans；feature 增 rich_runs（52）。省略号模式回退整段基础色。
- 巽为风 aspect（B-710）：Layout 增加 aspect；一轴明确时推导另一轴，
  两轴固定不改；非正/非有限报告 aspect_invalid（27）；JSON/schema/
  LayoutCache keys 同步；`core.xun` 覆盖 grid 300×300 与无效 aspect；
  feature 增 aspect_ratio（53）。
- 巽为风字号缩放（B-711）：Style 增加 text_scale，缩放解析后的 TextRole
  字号；非正/非有限报告 text_scale_invalid（28）；JSON/schema/cache 同步；
  `core.xun(_json)` 覆盖 0.5 字号与 0 值诊断；feature 增 text_scale（54）；
  不自动按容器 shrink-to-fit。
- LAP 截图编码（B-712）：`scripts/lap write_bgra_png` 对透明窗口整行快速
  交换通道，只对透明边带做反预乘；保持不透明/全透明快速路径。新增 3×1
  连续与不连续 alpha 回归；合成 2244×1434 约 2.03s→0.43s。不改变协议。
- 巽为风文本自动缩小（B-713）：Layout 增加 shrink_text/min_text_scale；
  高度确定时按 5% 步进缩小字号直到文本块不超过内容高度；复用
  text_scale_invalid；JSON/schema/cache 同步；feature 增 text_shrink（55）。
- LAP 可见性（B-714）：参考 AgencyFrameSnapshot 增加 frame_generation，
  每次接受 set_frame 递增并随 render.snapshot 返回；新增
  core.agency_frame_snapshot 测试；AGENCY-PROTOCOL 明确动作后 World 同步、
  time.control 只驱动 World 时间、缓存帧的宿主契约。不改 LAP 协议。
- 动画原语（B-715）：新增公开 header-only `libliui/ui/motion.hpp`
  （Bezier、Spring、ease）；内部 `ui/motion.hpp` 转发到它，删除
  `ui/motion.cpp`；`ui.core_state` 覆盖公开头与 `Spring::settled`；
  yinpanqimen 改为包含该公开头，保留自己的节奏常量。不动 C ABI。
- 主题颜色覆盖（B-716）：新增 `libliui_ui_theme_with_color` 与
  `Theme::with_color`；复制内置主题并覆盖一个基础颜色 token，源主题不变；
  派生 token 返回 UNSUPPORTED，颜色分量必须是 [0,1] 有限数；UI ABI
  符号/头快照与 LLM API 索引同步；`ui.theme_c`/`ui.theme_cpp` 覆盖。
- rich runs（B-717）：`TextSpan` 增加 `text_role`；`SolvedTextSpan` 保存
  解析后的 role/style；测量/行盒/绘制/hit/caret/selection 使用多 run；
  `text_scale` 按基础比例缩放各 run；省略号与 `shrink_text` 回退基础样式
  （新增 limitation `rich_runs_ellipsis_or_shrink_fallback`）。JSON/schema/
  cache/diff 同步；feature `rich_runs` 保持名称；不改变 ABI/World/LAP。
- rich runs 省略号/shrink（B-718）：`text_display_spans` 保存省略号显示的
  span 样式；`shrink_text` 逐 span 缩放并保留 role；移除
  `rich_runs_ellipsis_or_shrink_fallback` limitation（恢复 2 条）；
  `core.xun`/`core.xun_json` 覆盖，不改变 ABI/World/LAP。
- 颜色插值（B-719）：Style 增加 `text_mix` / `fill_mix` / `border_mix`
  （`ColorMix{from,to,amount}`），线性 sRGB 插值；amount 越界或非有限产生
  `color_mix_invalid`（29）；JSON/schema/cache 同步；feature 增 color_mix
  （56）；应用导航文字改用单节点 text_mix。
- 主题全 token 覆盖（B-720）：内部 Theme 增加派生 token override；`with_color`
  现在支持全部 22 个颜色 token；新增 `libliui_ui_theme_with_metric` /
  `Theme::with_metric` 覆盖 10 个度量 token；值必须有限（度量非负）；
  UI ABI/头快照与 LLM API 索引同步；C/C++ 主题测试覆盖。
- custom leaf / ui 桥接（B-721）：`core::Canvas::from_native` 提供帧内非拥有
  视图，custom leaf 可构造 `ui::Canvas` 调用 `ui::*`；yinpanqimen 的 hairline
  leaf 改用 `ui::Canvas::draw_separator`；C++ 无 C ABI 变化。
- 字体族入口（B-722）：公开 `libliui_core_font_desc`；`Application::set_fonts` /
  `libliui_core_application_set_fonts` 在窗口创建前重建 Wayland 字体状态；
  `libliui_core_text_context_create_with_fonts` 与 `xun::Engine::create_with_fonts`
  供 headless 测量；四族可选，无每节点 face；C ABI/头快照/API 索引同步。
- custom leaf 诊断（B-723）：`custom_leaf_needs_size` 在消息中指明明宽/高/两轴
  未定界，数值改用该轴的值；`core.xun` 覆盖固定宽 + Hug 高；复核
  `xun.hpp` 头注释，当前范围已包含 image/LayoutCache/rich runs/layout_exempt。
- Scene 动画值通道（B-730）：`Scene::animations` 命名 `ui::AnimatedValue`；
  `Style::opacity_channel`、`ColorMix::amount_channel` 在 solve 时按名读取，缺失
  报 `animation_channel_missing`（34）并回退；feature 增 scene_animation_channel
  （60）；JSON/schema/cache/merge 同步；宿主仍推进值/重建 Scene，不是自动时钟。
- 系统字体族枚举（B-739）：公开 `libliui_core_font_family` + `libliui_core_list_system_fonts`
  回调 API（C++ `core::list_system_fonts`）；返回代表 face 的 family/path/index 与
  CJK/MONO/SERIF flags，供设置面板字体选择；字符串只在回调期间有效。
- 运行时字体切换（B-738）：`Application::set_fonts` 在运行中把新 FontSpec 挂到下一帧；
  `WaylandState` 原位重建 Fonts、清 Shaper 缓存并重置 Atlas，保留 GPU/窗口表面；
  `xun::Engine::set_fonts` 重建测量上下文；调用方需请求一帧并丢弃旧 LayoutCache。
- 节点级缩放（B-737）：`Style::scale` / `scale_channel`；绘制围绕 box 中心仿射
  缩放，布局/命中/World 不变；无效值报 scale_invalid（35）并回退 1；feature 增
  node_scale（62）；JSON/schema/cache/merge 同步；应用按压缩放使用。
- Scroll 动画通道（B-736）：`Layout::scroll_x_channel` / `scroll_y_channel`；
  测量时按 Scene 通道取值并 clamp；JSON/schema/cache 同步；应用 side.scroll 使用。
- 多套命名主题（B-733）：`ThemeSet` 保存命名 Theme，提供 set/remove/find/clone/
  names/standard；standard 含 contrast/dark/light；C++ only、无全局注册表；
  应用 `--theme contrast` 与标准 ThemeSet。
- UI chip 自动测量（B-732）：`Kind::ui` 的 `ui="chip"` 在未定轴时用文本上下文
  画布调用 `ui::measure_chip`；JSON/schema 无需改；应用存盘按钮改为 UI chip。
- 动画自动推进（B-731）：`AnimatedValue` 增加 `response`/`bounce` 字段与
  `advance(dt)`；`Scene::advance(dt)` 遍历全部通道；feature 增
  scene_animation_advance（61）；仍由宿主调用，不是求解器时钟。
- UI 按钮自动测量（B-729）：新增 `libliui_core_text_context_canvas`（帧内/文本上下文
  所有，测量用）；`Kind::ui` 的 `ui="button"` 在宽/高未定时用临时 `ui::Canvas`
  调 `ui::measure_button`；应用历史按钮宽度改 Hug；其他 UI 控件仍需显式尺寸。
- UI 控件节点（B-728）：新增 `Kind::ui`、`Node::ui`、`UiRegistry` 与
  `DrawResources::ui`；回调收到 theme-aware `ui::Canvas`，节点有显式尺寸、
  id/box/命中/World 投影；register/ui_not found 返回 UNSUPPORTED；feature 增
  ui_node（59）、新增 ui_missing_name/ui_has_children/ui_needs_size（33）；
  JSON/schema/cache/diff 同步；应用把历史 chip 改为 UI 节点。
- 主题自定义色/文件（B-727）：Theme 保存命名自定义色（with_custom_color/
  custom_color/custom_color_names/clone，C API 同步）；xun Style 增加
  custom_text_color/custom_fill/custom_border，custom > mix > token，缺失报
  custom_color_missing（30），feature 增 theme_custom_color（58）；
  `libliui/ui/theme_file.hpp` 提供 apply_theme_text/load_theme_file/theme_to_text，
  逐行覆盖颜色/度量/`custom.<name>`，错误带行号；ABI/头快照/API 索引同步。
- 动画值通道（B-726）：`ui::AnimatedValue` 保存 Spring、target 与 value()，
  `set_target`/`advance(dt,response,bounce)`/`settled()`；宿主拥有帧泵，
  Scene/leaf 只读值；不引入全局状态或引擎自动时钟；`ui.core_state` 覆盖；
  应用 ViewState 的 nav/node 弹簧改用该类型。
- alternate 字体族（B-725）：`libliui_core_font_desc` 追加 alternate；旧
  struct_size 仍兼容；`LIBLIUI_TEXT_STYLE_ALTERNATE` / `core::TextStyle::alternate`；
  xun Style 增 `font_family`（default/alternate），JSON/schema/cache/diff 同步，
  feature 增 font_family（57）；应用 `--font-alt` 只切盘面角色。
- grid 填充语义（B-724）：`Kind::grid` 的 `Style::fill` 画在内容盒，
  不包含 padding；其他容器的 fill 仍覆盖整 box；`core.xun_draw` 覆盖
  10px padding 的 grid 只填 180×100；应用盘面视觉复核。
- 真实窗口 GPU 分项（B-644）：每个窗口 slot 可选 query pool，`draw()` 在
  主命令缓冲写 TOP/BOTTOM，槽位下次复用并等待旧 fence 后读为
  `last_draw_gpu_ms()`；`window_canvas_bench` 分开报告 mask batch 与主 draw。
  new 64 条路径 30 帧：mask GPU 约 1.80–1.98ms、主 draw GPU 约
  2.02–2.25ms（两次提交，分项不是单次完整帧）；reuse 主 draw 约 1.87ms。
  主 draw 分项不含掩码 batch。
- 真实窗口 present timing（B-645）：绑定 Wayland `wp_presentation`，在
  `prepare_present` 提交前请求 feedback，用 `clock_id` 时钟算
  `present_timestamp - request_timestamp`；`discarded`/Window 析构销毁
  pending feedback。真实窗口 reuse/new 中位约 8.95–8.99 / 7.71–7.92ms
  （请求 feedback 到 compositor presented，不是 GPU 时间）；无协议时无样本。
- 真实窗口路径基准（B-612）：新增
  `tests/benchmark/window_canvas_bench.cpp` 与
  `scripts/bench-window-canvas.sh`；64 条路径、5 帧预热 + 30 帧：reuse/recreate
  同几何约 0.034/0.057ms，每帧新几何约 20.8ms。真实窗口路径成本明显落在
  同步 mask 生成；帧间隔只能作调度参考。逐帧 `capture_next` 在本机即使
  0 条路径也约 323ms/帧，不能用作成本指标，已排除。B-641 已改为帧内
  批量提交，但仍是 draw 前一次同步等待，不是异步生成；GPU timestamp 已由
  B-643/B-644 覆盖 mask batch 与主 draw 分项，present timing 由 B-645 覆盖。
  B-764 复测新几何约 1.25ms，并新增 `capture_next_async` 与受控 capture
  基准；async 不阻塞产生帧，回调在后续帧递送同一份一次性 BGRA8。
- shell/PTY 等待错误（B-613）：`run_shell`/`run_pty` 在 `waitpid` 失败
  （如宿主忽略 `SIGCHLD` 导致 ECHILD）时不再把退出码留作 0，而是返回
  `LIBLIUI_RESULT_PLATFORM`；最终等待路径也重试 EINTR 并检查失败。
  `unix.shell` 增加 SIGCHLD 忽略下的 shell 与 PTY 回归。不要用未知退出
  状态伪造成成功结果。
- unixd PTY 细节（B-614）：`open_pty_master` 创建即设 `O_NONBLOCK`，用
  `ptsname_r` 避免并发 PTY 共享静态缓冲；unixd PTY 子进程清空信号屏蔽；
  `shell.start` 的 `timeout_ms: 0` 统一按默认 30000ms 处理，修复 tty 路径
  立刻超时的问题。`unixd.protocol` 增加 tty + timeout_ms=0 回归；修复前
  可复现 `timed_out: true`。
- unixd session 输出上限（B-615）：每个持久 session 的 `shell.output` 事件
  队列最多 256 个事件；不轮询导致队列满时设置
  `session output queue exceeded` 并终止进程组；PTY 最终 stdout 捕获最多
  4 MiB（`truncated`）。`unixd.protocol` 覆盖普通与 PTY 的持续 `yes` 输出
  回归，避免客户端不轮询耗尽服务内存。
- unixd 持久 PTY 等待失败（B-616）：`run_pty_session` 的 WNOHANG
  `waitpid` 返回 ECHILD 等非 EINTR 错误时标记会话 `shell wait failed`，
  不再无限循环或残留会话；`unixd.protocol` 通过 `preexec_fn` 启动
  `SIGCHLD=SIG_IGN` 的第二个 unixd，验证 PTY `shell.start` 返回等待错误。
- 远端 shell.poll 错误传播（B-617）：景的 ShellRunner 在 `finished` 结果
  带 `error` 时返回工具错误，不再把缺失的 `result` 当成默认失败结果；
  `finished` 缺少对象 `result` 也直接报错。`jing.agency_remote` 回归通过；
  该消费端错误传播目前是代码审查修复，服务端错误形状由 `unixd.protocol` 覆盖。
- unixd session 连接生命周期（B-618）：每个 session 记录发起
  `shell.start` 的 owner fd；owner 连接断开时服务端停止并移除它的 session，
  子进程不成为孤儿。其他连接仍可输入/信号/轮询，避免破坏景的多连接控制；
  `unixd.protocol` 用独立连接启动 sleep、断开后检查 pid 消失。
- unixd 服务退出停止会话（B-619）：SIGTERM/SIGINT 后关闭 listener，停止
  所有 session 并等待活动 worker/session 结束；用 `live_sessions` 计数覆盖
  已被 owner 清理移除但 worker 仍在的会话。`unixd.protocol` 保留 owner
  连接时 SIGTERM daemon，确认 sleep 子进程不成为孤儿。
- LAP 单客户端输入边界（B-620）：`session_serve_unix` 和
  `session_serve_stdio` 现在都限制未终止输入缓冲/单行 1 MiB，超限返回
  `INVALID_ARGUMENT`，不再等待换行或 EOF 时无限增长；`agency.unix` 保持
  连接不 EOF 验证服务端主动关闭，`agency.stdio` 发送超限输入验证退出错误。
- unixd 已完成 session 保留上限（B-621）：已结束且无人 poll 的 session 默认
  保留 5 分钟，由主循环过期清理；`LIBLIUI_UNIXD_SESSION_TTL_MS` 可覆盖
  （0 禁用），运行中 session 不受影响；`unixd.protocol` 用 100ms TTL 验证
  owner 仍在时 finished session 最终返回 unknown shell session。
- LAP 单客户端输出边界（B-622）：`session_serve_unix` 与
  `session_serve_stdio` 复用 4 MiB 输出拼装检查；响应/通知超限返回
  `-32002 response exceeds server output limit` 且保持连接；`agency.unix`/
  `agency.stdio` 通过带 4 MiB+ 节点值的 fixture 验证超限后仍能继续请求。
- lap 客户端边界（B-623）：`scripts/lap` 在发送前拒绝超过 1 MiB 的请求，
  读取响应按 4 MiB 限制（`readline(size)`），超限给出包含 input/output
  limit 的 `LapError`；`core.lap_robustness` 用 fake socket/stream 覆盖两条
  路径，不把超限请求送进 `sendall`。
- 本地 UDS EINTR 重试（B-624）：Agency 单客户端 `accept4`、`unixd`/Agency
  的 live-socket probe connect、unix client connect 和景备份 helper connect
  在 EINTR 时重试；`agency.unix` 用不带 SA_RESTART 的 SIGALRM 在 accept
  阻塞期间触发信号，确认 fixture 仍接受连接。
- 平台定位与 `yinpanqimen-qt` 一致：Linux 是唯一支持目标与硬基线；Windows
  仅保留评估，不承诺支持、时间表、二进制或功能等价，未来即使探索也可能只有
  残缺的 UI/Canvas 移植；macOS 无限期延后，当前 libstdc++/GNU C++26 基线与
  macOS libc++ 生态不一致。
- Linux：仅滚动发行版，当前验收基线 Arch Linux rolling；Wayland only，无 X11；
  systemd 262+（`sd-event` / `sd-bus`）；Vulkan 最低 1.3；不引入 Qt/GTK/SDL/
  GLFW/GLib/ImGui 或其他渲染回退。
- 阶段基线（用户 2026-12-19 确认，不可改）：当前只依赖并验收本机
  Arch Linux / KDE Plasma / KWin 6.8.4 / Wayland 环境；目标是先把
  产品做出来。具体发行版适配、其他桌面环境/硬件矩阵和跨环境 CI 留到后期，
  现在不要提前做发行版抽象、容器/兼容层或多环境测试矩阵，也不要改动这条
  基线。
- 编译基线：Clang 23+、C++26、libstdc++、x86-64-v3；公共 ABI 边界是实验性
  C ABI，C++26 封装是主要调用方式。细节以 `docs/history/DECISIONS.md`、
  `docs/ABI-POLICY.md`、`docs/PLATFORMS.md` 为准。
- 内置主题只有 Light=Paper、Dark=Obsidian。
- 许可证 MIT。Lyren（huxint，MIT）是架构参考和部分源码来源；已按固定提交导入
  的代码及其修改记录在 `src/core/detail/LYREN-EXTRACT.md`。之后再导入代码必须
  同时更新 `NOTICE.md`、`docs/PROVENANCE.md`，并保留版权/许可证。
- 维护方式是**事件驱动**：优先真实缺陷、性能退化和兼容性问题；修复进入
  core/ui 时必须保持通用，不为景夹带专属逻辑，也不借维护顺手新增功能。
  见 `docs/DEVELOPMENT.md`。
- 公共 C ABI、头文件路径和模块命名目前是实验性边界，不把 0.1.0 当作冻结
  或兼容承诺；采用 ABI 方法论，允许必要的不兼容调整，但必须同步更新 ABI
  符号/头快照、索引、契约、示例、测试和文档。ABI 快照、CI 默认预设矩阵
  （`calendar`/`calendar-static` 需外部 tyme，默认不纳入）、安装消费者
  smoke 与 ASan/UBSan 方法继续保留为测试门禁，不因取消冻结而删减。
- MCP 边界（B-582）：不实现 MCP server；Agent/AT 通过 World/Agency 的公开协议
  进入。MCP 客户端（让 Agent 使用外部 MCP 工具，作为手和脚）以后再做，当前不实现，
  也不为它预留协议或 ABI；不要让 MCP server 成为第二套语义入口。

## 当前演进方向

> 以下记录当前结构、可靠性和已知边界，不代表 ABI 冻结或近期功能承诺。

- 文档地图与归档整理（2027-01-01）：
  - 已归档至 `docs/history/`：`JING-DEEPSEEK-TODO.md`（DS/ARCH/FE 全部批次完成并在 note 终验）、`MAINTENANCE.md`（ABI 冻结前提已被推翻的旧维护清单）、`CANVAS-ROADMAP.md`（P0–P4 已完成的路线与 ImGui 对照）、`MATERIAL-C-DECISIONS.md`（C0 一次性决策原件，结论已并入 `MATERIAL.md` 与 `CANVAS-CONTRACT.md`）、`QIMEN-NATIVE-APP.md`（旧“把 examples/qimen 做成完整 App”目标，现行为验证 Demo，完整应用参考为外部 `yinpanqimen`）及 `IMPROVEMENTS.md` 全量完成流水。
  - 原位保留精简版 `docs/IMPROVEMENTS.md`，只列仍暂缓的 IMP-30（真实 KWin/EIS 半自动 smoke）、IMP-31（JPEG/WebP/GIF）、IMP-45（IME 高级状态实机端到端）与 IMP-49 收尾注记（DeepSeek 官方视觉已由 `DS-C1` 实测闭环，仅非 DeepSeek 自定义 `media_encoder` 外部端点验证暂缓）。2026-12-22 原始快照仍在 `docs/history/IMPROVEMENTS-2026-12-22.md`。不要把清单当成契约或冻结承诺。
  - 口径已统一校准：`DEVELOPMENT.md`/`TESTING.md` 改为本地增量验证优先（CI 全量矩阵兜底）且 ABI 门禁与 `ABI-POLICY.md` 实验性快照政策一致；`TESTING.md` 移除“屏幕阅读器不覆盖”过时项；`AGENCY-PROTOCOL.md` 顶部摘要更新 AT-SPI 已实现；景视觉默认按 `input_modalities` 自动开启（`JING_MODEL_IMAGE` 仅为强制覆盖）；Canvas A-33/P0–P4 阶段结束改为需求驱动（同步更新 `README.md`、`AGENTS.md` 顶部叙事、`CANVAS-CONTRACT.md`、`IMPLEMENTATION-STATUS.md`、`JING.md`）。
  - 根目录 `README.md` 已改为居中首屏 + Litty 主页图（`docs/images/litty-hero.png`）与景新组件化截图演示 + 完整保留全部哲学（离/坎彖传、薪火地水师、共同创造与 Grant 为礼、两扇门 Time/Grant、法与形、义肢非摄像头与 MCP 边界、Canvas 完备、许愿式与可验证边界、硬平台基线、中文词间关系、Anthropic 立场与法律提示）的版式。`docs/README.md` 是完整文档地图，`docs/history/README.md` 登记归档项。
  - 脚本维护：`scripts/check-world-coverage.py` 支持应用条目用 `sources` 数组声明多个源文件（Jing 已含 `main.cpp`、`app_world_projection.cpp`、`app_window_core.cpp`，修复了 ARCH-1 拆分 main.cpp 后 Jing 静态覆盖检查 MISSING 的 CI 门禁）；`scripts/check_docs_links.py` 跳过 `build*` 与 `packaging/arch/{src,pkg}` 构建副本目录。移动文档后务必跑这两个秒级脚本保持 `missing=0` 与 6 apps 全 `ok`。
- 待改善清单 P0 完成（B-745..B-748）：景摘要 `finish_reason=length/
  content_filter` 判失败（`summary_response_text`，`jing.agent` 覆盖）；
  新增 `cmake --workflow --preset verify-jing-release`（configure→构建全部
  目标→ctest，补 `jing-release` build preset）；CTest 对测试设置
  `SKIP_REGULAR_EXPRESSION "SKIP:"`（无 Wayland 的项显式 Skipped）；
  修正 AGENCY-PROTOCOL 景 render provider、IMPLEMENTATION-STATUS 符号/头
  计数、MODULES 未提供的建议预设与 TESTING 历史计数说明。
- 公开交互法层（B-749 / IMP-05）：新增 header-only
  `include/libliui/ui/interaction.hpp` 的 `ui::InteractionContext`
  （C++26，无新增 C ABI 符号）：稳定 Id、指针 hover/press/release/click/drag、
  focus/focus-visible、Tab/Shift+Tab、Enter/Space 激活、默认/取消动作、
  模态/浮层焦点陷阱与 roving focus；不绘制、不测量、不布局、不拥有控件值、
  无全局状态、不依赖 World/LAP。调用方按帧 begin_frame/interact/end_frame；
  可选用，不用时沿用应用自管焦点（B3 状态所有权不变）。指针仲裁按 interact
  调用顺序先到先得；焦点遍历按注册顺序；焦点陷阱限制焦点与键盘激活；
  文本输入/IME/滚轮不在此层。示例 `examples/ui-interaction`（target
  `libliui_ui_interaction_demo`），测试 `ui.interaction`；契约/架构/API 风格/
  词表/LLM 入口已同步；C ABI 封装另行决定。
- 公开 TextEdit 键位助手（B-750 / IMP-06）：`libliui_ui_text_edit_key` 与
  C++ `TextEdit::handle_key`，返回 HANDLED/COPY/CUT/PASTE/SUBMIT/CANCEL/
  IGNORED 和 changed；方向/Home/End 按逻辑行（软换行视觉移动仍由
  `ui::TextLayout`/应用负责），Ctrl 按词/文档边界，Backspace/Delete（Ctrl
  删词）、Ctrl+A、Ctrl+Z/Y/Shift+Z、Enter（多行换行/单行 SUBMIT）、Escape
  （CANCEL）、可打印文本（`insert_key_text`）和 Ctrl+C/X/V 动作；不取焦点、
  不接事件路由、不请求重绘，COPY/CUT 保留选区。C ABI 追加 1 个符号（UI
  736→737），无新库/头。
- text-input-v3 配合修正（B-751）：按 surface 保存输入法状态，焦点切换不发
  旧窗口的 surrounding/cursor；leave 向旧焦点发空批次清 preedit 并清 pending；
  绑定版本 2（旧合成器回退 1），v2 光标矩形随下一个 `wl_surface.commit` 生效；
  surrounding 超过 3800 字节按 UTF-8 边界截断并重映射 cursor/anchor。
  公共窗口与 Notepad 的 `set_text_input` 传入窗口 surface。
- TextEdit IME 修正（B-750/751）：`apply_text_input` 的 delete_before/after
  是字节而非字素、有选区时删除范围覆盖选区；按键文本回退在光标处（不再要求
  文末）移除。未覆盖：text_change_cause、content purpose/hint、v2
  action/language/preedit_hint；preedit 出现时既有选区不会先单独删除（与内部
  Ui 一致，commit 时替换）；KWin+Fcitx5 第一轮手测已覆盖主链路
  （docs/history/IME-RESEARCH.md §6），上述扩展项仍未验证。
- IME/text-input-v3 调研（B-751）：[协议 XML](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/text-input/text-input-unstable-v3.xml)
  规定 delete 长度按字节且相对选区、done 应用顺序为本端 preedit 清除→delete→
  commit→新 preedit、v2 cursor rectangle 要等 `wl_surface.commit`；对应
  本项目：公开 TextEdit 原先把字节当字素/选区时忽略 delete，v1 绑定让
  光标矩形过早生效。[Mozilla Bug 2048250 / D308254](https://bugzilla.mozilla.org/show_bug.cgi?id=2048250)
  记录不补 surface commit 会导致 v2 候选窗不跟光标（本项目由帧 callback →
  present 提交路径满足，帧外 set_text_input 需 request_frame）。[Chromium
  CL 8779365](https://chromium.googlesource.com/chromium/src/+/9f46ce1ffb4f516e9c5cf6e6de2c91d674a458de)
  对应 delete 范围覆盖选区的语义；[Smithay #1883](https://github.com/Smithay/smithay/issues/1883)
  与 [GTK serial MR](https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/384)
  说明部分合成器不因状态 commit 发 done、serial 语义有歧义：本客户端按 done
  批次应用文本事件、不依赖匹配 serial 才发状态；KWin+Fcitx5 首轮手测覆盖
  主链路，实验协议与 IBus 未验证。
- Wayland IME 协议族调研（2026-12-22，[docs/history/IME-RESEARCH.md](IME-RESEARCH.md)）：
  应用侧仍是 `text-input-unstable-v3` 接口 version 2（KWin 6.8.4 实机宣告
  manager v3 version 2）；`text-input-v2` 从未进入 wayland-protocols，是
  QtWayland/KWin 私有协议，v3 是重写；wayland-protocols 1.45 起在
  `experimental/` 开发 `xx-input-method-v2` + `xx-text-input-v3`（1.50 时
  接口 version 4/3，仍 experimental，KWin/Fcitx5/IBus 当前均未实现）。
  Fcitx5 5.1.25 支持 input-method-v1 和 wlroots input-method-v2；IBus 1.5.35
  支持 v1（1.5.29 起）和 v2（1.5.32 起）；KWin 6.8.4 只用
  input-method-v1，因此 KWin+Fcitx5/IBus 链路是
  应用→text-input-v3(v2)→KWin→input-method-v1→IME，均不是应用侧
  text-input-v3 的实现者。本项目继续只走 text-input-v3 v2、不做 v1/v2/X11
  回退；下一步按手测补 content hint/purpose、text_change_cause、
  action/language/preedit_hint、show/hide_input_panel、set_available_actions。
- text-input-v3 v2 实现完善度审计（2026-12-22，[docs/INPUT-STATE.md](../INPUT-STATE.md)）：
  当前是“可用子集”而非完整 v2 客户端：行为请求 10 项中 5 项已发、
  1 项仅固定值（content_type）、4 项未发；事件 9 项中 5 项完整、
  preedit_string 仅部分（cursor_end/选区清理
  缺失）、action/language/preedit_hint 接收后丢弃。高优先级：content
  hint/purpose 与 preedit_shown；从不发 text_change_cause；字段 A→B
  切换不强制 disable/enable。另有内部路径不一致：公开 API 已把内容区坐标
  加 CSD margin，但内部 Ui 直连 `wl::Input` 的 Notepad 调用未加（Notepad
  当前 margin=0，暂未触发）。真实 KWin+Fcitx5 第一轮手测已覆盖主链路
  （见下与 docs/history/IME-RESEARCH.md §6）；v2 扩展项仍待验证。
- 内部 Ui 按键重复修复（B-752，手测发现）：Notepad 把 `wl_keyboard` 的
  press+release 都传入 `FrameInput.keys`，内部 Ui 未检查 `pressed`，导致
  Enter/方向键/Backspace 的 release 被当作第二次按键；普通字符 release 无
  text，故此前不明显。`Ui::begin` 现在集中过滤 `pressed=false`（repeat 仍
  `pressed=true`），并加 `ui.focus` 回归。Jing 与公开
  `TextEdit::handle_key` 原本已过滤 release。
- Notepad 右键菜单修复（B-753）：编辑区 `text_area` 会先消费右键 press，
  应用必须在其前调用 `Ui::context_click`；Notepad 现在右键聚焦 editor 并
  打开撤销/重做/剪切/复制/粘贴/删除/全选菜单，动作复用原有编辑路径。
  `ui_agency.notepad` 在虚拟 KWin 下通过真实右键 + 全选断言。
- IME 手测第一轮（2026-12-22，KWin 6.8.4 + Fcitx5 5.1.25）：Notepad 的
  preedit/候选窗/提交/Esc/编辑与按键回退、景的焦点切换/Alt-Tab/多窗口/
  鼠标移动后输入均正常；长文本 >3800 字节的问题用户更正为发生在景会话
  输入框（不是 Notepad），Notepad 默认换行保持 false，根因与修复见 B-755。
  手测记录在 `docs/history/IME-RESEARCH.md`；后续待补项：content hint/purpose、
  text_change_cause、v2 action/language/preedit_hint、show/hide input panel、
  available actions、同窗口字段切换 re-enable、serial、IBus。用户总结
  （2026-12-22）：常用 IME 管理、输入状态管理和编辑功能均已实现、问题
  不大；上述 v2 扩展与 IBus 属后续完善，不阻塞当前常用路径。
- 景输入框长词折行（B-755）：core `wrap_paragraph` 在 UAX #14 无断点且最早
  候选已超宽时按扩展字素边界回退折行（仅单字素宽于 max_width 才允许溢出）；
  带空格长段落原本正常；补 core 与公开 `TextLayout` 4000 字节无断点测试；
  撤销 B-754 的 Notepad `word_wrap=true`，恢复原默认 false；用户复测景
  会话输入框长文本换行已解决。
- IME 下一轮优先级（2026-12-22，详见 docs/history/IME-RESEARCH.md §8）：
  KWin 6.8 实际会把 content hint/purpose、Fcitx5 preedit styling/range、
  language、show/hide input panel、enable reset 桥接给应用，因此 P0 是
  **content hint/purpose + preedit_shown**、**preedit cursor_end + preedit_hint**、
  **同一窗口字段切换重新 enable**；P1 是 language、show/hide input panel、
  text_change_cause、action/available actions（后两项在当前 Fcitx5 v1 路径
  可见收益较低）；P2 是 preedit 选区清理/大选区/serial/多 seat；实验
  `xx-text-input-v3`/`xx-input-method-v2` 暂缓（目标栈未实现）；text-input-v1
  与私有 v2 不追（都是 Wayland，不是 X11 回退；KWin 已支持 v3）。
- IME v2 P0/P1 已实现（B-756，2026-12-22）：公共 `TextInputState` 追加
  content_hint/content_purpose/change_cause/available_actions/field_id；
  事件追加 preedit_cursor_end/action/action_serial/preedit_hints；新增
  language 回调和 show/hide input panel API；核心发送 content type/
  available actions/cause，字段 id 改变时 disable+enable；Notepad/景已设置
  字段 hint/purpose/field id/preedit_shown；景 preedit 范围画下划线；
  TextEdit 增加 preedit range/hint getter。P2（preedit 选区内先行清理、
  超大选区、serial 完整状态机、多 seat、内部坐标、逐样式 hint 视觉）与
  实验性 xx 协议主动不做，原因和用户手测清单在 `IME-RESEARCH.md` §9。
  用户手测（2026-12-22）：基础回归、字段切换、preedit 范围通过；content
  hint 未单独确认；change cause 与 language/action/输入面板只实现，
  KWin 环境下未测到/未实际测试，**均不能记为已验证**。
- 文本排版能力（B-757，2026-12-22，IMP-07..11）：`libliui_text_style`
  追加 italic（Fontconfig 斜体面，无合成倾斜）、run 级 family/weight、
  line_height（逻辑像素最小行盒）、letter_spacing（簇间逻辑像素）、
  decoration_color/thickness；旧 struct_size 兼容；Shaper 缓存键包含字距，
  family 按解析后的面进入布局/Atlas 缓存，缺失字形回退全局链；UI document
  与 Markdown 支持 italic；xun 公开节点样式不接入新字段（IMP-37/B-778
  已决定，原因见 XUN limitations）；
  `core.cpp_application`、`jing.markdown` 回归通过。
- Markdown 下一轮范围调研（2026-12-22，详见
  `docs/history/MARKDOWN-RESEARCH.md`）：现有自研行级解析器缺 Setext/
  缩进代码/完整引用与列表/转义/实体/引用式链接与标题/图片/自动链接/
  删除线/任务列表/规范强调与代码 span；建议 vendor md4c 0.6.x（MIT、
  无依赖、CommonMark 0.31.2 合规、带 GFM 扩展）作为解析内核，目标方言
  CommonMark + GFM 核心，禁用原始 HTML、不联网取图、图片先 alt+链接回退；
  表格先保留等宽块并对齐/行内样式，任务列表只读；P1 再做 inline code
  底色、脚注/admonition、专门表格布局和真实图片。Markdown 输入快捷键/
  列表续行/围栏缩进属于独立 TextEdit 编辑辅助，不与解析器混做；源字节
  范围/编辑映射暂不做（md4c 无完整块级源位置）。
- Markdown P0 与常见编辑辅助已实现（B-758，2026-12-22）：vendored md4c
  0.6.0（MIT，tag v0.6.0）编译进 `libliui_ui`、符号不导出；新增
  `include/libliui/ui/markdown.h` 的 `libliui_ui_markdown_render`/
  `code_blocks` C ABI，`ui::markdown` 覆盖 CommonMark+GFM 核心（Setext/
  缩进代码/完整列表/任务列表/转义/实体/引用式链接/图片 alt+link/自动链接/
  删除线/表格），HTML 字面、不加载网络资源；`DocumentRun` 增加删除线；
  `ui::markdown_edit`（header-only）提供 Ctrl+B/I 强调与列表/引用 Enter
  续行，景输入框已接入；P1（inline code 底色、脚注/admonition、专门表格
  布局、真实图片）未做。
- 文本轮廓能力查询（B-759，2026-12-22，IMP-13）：新增
  `libliui_core_text_outline_supported` 与 C++ `Text::outline_supported`，
  只读扫描 glyph、不构造 Path；与 `outline` 共用 face/颜色位图/加载/
  outline format/decompose 检查；含彩色/位图字形时返回 false，回退走
  `text_draw`（彩色 atlas 不变）；现有 `outline` 的 UNSUPPORTED/Path
  不变语义保持；位图轮廓/纹理掩码仍未做。
- 手动压缩入口（B-760，2026-12-22，IMP-14）：`Agent::compact_now()` 按
  当前预算/目标水位压缩，不受 `compaction_enabled` 自动开关限制；GUI 输入
  框 `/compact`、RPC `{"type":"compact"}`、远端窗口异步 compact；回合中
  拒绝并提示，不排队；本地用专属 worker，成功/失败事件可见并持久化历史；
  `jing.agent`/`jing.rpc` 覆盖。
- RPC/无窗口远端 unixd（B-763，2026-12-22，IMP-15）：核对启动路径确认 `--mode rpc` 默认读取 `remote_host_default` 并建立远端 shell/`RemoteFileProvider`；`jing.remote_hosts` 增加默认主机 `fs_edit` 验证；修正 JING 旧“只用本地 shell”描述；`jing.remote_attribution`/`jing.remote_fs_edit` 保持通过。
- Canvas P1（B-764，2026-12-22，IMP-20..25）：Image Paint 追加
  `LIBLIUI_CORE_PAINT_FLAG_PATTERN`/`pattern_matrix`/`pattern_repeat` 与
  C++ `Paint::image_pattern`（逻辑原点、忽略当前变换、独立矩阵）；IMP-21/22
  正式声明预乘 stop 插值与无全局绘制状态；CanvasAgency 增加所有者作用域
  `begin/end_legacy_draw` 与 `:draw` 子节点；`window_capture_next_async`
  后续帧一次性 BGRA8；真实窗口路径/capture 复测见 PERFORMANCE。新增公开
  ABI 后需同步 core/canvas_agency 头/符号快照与 LLM-API-INDEX。
- Material v0（B-765，2026-12-22，IMP-26）：盘点与 Batch A/B 落地。公开
  `examples/canvas-acceptance` 增加 Material Paint + 额外纹理、自定义 4 顶点
  Material + vertex/fragment UBO 镜像与真实像素断言；`material.h` 记录 v0
  硬限制；离屏测试补非法 SPIR-V、null 顶点、非线性 Layer 与设备丢失后旧
  Material setter。详见 `docs/MATERIAL.md`。
- Material C0/D0（B-766，2026-12-22）：C1 不直接支持 backdrop/其他
  Layer/路径 mask，C2 保持 `LINEAR_BT2020` only，C3 维持 4 顶点受控
  strip，C4 per-draw 参数暂缓；均无 ABI 变更。内部基准新增
  `material-filter`/`material-paint`/`material-create`：filter draw GPU
  ~3.19ms、Paint ~4.41ms；64/128 Material 每帧 churn 可运行，129/200/255/256
  失败于 256 slot/延迟释放边界。C4/缓存只在真实需求与数据出现时重开。
- 桌面 IMP-27/28（B-767，2026-12-22）：portal stream 解析
  `source_type`/`mapping_id`，window source 拒绝 monitor stream；新增
  `libliui_desktop_session_streams_json`；EIS region mapping + ready 作为
  输入前校验，缺失返回 `INVALID_STATE`。文本改走 EIS text 事件，旧
  `CLIPBOARD` 枚举保留但返回 `UNSUPPORTED`，不再调用 Klipper；Agent schema
  改为 keyboard/text。构建要求 libei>=1.6；portal 不暴露被选窗口 UUID，
  因此不做 KWin active-window 身份比对。
- 原生多模态范围（B-768，2026-12-22）：IMP-29（DMA-BUF）与 IMP-38
  （桌面音频）归入未来原生多模态方向，当前不实现、不承诺；不要把它们
  放回近期待办或报告为可用。能力报告继续 `dma_buf=false`、`audio=false`。
- 桌面 EIS CI 验收（B-769，2026-12-22）：新增 mock portal + libeis
  fixture；`desktop.portal_eis` 自动验证 pointer/button/keyboard/UTF-8
  text/touch 注入。真实 KWin portal/EIS 半自动 smoke 仍为后期待办；真实
  portal 对话框不能安全自动确认，不进入 CI。
- 远端进程观测加固（B-770，2026-12-22，IMP-16）：RemoteFileProvider
  下 `process_list`/`process_inspect`/`process_tree` 明确拒绝，不回传本机
  `/proc`；`fs_watch` 错误提示轮询/远端 shell 替代。远端 inotify/进程
  协议仍不做，后续按真实需求决定。
- 景 PNG-only snapshot（B-771，2026-12-22）：启用 image 时
  `libliui_jing` 链接 `libliui_image`，render.snapshot 支持
  `format:"png"`；未启用时明确 unsupported。IMP-31 暂缓，当前不增加
  JPEG/WebP/GIF 解码，等真实消费需求再按格式加。
- 媒体流式解码与参考管线（B-772，2026-12-22，IMP-32）：`audio_decode`
  新增 stream open/read/seek/destroy 与 C++ `AudioStream`，调用方 buffer
  分块读取；`examples/media-pipeline` 用 stream、PipeWire output、player
  组成参考管线，含 seek/stop/finish；文档见 `MEDIA-PIPELINE.md`。不含网络
  流缓存/重采样/gapless/EQ。
- 文件选择器后台扫描（B-773，2026-12-22，IMP-33）：目录/树扫描在单个
  worker 线程执行，新目录请求通过 generation 取消旧扫描；
  `libliui_ui_file_picker_poll` 返回 changed/scanning，draw/事件入口也应用
  已完成结果；保留键盘/IME/选择语义；测试含 2000 文件大目录；不接 portal。
- 无头 Wayland/软 Vulkan CI（B-774，2026-12-22，IMP-35）：GitHub 容器
  安装 `weston` + `vulkan-swrast`，`scripts/ci_headless_wayland.sh` 用
  headless Weston + lavapipe 运行 `core.input_wayland`、`core.canvas_wayland`、
  `ui.button_wayland`；SKIP 视为失败。真实 KWin/Portal 等仍手动验证。
- CI 预设口径（B-775，2026-12-22，IMP-36）：默认矩阵见 `scripts/ci.sh`，
  不包含需外部 tyme 的 `calendar`/`calendar-static`；`media-asan` 已在
  GitHub workflow 的 sanitizer 步骤运行；文档统一用“CI 默认预设矩阵”并注明
  calendar 例外，不再写无条件的“全预设回归”。
- 静态 target 核查（B-776，2026-12-22，IMP-34）：公开 UI 源已在
  `libliui_ui_static`；仍缺 agency/agency_atspi/agency_host/ui_agency/
  canvas_agency/unix/desktop/tray 的 `_static`；CI 安装 smoke 仅覆盖
  static/media-static/file-picker-static。IMP-34 仍未完成。
- 静态 target 补齐（B-777，2026-12-22，IMP-34）：补齐上述 8 个公开模块的
  `_static`、静态 pkg-config、CMake config 依赖发现和 external consumer；
  新增 `jing-static` 预设并加入安装 smoke 默认列表；内部 `ui::Theme` 用
  `abi_tag` 隔离公开 `Theme` 的同名 ODR 冲突。安装 smoke 10/10 通过。
- 巽为风边界（B-778，2026-12-22，IMP-37）：不接入文本样式覆盖、grid
  跨格、flex wrap/min-max、RTL/绝对定位、复杂 paint、交互状态机、扩展
  validate/why/where、World/AT-SPI；`catalog().limitations` 10 条，XUN
  文档写明每项原因和替代路径。纯值 headless 定位不变。
- 托盘隐藏口径（B-779，2026-12-22，IMP-39）：当前只声明/验证 KWin（KDE
  Plasma 6）；其他 Wayland 合成器未评估。接受 xdg-shell 最小化 + 激活
  恢复现状，不实现 KWin 私有脚本/窗口重建，任务栏条目可能保留。
- AT-SPI 能力（B-780，2026-12-22，IMP-40）：World 显式 actions 按顺序
  投影为 AT-SPI 多动作并由索引路由；`libliui_ui_a11y_node` 追加
  action_count/actions，新增 `libliui_ui_a11y_take_action_requests`，旧
  角色推导单动作保留；World 节点新增 `text.rects`/C descriptor
  `text_rects`，供 Text 字符几何使用。C 符号 755。
- Path 布尔/变形评估（B-781，2026-12-23，IMP-41）：当前不做。Canvas 已有
  仿射变换，Path 已有曲线/形状/填充规则/bounds/contains/Text outline；无
  真实 union/intersect/difference/xor 或 morph 消费者。待具体几何需求出现
  再单独设计；不新增公共 ABI。
- World 并发评估（B-782，2026-12-23，IMP-42）：当前不做事务/expected_seq。
  一个 World 单一所有者，同一 server 的 Session 串行处理，host tick 在
  所有者线程推进；seq 是顺序/过期判断；原子复合操作由宿主显式原子命令
  提供，多 server/外部并发写不在当前保证内。
- ask_user_question 自由文本（B-762，2026-12-22，IMP-18）：工具 schema/回调增加 `allow_free_text`，答案 `UserQuestionAnswer.text`；GUI 模态增加“其他回答”输入框/提交按钮，Agency 暴露 `jing.question.text`/`jing.question.submit`；RPC/远程 `question_request` 带 `allow_free_text`、回答可带 `text`；结果保持 `selected`/`skipped` 兼容；`jing.agent`/`jing.rpc`/`jing.ask` 覆盖。
- 定时器持久化（B-761，2026-12-22，IMP-17）：`AgentSettings.timer_load/
  timer_save` 将 pending 定时器以 JSON 写入 SessionStore 的
  `session_timers:<session_id>`；GUI 按 SessionTag、RPC 按当前会话恢复/
  写回；RPC 启用定时器并按最近到期时间等待，发出 `timer_fired`；过期项
  重启后立即触发；`jing.agent`/`jing.timer_persist` 覆盖恢复与取消。
- 组合层：`libliui_agency_host` 已提供 World、可选 server、可选 AT-SPI 与单一
  UI 线程 tick；Notepad、UI preview、Qimen 与 Canvas acceptance 均已迁移。World
  仍是唯一语义中心。
- World 权威边界（B-464）：应用/UI 是焦点、文本、选区与 Canvas 状态的唯一
  写入者；World 保存共享语义快照并路由 action/command/input，不强制单焦点；
  `libliui_agency_host` 只做组合根，不拥有事件循环、handler 或状态路由。
- 公共 UI 交互/无障碍（B-464）：公开 UI 已增加通用事件分发，但全局焦点、
  键盘遍历、默认取消、浮层焦点陷阱与 roving focus 仍由应用/World 持有；
  公共节点/快照与可选 World 投影是当前无障碍边界。通用事件分发首版
  （`libliui_ui_event_*`、目标回调、有序分发链、TextEdit/FilePicker 适配器）
  已实现；首轮兼容性审计与增量审计完成（`docs/history/ABI-COMPATIBILITY-AUDIT.md`）。
  当时的 v0.1 ABI 冻结（B-465）已被作者于 2026-12-20 推翻并认定为错误
  决策；当前公共 UI 边界是实验性的。
- ABI 审计经验（B-464）：没有历史发布 tag 时，以公共头/符号快照、全预设
  构建测试、安装消费者和 sanitizer 矩阵作为首版基线；未来发布后保留旧安装
  前缀并做跨版本对比。外部经验建议 API 源兼容用 abi-compliance-checker、
  ELF ABI 用 libabigail/abidiff（参考
  [llama.cpp PR #28579](https://github.com/ggml-org/llama.cpp/pull/28579) 与
  [libabigail 文档](https://sourceware.org/libabigail/)；本机当前未安装这些
  工具）。
- ABI 实验性（2026-12-20，作者 wrz）：明确推翻 B-465 的 v0.1 ABI 冻结及
  B-448/B-449 中把稳定维护建立在 ABI 冻结前提上的部分，并认定过早冻结是
  错误决策；当前没有其他应用依赖 0.1 API，0.1.0 不是兼容承诺。当前采用
  ABI 方法论（快照、验证、索引、差异），不设冻结目标；研究依据：
  [SemVer 2.0.0](https://semver.org/)
  （0.y.z 允许随时变化）、[Rust RFC 1105](https://rust-lang.github.io/rfcs/1105-api-evolution.html)
  （1.0 才是稳定性承诺起点）、[Gabby ADR 0009](https://github.com/undreamt-oss/GabbyAI/blob/1ba6fa439124b430ab6fca115341cb728722adbd/docs/architecture/adr/0009-pre-1-0-extension-api-policy.md)
  （过早承诺兼容会冻结不完整接口）。ASan/UBSan、ABI 快照、安装 smoke 与
  CI 默认预设矩阵（calendar 需外部 tyme，手动追加）继续保留并照常测试。
- B2 重排（B-466）：`DocumentFlow` 追加 `update_anchored`/
  `clear_scroll_anchor`，锚点激活时从视口顶部条目局部测量，后台测量上方
  条目按高度差调整 scroll；景的 `EntryViewCache` 已接入并同步 flow scroll。
  用户在 B2 颜色管理主线后选择按顺序推进 HDR 原始输出/名义亮度验证、
  默认 SDR 的线性工作空间和应用级重新栅格化，B4 暂缓。真实显示器亮度/
  色彩测量明确不做（B-585，无测量设备；采用软件层编码/名义亮度校验与
  用户实际观察）；tone mapping 和 color-representation 扩展仍待决定。
- B2 HDR 输出首阶段（B-467）：保持预乘 sRGB 工作空间；内置 scRGB、BT.2100
  PQ、Display P3 交换链改用 `R16G16B16A16_SFLOAT` +
  `VK_COLOR_SPACE_PASS_THROUGH_EXT`，`ui.frag` 做最终输出编码；HDR 参考白
  203 cd/m²；窗口捕获按逆变换回 SDR sRGB；`CUSTOM`/`ICC` 仍仅图像描述。
  阶段一限制已被阶段二A 的 HDR 线性路径替换。
- B2 HDR 线性工作空间（B-468）：内置 HDR/宽色域窗口启用线性 BT.2020
  工作空间（1.0=203 cd/m²），每交换链槽位一个 RGBA16F 中间帧，经最终
  合成 pass 编码到 scRGB/PQ/Display P3；当时默认 SDR 保持 sRGB 路径，
  后续由 B-471 统一。HDR
  路径转换 sRGB 图元与 sRGB 图像/纹理样本；图层/material 中间结果属于
  工作空间；窗口捕获逆变换回 SDR sRGB；不新增公共 ABI。非 sRGB 公共纹理
  创建 API 已由 B-469 补齐。
- B2 非 sRGB Texture/Image（B-469）：`canvas.h`/`image.h` 追加源颜色空间、
  像素格式、扩展描述符和 `*_create_ex`；支持预乘 RGBA8/RGBA16F 与
  SRGB/SCRGB_LINEAR/BT2100_PQ/DISPLAY_P3/LINEAR_BT2020；Painter 通过
  Prim 位域把源颜色空间传到 shader，统一转线性 BT.2020 工作空间，最终
  sRGB 目标再裁剪。旧 `*_create` 保持 sRGB/RGBA8 快捷语义；C++
  `Canvas::create_texture_ex`/`Image::create_ex` 同步；不改已有 ABI。
- B2 HDR 原始输出验证（B-470）：`Renderer::capture_next_raw` 读取实际 RGBA16F
  交换链原始像素；`tests/integration/hdr_raw_verify.cpp` +
  `tests/integration/hdr_raw_wayland.sh` 在 KWin 虚拟会话校验
  scrgb/bt2100/display-p3 白色/0.5 灰的编码值和名义亮度（203/43.45 nits）；
  工具仅软件层验证；真实显示亮度/色彩测量明确不做（B-585），tone mapping
  和 color-representation 扩展仍待决定。
- B2 默认 SDR 线性工作空间（B-471）：所有窗口统一线性 BT.2020（1.0=
  203 nits）、每槽位 RGBA16F 中间帧和最终合成；DEFAULT/CUSTOM/ICC 8-bit
  目标最终 sRGB 编码；图层/material/mask/offscreen 也在线性工作空间混合，
  material shader 参数与输出按工作空间语义；offscreen CPU 编码 sRGB，
  UI 图形回归基线更新；`hdr_raw_verify` 的 HDR 模式路径不变；不改公共 ABI。
- B2 应用级重新栅格化（B-472）：注册/替换/注销图标推进内部版本，
  `Atlas::icon` 检测版本后清除图标缓存并重新栅格化；字形/图标/路径 mask
  仍按物理尺寸缓存，scale 变化自然重建。景在 `Theme` 对象变化时清空
  `EntryViewCache`、`DocumentHitTester`，输入 `TextLayout` 在下次访问时
  按主题重建；文档化应用自有栅格
  缓存需按物理 scale/主题/资源版本失效。景没有保留渲染条目的纹理缓存；
  不新增公共 ABI。
- HDR 色彩调研：[Wayland color-management protocol](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/color-management/color-management-v1.xml)
  明确 Windows-scRGB 允许负值/>1、需浮点格式，1.0≈80 cd/m²、参考白建议
  2.5375≈203 cd/m²；Windows-BT.2100 参考白同为 203 cd/m²。Vulkan WSI 的
  `PASS_THROUGH_EXT` 可避免与协议重复创建 surface color 对象；本机 Mesa
  在 `PASS_THROUGH_EXT` 下广告 16F/10-bit 格式，KWin 虚拟会话已通过四种
  模式的图像描述与捕获往返验证。
- 线性工作空间调研：[Skia color correctness](https://skia.googlesource.com/skia/+show/chrome/3469/site/user/sample/color.md?autodive=0%2F%2F)
  指出预乘、滤波、混合等线性操作需要在线性空间进行；[Flutter Impeller 纹理转换](https://github.com/flutter/flutter/pull/2217)
  按 render target 颜色空间转换输入纹理，而 render-target 纹理保持工作空间
  identity。用户选择先在 HDR/宽色域窗口启用线性 BT.2020 路径、默认 SDR
  保持 sRGB；`docs/history/MAINTENANCE.md` 记录的 203 cd/m² 参考白作为线性
  BT.2020 工作空间的 1.0。彩色缓存/图层切换 color mode 时必须失效或重建。
- Wayland 桌面捕获/输入调研（2026-12-19）：合法默认路径是 XDG Desktop
  Portal ScreenCast + RemoteDesktop；同一 RemoteDesktop session 可组合
  `ScreenCast.SelectSources`/`OpenPipeWireRemote`，`Start`/关闭仍走
  RemoteDesktop；输入优先 `ConnectToEIS` + libei。不要把
  `/dev/uinput`、合成器私有 fake-input、`wlr-screencopy` 或 staging
  `ext-image-copy-capture` 当作默认或无授权回退；本机 KWin portal
  版本与能力探测及可选模块设计见
  [`DESKTOP.md`](../DESKTOP.md)（壳层 `libliui_desktop`，Agent-first、
  捕获先行；输入事件走 EIS/libei，portal 授权/`ConnectToEIS` 仍走 D-Bus）。
  首版已落地：`libliui_desktop` 仅用 systemd/sd-bus 请求 RemoteDesktop+
  ScreenCast 权限会话；景底部“屏幕和键鼠控制”默认关闭，开启经 portal
  授权，状态在 World `jing.desktop_control` 与内部 Agent 工具
  `desktop_control_status` 可读；帧/输入数据面尚未实现（B-487）。
- 托盘/关闭到托盘（B-488）：可选 `libliui_tray` 用 sd-bus 实现
  StatusNotifierItem + DBusMenu；景关闭默认最小化到托盘，菜单恢复/退出；
  Agent 在 desktop control READY 后通过 `desktop_hide_window`/
  `desktop_restore_window` 自行避让，回合结束自动恢复。Wayland 没有通用
  unmap/unminimize：当前用 `xdg_toplevel.set_minimized` + `xdg_activation`，
  不保证移除任务栏条目；不要为此默认引入 KWin 私有接口。参考：
  [SNI](https://freedesktop.org/wiki/Specifications/StatusNotifierItem/)、
  [DBusMenu](https://sources.debian.org/src/libdbusmenu-qt/0.9.2-1/src/com.canonical.dbusmenu.xml/)、
  [xdg-shell 隐藏讨论](https://github.com/expo/exact/issues/2660)。实现见
  [`docs/TRAY.md`](../TRAY.md)。
- 桌面免干扰/root（B-489）：portal 授予的是权限，不是独占桌面；
  root/uinput 不改变 Wayland 的焦点/叠放，且绕过用户同意，因此不加入默认
  后端。替代路径是 Agent 自隐藏、ScreenCast window source、stream
  `mapping_id`/焦点校验；彻底隔离需用户主动进入独立会话/合成器/VM。详见
  [`docs/DESKTOP.md`](../DESKTOP.md) §2.3。
- 景 Agent 步数策略（B-490）：DSH `dsh-agent-loop` 明确无内置 turn
  budget（tool call/steering 可继续当前 turn，只有 goal 的
  `maxGoalRounds` 计轮次；Agent loop 设置只有并行工具数），因此景的
  `AgentSettings.max_steps` 默认为 0（无固定步数）；需要受控上限时才用
  `--max-steps` 或 `JING_MAX_STEPS`。不要把 8 步之类的临时上限重新变成
  默认行为。
- Agent 可信化（B-491）：桌面控制状态必须区分 portal 授权与数据面：
  `enabled/authorization=granted` 只是权限，`data_plane=unavailable`/
  `ready=false`/`capabilities=[]` 表示 PipeWire/EIS 尚未接入；不要把
  `authorized_capabilities` 说成可用能力。`jing.window` 的 value/active
  要与真实焦点/激活同步；xdg-shell 只在激活时带来信号，纯
  `w:minimized=false` 而不激活的合成器脚本不可观测。搜索结果按命中频道
  定位到主聊天或控制流，UI 与世界描述也写对应频道。
- World 可操作性（B-492）：设置面板必须在当前页发布真实控件节点（值、
  checked、disabled、动作），不能只发布 tab；审批弹窗的允许/拒绝需要有
  `jing.approval.allow` / `jing.approval.deny` 按钮节点并保留 dialog
  `allow`/`deny` 与快捷键；新增控件只在当前页或审批期间存在，由
  `next_dynamic_nodes` 清理。
- 桌面并入 Agency（B-493）：不再另设独立 desktop capability/session；
  桌面捕获/输入复用 LAP 的 `observe`/`input`，与现有应用 World 来源作为
  同一协议里的并行来源。`libliui_desktop` 只是实现 backend；Agency grant
  与 portal 显式授权仍是两道独立门槛，不能互相替代。`DESKTOP.md` 不再把
  “不并入 Agency”列为开放问题。数据面 source 选择形状仍在 P1/P2 定义。
- 托盘（B-494）：景托盘 IconName 为 `libliui-jing`，SNI `IconPixmap`
  必须非空；菜单随窗口可见性在“隐藏到托盘/显示窗口”间动态切换。
  `libliui_tray_set_menu` 必须发 `LayoutUpdated`，
  `libliui_tray_set_icon_pixmaps` 发 `NewIcon`；动态接口保持追加 ABI，
  不得破坏既有 create/items 调用。64/32/22 像素回退现在解码 `#embed`
  进二进制的 `assets/jing-icon/libliui-jing-{22,32,64}.png`（libpng 简化
  API），与桌面/窗口图标共用同一套由 Canvas 生成的图。
- 景的应用图标：`examples/jing-icon/main.cpp`（`libliui_jing_icon`）用
  公开 Canvas API 在 Wayland 窗口帧里画“离卦之窗”图标；捕获帧是预乘
  BGRA 叠在黑色清屏上，生成器按同一 `sd_rrect` 公式重算圆角窗底覆盖度恢复
  alpha（当前窗口 present 清屏不透明，不能靠 destination_out 输出透明）。
  `scripts/render-jing-icons.sh` 生成 `assets/jing-icon/libliui-jing-<N>.png`
  （16/22/24/32/48/64/96/128/256/512），`scripts/install-jing-icon.sh` 安装
  到用户 hicolor 主题；景窗口 `set_icon_name("libliui-jing")`，`jing.icon`
  测试校验图标 PNG 的透明圆角、离卦配色/中虚缺口与坎水线。不要改回旧
  太阳/山景临时图标，也不要移除 `Icon=libliui-jing` 的主题安装路径。
- 托盘复验残余（B-495）：SNI 必须提供 ToolTip；首次用户隐藏到托盘发送
  一次 `org.freedesktop.Notifications.Notify`（Agent 自隐藏不发），桌面
  通知服务缺席时静默失败；Agent 回合进行中点击
  托盘退出第一次只改为“确认退出”，第二次才退出，回合结束复位确认。
- 桌面能力层（B-496）：开关打开时桌面模块自动探测 KWin/portal/
  PipeWire/EIS/DMA 等后端并缓存；报告必须区分 protocol available 与
  implementation implemented，不能把未实现的 P1/P2/DMA 报成可用；
  `desktop_control_status` 的 `capabilities_report` 和 World
  `jing.desktop.capabilities` 是 Agent 决策输入；缓存 5 分钟（失败 30 秒），
  不再每次开关重新探测，Agent 只选 available 且 implemented 的路径。
- 桌面数据面模块层（B-497）：`libliui_desktop` 已有 PipeWire 捕获帧
  API（BGRA8 最新帧）和 libei/EIS 输入 API（pointer/button/scroll/
  keycode/touch）；Agency observe/input 桌面来源已由 B-498 接入，真实
  KWin/EIS 验收仍未完成；实现状态与运行期 readiness 以 B-499 为准。
- Agency 桌面协议（B-498）：`observe.desktop` 和 `input.desktop` 是
  observe/input capability 的桌面来源，不是独立 desktop capability；
  World 通过 desktop observe/input provider 挂接（景转到 `libliui_desktop`
  帧/EIS）；协议测试已覆盖，`implementation` 已由 B-499 翻转；
  真实 KWin/EIS 验收仍待。
- 桌面运行期真值（B-499）：能力报告 implementation.capture/input=true
  只说明代码已实现；是否真的有帧/设备必须看
  `libliui_desktop_session_data_plane_capabilities` 与景 status 的
  `data_plane`/`capture_ready`/`input_ready`/`capabilities`，不能把
  portal 授权或 implemented 当成实时可用。
- P2 触摸（B-500）：`libliui_desktop_session_touch` 与景
  `input.desktop` touch 事件已支持 down/move/up/cancel；真实 EIS 验收
  仍未完成。
- 数据面 fd 生命周期（B-501）：`sd_bus_message_read(..., "h")` 返回的
  fd 由 reply 消息持有，必须先 `fcntl(F_DUPFD_CLOEXEC)` 再
  `sd_bus_message_unref(reply)`；否则真实 `OpenPipeWireRemote`/
  `ConnectToEIS` 的 fd 会先被关闭，后续 fcntl 必得 EBADF。部分授权
  按实际授予能力进入 READY，只绑定/启动 granted 的子集；景请求 touch
  能力并由 status 暴露 `capture_error`/`input_error`。
- 多模态预留（B-502）：当前 Agent 仍文本；`agent_media.hpp` 定义
  provider-neutral 的 media/transport/content part 和 `AgentSettings`
  的 `model_media`/`media_encoder` 边界；`observe.desktop` 新增 `media`
  描述但保留旧 `image_base64`，当前只接受 kind=video；能力报告
  modalities/transports 明确 audio/dma_buf 仍未实现，artifact 已用于
  大帧观察。不要引入 ChatGPT/OpenAI 专有格式，未来适配目标是 DeepSeek
  原生多模态。
- ScreenCast PipeWire 协商（B-503）：参考 WebRTC 的
  `shared_screencast_stream.cc` / `screencast_stream_utils.cc`：必须用
  `pw_stream_new(pw_core)` 建在 portal remote 连接上（不能用会另连默认
  daemon 的 `pw_stream_new_simple`）；EnumFormat 提供 BGRA/RGBA/BGRx/RGBx，
  尺寸用 `SPA_POD_CHOICE_RANGE_Rectangle(1x1..UINT32_MAX)` 而不是写死
  1920x1080；Format 变更后要发 SPA_PARAM_Buffers（MemFd/MemPtr）。
  20261219 真实报告捕获报 `no more input formats`，根因是本项目原来只给
  BGRx+1920x1080 且用了 new_simple。KWin 6.5.4 曾因 PipeWire 1.6 minFramerate
 破坏 screencast（Debian #1131141，已修）；本项目 6.8.4 仍按上述格式全集修复。
  来源：https://raw.githubusercontent.com/mozilla-firefox/firefox/acb8d341ccc3275e6b4c6afdddfa04aaef724378/third_party/libwebrtc/modules/desktop_capture/linux/wayland/shared_screencast_stream.cc ，
  https://raw.githubusercontent.com/mozilla-firefox/firefox/acb8d341ccc3275e6b4c6afdddfa04aaef724378/third_party/libwebrtc/modules/desktop_capture/linux/wayland/screencast_stream_utils.cc ，
  https://bugs.debian.org/cgi-bin/bugreport.cgi?bug=1131141
- 大帧传输（B-504）：`observe.desktop` 的 auto 传输在 base64 >2 MiB 时把
  原始 BGRA8 写成 artifact，返回 `media.transport=artifact` 和
  `artifact_id`，大帧不返回 `image_base64`；读取走 `command artifact.read`
  （需要 command capability，单次建议 ≤1 MiB）。Agency server 输出超过
  4 MiB 时返回 `-32002 response exceeds server output limit` 而不是静默断连；
  输入超限仍断开。artifact 生命周期与压缩尚未实现。
- 第三轮收尾（B-505）：能力报告 `transports.artifact=true`；
  `observe.desktop` 的 provider `INVALID_ARGUMENT` 映射 `-32602`，其他
  provider 失败仍 `-32001`；景的 frame artifact 只保留最近 2 帧，新增
  `SessionStore::delete_artifact`（DB + hot/cold blob）清理更早帧；真实
  `observe.desktop` 大帧/`artifact.read`/inline 拒绝已由第三轮报告验证。
- 持久 artifact 保留（B-506）：`SessionStore::retain_artifacts` 按
  `image/bgra8` 保留最新 2 条；景启动时和每次 observe 保存后都裁剪，
  不依赖进程内队列，跨重启也收敛；删除同步移除 DB 行与 hot/cold blob。
- 保留硬化（B-508）：`retain_artifacts` 用 `rowid` 而非墙钟
  `created_at` 决定先后；景在 frame artifact put+retain 外层加 App
  互斥锁，串行化多客户端 `observe.desktop` 的写入与裁剪。
- portal 身份（B-509）：`libliui_desktop` 必须在同一 session bus 连接上、
  首次 portal 调用前 `org.freedesktop.host.portal.Registry.Register("libliui-jing", {})`；
  只安装 `libliui-jing.desktop` 不够，xdg-desktop-portal 1.22 从 systemd
  user unit 推导 app id（直接启动为空，`app-libliui-jing@…` 解析成 jing）。
  当前模块沿用景的 app id；通用 app_id 配置留待后续。
- 帧编码预览（B-510）：`libliui_desktop` 新增 PNG/JPEG 编码与等比 box
  降采样 API（`frame_encode`/`encode_bgra8`/`encoded_image_free`），私有
  依赖 libpng/libturbojpeg；`observe.desktop` 支持 `encoding`/`max_width`/
  `max_height`/`quality`，默认仍 bgra8，编码后 `media.kind=image`、
  顶层与 media 尺寸为编码后尺寸、`source_width/source_height` 为原帧；
  bgra8/png/jpeg frame artifact 共享最近 2 帧保留预算。
- 内置 OCR（B-511）：`libliui_desktop` 用 Tesseract C API 提供
  `frame_ocr`/`ocr_bgra8`（BGRA8→RGB，语言串如 `chi_sim+eng`），
  `observe.desktop` 增加 `ocr`/`ocr_languages` 并返回 `ocr_text`；
  默认仍不执行 OCR，真实帧 OCR 依赖本机 tessdata。
- KWin 窗口（B-512）：`libliui_desktop` 用临时 JS + D-Bus callback +
  `org.kde.kwin.Scripting` 提供 `windows_json`/`activate_window_json`；
  返回逻辑 frame/client/buffer geometry、desktop、output DPR 和 UUID；
  景 World 命令 `desktop.windows` / `desktop.activate_window`。只在本机
  KWin 可用时工作；点击内容用 `client_geometry`，scale 用
  `active_output.device_pixel_ratio`；不引入 `ext-foreign-toplevel-list`
  依赖。
- 高层输入（B-513，B-767 更新）：键名映射、`session_key`、`session_keycombo`、
  `session_text`；ASCII 用 US 布局 + 自动 Shift；非 ASCII 已改为 EIS
  text-capable 设备发送 UTF-8（等价文本 commit），Klipper 剪贴板模式禁用；
  `input.desktop` 支持 `key`/`keycombo`/`text`，原 keycode 兼容。
- 内部 Agent 桌面工具（B-514）：`desktop_windows`/`desktop_activate_window`/
  `desktop_observe`/`desktop_input` 四个工具与 App 回调；`desktop_observe`
  默认 JPEG 1280x720、artifact、OCR，只把 OCR/媒体元数据交给文本模型，
  剥离 `image_base64`；工具仍须按 status readiness 使用，未来 DeepSeek
  多模态 adapter 再把 artifact 变媒体输入。
- UTF-8 容错（B-515）：shell/tool 输出、事件文本、用户消息和
  `set_history` 全部经 `ensure_utf8`；`context_history`/模型请求/摘要用
  `dump(..., error_handler_t::replace)`。`tail -c` 截断多字节字符会产生
  非法 UTF-8，不能让它进入 history 后使 `message.dump()` 抛 316。
- 键码映射（B-516）：Linux 字母/数字 keycode **不是** `KEY_A + offset` / `KEY_0 + offset`；必须用显式表。此前 `keycombo ctrl+s` 实际发的是 ctrl+B，ASCII text 也会乱码；EIS 同批事件加严格递增时间戳与 2ms 节奏。真实 KWrite keycombo 保存已通过。
- 本地优先优化（B-517/B-518，用户 2026-12-19 放行）：B-517 的工具
  schema 按任务/授权裁剪已被 2026-12-20 工具常驻策略取代（见下文
  “工具可用性修正”）；`observe.desktop` OCR 按 session generation +
  原始帧内容 hash + 尺寸 + 语言缓存，命中 `ocr_cache_hit=true`，真实静态
  画面 2.354s → 0.046s。
- 帧变更检测（B-519）：`observe.desktop` 返回 `frame_hash` 与
  `frame_changed`；真实静态画面第二次 `frame_changed=false`；Agent 应在
  未变化且 OCR 缓存命中时复用结果，不重复观察。
- 工具结果引用化（B-520）：超过 8 KiB 的工具结果在模型历史中变成
  2000 字预览 + `text/plain` artifact 引用；完整结果仍在 tool_result
  事件和 FTS；用现有 `artifact_read` 回读；不新增工具 schema。
- 文本 artifact 去重（B-532）：`put_artifact` 对 `text/*` 用 128 位内容
  hash 复用已有 blob/ID；工具结果 preview 与完整事件共用同一 artifact；
  真实 fs_list 大结果从 2 个 artifact 降为 1 个。
- 工具策略缓存（B-533，历史，已随 2026-12-20 工具可用性修正删除）：
  旧版按 history 大小/数据指针和桌面授权状态缓存组策略；当前
  `agent_tool_allowed()` 只按数据面 READY 过滤 `desktop_*`，不再扫描历史。
- 静态工具目录（B-534）：内置工具 JSON 首次构建后静态缓存；每步只复制
  通过过滤的工具，不再重建/深拷贝整个目录。
- base64 剩余路径（B-535）：backup_agent 复用共享快路径，unix
  client 预分配直接写入；padding 语义不变。
- Agent 事件移动（B-536）：`EventFn` 按值接收事件，App 队列 move；
  大型工具结果不再在回调/队列/UTF-8 清洗层反复整串复制。
- base64 解码（B-537）：共享预分配解码；main/agent 改用；1MiB 约
  21.61→3.69ms；拒绝非末尾 padding。
- unix base64 解码（B-538）：client 预分配严格解码，unixd 流式解码
  预分配后 resize；远端 shell 数据路径补齐。
- 本地资源度量（B-521）：`memory_status` 的 `local` 报告 OCR/帧/结果预览
  计数、CPU 缓存/RAM，以及 ROCm/NPU 设备与运行时探测；当前
  `semantic_backend=false`，只探测不依赖；真实隔离景探测到 ROCm
  available、NPU device 但 OpenVINO 未装。
- 本机校验（B-522）：`fs_write`/`fs_truncate`/`fs_sync` 结果带 `stat`；
  shell exit_code、窗口 active 与本机 stat 直接作为验证，不为了确认
  再额外增加模型回合；系统提示已写入这条约束。
- 历史工具懒加载（B-523，历史，已被 2026-12-20 工具可用性修正取代）：
  普通消息核心降到 17 工具/9,232 字符；备份消息 25 工具/14,317 字符；
  `artifact_read` 和 `memory_status` 仍核心，历史/记忆/日志工具按当前
  消息或继续回合的最近使用暴露。
- 2026-12-20 工具可用性修正（取代 B-517/B-523 的工具组/关键词裁剪与
  B-533 的策略缓存）：内置工具 schema
  常驻（只有 desktop_* 除 desktop_control_status 按数据面 READY 裁剪）；
  大结果预览改头尾 1200/800 字符 + artifact_read 默认 4096 字节分页
  （artifact_read/session_read 豁免折叠）；observe_ms 默认 2000、各 wait_ms
  上限 300000、job_poll 加 wait_ms、shell_poll 等完成/超时、输出头尾截断；
  动态 system 状态消息（当前时间/上下文用量/待办清单）；新工具 fs_edit、
  memory_note（memory_notes 表）、todo_write/todo_read（session_todos 表）；
  可查看模式放行只读白名单；RPC/远程会话支持 ask_user_question。
- 2026-12-20 晚第二轮：`tool_result_preview` 移到 memory_service 供 GUI/RPC
  共用，有界读取工具全部豁免折叠（fs_read/fs_list/process_*/artifact_read 等
  32 个），默认尺寸 fs_read 16384 / fs_list 128 / process_list 50 /
  backup_inspect 8192 / artifact_read 8192，RPC 隐藏 desktop_*；
  shell_poll_wait_ms 默认 5000；compact_context 用 active_model；时间行加
  星期；session_read_json 输出 has_more/next_after_seq、read_entries 上限
  10000、远程 mirror 分页；SessionStore 加内部递归互斥量（访问器返回拷贝，
  sessions_snapshot()/entries_snapshot() 提供 UI 共享只读快照）；append_to
  就地更新 summary；
  user_checkpoints 每会话保留最新 64 个；append_entry 失败返回 0；后台事件
  不再 8000 截断。
- 2026-12-20 晚第三轮：`sessions()`/`entries()` 返回加锁拷贝；`append()`
  返回新 seq（0 失败），GUI/RPC 改用返回值；RPC 删掉外部 `store_mutex`；
  `AgentSettings.store_artifact` + `shell_result_text` 在截断时把完整输出存
  artifact 并在结果头部附 artifact_id/full_stdout_bytes/full_stderr_bytes。
- 2026-12-20 晚第四轮（性能）：`SessionStore` 新增
  `sessions_snapshot()`/`entries_snapshot()`：写路径使缓存失效，读路径懒拷贝，
  返回 `shared_ptr<const vector<...>>`；景 `draw()`/`sync_world()`/侧栏/
  搜索与命中路径改用共享快照，不再每帧复制整份 entries/sessions，
  `draw()` 的空会话判断改用 `newest_entry_id()==0`。
  `EntryViewCache::document_signature()` 对存储条目用 id/timestamp/长度等
  不可变标识、对 live 条目用 `live_generation`+live 槽位，只有无代际的
  合成条目才回退全文哈希；旧实现每次 draw 都会对可见条目全文做 FNV。
  `sidebar_session_items()` 的父索引改为 `unordered_map`（O(n)），App 按
  sessions 快照缓存扁平列表。实测当前 Release 1000 条 entries 一次拷贝约
  1ms，3.8MiB 全文 FNV 约 26ms；完整窗口 CPU 尚未在本轮回测。
- 2026-12-20 晚第五轮（UI 下沉）：
  - `ui::DocumentBuilder` 从景提升到公共 `libliui/ui/document.hpp`
    （`add`/`add_owned`/`make`/`clear`/`paragraphs`/`runs`）；景的
    `EntryViewCache`、展示文档以及命令/询问文档改用它；纯 C++ 公共头
    便捷器，不新增 C ABI 符号。
  - 景输入框改用公共 `ui::TextLayout`：折行、caret、selection rects、
    `position_at` 和 preedit 映射都由 UI 负责；删除景的 `InputLayoutLine`/
    `InputPrefixPosition`、逐码点 `Canvas.measure_text` 折行和前缀宽度表。
    景只保留滚动、键位映射、绘制和样式；文本绘制使用公共 core
    `draw_text_runs`，候选窗 caret rect 来自 `TextLayout`。`input_layout_`
    字段已删除，`input_select_line_at`/Home/End/垂直移动改用
    `position_at`/`caret_rect`；长词按公共 UAX 断行保持单行，输入框用
    `input_scroll_x_` 横向滚动跟随光标。
- 2026-12-21 第八轮（聊天窗口格式化 1/2）：核心文本加
  `LIBLIUI_TEXT_STYLE_MONO`（bit 4 → text::mono feature）；
  `libliui_ui_document_block` 追加 style/pad_x/pad_y（32→48，struct_size
  版本化，旧块兼容）：`LIBLIUI_UI_DOCUMENT_BLOCK_CODE/QUOTE/RULE`；
  `DocumentRun` 加 `MONO`；`ui::DocumentBuilder` 加 `add_runs`/
  `add_owned_runs`/`add_empty_block`；景新增 `examples/jing/markdown.hpp`
  轻量 Markdown 渲染（标题/代码块/引用/列表/分隔线/表格/行内粗体、代码、
  链接），assistant 条目走它；ABI 头快照同步，新增 `jing.markdown` 测试。
- 2026-12-21 第七轮（Agent 可用性 高/中）：`FileProvider::lock_path`
  跨进程 flock（锁目录 `$XDG_RUNTIME_DIR/libliui-jing-locks` 或
  `/tmp/libliui-jing-locks-<uid>`，0700 校验属主；远程经 unixd
  `file.lock`/`file.unlock`）；fs_edit 先 canonical 解析（symlink 编辑目标
  保留链接）再双锁（PathEditLock + 跨进程）；`replace` 遇 symlink 跟随、
  悬空报错；结果带 `context`（±2/±3 行、行 160B、总 1 KiB）。unixd
  `file.open` 拒绝 0/未知 flags。`EntryViewCache::source` 改持
  `shared_ptr<const vector<Entry>>`。远端设置：`RemoteSessionLink::send_async`
  + response/state 回显后才更新（失败提示），`SessionStore::set_session_settings`
  单事务 upsert。RPC：新客户端接入重放挂起 approval/question、
  `get_state` 加 `approval_pending`/`approval_command`/`question_pending`、
  待处理审批/询问允许任意同 uid 客户端回答。审批弹窗加“本回合全部允许”
  （A 键）/“本会话记住”、命令预览截断（600B）。`docs/JING.md`、
  `UNIXD.md`、`TESTING.md` 同步。
- 2026-12-21 第六轮（Agent 可用性）：远端会话（GUI 客户端连
  `--serve --headless` 或本机守护进程）的权限/模型设置必须经 RPC
  `settings.set` 落到服务端并写 `session_settings`；`broadcast_state` 带
  model/reasoning_effort/permission_mode，GUI remote `state` 处理同步本地
  agent 与 mirror store。`fs_edit` 改为原子替换（`FileProvider::replace`：
  同目录临时文件+fsync+保留 mode+rename+父目录 fsync）并按 canonical path
  加 `PathEditLock` 串行化，替换前核 size/mtime_ms 拒绝并发修改；远端经
  unixd `file.rename`（可选 chmod）/`file.remove`。unixd 新增每连接打开
  文件上限（默认 256，`LIBLIUI_UNIXD_MAX_OPEN_FILES`，1–4096）与目录
  上限 64。
- OCR 缓存预算（B-524）：8 条 + 1 MiB 文本上限，超限淘汰最旧；
  `memory_status.local.cache.l2.ocr` 报告 entries/bytes/limit/capacity/hits/misses。
- SQLite L3（B-525）：热库 `cache_size=-65536`（64 MiB）、
  `mmap_size=268435456`（256 MiB）；`memory_status.database` 报告实际值。
- 工具描述压缩（B-526，历史指标按当时裁剪后的 17 工具测得；描述压缩保留）：
  shell/桌面工具描述与参数说明压缩，核心 17 工具 schema 9,232→8,537 字符；
  不减少参数或工具。
- 工具描述二次压缩（B-527，历史指标同上）：fs/web/job/memory 描述继续
  精简，核心 17 工具 schema 8,537→7,077 字符；工具/参数/约束不变。
- 帧 hash 加速（B-528）：`frame_hash` 在 libxxhash 可用时用
  `XXH3_64bits`，否则 FNV-1a；真实 14.7MB 微基准 FNV 15.045ms vs
  XXH3 0.205ms；只用于本地 OCR/变化缓存，不是持久化 ID。
- 预览缩放（B-529）：整除比例走固定整数 box 快路径，2 的幂用移位；
  非整除预计算 x/y 边界；2560x1440→1280x720 JPEG 42.52→38.49ms、
  PNG 94.90→89.95ms；box 语义不变。
- base64（B-530/B-539）：实现已沉淀到
  `src/core/detail/core/base64.hpp`，统一 `libliui::base64`；景、
  unix/unixd、media oauth、agency-window-render 共用；1MiB 编码约
  6.95→2.69ms；解码改为 256 项查找表，同输入 A/B 约 2.07→1.14ms；
  `core.base64` 覆盖标准/URL 向量。
- 共享文本 artifact：`delete_artifact` 现在拒绝删除仍被热/归档事件引用的
  blob（B-540）；不要绕过该检查直接删 blob。
- image 像素变换（B-542）：`src/image/image.cpp` 的 premultiply/
  unpremultiply 有 AVX2 路径和标量回退；4096² RGBA 微基准
  premultiply 52.89→11.68ms、unpremultiply 40.02→27.20ms；
  alpha=0/255 用 65536 倒数保持无分支等价。
- PNG 单遍编码（B-547）：`src/core/detail/core/png.hpp` 用压缩上界
  一次写入，避免 libpng size-query 再压缩一遍；image encode
  104.60→54.45ms、desktop 完整 PNG 260.52→131.90ms。
- PNG 完整尺寸压缩（B-548）：共享头增加 libpng 完整写入路径，
  非预览 PNG 使用 level 4；image encode 54.45→47.28ms、desktop
  full 131.90→129.91ms；文件约大 2.2%（合成 1024 图），预览 fast 不变。
- PNG 过滤器（B-549）：完整 PNG 固定 `PNG_FILTER_SUB`；合成基准
  image encode 47.28→15.23ms、desktop full 129.91→9.19ms；真实截图
  测试 2-4 倍编码加速，体积 -4.8%~+7.4%。
- World 原则（B-550）：每个状态只有一个所有者，公共动作/命令/输入只有
  一条路由；应用/UI/Canvas 持有细节状态，World 保存带 seq 的公共语义并
  路由；AT/Agent 只覆盖已投影对象。不要再把 World 写成全部内部状态的
  副本，也不要声称未投影状态可被完整观察。
- World 覆盖清单（B-551）：`docs/WORLD-COVERAGE.md`/`.json` 记录参考应用
  的实际对象、动作、命令、输入、时间与 render provider；修改投影/命令/
  测试时同步更新，并运行 `python3 scripts/check-world-coverage.py`。
- 景滚动时间（B-552）：有 Agency World 时滚动动画使用 World time，
  无 Agency 时回退 steady clock；暂停时 dt=0；后台线程调度/超时仍是墙钟。
- Canvas acceptance 输入（B-553）：World pointer press 会映射到 blur
  slider 值但不触发捕获；`acceptance.canvas_agency` 验证节点更新后再由
  action 捕获。
- 文本 artifact hash（B-544）：`session_store.cpp` 优先用头文件内联
  XXH3_128bits，缺失回退 FNV-1a；74,779 字节约 0.626→0.016ms；
  新 XXH3 记录带 `xxh3:` 前缀（B-545）；查询兼容无前缀 XXH3 与旧
  FNV-1a-128 行，旧库去重继续可用。
- artifact 引用边界（B-546）：事件 `artifact_id` 是强引用并受删除保护；
  桌面 frame artifact 是“只保留最近 2 帧”的缓存，事件 JSON 中旧 frame
  id 可能失效，需要重新 observe；不要把 frame id 当持久引用。
- PNG 预览（B-531）：缩小预览用 `PNG_IMAGE_FLAG_FAST`，完整尺寸保持默认
  压缩；2560x1440→1280x720 合成基准 89.95→36.83ms、字节 5,393→27,750；
  是速度/大小取舍，不能用于需要最小 PNG 的交付。
- 滚动锚定参考（[CSS Scroll Anchoring Level 1](https://drafts.csswg.org/css-scroll-anchoring-1/)）：
  锚点节点移动时按其相对视口的位移补偿 scroll，显式滚动会使锚点失效并
  重新选择，且可关闭锚定。本项目对应条目级锚点、显式滚动/底部跳转清除
  锚点；宽度变化本身就是需要补偿的重排输入，因此不沿用 Web 规范中
  width/height 变化抑制调整的规则。
- 公共帧外文本与 Document 布局：`libliui_core_text_context_*` 提供无 Canvas
  的文本 measure/hit/position/selection；`libliui_ui_document_hit_tester_*` 与
  C++26 `DocumentHitTester` 借用主题并复用该上下文，支持 Document
  measure/position_at/link_at。景已改用后者，不再链接 `libliui_core_internal`。
- 公共多行文本控制器：`libliui_ui_text_edit_*` / C++26 `ui::TextEdit`
  管理文本、grapheme 选区、撤销/重做、IME preedit、按键文本回退和单行/
  多行插入；`apply_text_input` 按协议顺序（清除已有 preedit 等价于零宽、
  delete→commit→preedit，删除长度按字节并覆盖选区）并最多产生一次撤销
  快照；按键回退在光标处移除。`libliui_core_text_grapheme_next/prev/floor/ceil`
  暴露公共 UAX #29 边界，供公共 UI 和外部调用方使用。控制器不包含布局/
  window/theme 依赖，也不取焦点/事件路由；B-750 提供可选
  `libliui_ui_text_edit_key`/`TextEdit::handle_key`（逻辑行方向/Home/End、
  Ctrl 词移动、Backspace/Delete、Ctrl+A、撤销/重做、Enter/Escape、可打印
  文本、COPY/CUT/PASTE 动作；软换行视觉移动仍归 `ui::TextLayout`/应用）。
  景的多行输入框已改用该控制器，折行/caret/selection/position 几何改用
  `ui::TextLayout`，景保留滚动、自己的视觉行键位映射、绘制样式与焦点策略。
- IME/撤销设计的参考：preedit 不是文档内容也不进入 undo；一次 IME commit
  及其前面的 fallback 删除应作为一个事务。参考
  [gpui-kit input state](https://github.com/longbridge/gpui-kit/blob/main/crates/base/src/input/base/state.rs)
  与
  [buiy editing-and-ime](https://github.com/intendednull/buiy/blob/main/docs/specs/2026-06-09-buiy-text-rendering-design/editing-and-ime.md)。
- GPU stencil 路径填充已实现（B-580）；更细粒度授权属于后续可靠性和完备性工作。Paint blur、color-matrix、shadow、glow 已实现。
  设备丢失重建已实现（重建逻辑设备/交换链与内部缓存；恢复前的公开 GPU 句柄
  失效）。
- **景（jing）项目**：实现愿望的原生 Agent 窗口，基于 `libliui_ui` 和可选的
  `libliui_unix`。`libliui_unix` 已提供环境探测、能力清单、shell 执行与 PTY
  命令执行 C ABI；
  最大区别/性能取向：景把系统能力原生链接进 Agent 进程，不做工具壳、
  Node/DSH 工具运行时或本地 HTTP 桥；`shell_tty` 通过 `libliui_unix` PTY
  ABI 使用真实 POSIX PTY（真实控制终端/作业控制），shell/PTY 任务和原生文件句柄可跨
  工具步骤保持，默认本地走 `libliui_unix` C ABI，`--unix-socket` 仅用于
  服务化/远端。真实 shell 仍复用系统工具，性能不是绕过权限/审批的理由；
  详见 `JING.md` §1.1 与 B-437。
  景首版窗口、Agent Loop 与 `--agency` World 控制面已在 `examples/jing`
  落地；`libliui-unixd` 首版 UDS 服务和协议测试已落地，远程经 SSH/PAM
  转发；景已可用 `--unix-socket` 切换到服务端能力；SSH 密钥登录下的
  `UsePAM yes` 会话已由临时 sshd 集成脚本验证；密码认证/PAM 代码路径另有
  私有 user namespace + `pam_permit` 自动脚本验证（真实系统账号密码与宿主
  PAM 策略仍未验证）；真实
  模型账号 token 已在独立临时 RPC 实例中验证（模型调用、备份/恢复/演练与
  operation_context）；`libliui_unix` 已有声明式能力描述，系统工具按 PATH
  探测后进入提示词；`libliui_unix` 已提供远端 unixd 文件/目录句柄
  provider（C ABI 与 `RemoteFile`/`RemoteDirectory`）；景在
  `--unix-socket` 时把 `fs_*` 接入该 provider，远端文件工作区根取 unixd
  cwd，本机工作区仍用于本地备份/状态，远端 `fs_watch` 返回不支持；景现在是默认 Light 三栏界面（会话栏/推理对话/实时系统
  I/O），会话使用追加日志与 Agent 历史恢复，`examples/jing/session_store.*`；
  右侧 shell 流来自 `libliui_unix_shell_run_stream` 与
  `shell.run.stream`；Agent 的 shell 是任务式执行，模型用
  `shell_poll`/`shell_stop` 在命令结束前监控和中断，`shell_input`/`shell_signal`
  提供本地 stdin 与进程组信号，UI 有同一停止入口；
  文件操作改用 `fs_open`/`fs_read`/`fs_write`/`fs_truncate`/`fs_stat`/`fs_sync`/
  `fs_close` 的原生 fd 句柄（本地 provider；`--unix-socket` 窗口模式走远端
  provider），目录遍历使用 `fs_list` 原生目录句柄，不再提供
  传统整文件读写工具；低频复杂操作仍复用 shell 系统工具；Agent 还可用
  `tool_create`/`tool_update` 创建并迭代自己的 manifest + bash 工具。
  会话存储已迁移到 SQLite WAL + FTS5 trigram，保留旧 JSONL 导入；文件系统
  能力单独探测，btrfs 子卷才启用快照；大事件正文落 `blobs/`，Agent 请求
  使用有界上下文窗口；被裁剪的历史可通过 `session_search`、
  `session_read`、`artifact_read`（以及 World 的 `session.search`/
  `session.read`/`artifact.read`）按需回查。
  - 文件事件使用 `fs_watch`/`fs_watch_poll`/`fs_watch_close`（Linux
    inotify）。已知限制：inotify 不递归，子目录需逐个加 watch；新目录
    watch 建立前内部可能已有文件，必须立即扫描；事件队列会溢出，看到
    `overflow: true` 要重新扫描。参考 man7/inotify(7)
    (https://kernel.googlesource.com/pub/scm/docs/man-pages/man-pages/+/refs/tags/man-pages-6.7/man7/inotify.7)。
    `jing.agent` 会实际填满队列验证 overflow；系统队列上限过大时跳过该子测试。
  - 每轮 Agent 结束调用 `SessionStore::automatic_snapshot(7)`：只有状态目录
    是 btrfs 子卷才创建只读快照并保留 7 个；普通文件系统是空操作。
    `jing.storage_snapshot` 用 fake `btrfs` 验证路径/保留逻辑，真实快照
    已在 `/mnt/data/jing-log` 子卷验证创建成功且 `ro=true`；会话状态目录
    需要指向该子卷，且删除旧快照需要 btrfs 管理权限。
    btrfs 快照调研（2026-12-18）：快照不包含嵌套子卷；`/home` 是 `@home`
    子卷，但 `~/jing` 当前只是空目录而不是子卷，因此面向工作区的快照需要
    先创建独立子卷。快照会保留已删除的敏感数据（见 ArchWiki Security#Snapshots），
    root helper 必须白名单 operation、校验路径与调用者 UID，不能暴露任意
    root shell；删除快照要用户主动确认。参考 kernel.org btrfs 邮件列表
    “using snapshot for backup: best practise?” 与 ArchWiki Security。
    设置面板“备份”页右列是 btrfs 快照区：快照源/是否子卷/helper 可用性、
    初始化工作区子卷、创建只读快照、自动快照开关、快照列表与两次点击确认删除。
    `backup_helper.cpp` 编成 `libliui_jing_backup_helper`，默认安装到
    `${CMAKE_INSTALL_FULL_LIBEXECDIR}/libliui_jing_backup_helper`（当前
    `/usr/local/libexec/`，`JING_BACKUP_HELPER` 可覆盖）；应用只调用
    root 拥有且 group/other 不可写的 helper，经 `pkexec` 走 Polkit/PAM。
    helper 白名单 `ensure-subvolume/snapshot/snapshot-prune/prune/delete/list`，
    校验 PKEXEC_UID、家目录、源子卷、root 所有 0755 快照目录和 `jing-`
    名称；快照目录是状态目录下 `snapshots/`。`jing.backup_helper` 在用户
    命名空间验证初始化/快照/列表（跳过无 userns 或非 btrfs 环境）；真实
    删除需 root/Polkit，未在自动测试中覆盖。备份页签有
    `btrfs_helper_authorization_cache` 开关：开启后首次 helper 操作通过
    `pkexec systemd-run` 起 1800 秒 TTL 的 root `helper serve`，uid 专属
    抽象 socket + SO_PEERCRED，仅同 uid；每请求 fork/exec helper 白名单并
    设 PKEXEC_UID；关闭/到期即退出，不改 Polkit 规则；缓存开启时服务启动
    失败直接报错。`serve` 的 ping/list/shutdown 已在用户命名空间测试。
    状态页签 `state_retention_enabled` 默认开：状态备份保留最新一份和最近
    24h 全部，其余按 14d 每日/8w 每周/6m 每月时间桶自动清理（手动/Agent 都参与；目录需为
    `jing-state-*` 普通目录），启动、Agent 状态备份和 UI 维护任务触发。
    备份页签 `git_history_retention_enabled` 默认开：活动 Git 裸仓达到
    2000 提交/180 天阈值时移到 `<repo>.archives/<timestamp>/` 并重建，
    原提交哈希保留，旧 backups.target 改指归档；旧归档只清理全部存活记录
    为 auto/checkpoint 的归档，manual/agent/pre_restore 和最新存活 Git
    备份保护整个归档。启动、Agent Git 备份和 UI `backup.git.history`
    任务执行；归档根本身加入写路径 guard。
    热库容量：Agent `memory_status` 读 `SessionStore::storage_stats`；
    `memory_db_limit_bytes` 默认 1GiB、`memory_blob_limit_bytes` 默认
    512MiB。超限时 `put_artifact` 明确拒绝，大事件回退为带“存储降级”
    标记的 2KiB UTF-8 预览且事件不丢。
    冷归档：非当前会话按 `memory_archive_days`（默认 90）或热库超限时
    迁移到 `archive/jing-archive.sqlite3`（events/operations/FTS）与
    `archive/blobs/`，含 session_state/user_checkpoints；搜索/读取/
    operation_by_id/read_artifact 联合冷库；`switch_to` 解冻；迁移后
    checkpoint+VACUUM；state_backup 包含 archive/。
    远端 unixd 归因研究见 `docs/history/JING-RESEARCH.md` §5：
    hello 需未来增加 host_id/boot_id，operation 需执行 host 字段，journal
    对跨主机必须 fail-closed；当前只研究未实现。
  - 设置面板“恢复”页签：从 `backups` 中过滤目标仍存在的 Git/btrfs 备份，
    先只读比较（Git `diff --name-only`；btrfs `rsync -anc -i`），可勾选
    差异文件后“恢复选中/恢复全部”。Agent 无恢复命令，只能用户界面触发。
    恢复前必须先建安全备份：Git 在选中 bare repo 建 `pre-restore` 提交；
    btrfs 经 pkexec helper 建 `pre-restore` 只读快照；安全备份失败则不恢复。
    恢复本身用 `git checkout` / `rsync -aI`，不删除当前新增文件；恢复写
    operations（tool=restore，event/result seq 为 0），pre-restore 写
    backups。`jing.recovery` 验后端，`jing.recovery_ui` 用界面点击验 Git
    单文件恢复/账本/安全备份。恢复视图另有“导出离线包”：Git 用
    `git bundle create ... HEAD`（选中提交必须是 HEAD 祖先）写
    .bundle/.txt/.sh，btrfs 用 rsync -a 复制快照目录并写 .txt/.sh；脚本
    接受目标目录，供 live/离线环境主动恢复。`jing.recovery` 验导出与脚本；
    btrfs 快照真实恢复与 root/Polkit 流程仍未全验。
  - 选择性状态备份：状态页签选择 `state_backup_path`，手动“立即备份景状态”
    用 SQLite online backup API 复制 jing.sqlite3，并只递归复制 blobs/ 与
    tools/；不复制 deepseek-account/device.json、exports/、snapshots/ 和未知
    文件，写 README，backups 记 kind=state；状态恢复需停景后离线复制；
    `jing.state_backup` 验数据库/白名单/排除项。
  - 进程观测用 `process_list`/`process_inspect`/`process_tree` 读取本机
    `/proc`；这些工具不跨 unixd 远端主机。
  - 终端语义用 `shell_tty`（经 `libliui_unix` PTY ABI 的真实 POSIX PTY，
    独立会话/控制终端）；stdin 管道用
    `shell` 的 `stdin: true`。PTY 复用同一套 job_id 控制。
  - unixd 已新增 `shell.start`/`poll`/`input`/`signal`/`stop` 持久作业协议
    （普通管道 stdin/信号），ServiceClient/景远端 ShellRunner 已接入；
    `tty: true` 使用服务端 POSIX PTY，远端 `shell_tty` 已接入。
  - DeepSeek 账号登录通过 browser OAuth/PKCE（`platform.deepseek.com/auth-api/v0/dsh/*`）
    保存 token；模型请求优先用 `x-dsh-auth-token`，否则回退 API key。
    账号面板在左栏“设置”；发送钮左侧管理当前会话的模型/思考强度。
  - 发送钮左侧还有权限模式（`read_only`/`workspace_write`/`full_access`），
    按会话保存；工作区默认是 `$HOME/jing`（启动时创建并切换进程工作目录），
    路径存 `app_settings.workspace_root`，`JING_WORKSPACE` 可覆盖；默认备份
    范围 `app_settings.backup_source` 初始化为同一路径；完全权限跳过
    shell/文件写入审批。
    Arch 打包在 `packaging/arch/PKGBUILD`（split：`libliui` + `libliui-jing`，同一次
    CMake 构建，`LIBLIUI_BUILD_{NET,UNIX,UNIXD,DESKTOP,TRAY,JING}=ON`，`BUILD_TESTING=OFF`，
    `CMAKE_INSTALL_LIBEXECDIR=lib/libliui-jing`）；`source` 克隆仓库自身 `main` 提交，
    所以改完代码要先提交再 `makepkg`。依赖清单与验证方法见 `packaging/arch/README.md`；
    `contrib/systemd/libliui-unixd.service` 的 ExecStart 是 `/usr/bin/libliui_unixd`。
    设置面板含账号/工作区/主机/备份/恢复页签（原备份/快照/状态合并成“备份”一页两列：
    左列 Git + 状态备份，右列 btrfs 快照；World 节点 id 沿用 `jing.settings.backup.*`、
    `jing.settings.snapshots.*`、`jing.settings.state.*`）。**远程主机 = 远程会话
    server/client（2026-12-20 用户纠偏，取代“每主机一个工具转发窗口”）**：
    点击主机行 → `App::open_host_window` → `spawn_host_window` 双 fork
    `libliui_jing --remote-session NAME`；`--remote-session HOST` 窗口用
    `RemoteSessionLink` 执行 `ssh -T HOST libliui_jing --mode rpc`
    （`JING_REMOTE_SSH`/`JING_REMOTE_COMMAND` 测试覆盖），目标主机的 server
    持有会话/模型/工具；客户端把 `session.list` 与 `session.entries` 镜像到
    `<state>/remote/<HOST>/jing.sqlite3`（`SessionStore::import_session`
    新增），`session_store` 指向镜像库（`configured_hosts()` 在 remote 模式
    读启动时缓存的 `remote_hosts_cache_`），`send_wish`/`resolve_approval`/
    `cancel_current_turn`/`open_conversation`/`new_conversation` 走
    `RemoteSessionLink` 的 `prompt`/`approval`/`abort`/`session.open`/
    `session.new`，远端 `event`/`approval_request` 在 `drain_events` 转成
    QueuedEvent 复用现有事件处理；窗口标题 `景 · HOST · 实现愿望的窗口`，
    `jing.window` description “实现愿望的窗口 · 远程会话 HOST”。RPC 新增
    `session.entries`。`--serve`（RPC 会话 server 专用）用
    `jing-host-rpc-server.lock` 而非 `jing.lock`，可与目标主机上的景窗口共用
    状态目录/会话。`jing.remote_session` + `jing.host_windows` 覆盖；
    `--unix-host` 工具转发与每主机实例锁 `instance_lock_path` 仍保留，
    `remote_host_default` 只影响 RPC。2026-12-20 真实 note 验证：note 上跑着
    本地景（会话 hi~）时本机 `--remote-session note` 打开“远程会话 note”窗口，
    镜像出 note 的会话列表与 3 条消息，hosts.current 为“note · 远程会话”。
    **远程连接开关与新建流程（2026-12-20 用户要求）**：app_settings
    `remote_connections_enabled`（默认关）；`App::remote_connections_enabled`
    / `toggle_remote_connections_enabled`，World 节点
    `jing.settings.hosts.remote_toggle`；关时 `--remote-session`、main 的
    `--unix-host`/default host（rc 2）、RPC `host.select`（host.list 带
    remote_connections_enabled）和 `App::open_host_window` 都拒绝远程主机。
    主机页新增输入框 `host_edit_`（TextEdit，`jing.settings.hosts.input`
    role text_field，actions focus/set_text，handle_key/apply_text_input/
    paste 单独焦点，不依赖 composer focus）、`jing.settings.hosts.add`
    按钮和 `start_add_remote_host()`：后台 std::thread `popen ssh -o
    BatchMode=yes -o ConnectTimeout=4 -o StrictHostKeyChecking=accept-new
    (JING_REMOTE_SSH 可换) 'hostname; XDG_RUNTIME_DIR; id -u'` → drain_events
    消费 `host_probe_outcome_` 写入 remote_hosts（name=远端 hostname、ssh=
    user@ip 或输入、remote_socket=/run/user/<uid>/libliui/unix.sock、socket=
    local_runtime_dir()/libliui/<name>.sock）；输入 IP 自动补当前用户名，
    ssh 目标由 `resolve_ssh_target(hosts_json,name)` 在 --remote-session 启动
    时解析（同时给 RemoteSessionLink ssh -T 用）。主机行带删除按钮
    `jing.settings.hosts.delete.<i>`（二次确认）。新增测试
    `jing.host_add`；`jing.remote_hosts`/`jing.host_windows`/
    `jing.remote_session` 测试需先在 app_settings 写
    remote_connections_enabled=1。
    **远程会话多客户端（2026-12-20 用户要求：server 与多客户端并存）**：
    `run_rpc_mode` 增加 `serve` 参数与 `RpcServerHub`（客户端连接表 + 事件
    队列）：主客户端 A 是 stdin/stdout，后续 `--serve` 进程拿不到
    `jing-host-rpc-server.lock` 时走 `run_rpc_server_relay` 连
    `<state>/rpc-server.sock`（bind 后 chmod 0600，accept 时 SO_PEERCRED
    校验同 uid）做 stdin/stdout 中继成为 B/C…。`emit` 广播给所有客户端，
    `response` 只回请求方（`current_client`）；审批请求只发持有会话锁的
    客户端（`turn_owner_label`）。会话锁：`running` 期间其它客户端发
    非只读命令（session.new/open/fork*、host.select、abort、approval 等）
    被拒并回 `ok=false` + `error` 事件“客户端 X 正在工作中（会话已锁定）”；
    `prompt` 不并发，进 `queued_prompts` 队列并回“已排队（第 N 位）”，
    `turn_finished` 唤醒后按序写入会话并运行，广播 `queued_message`；窗口
    客户端对 `queued_message` 去重（镜像最后条目已是同文本用户条目则跳过）；
    远程窗口收到别的客户端驱动的回合事件时把 `busy_` 置忙（状态
    “景正在思考（HOST）…”）以走排队路径。`get_state` 多了 `client` 与
    `lock_owner`；`shutdown` 只移除该客户端，最后一个客户端离开才停回合、
    关 listener（shutdown+close）并删 socket。状态/会话信息流式广播：
    `broadcast_state` 向每个客户端发 `{"type":"state","you":…,"busy":…,
    "lock_owner":…,"queued":N,"session_id":…,"title":…,"host":…}`（回合
    起止、排队/放行、会话/主机切换、客户端接入/断开、持锁客户端断开且
    审批按拒绝处理）；`broadcast_sessions` 发 `{"type":"session",
    "sessions":[…],"current":…,"title":…}`（会话操作后、wake 后）；
    `session.list` 复用 `session_snapshot_json`；`get_state` 加 `queued`。
    窗口端 `drain_events` 处理 `state`/`session`：更新 `busy_`/状态文本
    （持锁“景正在思考（HOST）…”，被锁“客户端 X 正在工作中（会话已锁定）”）、
    `remote_client_label_`、镜像会话列表（import_session）并在空闲时
    `switch_to` 跟随远端当前会话（按需 `mirror_remote_entries`）。
    测试：`jing.rpc_clients`（两个 --mode rpc --serve 进程，断言 state/
    session 广播与空闲 session.new 同步）与 `jing.remote_clients`（两个
    --remote-session 窗口接同一 server，断言锁定状态文本、B 新建会话后
    A 跟随切换并显示后续回答）。
    **架构加固（2026-12-20 第二轮，全修）**：`RpcClientConn` 每客户端有界
    写队列（`kMaxClientQueueBytes=8MiB` / `kMaxClientQueueLines=4096`）+
    `spawn_client_writer` 线程（fd O_NONBLOCK + poll 30s；
    `is_droppable_payload` 只允许丢 assistant/reasoning/tool_call 的 delta；
    关键消息队列溢出或写超时 → `report_client_closed(damaged)`）；`emit`/
    `emit_to` 只 `enqueue_line`，不再有 `output_mutex`；`retire_client(conn,
    drain_writes)` 统一收尾（移出列表、回收 id 到 `hub->free_ids`、wake pipe
    叫醒 reader（`RpcClientConn.wake_read_fd/wake_write_fd`，reader poll
    read_fd+wake）、join reader/writer、fd 由 writer/retire 关闭）；
    `spawn_client_reader` 先 poll 再 read 并容忍 EAGAIN（fd 与 writer 共享
    被设成非阻塞），单行上限 `kMaxRpcLineBytes=4MiB` 超限 `overflow` →
    断开；`report_client_closed` 用 `close_reported.exchange` 去重；
    `turn_owner_label` 加 `owner_mutex`（`owner_snapshot`/`set_owner`），
    审批请求在 worker 线程里按快照找 owner；持锁客户端断线/退出 →
    `hand_off_lock`（转给下一个活跃客户端 + error 事件“会话锁已转交给你”+
    重发 `approval_request`）；accept 线程改为 joinable 并 join、监听
    socket 用 `shutdown+close` 唤醒；客户端 id 复用（accept 时先取
    `free_ids` 最小）；`response` 拆出 `respond_to(client,...)`；
    `RpcClientEvent.task`（`post_to_main_loop`）+ `spawn_background` 后台
    线程池（`background_threads`，退出前 join）：`host.select`（隧道+
    environment/hello 在后台，`host_select_in_progress` 防并发，完成后
    post 回来应用 settings/重建 Agent/respond/broadcast_state）与
    `session.export`（导出+写盘后台，post 回 respond_to）异步化；
    协议上限：`kMaxQueuedPrompts=32`（回“排队已满”）、`kMaxPromptBytes=
    1MiB`（回“prompt 文本过长”）；直接 prompt 路径也 `emit`
    `queued_message`（其他窗口同步显示用户消息）；窗口端
    `remote_inflight_prompts_`（非 busy 路径本地 append 时记录，≤64）、
    `queued_message` 命中 inflight 跳过，`remote_pending_session_`
    （`session` 推送时 busy_ 则记下，`state busy=false` 后
    `apply_remote_session_switch`），`link_closed`（RemoteSessionLink
    reader_loop EOF 且非 stopping 时回调）→ `remote_link_closed_`、
    busy_=false、状态“远端会话连接已断开”+错误条目；`request()` 等待
    谓词加 `read_fd_ < 0`；relay 重试 300×50ms。测试：新增
    `jing.slow_client`（test_jing_slow_client.py，不读客户端不阻塞
    server，4MiB assistant_message + get_state<3s）；`jing.rpc_clients`
    扩充（2MiB prompt 拒绝、32 排队满、5MiB 单行断开、id 复用回 B、A
    关 stdin 锁转交 B + abort）；`jing.remote_clients` 扩充（镜像库
    slow-a/from-b 各 1 条、A 镜像有 from-b；杀 server 子进程后两窗口
    status“远端会话连接已断开”）。
    **第三轮（2026-12-20）**：`RemoteSessionLink::send` 改
    `poll(POLLOUT, kSendTimeoutMs=5000)` + ≤4096 分块写（pipe 未设
    O_NONBLOCK，避免子进程 stdin 变非阻塞），失败调 `report_link_closed()`
    （`closed_reported_` atomic 只通知一次；reader EOF 同样调用）；
    `App::send_remote_command` 失败置 `remote_link_closed_=true`，窗口入口
    （`send_wish` 开头、`cancel_current_turn`、`new_conversation`、
    `open_conversation`、`mirror_remote_entries`）检查它并拒绝，状态文本
    “远端会话连接已断开[，无法发送]”；`state` 用 per-client `mine`（server
    按 `RpcClientConn::generation` 计算；generation 由 `hub->next_generation`
    单调分配、永不复用，owner 用 `turn_owner_generation` + label 显示，
    `set_owner(generation,label)`/`owner_generation_snapshot()`，审批按
    generation 找 owner），`dropped` 也在 `state` 里；`prompt` 支持
    `client_msg_id`：`QueuedPrompt.client_msg_id`、直接执行与 wake 放行两条
    `queued_message` 广播都回带 id；窗口 `remote_inflight_msg_ids_` +
    `remote_msg_seq_`（"m<N>"），`drain_events` 收到 `queued_message` 先按
    id 命中则跳过（删掉 switch 里的文本去重）；`session.entries` 也走
    `spawn_background` + `post_to_main_loop`；`hub->events` 上限
    `kMaxHubEvents=4096`（reader push 前检查，超限按 overflow 断开）；
    `enqueue_line`/`emit` 用 `std::shared_ptr<const std::string>` 共享编码
    行，`RpcClientConn::write_queue` 改为 shared_ptr 队列；`write_timeout_ms`
    每连接可调，`retire_client(drain_writes=true)` 设
    `kClientDrainTimeoutMs=1500`；排队 per-client 配额
    `kMaxQueuedPromptsPerClient=8`（回“该客户端排队已满”），全局仍 32。
    测试：`jing.rpc_clients` 扩到 C/D/E/F 六客户端排队（per-client 8、
    global 32）、`mine`/`dropped`/`client_msg_id` 断言；`jing.remote_clients`
    加断线后 `wish.submit` 被拒（状态“远端会话连接已断开，无法发送”，
    镜像无 after-dead 条目）。
    **无界面服务端（2026-12-20）**：`--headless`（仅 `--mode rpc --serve`
    允许，其他组合 rc 2）让 `run_rpc_mode(..., serve, headless)` 不创建
    stdin/stdout 的 `primary_client`（不 spawn 其 reader/writer，`next_id`/
    `next_generation` 从 1 开始，首个 socket 客户端就是 `A`）；`closed`
    分支在 `!any_client_left()` 时 headless 不 break：若 `running` 就
    `stop_worker(); running=false; set_owner(0,{})`（没人能审批/停止的
    回合停掉），`broadcast_state()` 后继续等；`shutdown` 分支 headless 也
    同样（最后一个客户端说再见不退出守护进程）；`main` 的锁逻辑：
    `acquire_instance_lock(..., quiet = serve_server && !headless_requested)`，
    锁失败时只有 `serve_server && !headless_requested` 才走
    `run_rpc_server_relay`，headless 直接 rc 3。`--serve` 进程在
    `run_rpc_mode` 最开头（任何线程创建前）`pthread_sigmask(SIG_BLOCK)`
    SIGTERM/SIGINT，并在 primary spawn 后起 `signal_thread` 做 `sigwait`，
    收到信号置 `terminate_requested=true` 并向 hub push 空 `RpcClientEvent`
    唤醒主循环；主循环 pop 后检查 `terminate_requested` 则 break 走现有
    清理；清理阶段用 `pthread_kill(signal_thread, SIGTERM)` 让 sigwait
    返回并 join。新增 `contrib/systemd/libliui-jing-rpc.service`（用户单元，
    ExecStart `/usr/bin/libliui_jing --mode rpc --serve --headless`），
    PKGBUILD `package_libliui-jing` 安装到 `/usr/lib/systemd/user/`。
    测试 `jing.rpc_headless`：stdin=/dev/null + 去掉 WAYLAND_DISPLAY，
    无客户端存活、socket 客户端 A、`--mode rpc --serve` 子进程中继成 B、
    客户端 shutdown 不杀守护进程、id 复用回 A、prompt 往返、唯一客户端
    中途断开停回合并清锁、SIGTERM 退出 0 且删 socket。
    **第四轮（2026-12-20）**：`SessionStore::append` 不再 `entry.id =
    next_entry_id_` 开头，入口设 `entry.id = 0`，在 `BEGIN IMMEDIATE` 后
    `SELECT COALESCE(MAX(seq),0)+1 FROM events WHERE session_id=?` 赋给
    `entry.id`（0 视为失败），提交后 `next_entry_id_ = entry.id + 1` 再
    `entries_.push_back`；`append_to` 的同一查询从事务外挪进事务内（失败
    返回 false）。`RemoteSessionLink::start(host,error)` 改为构建 ssh argv
    后调 `spawn(argv,error)`（原 fork/pipe 体）；新增 `start_local(error)`
    （读 `/proc/self/exe` 真实路径，argv = {exe,"--mode","rpc","--serve"}）；
    `App::configure_remote_session(host, link, bool local_daemon=false)` 存
    `remote_local_daemon_`，`sync_world` description 本机服务端特判
    `实现愿望的窗口 · 本机服务端`，两处主机页 current 在
    `remote_local_daemon_` 时不追加 ` · 远程会话`；main() 在 remote host
    selection 之后、instance lock 之前检测 `local_daemon_client`（条件：
    remote_session_host 空、unix_socket 空、unix_host 为空或 "local"、
    非 serve_requested、mode != "rpc"、`host_window_running(session_root(),
    "rpc-server")`），命中则 `remote_session_host = "本机服务端"`、
    `active_host_name = ...`；`lock_host` 在 local_daemon_client 时为空
    （仍取 `jing.lock`）；remote session setup 块用 `link->start_local`
    且 mirror root 用 `remote_mirror_root("local-daemon")`；调用
    `configure_remote_session(remote_session_host, link, local_daemon_client)`。
    units：rpc service 加 `RestartPreventExitStatus=3`，unixd service 删
    `After=/PartOf=graphical-session.target`。CMake 新增 `jing.shared_state`
    (`test_jing_shared_state.py`) 与 `jing.local_daemon_client`
    (`test_jing_local_daemon_client.py`)。
    **unixd 多客户端（2026-12-20）**：find_session 失败只发错误并返回 true
    （不再关闭整条连接）；poll 发送失败把 events 放回队首且 send 成功才
    erase（并校验 map 中是同一 shared_ptr）；finished 后 shell.input/
    shell.signal 返回 INVALID_STATE；shell.input 遇 EAGAIN 用
    poll(POLLOUT) 等最多 5s 写全；新增 tests/unixd/test_unixd_multiclient.py
    （CMake unixd.multiclient）与 docs/UNIXD.md“多客户端并发与同步”。
    备份/工作区目录使用 kdialog（或 zenity）原生目录选择器；
    工作区切换会 chdir、更新 Agent 的 workspace_root，并在 backup_source
    仍指向旧工作区时同步更新；Git 备份目录存 `app_settings.git_backup_path`，
    自动 Git 备份开关存 `git_backup_enabled`。备份页签可手动/每轮结束自动
    用标准 git 在外部裸仓提交，外部仓不能在备份源内；`backups` 表记录
    kind/source/target/ref/session_id/time，无变化不产生新提交。
  - 景的操作账本：`operations` 表用 `call_id` 配对 tool_call/tool_result，
    记录 tool、command、args、workspace_root、cwd、起止时间与事件序号，
    并记录 `/proc/sys/kernel/random/boot_id`（统一为 32 位小写）与从 shell
    结果解析的 pid；UI/RPC 两条事件路径都写入。Agent 工具
    `operation_search`（跨会话、command/workspace/时间过滤）通过
    `AgentSettings::search_operations` 回调读同一张表；恢复写 tool=restore。
  - systemd journal 查询：`examples/jing/journal_query.cpp` 用 `sd-journal`
    按需读取，不复制进 SQLite；Agent 工具 `journal_query` 支持 scope
    system/user/all、boot current/id、unit、comm、pid、priority 阈值、消息
    子串、since/until（相对/绝对/ISO/now/@0）和 limit。省略时间默认最近
    24h；按时间正序返回格式化时间/realtime_usec/boot_id/pid/comm/unit/
    priority/message；日志是外部不可信数据。`jing.journal` 用
    systemd-cat 写唯一消息并查询；`jing.agent` 验证 operation_search 回调。
  - Agent 备份/恢复工具：`backup_agent.cpp` 提供 `backup_status`（当前配置/
    helper/最近备份）、`backup_inspect`（Git/btrfs/state 备份文件列表或内容）、
    `recovery_preview`（Git/btrfs 只读比较）、`recovery_apply`（恢复选中/
    全部，恢复前自动 pre-restore；只读权限拒绝）和 `backup_run`
    （创建 git/btrfs/state 备份），另有 `backup_verify`（Git
    rev-parse/commit/fsck、btrfs 子卷、状态 SQLite quick_check，写回
    verified_at/verification）、`backup_search`（query/kind/before_id 分页）
    和 `backup_drill`（临时目录真实恢复演练）。backup_run/recovery_apply/
    backup_verify/backup_drill 返回 job_id，`job_poll` 查看 progress/status，
    `job_cancel` 取消排队任务或请求安全阶段停止。Agent 没有删除备份/快照
    的工具；状态备份
    只能检查、离线恢复；btrfs 创建与 pre-restore 经 pkexec helper。
    `memory_search` 统一搜索 events/operations/backups 并返回
    event:/operation:/backup: 引用；`operation_context` 返回操作、邻近事件、
    通过 `backup_links` 关联的备份和 journal 窗口。
    `jing.agent` 验证参数转发，`jing.backup_agent` 验证列表/读取/预览/Git
    恢复/pre-restore/创建/验证与状态限制；`jing.memory` 验证统一检索、
    operation_context 与链接。
  - operations 检索：`operations_fts`（FTS5 trigram）加触发器；搜索词
    至少 3 个码点时走 FTS，短词/特殊查询回退原 instr 扫描。备份通过
    `add_backup_record` 保留 `turn_anchor_seq`；Agent/UI restore 以
    operation call_id 记 created/restored/pre_restore 链接；`backups`
    另有 verified_at/verification。
  - 记忆/备份打通研究（2026-12-18）：见 `docs/history/JING-RESEARCH.md` §1。已实现
    备份读取/恢复/创建/验证、统一 memory_search、operation_context、
    backup_links 与 operation FTS；异步 job、长期保留/冷归档与操作级
    checkpoint 后续也已落地（B-438..B-444）。向量检索继续暂缓。
  - 四层记忆/CPU cache/NPU/ROCm 调研（2026-12-19，待决策）：见
    `docs/history/JING-RESEARCH.md` §7。结论：L1 上下文、L2 进程内热工作集、
    L3 RAM/mmap、L4 持久日志可行；CPU L1/L2/L3 cache 是透明硬件层，
    不可当作可分配/可寻址/持久化的第二层；NPU/ROCm 是计算加速器不是
    存储层。GPU 已可用（RX 9070 XT 16 GiB，torch/HIP 可枚举）；
    NPU 只有 `intel_vpu` 驱动/设备节点，OpenVINO/NPU 用户态未装。
    不要为了加速器先引入向量索引；先做可观测的 L2/L3 缓存 prototype。
    高频优化优先级（见 `docs/history/JING-RESEARCH.md` §7.7）：先裁工具 schema（r7
    实测每次 50 个工具/约 30.9k 字符）、压缩工具结果与引用化、OCR 结果
    缓存、本机检查替代模型检查；再考虑 ROCm/NPU 的 embedding/rerank；
    最后才做语义索引。
  - 记忆定位（2026-12-18）：日志、操作账本、备份、artifact、jobs 和
    journal 引用是景本体的拓展/机器记忆，只为回顾、恢复和溯源；这是
    存储安全（完整性、可恢复、删除可审计），不是信息泄露安全。项目
    不承诺隐私/保密，不做沙箱、全面脱敏、字段级访问控制、加密存储或
    防篡改档案；现有 guard/脱敏/审批仅降低误操作与运营风险。详见
    `docs/JING.md` §6.1 与 `docs/history/DECISIONS.md` B-436。
  - 同类实现对照（2026-12-18）：见
    `docs/history/JING-RESEARCH.md` §2。结论：checkpoint（Claude Code/
    Cursor/Aider）、memory（Mem0/Letta/Zep/OpenHands）、审计
    （agent-ledger-guard/Langfuse/OTel）和系统备份（Snapper/btrbk/restic/
    borg）各有成熟单点；把外部 Git/btrfs/选择性状态备份、操作账本、
    journal 与 AI 检查/恢复工具放在同一条本地来源链里的组合少见。最值得
    补的方向是操作级 checkpoint、operation/backup 链接与统一检索、保留/
    去重/校验/异地，以及哈希链审计；同类工具不能替代本项目的来源链。
  - 备份治理（2026-12-18 起）：backups 增加 origin（manual/auto/agent/
    pre_restore/checkpoint）、deleted_at/deletion_note；Git 备份首次才
    init、提交后 `git maintenance run --auto`、进程内串行锁；状态备份对
    blobs 用上一份备份硬链接去重；自动 btrfs 快照用 `jing-auto-` 前缀，
    时间桶保留（每小时/日/周/月），pre-restore 保 7 天；helper 新增
    snapshot-prune/prune，批量删除只经一次 helper 调用；旧 helper 下按
    btrfs_auto_snapshot_cap（默认 64）停止自动快照；自动 Git/btrfs
    剩余空间低于 256 MiB 跳过。更新 helper 需重装才能启用自动清理。
  - 操作级恢复与安全：Agent before_tool 为写类操作在 Git 中建
    checkpoint（origin=checkpoint、link role=checkpoint），只读 shell/
    工具跳过；fs/shell 有受保护路径 guard（备份库/快照根/状态备份），
    阻断 btrfs subvolume delete、helper delete/prune；operations
    command/args 做常见秘密脱敏（事件日志原始文本仍在）。`jing.retention`
    验证时间桶策略。
  - 异步任务（2026-12-18；当前模型以 B-438 为准）：jobs 表保存
    queued/running/succeeded/failed/cancelled job；`job_service.cpp` 默认
    3 worker + git/btrfs/state 资源锁（recovery 持三类锁），
    backup_run/recovery_apply/backup_verify/backup_drill 返回 job_id，
    job_poll 查询 progress/cancel_requested，job_cancel 对 queued 立即取消、
    running 在安全阶段检查。进程重启只失败 owner 不在线的未完成任务；
    自动快照另有 `btrfs_auto_min_interval_seconds`（默认 300）最小间隔。
    自动 Git/btrfs/状态备份在 turn 锚点挂 `turn_backup` 到本轮全部
    operation（UI 传 turn_start_seq）。程序整体停止时当前运行 job 等待
    完成，队列中未开始标 interrupted by shutdown。
  - 旧备份与恢复演练（2026-12-18）：`backup_search` 通过
    `SessionStore::search_backups` 做 query/kind/before_id 分页并覆盖旧记录；
    `memory_search` 也改用全量备份搜索。`backup_drill` 是异步 job：
    Git archive/tar、btrfs/state rsync、状态 SQLite quick_check 到临时
    目录，成功后写 verified_at=restore drill ok 并清理；`jing.backup_agent`
    和 `jing.jobs` 覆盖。
  - 巩固阶段（2026-12-18，历史记录）：当时冻结新特性，按当前状态文档与
    `docs/history/JING-RESEARCH.md` 对照文档目标分层；原巩固清单已移入
    `docs/history/JING-CONSOLIDATION-2026-12.md`。已修 jobs 长期增长
    （finished job 保留最近 2000，worker 完成/启动时清理）与 SQLite
    `string_view` 空值被绑定为 NULL 的问题（`SessionStore::bind_text`）。
    旧库 migration 回归补入 `jing.sessions`：补 `sessions_parent` 索引
    必须等 `parent_id` 列存在；jobs 重启中断/清理补入 `jing.jobs`。
    备份 JSON 增加 `stable_ref`/`ref_value` 消除 `memory_service` 与
    `backup_agent` 的字段歧义，保留旧字段兼容。
    jobs 增加 owner_boot_id/owner_pid/owner_started_at，启动清理不再误失败
    其他存活实例的任务；`jing.jobs` 覆盖存活/stale owner。
    `operation_context` 的 RPC 路径改为短锁取 operation，journal 查询在锁外，
    再短锁组装；新增 `operation_journal_json` 与预计算 journal 入口。
    自动备份 `turn_backup` 改为挂本轮（最后一条 user 事件后）全部
    operation，无 user 事件时退回最后一个；`operations_in_current_turn`。
    UI 回合在 send_wish 记录用户消息 event seq，作为 turn_start_seq 随
    backup outcome 传递；operations_in_current_turn 支持显式起点。
    shell guard 识别受保护根的相对路径、`~`/`$HOME` 变体和 helper
    basename；仍只是 best-effort，不是沙箱。
    新写入的 tool 类事件文本复用 operations 脱敏；Agent 历史、用户/助手
    消息和 process/error 事件仍保留原始文本。
    `jing.backup_agent` 已覆盖 btrfs 夹具的 backup_drill（Git/state 原有）；
    真实 root 删除仍不在自动测试范围。
    backup_drill 临时目录改用 mkdtemp（0700），不再按 PID+时间戳预测。
    jobs 改为默认 3 worker + git/btrfs/state 资源锁（recovery 持三类锁），
    jobs 增加 progress/cancel_requested/cancelled；job_cancel 对 queued 立即、
    running 仅安全阶段边界生效；调研见 `docs/history/JING-RESEARCH.md` §3。
    真实景 AI 测试暴露的只读工具误 checkpoint 已修。用户已确认重新安装
    helper 并实测真实 Polkit 启动；当前测试只检查协议与帮助输出，真实
    root 删除未自动验证。
  - 景的输入框是自绘多行编辑器：自动换行、纵向滚动、Shift+Enter 换行、
    Shift 选择、Home/End 行首行尾、Ctrl+方向键/词删除、Ctrl+Z/Y 撤销重做、
    鼠标定位/拖动/双击选词/三击选行；右键菜单有撤销/重做/剪切/复制/粘贴/全选。
    文本、选区、撤销、IME preedit 与按键回退由公共 `libliui::ui::TextEdit`
    维护，折行、caret、selection 与 position 几何由公共 `ui::TextLayout`
    维护；`examples/jing/main.cpp` 只维护滚动、键位映射、绘制样式与焦点策略。
    `set_text_input` 按折行/滚动/preedit 计算真实光标矩形并同步
    surrounding/cursor/anchor，搜索框也按自身光标位置发送，不能退回整个
    输入框作为候选窗锚点。
  - 会话区和系统区正文支持鼠标拖选与高亮，右键“复制”复制选区片段；无选区
    时禁用。命中用公共 `libliui::ui::DocumentHitTester`（借用主题、由核心
    离屏文本上下文支撑，不创建 Canvas），选区端点保存在 entry/block/byte
    坐标；两区复用缓存与剪贴板路径。景不再链接 `libliui_core_internal`。
  - 景的滚轮值本身是像素距离（滚轮一格 48px），不要再乘 48；会话/系统/侧栏
    用目标值 + 16ms 滚动泵平滑逼近。中键按住在会话或控制流背景拖动可平移内容，
    使用抓取光标；滚动条拖动也同步目标值。
  - 景已移除“聊天/轨迹”页签和轨迹窗口：中间栏只保留主对话/过程/目标/输入，
    右侧栏是系统控制流；搜索命中按频道分别滚动到主聊天或控制流。历史事件
    仍在 SQLite `events`，分支、归档、导出与备份不变。`jing.tab.*` World 节点
    和页面已删除；`center_tab_` 等旧内部状态若仍存在，只是待清理代码，不应
    重新暴露页签。事件标题仍保留 `MM-DD HH:MM:SS`（`Entry::timestamp`，fork
    保留原时间）。
  - 景应用层显示（2026-12-20 已落地一部分）：聊天与系统 IO 都走
    `add_entry_blocks` → `ui::DocumentBuilder`，按 Channel 过滤，不改数据库
    schema、不抹掉 Entry 原文。已实现显示层清理 ANSI/回车/制表符，shell
    结果的 exit/pid/job/信号/超时摘要与 stdout/stderr 分区，工具结果 JSON
    缩进，以及按 Kind 区分标题/正文颜色与代码块缩进。推理/工具过程/流式
    回答不再用独立 live panel，而是临时追加到主对话流尾部，随会话滚动；
    turn 结束后由现有 `process`/`assistant` 持久条目替换。
  - 系统 IO 的连续同标题 `shell · stdout`/`stderr` chunk 已在显示层合并标题：
    后续块不重复标题与时间（`compact_streams` / `stream_continuation_at`），
    选区复制也按同一布局计算。`tool_output` 事件仍不带 call_id/job_id；跨并发
    任务的精确归属仍需运行时补元数据，当前按相邻同标题分组。
  - 景的 goal 与 ask 已实现（2026-12-20）：会话级 goal JSON 存在
    `session_settings.goal`（字段对象 id/objective/status/round/max_rounds/
    revision/created_at/updated_at/blocked_reason），Agent 通过
    `create_goal`/`get_goal`/`update_goal` 工具访问；每个模型请求附带当前
    goal 状态，active goal 在回合结束后自动续轮，达到 max_rounds 转 blocked；
    用户点击“停止”会暂停 active goal；中间栏目标条带可暂停/继续/清除。
    `ask_user_question` 支持单题、1–8 个带说明选项，复用 approval 的阻塞/
    UI 队列做模态框，数字键/点击选择，Esc/跳过返回 skipped；它不替代常规
    工具审批。`jing.goal`/`jing.ask` 测试覆盖自动续轮与模态选择；Agent 测试
    覆盖两个工具回调，SessionStore 测试覆盖 goal 持久化。来源仍为 DSH 0.3.0-rc.2
    `docs/tool-catalog.zh.md`（L770、L1839）及 `dsh-client-ui-goal`/
    `dsh-client-ui-user-questions` README。
  - 景的 `--agency` grant 含 `input`；`input.inject` 经公共 C++
    `libliui::core::Window::inject_pointer/key/text_input` 注入真实窗口回调，
    支持 pointer（含滚轮/中键）、key、text、ime；`jing.wish` 暴露
    `focus`/`set_text`/`set_text_selection`，`jing.tab.chat` 与
    `jing.tab.trajectory` 暴露 `invoke`，测试见 `jing.agency`。
  - 四个 Agency 宿主（景/Notepad/UI preview/Qimen）的 key 注入在数字
    `keysym` 为 0/缺失时接受 XKB keysym 名称字符串 `key`（xkbcommon、
    大小写不敏感）；测试分别用 Escape/Ctrl+N/h 键名验证。
  - Agency 指针注入的 `mods`/`click_count`/`double_click` 由内部
    `wl::PointerEvent` 与 `PointerInput` 传给 UI 的 `PointerAction`；四个
    宿主都解析，UI preview 验收附带这些字段。
  - 公共中心窗口另有 `libliui_core_window_inject_touch` / C++ `inject_touch`；
    Notepad/UI preview 的 Agency `input.inject` 支持 touch 并接入
    `TouchPointer`；景/奇门把单触点 down/move/up/cancel 映射成指针
    press/move/cancelled-release；UI preview 必须按 `pointer_input.apply`
    后 `touch_pointer.apply` 的顺序合并输入状态。
  - 景的 `jing.chat` / `jing.log` 是 `scroll_pane`，暴露标准 `scroll` action
    （type 0/1 行滚动、4/5 翻页）和 numeric 偏移/范围；`sync_world()` 在 `draw`
    末尾执行，使滚动最大值与消息高度同一帧可见；`jing.agency` 同时验证
    `input.inject` 滚轮与语义 scroll。
  - Agent 取消分成 `cancelled_`（永久关闭）与 `abort_requested_`（当前轮）；
    `request_abort()` 可恢复，`turn_cancelled` 通知 UI/RPC，`run_turn` 结束时
    清当前轮标志。排队消息只在 `append_pending_messages()` 进入历史时发
    `queued_message`；中断后 UI 通过 `take_pending_messages()` 退回输入框，
    RPC `abort` 在响应中返回 `queued`。模型 HTTP 请求带 `Request.cancelled`
    进度取消，`net.Request` 与 Agent 都检查同一 stop 状态。
  - 景的系统提示词由 `examples/jing/main.cpp` 的 `build_system_prompt()`
    建立，开头是人格与语言约定：景是“离火烧出的第一块真实投影”，务实、
    直接、不编造；默认用汉语思考和推理、中文回复，代码/命令/标识符/路径/
    工具名/报错原文等保留英文原样，不强行翻译；用户明确要求其他语言时
    跟随；`append_workspace_guidance` 在末尾追加工作区与备份环境信息。
  - 景的模型请求走 Chat Completions SSE：`libliui_net_http_stream` 提供分块回调，
    Agent 累积 reasoning/content/tool_calls 并发 `model_started`/`*_delta` 事件，
    聊天区把推理、工具步骤与回答增量作为临时尾部条目直接流式显示（不再用
    独立 live panel，用户滚动后暂停跟随）；最终回答前还会把本轮推理与工具
    过程保存为 `process` 条目，临时条目由持久条目替换。聊天窗口不截断
    `process` 文本；会话存储里的 `process` 条目保持完整正文内联，不转
    artifact 预览，保证重开会话也能完整查看。
  - 会话滚动：打开窗口/切换/新建/分支会话默认滚到最底部；流式期间用户用
    滚动条、滚轮、中键或 World `scroll` 预览后，`EntryViewCache` 因实时
    条目增删重排触发 reset 时按原偏移重新 `sync_view`，不被拉回顶部。
    测试见 `jing.scroll`。
  - 景的 `web_search` 工具调用 DeepSeek Search API，使用当前账号 token 或
    API key；查询由模型给出，结果由景合并并作为外部资料返回，不是模型自带
    的联网能力。测试时可用 `JING_SEARCH_ENDPOINT` 指向假搜索服务。
  - 景的底部显示上下文用量（Chat Completions prompt token / 1,048,576
    上下文窗口）；运行中可通过输入框追加消息，`Agent::enqueue_message`
    在当前模型步骤或工具结束后注入同一轮历史。
  - 景的上下文压缩（B-735）由 `usage.prompt_tokens` 达到 `context_window_tokens`
    的 80% 或超过字节预算触发：较早历史生成摘要系统消息，保留近期消息，
    原始事件仍在 SQLite；摘要失败回退到裁剪，可通过
    `AgentSettings.summarize` 注入测试摘要器。`context_byte_budget` 默认 0
    表示从 `context_window_tokens` 推导（80% × 字节/token，扣除 system
    prompt 与裁剪后工具 schema 字节；字节/token 按 usage 校准：
    `prompt_tokens ≥ 2000` 时用请求字节/prompt_tokens 指数平滑更新，初始
    3.0、钳制 1.5..12）；显式值直接作为历史字节预算。上次
    `prompt_tokens` 随会话保存在 `session_settings.prompt_tokens`
    （`SessionStore::set_prompt_tokens`，fork 复制），恢复/分支后由
    `Agent::set_last_prompt_tokens` 恢复，首轮即可触发预检。
    压缩目标水位 60%（保留量 = 触发预算 × 60/80；`compaction_keep_recent_bytes`
    默认 0=按目标水位推导，非 0 为上界）；超限裁剪一次落到 75% 低水位并把
    起点记在 `context_prefix_start_`（后续步骤不滑动，保前缀缓存）；摘要
    请求单 payload 上限 max(64 KiB, 预算/2)，超限按块 map-reduce；压缩时
    保留段里较旧（非最新 4 条）的 tool 结果瘦身成一行 artifact 指针；
    `history_bytes_` 缓存每条历史消息的序列化字节数，
    `tool_schema_dump_size` 缓存内置工具 schema 的 dump 字节数。
    摘要请求重放热前缀（B-744）：system prompt + 被压缩消息原文 + 同主请求
    的 tools，末尾一条 user 压缩指令；map chunk 原样重放（切块不落在 tool
    结果前），reduce 用合并指令。摘要若不比原历史序列化字节数小就返回
    false 不改 `history_`。`context_length_exceeded` 重试调用
    `compact_context(..., minimal_keep=true)`（`keep_chars=0`，仅保留最新
    消息及 tool 配对）做最大缩减。
  - 景的模型请求失败重试：HTTP 408/409/425/429/5xx 与传输失败（超时等）
    按指数退避重试 `model_retry_limit`（默认 2）次、起始
    `model_retry_backoff_ms`（默认 800ms），每次发出 `model_retry` 事件；
    HTTP 400/401/403 等不重试；`jing.agent` 测试覆盖。
  - 模型请求前缀缓存（B-734）：目标状态与动态 live-state（当前时间/
    上下文用量/待办）system 消息在历史消息之后追加，不进入 `history_` 或
    请求前缀；它们每步变化，放在历史前会让整段历史无法命中 DeepSeek
    前缀缓存。`jing.agent` 断言目标/动态状态位于历史之后且 live state 为
    最后一条；RPC/远程假模型按“最后一条非 system 历史消息”判断工具结果。
  - 景的 shell 作业（P0 改进）：`AgentSettings.shell_timeout_ms` 默认 0 =
    无总超时；`shell`/`shell_tty` 的 `timeout_ms` 参数可按次设上限（0 或
    省略 = 不限时），Agent 层把 0 映射为 `UINT32_MAX` 传给
    `libliui_unix`/unixd（底层 0 仍表示默认 30 秒）。回合结束时
    `run_turn()` 不再 `cleanup_jobs()`；`mark_background_jobs()` 把该回合
    仍在运行且未被 stop 的作业标 `background`，worker 完成时发
    `AgentEventKind::job_finished` 事件（`main.cpp` 记“shell · 后台完成”，
    窗口不在前台时发桌面通知）；`shell_jobs` 工具列出 jobs_（含 finished
    未收取）。`shell_jobs` 本身是完整的 `function_tool`，返回工具数组时
    直接 `std::move(jobs_tool)`，不能再包一层 `{"function", jobs_tool}`；
    否则请求里会出现 `function.function` 且外层缺 `name`，模型 API 直接
    422。Agent 现在也会跳过 `function.name` 为空的工具，`jing.agent` 检查
    所有 offered tools 都有顶层 name 且 shell_jobs 没有二次包装。
    `request_abort()` 只调用 `stop_current_turn_shells()`（按
    `ShellJob::turn == current_turn_` 过滤），`cancel()`/析构用
    `cleanup_jobs()` 全部停止；job worker 的 stream/continue_run 只检查
    `job->stop_requested || cancelled_`（不再看全局 abort 标志），否则旧后台
    作业会被新回合的 abort 误杀。不要再恢复“仍有运行中的 shell 任务”的
    强制续轮提醒，也不要把 `stop_all_shells()` 放回 `request_abort()`。
  - 景的系统通知：`main.cpp` 的 `send_desktop_notification(summary,
    body, urgency=1)` 发 `org.freedesktop.Notifications.Notify`，hints 带
    `urgency` 与 `desktop-entry=libliui-jing`；App 的 `notify_desktop()`
    只在 `window_unattended()`（最小化或窗口不活跃）且
    `desktop_notify_enabled()`（`JING_DESKTOP_NOTIFY` 未设为
    0/off/false/no）时发，detached 线程调用。触发点：审批请求
    “景等待你的确认”、询问“景等待你的选择”、`turn_finished` 非取消时
    “景已完成回合”（正文取 `last_assistant_reply_`，在 assistant_message
    处更新并在 turn_finished 清空）、error “景遇到错误”（均 urgency=2）、
    `job_finished` “后台命令完成”（urgency=1）。测试要在 env 里设
    `JING_DESKTOP_NOTIFY=0`（所有会启动 UI 的 test_jing_*.py 已加）；
    `jing.notify` 用私有 `dbus-run-session` + `dbus-monitor` 跑 `--autostart`
    验证通知与静默开关。不要把 `window_unattended()` 去掉，否则每次测试和
    前台对话都会弹通知。
  - 景的单实例与桌面入口：`main.cpp` 的 `acquire_instance_lock()` 对
    `session_root()/jing.lock` 做 `flock(LOCK_EX|LOCK_NB)`（`O_CLOEXEC`，
    失败打印“景已在运行”并返回 3），在 `main()` 参数校验后、rpc/窗口分支
    之前持有到进程退出；`jing.instance` 测试覆盖。桌面入口模板
    `assets/libliui-jing.desktop.in` 与 `assets/libliui-jing-autostart.desktop.in`
    由 CMake `configure_file` 生成（变量 `JING_BIN`，不是
    `JING_INSTALL_BIN`），并安装二进制/desktop 到标准目录；
    `scripts/install-jing-desktop.sh [--autostart]` 写用户目录。
    `--autostart`/`--hidden` 启动后调用 `hide_window_to_tray(false, false)`
    最小化到托盘且不发通知；注意 `hide_window_to_tray` 的第三个参数
    `notify` 默认 true，不要破坏 by_agent 行为。
  - 第五轮性能（2026-12-20）：
    ① Agency snapshot 预序列化：world.hpp 的 `snapshot_cached()` 返回内部
    缓存 Json 的 const 引用（`snapshot()` 仍按值返回），`snapshot_dump()`
    按 (seq_, time_ms_, include_host_only) 缓存 `snapshot_cache_.dump()`；
    Protocol 新增 `raw_snapshot_enabled_`/`raw_response_`/
    `enable_raw_snapshot()`/`take_raw_response()`：`handle()` 开头清空
    raw_response_，observe.snapshot 且 has_id 且启用 raw 时拼
    `{"jsonrpc":"2.0","id":<id.dump()>,"result":<snapshot_dump>}` 存入并
    返回 Json()（null）。**字段顺序必须与 `Protocol::result()` 的
    ordered_json 插入顺序一致**（jsonrpc, id, result）；tests/core/
    test_agency.cpp 有逐字节等值断言。`libliui_agency_session` 构造函数
    调用 enable_raw_snapshot()（核心测试直接建 Protocol 默认关闭）；
    agency.cpp `libliui_agency_session_handle_json` 先检查
    `take_raw_response()`，`allocate_text()` 是新的底层分配函数，
    `allocate_json` 也走它。
    ② `world_message_preview()`（examples/jing/main.cpp，在
    process_text_for_entry 后）：>16384 字节的 entry 给头/尾各 7168 字节
    （UTF-8 边界 + 优先换行）中间加 `……[景：World 预览省略 N 字节；完整内容见
    会话记录 entry <id>]……`，help_text 写原文/省略字节与 entry id，
    sync_world 的 message.value 用它。`jing.process_fold` 测试依赖首尾行
    都在预览里。**docs/JING.md 的 process 折叠条目已同步改写**。
    ③ `inspect_repository()`（git_history.cpp）只用一次
    `git rev-list --timestamp HEAD`（行数=count，最后一行=oldest），不要
    再加回 `--count`。
    ④ `SessionStore::vacuum_would_reclaim()`：`PRAGMA page_count` /
    `PRAGMA freelist_count`，free*4>=pages 或 free*4096>=4MB 才 VACUUM；
    `archive_idle_sessions()` 的 VACUUM 由它把关（wal_checkpoint 仍每次）。
  - 第四轮性能（2026-12-20）：
    ① FTS 合并 `SessionStore::maybe_optimize_search_index()`（session_store.cpp）：
    `SELECT COUNT(*) FROM events` 对比 `app_setting("fts_optimize_events")`，
    差值 ≥2000（或标记缺失且 ≥2000）时
    `INSERT INTO events_fts(events_fts) VALUES('optimize')` +
    `INSERT INTO operations_fts(operations_fts) VALUES('optimize')` +
    set_app_setting + `wal_checkpoint(TRUNCATE)` + `VACUUM`；在
    `SessionStore::open`（compress_legacy_histories 之后）和
    `archive_idle_sessions`（整理末尾、原有 VACUUM 之前）调用。
    ② 流式帧合并（main.cpp）：`live_snapshot_changed()` /
    `live_refresh_due_now()` 两个谓词（后者：bytes==0 或缩短或增长≥4KB 或
    !live_refresh_ready_ 或间隔到）；`drain_events` 开头
    `bool delta_only_batch = !events.empty()`，遍历事件时若任一个不是
    `AgentEventKind::reasoning_delta/assistant_delta` 置 false；末尾
    `if (!delta_only_batch || live_refresh_due_now()) request_frame(); else
    若 live_refresh_due_unix_ms_==0 则置 now+interval`。**改这段时别破坏
    “第一个字立即出帧”**（bytes==0 → due_now 为 true）。
    ③ `parse_runs`（src/core/text_layout.cpp）：`ParsedRuns::text` 现为
    `std::string_view`；`parse_runs(runs, count, parsed, scratch)` 在
    `run_count==1` 时直接借用 run.utf8 的字节（不复制），多 run 拼到
    thread_local `parse_runs_scratch()`；调用点 7 处都传 scratch。
    **不要保存 parsed.text 跨调用**。
    ④ Agency `World::snapshot`（src/core/detail/agency/world.hpp/.cpp）：
    mutable 缓存 `snapshot_cache_` + `snapshot_cache_seq_/time_ms_/
    host_only_/valid_`，命中条件 `valid && seq_==cache_seq &&
    time_ms_==cache_time && host_only==cache_host_only`；`seq_` 在
    emit_event 递增（节点与命令变更都会发事件），time_ms_ 由 advance/step
    改变故必须入键。`Protocol::result` 仍按值复制（1MB snapshot 的 dump
    在 allocate_json，未优化）。
  - memory_search 时间窗（2026-12-20）：
    `memory_search_json(store, query, limit=20, since_ms=0, until_ms=0)`
    （memory_service.hpp/cpp）：events → `store.search(query, nullopt,
    capped, since_ms, until_ms)`；operations →
    `store.search_operations(query, "", since_ms, until_ms, capped)`；
    backups → `search_backups(query, "", 0, capped, has_more, since_ms,
    until_ms)`。空 query 且无时间窗仍 `error_json("query 不能为空")`；
    since>until → error_json；空 query + 时间窗允许（列三类）。
    `SessionStore::search_backups` 加两个 **尾部默认参数** `since_ms=0,
    until_ms=0`（bind 顺序：kind,kind,before,before,since,since,until,
    until,query,query,limit；SQL 的 `(? = 0 OR created_at >= ?)` /
    `<= ?` 插在 before_id 条件之后）。`settings.memory_search` 签名变
    4 参 `(query, limit, since_ms, until_ms)`（agent.hpp、main.cpp 两处
    lambda、agent_test stub）。Agent `memory_search` 解析 with
    `jing::parse_session_time`（同 session_search 的 read_time lambda）、
    query 变可选、schema required 空 + since/until 字段。测试：
    memory_service_test 加 future 窗全空/裸窗三类命中/倒置报错/空无窗
    报错；agent_test 检查 since/until 转发（07:40→07:50 = 600000ms）。
  - session_search 时间窗（2026-12-20）：
    `SessionStore::search(query, session_id, limit, since_ms=0, until_ms=0)`
    （session_store.hpp/cpp）：`since_ms/until_ms` 为 Unix epoch 毫秒、0=开
    放边界；`since>until` 返回空；**query 为空且无时间窗返回空**（保持原语
    义）；query 为空但有时间窗时走独立 SQL：从 events/archived_events 选
    `ts >= ? AND ts <= ?`（session_id 可选），`ORDER BY ts DESC, seq DESC
    LIMIT ?` 后在内存 `std::reverse` 成旧→新（“最近 N 条时间线”）。带
    query 时 FTS/LIKE 两路都加 `time_clause`（别名 `e` 的 `AND e.ts >= ?`
    / `<= ?`）——绑定顺序：FTS 路为 match, [session], [since], [until],
    match, [session], [since], [until], limit；LIKE 路为 pattern, pattern,
    [session], [since], [until], pattern, pattern, [session], [since],
    [until], limit（改 SQL 时别打乱顺序）。schema 加
    `CREATE INDEX IF NOT EXISTS events_ts ON events(ts)` 与
    `archived_events_ts`（ensure_schema/ensure_archive 的 SQL 里）。
    `parse_session_time(string_view, end_of_range)` 在 session_recall.hpp/
    cpp，返回 `expected<int64_t,string>` 毫秒，支持 now、@秒、相对
    （-30m/-2h/-1d/-1w，纯 `-15` 为秒）、纯数字（≥12 位毫秒，否则秒）、
    `YYYY-MM-DD[ HH:MM[:SS]]`（T 也行；date-only 且 end_of_range 补到
    23:59:59，本地 mktime）。`session_search_json` 多两个参数（默认 0），
    输出在 >0 时含 since_ms/until_ms。Agent `session_search` 工具把
    since/until 接受为字符串（parse_session_time）或整数毫秒；query 可省
    略但 query 为空且无时间窗时报错；schema required 变空数组并加 since/
    until 描述。World `session.search` 同步（since/until 也接受 string 或
    整数毫秒，kSearchArgs 去掉 required）。`settings.search_sessions`
    签名变成 5 参 `(query, session_id, limit, since_ms, until_ms)`——
    main.cpp 两处 lambda、agent_test 的 stub 都要对；
    `libliui_jing_agent_test` 因 agent.cpp include session_recall.hpp 而加
    了 session_recall.cpp/session_store.cpp/storage_capabilities.cpp 源并
    链接 SQLite/ZLIB/ZSTD。测试：session_store_test 的 search-time 块
    （裸窗口/边界/关键词+窗口/仅 since/仅 until/空/倒置）、agent_test 的
    window block（parse 07:40→07:50:30 差 630000ms）。
  - 多主机 / 连接容错（2026-12-20）：
    ① `libliui_unix_client`（src/unix/client.cpp）：struct 增加 `path` 与
    `timeout_ms`；`wait_readable(fd, deadline)`（poll 到 deadline，超时
    `errno=ETIMEDOUT`）供 `read_line(fd, buffer, line, timeout_ms=0)` 使用；
    `request`/`request_detailed` 传 `client->timeout_ms`；流式
    `read_line_interruptible` 不走请求超时（由命令自身 timeout_ms 约束）。
    后续 B-630 把 `send_line` 也纳入同一 timeout：发送阻塞用
    `poll(POLLOUT)` + `send(MSG_DONTWAIT)` 限时，超时同样置 ETIMEDOUT。
    新增 C ABI `libliui_unix_client_set_timeout_ms`（上限 3600000）与
    `libliui_unix_client_reconnect`（用 `open_socket_connection` 重连 +
    重做 hello）；**ABI 快照 tests/unix/expected_unix_abi.txt 与
    expected_unix_abi_headers.txt（函数顺序按 clang 输出字母序：
    reconnect 在 request_json 前）都要同步**。C++ `ServiceClient` 增加
    `set_timeout_ms`/`reconnect`，`request_json` 在 `PLATFORM &&
    errno==ETIMEDOUT` 时用自定义消息 "request timed out"。
    ② 景里所有远端连接都 `set_timeout_ms(15000)`：main 启动连接、
    file_provider 三处 connect、远端 ShellRunner 的 poll 连接与控制连接。
    远端 ShellRunner 抽出 `RemoteControlLink`（mutex + `optional<ServiceClient>`
    + `acquire()/drop()`）：`control.input`/`control.signal` 共用一条惰性重连
    连接（失败即 drop，下次 acquire 重连），不再每次 connect/close。
    ③ 多主机（examples/jing/main.cpp）：`RemoteHostConfig{name,socket,ssh,
    remote_socket}`、`parse_remote_hosts`/`remote_hosts_to_json`
    （app_settings `remote_hosts` JSON 数组）、`remote_host_default`；
    `SshTunnel::ensure`（socket 已可连则跳过；否则 fork/execlp ssh -N -o
    ExitOnForwardFailure=yes -o BatchMode=yes -L socket:remote_socket target，
    10 秒轮询 connect 就绪、waitpid WNOHANG 检测 ssh 早退）。
    main() 顺序：解析 `--unix-host` → InstanceLock → 主机解析（ad-hoc
    `--unix-socket` 名为 "ad-hoc"；`--unix-host NAME` 或默认
    `remote_host_default` 查名单，`local` 强制本机）→ 隧道 → 连接。
    `ssh_tunnel` 声明在 main 作用域、RPC 里另有 `host_tunnel`。
    ④ RPC `host.list/add/remove/default/select` 在 run_rpc_mode（参数
    多了一个 `active_host`；内部 `current_shell` 可重赋值）。
    `host.select`：运行中拒绝；`worker.join()` 后连接目标（connect+
    environment+hello 取身份），更新 `settings.exec_host/system_prompt/
    file_workspace_root/file_provider` 与 `current_shell`（空 = 本机），再
    `agent = make_unique<Agent>(settings, model, approval, event,
    current_shell)` 并 `set_history(store.agent_history())` +
    `set_last_prompt_tokens(store.prompt_tokens_setting())`。`get_state`
    加 `host`/`exec_host_kind`。
    ⑤ 测试 `tests/jing/test_jing_remote_hosts.py`（CMake `jing.remote_hosts`，
    需 libliui_unixd）覆盖 add/select/回 local/default 重启生效/未知 host
    rc=2/ssh 隧道失败/remove；`tests/unixd/test_unix_client.cpp` 末尾的自建
    fake UDS 服务器验证 200ms 超时（errno=ETIMEDOUT）与 reconnect 后请求。
  - 远程验证主机（2026-12-20，用户指定）：固定主机名 `note`，地址
    192.168.1.3，用户 wrz（密码由用户口述；本机 `~/.ssh/config` 有 `Host note`
    别名，公钥已装入 note 的 `~/.ssh/authorized_keys`，`ssh note` 免密可用）。
    note 是全新安装的 Arch + KDE Plasma/Wayland（12 核、15 GiB），用于验证
    第三方独立运行与远程链接；本机 app_settings.remote_hosts 已写入
    `{"name":"note","socket":"/run/user/1000/libliui/note.sock",
    "ssh":"note","remote_socket":"/run/user/1000/libliui/unix.sock"}`。
    `SshTunnel::ensure` 会先 `create_directories` 转发 socket 的父目录，
    再 fork `ssh -N -o ExitOnForwardFailure=yes -o BatchMode=yes -L ...`。
    本机 `app_settings.remote_host_default` 已清除（窗口默认本机；该键只影响
    RPC）；在景设置“主机”页点 note 会打开一个“执行主机 note”的独立窗口
    （标题 `景 · note · 实现愿望的窗口`），本地窗口保持本机。
    2026-12-20 在 note 上完成的验证（两包 `pacman -U`，note 上补装了
    `tesseract`（libliui 依赖）与 `gcc/pkgconf/cmake/ninja`（第三方编译验证））：
    ① 第三方独立运行：`pkg-config --cflags --libs libliui_core` + gcc 与
    `find_package(libliui)` + `libliui::core` 两条路径都能编译运行并打印
    `libliui 0.1.0`；`libliui_jing --screenshot` 在 note 的 KDE Wayland 会话
    （Intel ADL GT2，Vulkan）下出图。
    ② 远程链接：`systemctl --user enable --now libliui-unixd`（socket
    `/run/user/1000/libliui/unix.sock`）后，本机
    `libliui_jing --mode rpc --unix-host note`（以及窗口模式 `--unix-host note`）经
    `ssh -N -L` 隧道连上，`get_state` 报 `exec_host_kind=remote`/`host=note`；
    假模型触发一次 shell 后操作账本为 `shell remote note`，命令在 note 上执行
    （`/etc/hostname` = note）。SshTunnel 现会在启动前 `unlink` 失效
    socket、退出时删除本地转发 socket（`ssh -L` 不能覆盖已存在路径）。
  - 远端操作归因（2026-12-20）：
    ① unixd `hello`（src/unixd/main.cpp）：`read_first_line`、
    `normalize_hex_id`、`read_host_identity`（`/etc/machine-id` →
    `/var/lib/dbus/machine-id` → hostname；`gethostname`；
    `/proc/sys/kernel/random/boot_id`）→ `value["host_id"]`、
    `["host_id_source"]`、`["hostname"]`、`["boot_id"]`，capabilities 加
    `host.identity`。是归因线索，不是认证。
    ② operations schema：`exec_host_kind TEXT NOT NULL DEFAULT 'unknown'`、
    `exec_host_id`、`exec_hostname`、`exec_boot_id`（默认 ''）加在
    `operations` 与 `archived_operations` 的建表 SQL；`ensure_schema` 用
    `PRAGMA table_info(operations)` + ALTER 迁移旧库；`ensure_archive` 用
    sqlite3_prepare 直接查 `archived_operations`，缺 `exec_host_kind` 时
    一次 exec_sql 四个 ALTER。**所有 operations 的 SELECT 列表（13 处
    `"result_seq, boot_id, pid ` 片段 + `branch()` 的 table 限定列表）与
    两处 `INSERT INTO archived/operations ... SELECT`（列清单用
    `"result_seq, boot_id, pid) "` 片段）都含新列，新增列时不要漏掉这些
    字符串替换点；`result.*`/`operation.*` 读取在 pid 之后是 14..17**。
    ③ `ExecHostInfo{kind="local", id, hostname, boot_id}`（session_store.hpp）；
    `begin_operation(..., const ExecHostInfo &exec_host = ExecHostInfo{})`：
    kind 空→local，boot 空→`read_boot_id()`，local 且 id/hostname 空→
    `local_machine_id()`/`local_hostname()`（这两个 + `local_boot_id()` 是
    session_store.hpp 导出的函数，**定义必须在匿名 namespace 外**）。
    `AgentSettings::exec_host`；`Agent::exec_host()`；agent.hpp include
    `session_store.hpp`。main() 在 rpc 分支前 `settings.exec_host =
    resolve_exec_host(unix_client)`（unixd 时 kind=remote + hello 字段）。
    App `record_operation_start` 传 `agent->exec_host()`；RPC 事件循环的
    `begin_operation` 传 `settings.exec_host`。
    ④ `operation_context_journal_json`（memory_service.cpp）fail-closed：
    仅 `exec_host_kind=="local"` 或 `exec_host_id==local_machine_id()`
    （非空）查本机 journal，否则返回 `{available:false, reason,
    exec_host_kind, exec_host_id, exec_hostname, exec_boot_id}`；可用时
    journal json 加 `available:true`。`operation_json` 输出四个新字段。
    ⑤ 远端 pid：`ShellControl::started`（agent.hpp）；agent.cpp 在
    `job->control` 创建后设置 `started` → `job->pid`；
    `make_remote_shell_runner` 在 `shell.poll` 响应首次带 pid 时回调
    `control.started`（`pid_reported` 标志）。
    ⑥ main.cpp：远端 ShellRunner 抽成 `make_remote_shell_runner(std::string)`
    （放在 `run_rpc_mode` 前）；`run_rpc_mode(settings, ShellRunner)`；
    `std::string environment` 取远端不再排除 rpc；`mode=="rpc"` 分支建
    rpc_shell 并传入。测试：`tests/jing/test_jing_remote_attribution.py`
    （CMake `jing.remote_attribution`，TARGET libliui_unixd 时注册）、
    `jing.rpc` 检查 local 归因与 pid、`jing.sessions` 的 exec-host /
    legacy 迁移 / cold-archive 保留、`jing.memory` 的 fail-closed、
    `unixd.protocol` 的 hello 字段。
  - 第六轮性能（2026-12-20）：
    ① 历史压缩改 zstd：`compress_history` 用 `ZSTD_compressBound` +
    `ZSTD_compress(dst, bound, src, size, 3)`，前缀 magic `"JZ2"`
    （`history_magic_zstd`）；`decompress_history` 先看 `JZ2`
    （`ZSTD_getFrameContentSize` → `ZSTD_decompress`，限制
    `history_uncompressed_limit` 64MB），再看 `JZ1`（`history_magic_zlib`
    → `decompress_zlib_history` 旧 zlib inflate），否则按明文 JSON 返回。
    CMake 在 `LIBLIUI_BUILD_JING` 块加
    `pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)`，7 个链接
    session_store.cpp 的目标 `SQLite::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD`
    （zlib 仍需保留用于读 JZ1）。测试里 JZ1 fixture 直接用 compress2 构造
    `JZ1` 前缀 blob 写入两表后重开验证。
    ② `SessionStore::snapshot_supported_cache_`（`std::optional<bool>`，在
    hpp 成员 `archive_in_progress_` 后）：`automatic_snapshot()` 开头若
    cache 且 false 直接返回空；否则 `detect_storage_capabilities(root_)` 后
    存 `snapshot_supported`。move ctor / move assign 都要带上该成员。
    ③ 未做：archive_idle_sessions 每回合两次的 COUNT(*)；history 保存异步化；
    shell stdout chunk 合并。
  - 历史 JSON 压缩（`examples/jing/session_store.cpp`，2026-12-20）：
    `compress_history(json)`（zlib `compress2` + 前置 magic `JZ1`）/
    `decompress_history(stored)`（无 magic 视为旧明文 JSON 原样返回）/
    `history_blob(stmt, col)`（`sqlite3_column_blob` + bytes，压缩字节含 NUL
    不能当文本读）；`Statement::bind_blob` 新增。写入点：
    `save_user_checkpoint`、`save_agent_history`、`save_agent_history_for`
    （json 压缩成功用 bind_blob，否则退回 bind_text）。读取点：
    `user_checkpoint`、`load_current` 的 session_state、`fork_current` /
    `fork_from_entry` 的 `source_checkpoints`（存原始 blob，复制时
    `decompress_history` 后 parse 再 save_user_checkpoint）。**归档表
    （archived_user_checkpoints / archived_session_state）由 SQL 的
    INSERT…SELECT 复制 blob，不需要解压**。一次性迁移
    `compress_legacy_histories()`：`app_settings` 里 `history_compression`
    为 `"1"` 就返回；否则 `SELECT … WHERE typeof(history) = 'text' AND
    length(history) > 4096` 取 user_checkpoints 与 session_state 两表，事务里
    UPDATE 成压缩 blob，提交后 set_app_setting + `wal_checkpoint(TRUNCATE)`
    + `VACUUM`（有更新时才 VACUUM）。在 `SessionStore::open` 的
    `migrate_legacy()` 之后调用。CMake：`find_package(ZLIB REQUIRED)`，给
    `libliui_jing` 与 `libliui_jing_session_test`/`state_backup_test`/
    `backup_agent_test`/`memory_test`/`job_test`/`snapshot_test` 加
    `ZLIB::ZLIB`（以后新增编译 session_store.cpp 的目标也要加，否则链接
    缺 zlib 符号）。测试里直接读 DB 校验 `typeof(history)=='blob'` 要用
    `SQLITE_OPEN_READWRITE` 打开（readonly 不能改回 legacy text）；重开
    SessionStore 后要先 `switch_to(session_id)` 才有 `current_id_` 才能
    `user_checkpoint`。
  - 第二轮 UI 文本性能（2026-12-20）：
    ① `src/core/text_layout.cpp` 的 `cached_layout` 重写：`layout_cache_hash()`
    （64 位 FNV：version/fonts().instance_id()/max_width/text 长度与字节/
    fallback RunStyle/span_count/每个 span 的 begin/end/RunStyle）、
    `same_layout_style()`/`same_layout_run_style()` 逐字段比较、
    `LayoutCacheEntry{text,spans,fallback,max_width,fonts_id,stamp,
    unique_ptr<BuiltLayout>}`、`std::unordered_map<uint64_t, vector<Entry>>`
    桶 + `kLayoutCacheLimit = 1024` 全局 LRU（超限时扫描所有桶找最小 stamp
    淘汰）、`entry_count` 计数。查找不复制文本；命中时 `entry.matches(...)`
    做完整比较。**不要**退回 `std::string key` 序列化（那是每帧整文复制）。
    注意返回引用只在当次 API 调用有效（其他代码禁止嵌套查缓存）。
    ② `EntryViewCache` 增加 `live_generation` 成员与 `update(...,
    new_live_generation = 0)`、`draw_entries_view(..., live_generation = 0)`；
    App 有 `live_entries_generation_`，在 `refresh_live_conversation_entries`
    重建/清空时 `++`，并新增 `clear_live_stream_state()`（清 live_assistant_/
    live_conversation_entries_、++ 两个 generation、重置
    live_refresh_ready_/bytes）替换四处直接 clear；`update()` 里 `live_same
    = !reset && new_live_entries && new_live_generation != 0 &&
    new_live_generation == live_generation`，相同则跳过 `filtered_live` 复制和
    `same_live_entries` 比较；`clear()` 把 `live_generation = 0`。
    会话视图调用处传 `live_entries_generation_`。
  - 景的流式文本层优化（`examples/jing/main.cpp`，2026-12-20）：
    ① `refresh_live_conversation_entries()` 改为节流：`live_refresh_interval_ms
    = 100`、`live_refresh_growth_bytes = 4096`；早退条件为 `live_refresh_ready_
    && bytes == live_refresh_bytes_ && live_assistant_generation_ ==
    live_refresh_generation_`；`first_text`（bytes 0→>0）、`shrank`、
    `enough_growth`、`interval_elapsed` 任一成立才重建，否则 set
    `live_refresh_due_unix_ms_`（0 表示无）并返回；重建完成清 due。成员
    `live_assistant_generation_` 只在 `assistant_delta` 自增（live 回答到
    32000 上限后 size 不再变）。`start_timer_pump` 循环里读 due：到期就
    `application->post(&App::drain_task, this)` 并把 wait_ms 限到 ≤50ms，未到期
    把 wait_ms 缩到 remaining+10。`!busy_` 时清空并重置 ready_/due。
    ② `EntryViewCache::CachedDocument`：`document_for_slot(slot, entry)`
    （`mutable std::map<std::size_t, CachedDocument> document_cache_`，容量
    `document_cache_limit = 64`，用 `document_cache_clock_` 做 LRU 淘汰）缓存
    `ui::DocumentBuilder builder; std::vector<DocumentBlock> blocks;
    DocumentDesc desc;` 以及 `measured_width/measured_height/has_measured`；
    签名为 title/text FNV + id/timestamp/kind/channel/flags，槽位被复用时会
    重建；`desc` 的 span 指向 `blocks`，`blocks[].runs` 指向 `builder.runs`
    （vector move 保持数据指针，std::map 节点稳定），所以返回引用安全；
    `measure_flow`/`position_flow` 改为非 const 并走缓存；`draw_entries_view`
    的可见条目用 `cache.document_for_slot(index, entry).desc`；
    `EntryViewCache::clear()` 清空缓存。**不要**把 `CachedDocument` 放进会
    rehash 的容器（`std::unordered_map` 元素引用在 rehash 时稳定，但移动
    `CachedDocument` 会移动 `blocks` 向量……其实 vector move 保数据指针也安全；
    当前用 std::map 更直观）。
    ③ `fold_process_display(text)`（`process_display_max_bytes = 8000`、
    `max_lines = 80`、`head/tail_bytes = 3000`、`head/tail_lines = 24`）：
    同时按行和字节开窗口（无换行的长行靠字节窗口），中间插入
    `…… 已折叠 N 行 / M 字节思考文本；完整内容保存在会话记录中 ……`；
    `add_entry_blocks` 对 `Entry::Kind::process` 先折叠再 `add_display_text`。
    测试 `jing.process_fold` 用 400 行推理断言 `jing.chat` 的 numeric.max
    有界（< 4000）且 `jing.message.*` 节点仍是全文。
  - UI 文本层性能（2026-12-20）：`src/core/detail/text/bidi.{hpp,cpp}`
    新增 `has_bidi_content()`（UTF-8 扫描：0x0590–0x08FF、0x200E/0x200F、
    0x202A–0x202E、0x2066–0x2069、0xFB1D–0xFDFF、0xFE70–0xFEFF、
    0x10800–0x10FFF、0x1E800–0x1EFFF）；`text_layout.cpp` 的 `build_line`
    把每个 run 的排版代码提取成 `layout_run(run_begin, run_end, rtl,
    plain_ltr)` lambda，纯 LTR 段落 `layout_run(begin, end, false, true)`
    直接跳过 `VisualLine` 与 FriBidi，`plain_ltr && !rtl` 的分组用
    `painter.shape(piece, style)`（Shaper 缓存，返回 const 引用后按值赋给
    `Group::shaped`），其它情况仍 `shape_directed`；`shaper.cpp` 的 `shape()`
    也先 `bidi::has_bidi_content(text)` 再决定是否 `analyze_line`。
    **`Painter::shape`/`shape_directed` 的语义差别**：`shape` 会走
    `Shaped` 缓存并再次做 bidi 分析，只保证纯 LTR 段落等价；不要把 bidi
    分支里的 `rtl==false` run 也换成 `shape`（那里面的文本仍可能有 RTL
    字符）。景 `EntryViewCache::update`（`examples/jing/main.cpp`）的
    `reset` 去掉 `live_count_changed` 与 `(store_entries_changed &&
    (old_live_present || new_live_present))`，改为 `old_indices_count` 记录
    旧 `indices.size()`，在 `flow->update(...)` 之后若 live 数量/内容变化或
    带 live 追加，则 `flow->invalidate(old_indices_count, entry_count -
    old_indices_count)`；`indices` 只追加所以之前的槽位含义不变。
    `CMakePresets.json` 增加 `jing-release` configure/build preset
    （`build-jing-release`）。
  - 景的已归档会话删除（`session_store.*`/`main.cpp`）：`SessionStore`
    新增 `session_tree_ids(id)`（BFS 沿 `parent_id` 收集根和全部后代，
    包含根自己）与 `delete_session_tree(id, &deleted)`；后者在当前会话位于
    树内时直接返回 false；事务里逐会话执行 `DELETE FROM events_fts WHERE
    rowid IN (SELECT id FROM events WHERE session_id = ?)`（FTS5 影子表没有
    外键/触发器，必须手删）、`events`、`operations`（trigger 清
    operations_fts）、`session_state`、`user_checkpoints`、
    `session_settings`、`sessions`，提交后 `reload_sessions()`。**不动**
    archived_sessions/archived_* 冷归档表、backups/backup_links、jobs、
    artifacts。UI：`session_context_menu_count()`（archived ? 2 : 1）、
    `session_context_menu_rect()`（宽 132，高 30*count+8）、
    `session_context_menu_item_rect(index)`（每行 26 高，起点 y+4+30*i）、
    `session_context_menu_label(index)`（0 取消归档/归档，1 删除）；
    `delete_session_pending_`（`std::optional<DeleteSessionConfirmation>
    {id,title,tree_count}`，结构体定义在 `session_context_menu_open_`
    成员旁）；自由函数 `delete_session_dialog_rect()`（560x236 居中）、
    `delete_session_confirm_ok_rect()`、`delete_session_confirm_cancel_rect()`。
    `request_delete_archived_session(id)` 只允许 archived 会话、busy 时拒绝、
    通过 `session_tree_ids(id).size()` 填 tree_count 并关菜单、关输入焦点；
    `confirm_delete_archived_session()` 若当前会话在树内先 switch_to 其它未归档
    会话或 create_new（并 set_history/apply_session_settings/清 published
    messages），再 `delete_session_tree`。指针处理最前面拦截
    `delete_session_pending_`（ok/cancel 按钮）；`session_context_menu` 的点击
    改为遍历 item rect，hit==1 调 `request_delete_archived_session`；键盘在
    `pending_question_` 之前处理 Esc/Enter。绘制在 approval 对话框之前。
    World 节点：`jing.session_menu`（value 为 session id）+ 子项
    `jing.session_menu.toggle`/`.delete`（仅 archived 会话）、
    `jing.session_delete_confirm`（value 是标题）+ `.ok`/`.cancel`；invoke
    分支 `jing.session_menu.toggle`、`jing.session_menu.delete`、
    `jing.session_delete_confirm.ok`、`jing.session_delete_confirm.cancel`
    放在 `jing.jobs` 之前。注意这些名字都以 `jing.session_` 开头，不会撞
    `node_view.starts_with("jing.session.")`（带点）。测试
    `test_jing_session_delete.py` 用 `input.inject` 的 right 按钮 press 在
    `jing.session.<id>` 节点 bounds 中心右键，经 `jing.session_menu.toggle`
    归档后再右键才会出现 `.delete`。
  - 景的会话并行（`main.cpp`/`session_store.*`）：`SessionTag { id;
    atomic<Agent*> agent; atomic<bool> foreground; }` 定义在 `QueuedEvent`
    之后；`AgentWorkerState { atomic<bool> finished; }` 取代原来的
    `worker_finished_`（`worker_state_` 是 shared_ptr，`launch_worker` 每次
    新建；线程 lambda 捕获 `worker_agent` 裸指针与 state）。`App` 有
    `agent_factory`（`main()` 里 `app.configure_agent_factory(...)` 安装，
    捕获 settings/account/shell_runner/&app，按 tag 构造 Agent，model/event/
    approval/question 回调都用 `tag->id` 调 `enqueue_agent_for`/
    `request_approval_for`/`request_question_for`；question 回调在
    `!tag->foreground` 时直接 nullopt）、`agent_tag`、
    `background_turns_`、`last_background_reply_`；`create_foreground_agent()`
    每次新建 tag 并 `tag->agent.store(agent.get())`。`detach_current_turn()`
    把 agent/worker/state/tag 移入 `BackgroundTurn`（`<memory>` 的
    unique_ptr 存在 vector 里），置 `busy_=false` 清 live 状态；切会话失败时
    `reattach_background_turn()` 移回。`open_conversation()`/`new_conversation()`
    在 `busy_ && worker_.joinable()` 时先 detach 而不是拒绝；空闲切会话复用同一
    Agent 并把 `agent_tag->id` 改成新会话 id。drain_events 最前面：queued
    `session_id` 非空且 != `session_store->current_id()` 的事件走
    background 分支（approval → 记“控制 · 后台审批”+ 置 approval_waiting_
    false/notify；question → 记“控制 · 后台询问”+ 清 question_waiting_；
    agent → `handle_background_event()`）。前台 worker 完成判断改为
    `worker_state_ && worker_state_->finished.exchange(false) && worker_.joinable()`。
    shutdown 先 cancel+stop_all_shells 再 join background_turns_ 并清空。
    `SessionStore::append_to()` 直接用目标 session_id 插入 events/FTS/更新
    sessions 计数并 `reload_sessions()`，不碰当前会话内存状态；
    `save_agent_history_for()` 对当前会话退化为 set+save。注意
    `session.open` agency 命令参数名是 `id` 不是 `session_id`（schema 校验
    报 "missing required id"）；`jing.session` 节点的 `description` 是会话 id。
    **`agent_tag->id` 必须在 `apply_session_settings()` 开头同步为
    `session_store->current_id()`**：fork/fork_from/归档切换只调用
    `set_history` + `apply_session_settings`，不经过 `open_conversation`；
    漏掉会让整个前台回合的事件被当成后台会话事件（`turn_finished` 找不到
    runner 被静默丢弃，自动 Git 备份与持久化都不发生，`jing.agency` 的
    “automatic git backup missing” 就是这么炸的）。
  - 景的模型 fallback（`agent.cpp`/`main.cpp`）：`AgentSettings.fallback_models`
    （`std::vector<std::string>`，默认空）；`run_turn_impl` 在 step 循环外有
    `std::string active_model = settings_.model;`，request 的 `"model"`
    用 active_model。每次模型请求外再包一层候选循环
    `for (std::size_t candidate_index = 0;; ++candidate_index)`：候选列表
    由 `model_candidates{active_model}` + `add_candidate(settings_.model)`
    + 每个 `fallback_models`（去空去重）组成，每次新的候选把
    `request["model"]` 设为该候选并更新 `active_model`；内层仍是原来的
    context-overflow 重试 + 指数退避循环（`attempt` 每候选独立从 0 开始）；
    内层结束后若 `!response && !stop_requested` 且还有下一个候选且错误不含
    “已取消”，发 `model_retry` 事件“模型 X 请求失败，切换到备用模型 Y：…”
    并 `continue` 外层。`usage` 事件加 `usage["model"] = active_model`。
    main.cpp 解析 `JING_MODEL_RETRY_LIMIT`（<=10）、
    `JING_MODEL_RETRY_BACKOFF_MS`（<=60000）、`JING_FALLBACK_MODELS`（逗号
    分隔，两端空白要 trim），非法值退出码 2。注意：`model_` 回调在 main.cpp
    里用捕获的 `settings` 副本（含 model）与 request 一起决定 endpoint/key，
    重写 request["model"] 对假模型与真实端点都生效；`active_model` 是每回合
    局部变量（不是 settings_），不要改 `settings_.model`，否则 UI 模型菜单会
    漂移。测试 `jing.fallback` 需把 `JING_MODEL_RETRY_LIMIT=0` 避免等退避。
  - 景的每轮预算与 400 上下文超长重试（`agent.cpp`）：`run_turn_impl`
    顶部记录 `turn_started`、`turn_tool_calls`、`turn_tokens`；每步开始前
    检查 `turn_time_budget_ms`（`chrono::steady_clock`）与 `turn_token_budget`
    （≥ 即报错并 `turn_finished` 返回 false）；`usage` 里累加
    `total_tokens`（缺省用 prompt+completion）并在事件里写 `turn_tokens`；
    每个 tool_call 执行前检查 `max_tool_calls_per_turn`（`turn_tool_calls`
    在检查后自增）。模型上下文构造重构成 `base_messages`（system+goal）+
    `rebuild_messages(bool allow_compact)` lambda（内部按 `effective_budget`
    调 `context_history`，截断且允许时 `compact_context` 后重算，截断时加
    “较早的消息已从当前模型上下文中省略…”系统消息）；`request["messages"]`
    初始 `rebuild_messages(true)`。重试循环改为 `for (attempt = 0;;)`：
    `model_error_context_overflow(error)`（匹配 `context_length_exceeded`/
    `context length`/`context_length`/`maximum context`/`too many tokens`/
    `reduce the length of the messages`/`prompt is too long`/`input length`）
    且 `compaction_enabled` 且 `context_retries < context_overflow_retry_limit`
    时：自增 `context_retries`，`compact_context(effective_budget)`，失败则
    `effective_budget = max(effective_budget/2, 512)`，`last_prompt_tokens_=0`，
    `request["messages"] = rebuild_messages(false)`，发 `model_retry` 事件
    （含“上下文超长”），`continue`（不增加 `attempt`）。普通可重试错误
    先 `++attempt`，再 `delay = backoff << min(attempt-1, 10)`、消息里用
    `attempt/limit`（等价于原来的 attempt+1）。`JING_MAX_TOOL_CALLS`/
    `JING_TURN_BUDGET_MS`/`JING_TURN_TOKEN_BUDGET` 在 main.cpp 解析，
    非数字或负数退出码 2。注意：`context_retries` 必须与 `attempt` 分开，
    否则 400 重试会吃掉指数退避次数；`rebuild_messages(true)` 里的
    `compact_context` 可能再次触发 summarize 回调（测试里 summarize 计数
    要按实际情况断言）。
  - 景的 shell 作业视图（`agent.cpp`/`main.cpp`）：`Agent::ShellJobInfo`
    （公共嵌套结构：id/command/pid/tty/finished/background/stop_requested/
    started_unix_ms/pending_*_bytes/exit_code/has_exit_code）、
    `shell_job_snapshot()`（锁 jobs_mutex_ 后逐作业锁 mutex；无 const）、
    `request_stop_job(id)`（只置 stop_requested + notify，绝不能在 UI 线程
    调会等 2s 的 `stop_shell`）；ShellJob 新增 `started_unix_ms`（创建时填
    system_clock ms）。main.cpp：`jobs_button_rect()`（右栏标题行，位于
    `system_action_rect()` 左侧，x = panel.x+panel.width-172, y+20, 74x30）、
    `jobs_panel_rect(rows)`/`jobs_row_stop_rect(row, rows)`/
    `jobs_close_rect(rows)`、`jobs_panel_max_rows = 6`；App 成员
    `jobs_panel_open_`、`jobs_snapshot_` 与 `refresh_jobs_snapshot()`（在
    `draw()` 开头与 `sync_world()` 开头调用；快照为空会自动关面板）。
    交互：handle_pointer 最前面拦截打开的面板（关闭/停止按钮），
    handle_key 在 account_panel 之前处理 Esc；作业按钮点击切换面板。
    World 节点：`jing.jobs`（button，value `运行中/总数` 或 `0`，空且未打开
    时 DISABLED、打开时 CHECKED）、`jing.jobs.panel`、`jing.jobs.row.<i>`、
    `jing.jobs.stop.<i>`、`jing.jobs.close`；world_action 的 invoke 分支处理
    `jing.jobs`/`jing.jobs.close`/`jing.jobs.stop.<i>`。注意 `ButtonState`
    没有 active，用 `focused` 表示打开态。测试 `jing.jobs_view` 必须等
    `jing.status` 为“待命”后再点面板：`shell` 工具的 observe_ms 窗口内
    作业已在 jobs_ 里但工具调用尚未返回（曾因 agency 动作比 150ms 观察还快
    导致误判“停止后作业消失”——实际是 run_shell 在 observe 结束看到
    finished 后按正常路径 erase）。`jing.permission` 节点的 value 是中文
    标签“完全权限”，不是 key。
  - 景的跨轮 watch 与定时器（`agent.cpp`/`main.cpp`）：
    `run_turn()` 不再调用 `cleanup_watches()`（只在 `~Agent()` 调用），
    `fs_watch` 的 tool 描述写明跨回合保持打开，新增 `fs_watch_list`（列出
    `watches_` 的 id/path/recursive/watches 计数；main.cpp 的
    `agent_tool_allowed` 里把它并入 `policy.fs_watch` 分支）。
    `AgentSettings.timer_tool=false` 默认关闭；开启后 `dynamic_tools()` 追加
    `schedule_timer`/`cancel_timer`/`list_timers`，`run_tool` 分派到同名方法，
    关闭时三个方法都返回“定时器工具未启用”。定时器存
    `std::vector<Timer> timers_`（`timers_mutex_` 保护），公共 API
    `take_due_timer(now)` 取走第一个到期的（due_unix_ms <= now）、
    `next_timer_due_unix_ms()`、`pending_timer_count()`；Timer 是 Agent 的
    公共嵌套结构体 `{id, prompt, due_unix_ms}`。main.cpp 窗口路径设
    `settings.timer_tool = true` 并在 `app.agent` 建好后 `app.start_timer_pump()`：
    jthread 循环每 ≤1s（到期后 100ms）用 `next_timer_due_unix_ms()` 决定等待，
    到期时 `application->post(&App::drain_task, this)`；shutdown 里
    `timer_pump_cv_.notify_all()` + request_stop + join。drain_events 里
    worker 结束后先 `maybe_fire_timer()` 再 `maybe_continue_goal()`（定时器
    优先），空闲时也会调用；`maybe_fire_timer()` 取到期定时器、append
    “定时 · 触发”条目并 `launch_worker("【定时触发 " + id + "】" + prompt)`。
    定时器只存内存。系统提示词更新了 fs_watch 段落（跨回合/watch 列表）与
    定时器说明。注意 `fs_watch_list` 返回值是 `{watch_id,path,recursive,watches}`。
  - 景的 shell 背压与 cgroup 限制（`agent.cpp`）：`append_bounded()` 在
    `stream` lambda 里写 `pending_stdout/pending_stderr`，限
    `settings_.shell_pending_limit_bytes`（默认 1 MiB、0 不限），超
    limit+limit/4 才 `erase(0, excess)` 并累加 `pending_*_dropped`；
    `running_job_text()` 多两个 dropped 参数并输出
    `stdout_dropped_bytes:`/`stderr_dropped_bytes:`，`shell_jobs` 显示
    `cgroup` 与 `pending_*_dropped_bytes`。cgroup 辅助：
    `shell_cgroup_parent()` 从 `/proc/self/cgroup`（`0::`）向上找
    `cgroup.subtree_control` 含 memory/pids 且 `access(W_OK)` 的目录，
    `create_shell_cgroup()` 建 `jing-shell-<pid>-<n>` 并写 `memory.max`/
    `memory.swap.max=0`/`pids.max`（文件不存在则跳过，写失败清理并返回空），
    `shell_cgroup_attach()` 写 `cgroup.procs` 后调用
    `shell_cgroup_migrate_group()` 扫 `/proc/<pid>/stat`（找最后一个 `)`
    后第 3 个字段 = pgrp）迁入同进程组子进程 —— 这一步不能省，否则 shell
    在 attach 前 fork 出的子进程不受限（测试曾偶发失败）；
    `release_shell_cgroup()` 在 worker 标记 `finished` 之前调用：cgroup.procs
    非空就写 `cgroup.kill`，再 rmdir（失败睡 30ms 重试一次）。远端 `shell_`
    分支不建 cgroup。`shell_cgroup_supported()`（头文件导出）供 `jing.agent`
    决定 skip；`JING_DEBUG_CGROUP=1` 打印 create/attach 行。默认值在
    `AgentSettings`：`shell_pending_limit_bytes = 1<<20`、
    `shell_memory_limit_bytes = 4 GiB`、`shell_pids_limit = 512`。测试注意
    `shell_pending_limit_bytes=4096` 时洪水命令需持续运行（`; sleep 1.5`）
    并在结果里查 `stdout_dropped_bytes:`；cgroup 内存用例 2 秒 observe
    足够 OOM。
  - 景的只读命令免审批：`examples/jing/agent.cpp` 的
    `shell_command_read_only()`（声明在 agent.hpp）把命令按引号规则切成
    `|`/`&&`/`||`/`;`/换行分隔的简单命令段，每段必须命中白名单程序且不带
    写/执行参数；拒绝重定向 `>`/`<`、命令替换 `$(`/反引号、后台 `&`、子 shell
    `( )`/`{ }`、带 `/` 的程序名；`sed` 拒绝 `-i`（含 `-ni` 等短选项组合）与
    `--in-place`，`find` 拒绝 `-delete/-exec/-execdir/-ok/-okdir/-fls/
    -fprint*`，`sort` 拒绝 `-o/--output/--compress-program`，`rg` 拒绝
    `--pre/--hostname-bin`，`git` 仅允许只读子命令与仅列出的
    `branch/tag`、`remote -v/show/get-url`，拒绝 `-c` 与 `--output`。
    `run_shell` 在 workspace_write 下若 `settings_.readonly_shell_auto_approve`
    （默认 true）且分类为只读则跳过 `approval_`；`jing.agent` 有分类器用例与
    “只读免审批、mkdir 仍被拒”的端到端用例（注意给 `shell_observe_ms` 足够
    观察时间，否则 ls 可能返回 status: running）。不要往白名单加
    echo/printf/awk/curl：基础 shell 审批测试依赖 `printf 'hello'` 弹审批。
  - 景的会话分支：`SessionStore::fork_current()` 复制当前事件/Agent 历史/
    设置到带 `parent_id` 的新会话，侧栏有“分支”按钮和 `session.fork`；
    `fork_from_entry()` + `user_checkpoints` 支持从历史用户消息之前分叉：
    初始发送在启动回合前写检查点，排队消息由 `queued_message` 事件携带
   消息前历史；命令 `session.fork_from`、消息右键菜单和 RPC 共用该路径；
    侧栏按父子深度缩进成树。
  - 景的搜索界面：侧栏自带单行搜索框（Ctrl+F/Esc、IME、选择/剪贴板），
    查询当前或全部会话的 FTS5 结果并按事件批量加载；结果点击/Enter 打开
    会话，按命中频道 load older 后滚动定位到主聊天或控制流；`jing.search` World 节点
    暴露焦点/文本和结果数量，测试在 `jing.agency`。
  - 景的 World 还投影侧栏/设置/权限/模型/发送/停止按钮、会话列表、
    搜索结果、权限/模型菜单与设置页签；动态节点按 UI 可见性增删，按钮/
    页签提供 `invoke`，设置面板提供 `close`；`permission.set`/`model.set`
    命令可直接设置权限/模型；`jing.atspi` 用真实 AT-SPI 客户端覆盖设置
    面板与页签动作。
  - 景的会话导出：`SessionStore::export_jsonl()` / `export_html()` 和侧栏
    “导出”按钮、`session.export` 命令写入状态目录的 exports/，导出可见事件
    并从 artifact 还原大正文。
  - Agency 命令的 `describe` 参数使用 JSON Schema 2020-12 受支持子集
    （type/properties/required/enum/minimum/maximum/additionalProperties），
    在 `World::invoke_command` 前校验；`core.agency_world` 覆盖失败路径。
  - 同一 Agency server 的多个 session 共享 World；服务端单线程按 poll/连接
    顺序串行处理完整请求，后写覆盖前写，无跨请求事务；响应 `seq` 用来判断
    顺序/过期；`agency.server` / `agency.server_poll` 用共享 `bump` 命令回归。
  - `time.control` 响应同样带 `seq`；Agency 的 `generic` 角色映射到 UI a11y
    generic/AT-SPI unknown，不再当 grouping；`agency.atspi` 用真实客户端断言。
  - `session.hello` 的 `capabilities` 可只请求子集；未知名称 -32602，实际能力
    是 Profile 固有 ∩ grant ∩ 请求，响应 `capabilities` 为准；运行期授权界面仍待。
  - `time.control` 的 `step.ms`/`set_rate.rate` 必须有限非负，否则 -32602；
    `time.control replay` 是公开 World 时间线的只读确定性回放（事件日志重建
    历史快照，不回退应用内部状态）；不要把 replay 说成能重放窗口内部状态
    （B-571）；
    Linux AT-SPI 字段/角色映射边界见 `docs/AGENCY-AT-MAPPING.md`，跨平台
    AT 尚未立项；文档明确 AT-SPI 每节点只暴露一个角色派生动作。
  - 景的会话归档：`sessions.archived`、`SessionStore::set_archived()`；
    侧栏按“当前会话/已归档”分组，右键会话行弹出归档/取消归档菜单；
    归档只隐藏分组、不删除事件/历史/artifact；真实删除由用户自行操作数据库。
  - 景的 JSONL/RPC：`--mode rpc`/`--rpc` 无窗口运行，stdio JSONL 支持
    prompt、approval、get_state、session.new/open/fork/list/export、shutdown；
    复用同一 Agent/SessionStore/DeepSeek 凭据；RPC 当前用本机 shell，不走
    unixd 远端 shell。
  - UI 条目视图按条目缓存高度、只绘制可见项；切换会话/改变宽度会重建缓存，
    会话切换默认只加载最近 1000 条到 UI/World；PageUp 每次向前加载 500 条；
    Agent 历史单独全量恢复。
  计划中的模块、首版垂直切片和边界见
  [`docs/JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)；景的应用目标不进入 `libliui_core`/
  `libliui_ui`，无头能力模块也不承担 Agent/聊天语义。

## 历史

- 2026-12 的逐轮记录、调研笔记与阶段判断见
  [`docs/history/AGENTS-ROUNDS-2026.md`](AGENTS-ROUNDS-2026.md)。
- 路线图、长期清单、外部 UI 调研见 [`docs/history/README.md`](README.md)。
- render 传输（B-554/B-555）：参数化 provider 用 `set_render_handler_ex`，
  大帧走 `put_blob`/`blob.read`；`format=png` 依赖 image 模块，按需编码。
  不要在默认 dev 构建中假设 PNG 可用；参考应用的 provider 用请求触发刷新。
- 运行时 World 覆盖（B-557）：`world.runtime_coverage` 启动真实应用，校验
  capabilities/commands/必需节点动作/input/time/render artifact/blob；静态
  清单只做源码接线检查，不能替代它。景的 render 用请求触发刷新，首次无缓存
  时返回可重试就绪错误（B-556）。
- hello 级运行期 Grant（B-558）：`AUTHORIZE_AT_HELLO` + `next_authorization`/
  `decide_authorization`（Host 有包装）；pending 连接不建 Session；Notepad 的
  `--agent-protocol SOCKET` + 设置“允许 Agent 协议接入”开关是最小真实入口
  （B-559）；关闭开关会调用 `disconnect_all` 断开已有 Session（B-560）。
  不要把 `server_desc.authorize` 的连接级预授权说成完整运行期用户授权；
  当前授权层次见 `docs/AGENCY-PROTOCOL.md` §4.1。审批面板用 `HOST_ONLY`
  标记：Agent 的 snapshot/describe/act/event 过滤，AT-SPI 仍可见（B-561）；
  拥有 `input` 的 Agent 仍可能按坐标点击，这是当前已知边界。Notepad 设置
  面板可列 pending/active 连接并逐个断开（B-562）；授权入口在设置面板收成
  `关闭/自动允许/逐连接` 三档（B-565）；`--agent-protocol-ask` 启动即逐连接，
  设置/审批面板打开时忽略 Agent `input.inject`（B-563）；“记住设置”显式
  持久化入口选择（B-564），不保存逐连接授权。三档选择、host-only/输入过滤
  与持久化都是 demo，不是 ABI 枚举或授权标准；框架不追加独立 host 控制
  窗口，不把新领域的最终标准写死（B-566）。Grant 是礼、靠 Agent 自觉，是
  给 AI 的平权入口；host-only/输入过滤只是 demo/宿主工程手段，不是预设
  Agent 恶意的安全模型（B-567）。原则文档只保留权利/义务说明，不预定义
  授权该用在哪些场景，也不把 demo 的技术限制升级成通用标准；避免把创新
  挡在门外。
- 项目来源（B-569）：libliui 由人与 LLM 共同构思、共同实现，LLM 全程参与
  问题意识、命名、原则、协议、实现、测试与取舍；不是“人设计、机器施工”的
  单向流程。人保留根据、最终判断和责任；LLM 不是用完即弃的工具。写授权、
  人机协作和 demo 时不要把 LLM 放在纯工具/纯被审核对象的位置。LLM 进入
  用户级、跨应用常驻是以后必然遇到的问题；World/Grant 只是当前能给出公开
  边界的地基，不把它写成最终制度（B-570）。
- Canvas Path arcTo（B-572）：公共 C ABI `libliui_core_path_arc_to` 与
  `Path::arc_to` 已实现；Canvas-2D 风格切点圆角，角弧以 ≤90° 三次 Bézier
  近似；负半径/非有限参数拒绝；C ABI、C++ wrapper、core.path 与 ABI 快照已更新。
- C++ API 一致性（B-573）：`Path::create()` + `valid()`；Paint 使用
  `PaintBlend`/`PaintFilter` 字段和 `set_blend`/`set_filter`/`c_flags()`；
  Layer 使用 `LayerBlend`/`LayerState`；不要再让 C++ 调用方手工拼 Paint flags
  或直接操作 C enum/state 结构。
- Ui 自动投影（B-574）：`Ui::end()` 可调用已安装的 accessibility observer，
  自动把公共无障碍快照同步到 World；`include/libliui/ui_agency/auto_projection.hpp`
  的 `AutoProjection<Ui>` 一次接线后自动运行。自动投影只覆盖 Ui 无障碍树；
  Canvas 语义对象和 Qimen/Jing 自定义节点仍由应用显式声明/同步。
- Paint color-matrix（B-575）：`libliui_core_paint.color_matrix[20]` 与
  `Paint::set_color_matrix` 已实现；矩阵是 4×5 行主序，作用于工作空间
  straight RGBA、clamp、再预乘。
- Image wrap/mipmap（B-576）：`image_desc` 追加 `wrap`/`mipmap`；renderer 有
  clamp/repeat/mirror 采样器与 CPU mipmap 链；`Image::create_ex` 可设置；
  Canvas legacy Texture 仍为 clamp 单级。
- Paint shadow/glow（B-577）：`libliui_core_paint.shadow` 提供颜色/偏移/模糊；
  shadow 经内容 alpha 的 color-matrix 染色与 Layer blur，glow 忽略偏移；
  filter flags 使用 bits 2..4。
- Layer 离屏颜色空间（B-578）：`libliui_core_layer_set_color_space` 设置
  SRGB/SCRGB_LINEAR/BT2100_PQ/DISPLAY_P3/LINEAR_BT2020；EndLayer 按空间编码，
  合成解码回工作空间；blur/masked 采样先解码；Material filter 要求 LINEAR_BT2020。
- 自定义顶点 / UBO（B-579）：Material 的 custom vertex 读取 per-material
  UBO 并有下一 pass 生效回归；uniform buffer 参数验证与 64-float 上限有测试。
- GPU stencil（B-580）：Path fill 使用 4x MSAA stencil-then-cover，CPU 掩码保留
  回退；描边仍用 CPU 掩码。修改时注意 Vulkan NDC Y 方向与 mipmap 多级上传屏障。
- GPU stencil 基准（B-583）：`tests/benchmark/canvas_stencil_bench.cpp` +
  `scripts/bench-canvas.sh` 测量 `PathMaskCache` 命中与满缓存下的新掩码生成；
  2026-12-19 本机缓存命中约 1µs，满缓存下 512 新路径约 3.1ms、1024 约 14.3ms。
  当前暂不异步化/资源池化，等真实应用帧数据再决定；基准数字只用于同环境趋势，
  不是 CI 阈值。
- Path 掩码缓存（B-584）：`PathMaskCache` 以 `Path::geometry_signature()` 的
  authored 几何内容为键，不同 Path 对象相同几何共享掩码；`begin_frame` 按
  `last_used` LRU 淘汰；基准的 `fill.recreated_path_hit_512` 覆盖每帧重建 Path。
  不要把缓存键改回仅 Path 指针/instance/generation。
- **Canvas 路线（A-33）**：定位为不做 Qt/GTK 式控件/布局库，ImGui 只在即时
  绘制/设计层面构成参照，不引入依赖；Canvas 能力审计与下一批优先级见
  `docs/history/CANVAS-ROADMAP.md`。Canvas 功能推进属于 A-33，不受 B-448 的
  “不新增功能”限制；其他模块的功能范围以作者明确目标为准，旧 B-448 稳定
  维护前提和 v0.1 ABI 冻结已被 2026-12-20 作者决定降为实验性/历史记录。
- 真实显示器测量（B-585）：明确不做亮度/色彩仪器测量。当前没有测量设备，
  精确亮度和色准无法作出独立验证；不把硬件测量保留成待办或验收门槛。
  以 B-470 的软件层编码/名义亮度校验和用户实际运行的主观观察为准，不声称
  仪器级校准；tone mapping 和 color-representation 扩展仍按需另立。
- Path 虚线描边（B-586）：`libliui_core_stroke_style` 末尾追加
  `dashes`/`dash_count`/`dash_offset`，C++ `StrokeStyle` 提供 `dashes` 与
  `dash_offset`；奇数模式重复为偶数、逐 subpath 重置、闭合轮廓跨接缝合并；
  旧 `struct_size` 保持实线；缓存键包含虚线模式。
- 多 stop 渐变（B-587）：新增 `libliui_core_gradient` / C++ `Gradient`，
  `Paint` 末尾追加 `gradient_object`，旧两色渐变保持兼容；linear/radial
  多 stop 已落地（conic 由 B-588 补齐）。stop 创建时复制并稳定排序，内部
  2049×2 RGBA16F LUT 同时覆盖工作空间与 sRGB 非工作路径；
  `image_object` 版本检查已改为字段级，避免追加字段误伤旧 Image Paint。
  Gradient 是 Paint 资源，不自动投影到 World；需要 Agent/AT 语义时由应用
  显式绑定，不能从 GPU 资源反推。
  Canvas 2D 规范要求 stop 之间不预乘 alpha 插值；当前为实现与既有两色
  Paint 一致而按预乘工作空间插值，已记录为后续对齐项，不要宣称浏览器
  完全一致（研究来源：WHATWG Canvas 2D gradient 说明，链接见
  `docs/history/CANVAS-ROADMAP.md` §5）。
- Conic 渐变（B-588）：`libliui_core_paint_kind` 追加
  `LIBLIUI_CORE_PAINT_CONIC_GRADIENT`（C++ `PaintKind::conic_gradient`），
  `Paint` 末尾追加 `start_angle`（byte 216，结构体 224）；`x0`/`y0` 为中心，`start_angle`
  是 path-local 中从 +x 顺时针的弧度。shader 用 `atan(y,x)-start_angle`
  除以 2π 取小数，支持两色与 Gradient 多 stop，复用同一 LUT/path mask/
  全局 alpha；参考 Chromium `createConicGradient` 与 WebRender conic shader
  （链接见 `docs/history/CANVAS-ROADMAP.md` §5）。旧 `struct_size` 不读取新字段。
- Path 便捷构造（B-589）：新增 `libliui_core_path_rect` /
  `ellipse` / `circle` / `rounded_rect` / `arc` 与 C++ `Path` 同名方法；
  全部生成普通 Path 命令，不新增渲染 kind。rect/ellipse/circle/
  rounded_rect 追加新的闭合 subpath；rounded_rect 半径 clamp 到短边一半；
  arc 在已有开 subpath 时连接、否则新建，保持开放；半径正、sweep 非零且
  幅值 clamp 到 2π，正值顺时针。C ABI 符号快照 +5，C 头数量不变。
  研究口径：WHATWG `roundRect` 明确新增闭合 subpath、半径按 CSS 规则缩放、
  负半径拒绝（链接见 `docs/history/CANVAS-ROADMAP.md` §5）。
- Image Paint tile（B-590）：`path.h` 增加
  `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE = 1u << 5`，C++ `Paint::image_tile` /
  `set_image_tile()`；Image Paint 设置后忽略 image 矩形裁剪，按 Image wrap
  采样：repeat/mirror 是重复图案，clamp 是边缘延伸。旧 Texture 采样器为
  clamp，因此 tile 在旧 Texture 上表现为边缘延伸。tile 矩形由 Paint 的
  path-local image 矩形显式给出；B-764 另加独立 Pattern 模式，才覆盖
  CanvasPattern 的原点锚定/不缩放/独立 transform。无新增符号/公共头，头
  快照增加宏。
- 组合模式（B-591）：`PaintBlend`/`LayerBlend` 追加 destination-over、
  destination-out、source-atop、xor（4..7）；Paint flags bit 6 是 blend
  高位，C++ `c_flags()` 编码、`to_internal_paint` 解码；C++ `xor` 因关键字
  冲突叫 `xor_mode`。只实现单个图元 quad 内、源 alpha 为 0 时保留目标的
  固定管线模式；source-in/out、destination-in/atop、copy 等会清理源外目标，
  不能用逐图元固定混合正确表达，留待全画布层/状态化合成（B-595 已把
  这五种加入 Layer）。研究口径：Canvas Composite/Porter-Duff 公式与
  Impeller 的预乘颜色内建 blend 说明（链接见 `docs/history/CANVAS-ROADMAP.md` §5）。
- 文本装饰（B-592）：`libliui_text_style.flags` 增加
  `STRIKETHROUGH`/`OVERLINE`，C++ `TextStyle` 增加同名 bool；
  `Painter::text_decorations` 统一绘制 underline/strikethrough/overline，
  legacy draw_text 与 Text-runs 共用；装饰只影响绘制，不改变测量/命中/
  选区/光标。B-592 初始使用近似度量；B-598 改为优先取 glyph 字体的
  underline_position/thickness、HarfBuzz strikeout offset/size 与字体 ascender，
  无度量时才回退（underline=descent*0.45、strike=size*6/21、overline=ascent）。
  研究口径见 CSS Text Decoration、Android Skia 常量与 FreeType/HarfBuzz 文档
  （ROADMAP §5）。无新增符号或公共头，头快照新增两个 flag 宏。
- Text outline Path（B-593）：新增 `libliui_core_text_outline` 与 C++
  `Text::outline`；复用现有 layout/shaping/fonts，通过 FreeType
  `FT_Outline_Decompose` 取 glyph 轮廓并转为 path-local y-down；成功时替换
  out_path（non-zero 填充规则），失败时保持原路径；只包含矢量 glyph，
  颜色/位图字形返回 UNSUPPORTED，装饰/阴影不包含。新增 1 个 C 符号，
  C 头数量不变；参考 FreeType outline 文档（ROADMAP §5）。
- 文本布局缓存（B-594）：`text_layout.cpp` 内部维护线程局部 16 项
  BuiltLayout LRU；键包含 Fonts 实例 ID、完整文本、所有 run 样式/装饰/tag、
  fallback 与 max_width。不能按 Painter 地址缓存：窗口每帧重建 Painter，
  但 Fonts 持久；布局只存 glyph 身份/位置，不存 atlas UV。改变文本/样式/
  宽度或换 Fonts 会 miss；运行时修改字体回退配置必须更换 Fonts 实例。
  调研口径：Skia ParagraphCache 随字体环境重置、JDK-8398570 漏键问题、
  ADR 0143 的布局/字形缓存边界（ROADMAP §5）。无公共头/符号变化。
- 全画布 Porter-Duff（B-595）：`LayerBlend` 追加 source-in/source-out、
  destination-in/destination-atop、copy（8..12）；Renderer 用固定 Vulkan
  blend factor 实现，Layer 合成图元以 `info[2]` bit 13 表示 blend 高位；
  当时 Paint 仍只支持 0..7（B-596 已补上 Paint 侧）；Layer 的这五种模式
  只在层合成区域生效；需要 Canvas 级语义时使用 full-content Layer。
  `layer_set_blend` 接受 0..12；新增 enum 值、更新 C 头快照，无新增符号。
  研究口径：W3C Compositing/Porter-Duff、Java AlphaComposite 系数与 Vulkan
  blend factor（ROADMAP §5）。
- Paint 全量 Porter-Duff（B-596）：`PaintBlend` 追加 source-in/source-out、
  destination-in/destination-atop、copy（8..12）；`paint.flags` bit 7 为第二
  blend 高位（`LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2`），C++ `c_flags()` 编码、
  `to_internal_paint` 解码 4 位并拒绝 >12。无 material 的 fill/stroke 在
  8..12 时创建临时 full-canvas Layer 完成后合成；0..7 保持逐图元快路径。
  材质/filter 路径复用 Layer blend。新增 C enum/宏值、更新头快照，无新增符号。
- Image Paint 按轴 tile（B-597）：`paint.flags` bit 8/9 为
  `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X/Y`，C++ `Paint::image_tile_x/y` 与
  `set_image_tile_x/y()`；tile 轴按 Image wrap 采样，未选择轴裁剪且外侧透明。
  旧 `IMAGE_TILE` 仍是两轴 tile；B-764 的 `PATTERN` 模式另行提供 CanvasPattern
  的隐式原点锚定/独立 transform。参考 WHATWG createPattern 与 Chromium
  ImagePattern 的透明非重复像素（ROADMAP §5）。无新增符号，头快照增加两个宏。
- Text 装饰字体度量（B-598）：`Painter::text_decorations` 接收 layout 的
  glyph face；underline 用 FreeType `underline_position/thickness`，
  strikethrough 用 HarfBuzz `STRIKEOUT_OFFSET/SIZE`，overline 用字体
  ascender；无度量时回退 B-592 公式。无公共 ABI/头变化；参考 FreeType
  FT_FaceRec 与 HarfBuzz OT metrics（ROADMAP §5）。
- LLM-native 语言层（B-599）：首批落地 `scripts/lap` 本地 LAP 客户端
  （`probe`/`call`，真实 UI preview 验证）、`llms.txt`、
  `docs/LLM-NATIVE.md`、`docs/LLM-LEXICON.md`、`docs/LLM-RECIPES.md`；
  LAP 仍是唯一观察/操作协议；可执行 recipe 示例
  `examples/llm-recipes/main.cpp` 与 `core.lap_recipe` 已落地；可选 debug
  sidecar 已落为 `scripts/lap debug`；持久入口
  `run/session/capture/stop` 由 B-602 补充。无新增核心 ABI；`core.lap_client`
  用真实应用验证客户端。
- **应用事件源公开 API（2026-12-27，B-823）**：`application.h/.hpp` 新增
  `libliui_core_application_watch_fd`、`libliui_core_application_add_timer`
  （一次性/周期，纳秒，超过 INT64_MAX 拒绝）与
  `libliui_core_event_source_cancel`，C++ 侧为 `EventFlag` 与 RAII `EventSource`
  （`Application::watch_fd` / `add_timer`）。回调只在事件循环线程执行，可在回调内取消；
  每应用每 fd 仅一个 watcher（重复返回 INVALID_STATE）；cancel 后句柄失效，一次性
  定时器触发后句柄仍有效但不再回调直到 cancel，`run()` 返回后不能新建但可取消，
  应用销毁自动清理。内部 `Loop` 增 `has_watch`/`add_watch`（旧 `watch` 语义不变）；
  ABI 符号 +3、头快照与 LLM-API-INDEX 已同步。定向测试 `core.cpp_application` /
  `core.c_abi` / `core.abi_*` / `core.llm_api_index` 通过（未跑全量）。
- **本地持久 PTY 会话（2026-12-27，B-824）**：`libliui_unix` 新增
  `libliui_unix_pty_session_*`（start/destroy/fd/pid/resize/signal/reap）与 C++
  `native::PtySession` / `PtySessionOptions` / `PtyExit`。start 接受 program/argv/cwd/envp/rows/cols；
  envp 为 execve 语义（NULL 继承，非 NULL 完全替换）；默认 $SHELL→/bin/sh；argv 非 NULL 时
  以 argv[0] 为程序。子进程 setsid/TIOCSCTTY、清空信号屏蔽并把信号复位默认、关闭 master 与
  多余 fd，并通过同步管道确认初始化完成后 start 才返回。master fd 非阻塞、无超时无捕获，可挂到
  `libliui_core_application_watch_fd`；reap 为 WNOHANG 可重复（缓存结果，ECHILD 等返回 PLATFORM）；
  destroy 关闭 master、SIGTERM 等 50ms 后 SIGKILL 并回收；resize 1..500 调 TIOCSWINSZ；
  signal 发给子进程组。ABI 符号 +7、头快照与 LLM-API-INDEX 同步；定向测试 `unix.shell`、
  `unix.abi_symbols`、`unix.abi_headers`、`core.llm_api_index` 通过（未跑全量）。
- **固定网格文本（2026-12-27，B-825）**：`core/canvas.h` 新增
  `libliui_core_text_cell` 与 `libliui_core_canvas_draw_text_cells`，C++
  `core::TextCell` / `draw_text_cells`（text_layout.hpp）。cell 按 (column,row,span)
  定位，簇在 span 内水平居中、在 cell_height 内垂直居中（用字体 ascent/descent 与
  style.line_height 计算基线），underline/strikethrough/overline 覆盖整个 span；
  复用现有 shaping/atlas、Canvas 变换（legacy 变换经既有材质包装）、clip/alpha/图层；
  不缩放字形，宽字符由调用方给 span 2；度量继续用 `measure_text` / `text_metrics`；
  过程绘制 box-drawing/block 字符尚未实现。新增 1 个 core C 符号（186），头快照与
  LLM-API-INDEX 同步；测试 `core.cpp_application`（校验/调用）、
  `core.canvas_core_offscreen`（真实 Wayland 会话像素：字形落格、下划线跨 span）、
  ABI 符号/头/库存/索引通过；未跑全量。
- **过程绘制框线/块字符（2026-12-27，B-826）**：`src/core/detail/ui/cell_glyphs.hpp`
  （header-only 内部）给 `draw_text_cells` 增加几何绘制：U+2500–U+257F 中 80 个
  light/heavy 单线字符（臂权重表，使用 Unicode 名称校验）与 U+2580–U+259F 全部
  32 个块元素（分数块、方块、象限；阴影用颜色 alpha 0.25/0.5/0.75）；双线、虚线、
  圆弧和对角线仍回退给字体 shaping。框线厚度按 cell 高度与设备 scale 取整，交叉处
  用中心补丁衔接；无公共 ABI 变化；离屏像素测试验证蓝色框线跨 cell、黄色块元素
  落格，`core.cpp_application` 与 `core.canvas_core_offscreen` 通过（未跑全量）。
- **固定网格文本表面投影（2026-12-27，B-827）**：`libliui_agency` 新增
  `include/libliui/agency/text_surface.h` + `src/agency/text_surface.cpp`
  （`libliui_agency_text_surface_measure/_project/_offset/_position`）。输入是可见窗口的
  cell 簇（UTF-8、零起始列、跨列数）与窗口几何；输出 terminal 节点的 value（`\n`
  连接行）、逐码点 `text.rects`、caret/anchor（UTF-8 字节偏移，必须在码点边界）、
  角色/标志/动作；`_offset` 与 `_position` 做 cell ↔ 字节偏移互转（宽字符尾列、
  组合/emoji 簇共享矩形，换行/末尾 span 0）。空簇按 span 列空格；超过 16 MiB /
  4,194,304 码点 / 列 1,048,575 拒绝。无变化时重复 `world_set_node` 不产事件（World
  既有语义）。`terminal` 角色已贯通 `libliui_ui_a11y_role`（尾部追加
  `LIBLIUI_UI_A11Y_ROLE_TERMINAL`）、内部 `AccessibleRole::terminal`、AT-SPI role 60
  与 `agency/atspi.cpp` 的 `map_role`。新增 4 个 agency C 符号（59）、agency 头快照、
  ui 头快照（tests/ui）与 LLM-API-INDEX 同步；定向测试 `agency.text_surface`
  （宽/组合/emoji、offset/position、滚动、重复发布、非法输入）、`agency.atspi_api`、
  `agency.atspi`（fixture 用投影生成 Terminal，真实 AT-SPI 验证 terminal 角色、
  字符矩形、caret/选区与文本）、ABI 符号/头、`ui.accessibility`、
  `ui_agency.projection`、`ui.control_accessibility`、`core.xun_accessibility` 通过
  （未跑全量）。
- **主动公告与合并窗口（2026-12-27，B-828）**：`libliui_ui_a11y_announce`
  发出 AT-SPI `org.a11y.atspi.Event.Object` 的 `Announcement` 信号（签名
  `siiva{sv}`：首参 `"announcement"`，detail1=1/2 politeness，variant=消息）；
  `libliui_ui_a11y_desc` 尾部追加 `announce_window_ms`（0/缺省=100，最大 60000，
  旧 struct_size 仍合法）。polite 公告在桥内按目标对象 path 在固定窗口合并
  （last wins，窗口到期只发一次，sd-event 定时器驱动，不依赖应用帧）；assertive
  立即。消息要求非空合法 UTF-8 ≤4096 字节；bridge 未 start 返回 INVALID_STATE，
  未知节点 id INVALID_ARGUMENT，node_id 0 为应用根。`stop()`/create 失败清理
  待发公告。World 侧 `libliui_agency_atspi_announce(adapter, world_node_id, ...)`
  把节点 id 映射到数字 AT id（空/NULL=根，不在快照 INVALID_ARGUMENT）；宿主侧
  `libliui_agency_host_announce` 转发给拥有的适配器（无适配器 INVALID_STATE）。
  公告不改变 World、World seq 或 LAP 事件；只做呈现。新增 ui/agency_atspi/
  agency_host 各 1 个 C 符号，ui/agency/agency_host 头快照与 LLM-API-INDEX 同步。
  定向测试：`ui.a11y_announce_api`（参数/UTF-8/长度/窗口/旧描述符）、
  `agency.atspi_api`（适配器公告参数与未启动状态）、`agency.atspi`（真实
  AT-SPI：Terminal 节点触发 50 条 polite + 1 条 assertive，只收到 2 条
  Announcement：`immediate`(2) 与 `chunk-49`(1)；Python 事件监听需泵
  GLib.MainContext）、`agency_host.c_abi`、ABI 符号/头、`ui.accessibility`、
  `core.llm_api_index` 通过（未跑全量）。
- **合成器背景模糊（2026-12-27，B-829）**：绑定 staging
  `ext-background-effect-v1`（`Display::background_effect`，capabilities 监听存
  flags 与能力序号；`on_background_effect_changed` 在 flags 变化时通知，应用层
  `refresh_background_blur_windows` 让“已请求模糊且透明”的就绪窗口重绘）。
  窗口内部 `wl::Window::set_background_blur(bool)` 存**有效请求**（core 侧传
  `background_blur && transparent`）；`background_blur_active()` 只在请求有效且
  compositor 有 blur capability 时为真。effect 对象懒创建、析构时 destroy；
  `prepare_present()` 调 `update_background_blur()`：区域为窗口内容
  `(margin_, margin_, width_, height_)`（surface-local 逻辑坐标，排除 CSD 阴影
  边距），只在 `[!applied || 能力序号变化 || 几何变化]` 时 `set_blur_region`；失效
  时发 null；`set_blur_region` 是双缓冲状态，由 Vulkan WSI 的 present/commit 生效。
  公开 API：`libliui_core_window_set_background_blur`（不支持也返回 OK，静默退化；
  事件循环线程/窗口就绪校验）与 `libliui_core_window_background_blur_active`
  （null/非 owner/未就绪 false），C++ `Window::set_background_blur` /
  `background_blur_active`；`libliui_core_window.background_blur` 默认 false，
  `set_transparent` 与 `set_background_blur` 互相把有效值同步给 native；不透明时
  不请求模糊。协议 XML 已加入 `add_wayland_protocols` 与 `protocols.hpp`。
  区域目前只支持整个内容矩形（无圆角/自定义区域）；toplevel 与 popup 表面临时都
  可用（按窗口内容）。新增 2 个 core C 符号（188），core 头快照与 LLM-API-INDEX
  已同步。定向测试 `core.background_blur_wayland`
  （tests/core/test_background_blur.cpp，`WAYLAND_DISPLAY=wayland-1`）：本机 KWin
  实测协议存在且 blur capability 可用；校验不透明不激活、透明后激活、关闭/重开、
  resize/maximize/restore 保持、再次不透明自动清除与 null 参数；`--hold-ms N`
  可保持透明+模糊窗口供人工核对。WAYLAND_DEBUG 确认 `get_background_effect` 与
  带 `(24,24,width,height)` 的 `set_blur_region`；用 spectacle 截屏（Konsole 密集
  文本为背景）确认窗口区域内的背景文字被明显模糊。能力运行时变化的重绘回调只按
  代码路径实现，未用合成器开关实际演练；未跑全量测试。
- **文字装饰多风格与合成粗斜体（2026-12-27，B-830）**：`canvas.h` 新增
  `libliui_text_underline_style`（single=1/double=2/curly=3/dotted=4/dashed=5，
  SGR 4:1–4:5）并在 `libliui_text_style` 尾部追加 `underline_style`（0=默认单线；
  旧 struct_size 仍合法；>5 拒绝）。`public_style.hpp` 增 has/underline_style 访问，
  `ui::TextStyle` 增 `TextUnderlineStyle`（位于 decoration_thickness 后）；
  `canvas.cpp make_text_style` 与 `text_layout.cpp make_style` 都映射该字段；
  draw_text_runs 的绘制分组在 decoration_thickness 变化外也按下划线样式断开；
  C++ `core::TextStyle::underline_style` 同步。`Painter::text_decorations`：单线
  原样；双线两条（间隔 2×厚度）；波浪用 `Painter::wave`（振幅 max(厚度,0.06×字号)、
  波长 max(6×厚度,0.35×字号)，filled=宽度、color=rest=装饰色）；点线圆点半径
  厚度/2、步长 厚度+max(1,1.5×厚度)；虚线 dash=max(4,4×厚度)、gap=max(2,2×厚度)；
  strikethrough/overline 仍单实线；装饰仍 draw-only。
  合成粗斜：`Fonts::open()` 从 FreeType style flags 与 OS/2 usWeightClass 填
  `Face::style_italic/style_weight`（无 OS/2 时 style bold→700，否则 400）；
  `Fonts::synthetic_style(face, features)` 返回合成位（synthetic_italic=1：
  请求 italic 且真实面非斜体；synthetic_bold=2：请求 semibold 且字重<600；medium
  不合成；不可见开关）。内部 `text/synthetic.hpp` 提供 12° 剪切（0.2126）；
  Atlas::glyph_q/glyph_shadow/rasterize_glyph 接受 synthetic，缓存键在 bit40–41
  存放合成位，颜色/bitmap 面强制 synthetic=0；栅格化先剪切、再
  `FT_GlyphSlot_Embolden`（`FT_SYNTHESIS_H`）、最后 subpixel 平移；阴影缓存键
  增 synthetic 字段。Painter::glyphs 每字形调 synthetic_style 并传 glyph_q /
  glyph_shadow。文本轮廓路径 `load_outline_glyph` 同步剪切并用
  `FT_Outline_Embolden(upem/24)`（unscaled font units）；outline 支持性/追加调用
  带 group.shape_style.features。真实字面（JetBrains Mono Italic/SemiBold）不受
  影响；Noto Sans Mono CJK SC 无斜体→合成斜体；颜色字形不合成。shaping/布局/
  命中/选区/光标不变。未加入 OpenType 特性选择（ligature/zero）；xun 的样式覆盖
  没有 underline_style 字段。no new C 符号；core 头快照与 LLM-API-INDEX 已同步，
  CANVAS-CONTRACT/FONTS/LLM-LEXICON 已更新。定向测试 `core.cpp_application`
  （test_text_layout：样式值/旧尺寸、JetBrains 真实 italic/semibold 无合成、
  CJK fallback 合成 italic、regular 面 semibold 合成 bold）与
  `core.canvas_core_offscreen`（空簇固定格分别画 5 种下划线并量测单线单带/
  双线双带/波浪连续且纵向变化/点线短 run/虚线长 run；face override 到 regular
  后验证合成粗体墨量 +≥10%、合成斜体 centroid 右移 >1px）通过；另用临时 PPM
  样张人工核对 SGR 4:1–4:5 与 CJK 合成样例（临时转储代码已移除，未提交）；
  未跑全量测试。

### 2026-12-27：AT-SPI 只读 terminal 接受文本滚动（G10 跟进）

- `AtspiBridge` 的 `ScrollSubstringTo` / `ScrollSubstringToPoint` 原先只允许
  `text_field`/`text_area`，只读 `terminal` 文本表面的 AT-SPI 滚动请求会被拒绝；
  现已允许 `terminal`，仍然只在 World 节点显式声明 `scroll` 动作时才路由到
  World `scroll`（参数保持 `start/end/type/to_point/x/y` 的 UTF-8 字节偏移语义，
  由桥从 AT-SPI 字符偏移换算）。Text 选区/光标写入仍要求 `editable`，只读终端
  不通过 AT-SPI 编辑。
- 定向测试：`agency.atspi` fixture 的 terminal 增加 `scroll` 动作（`focus`,
  `announce`, `scroll`），Python 测试调用 `scroll_substring_to(BOTTOM_EDGE)`
  并等待 fixture 的 terminal description 变成 `scrolled terminal`；`ctest -R
  '^agency\.atspi$'` 通过。无公共头/ABI 变化。

### 2026-12-27：World 动作参数自描述（action_details）

- 让未训练过的 Agent 也能发现自定义 World 动作的参数约定：
  `libliui_agency_node_desc` 尾部追加 `action_details` / `action_detail_count`，
  新结构 `libliui_agency_action_desc`（`struct_size`/`name`/`description`/
  `arguments_json`/`example_json`），与命令描述同构。`name` 必须匹配节点已声明
  `actions` 且每个动作至多一条；`arguments_json` 必须为 JSON 对象（空或 null
  视为 `{}`）；`example_json` 可选；旧 `struct_size` 止于 `text_rect_count`
  时忽略新字段（不读取调用方内存）。
- World `Node` 增加 `ActionDetail` 列表；节点 JSON 快照在 `actions` 后输出
  `action_details`（`name`/`description`/`arguments`/`example`；空 description
  与 null example 省略），JSON 导入路径读取同等字段。`ui_agency` 与
  `canvas_agency` 投影不自动填该字段，由应用发布节点时提供。
- 已用 `tests/core/abi_header_snapshot.py --root . --clang clang --surface agency
  --write tests/core/expected_agency_abi_headers.txt` 同步头快照；没有新增 C
  符号，`core.llm_api_index` 与 `core.abi_inventory` 检查通过。
- 定向测试（未跑全量）：`core.agency_world`（World/Protocol 层快照带
  action_details、相同节点不 bump seq、无 details 时省略）、`agency.c_abi`
  （C 描述符解析成功、未知 action 名与非法 arguments_json 返回
  INVALID_ARGUMENT、旧 struct_size 忽略新字段）、`agency.text_surface`、
  `agency.abi_headers`、`agency.abi_symbols`、`core.llm_api_index`、
  `core.abi_inventory` 共 7 项通过。
- 下一步：litty 为 `scroll` / `set_text_selection` 填 schema 并用真实 LAP 验证。

### 2026-12-28：宿主 focus 注入钩子（支撑终端焦点上报的端到端测试）

- 新增 `libliui_core_window_inject_focus(libliui_core_window *, bool focused)` 与 C++
  `Window::inject_focus`：走与真实合成器焦点事件相同的 `callbacks.focus` 路径
  （不移动合成器键盘焦点），之后 `schedule_after_input`；`window == nullptr` 返回
  `INVALID_ARGUMENT`，`window->app == nullptr` 返回 `INVALID_STATE`。与
  `inject_key`/`inject_pointer` 同属主机级注入钩子，供 LAP 与应用测试使用。
- 目的：LAP `input.inject` 可合成焦点变化，端到端验证应用对 DEC 1004 的
  `CSI I`/`CSI O` 焦点上报（litty 接入）。
- 已同步 `tests/core/expected_core_abi.txt`（新增符号）、
  `tests/core/expected_core_abi_headers.txt`（`abi_header_snapshot.py --surface core
  --write`）与 `docs/LLM-API-INDEX.md`（`check_llm_api_index.py --write`）；
  定向测试 `core.abi_symbols` / `core.abi_headers` / `core.llm_api_index` /
  `core.abi_inventory` 通过（未跑全量）。

### 2026-12-28：host-only 节点变更后快照缓存失效（AT-SPI 可见性）

- `World::set_node`/`remove_node` 修改 host-only 节点时不发射事件、不 bump `seq_`，
  而快照缓存（`snapshot_cache_valid_`/`snapshot_dump_valid_`）依赖 `seq_` 判断重建，
  导致宿主/AT-SPI 快照在首次缓存后看不到后续加入或移除的 host-only 节点。
  现于 set_node（新增与更新）和 remove_node 无条件失效两个缓存。
- 回归（`core.agency_world`）：预热快照 → 加入 host-only 节点 → 宿主快照可见、
  seq 不变、Agent 快照仍隐藏 → 移除后宿主快照消失。定向测试
  `core.agency_world`/`agency.c_abi`/`agency.atspi`/ABI 快照 4 项/`core.llm_api_index`
  共 7 项通过（未跑全量）。
- 应用侧现象：litty 的 host-only `litty.consent` 审批对话节点在 hello 审批后加入时
  AT-SPI 看不到；修复后 AT-SPI 树出现 `Agent access request` dialog 与 allow/deny 动作。

### 2026-12-28：sd-event 定时器默认 250ms 松弛（性能修复）

- `Loop::at` 调用 `sd_event_add_time(..., accuracy=0)`；accuracy=0 选择 sd-event 的默认
  定时器松弛（实测 250ms），导致 16ms 的 World tick/输入轮询实际约 250ms 一次：
  LAP round-trip 250ms、hello 500ms、`lap capture` 慢，空闲 CPU 反因 4Hz 唤醒而低。
- 修复：传 `kTimerAccuracyUs = 1000`（1ms）；`core.cpp_application` 增加回归（3 个 1ms
  周期定时实际 <150ms，旧值约 750ms）。无公共头/ABI 变化。
- 验证：libliui `core.cpp_application` / `core.abi_headers` / `core.abi_symbols` 通过；
  litty 端 `terminal.status` 往返 250ms → 17ms、hello 500ms → ~48ms；配合 litty 的
  64ms/16ms 双定时器后空闲 CPU：无 LAP 0.17%、有 LAP 无客户端 0.25–0.5%、有连接 ~1.3–1.7%。
- 遗留：`agency_host_tick` 的 AT-SPI sync 每 tick 约 0.13ms；有连接时 16ms 快 tick
  的空闲 CPU 约 1.3–1.7%（单核），后续可在 World 未变化时跳过 sync 或事件驱动。

### 2026-12-28：背景模糊圆角区域（blur radius）

- 新增 `libliui_core_window_set_background_blur_radius(window, float radius)` 与 C++
  `Window::set_background_blur_radius`：0 = 整内容矩形；>0 时 `wl::Window` 用
  `2*r+1` 个水平矩形近似圆角内容区域（上下各 r 条 1px 条带、中间整宽矩形；条带左右
  inset 按圆方程每行取整），半径在构建时 clamp 到 `min(w,h)/2`；半径变化纳入
  模糊区域重建判断，关闭模糊时 applied 半径归零。radius 只影响 blur region，不改变
  窗口圆角形状（圆角仍由应用绘制）。空窗口/负数/NaN 返回 `INVALID_ARGUMENT`；
  radius 上限在核心层 clamp 4096。
- ABI：新 C 符号 `libliui_core_window_set_background_blur_radius`；已更新
  `expected_core_abi.txt`、`expected_core_abi_headers.txt` 与 `docs/LLM-API-INDEX.md`。
- 测试：`core.background_blur_wayland` 扩展（null/负数/NaN 拒绝；radius=12 在 resize
  后 applied=12；radius=0 后 applied=0；无模糊能力时 applied=0）；连同
  `core.abi_headers`/`core.abi_symbols`/`core.llm_api_index`/`core.abi_inventory` 通过
  （未跑全量）。
- 应用侧：litty 每帧按 `window_corner_radius()`（透明+模糊激活且非最大化/平铺/全屏时
  12px，否则 0）设置 radius；WAYLAND_DEBUG 可见 25 个 `wl_region.add` 矩形随
  `set_blur_region` 发出（上下圆角条带 + 中间整宽），窗口帧圆角 alpha 仍为 0。

### 2026-12-28：G6 系统 color-scheme（读取、监听、公开 API）

- 内部 `system::Appearance` 增加 `color_scheme`（0 无偏好 / 1 暗 / 2 亮，未知值归一化为 0）；
  `read_appearance()` 同时读取 `color-scheme`，仅当三个键都不可用时返回 nullopt；
  `AppearanceWatcher` 处理 `SettingChanged` 的 `color-scheme`（reduced-motion/contrast 行为不变）。
- 公开 API（`include/libliui/core/application.h`）：新增枚举 `libliui_core_color_scheme`、
  回调 `libliui_core_color_scheme_fn`、`libliui_core_color_scheme_read(uint32_t *)` 与
  `libliui_core_application_watch_color_scheme(app, fn, ud, &source)`。读取阻塞（独立 user bus，
  1s 超时，不要求 Application）；监听挂在 Application 的 Loop 上，回调只在 color-scheme 值
  变化时触发（reduced-motion/contrast 变化不触发），返回 `libliui_core_event_source`，
  用 `libliui_core_event_source_cancel` 取消或以 application destroy 释放。库不把值映射到主题。
  C++ 封装：`Application::read_color_scheme()` / `Application::watch_color_scheme(...)`。
- 生命周期：外观 event source 通过 `Loop::defer` 延后销毁；在 watcher 回调内取消时不能立刻
  析构 `AppearanceWatcher`（其 sd-bus 回调栈仍在运行），待 `deliver_color_scheme` 返回后
  deferred 任务再 erase source。Application 析构时由 `event_sources.clear()` 释放 watcher。
- ABI：新增 `libliui_core_color_scheme_read`、`libliui_core_application_watch_color_scheme`
  两个 C 符号；已更新 `expected_core_abi.txt`、`expected_core_abi_headers.txt` 与
  `docs/LLM-API-INDEX.md`（32 个共享库、804 个 C 符号、252 个头）。`docs/PLATFORMS.md` 同步。
- 测试：新 `core.color_scheme_api` 与 `core.color_scheme_portal`（`dbus-run-session` + 假
  `org.freedesktop.portal.Settings` 服务）：内部测试走 ReadOne 路径并覆盖三键变化；公开 API
  测试在 ReadOne 关闭时走旧 `Read`（嵌套 variant）回退，且 reduced-motion/contrast 变化不触发
  color-scheme 回调；第三场景在回调内取消 source 后继续发变化不崩溃。真实 KDE portal 读取到
  color-scheme=2（未切换系统主题，避免影响作者桌面）。定向 ctest：`core.system_appearance`、
  `core.color_scheme_api`、`core.color_scheme_portal`、`core.abi_symbols`、`core.abi_headers`、
  `core.abi_inventory`、`core.llm_api_index`、`core.c_abi`、`core.cpp_application` 共 9 项通过
  （未跑全量）。litty 尚未接入（下一步用 color-scheme 在内置 Light/Dark 间选择）。

### 2026-12-28：有界事件日志与回放基线（G11 高频发布控制）

- 问题：`World::events_` 无界增长；终端每帧 `node.changed` 都带完整节点快照
  （约 4–5 KiB），持续输出时事件历史随运行时间累积，RSS 长跑会无界增长。
- 实现：事件日志改为 `std::deque<Event>` 且有界（`kEventJournalBytes = 8 MiB`
  序列化预算、`kEventJournalCount = 32768` 条）；每条 Event 记录近似序列化
  `bytes`。裁剪时把最旧事件折叠进 `JournalReplay journal_base_`（公共节点、
  命令与 time；host-only 节点不入日志），`snapshot_at` 从基线开始只回放保留
  事件；`oldest_event_seq()` 返回最旧保留事件序号（空日志为 `seq()+1`）。
  `apply_journal_event` 同时用于裁剪与 `snapshot_at`，避免两套回放语义。
- LAP：`observe.subscribe` 落后于日志边界时，`take_notifications()` 先发
  `type:"events.dropped"` 的 `observe.event`（seq = oldest-1，changes 含
  from_seq/to_seq），再发保留事件；`time.control replay` 结果新增 `truncated`、
  `oldest_seq`（始终返回，`truncated` 表示 from_seq 早于最旧保留事件）。
  `docs/AGENCY-PROTOCOL.md` 已记录；无公共 C ABI 变化。
- 测试：`core.agency_world` 新增有界日志场景（8 KiB 值重复更新触发裁剪；
  replay 起于 oldest、`truncated=true`、基线重建的历史值正确、最新事件快照
  与 live 一致；订阅收到 events.dropped 且随后为保留事件）。临时内存回归
  `/tmp/libliui-probe/journal_mem`（C ABI）：30,000 次 8 KiB 节点更新，RSS 在
  约 6,000 次后稳定约 14.4 MiB（seq=30002），不再随事件数增长。
- 依赖：`Event` 增加 `bytes`，`world.events()` 返回 `const std::deque<Event>&`；
  内部接口变化已同步 `protocol.cpp`/`world.cpp`。
