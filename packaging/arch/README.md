# Arch Linux 打包说明（libliui 公库 · 源码滚动发布）

本目录提供 **libliui 官方 `PKGBUILD`**。当前项目**只以源码形式发布、滚动更新**，默认支持 **Arch Linux rolling**；版本号直接跟随 git 提交（`0.1.0.r<提交数>.g<commit 短哈希>`，由 `pkgver()` 自动生成）。

## 包范围与依赖

单包 **`libliui`**，默认启用全部依赖官方 Arch 软件仓库即可满足的公共模块：

- 核心与基础：`core`、`ui`、`log`、`agency`、`agency_atspi`、`agency_host`、`ui_agency`、`canvas_agency`；
- 通用能力：`image`、`clipboard`、`net`、`unix`、`unixd`、`desktop`、`tray`、`icons`、`ui_file_picker`；
- 媒体全家桶：`media_core`、`audio_decode`、`player`、`local`、`audio_output`、`media_ui`、`providers`、`media_net`、`accounts`、`keyring`、`oauth`、`oauth_accounts`、`lyrics`、`playlist`、`cover`、`library`、`metadata`；
- 工具：`libliui_unixd`（`/usr/bin/libliui_unixd`）与 `libliui-unixd.service`、全部公开头文件、`.pc` 与 `libliuiConfig.cmake`。

例外保持 `OFF`：`LIBLIUI_BUILD_STATIC`（只发布共享库，Arch 库包惯例）、`LIBLIUI_BUILD_QIMEN_EXAMPLE` 与 `LIBLIUI_BUILD_UI_CALENDAR`（分别依赖尚未进入官方仓库的外部源码包 `qimen` / `tyme`，不阻塞标准系统包安装）。

`depends` 按全模块 `.so` 的**直接 `DT_NEEDED` 依赖**与 `libliuiConfig.cmake` 所需 `.pc` / CMake 包精确列出，安装后外部项目（如 `jing`、`litty`）可直接 `find_package(libliui)` 链接系统库。

## 构建与安装流程

```sh
# 1) 从本地 git main 构建正式包（未 commit 的改动不会被打入！）
cd packaging/arch
makepkg -s --noconfirm

# 2) 安装到系统（建议与依赖它的应用包在同一条 pacman -U 中一起安装）
sudo pacman -U --noconfirm ./libliui-*.pkg.tar.zst
```

远端目标机 `note`（`192.168.1.3`）部署：将包 `scp` 到 `note` 后用 `sudo pacman -U` 安装，安装前停掉正在使用旧库的景 / `libliui-unixd` 进程，安装后 `systemctl --user daemon-reload` 并重启相应用户服务。

## 开发测试与正式打包的分工

- **开发新功能 / 测试期**：直接在本地工作目录增量编译并链接工作目录构建树（如 `../libliui/build-*` 或 `jing` 工作目录），跑定点测试即可，**不需要每改一次就打系统包**。
- **测试通过后**：commit 到 `main` 并推送远端，再走 `makepkg` 流程正式打包并推送安装到系统包（本机及 `note`）。
