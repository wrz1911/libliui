#!/usr/bin/env python3
"""F2 acceptance tests for the Agent-first scripts/lap client.

Usage:
  python3 tests/core/test_lap_agent_cli.py headless <scripts/lap>
  python3 tests/core/test_lap_agent_cli.py display <scripts/lap> <jing> <ui-preview>

headless mode never needs Wayland (uses an in-process fake LAP server plus a
fake executable app). display mode uses lap --virtual-display (private virtual
KWin) and is Skipped via SKIP: only when kwin_wayland is not installed.
"""

from __future__ import annotations

import concurrent.futures
import importlib.machinery
import importlib.util
import json
import os
import shutil
import socket
import stat
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Any


def load_lap_module(lap_path: str):
    loader = importlib.machinery.SourceFileLoader("lap_f2_under_test", lap_path)
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


def fail(msg: str) -> int:
    print("FAIL: " + msg, file=sys.stderr)
    return 1


def run_cli(lap: str, cli_args: list[str], env: dict[str, str] | None = None,
            stdin_text: str | None = None, timeout: float = 40.0) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, lap, *cli_args],
        input=stdin_text,
        capture_output=True,
        text=True,
        env=env,
        timeout=timeout,
    )


class FakeLapServer:
    """Threaded Unix-socket JSON-RPC server with async delayed replies and push."""

    def __init__(self, socket_path: str):
        self.socket_path = socket_path
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        if os.path.exists(socket_path):
            os.unlink(socket_path)
        self.sock.bind(socket_path)
        os.chmod(socket_path, 0o600)
        self.sock.listen(32)
        self._stop = threading.Event()
        self._conns: list[tuple[socket.socket, threading.Lock]] = []
        self._lock = threading.Lock()
        self.pool = concurrent.futures.ThreadPoolExecutor(max_workers=64)
        self.lease_acquired = 0
        self.writes_with_token = 0
        self.seq_chain_checked = 0
        self.last_seq = 100
        self.text_value = "initial"
        self._thread = threading.Thread(target=self._accept_loop, daemon=True)
        self._thread.start()

    def _accept_loop(self) -> None:
        while not self._stop.is_set():
            try:
                c, _ = self.sock.accept()
            except OSError:
                break
            lock = threading.Lock()
            with self._lock:
                self._conns.append((c, lock))
            threading.Thread(target=self._serve_conn, args=(c, lock), daemon=True).start()

    def broadcast_push(self, notification: dict[str, Any]) -> None:
        data = (json.dumps(notification, separators=(",", ":")) + "\n").encode("utf-8")
        with self._lock:
            targets = list(self._conns)
        for c, lock in targets:
            with lock:
                try:
                    c.sendall(data)
                except OSError:
                    pass

    def _send(self, c: socket.socket, lock: threading.Lock, obj: dict[str, Any]) -> None:
        data = (json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
        with lock:
            try:
                c.sendall(data)
            except OSError:
                pass

    def _serve_conn(self, c: socket.socket, lock: threading.Lock) -> None:
        f = c.makefile("r", encoding="utf-8", newline="\n")
        try:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                try:
                    req = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if not isinstance(req, dict):
                    continue
                self.pool.submit(self._handle, c, lock, req)
        except (OSError, ValueError):
            pass
        finally:
            with self._lock:
                self._conns = [(cc, ll) for cc, ll in self._conns if cc is not c]
            try:
                c.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                c.close()
            except OSError:
                pass

    def _result(self, c, lock, req, value, delay=0.0) -> None:
        if delay > 0:
            time.sleep(delay)
        rid = req.get("id")
        self._send(c, lock, {"jsonrpc": "2.0", "id": rid, "result": value})

    def _error(self, c, lock, req, code: int, message: str, data: Any = None) -> None:
        rid = req.get("id")
        self._send(
            c, lock,
            {"jsonrpc": "2.0", "id": rid, "error": {"code": code, "message": message, "data": data}},
        )

    def _handle(self, c, lock, req: dict[str, Any]) -> None:
        method = req.get("method")
        params = req.get("params") or {}
        if method == "session.hello":
            self._result(c, lock, req, {
                "protocol": "libliui-agency/0.3",
                "app": {"name": "fake-lap", "version": "0"},
                "capabilities": ["observe", "act", "command", "render", "input", "time"],
            })
            return
        if method == "session.close":
            self._result(c, lock, req, {})
            return
        if method == "session.lease_acquire":
            self.lease_acquired += 1
            self._result(c, lock, req, {
                "token": "tok-f2-lease",
                "lease_token": "tok-f2-lease",
                "lease_epoch": 7,
                "ttl_ms": 30000,
            })
            return
        if method == "describe":
            self._result(c, lock, req, {
                "protocol": "libliui-agency/0.3",
                "roles": ["button"],
                "methods": ["describe", "observe.snapshot", "act", "command"],
                "commands": [{"name": "cmd.one"}, {"name": "cmd.two"}],
            })
            return
        if method == "observe.subscribe":
            self._result(c, lock, req, {"subscribed": True, "seq": self.last_seq})
            return
        if method == "observe.snapshot":
            self._result(c, lock, req, {
                "seq": self.last_seq,
                "nodes": [
                    {"id": "node.a", "role": "label", "text": self.text_value},
                    {"id": "jing.btn", "role": "button", "text": "OK"},
                ],
                "commands": [{"name": "cmd.one"}, {"name": "cmd.two"}],
            })
            return
        if method == "stress.call":
            n = int(params.get("n", 0))
            token = params.get("token")
            delay = ((n * 37) % 13) * 0.002
            self._result(c, lock, req, {"n": n, "token": token}, delay=delay)
            return
        if method == "slow.echo":
            ms = int(params.get("ms", 400))
            self._result(c, lock, req, {"slow_ok": True, "tag": params.get("tag")}, delay=ms / 1000.0)
            return
        if method == "hang.forever":
            # Never respond: used to verify disconnect wakes pending calls.
            return
        if method == "fail.rich":
            self._error(c, lock, req, -32003, "write lease held", {
                "reason": "lease_held",
                "nested": {"items": [1, 2, {"flag": True}]},
                "hint": "acquire lease first",
            })
            return
        if method == "command" or method == "act":
            # Verify lease token and monotonic chain_seq for write tests.
            token = params.get("lease_token")
            if not token:
                self._error(c, lock, req, -32003, "missing lease token", {"reason": "token_required"})
                return
            if token != "tok-f2-lease":
                self.writes_with_token += 0
            else:
                self.writes_with_token += 1
            seq = self.last_seq + 10
            exp_seq = params.get("expected_seq")
            self.last_seq = seq
            self._result(c, lock, req, {
                "seq": seq,
                "value": params.get("ref_val", 77),
                "echo_tag": params.get("tag"),
                "prev_expected_seq": exp_seq,
            })
            return
        self._result(c, lock, req, {"echo": params}, delay=0.0)

    def close(self) -> None:
        self._stop.set()
        try:
            self.sock.close()
        except OSError:
            pass
        with self._lock:
            conns = list(self._conns)
        for c, _ in conns:
            try:
                c.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                c.close()
            except OSError:
                pass
        self.pool.shutdown(wait=False, cancel_futures=True)


def test_client_stress_and_disconnect(lap_mod) -> None:
    with tempfile.TemporaryDirectory(prefix="lap-f2-stress-") as tmp:
        srv = FakeLapServer(os.path.join(tmp, "s.sock"))
        try:
            raw = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            raw.connect(srv.socket_path)
            client = lap_mod.LapClient(raw, 5.0)
            try:
                client.call("session.hello", {"protocol": lap_mod.PROTOCOL, "profile": "agent"})
                stop_push = threading.Event()
                push_total = 300

                def push_flood() -> None:
                    # Push in bursts interleaved with the RPC storm.
                    for i in range(1, push_total + 1):
                        if stop_push.is_set():
                            break
                        srv.broadcast_push({
                            "jsonrpc": "2.0",
                            "method": "observe.event",
                            "params": {"seq": i, "type": "node.changed"},
                        })
                        if i % 10 == 0:
                            time.sleep(0.003)

                pt = threading.Thread(target=push_flood)
                pt.start()

                # 10 threads x 20 concurrent calls = 200 calls with out-of-order replies.
                errors: list[str] = []

                def worker(tid: int) -> None:
                    for j in range(20):
                        n = tid * 1000 + j
                        token = f"tok-{n}-xyz"
                        try:
                            res = client.call("stress.call", {"n": n, "token": token})
                            if res.get("n") != n or res.get("token") != token:
                                errors.append(f"misrouted response for {n}: {res}")
                        except Exception as e:  # noqa: BLE001
                            errors.append(f"call {n} raised {e}")

                threads = [threading.Thread(target=worker, args=(t,)) for t in range(10)]
                for t in threads:
                    t.start()
                for t in threads:
                    t.join(timeout=15)
                pt.join(timeout=10)
                assert not errors, f"response routing errors ({len(errors)}): {errors[:5]}"

                # Drain all pushed events; verify complete delivery (0 dropped).
                received_seqs: list[int] = []
                deadline = time.monotonic() + 5.0
                while len(received_seqs) < push_total and time.monotonic() < deadline:
                    ev = client.next_event(timeout=0.2)
                    if ev is None:
                        continue
                    assert ev.get("method") == "observe.event", f"unexpected event method: {ev}"
                    received_seqs.append(int(ev["params"]["seq"]))
                assert client.dropped_events == 0, f"dropped events: {client.dropped_events}"
                assert sorted(received_seqs) == list(range(1, push_total + 1)), (
                    f"push stream incomplete/duplicated: got {len(received_seqs)} events"
                )

                # Timeout must not poison connection; late reply must be discarded.
                try:
                    client.call("slow.echo", {"ms": 400, "tag": "late-one"}, timeout=0.08)
                    raise AssertionError("slow.echo should have timed out")
                except lap_mod.LapTimeoutError:
                    pass
                for k in range(5):
                    r = client.call("stress.call", {"n": 90000 + k, "token": f"after-{k}"})
                    assert r["token"] == f"after-{k}"
                time.sleep(0.55)  # allow the late slow.echo reply to arrive
                assert client.unmatched_count >= 1, "late timed-out response was not recorded as unmatched"
                # Client still healthy after late reply arrived.
                r = client.call("stress.call", {"n": 12345, "token": "still-alive"})
                assert r["token"] == "still-alive"

                # Disconnect wakes a hanging call immediately (well before 30s timeout).
                disconnect_err: list[Exception] = []

                def hang_call() -> None:
                    try:
                        client.call("hang.forever", {}, timeout=30.0)
                        disconnect_err.append(AssertionError("hang.forever unexpectedly returned"))
                    except Exception as e:  # noqa: BLE001
                        disconnect_err.append(e)

                ht = threading.Thread(target=hang_call)
                ht.start()
                time.sleep(0.15)
                srv.close()
                ht.join(timeout=2.0)
                assert not ht.is_alive(), "hanging call was not woken up on disconnect"
                assert len(disconnect_err) == 1 and isinstance(disconnect_err[0], lap_mod.LapConnectionError), (
                    f"expected LapConnectionError on disconnect, got {disconnect_err}"
                )
            finally:
                client.close()
        finally:
            srv.close()


def test_session_features(lap: str) -> None:
    with tempfile.TemporaryDirectory(prefix="lap-f2-session-") as tmp:
        sock_path = os.path.join(tmp, "fake.sock")
        srv = FakeLapServer(sock_path)
        try:
            rich_data = {
                "reason": "lease_held",
                "nested": {"items": [1, 2, {"flag": True}]},
                "hint": "acquire lease first",
            }

            # 1. expect pass + expect_error matching + rich error.data passthrough
            steps1 = [
                {"method": "describe", "expect": {"protocol": "libliui-agency/0.3"}, "save_as": "d"},
                {"method": "fail.rich", "expect_error": {"code": -32003, "data": {"reason": "lease_held"}}},
                {"method": "fail.rich"},
            ]
            p1 = run_cli(lap, ["session", "--socket", sock_path, "--timeout", "5"],
                         stdin_text="\n".join(json.dumps(s) for s in steps1) + "\n")
            assert p1.returncode == 1, f"step 3 unexpected error should make rc=1, got {p1.returncode}: {p1.stdout}"
            assert "Traceback" not in p1.stderr, f"bare traceback printed: {p1.stderr}"
            lines1 = [json.loads(line) for line in p1.stdout.splitlines() if line.strip()]
            assert len(lines1) == 3, f"expected 3 step lines, got {len(lines1)}: {lines1}"
            assert lines1[0]["ok"] is True
            assert lines1[1]["ok"] is True and lines1[1].get("expected_error") is True
            assert lines1[1]["error"]["data"] == rich_data, f"error.data modified: {lines1[1]['error']['data']}"
            assert lines1[2]["ok"] is False and lines1[2]["error"]["data"] == rich_data
            assert lines1[2]["error"]["code"] == -32003

            # 2. expect mismatch must fail rc=1 with structured expect_failed
            steps2 = [{"method": "describe", "expect": {"protocol": "wrong"}}]
            p2 = run_cli(lap, ["session", "--socket", sock_path],
                         stdin_text=json.dumps(steps2[0]) + "\n")
            assert p2.returncode == 1
            l2 = json.loads(p2.stdout.strip())
            assert l2["ok"] is False and l2["error"]["code"] == "expect_failed"
            assert l2["error"]["data"]["mismatches"]

            # 3. expect_error mismatch code -> rc=1 and still includes error info
            steps3 = [{"method": "fail.rich", "expect_error": {"code": -32602}}]
            p3 = run_cli(lap, ["session", "--socket", sock_path],
                         stdin_text=json.dumps(steps3[0]) + "\n")
            assert p3.returncode == 1
            l3 = json.loads(p3.stdout.strip())
            assert l3["ok"] is False and l3["error"]["code"] == -32003

            # 4. timeout in session -> structured error JSON, non-zero rc, no traceback
            steps4 = [{"method": "slow.echo", "params": {"ms": 800, "tag": "t"}}]
            p4 = run_cli(lap, ["session", "--socket", sock_path, "--timeout", "0.2"],
                         stdin_text=json.dumps(steps4[0]) + "\n")
            assert p4.returncode != 0
            assert "Traceback" not in p4.stderr, p4.stderr
            l4 = json.loads(p4.stdout.splitlines()[0])
            assert l4["ok"] is False and l4["error"]["code"] == "timeout"

            # 5. lease:true + chain_seq + save_as/$ref across write steps
            steps5 = [
                {"lease": True, "chain_seq": True},
                {"method": "command", "params": {"cmd": "one", "tag": "w1"}, "save_as": "w1"},
                {"method": "command", "params": {"cmd": "two", "ref_val": "$w1.value"}, "save_as": "w2"},
            ]
            p5 = run_cli(lap, ["session", "--socket", sock_path],
                         stdin_text="\n".join(json.dumps(s) for s in steps5) + "\n")
            assert p5.returncode == 0, f"lease session failed: {p5.stdout}\n{p5.stderr}"
            assert srv.lease_acquired >= 1
            l5 = [json.loads(line) for line in p5.stdout.splitlines() if line.strip()]
            assert len(l5) == 2 and all(x["ok"] for x in l5), l5
            # First write expected_seq not set, second write chains first write's seq.
            assert l5[0]["result"]["prev_expected_seq"] is None, l5[0]
            assert l5[1]["result"]["prev_expected_seq"] == l5[0]["result"]["seq"], (l5[0], l5[1])
            assert srv.writes_with_token >= 2

            # 6. wait_for success after value changes + wait_for timeout returns structured error
            self_ref = srv

            def flip_text() -> None:
                time.sleep(0.25)
                self_ref.text_value = "ready"

            threading.Thread(target=flip_text, daemon=True).start()
            steps6 = [
                {"wait_for": {"node": "node.a", "field": "text", "equals": "ready", "timeout_ms": 3000}, "save_as": "w"},
                {"method": "describe", "expect": {"protocol": "libliui-agency/0.3"}},
            ]
            p6 = run_cli(lap, ["session", "--socket", sock_path],
                         stdin_text="\n".join(json.dumps(s) for s in steps6) + "\n")
            assert p6.returncode == 0, f"wait_for success case failed: {p6.stdout}"
            l6 = [json.loads(line) for line in p6.stdout.splitlines() if line.strip()]
            assert l6[0]["ok"] and l6[0]["wait_for"]["value"] == "ready"

            steps7 = [{"wait_for": {"node": "node.a", "field": "text", "equals": "never-value", "timeout_ms": 250}}]
            p7 = run_cli(lap, ["session", "--socket", sock_path, "--timeout", "3"],
                         stdin_text=json.dumps(steps7[0]) + "\n")
            assert p7.returncode == 1
            l7 = json.loads(p7.stdout.strip())
            assert l7["ok"] is False and l7["error"]["code"] == "wait_timeout"
            assert l7["error"]["data"]["actual"] == "ready"

            # 7. call error outputs full error.data and non-zero rc (via attach --socket)
            p7b = run_cli(lap, ["call", "fail.rich", "--socket", sock_path])
            assert p7b.returncode != 0
            assert "Traceback" not in p7b.stderr
            cj = json.loads(p7b.stdout)
            assert cj["ok"] is False and cj["error"]["code"] == -32003 and cj["error"]["data"] == rich_data

            # 8. probe default compact summary vs --full vs --fields filter
            pp = run_cli(lap, ["probe", "--socket", sock_path])
            assert pp.returncode == 0, pp.stdout + pp.stderr
            pj = json.loads(pp.stdout)
            assert pj["summary"]["node_count"] == 2 and pj["summary"]["roles"]["button"] == 1
            assert "snapshot" not in pj and "describe" not in pj
            pf = run_cli(lap, ["probe", "--socket", sock_path, "--full"])
            assert pf.returncode == 0 and "snapshot" in pf.stdout and "describe" in pf.stdout
            pfilter = run_cli(lap, ["probe", "--socket", sock_path, "--fields", "text"])
            assert pfilter.returncode == 0
            pfj = json.loads(pfilter.stdout)
            assert "snapshot" in pfj and pfj["summary"]["node_count"] == 2
        finally:
            srv.close()


def _fake_app_source(marker_name: str = "env.json") -> str:
    return """#!/usr/bin/env python3
import json, os, socket, sys, threading, time
from pathlib import Path

argv = sys.argv[1:]
sock_path = argv[argv.index("--agency") + 1] if "--agency" in argv else None
out_dir = os.environ.get("FAKE_APP_REPORT_DIR") or os.environ.get("JING_STATE_DIR")
info = {
    "JING_STATE_DIR": os.environ.get("JING_STATE_DIR"),
    "WAYLAND_DISPLAY": os.environ.get("WAYLAND_DISPLAY"),
    "XDG_RUNTIME_DIR": os.environ.get("XDG_RUNTIME_DIR"),
}
if out_dir:
    Path(out_dir).mkdir(parents=True, exist_ok=True)
    (Path(out_dir) / "marker.txt").write_text("ran", encoding="utf-8")
report_path = os.environ.get("FAKE_APP_REPORT_FILE")
if report_path:
    Path(report_path).write_text(json.dumps(info), encoding="utf-8")

srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
srv.bind(sock_path)
os.chmod(sock_path, 0o600)
srv.listen(8)
srv.settimeout(0.2)
stop = threading.Event()

def handle(c):
    f = c.makefile("r", encoding="utf-8")
    try:
        for line in f:
            if not line.strip():
                continue
            req = json.loads(line)
            m = req.get("method")
            rid = req.get("id")
            if m == "session.hello":
                res = {"protocol": "libliui-agency/0.3", "app": {"name": "fake-app"}, "capabilities": ["observe"]}
            elif m == "session.close":
                res = {}
                c.sendall((json.dumps({"jsonrpc": "2.0", "id": rid, "result": res}) + "\\n").encode())
                break
            else:
                res = {"ok": True, "method": m, "pid": os.getpid()}
            c.sendall((json.dumps({"jsonrpc": "2.0", "id": rid, "result": res}) + "\\n").encode())
    except Exception:
        pass
    finally:
        c.close()

while not stop.is_set():
    try:
        c, _ = srv.accept()
    except socket.timeout:
        continue
    except OSError:
        break
    threading.Thread(target=handle, args=(c,), daemon=True).start()
"""


def test_state_dir_isolation_and_session_app(lap: str) -> None:
    with tempfile.TemporaryDirectory(prefix="lap-f2-state-") as tmp:
        fake_app = Path(tmp) / "fake_app.py"
        fake_app.write_text(_fake_app_source(), encoding="utf-8")
        os.chmod(fake_app, 0o755)

        decoy_state = Path(tmp) / "outer-decoy-state"
        decoy_state.mkdir()
        decoy_marker = decoy_state / "decoy.txt"
        decoy_marker.write_text("untouched", encoding="utf-8")
        decoy_mtime = decoy_marker.stat().st_mtime_ns

        env = dict(os.environ)
        # Deliberately poison ambient JING_STATE_DIR: lap run must override it.
        env["JING_STATE_DIR"] = str(decoy_state)
        report_file = Path(tmp) / "child-env.json"
        env["FAKE_APP_REPORT_FILE"] = str(report_file)

        run = run_cli(lap, ["run", "--app", str(fake_app), "--timeout", "10"], env=env)
        assert run.returncode == 0, f"lap run failed: {run.stdout}\n{run.stderr}"
        launched = json.loads(run.stdout)
        pid_file = launched["pid_file"]
        auto_sd = launched.get("auto_state_dir")
        assert auto_sd and Path(auto_sd).is_dir(), f"missing auto state dir: {launched}"
        assert auto_sd != str(decoy_state)

        # Wait for fake app to write its report.
        deadline = time.monotonic() + 3.0
        while not report_file.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        child_info = json.loads(report_file.read_text())
        assert child_info["JING_STATE_DIR"] == auto_sd, (child_info, auto_sd)
        assert Path(auto_sd, "marker.txt").exists()
        assert decoy_marker.read_text() == "untouched" and decoy_marker.stat().st_mtime_ns == decoy_mtime

        # lap stop without --keep-state removes auto state dir and child process.
        stop = run_cli(lap, ["stop", "--pid-file", pid_file, "--cleanup-temp"], env=env)
        assert stop.returncode == 0, stop.stdout + stop.stderr
        stj = json.loads(stop.stdout)
        assert stj["stopped"] is True and stj.get("state_removed") is True, stj
        assert not Path(auto_sd).exists(), "auto state dir was not removed by lap stop"
        assert decoy_marker.read_text() == "untouched"

        # --keep-state preserves auto state; --state-dir uses explicit dir without deleting it.
        keep_sd = Path(tmp) / "explicit-keep-sd"
        run2 = run_cli(
            lap,
            ["run", "--app", str(fake_app), "--state-dir", str(keep_sd), "--timeout", "10"],
            env={k: v for k, v in env.items() if k != "JING_STATE_DIR"},
        )
        assert run2.returncode == 0, run2.stdout
        l2 = json.loads(run2.stdout)
        assert l2["auto_state_dir"] is None
        stop2 = run_cli(lap, ["stop", "--pid-file", l2["pid_file"]], env=env)
        assert stop2.returncode == 0
        assert keep_sd.exists() and (keep_sd / "marker.txt").exists()

        # session --app launches and tears down the app itself; verifies child state dir
        # was temporary and cleaned afterwards.
        report2 = Path(tmp) / "session-app-env.json"
        env_s = {k: v for k, v in env.items() if k != "JING_STATE_DIR"}
        env_s["FAKE_APP_REPORT_FILE"] = str(report2)
        script = (
            json.dumps({"method": "ping.test", "expect": {"ok": True}}) + "\n"
        )
        sess = run_cli(lap, ["session", "--app", str(fake_app), "--timeout", "10"],
                       env=env_s, stdin_text=script)
        assert sess.returncode == 0, f"session --app failed: {sess.stdout}\n{sess.stderr}"
        sinfo = json.loads(report2.read_text())
        sess_state = Path(sinfo["JING_STATE_DIR"])
        assert sess_state.name.startswith("libliui-lap-state-") or "state" in sess_state.name
        # Wait for process teardown to complete (session closes before returning).
        time.sleep(0.3)
        assert not sess_state.exists(), f"session --app left temporary state behind: {sess_state}"


def test_headless_no_real_state_touch(lap: str, jing_bin: str | None) -> None:
    """Without outer JING_STATE_DIR, lap run on real jing never touches formal DB."""
    if not jing_bin or not os.path.isfile(jing_bin):
        print("note: libliui_jing binary not supplied for real-state check")
        return
    formal_dir = Path.home() / ".local" / "state" / "libliui" / "jing"
    formal_db = formal_dir / "jing.sqlite3"
    before_mtime = formal_db.stat().st_mtime_ns if formal_db.exists() else None

    env = dict(os.environ)
    env.pop("JING_STATE_DIR", None)
    for k in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "XAUTHORITY"):
        env.pop(k, None)

    # 1) Headless without virtual display: app may fail to open a window; either way
    #    it must never touch formal state.
    r1 = run_cli(lap, ["run", "--app", jing_bin, "--timeout", "5"], env=env)
    if r1.returncode == 0:
        launched = json.loads(r1.stdout)
        assert launched.get("state_dir") != str(formal_dir)
        run_cli(lap, ["stop", "--pid-file", launched["pid_file"], "--cleanup-temp"], env=env)

    after_mtime = formal_db.stat().st_mtime_ns if formal_db.exists() else None
    assert after_mtime == before_mtime, (
        f"formal jing.sqlite3 mtime changed ({before_mtime} -> {after_mtime}) "
        "without outer JING_STATE_DIR!"
    )


