# Agent 公开契约验收

> 状态：v0（2026-12-17）。目标是验证：只读公开头文件和公开文档，不依赖 `src/`
> 内部头文件，也能生成并运行一个较复杂的 Canvas/UI 程序，并从真实窗口帧
> 验证结果。

> **LLM 入口：** 设计原则、稳定词表与可执行 recipe 索引见
> [`LLM-NATIVE.md`](LLM-NATIVE.md)、[`LLM-LEXICON.md`](LLM-LEXICON.md)、
> [`LLM-RECIPES.md`](LLM-RECIPES.md)；本地 LAP 客户端是
> [`scripts/lap`](../scripts/lap)。先读 `describe`，再观察和操作。

## 验收程序

- 源码：`examples/canvas-acceptance/main.cpp`
- 入口：`build/libliui_agent_canvas_acceptance`
- CTest：`acceptance.canvas_public`
- 只使用公开头文件：
  - Canvas：Application / Window / Canvas / Path / Paint / Layer / Image / Text /
    Material / 公开窗口帧捕获；
  - UI：Theme、快捷 Button / Label / Card / Toggle / Checkbox。
- 场景内容包括：
  - 主题背景与快速 UI 元素；
  - 曲线 Path + 线性渐变 Paint + styled stroke；
  - 通过公开 Image 对象和 Image Paint 绘制纹理；
  - 自制 SPIR-V fragment shader 的自定义 Material，作为 Layer filter；
  - Material Paint（带额外 Image 纹理槽）；
  - 自定义 4 顶点 Material + vertex/fragment 共享 UBO 的水平镜像；
  - Canvas save/translate/rotate/restore 状态变换；
  - Text 对象布局与绘制；
  - Paint additive blend、Paint blur filter、Layer additive blend、Path clip；
  - 用 `Window::capture_next` 捕获真实窗口帧，扫描非黑、暖色和冷色像素，并按
    逻辑坐标在真实捕获缩放后断言 additive/blur/layer/clip 区域像素。
- 着色器接口按 Material 公共契约编写，由构建期 `glslc` 编译；验收程序不包含
  内部 renderer/Painter 头文件。

## 运行

```sh
WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/1000 \
  build/libliui_agent_canvas_acceptance --require-wayland \
  --output /tmp/libliui-canvas-acceptance.ppm
```

`--output` 可选，输出 PPM 供人工查看。没有 Wayland 时普通 CTest 运行会输出
SKIP 并成功退出；带 `--require-wayland` 则失败。

### 外部 Agent 控制

验收程序支持：

```sh
build/libliui_agent_canvas_acceptance --require-wayland \
  --agency /tmp/canvas-acceptance.sock --output /tmp/canvas.ppm
```

World 暴露节点 `acceptance.paint_blur`（slider，numeric 0..16）。外部 Agent
连接后执行 `set_value`，action handler 更新场景 Paint blur 半径并调用
`Window::capture_next`，随后程序退出并输出 PPM。程序同时通过
`libliui_canvas_agency` 发布 `acceptance:canvas*` 状态节点和
`acceptance:object:blur` 语义对象；外部 Agent 可在同一快照中观察 Canvas 尺寸、
transform、alpha、层/裁切深度与对象 bounds，并通过对象声明的 `set_value`
action 控制 Paint blur（宿主经 `libliui_canvas_agency_dispatch_action_args`
回写后触发捕获）。CTest `acceptance.canvas_agency` 使用真实 UDS Agent 验证这一
链路；`--atspi` 模式把同一 World 投影到 AT-SPI，CTest `acceptance.canvas_atspi`
用真实 AT-SPI 客户端读取语义对象的 slider 范围/值，并经 Value 写回触发对象
`set_value` action 与宿主捕获；无 Wayland/AT-SPI 总线时 SKIP。

## Agency render 端到端样例

`examples/agency-window-render/main.cpp` 是第二类验收：只依赖公开 Core/UI/Agency
头文件，创建一个真实窗口并请求捕获下一帧，把捕获帧经
`libliui_agency_world_set_render_handler` 暴露给 Agency，然后通过
`render.snapshot` 取回并核对同一个 base64 BGRA8 数据。

