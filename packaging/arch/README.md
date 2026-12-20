# Arch 打包（PKGBUILD）

`packaging/arch/PKGBUILD` 从当前仓库的提交状态构建两个包：

| 包 | 内容 |
|---|---|
| `libliui` | 共享库（core/ui/agency/agency_atspi/agency_host/ui_agency/canvas_agency/net/unix/desktop/tray）、头文件、CMake/pkg-config 元数据、`libliui_unixd`、`/usr/share/libliui/unix/capabilities`、`libliui-unixd.service`（用户单元） |
| `libliui-jing` | `libliui_jing`、`/usr/lib/libliui-jing/libliui_jing_backup_helper`、桌面入口、自启动入口、图标、`libliui-jing-rpc.service`（用户单元，`--mode rpc --serve --headless`） |

两个包都在同一个构建目录里编译（`LIBLIUI_BUILD_NET/UNIX/UNIXD/DESKTOP/TRAY/JING=ON`），
安装树按文件路径拆分。

## 用法

```sh
cd packaging/arch
makepkg --nodeps --nosign      # 只构建，不安装
# 产物：libliui-0.1.0-1-x86_64.pkg.tar.zst
#       libliui-jing-0.1.0-1-x86_64.pkg.tar.zst
```

在目标机上安装（显式提供两个本地文件）：

```sh
sudo pacman -U libliui-0.1.0-1-x86_64.pkg.tar.zst \
              libliui-jing-0.1.0-1-x86_64.pkg.tar.zst
```

`source` 使用 `git+file://$startdir/../..`：从本仓库提交的 `main` 克隆源码，
因此改完代码后要先提交再跑 `makepkg`。`makepkg` 产出的 `src/`、`pkg/`、
`build/` 和 `.pkg.tar.zst` 都被 `packaging/arch/.gitignore` 排除。

可选 `systemd` 用户单元（远端 unixd，以及无界面远程会话 RPC 服务端）：

```sh
loginctl enable-linger "$USER"     # 开机未登录也启动用户 systemd 实例
systemctl --user enable --now libliui-unixd
# 无界面远程会话 server（不打开景窗口也能被 --remote-session 接入）
systemctl --user enable --now libliui-jing-rpc
# 包升级后重启在跑的守护进程（unit 有变时先 daemon-reload）
systemctl --user daemon-reload
systemctl --user restart libliui-jing-rpc
```

没有 `enable-linger` 时用户实例只在登录后才启动：重启机器后没人登录就
不会起来，注销也会把服务停掉。`libliui-jing-rpc.service` 带
`RestartPreventExitStatus=3`（另一个进程已占 rpc-server 锁时退出码 3，
不循环重启）；`libliui-unixd.service` 不绑定 graphical-session.target，
无桌面时也可用。

## 依赖清点（本机条件，2026-12-20）

依赖从**本机实际构建产物**的直接 `DT_NEEDED`/`readelf -d` 和 CMake 的
`pkg_check_modules/find_package` 推导，并用 `ldconfig -p` + `pacman -Qo`
映射到 Arch 包名核对。

### 构建依赖（makedepends）

- 工具链：`clang>=23`、`lld`、`cmake>=4`、`ninja`、`pkgconf`、`shaderc`（glslc）
- 核心/UI：`systemd-libs>=262`、`icu`、`nlohmann-json`、`wayland`、
  `wayland-protocols`、`libxkbcommon`、`freetype2`、`harfbuzz`、
  `libunibreak`、`fribidi`、`fontconfig`、`vulkan-icd-loader`、`vulkan-headers`
- 可选模块：`curl`（net）、`libarchive`/`libei`/`pipewire`/`libpng`/
  `libjpeg-turbo`/`tesseract`（desktop）
- 景：`sqlite`、`zlib`、`zstd`、`xxhash`

`python` 只在 `BUILD_TESTING=ON` 的测试里用到，PKGBUILD 以
`-DBUILD_TESTING=OFF` 配置，故不列为依赖。

### 运行时依赖

`libliui`（由 `liblibliui_*.so` 与 `libliui_unixd` 的直接 NEEDED 得到）：
`systemd-libs`、`icu`、`wayland`、`libxkbcommon`、`freetype2`、`harfbuzz`、
`libunibreak`、`fribidi`、`fontconfig`、`vulkan-icd-loader`、`libarchive`、
`curl`、`libei`、`pipewire`、`libpng`、`libjpeg-turbo`、`tesseract`、
`gcc-libs`。

`libliui-jing`：`libliui`（同版本）、`systemd-libs`、`libxkbcommon`、
`libpng`、`sqlite`、`zstd`、`zlib`、`xxhash`、`gcc-libs`。

### 可选运行时（optdepends）

- `vulkan-intel` / `vulkan-radeon` / `vulkan-nouveau`：Vulkan 驱动
- `noto-fonts`：界面字体回退
- `git`：Git 备份；`openssh`：远端主机 `ssh -L` 隧道；`btrfs-progs`：btrfs
  子卷/快照；`polkit`：`pkexec` 授权 root 快照 helper；`kdialog` / `zenity`：
  设置面板目录选择器；`xdg-utils` / `glib2`：打开 DeepSeek 登录页

## 待验证（新 Arch 主机）

1. `pacman -U` 两个本地包（或 `makepkg -si`）后，新用户直接启动
   `libliui_jing` 与桌面入口；
2. 第三方独立程序：用 `pkg-config --cflags --libs libliui_core`
   （或 CMake `find_package(libliui)`）编译并运行一个打开窗口的最小程序，
   验证头文件、库与 `libliuiTargets.cmake` 都能被独立工程消费；
3. 远程链接：目标机启用 `libliui-unixd`（或手动 `libliui_unixd --socket
   /run/user/$UID/libliui/unix.sock`），从另一台机器经 ssh 转发该 socket，
   以 `libliui_jing --unix-socket` / `--unix-host` 运行 shell 与 `fs_*` 工具。