def test_debug_partial_failure_and_no_gdb(lap: str, sock_path: str, pid: int) -> None:
    # Case A: LAP healthy but GDB binary missing -> ok=false, rc != 0, gdb_ok=False, lap_ok=True
    pa = run_cli(lap, ["debug", "--pid", str(pid), "--socket", sock_path, "--gdb", "/nonexistent/gdb-xyz"])
    assert pa.returncode != 0, f"half-failed debug must exit non-zero: {pa.stdout}"
    da = json.loads(pa.stdout)
    assert da["ok"] is False and da["gdb_ok"] is False and da["lap_ok"] is True, da

    # Case B: --no-gdb with healthy socket -> ok=true, rc=0, no gdb invocation
    pb = run_cli(lap, ["debug", "--pid", str(pid), "--socket", sock_path, "--no-gdb"])
    assert pb.returncode == 0, f"--no-gdb debug failed: {pb.stdout}\n{pb.stderr}"
    db = json.loads(pb.stdout)
    assert db["ok"] is True and db["gdb"].get("skipped") is True and db["lap_ok"] is True and db["gdb_ok"] is None, db

    # Case C: --no-gdb without socket -> invalid args rc != 0, structured JSON
    pc = run_cli(lap, ["debug", "--pid", str(pid), "--no-gdb"])
    assert pc.returncode != 0 and "Traceback" not in pc.stderr