```sh
WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/1000   build/libliui_agency_window_render_demo --require-wayland
```

CTest：`acceptance.agency_render`。无 Wayland 时普通运行会 SKIP。这个样例
验证的是协议/编码/宿主投影；它使用 `bgra8` base64，不包含内置 PNG 编码。

## Fresh-Agent 验收记录（2026-12-19）

一次受控外部 Agent 验收已完成：

- 新 Agent 只读到 `PRINCIPLES`、`CANVAS-CONTRACT`、`AGENT-ACCEPTANCE`、
  `API-STYLE`、公开头和一份最小构建脚本，没有读取 `src/`、既有示例、测试
  或 git 历史；
- 独立写出约 1100 行的程序，只使用公开头文件；
- 在真实 Wayland 窗口运行并捕获 1440×960 帧，21/21 项场景与像素检查通过：
  Path 的 move/line/quad/cubic、填充与 styled stroke、纯色/线性/径向
  Paint、Image（原始像素创建）、多 run Text、Path clip、变换栈、离屏 Layer
  （alpha=0.86 + screen blend）以及自定义 Material filter；
- 结果行：`FRESH_SCENE_RESULT ok=1 passed=21/21 ... material=used`；
- 报告确认 Material 的 `location=0`/std430 push_constant 约定当时没有在
  公开文档中逐字出现，Agent 用了常见 Vulkan 惯例推断；现已由
  [`CANVAS-USAGE.md`](CANVAS-USAGE.md) 补齐最小公开说明。

这证明“只读公开头/文档的 Agent 可以独立组合出一个受控复杂 Canvas 场景”，
但仍不能替代任意新 Agent、任意程序的长期验收；完整验收方法和公开材料缺口
见 [`CANVAS-USAGE.md`](CANVAS-USAGE.md)。生成的验收程序保留在临时验收
目录，没有作为产品示例提交，以免把一次 Agent 运行误当核心 API。

## LLM-native 隔离验收记录（2026-12-19）

在景（Jing）的 RPC 模式下，用 bubblewrap 隔离出一份公开材料切片，验证
“自然语言 → 程序 → LAP 观察 → 自纠错”的一条真实路径：

- Agent 使用景的本地 Agent；独立状态目录和独立 `/work`，没有 git 历史、
  `AGENTS.md`、内部源码、测试或内部决策记录。可读材料只有 `llms.txt`、
  LLM 语言层文档、Canvas/Agency 公开文档、公开头文件、`scripts/lap` 和
  一个 LAP starter 脚手架；
- 自然语言任务：在 960×600 窗口中绘制自定义风格界面——三色斜向渐变、
  带阴影的圆角卡片、标题/两行正文/胶囊标签、由 8×8 像素图做 4×4 重复的
  图案区、自绘圆角“运行”按钮，并发布 card（role=panel）和 run-button
  （role=button）语义对象；
- 结果：Agent 生成 642 行 C++ 程序，构建成功，`lap probe` 成功；真实帧为
  1440×900 PNG；World 中有 `scene:object:card` 和
  `scene:object:run-button`；Agent 自己用 PIL 检查了渐变、卡片阴影、
  图案周期和文字像素；
- 自纠错：Agent 先遇到 `Text::draw` 返回 `expected<TextLayout>` 的类型不匹配、
  `frame_resources` 声明顺序和 5 个 designated-initializer 警告，读取编译器
  错误后修正并重新构建；一次 shell 工具参数错误也自行改正，最终重新运行成功；
- 明确范围：LAP host、CanvasAgency 和 render provider 接线由 starter 提供，
  所以本次验证的是“选择词/写场景/发布语义对象 + LAP 观察/自纠错”，不是
  “从零实现 LAP host”；starter 的 grant 只有 observe/render，Agent 声明了
  press action，但没有 ACT 授权/action handler，动作链未验证。

