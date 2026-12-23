#!/usr/bin/env python3
"""Protocol and local peer-credential acceptance for libliui-unixd."""

from __future__ import annotations

import base64
import json
import os
import re
import shlex
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import time


def connect_with_retry(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(3)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.03)
    raise TimeoutError(f"no Unix socket listener at {path}")


def call(sock: socket.socket, request: dict) -> dict:
    sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
    stream = sock.makefile("r", encoding="utf-8", newline="\n")
    line = stream.readline()
    if not line:
        raise RuntimeError("unixd connection closed")
    response = json.loads(line)
    if not response.get("ok"):
        raise RuntimeError(f"unixd error: {response}")
    return response


def raw_call(sock: socket.socket, request: dict) -> dict | None:
    """Send one request and return the response, or None if the peer closed."""
    sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
    stream = sock.makefile("r", encoding="utf-8", newline="\n")
    try:
        line = stream.readline()
    finally:
        stream.close()
    if not line:
        return None
    return json.loads(line)


def thread_count(pid: int) -> int | None:
    try:
        with open(f"/proc/{pid}/status", encoding="utf-8",
                  errors="replace") as stream:
            for line in stream:
                if line.startswith("Threads:"):
                    return int(line.split()[1])
    except (OSError, ValueError, IndexError):
        return None
    return None


def call_stream(sock: socket.socket, request: dict) -> tuple[list[dict], dict]:
    sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
    stream = sock.makefile("r", encoding="utf-8", newline="\n")
    events: list[dict] = []
    try:
        while True:
            line = stream.readline()
            if not line:
                raise RuntimeError("unixd connection closed during stream")
            response = json.loads(line)
            if "event" in response:
                events.append(response)
                continue
            if not response.get("ok"):
                raise RuntimeError(f"unixd stream error: {response}")
            return events, response
    finally:
        stream.close()


def check_sigchld_ignored(daemon: str, directory: str) -> bool:
    """The service inherits SIG_IGN and must report waitpid(ECHILD)."""
    path = os.path.join(directory, "unixd-sigchld.sock")

    def ignore_sigchld() -> None:
        signal.signal(signal.SIGCHLD, signal.SIG_IGN)

    process = None
    sock = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            preexec_fn=ignore_sigchld,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        hello = call(
            sock, {"op": "hello", "protocol": "libliui-unix/0.1"}
        )
        if not hello["result"].get("protocol"):
            print("SIGCHLD unixd hello failed", file=sys.stderr)
            return False
        started = call(
            sock,
            {
                "op": "shell.start",
                "command": "exit 7",
                "timeout_ms": 5000,
                "tty": True,
            },
        )["result"]
        job_id = started.get("job_id")
        if not job_id:
            print(f"shell.start without wait failed: {started}",
                  file=sys.stderr)
            return False
        finished = None
        for _ in range(80):
            polled = call(
                sock,
                {
                    "op": "shell.poll",
                    "job_id": job_id,
                    "wait_ms": 100,
                    "max_events": 1000,
                },
            )["result"]
            if polled.get("finished"):
                finished = polled
                break
        if finished is None or "wait" not in str(
            finished.get("error", "")
        ):
            print(
                "unixd ignored SIGCHLD but reported no wait failure: "
                f"{finished}",
                file=sys.stderr,
            )
            return False
        return True
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"SIGCHLD regression failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


