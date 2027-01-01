"""Isolated kwin_wayland --virtual sandbox for tests.

Never touches the user's desktop compositor or socket:
- removes WAYLAND_DISPLAY, WAYLAND_SOCKET, DISPLAY, XAUTHORITY from the KWin env;
- uses a private XDG_RUNTIME_DIR and unique socket name (no stale .lock collisions);
- isolates KWin XDG config/cache/state directories;
- cleans up by SIGTERM -> SIGKILL on its own process group and removes only its
  own mkdtemp directory.

ensure_isolated_display() re-execs the current test script inside a fresh sandbox
unless JING_TEST_USE_CURRENT_DISPLAY=1 is explicitly set by the user.
"""

from __future__ import annotations

import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path

_DISPLAY_VARS = (
    "WAYLAND_DISPLAY",
    "WAYLAND_SOCKET",
    "DISPLAY",
    "XAUTHORITY",
)


class KwinSandboxUnavailable(RuntimeError):
    pass


def clean_display_env(base: dict[str, str] | None = None) -> dict[str, str]:
    env = dict(os.environ if base is None else base)
    for key in _DISPLAY_VARS:
        env.pop(key, None)
    if not env.get("DBUS_SESSION_BUS_ADDRESS"):
        bus = Path(f"/run/user/{os.getuid()}/bus")
        if bus.exists():
            env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={bus}"
    return env


class VirtualKWinSandbox:
    def __init__(self, width: int = 1800, height: int = 1150,
                 start_timeout: float = 15.0):
        self.width = width
        self.height = height
        self.start_timeout = start_timeout
        self.dir = ""
        self.runtime_dir = ""
        self.sock_name = ""
        self.socket_path = ""
        self.process: subprocess.Popen | None = None
        self._log_file = None
        self.log_path = ""

    def __enter__(self) -> "VirtualKWinSandbox":
        if shutil.which("kwin_wayland") is None:
            raise KwinSandboxUnavailable("kwin_wayland is not installed")
        self.dir = tempfile.mkdtemp(prefix="libliui-kwin-sb-")
        base = Path(self.dir)
        rt = base / "run"
        rt.mkdir(mode=0o700)
        os.chmod(rt, 0o700)
        self.runtime_dir = str(rt)
        for sub in ("config", "cache", "state"):
            (base / sub).mkdir(mode=0o700, exist_ok=True)
        self.sock_name = f"libliui-sb-{os.getpid()}-{uuid.uuid4().hex[:8]}"
        self.socket_path = str(rt / self.sock_name)
        self.log_path = str(base / "kwin.log")

        env = clean_display_env()
        env["XDG_RUNTIME_DIR"] = self.runtime_dir
        env["XDG_CONFIG_HOME"] = str(base / "config")
        env["XDG_CACHE_HOME"] = str(base / "cache")
        env["XDG_STATE_HOME"] = str(base / "state")

        cmd = [
            "kwin_wayland",
            "--virtual",
            "--width",
            str(self.width),
            "--height",
            str(self.height),
            "-s",
            self.sock_name,
            "--no-lockscreen",
            "--no-global-shortcuts",
            "--no-kactivities",
        ]
        self._log_file = open(self.log_path, "wb")
        try:
            self.process = subprocess.Popen(
                cmd,
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=self._log_file,
                stderr=subprocess.STDOUT,
                start_new_session=True,
            )
            deadline = time.monotonic() + self.start_timeout
            while time.monotonic() < deadline:
                if self.process.poll() is not None:
                    raise RuntimeError(
                        f"virtual KWin exited early rc={self.process.returncode}: "
                        + self.log_tail()
                    )
                if Path(self.socket_path).exists():
                    probe = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    probe.settimeout(0.2)
                    try:
                        probe.connect(self.socket_path)
                        probe.close()
                        # Brief grace for shell initialization.
                        time.sleep(0.2)
                        return self
                    except OSError:
                        probe.close()
                time.sleep(0.05)
            raise RuntimeError(
                "virtual KWin did not become ready in time: " + self.log_tail()
            )
        except Exception:
            self.__exit__(None, None, None)
            raise

    def log_tail(self, limit: int = 2000) -> str:
        try:
            text = Path(self.log_path).read_text(encoding="utf-8", errors="replace")
            return text[-limit:]
        except OSError:
            return ""

    def child_display_env(self) -> dict[str, str]:
        return {
            "WAYLAND_DISPLAY": self.sock_name,
            "XDG_RUNTIME_DIR": self.runtime_dir,
        }

    def wrapped_env(self, base: dict[str, str] | None = None) -> dict[str, str]:
        env = clean_display_env(base)
        env.update(self.child_display_env())
        return env

    def assert_process_on_sandbox(self, pid: int) -> dict[str, str]:
        penv: dict[str, str] = {}
        deadline = time.monotonic() + 2.0
        while time.monotonic() < deadline:
            raw = Path(f"/proc/{pid}/environ").read_bytes()
            penv = {}
            for item in raw.split(b"\x00"):
                if b"=" in item:
                    k, v = item.split(b"=", 1)
                    penv[k.decode("utf-8", "replace")] = v.decode("utf-8", "replace")
            if penv.get("WAYLAND_DISPLAY"):
                break
            time.sleep(0.02)
        assert penv.get("WAYLAND_DISPLAY") == self.sock_name, (
            f"process {pid} WAYLAND_DISPLAY={penv.get('WAYLAND_DISPLAY')!r} "
            f"!= sandbox {self.sock_name!r}"
        )
        assert penv.get("XDG_RUNTIME_DIR") == self.runtime_dir, (
            f"process {pid} XDG_RUNTIME_DIR mismatch: {penv.get('XDG_RUNTIME_DIR')!r}"
        )
        return penv

    def __exit__(self, exc_type, exc, tb) -> None:
        if self.process is not None:
            proc = self.process
            self.process = None
            if proc.poll() is None:
                try:
                    os.killpg(proc.pid, signal.SIGTERM)
                except (ProcessLookupError, PermissionError):
                    try:
                        proc.terminate()
                    except OSError:
                        pass
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    try:
                        os.killpg(proc.pid, signal.SIGKILL)
                    except (ProcessLookupError, PermissionError):
                        try:
                            proc.kill()
                        except OSError:
                            pass
                    try:
                        proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        pass
        if self._log_file is not None:
            try:
                self._log_file.close()
            except OSError:
                pass
            self._log_file = None
        if self.dir:
            shutil.rmtree(self.dir, ignore_errors=True)