本次环境没有挂载仓库目录，也没有读取源码、测试、git 历史或内部文档；景的
账号令牌在进程启动加载后从沙箱状态目录移除。生成的程序和截图留在临时验收
目录，不作为产品示例提交。后续若要让验收覆盖“动作 → 状态变化 → 再观察”，
需要在 starter 中开放 ACT/action handler，或用 `lap call act` 驱动一个真实
可交互的应用。

## LLM-native 动作链隔离验收（2026-12-19）

第二轮 Fresh-Agent 运行前，清空景的会话状态、缓存和 `/work`，使用一份不包含
上一轮验收记录的公开材料切片，再次用 bubblewrap 隔离。任务要求把 starter
中的按钮 action 真正接通：

- grant 增加 ACT；
- 注册 World action handler，收到 run-button 的 `press` 后把状态从
  `idle` 切到 `done` 并更新节点 value/name；
- 画面同步显示状态变化（按钮文字/颜色）；
- 在同一个持久 LAP 连接中依次做 `observe.snapshot` → `act` →
  `observe.snapshot`，并捕获 before/after 两帧。

结果：

- Agent 生成 572 行 C++ 界面程序和 220 行 Python 验证脚本，构建通过；
- 同一个 `LapClient`、同一个 socket/session（`server-1`）验证：
  - capabilities 为 `observe/act/render`；
  - button `scene:object:run-button`：name `运行` → `已完成`，
    value `idle` → `done`，actions 保持 `["press"]`；
  - `act` 返回成功，World seq 从 11 走到 13；
  - 未知 action `bogus` 被 host handler 拒绝（`unsupported action: bogus`）；
  - 交互前后的节点、像素与 1440×900 PNG 均已核对，`frame_changed` 为真；
- 自纠错：Agent 先遇到 Gradient 生命周期问题（每帧局部创建导致延迟合成时已
  失效、背景全黑），改为跨帧缓存；又发现 `render.snapshot` 会先返回最近缓存帧、
  需要轮询到新帧；还修正了只采样到文字像素、未用常量警告和 shell/fish 参数
  问题后重新验证通过。

这次验证补上了上一轮缺失的动作链：`act` 确实改变了同一个 World，并能在
同一个 session 中再次观察。仍然由 starter 提供 LAP host/CanvasAgency/render
接线；本轮未覆盖 `input.inject`、`time.control`、`command` 与真实指针输入。

本轮也揭示了两个 LLM-native 入口的后续改进点：

1. `scripts/lap` 的 `probe`/`call` 是一次性进程；Agent 为保持同一 session，
   不得不用 `importlib` 加载 `scripts/lap` 并自己写验证脚本。应提供正式的
   持久会话入口，而不是让每个 Agent 重造客户端生命周期；
2. `render.snapshot` 可能返回最近一次缓存帧并触发下一帧捕获。客户端要验证
   动作后的视觉结果，必须先在 World 里读状态，再轮询帧直到内容变化；这应成为
   公开 recipe 的显式步骤。

上述两项已在后续的 `lap run`/`session`/`capture`/`stop`（B-602）中处理。

## LLM-native 持久入口隔离验收（2026-12-19）

第三轮前清空景的会话状态、缓存和 `/work`，用当前公开文档（不含前两轮
LLM-native 验收记录）、公开头和新的持久 LAP 入口重新隔离。任务仍是动作界面，
但现在要求用 `lap run`/`session`/`capture`/`stop` 完成验证，**不允许自己写
JSON-RPC/socket 客户端，也不允许通过 `importlib` 复用 `scripts/lap`**。

- 初始运行的 80 步内，Agent 已经用上 `lap run` 和 `lap session`，但生成的
  绘制辅助函数把 `Gradient` 放在局部变量中，在 `fill_path_paint` 返回后立即
  销毁；渲染器延迟到帧尾提交，导致 `VK_ERROR_DEVICE_LOST`，`render.snapshot`
  一直 `-32000` 重试，并达到工具步数上限；
- 使用同一会话和同一工作区续跑后，Agent 定位并修复了资源生命周期：改为
  帧作用域 `FrameResources` arena，并修复了卡片/按钮阴影参数和失败后停帧问题；