def check_shutdown_cleans_sessions(
    daemon: str, directory: str
) -> bool:
    """SIGTERM must stop running session children, even with a live owner."""
    path = os.path.join(directory, "unixd-shutdown.sock")
    process = None
    sock = None
    child_pid = 0
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
        started = call(
            sock,
            {
                "op": "shell.start",
                "command": "sleep 60",
                "timeout_ms": 60000,
                "stdin": False,
            },
        )["result"]
        job_id = started.get("job_id")
        if not job_id:
            print(f"shutdown shell.start failed: {started}",
                  file=sys.stderr)
            return False
        for _ in range(50):
            polled = call(
                sock,
                {
                    "op": "shell.poll",
                    "job_id": job_id,
                    "wait_ms": 100,
                    "max_events": 1000,
                },
            )["result"]
            child_pid = int(polled.get("pid", 0))
            if child_pid > 0:
                break
        if child_pid <= 0:
            print("shutdown shell.start reported no pid", file=sys.stderr)
            return False
        # Keep sock open so owner-disconnect cleanup cannot hide an
        # unhandled daemon shutdown.
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            print("unixd did not exit after SIGTERM", file=sys.stderr)
            return False
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                os.kill(child_pid, 0)
            except ProcessLookupError:
                child_pid = 0
                return True
            except PermissionError:
                child_pid = 0
                return True
            time.sleep(0.05)
        print(
            f"unixd shutdown left session pid {child_pid} running",
            file=sys.stderr,
        )
        return False
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"shutdown regression failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)
        if child_pid > 0:
            try:
                os.kill(child_pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            except PermissionError:
                pass


def check_shutdown_cancels_run(
    daemon: str, directory: str
) -> bool:
    """SIGTERM must cancel a synchronous shell.run before joining clients."""
    path = os.path.join(directory, "unixd-shutdown-run.sock")
    pid_path = os.path.join(directory, "unixd-run.pid")
    process = None
    sock = None
    child_pid = 0
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
        command = "/bin/sh -c " + shlex.quote(
            f"echo $$ > {shlex.quote(pid_path)}; exec sleep 60"
        )
        sock.sendall(
            (
                json.dumps(
                    {
                        "op": "shell.run",
                        "command": command,
                        "timeout_ms": 60000,
                    }
                )
                + "\n"
            ).encode("utf-8")
        )
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                with open(pid_path, encoding="utf-8") as stream:
                    child_pid = int(stream.read().strip())
            except (OSError, ValueError):
                time.sleep(0.05)
                continue
            break
        if child_pid <= 0:
            print("shutdown shell.run did not report a pid", file=sys.stderr)
            return False
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            print("unixd did not cancel shell.run on SIGTERM",
                  file=sys.stderr)
            return False
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                os.kill(child_pid, 0)
            except (ProcessLookupError, PermissionError):
                child_pid = 0
                return True
            time.sleep(0.05)
        print(
            f"unixd shutdown left shell.run pid {child_pid} running",
            file=sys.stderr,
        )
        return False
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"shutdown run regression failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)
        if child_pid > 0:
            try:
                os.kill(child_pid, signal.SIGKILL)
            except OSError:
                pass


def check_finished_session_ttl(
    daemon: str, directory: str
) -> bool:
    """An unpolled finished session must expire while its owner is alive."""
    path = os.path.join(directory, "unixd-ttl.sock")
    env = os.environ.copy()
    env["LIBLIUI_UNIXD_SESSION_TTL_MS"] = "100"
    process = None
    sock = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
        started = call(
            sock,
            {
                "op": "shell.start",
                "command": "true",
                "timeout_ms": 5000,
                "stdin": False,
            },
        )["result"]
        job_id = started.get("job_id")
        if not job_id:
            print(f"TTL shell.start failed: {started}", file=sys.stderr)
            return False
        # Do not poll it: finish + TTL + at least one sweep must expire it.
        time.sleep(0.8)
        try:
            call(
                sock,
                {
                    "op": "shell.poll",
                    "job_id": job_id,
                    "wait_ms": 0,
                    "max_events": 1000,
                },
            )
        except RuntimeError as error:
            if "unknown shell session" in str(error):
                return True
            print(f"TTL poll failed unexpectedly: {error}",
                  file=sys.stderr)
            return False
        print(
            f"finished session {job_id} survived its TTL",
            file=sys.stderr,
        )
        return False
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"TTL regression failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                process.wait(timeout=5)


def check_client_limit(daemon: str, directory: str) -> bool:
    """Reject connections beyond the configured live-client limit."""
    path = os.path.join(directory, "unixd-clients.sock")
    env = os.environ.copy()
    env["LIBLIUI_UNIXD_MAX_CLIENTS"] = "2"
    process = None
    sockets: list[socket.socket] = []
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        for _ in range(2):
            sock = connect_with_retry(path, time.monotonic() + 5)
            call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
            sockets.append(sock)
        third = connect_with_retry(path, time.monotonic() + 5)
        sockets.append(third)
        # The daemon rejects an over-limit connection as soon as it accepts
        # it, before reading a request. Read that error directly; sending a
        # hello first can race the server's close and raise BrokenPipe.
        stream = third.makefile("r", encoding="utf-8", newline="\n")
        try:
            line = stream.readline()
        finally:
            stream.close()
        try:
            response = json.loads(line) if line else None
        except json.JSONDecodeError:
            response = None
        if (
            response is None
            or response.get("ok") is not False
            or "too many unixd clients" not in str(response.get("error", ""))
        ):
            print(
                f"client limit did not reject the extra connection: {response}",
                file=sys.stderr,
            )
            return False
        sockets[0].close()
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            candidate = connect_with_retry(
                path, time.monotonic() + 5
            )
            try:
                response = raw_call(
                    candidate,
                    {"op": "hello", "protocol": "libliui-unix/0.1"},
                )
            except (BrokenPipeError, ConnectionResetError):
                # The server may still be releasing the closed slot and
                # reject this candidate before reading its hello.
                response = None
            if response is not None and response.get("ok") is True:
                sockets[0] = candidate
                return True
            candidate.close()
            time.sleep(0.05)
        print("closing a client did not free the connection slot",
              file=sys.stderr)
        return False
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"client limit regression failed: {error}", file=sys.stderr)
        return False
    finally:
        for sock in sockets:
            try:
                sock.close()
            except OSError:
                pass
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