def ensure_isolated_display() -> None:
    """Default entry guard for GUI tests.

    - Default: re-exec this script inside a fresh VirtualKWinSandbox and exit with
      the inner script's return code (Skipped output propagates unchanged).
    - Explicit opt-in to current desktop: JING_TEST_USE_CURRENT_DISPLAY=1.
    - Missing kwin_wayland: print SKIP: and exit 0 (CTest marks Skipped).
    """
    if os.environ.get("JING_TEST_USE_CURRENT_DISPLAY") == "1":
        return
    if os.environ.get("JING_TEST_IN_KWIN_SANDBOX") == "1":
        return
    if shutil.which("kwin_wayland") is None:
        print("SKIP: kwin_wayland not installed for isolated GUI sandbox")
        sys.exit(0)
    try:
        with VirtualKWinSandbox() as sb:
            env = sb.wrapped_env()
            env["JING_TEST_IN_KWIN_SANDBOX"] = "1"
            env["JING_TEST_SANDBOX_SOCKET"] = sb.socket_path
            env["JING_TEST_SANDBOX_SOCK_NAME"] = sb.sock_name
            env["JING_TEST_SANDBOX_RUNTIME_DIR"] = sb.runtime_dir
            script = os.path.abspath(sys.argv[0])
            proc = subprocess.Popen(
                [sys.executable, script, *sys.argv[1:]],
                env=env,
                stdin=subprocess.DEVNULL,
            )
            try:
                rc = proc.wait()
            except BaseException:
                try:
                    proc.kill()
                    proc.wait(timeout=5)
                except Exception:
                    pass
                raise
    except KwinSandboxUnavailable as error:
        print(f"SKIP: {error}")
        sys.exit(0)
    sys.exit(rc)


def ensure_isolated_atspi_display() -> None:
    """Isolated Wayland + private D-Bus session + private AT-SPI registry sandbox.    Default: re-execs this script inside a fresh VirtualKWinSandbox wrapped in
    dbus-run-session (AT-SPI bus/registry auto-activated via D-Bus services), so
    tests never touch the user session bus, user AT-SPI registry, or desktop.
    """
    if os.environ.get("JING_TEST_USE_CURRENT_DISPLAY") == "1":
        return
    if os.environ.get("JING_TEST_IN_ATSPI_SANDBOX") == "1":
        return
    if shutil.which("kwin_wayland") is None or shutil.which("dbus-run-session") is None:
        print("SKIP: kwin_wayland or dbus-run-session missing for isolated AT-SPI sandbox")
        sys.exit(0)
    try:
        with VirtualKWinSandbox() as sb:
            env = sb.wrapped_env()
            env.pop("DBUS_SESSION_BUS_ADDRESS", None)
            env["JING_TEST_IN_ATSPI_SANDBOX"] = "1"
            env["XDG_RUNTIME_DIR"] = sb.runtime_dir
            script = os.path.abspath(sys.argv[0])
            proc = subprocess.Popen(
                ["dbus-run-session", "--", sys.executable, script, *sys.argv[1:]],
                env=env, stdin=subprocess.DEVNULL,
            )
            try:
                rc = proc.wait(timeout=90)
            except BaseException:
                try:
                    proc.kill()
                    proc.wait(timeout=5)
                except Exception:
                    pass
                raise
    except KwinSandboxUnavailable as error:
        print(f"SKIP: {error}")
        sys.exit(0)
    sys.exit(rc)
