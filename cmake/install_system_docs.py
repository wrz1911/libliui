#!/usr/bin/env python3
"""Generate offline, absolute-link local developer docs for installed libliui.

Invoked by CMake at install time (supports DESTDIR). Writes only under --out-dir.
"""

from __future__ import annotations

import argparse
import os
import posixpath
import re
import shutil
from pathlib import Path

DOCS = [
    "LLM-API-INDEX.md", "LLM-LEXICON.md", "LLM-RECIPES.md", "MODULES.md",
    "XUN-WEI-FENG-STYLE.md", "XUN-JSON.md", "CANVAS-USAGE.md",
    "PUBLIC-UI-CONTRACT.md", "ABI-POLICY.md", "ARCHITECTURE.md",
    "PLATFORMS.md", "CANVAS-CONTRACT.md", "THEMING.md", "INPUT-STATE.md",
    "POPUP.md", "FONTS.md", "COLOR-MANAGEMENT.md", "LAYER-SHELL.md",
    "CLIPBOARD.md", "AGENCY-PROTOCOL.md", "AGENCY-AT-MAPPING.md",
    "LLM-NATIVE.md", "TRAY.md", "DESKTOP.md", "UNIXD.md", "MEDIA-PIPELINE.md",
]
DOCS_SET = set(DOCS)

EXAMPLES = [
    ("wayland-text-public/main.c", ["libliui::core"], False),
    ("wayland-text-cpp/main.cpp", ["libliui::core"], False),
    ("xun-card/main.cpp", ["libliui::core", "libliui::ui"], True),
    ("ui-interaction/main.cpp", ["libliui::core", "libliui::ui"], True),
    ("ui-public/main.cpp", ["libliui::core", "libliui::ui"], True),
    ("ui-gallery/main.cpp", ["libliui::core", "libliui::ui"], True),
    ("lap-starter/main.cpp", ["libliui::core", "libliui::ui", "libliui::agency",
                              "libliui::agency_host", "libliui::canvas_agency",
                              "libliui::image"], True),
    ("llm-recipes/main.cpp", ["libliui::core", "libliui::ui", "libliui::ui_agency",
                              "libliui::agency", "libliui::agency_host",
                              "libliui::canvas_agency", "libliui::image"], True),
]

LOCAL_ABS_RE = re.compile(r"/(?:usr|opt)/[^\s)\]\"'<>`,；，。]+")


class Rewriter:
    def __init__(self, src: Path, doc_prefix: str, inc_prefix: str,
                 license_prefix: str, lap_path: str):
        self.src = src
        self.doc_prefix = doc_prefix.rstrip("/")
        self.inc_prefix = inc_prefix.rstrip("/")
        self.license_prefix = license_prefix.rstrip("/")
        self.lap_path = lap_path

    def rewrite_url(self, raw_url: str) -> str | None:
        """Return new URL string, or None to delink (keep anchor text)."""
        if raw_url.startswith(("http://", "https://", "mailto:")):
            return raw_url
        anchor = ""
        url = raw_url
        if "#" in url:
            url, frag = url.split("#", 1)
            anchor = "#" + frag
        if not url:
            return raw_url
        if "include/libliui/" in url:
            sub = url.split("include/libliui/", 1)[1]
            return f"{self.inc_prefix}/libliui/{sub}{anchor}"
        # Resolve relative to docs/ (most doc links) or repo root
        for base in ("docs", ""):
            rel = posixpath.normpath(posixpath.join(base, url))
            if rel.startswith("docs/"):
                name = rel[len("docs/"):]
                if "/" not in name and name in DOCS_SET:
                    return f"{self.doc_prefix}/docs/{name}{anchor}"
            if rel == "llms.txt":
                return f"{self.doc_prefix}/llms.txt{anchor}"
            if rel == "README.md":
                return f"{self.doc_prefix}/README.md{anchor}"
            if rel.endswith("LICENSE") and "/" not in rel:
                return f"{self.license_prefix}/LICENSE{anchor}"
            if rel == "NOTICE.md":
                return f"{self.license_prefix}/NOTICE.md{anchor}"
            if rel.startswith("licenses/") and (self.src / rel).is_file():
                return f"{self.license_prefix}/{rel}{anchor}"
        return None

    def rewrite_text(self, text: str) -> str:
        # 1) Markdown links [text](url) and images ![alt](url)
        def md_repl(m):
            bang, label, url = m.group(1), m.group(2), m.group(3)
            new_url = self.rewrite_url(url)
            if new_url is None:
                return label
            return f"{bang}[{label}]({new_url})"

        text = re.sub(r"(!?)\[([^\]]*)\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)", md_repl, text)

        # 2) HTML src/href attributes pointing to local files
        def html_repl(m):
            attr, quote, url = m.group(1), m.group(2), m.group(3)
            new_url = self.rewrite_url(url)
            if new_url is None:
                return ""
            return f"{attr}={quote}{new_url}{quote}"

        text = re.sub(r'\b(src|href)=(["\'])([^"\']+)\2', html_repl, text)

        # 3) Inline code paths include/libliui/... -> absolute system include path
        text = re.sub(
            r"`(?:\.\./)*(?:include/)?(libliui/[A-Za-z0-9_/.-]+)`",
            lambda m: f"`{self.inc_prefix}/{m.group(1)}`",
            text)
        # 4) LAP helper CLI path
        text = text.replace("scripts/lap", self.lap_path)
        return text