def check_open_file_limit(daemon: str, directory: str) -> bool:
    """Reject extra file handles beyond LIBLIUI_UNIXD_MAX_OPEN_FILES."""
    path = os.path.join(directory, "unixd-files.sock")
    env = os.environ.copy()
    env["LIBLIUI_UNIXD_MAX_OPEN_FILES"] = "2"
    process = None
    sock = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
        sample = os.path.join(directory, "open-limit-sample")
        with open(sample, "w", encoding="utf-8") as handle:
            handle.write("x")
        handles = []
        for _ in range(2):
            handles.append(
                call(sock, {"op": "file.open", "path": sample, "flags": 1})[
                    "result"
                ]["handle"]
            )
        rejected = raw_call(
            sock, {"op": "file.open", "path": sample, "flags": 1}
        )
        if (
            rejected is None
            or rejected.get("ok") is not False
            or "too many open file handles"
            not in str(rejected.get("error", ""))
        ):
            print(
                f"open file limit did not reject extra handle: {rejected}",
                file=sys.stderr,
            )
            return False
        call(sock, {"op": "file.close", "handle": handles[0]})
        replacement = raw_call(
            sock, {"op": "file.open", "path": sample, "flags": 1}
        )
        if replacement is None or not replacement.get("ok"):
            print(
                f"closing a handle did not free the slot: {replacement}",
                file=sys.stderr,
            )
            return False
        return True
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"open file limit check failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


def check_send_timeout(daemon: str, directory: str) -> bool:
    """A client that stops reading must lose its connection after send timeout."""
    path = os.path.join(directory, "unixd-send-timeout.sock")
    env = os.environ.copy()
    env["LIBLIUI_UNIXD_SEND_TIMEOUT_MS"] = "100"
    process = None
    sock = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
        before = thread_count(process.pid)
        if before is None or before < 2:
            print(f"cannot observe unixd client thread: {before}",
                  file=sys.stderr)
            return False
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        sock.sendall(
            (
                json.dumps(
                    {
                        "op": "shell.run",
                        "command": "head -c 2097152 /dev/zero",
                        "timeout_ms": 5000,
                    }
                )
                + "\n"
            ).encode("utf-8")
        )
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            after = thread_count(process.pid)
            if after is not None and after < before:
                probe = connect_with_retry(path, time.monotonic() + 5)
                call(probe, {"op": "hello",
                             "protocol": "libliui-unix/0.1"})
                probe.close()
                return True
            time.sleep(0.05)
        print("unixd did not drop a client blocked on send",
              file=sys.stderr)
        return False
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"send-timeout regression failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


def check_token_auth(daemon: str, directory: str) -> bool:
    """Optional token gate must reject pre-auth operations."""
    path = os.path.join(directory, "unixd-token.sock")
    env = os.environ.copy()
    env["LIBLIUI_UNIXD_TOKEN"] = "test-token"
    process = None
    sock = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        denied = raw_call(sock, {"op": "environment"})
        if denied is None or denied.get("ok"):
            print("unixd allowed an operation before token auth",
                  file=sys.stderr)
            return False
        bad = raw_call(
            sock,
            {"op": "hello", "protocol": "libliui-unix/0.1",
             "token": "wrong-token"},
        )
        if bad is None or bad.get("ok"):
            print("unixd accepted a wrong token", file=sys.stderr)
            return False
        good = call(
            sock,
            {"op": "hello", "protocol": "libliui-unix/0.1",
             "token": "test-token"},
        )
        if not good["result"].get("protocol"):
            print("unixd rejected the configured token", file=sys.stderr)
            return False
        environment = call(sock, {"op": "environment"})
        if "Native Linux/UNIX environment." not in environment["result"]["text"]:
            print("unixd token-authorized environment failed",
                  file=sys.stderr)
            return False
        shell = call(
            sock,
            {"op": "shell.run",
             "command": "printf '%s' \"${LIBLIUI_UNIX_TOKEN:-}\"",
             "timeout_ms": 3000},
        )["result"]
        if shell.get("stdout_base64", ""):
            print("unixd leaked the token into a shell child",
                  file=sys.stderr)
            return False
        return True
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"unixd token auth test failed: {error}", file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


