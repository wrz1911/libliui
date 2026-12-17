# libliui 架构（当前实现，持续原地改造）

> **改造说明（2026-12-17）**：本文描述现有 `libliui_core` / `libliui_ui`
> 代码结构，它们是当前工程本体和改造起点，不是要抛弃的旧架构，也不是与
> 新方向并行的另一套产品。新方向以 [PRINCIPLES.md](PRINCIPLES.md) 的
> “一个 World，两扇门”为准；Canvas Core 与 Agency Core 通过旧层原地改造和
> 增量模块形成。现有默认控件是当前实现与首批真实应用，会继续作为改造和
> 验收对象。
>
> 当前实现范围、构建和测试命令见
> [IMPLEMENTATION-STATUS.md](IMPLEMENTATION-STATUS.md)。

`libliui` 只有两个公共层：**库层 `libliui_core`** 和 **UI 层 `libliui_ui`**。
其余内容都是模块，不是第三层。

## 1. 依赖方向

```text
应用 / 可选模块
      │
      ▼
libliui_ui          即时模式 UI 框架
      │
      ▼
libliui_core        平台、运行时、Vulkan、文本、2D 绘制
      │
      ▼
Linux：Wayland + systemd + Vulkan
```

依赖只能自上而下：

- `libliui_ui` 只能包含 `libliui_core` 的公共头；
- `libliui_core` 不得包含 `libliui_ui` 或任何模块的头；
- 可选模块可以依赖 core 或 ui，但不能被 core/ui 反向依赖；
- 应用可以只使用 core，也可以同时使用 core 和 ui。

## 2. 库层 `libliui_core`

库层提供机制，不规定控件和界面语义。

| 部分 | 职责 |
|---|---|
| base | 基础类型、几何、颜色、错误、版本、UTF-8、生命周期辅助 |
| runtime | 应用生命周期、窗口调度、帧节奏、主线程任务 |
| platform/wayland | 原生 Wayland 窗口、输入、IME、剪贴板、显示器与缩放 |
| render/vulkan | Vulkan 上下文、表面、交换链、2D 图元、纹理、着色器 |
| text | 字体发现、HarfBuzz 整形、FreeType 栅格化、字形图集、换行 |
| canvas | 供上层使用的 2D 绘制、裁剪、文本绘制、图片绘制 |
| input | 指针、键盘、滚轮、触摸、IME、剪贴板及事件模型 |

Linux 上事件循环使用 systemd `sd-event`；D-Bus/portal 集成使用 `sd-bus`。
这些属于 `core` 的 Linux 平台实现，不进入公共跨平台类型。

库层可以单独使用：调用方可以自己组织界面，只使用窗口、输入、Canvas 和文本。

## 3. UI 层 `libliui_ui`

UI 层建立在库层公开接口之上，提供即时模式框架：

- `Ui` 上下文与每帧状态；
- 布局、裁剪、滚动和焦点；
- 按钮、输入框、标签页、滑块、菜单、模态框、提示等通用控件；
- 文本编辑与 IME 组合输入；
- 主题 token 和两套内置主题（Light/Dark）；
- 控件 ID、交互反馈和封装在树上的状态；
- 应用/widget 之间可选的覆盖层与浮层。

UI 层不直接调用 Wayland、Vulkan 或 systemd API；它只通过 core 的公共接口取得
窗口、Canvas、输入事件和平台信息。

## 4. 应用与帧模型

```text
Application
  └─ Window（可多个，初期先做单窗口模型）
       └─ frame callback
            ├─ Ui::begin(frame_input)
            ├─ 用户布局与控件
            ├─ Canvas 绘制
            └─ present
```

框架的运行约束：

- 窗口、输入、UI 和渲染回调默认都在事件循环线程执行；
- 窗口由应用显式创建和销毁，资源不通过全局单例隐藏；
- 事件循环驱动 Wayland 的 fd 与定时器，并在需要时触发重绘；
- 帧节奏支持按需重绘；动画明确请求新帧，不默认空转；
- 回调不得把 C++ 异常抛过公共 ABI；C++ 封装层负责转换成错误结果。

## 5. 公共头与命名空间

```text
include/
  libliui/core/      库层 C ABI 与 C++26 封装
  libliui/ui/        UI 层的 C ABI 与 C++26 封装
```

- C++ 命名空间：`libliui::core`、`libliui::ui`；
- 公共库目标：`libliui_core`、`libliui_ui`，导出名 `libliui::core`、
  `libliui::ui`；
- C ABI 前缀：`libliui_core_*`、`libliui_ui_*`；
- 公共头不出现 Wayland、Vulkan、systemd 或具体编译器的类型。

## 6. 目录草案

```text
src/
  core/
    base/
    runtime/
    platform/wayland/
    render/vulkan/
    text/
    canvas/
    input/
  ui/
    ui/
    layout/
    widgets/
    text_edit/
    theme/
    overlay/
  modules/
```

`platform/win32`、`platform/cocoa` 和相应渲染接入以后作为扩展后端加入；
core/ui 公共头不为它们改变。Linux 当前不保留 X11 目录或分支。

## 7. 平台和图形边界

- 平台后端负责窗口、输入、IME、剪贴板、显示器/DPI 和系统服务；
- 渲染后端负责 Vulkan，不把 Vulkan 对象暴露给 UI 层；
- 平台后端向 core 提供可创建 Vulkan surface 的抽象入口；公共 API 只暴露窗口
  和 Canvas 等抽象；
- 原生句柄互操作以后通过扩展接口提供，不放进基础 ABI。

## 8. 参考实现

Lyren 的 `src/wl`、`src/gfx`、`src/text`、`src/ui` 与 `src/core` 是主要参考，
来源和具体继承关系见 [`PROVENANCE.md`](PROVENANCE.md)。Lyren 的播放器、音频、
网络和音乐界面不直接进入 core/ui。
