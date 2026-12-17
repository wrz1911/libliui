# 持续集成与回归

## 当前门禁

`.github/workflows/ci.yml` 在 GitHub Actions 的 Arch Linux 容器中运行：

- `scripts/ci.sh` 构建并测试：
  `dev`、`static`、`image`、`image-static`、`net`、`net-static`、
  `icons`、`icons-static`、`media`、`media-static`；
- 运行 `scripts/check_docs_links.py` 校验相对 Markdown 链接；
- `git diff --check` 检查空白错误。
- `scripts/install_smoke.sh` 把 `static` 与 `media-static` 安装到临时前缀，
  分别用共享/静态目标构建外部 C/C++ 消费者；
- `asan` 与 `media-asan` 预设使用 ASan + UBSan 运行核心、公开 UI、媒体解析
  与坏输入随机回归；`media.audio_output` 在 LSan 下关闭泄漏检测，因为
  libpipewire 自身保留进程级分配；

`calendar` / `calendar-static` 需要独立的 tyme CMake 包，默认不在 CI 中运行；
可用 `CMAKE_PREFIX_PATH` 提供 tyme 后，通过 `LIBLIUI_CI_PRESETS` 追加：

```sh
CMAKE_PREFIX_PATH=/path/to/tyme-install \
LIBLIUI_CI_PRESETS="calendar calendar-static" bash scripts/ci.sh
```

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
- KWin/Wayland、颜色、AT-SPI、触控、拖放等 `tests/integration/*.sh`
  依赖真实或虚拟 Wayland 会话，暂不纳入无 GPU 的 GitHub 容器；仍按
  [`TESTING.md`](TESTING.md) 手工运行；
- 安装 smoke test 已自动化，默认覆盖 `static` 与 `media-static`；
- 物理触控、真实数位板、真实 DnD 的手动验证继续保留在长期目标文末 TODO。