def check_malformed_requests(daemon: str, directory: str) -> bool:
    """Unknown/random request shapes must not corrupt the service."""
    path = os.path.join(directory, "unixd-fuzz.sock")
    process = None
    sock = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        sock = connect_with_retry(path, time.monotonic() + 5)
        call(sock, {"op": "hello", "protocol": "libliui-unix/0.1"})
        for _ in range(32):
            request = {
                "op": "fuzz-" + os.urandom(8).hex(),
                "value": os.urandom(24).hex(),
            }
            response = raw_call(sock, request)
            if response is None or response.get("ok"):
                print("unixd accepted an unknown fuzz operation",
                      file=sys.stderr)
                return False
        environment = call(sock, {"op": "environment"})
        if "Native Linux/UNIX environment." not in environment["result"]["text"]:
            print("unixd connection did not survive fuzz requests",
                  file=sys.stderr)
            return False
        return True
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"unixd malformed-request test failed: {error}",
              file=sys.stderr)
        return False
    finally:
        if sock is not None:
            sock.close()
        if process is not None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


def check_session_limit(daemon: str, directory: str) -> bool:
    """Refuse shell.start when the configured session cap is reached."""
    path = os.path.join(directory, "unixd-sessions.sock")
    env = os.environ.copy()
    env["LIBLIUI_UNIXD_MAX_SESSIONS"] = "2"
    process = None
    owner = None
    try:
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        owner = connect_with_retry(path, time.monotonic() + 5)
        call(owner, {"op": "hello", "protocol": "libliui-unix/0.1"})
        job_ids: list[str] = []
        for _ in range(2):
            started = call(
                owner,
                {
                    "op": "shell.start",
                    "command": "sleep 30",
                    "timeout_ms": 30000,
                    "stdin": False,
                },
            )["result"]
            job_id = started.get("job_id")
            if (
                not isinstance(job_id, str)
                or re.fullmatch(r"session-[0-9a-f]{32}", job_id) is None
                or job_id in job_ids
            ):
                print(f"session cap setup failed: {started}", file=sys.stderr)
                return False
            job_ids.append(job_id)
        response = raw_call(
            owner,
            {
                "op": "shell.start",
                "command": "true",
                "timeout_ms": 5000,
                "stdin": False,
            },
        )
        if (
            response is None
            or response.get("ok") is not False
            or "too many unixd sessions" not in str(response.get("error", ""))
        ):
            print(
                f"session limit did not reject the extra session: {response}",
                file=sys.stderr,
            )
            return False
        owner.close()
        owner = None
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            candidate = connect_with_retry(
                path, time.monotonic() + 5
            )
            call(candidate, {"op": "hello", "protocol": "libliui-unix/0.1"})
            response = raw_call(
                candidate,
                {
                    "op": "shell.start",
                    "command": "true",
                    "timeout_ms": 5000,
                    "stdin": False,
                },
            )
            candidate.close()
            if response is not None and response.get("ok") is True:
                return True
            time.sleep(0.05)
        print("closing the session owner did not free a slot",
              file=sys.stderr)
        return False
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"session limit regression failed: {error}", file=sys.stderr)
        return False
    finally:
        if owner is not None:
            try:
                owner.close()
            except OSError:
                pass
        if process is not None:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