- 续跑验证：
  - `lap run` 启动一次，能力为 `observe/act/render`；
  - `lap session --script steps.jsonl` 在一条连接内执行
    describe → observe → capture before → act press → observe → capture after，
    退出码 0；
  - before seq 11：`scene:object:run-button` name=`运行`、value=`idle`；
    after seq 13：name=`已完成`、value=`done`、active=`true`；
  - 两张 1440×900 PNG 已生成；`lap stop --pid-file` 返回 `stopped: true`；
    独立模式运行退出码 0，无残留进程；
- 本轮未写自定义 Python 客户端；最终程序约 759 行，仍由 starter 提供 LAP
  host/CanvasAgency/render 接线，未覆盖 `input.inject`、`time.control`、
  `command` 与真实指针输入。

资源生命周期这个陷阱已经补进 [LLM-RECIPES.md](LLM-RECIPES.md) 的渐变 recipe。

## LLM-native 热运行验收（2026-12-19）

按项目所有者说明，真实景拥有完整会话和工程记忆；因此这一轮不清空
`state4` 或 `/work`，而是在同一会话、同一程序上继续扩展。任务是在已有
动作界面上接通 `command`、`input.inject`、`time.control`：

- grant 增加 COMMAND、INPUT、TIME；最终 capabilities 为
  `observe/act/input/command/time/render`；
- 注册 LAP command `scene.reset`（可由 `describe` 发现），把按钮从 done
  重置为 idle；
- 注册 World input handler，把 pointer 事件通过公开
  `Window::inject_pointer` 注入真实窗口指针回调，点击热区触发同一状态机；
- 用 World time 驱动卡片上方光条动画，验证 pause/step/resume；
- 使用同一个持久 LAP Session 验证完整链路：
  - 初始 seq 12：`run-button=运行/idle`；
  - `act press` → seq 14：`已完成/done`；
  - `command scene.reset {}` → seq 16：`运行/idle`；
  - `input.inject` pointer press+release（330,392）→ seq 18：
    `已完成/done`；独立复核也得到同样的 seq/value；
  - 再次 reset → seq 20：`运行/idle`；
  - 热区按下后移出、再在热区外抬起，以及取消释放，都保持 idle；
  - `time.control pause` 冻结在 10275.666199ms，两次截图像素完全一致；
    `step 600` 推进到 10875.666199ms，变化仅限动画光条区域；
    `resume` 后时间继续推进；
- 最终程序 1157 行；`lap run`/`lap session`/`lap stop` 都来自正式入口，
  没有自定义 socket 客户端；应用日志无残留错误，无残留进程。

本轮证明景可以在**不丢记忆**的情况下持续迭代同一作品，并把新能力接进
同一个 World、同一个 LAP 会话和同一条渲染路径。证据保存在
`/work/out/final_steps.jsonl`、`/work/out/final_session_out.jsonl` 和
`/work/out/final_proof.md`。

这证明了完整记忆下的连续工作可行，但还没有证明“越学越聪明”：需要进一步
做 warm/cold 对比，量化同一任务在热运行中是否更少步骤、更少错误、更少回归。

## 当前边界

- 固定验收场景证明公开 API 能组合出复杂场景并读回真实像素；受控
  Fresh-Agent 运行又证明上述场景可由只读公开材料的 Agent 独立生成。
  这仍不等于已证明任意新 Agent 能生成任意程序；后续应持续重复此流程。
- Agency `render.snapshot` 已接入；样例通过
  `libliui_agency_world_set_render_handler` 注册宿主 provider，用
  `render.snapshot` 取回同一帧。参考应用现在也注册参数化 provider，
  大帧可经 `artifact`/`blob.read` 读取；可选 PNG 仅在启用 image 模块构建中
  可用，样例本身仍为 bgra8 base64。
- 该验收场景现已覆盖 Material filter、Material Paint、自定义顶点/UBO、
  额外纹理槽与 Canvas 固定函数状态变换（2026-12-22 的固定验收场景更新）；
  GPU stencil 已实现（B-580）；现在仍是“公开契约固定场景 + 外部 Agent
  控制参数并触发捕获”，还不是任意新 Agent 自主生成完整程序。
