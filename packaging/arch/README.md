# Arch Linux 打包说明（libliui 公库）

本目录只打包 **libliui 框架与公共运行时库**（单包 `libliui`）。原生 Agent 应用「景」已拆分为独立仓库，由景仓的打包脚本单独产出 `libliui-jing` 应用包：

- 景仓库：<https://github.com/wrz1911/jing>
- 景 Arch 打包目录：<https://github.com/wrz1911/jing/tree/main/packaging/arch>

## 包内容

| 包 | 内容 |
| --- | --- |
| `libliui` | `liblibliui_*.so`（含 `liblibliui_log.so`、`liblibliui_core.so`、`liblibliui_ui.so`、`liblibliui_unix.so`、`liblibliui_agency*.so` 等）、`libliui_unixd` 与 `libliui-unixd.service`、公开头文件 `/usr/include/libliui/`、`libliuiConfig.cmake` 与 pkg-config 文件 |

本包**不包含**景二进制、景桌面入口、景图标或 `libliui-jing-rpc.service`，CMake 安装规则中也没有这些文件，因此 `PKGBUILD` 直接 `cmake --install`，无需手工 `rm` 剥离。

## 构建与部署

```sh
cd packaging/arch
PKGDEST=/tmp/libliui-pkgs-$(git rev-parse --short HEAD) makepkg -f
```

注意：

- `source` 指向**本地 git `main`**（`git+file://...#branch=main`），**未 commit 的工作区改动打不进包**；`pkgver` 恒为 `0.1.0-1`，务必核对新包时间戳与 `sha256sum`。
- 本机开发机**不要**执行 `pacman -U` 覆盖正式系统库。
- 部署到目标机（如 `note`）时，若目标机还装有景应用，景必须升级到 **兼容 `libliui_log` 且 `libliui_unix` SOVERSION ≥ 2** 的版本（景仓构建的新 `libliui-jing` 包），与新版 `libliui` 库包匹配更新。安装前停掉使用旧库的应用与 `libliui-unixd.service`，再执行 `sudo pacman -U`。