def main() -> int:
    if len(sys.argv) not in (2, 3):
        print(
            "usage: test_unixd.py <libliui-unixd> [<unix-client-test>]",
            file=sys.stderr,
        )
        return 2
    with tempfile.TemporaryDirectory(prefix="libliui-unixd-") as directory:
        path = os.path.join(directory, "unix.sock")
        process = subprocess.Popen(
            [sys.argv[1], "--socket", path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        sock = None
        try:
            sock = connect_with_retry(path, time.monotonic() + 5)
            hello = call(
                sock,
                {"op": "hello", "protocol": "libliui-unix/0.1"},
            )["result"]
            if hello.get("protocol") != "libliui-unix/0.1":
                print(f"bad hello: {hello}", file=sys.stderr)
                return 1
            if "environment" not in hello.get("capabilities", []) or (
                "shell.run" not in hello.get("capabilities", [])
                or "file.open" not in hello.get("capabilities", [])
                or "file.canonical" not in hello.get("capabilities", [])
                or "file.rename" not in hello.get("capabilities", [])
                or "file.remove" not in hello.get("capabilities", [])
                or "directory.open" not in hello.get("capabilities", [])
            ):
                print(f"capabilities missing: {hello}", file=sys.stderr)
                return 1
            if hello.get("uid") != os.getuid():
                print(f"unexpected uid: {hello}", file=sys.stderr)
                return 1
            if "host.identity" not in hello.get("capabilities", []):
                print(f"host.identity capability missing: {hello}",
                      file=sys.stderr)
                return 1
            if (
                not isinstance(hello.get("host_id"), str)
                or not isinstance(hello.get("hostname"), str)
                or not isinstance(hello.get("boot_id"), str)
                or hello.get("host_id_source")
                not in ("machine-id", "hostname", "unknown")
            ):
                print(f"hello host identity fields missing: {hello}",
                      file=sys.stderr)
                return 1
            if hello.get("host_id") and "-" in hello["host_id"]:
                print(f"host_id not normalized: {hello}", file=sys.stderr)
                return 1
            mode = stat.S_IMODE(os.stat(path).st_mode)
            if mode != 0o600:
                print(f"unexpected socket mode: {oct(mode)}", file=sys.stderr)
                return 1

            fd_result = call(
                sock,
                {
                    "op": "shell.run",
                    "command": "/bin/sh -c 'ls -l /proc/$$/fd'",
                    "timeout_ms": 5000,
                },
            )["result"]
            fd_output = base64.b64decode(
                fd_result["stdout_base64"]
            ).decode("utf-8", errors="replace")
            if fd_result.get("exit_code") != 0 or "socket:[" in fd_output:
                print(
                    f"unixd leaked a socket fd to a shell child: {fd_output}",
                    file=sys.stderr,
                )
                return 1

            try:
                competing = subprocess.run(
                    [sys.argv[1], "--socket", path],
                    timeout=2,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                    check=False,
                )
            except subprocess.TimeoutExpired:
                print(
                    "a second unixd started on a live socket",
                    file=sys.stderr,
                )
                return 1
            if competing.returncode == 0:
                print(
                    "a second unixd exited successfully on a live socket",
                    file=sys.stderr,
                )
                return 1
            call(sock, {"op": "environment"})

            canonical_target = os.path.join(
                directory, "canonical-target"
            )
            canonical = call(
                sock,
                {
                    "op": "file.canonical",
                    "path": os.path.join(
                        directory, ".", "canonical-target"
                    ),
                },
            )["result"]["path"]
            if canonical != os.path.realpath(canonical_target):
                print(
                    f"file.canonical wrong: {canonical}",
                    file=sys.stderr,
                )
                return 1

            # Unknown flag bits (and flags=0) are rejected instead of being
            # silently ignored.
            for bad_flags in (0, 1 << 4, 1 | (1 << 20)):
                bad_open = raw_call(
                    sock,
                    {
                        "op": "file.open",
                        "path": canonical_target,
                        "flags": bad_flags,
                    },
                )
                if bad_open is None or bad_open.get("ok") is not False:
                    print(
                        f"file.open accepted unknown flags {bad_flags}: "
                        f"{bad_open}",
                        file=sys.stderr,
                    )
                    return 1

            # file.rename / file.remove: staging temp file -> chmod -> atomic
            # rename over the target, and idempotent cleanup on ENOENT.
            rename_from = os.path.join(directory, "rename-from")
            rename_to = os.path.join(directory, "rename-to")
            with open(rename_from, "w", encoding="utf-8") as handle:
                handle.write("staged")
            os.chmod(rename_from, 0o600)
            rename_response = raw_call(
                sock,
                {
                    "op": "file.rename",
                    "from": rename_from,
                    "to": rename_to,
                    "mode": 0o640,
                },
            )
            if (
                rename_response is None
                or not rename_response.get("ok")
                or os.path.exists(rename_from)
                or not os.path.exists(rename_to)
                or stat.S_IMODE(os.stat(rename_to).st_mode) != 0o640
                or open(rename_to, encoding="utf-8").read() != "staged"
            ):
                print(
                    f"file.rename wrong: {rename_response}",
                    file=sys.stderr,
                )
                return 1
            remove_response = raw_call(
                sock,
                {"op": "file.remove", "path": rename_to},
            )
            if (
                remove_response is None
                or not remove_response.get("ok")
                or os.path.exists(rename_to)
            ):
                print(
                    f"file.remove wrong: {remove_response}",
                    file=sys.stderr,
                )
                return 1
            missing_remove = raw_call(
                sock,
                {"op": "file.remove", "path": rename_to},
            )
            if (
                missing_remove is None
                or not missing_remove.get("ok")
            ):
                print(
                    f"file.remove ENOENT should be idempotent: "
                    f"{missing_remove}",
                    file=sys.stderr,
                )
                return 1

            environment = call(sock, {"op": "environment"})["result"]["text"]
            if "Native Linux/UNIX environment." not in environment:
                print("environment response missing header", file=sys.stderr)
                return 1

            shell = call(
                sock,
                {
                    "op": "shell.run",
                    "command": "printf daemon-ok",
                    "timeout_ms": 5000,
                },
            )["result"]
            stdout = base64.b64decode(shell["stdout_base64"]).decode("utf-8")
            if stdout != "daemon-ok" or shell.get("exit_code") != 0:
                print(f"shell result wrong: {shell}", file=sys.stderr)
                return 1

            events, streamed = call_stream(
                sock,
                {
                    "op": "shell.run.stream",
                    "command": "printf stream-ok; printf stream-err >&2",
                    "timeout_ms": 5000,
                },
            )
            pieces = {"stdout": "", "stderr": ""}
            for event in events:
                if event.get("event") != "shell.output":
                    print(f"unexpected event: {event}", file=sys.stderr)
                    return 1
                stream_name = event.get("stream")
                if stream_name not in pieces:
                    print(f"bad stream name: {event}", file=sys.stderr)
                    return 1
                pieces[stream_name] += base64.b64decode(
                    event["data_base64"]
                ).decode("utf-8")
            if (
                streamed["result"].get("exit_code") != 0
                or pieces != {"stdout": "stream-ok", "stderr": "stream-err"}
            ):
                print(
                    f"stream result wrong: {events} {streamed}",
                    file=sys.stderr,
                )
                return 1

            started = call(
                sock,
                {
                    "op": "shell.start",
                    "command": "cat",
                    "timeout_ms": 5000,
                    "stdin": True,
                },
            )["result"]
            job_id = started.get("job_id")
            if not job_id:
                print(f"shell.start returned no job_id: {started}", file=sys.stderr)
                return 1
            before_input = call(
                sock,
                {
                    "op": "shell.poll",
                    "job_id": job_id,
                    "wait_ms": 50,
                },
            )["result"]
            if before_input.get("finished"):
                print(f"shell session exited too early: {before_input}", file=sys.stderr)
                return 1
            wrote = call(
                sock,
                {
                    "op": "shell.input",
                    "job_id": job_id,
                    "data_base64": base64.b64encode(b"remote-stdin\n").decode(),
                    "eof": True,
                },
            )["result"]
            if wrote.get("written") != len(b"remote-stdin\n"):
                print(f"shell.input wrote wrong size: {wrote}", file=sys.stderr)
                return 1
            session_text = b""
            finished = None
            for _ in range(50):
                polled = call(
                    sock,
                    {
                        "op": "shell.poll",
                        "job_id": job_id,
                        "wait_ms": 100,
                    },
                )["result"]
                for event in polled.get("events", []):
                    if event.get("event") == "shell.output":
                        session_text += base64.b64decode(
                            event["data_base64"]
                        )
                if polled.get("finished"):
                    finished = polled
                    break
            if finished is None or b"remote-stdin" not in session_text:
                print(
                    f"shell session input/output wrong: {session_text} {finished}",
                    file=sys.stderr,
                )
                return 1
            signalled = call(
                sock,
                {
                    "op": "shell.start",
                    "command": "sleep 5",
                    "timeout_ms": 5000,
                    "stdin": False,
                },
            )["result"]
            sleep_id = signalled.get("job_id")
            if not sleep_id:
                print(f"shell.start sleep returned no job_id: {signalled}", file=sys.stderr)
                return 1
            for _ in range(50):
                ready = call(
                    sock,
                    {
                        "op": "shell.poll",
                        "job_id": sleep_id,
                        "wait_ms": 100,
                    },
                )["result"]
                if ready.get("pid"):
                    break
            else:
                print("shell session never reported pid", file=sys.stderr)
                return 1
            call(
                sock,
                {
                    "op": "shell.signal",
                    "job_id": sleep_id,
                    "signal": "TERM",
                },
            )
            sleep_finished = None
            for _ in range(50):
                polled = call(
                    sock,
                    {
                        "op": "shell.poll",
                        "job_id": sleep_id,
                        "wait_ms": 100,
                    },
                )["result"]
                if polled.get("finished"):
                    sleep_finished = polled
                    break
            if sleep_finished is None:
                print("shell.signal did not finish sleep", file=sys.stderr)
                return 1

            owner = connect_with_retry(path, time.monotonic() + 3)
            call(owner, {"op": "hello", "protocol": "libliui-unix/0.1"})
            owned_started = call(
                owner,
                {
                    "op": "shell.start",
                    "command": "sleep 60",
                    "timeout_ms": 60000,
                    "stdin": False,
                },
            )["result"]
            owned_id = owned_started.get("job_id")
            if not owned_id:
                print(
                    f"owner shell.start returned no job_id: "
                    f"{owned_started}",
                    file=sys.stderr,
                )
                owner.close()
                return 1
            owned_pid = 0
            for _ in range(50):
                polled = call(
                    owner,
                    {
                        "op": "shell.poll",
                        "job_id": owned_id,
                        "wait_ms": 100,
                        "max_events": 1000,
                    },
                )["result"]
                owned_pid = int(polled.get("pid", 0))
                if owned_pid > 0:
                    break
            owner.close()
            if owned_pid <= 0:
                print("owner shell.start reported no pid", file=sys.stderr)
                return 1
            deadline = time.monotonic() + 5
            still_alive = True
            while time.monotonic() < deadline:
                try:
                    os.kill(owned_pid, 0)
                except ProcessLookupError:
                    still_alive = False
                    break
                except PermissionError:
                    still_alive = False
                    break
                time.sleep(0.05)
            if still_alive:
                print(
                    f"disconnected session owner left pid {owned_pid} running",
                    file=sys.stderr,
                )
                return 1
            call(sock, {"op": "environment"})

            tty_started = call(
                sock,
                {
                    "op": "shell.start",
                    "command": "cat",
                    "timeout_ms": 5000,
                    "tty": True,
                },
            )["result"]
            tty_id = tty_started.get("job_id")
            if not tty_id:
                print(f"shell.start tty returned no job_id: {tty_started}", file=sys.stderr)
                return 1
            for _ in range(50):
                ready = call(
                    sock,
                    {
                        "op": "shell.poll",
                        "job_id": tty_id,
                        "wait_ms": 100,
                    },
                )["result"]
                if ready.get("pid"):
                    break
            else:
                print("PTY session never reported pid", file=sys.stderr)
                return 1
            call(
                sock,
                {
                    "op": "shell.input",
                    "job_id": tty_id,
                    "data_base64": base64.b64encode(b"tty-remote\n").decode(),
                    "eof": True,
                },
            )
            tty_text = b""
            tty_finished = None
            for _ in range(50):
                polled = call(
                    sock,
                    {
                        "op": "shell.poll",
                        "job_id": tty_id,
                        "wait_ms": 100,
                    },
                )["result"]
                for event in polled.get("events", []):
                    if event.get("event") == "shell.output":
                        tty_text += base64.b64decode(event["data_base64"])
                if polled.get("finished"):
                    tty_finished = polled
                    break
            if tty_finished is None or b"tty-remote" not in tty_text:
                print(
                    f"PTY session output wrong: {tty_text} {tty_finished}",
                    file=sys.stderr,
                )
                return 1

            zero_tty_started = call(
                sock,
                {
                    "op": "shell.start",
                    "command": "printf zero-tty-timeout",
                    "timeout_ms": 0,
                    "tty": True,
                },
            )["result"]
            zero_tty_id = zero_tty_started.get("job_id")
            if not zero_tty_id:
                print(
                    f"shell.start tty zero timeout returned no job_id: "
                    f"{zero_tty_started}",
                    file=sys.stderr,
                )
                return 1
            zero_tty_finished = None
            for _ in range(50):
                polled = call(
                    sock,
                    {
                        "op": "shell.poll",
                        "job_id": zero_tty_id,
                        "wait_ms": 100,
                    },
                )["result"]
                if polled.get("finished"):
                    zero_tty_finished = polled
                    break
            zero_tty_result = (zero_tty_finished or {}).get("result", {})
            if (
                zero_tty_finished is None
                or zero_tty_result.get("timed_out")
                or zero_tty_result.get("exit_code") != 0
            ):
                print(
                    f"tty timeout_ms=0 did not use the default: "
                    f"{zero_tty_finished}",
                    file=sys.stderr,
                )
                return 1

            for capped_tty in (False, True):
                capped_started = call(
                    sock,
                    {
                        "op": "shell.start",
                        "command": "yes",
                        "timeout_ms": 5000,
                        "tty": capped_tty,
                        **({"stdin": False} if not capped_tty else {}),
                    },
                )["result"]
                capped_id = capped_started.get("job_id")
                if not capped_id:
                    print(
                        f"shell.start output-cap job returned no job_id: "
                        f"{capped_started}",
                        file=sys.stderr,
                    )
                    return 1
                # Leave the output queued without polling so the service must
                # apply the queue bound and stop the runaway producer.
                time.sleep(0.5)
                capped_finished = None
                for _ in range(100):
                    polled = call(
                        sock,
                        {
                            "op": "shell.poll",
                            "job_id": capped_id,
                            "wait_ms": 100,
                            "max_events": 1000,
                        },
                    )["result"]
                    if polled.get("finished"):
                        capped_finished = polled
                        break
                if (
                    capped_finished is None
                    or "queue" not in str(capped_finished.get("error", ""))
                ):
                    print(
                        f"session output queue was not bounded "
                        f"(tty={capped_tty}): {capped_finished}",
                        file=sys.stderr,
                    )
                    return 1

            timed = call(
                sock,
                {
                    "op": "shell.run",
                    "command": "sleep 2",
                    "timeout_ms": 100,
                },
            )["result"]
            if not timed.get("timed_out"):
                print(f"timeout not reported: {timed}", file=sys.stderr)
                return 1

            sock.sendall(b"{not json}\n")
            stream = sock.makefile("r", encoding="utf-8", newline="\n")
            bad = json.loads(stream.readline())
            if bad.get("ok"):
                print(f"invalid JSON accepted: {bad}", file=sys.stderr)
                return 1

            second = connect_with_retry(path, time.monotonic() + 3)
            second_hello = call(
                second,
                {"op": "hello", "protocol": "libliui-unix/0.1"},
            )
            if not second_hello["result"].get("protocol"):
                print("second client failed", file=sys.stderr)
                return 1
            handle = call(
                sock,
                {
                    "op": "file.open",
                    "path": os.path.join(directory, "shared"),
                    "flags": 15,
                },
            )["result"]["handle"]
            second.sendall(
                (
                    json.dumps(
                        {
                            "op": "file.read",
                            "handle": handle,
                            "offset": 0,
                            "capacity": 8,
                        }
                    )
                    + "\n"
                ).encode("utf-8")
            )
            second_stream = second.makefile(
                "r", encoding="utf-8", newline="\n"
            )
            inaccessible = json.loads(second_stream.readline())
            if inaccessible.get("ok"):
                print(
                    f"file handles leaked across connections: {inaccessible}",
                    file=sys.stderr,
                )
                return 1
            second.close()
            if len(sys.argv) == 3:
                client = subprocess.run(
                    [sys.argv[2], path],
                    timeout=10,
                    check=False,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
                if client.returncode != 0:
                    print(
                        f"unix client test failed: {client.stderr}",
                        file=sys.stderr,
                    )
                    return 1
            if not check_sigchld_ignored(sys.argv[1], directory):
                return 1
            if not check_shutdown_cleans_sessions(
                sys.argv[1], directory
            ):
                return 1
            if not check_shutdown_cancels_run(
                sys.argv[1], directory
            ):
                return 1
            if not check_finished_session_ttl(
                sys.argv[1], directory
            ):
                return 1
            if not check_client_limit(sys.argv[1], directory):
                return 1
            if not check_open_file_limit(sys.argv[1], directory):
                return 1
            if not check_send_timeout(sys.argv[1], directory):
                return 1
            if not check_session_limit(sys.argv[1], directory):
                return 1
            if not check_token_auth(sys.argv[1], directory):
                return 1
            if not check_malformed_requests(sys.argv[1], directory):
                return 1
        finally:
            if sock is not None:
                sock.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
            if process.returncode not in (0, -15, 143):
                print(
                    f"unixd exited with {process.returncode}: "
                    f"{process.stderr.read()}",
                    file=sys.stderr,
                )
                return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
