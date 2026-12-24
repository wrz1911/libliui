# 色彩管理与输出编码

状态：B-809 完成本轮收尾。公共 API/ABI 仍为实验性。

## 已实现与验证

| 路径 | 当前状态 | 验证边界 |
|---|---|---|
| 线性工作空间与 sRGB 编解码 | 已实现 | `core.cpp_application` 的颜色管线断言通过 |
| scRGB linear 输出 | 已实现 | 编码/解码、203-nit 参考白与亮度测试通过；不等于真实 HDR 显示器验收 |
| BT.2100 PQ 输出 | 已实现 | 编码/解码、RGB 样本与亮度测试通过；不等于真实 HDR 显示器验收 |
| Display P3 输出 | 已实现 | 色域转换、传递函数和 roundtrip 测试通过 |
| parametric color-management-v1 | 已接入 | 当前 KWin/Wayland 实测 Display P3（mode 3）由 compositor 返回 applied |
| parametric custom primaries/transfer/luminance | 已接入 | 协议路径存在；没有为所有组合伪报真实 compositor 通过 |
| ICC v2/v4 creator | 已接入 | memfd 有界写入、长度上限、异步 ready/failed 与清理路径存在；本轮没有 ICC 正向 applied 证据 |

`core.color_wayland` 优先尝试系统 sRGB ICC；不可提交时依次尝试 Display P3、
scRGB、PQ。当前环境的结果是 Display P3 applied，因此不能据此写成“ICC 已在 KWin
验证”。`--require-color` 会在没有任何可用 color-management-v1 描述时失败，普通
模式会明确输出 SKIP，而不是静默通过。

## 明确不做及原因

### 客户端自定义 tone mapper

当前由 compositor 根据 image description 负责 gamut/tone mapping。客户端已经生成
对应的输出色域和传递函数，不再叠加一套不可与 compositor 校准的私有 tone mapper。
只有出现真实 HDR 消费者、参考显示设备和可测量输出要求时才重新评估。

### YUV color-representation-v1

该扩展描述 coefficients、range、chroma location 和 alpha mode，主要服务 YUV 媒体
表面。当前 Canvas/Renderer 的公开输入与渲染路径是 RGBA，没有 YUV 消费者；本轮不
增加无法被真实消费者验证的死 API。未来接入视频/YUV 解码表面时再与 color-management
一并设计和做 compositor 验收。

### 客户端 ICC 色彩转换

`set_color_icc` 是把 profile 作为 image description 提交给 compositor，不是客户端
已经用 ICC 对像素做转换。没有 lcms 等客户端转换路径，也不把协议 ready 误写成色彩
准确度证明。ICC 正向 compositor 验收仍是独立环境项。

## 复现

```sh
cmake --build --preset jing-release --target libliui_core_color_wayland_test -j 4
./build-jing-release/tests/core/libliui_core_color_wayland_test
ctest --test-dir build-jing-release --output-on-failure \
  -R '^(core\.cpp_application|core\.color_wayland)$'
```
