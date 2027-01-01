# 持续集成与回归

## 当前门禁

`.github/workflows/ci.yml` 在 GitHub Actions 的 Arch Linux 容器中运行：

- `scripts/ci.sh` 构建并测试默认预设矩阵：
  `dev`、`static`、`image`、`image-static`、`net`、`net-static`、
  `icons`、`icons-static`、`media`、`media-static`、`jing`、
  `file-picker`、`file-picker-static`；
  `jing` 预设同时构建 `libliui_unix`、`libliui_unixd` 与景应用；无
  Wayland 会话时，景的窗口/Wayland 集成测试打印 `SKIP:` 并由 CTest
  如实标为 Skipped，而 `auth_401`/`document_parsing`/`files_api`/
  `model_catalog`/`multimodal`/`observability`/`web_chat`/`web_tools`
  这 8 个无头 RPC 测试（自带临时 `JING_STATE_DIR` 与 loopback 假服务）
  在 `jing` 预设下直接真跑 Passed；
- CTest 并行：`testPresets` 统一 `execution.jobs=4`，`scripts/ci.sh` 用
  `-j "$test_jobs"`（`LIBLIUI_CI_TEST_JOBS` 默认 4）；GUI/KWin 测试
  通过 `RESOURCE_LOCK` 互斥串行，不与其它 GUI 并发抢窗口；
- **Release/IMAGE 矩阵评估结论（F1）**：默认矩阵已含 `image`/`image-static`
  （PNG 模块）与 `jing`（景全链路无头测试）；不额外把 `jing-release` 或
  `jing-image` 塞进 `ci.sh` 每次默认矩阵（4 核容器内再串行编一套 Release
  会使 CI 时长近翻倍），且 CI 容器未安装 `kwin_wayland`（KWin 包装测试在
  CI 容器内如实 Skipped，Wayland 冒烟由 `scripts/ci_headless_wayland.sh`
  的 Weston headless + lavapipe 承担）。需要验证 `render.snapshot`
  PNG 正分支时用独立 preset `jing-image`（本地或
  `LIBLIUI_CI_PRESETS="jing-image"` 按需运行）；
- 运行 `scripts/check_docs_links.py` 校验相对 Markdown 链接；
- `git diff --check` 检查空白错误。
- `scripts/install_smoke.sh` 默认把 `static`、`media-static`、
  `file-picker-static` 与 `jing-static` 安装到临时前缀，分别用共享/静态
  目标构建外部 C/C++ 消费者（`jing-static` 覆盖新增的 Agency/桌面/托盘/
  unix 静态模块）；
- `asan` 与 `media-asan` 预设使用 ASan + UBSan 运行核心、公开 UI、媒体解析
  与坏输入随机回归；`media.audio_output` 在 LSan 下关闭泄漏检测，因为
  libpipewire 自身保留进程级分配；

`calendar` / `calendar-static` 需要独立的 tyme CMake 包，默认不在 CI 中运行；
可用 `CMAKE_PREFIX_PATH` 提供 tyme 后，通过 `LIBLIUI_CI_PRESETS` 追加：

```sh
CMAKE_PREFIX_PATH=/path/to/tyme-install \
LIBLIUI_CI_PRESETS="calendar calendar-static" bash scripts/ci.sh
```

共享 `calendar` 预设需要 tyme 静态归档以 PIC 构建
（`-DCMAKE_POSITION_INDEPENDENT_CODE=ON`）；默认流程不下载或固定 tyme 版本。

本机执行同样流程：

```sh
bash scripts/ci.sh
```

指定子集：

```sh
LIBLIUI_CI_PRESETS="dev static media-static" bash scripts/ci.sh
```

## 适用范围

- CI 目前覆盖构建、C ABI/头快照、静态归档、单元/属性测试和文档链接；
  ABI 快照与 ASan/UBSan 是测试门禁，不是 ABI 冻结承诺；
- 真实 KWin/Portal、颜色、AT-SPI、触控、拖放等 `tests/integration/*.sh`
  依赖真实或虚拟桌面，仍按 [`TESTING.md`](TESTING.md) 手工运行；
- GitHub 容器增加 `weston` + `vulkan-swrast` 步骤：Weston headless
  (`--fake-seat`) + lavapipe 运行 `core.input_wayland`、`core.canvas_wayland`
  与 `ui.button_wayland`，脚本 `scripts/ci_headless_wayland.sh`；若这些
  测试以 SKIP 结束则脚本失败，避免把“无头轮询”误记为通过；
- CTest 用 `SKIP_REGULAR_EXPRESSION "SKIP:"` 把依赖 Wayland/GPU/AT-SPI 等
  前置条件的测试标为 Skipped（显示 `***Skipped` 并列入 “The following
  tests did not run”），不计为 Passed；看 CI 结果时同时看 Skipped 数量；
- 安装 smoke test 已自动化，默认覆盖 `static`、`media-static`、
  `file-picker-static` 与 `jing-static`；
- 物理触控、真实数位板、真实 DnD 的手动验证继续保留在长期目标文末 TODO。

## 第二验证源：本地 x86-64-v3 路由器

除 GitHub Actions 外，本机另用一台 OpenWrt x86_64 路由器验证 x86-64-v3
最低硬件基线：

- 主机：Intel i5-6402P，4 核，8GB 内存，`/mnt/data` 约 207GB；
- 系统：OpenWrt SNAPSHOT，内核 6.18.67；CPU 临时/启动锁定最高性能；
- Docker：29.6.1；数据目录 `/mnt/data/docker`；关闭默认 bridge/iptables，
  CI 容器使用 host 网络；
- 容器：Arch Linux 原生仓库（与本机相同的国内 mirrorlist，不使用 cachyos
  仓库），包含 clang 23、lld、shaderc、noto-fonts 和媒体依赖；
- 工作流：`git archive` 同步源码，`docker run --network host ... bash
  scripts/ci.sh`；同一提交的 10 个预设全部通过：32、47、36、53、35、51、
  35、51、88、121，文档链接检查 29 个 Markdown、197 个链接、0 缺失；
- 该路由器上的 Docker 29 legacy builder 曾在镜像签名校验处挂起，因此 CI 镜像
  通过 `docker run` + `docker commit` 更新；这属于 OpenWrt Docker 打包与
  legacy builder 兼容问题，不是硬件或内核版本不足。

该环境提供第二个独立回归来源，不要求 GitHub Actions 能访问局域网主机；
物理触控等真实设备验证仍按 TODO 延后。

## 验证节奏

2026-12-17 起，奇门原生 App 长期目标采用**本地优先、集中验收**：

- 每个开发轮次先在本机完成构建、单元测试、ASan、安装 smoke 和必要的
  KWin 手动/脚本验证；
- 不等待每个提交的路由器 x86-64-v3 Docker 回归和 GitHub Actions；
- 在阶段末或最终集中执行路由器 `scripts/ci.sh` 默认预设矩阵、GitHub Actions
  和安装 smoke，并记录结果；
- 提交仍按内聚项推送，但远程结果不阻塞下一轮本地实现。