def build_local_readme(doc_prefix: str, inc_prefix: str, license_prefix: str, lap_path: str) -> str:
    return f"""# libliui 系统包本地开发指南（离线入口）

> 本文件随 `libliui` Arch 系统包安装到 `{doc_prefix}/README.md`。所有文档、头文件与示例链接均为**本机绝对路径**——LLM / Agent 无需访问 GitHub 即可获取开发所需的契约、索引与可编译示例。

## 1. 编译与链接硬规则（先看这里）

- **语言标准**：C 公开头（`*.h`）为纯 C11 ABI；C++ 封装（`*.hpp`）与 CMake `PUBLIC` 头需要 **C++26**。
  - CMake（推荐）：`find_package(libliui CONFIG REQUIRED)` 后链接 `libliui::<模块>`，target 自带 `cxx_std_26` 与头路径，无需手写 `-std=`。
  - **pkg-config / 直接 clang++**：`.pc` 的 `Cflags` 只含 `-I`（刻意不塞 `-std` 以免破坏纯 C 项目）。**C++ 手动编译必须显式加 `-std=c++26`**，例如：

    ```sh
    # C++ 程序（注意 -std=c++26 不可省略；双 lib 库名 -llibliui_core 对应 liblibliui_core.so）
    clang++ -std=c++26 -march=x86-64-v3 main.cpp $(pkg-config --cflags --libs libliui_core libliui_log) -o app

    # C11 程序
    clang -std=c11 main.c $(pkg-config --cflags --libs libliui_core) -o app_c
    ```

- **双 `lib` 库名**：`.so` 文件名形如 `liblibliui_<模块>.so`（位于 `/usr/lib` 或安装前缀 `lib` 下，双 `lib` 前缀），链接旗标写作 `-llibliui_<模块>`（pkg-config 与 CMake target 已自动处理）。
- **本包范围**：共享库模式（`LIBLIUI_BUILD_STATIC=OFF`），安装全部 **34 个公共模块共享库**（含 `log`、`image`、`net`、`unix`/`unixd`、`desktop`、`tray`、`icons`、`clipboard`、完整 `media_*` 与 `ui_calendar`（内置静态链接 `tyme4cpp` fork）、`ui_file_picker`）。**未安装静态 `.a` 库**（请勿使用 `libliui::*_static` target 或 `*_static.pc`）。
- 运行时依赖（`libpng`、`curl`、`libei`、`libpipewire`、`libsndfile`、`taglib`、`libsecret`、`nlohmann-json`、`pkgconf` 等）已随包声明在 `depends`。

## 2. 常用模块映射速查（头目录 · CMake target · pkg-config · 共享库）

| 功能 | 头文件目录 | CMake target | `.pc` 名称 | `.so` |
| --- | --- | --- | --- | --- |
| 核心窗口/事件/剪贴板 | `{inc_prefix}/libliui/core/` | `libliui::core` | `libliui_core` | `liblibliui_core.so` |
| 共享异步日志总线 | `{inc_prefix}/libliui/core/log.h` | `libliui::log` | `libliui_log` | `liblibliui_log.so` |
| 即时模式 UI 控件/主题 | `{inc_prefix}/libliui/ui/` | `libliui::ui` | `libliui_ui` | `liblibliui_ui.so` |
| 传统日历（内置 tyme） | `{inc_prefix}/libliui/ui/calendar.h` | `libliui::ui_calendar` | `libliui_ui_calendar` | `liblibliui_ui_calendar.so` |
| 自绘文件选择器 | `{inc_prefix}/libliui/ui/file_picker.h` | `libliui::ui_file_picker` | `libliui_ui_file_picker` | `liblibliui_ui_file_picker.so` |
| 巽为风（Xun）JSON/样式引擎 | `{inc_prefix}/libliui/xun.hpp`、`xun_json.hpp`、`{inc_prefix}/libliui/ui/xun.h` | `libliui::ui`（或 header-only 部分） | `libliui_ui` | `liblibliui_ui.so` |
| World/Agency/LAP 内核 | `{inc_prefix}/libliui/agency/` | `libliui::agency` | `libliui_agency` | `liblibliui_agency.so` |
| 宿主组合根（含 render.snapshot 快照组件） | `{inc_prefix}/libliui/agency_host/` | `libliui::agency_host` | `libliui_agency_host` | `liblibliui_agency_host.so` |
| UI → Agency 投影 / Canvas Agency | `{inc_prefix}/libliui/ui_agency/`、`canvas_agency/` | `libliui::ui_agency` / `libliui::canvas_agency` | `libliui_ui_agency` / `libliui_canvas_agency` | 同名 `liblibliui_*.so` |
| UNIX / PTY / 进程 / 日志查询 | `{inc_prefix}/libliui/unix/` | `libliui::unix` | `libliui_unix` | `liblibliui_unix.so` |
| 网络 HTTP | `{inc_prefix}/libliui/net/` | `libliui::net` | `libliui_net` | `liblibliui_net.so` |
| PNG 图像编解码 | `{inc_prefix}/libliui/image/` | `libliui::image` | `libliui_image` | `liblibliui_image.so` |
| 桌面捕获/输入控制 | `{inc_prefix}/libliui/desktop/` | `libliui::desktop` | `libliui_desktop` | `liblibliui_desktop.so` |
| 托盘 / 后台剪贴板 / 图标 | `tray/`、`clipboard/`、`icons/` | `libliui::tray` 等 | `libliui_tray` 等 | 同名 `liblibliui_*.so` |

完整 pkg-config 模块列表可在安装后用 `pkg-config --list-all | grep libliui` 查询，或直接读 `{doc_prefix}/docs/MODULES.md`。

## 3. 本机离线入口（绝对路径，直接用 read 工具读取）

- **包内索引**：`{doc_prefix}/llms.txt`（只含本包已安装文档，链接全部为绝对路径）
- **全量 C ABI 符号与头文件索引**：`{doc_prefix}/docs/LLM-API-INDEX.md`
- **常用词表与配方**：`{doc_prefix}/docs/LLM-LEXICON.md`、`{doc_prefix}/docs/LLM-RECIPES.md`
- **巽为风解析/布局引擎契约**：`{doc_prefix}/docs/XUN-JSON.md` 与 `{doc_prefix}/docs/XUN-WEI-FENG-STYLE.md`
- **协议规范**：`{doc_prefix}/docs/AGENCY-PROTOCOL.md`（LAP `libliui-agency/0.3`）、`{doc_prefix}/docs/UNIXD.md`（unixd JUN2）
- **ABI 规则**：`{doc_prefix}/docs/ABI-POLICY.md`
- **可直接编译的最小示例源码**：`{doc_prefix}/examples/`（含独立 `CMakeLists.txt`；建议先 `cp -r {doc_prefix}/examples /tmp/my-libliui-demo` 再构建）
- **LAP 本地客户端与调试 CLI**：`{lap_path}`（Python 标准库脚本，子命令 `run`/`probe`/`call`/`session`/`capture`/`stop`/`debug`；用法 `{lap_path} --help`）
- **许可证与第三方许可文本**：`{license_prefix}/LICENSE`、`{license_prefix}/NOTICE.md` 及子目录。
"""