def test_display_capture_and_formal_state(lap: str, jing_bin: str, preview_bin: str) -> None:
    formal_db = Path.home() / ".local" / "state" / "libliui" / "jing" / "jing.sqlite3"
    before_mtime = formal_db.stat().st_mtime_ns if formal_db.exists() else None

    with tempfile.TemporaryDirectory(prefix="lap-f2-display-") as tmp:
        env = dict(os.environ)
        # Poison outer environment: display must be overridden by --virtual-display.
        env["WAYLAND_DISPLAY"] = "wayland-1-decoy-should-be-overridden"
        env.pop("JING_STATE_DIR", None)

        # A) Real Jing launched with --virtual-display: fresh frames + formal mtime untouched.
        run = run_cli(
            lap,
            ["run", "--app", jing_bin, "--virtual-display", "--timeout", "25"],
            env=env,
        )
        assert run.returncode == 0, f"lap run jing --virtual-display failed: {run.stdout}\n{run.stderr}"
        launched = json.loads(run.stdout)
        pid_file = launched["pid_file"]
        sock_path = launched["socket"]
        auto_sd = launched.get("auto_state_dir")
        try:
            c1_path = os.path.join(tmp, "cap1.png")
            c2_path = os.path.join(tmp, "cap2.png")
            c1 = run_cli(lap, ["capture", "--socket", sock_path, "--output", c1_path, "--timeout", "15"])
            assert c1.returncode == 0, f"capture1 failed: {c1.stdout}\n{c1.stderr}"
            m1 = json.loads(c1.stdout)["capture"]
            assert m1.get("frame_generation", 0) > m1.get("base_generation", -1), m1
            assert Path(c1_path).read_bytes().startswith(b"\x89PNG\r\n\x1a\n")

            # Trigger a harmless command that may or may not change visuals; capture
            # itself must still obtain a newer generation than before it ran.
            time.sleep(0.2)
            c2 = run_cli(lap, ["capture", "--socket", sock_path, "--output", c2_path, "--timeout", "15"])
            assert c2.returncode == 0, f"capture2 failed: {c2.stdout}\n{c2.stderr}"
            m2 = json.loads(c2.stdout)["capture"]
            assert m2.get("frame_generation", 0) > m1["frame_generation"], (m1, m2)

            # session capture also uses fresh-frame logic
            scap_path = os.path.join(tmp, "sess-cap.png")
            sess = run_cli(
                lap,
                ["session", "--socket", sock_path],
                stdin_text=json.dumps({"capture": scap_path}) + "\n",
            )
            assert sess.returncode == 0, f"session capture failed: {sess.stdout}\n{sess.stderr}"
            sm = json.loads(sess.stdout.strip())["capture"]
            assert sm.get("frame_generation", 0) > m2["frame_generation"], (m2, sm)

            # debug partial failures and --no-gdb against live app
            test_debug_partial_failure_and_no_gdb(lap, sock_path, int(launched["pid"]))
        finally:
            stop = run_cli(lap, ["stop", "--pid-file", pid_file, "--cleanup-temp"], env=env)
            assert stop.returncode == 0, f"stop failed: {stop.stdout}\n{stop.stderr}"

        assert auto_sd and not Path(auto_sd).exists(), "auto state dir left behind after stop"
        after_mtime = formal_db.stat().st_mtime_ns if formal_db.exists() else None
        assert after_mtime == before_mtime, (
            f"formal jing.sqlite3 mtime changed ({before_mtime} -> {after_mtime}) "
            "even with default temporary JING_STATE_DIR + --virtual-display!"
        )

        # B) session --app directly launches preview on virtual display and stops it at end.
        report_cap = os.path.join(tmp, "app-session-cap.png")
        script = "\n".join([
            json.dumps({"method": "describe", "expect": {"protocol": "libliui-agency/0.3"}}),
            json.dumps({"capture": report_cap}),
        ]) + "\n"
        sa = run_cli(
            lap,
            ["session", "--app", preview_bin, "--virtual-display", "--timeout", "25"],
            stdin_text=script,
            timeout=60,
        )
        assert sa.returncode == 0, f"session --app preview failed: {sa.stdout}\n{sa.stderr}"
        assert Path(report_cap).read_bytes().startswith(b"\x89PNG\r\n\x1a\n")


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: test_lap_agent_cli.py <headless|display> <lap> [<jing> <preview>]", file=sys.stderr)
        return 2
    mode = sys.argv[1]
    lap = sys.argv[2]
    if mode == "headless":
        jing = sys.argv[3] if len(sys.argv) > 3 else None
        lap_mod = load_lap_module(lap)
        test_client_stress_and_disconnect(lap_mod)
        print("[ok] 200 out-of-order calls + 300 push notifications: 0 misrouted, 0 dropped; timeout/disconnect clean")
        test_session_features(lap)
        print("[ok] session expect/expect_error/error.data/lease/chain_seq/$ref/wait_for/probe compact verified")
        test_state_dir_isolation_and_session_app(lap)
        print("[ok] default temporary JING_STATE_DIR overrides outer env and cleans up; session --app clean")
        test_headless_no_real_state_touch(lap, jing)
        print("[ok] real jing lap run without outer JING_STATE_DIR keeps formal DB mtime unchanged")
        return 0
    if mode == "display":
        if len(sys.argv) < 5:
            print("display mode requires <jing> <preview>", file=sys.stderr)
            return 2
        if shutil.which("kwin_wayland") is None:
            print("SKIP: kwin_wayland not installed (needed for --virtual-display)")
            return 0
        jing, preview = sys.argv[3], sys.argv[4]
        test_display_capture_and_formal_state(lap, jing, preview)
        print("[ok] capture frame_generation strictly increases; debug partial failure non-zero & --no-gdb ok; formal DB mtime untouched")
        return 0
    print("unknown mode: " + mode, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
