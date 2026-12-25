# 应用分层与模块边界

状态：**规范（2026-12-25 作者确认）**。libliui 本身是模块化的框架库；本文规定站在它上面
的应用如何拆分领域库、框架库与应用层，避免业务逻辑、渲染与框架升级互相污染。它补充
[架构](ARCHITECTURE.md) 与 [开发流程](DEVELOPMENT.md)，不是 ABI 契约；公共 ABI 仍按
[ABI-POLICY.md](ABI-POLICY.md) 的实验性方法论维护。

## 1. 三层与依赖方向

```text
领域库 libqimen          libliui 框架库
排盘/规则/数据/持久化      Canvas/UI/World/Agency/UNIX
        ▲                        ▲
        └──────── 应用层 ────────┘
         yinpanqimen 等 GUI 应用
```

- **领域库（domain lib）**：算法、规则、数据模型、查询/持久化接口。不得依赖 libliui、
  窗口、字体、Canvas 或任何 UI 类型；可以 headless 编译与测试，也能被多个应用复用。
- **框架库（libliui 各公共模块）**：通用图像、交互、文本、World/Agency、系统能力。
  不包含某个领域（例如奇门、历法、笔记）的规则；不为单一应用的界面而扩公共 API。
- **应用层（app/frontend）**：唯一同时链接领域库与框架库的一层；负责组合、输入翻译、
  视图状态与展示。业务状态不在这里另存一份真源。

依赖必须单向：**应用 → 框架，应用 → 领域；领域不依赖框架，框架不依赖领域。** 需要第三
个应用时（如 Qt 版与 libliui 版），只替换应用层，领域库不变。

## 2. 接口与状态边界

- 领域库暴露**值、数据结构、枚举和意图接口**（如 `ChartSource`、`TermSource`、
  `HistorySource`、`IntentSink`），不传 `Widget*`、`Scene*`、`Window*` 或回调到控件；
  数据交付可同步或异步，但返回类型和错误必须与 UI 无关。
- 应用层的 `ViewState` 是显式输入；`build_scene(view, data)` 是纯函数，只产作者值，
  不读全局 UI、不发事件、不写持久化。
- 领域规则、业务状态与持久化在后端；应用只持有临时 UI 状态（hover、selected、
  scroll、focus、动画进度等）。输入只生产意图，意图由应用/后端分发。
- 节点 id ↔ 意图的映射只在应用层一个位置定义；鼠标/键盘、AT-SPI 与 LAP/World 的
  action 走同一条意图路径，不各自复制一份分支。
- 会话/记录/账本等跨重启数据由领域库或宿主服务拥有；不要把业务真源写进绘制回调、
  控件描述符或 World 快照。
- 错误和诊断带对象、字段、原因与可执行建议；领域错误由应用翻译成界面提示，不静默
  回退，不把内部异常当成功结果返回。

## 3. 测试与升级

- **领域库**：headless 单测/属性测试/固定数据集；不依赖显示服务器、GPU 或 libliui。
- **应用层**：headless 布局探针与 golden、输入注入自测（selftest）；真实 Wayland 会话
  下做截图与关键 smoke；使用 LAP/AT-SPI 时由应用层 smoke 覆盖意图路径。
- **框架库**：按 TESTING 预设跑全量 ctest、ABI/API 索引与头文件一致性；头文件中
  多个翻译单元会包含的顶层函数必须是 `inline` 或模板（用多 TU 链接测试守住）。
- **升级主线**：记录编译时使用的 libliui 版本/构建目录；升级后重新构建两端，先跑
  领域库测试，再跑应用 golden/selftest 与真实会话 smoke；只在应用适配层处理 API
  变化，不把业务逻辑搬进框架，也不把框架临时特性写进领域库。

## 4. 仓库与目录组织

- 领域库被多个应用复用、或有独立发布/维护节奏时，拆成独立仓库/独立构建目标；否则
  同一仓库内的 `lib/` 与 `app/` 目录也能保持同一依赖方向，不必为拆而拆。
- 参考实现：`~/jing/libqimen`（领域库）、`~/jing/yinpanqimen`（基于主线 libliui 的
  完整应用；分层与接口说明见该仓库 `README.md` 与 `docs/BACKEND-HANDOFF.md`）。
  两者与 libliui 的依赖只在应用层汇合。
- 公共库不反向依赖应用；不要为了一个页面的便利在 libliui 增加领域专用类型。
- 一个模块需要独立边界时，必须能说清责任、数据所有权与 headless 测试方式；否则先
  保持为应用内模块，避免过度拆分。

## 5. Agent 友好

- 领域动作（意图）应能映射成 World action/LAP 入口与稳定的 UI 节点 id；Agent 无需读
  渲染代码即可发现、触发、观察和纠错。
- 重要操作要有 typed JSON 面、错误码与 suggestions；状态快照来自同一份语义模型，
  界面与外部 Agent 不各自解释一遍。
- 新增能力优先暴露语义操作、观察手段与诊断，而不是只多画几个像素；应用层不要用
  绘制副作用充当业务 API。

## 6. 反模式

- 领域库 `#include "libliui/..."`，或在领域 API 里出现 `Scene`/`Window`/控件回调。
- 框架库引入领域类型或为单一应用定制公共接口；应用层绕过领域库直接改持久化/规则。
- 把业务状态藏进 UI 绘制回调、控件描述符或 World 节点 JSON，导致 Agent 只看到像素
  或与真实状态不一致。
- 同一动作在鼠标路径、键盘路径、LAP/AT-SPI 路径分别实现一遍。
- 用一个带全局可变状态的“公共助手”跨越三层；循环依赖；把领域算法做成 UI 的私有
  实现导致其他应用无法复用。

## 7. 最小模板

```text
libdomain/            # 不 include libliui；值类型 + 规则 + 数据源接口 + 意图接口
  include/domain/...
  src/...
  tests/              # headless 单测/属性/golden

libliui/              # 框架：通用 Canvas/UI/World/UNIX，无领域规则

app/                  # 只链接 libdomain + libliui
  src/view_state.hpp  # hover/selected/scroll/focus 等临时态
  src/scene.cpp       # build_scene(view, snapshot) 纯函数
  src/intent.cpp      # 节点 id → Intent → 领域接口
  tools/probe.cpp     # headless golden
  tests/              # selftest、golden、截图与 smoke
```

本规范的目标不是增加形式，而是让**算法能独立验证、界面能独立替换、框架升级不牵动
业务**；与项目“法由框架，形由应用”的定位一致。