def build_examples_cmake() -> str:
    lines = [
        "cmake_minimum_required(VERSION 3.25)",
        "project(libliui_local_examples LANGUAGES C CXX)",
        "set(CMAKE_CXX_STANDARD 26)",
        "set(CMAKE_CXX_STANDARD_REQUIRED ON)",
        "set(CMAKE_C_STANDARD 11)",
        "set(CMAKE_C_STANDARD_REQUIRED ON)",
        "find_package(Threads REQUIRED)",
        "find_package(libliui CONFIG REQUIRED)",
        "find_package(nlohmann_json CONFIG REQUIRED)",
        "",
    ]
    for idx, (rel, targets, _cxx) in enumerate(EXAMPLES):
        tname = "ex_" + rel.split("/")[0].replace("-", "_")
        lines.append(f"add_executable({tname} {rel})")
        libs = " ".join(targets) + " Threads::Threads nlohmann_json::nlohmann_json"
        lines.append(f"target_link_libraries({tname} PRIVATE {libs})")
    return "\n".join(lines) + "\n"


def local_target_exists(target: str, destdir: str, doc_prefix: str, out_dir: Path) -> bool:
    clean = target.split("#", 1)[0]
    if not clean.startswith("/"):
        return True
    if clean.startswith(doc_prefix + "/") or clean == doc_prefix:
        rel = clean[len(doc_prefix):].lstrip("/")
        return (out_dir / rel).exists() or (out_dir / rel).is_dir()
    base = Path(destdir) if destdir else Path("/")
    return (base / clean.lstrip("/")).exists()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True, type=Path)
    ap.add_argument("--out-dir", required=True, type=Path)
    ap.add_argument("--destdir", default="")
    ap.add_argument("--doc-prefix", required=True)
    ap.add_argument("--inc-prefix", required=True)
    ap.add_argument("--lib-prefix", default="/usr/lib")
    ap.add_argument("--license-prefix", required=True)
    ap.add_argument("--lap-path", required=True)
    args = ap.parse_args()

    out: Path = args.out_dir
    out.mkdir(parents=True, exist_ok=True)
    (out / "docs").mkdir(parents=True, exist_ok=True)
    rw = Rewriter(args.src, args.doc_prefix, args.inc_prefix, args.license_prefix, args.lap_path)

    # 1. 26 curated docs with rewritten absolute links
    for name in DOCS:
        raw = (args.src / "docs" / name).read_text(encoding="utf-8")
        (out / "docs" / name).write_text(rw.rewrite_text(raw), encoding="utf-8")

    # 2. Local README & llms.txt
    (out / "README.md").write_text(
        build_local_readme(args.doc_prefix, args.inc_prefix, args.license_prefix, args.lap_path),
        encoding="utf-8")

    src_llms = (args.src / "llms.txt").read_text(encoding="utf-8").splitlines()
    out_lines: list[str] = []
    for line in src_llms:
        if line.startswith("- [AGENTS.md]"):
            out_lines.append(f"- [{args.doc_prefix}/README.md]({args.doc_prefix}/README.md): 系统包本地编译规则、模块映射与离线入口")
            continue
        if line.startswith("- [README.md]"):
            continue
        if line.startswith("- "):
            # Keep bullet only if every local link target is a packaged doc or external URL
            links = re.findall(r"\]\(([^)\s#]+)(#[^)]*)?\)", line)
            drop = False
            for u, _ in links:
                if u.startswith(("http://", "https://")):
                    continue
                resolved = posixpath.normpath(posixpath.join("docs", u)) if not u.startswith("docs/") and not u.startswith("include/") and not u.endswith("llms.txt") and "/" not in u else posixpath.normpath(u)
                if u.startswith("docs/"):
                    name = u[len("docs/"):]
                    if "/" in name or name not in DOCS_SET:
                        drop = True
                elif not (u == "llms.txt" or "include/libliui/" in u):
                    # AGENTS.md, IMPLEMENTATION-STATUS.md (in docs root relative), etc.
                    if "/" not in u and u.endswith(".md") and u[:-3] not in DOCS_SET:
                        drop = True
                    elif u.startswith(("AGENTS.md", "history/", "../")):
                        drop = True
            if drop:
                continue
            out_lines.append(rw.rewrite_text(line))
        else:
            out_lines.append(rw.rewrite_text(line))

    header_note = (
        f"> **系统包本地索引（自动适配）**：本文件位于 `{args.doc_prefix}/llms.txt`，仅列出随包安装到本机 `{args.doc_prefix}/docs/` 的离线文档，所有链接均已改写为本机绝对路径（可直接传给 read 工具读取，无需 GitHub）。未随包安装的仓库治理/历史文档链接已省略。编译与模块映射先看 `{args.doc_prefix}/README.md`。\n\n"
    )
    (out / "llms.txt").write_text(header_note + "\n".join(out_lines) + "\n", encoding="utf-8")

    # 3. Examples (9 compilable examples + shared common header + standalone CMakeLists)
    ex_root = out / "examples"
    for rel, _targets, _cxx in EXAMPLES:
        src_f = args.src / "examples" / rel
        dst_f = ex_root / rel
        dst_f.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src_f, dst_f)
    common_h = args.src / "examples/common/agency_frame_snapshot.hpp"
    if common_h.exists():
        (ex_root / "common").mkdir(parents=True, exist_ok=True)
        shutil.copy2(common_h, ex_root / "common/agency_frame_snapshot.hpp")
    (ex_root / "CMakeLists.txt").write_text(build_examples_cmake(), encoding="utf-8")
    lap_readme = args.src / "examples/lap-starter/README.md"
    if lap_readme.exists():
        shutil.copy2(lap_readme, ex_root / "lap-starter/README.md")
        # Rewrite README links too
        p = ex_root / "lap-starter/README.md"
        p.write_text(rw.rewrite_text(p.read_text(encoding="utf-8")), encoding="utf-8")

    # 4. Self-check: zero broken local links/paths in generated docs
    inc_root = args.inc_prefix.rstrip("/")
    share_root = args.license_prefix.rstrip("/") + "/../.."  # not used directly
    allowed_prefixes = (
        inc_root, args.doc_prefix.rstrip("/"), args.license_prefix.rstrip("/"),
        args.lib_prefix.rstrip("/"), args.lap_path.rstrip("/"),
    )
    broken: list[str] = []
    checked = 0
    for doc in list(out.rglob("*.md")) + [out / "llms.txt"]:
        text = doc.read_text(encoding="utf-8")
        candidates = re.findall(r"\]\((/[^\s)#]+)", text) + LOCAL_ABS_RE.findall(text)
        for c in candidates:
            clean = c.rstrip(".,;")
            if "*" in clean or "?" in clean or "<" in clean or "(" in clean:
                continue
            if not clean.startswith(allowed_prefixes):
                continue
            checked += 1
            if not local_target_exists(clean, args.destdir, args.doc_prefix, out):
                broken.append(f"{doc.name} -> {clean}")

    if broken:
        print("BROKEN LOCAL PATHS IN SYSTEM DOCS:", file=os.sys.stderr)
        for b in broken[:30]:
            print("  " + b, file=os.sys.stderr)
        return 1

    print(f"installed {len(DOCS)} docs, llms.txt, README.md, examples; verified {checked} local paths OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
