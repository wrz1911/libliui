#!/usr/bin/env python3
"""P3-G(b2): actor trace on permission/model/approval, allow_turn/remember scope, HOST_ONLY toggle, --agency-ask."""

from __future__ import annotations

import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit import LapWorld
from testkit.kwin_sandbox import ensure_isolated_atspi_display


def descendants(node):
    out = []
    try:
        for i in range(node.get_child_count()):
            ch = node.get_child_at_index(i)
            if ch is not None:
                out.append(ch)
                out.extend(descendants(ch))
    except Exception:
        pass
    return out


def find_atspi(app, pred, timeout=8.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for n in descendants(app):
            try:
                if pred(n):
                    return n
            except Exception:
                pass
        time.sleep(0.05)
    return None


def atspi_click(node) -> bool:
    actions = [node.get_action_name(i) for i in range(node.get_n_actions())]
    for cand in ("click", "press", "activate"):
        if cand in actions:
            return bool(node.do_action(actions.index(cand)))
    if actions:
        return bool(node.do_action(0))
    return False


class ModelHandler(BaseHTTPRequestHandler):
    workspace = ""
    requests = []

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(length).decode("utf-8"))
        messages = req.get("messages", [])
        type(self).requests.append(json.dumps(messages, ensure_ascii=False))
        last_user = ""
        for m in reversed(messages):
            if isinstance(m, dict) and m.get("role") == "user":
                c = m.get("content", "")
                last_user = c if isinstance(c, str) else str(c)
                break
        case = "none"
        for tag in ("remember1", "turn1", "host1"):
            if ("case=" + tag) in last_user:
                case = tag
                break
        already_called = any(
            isinstance(m, dict) and m.get("role") == "tool"
            and m.get("tool_call_id") == "call_" + case
            for m in messages
        )
        if case != "none" and not already_called:
            cmd = f"touch {os.path.join(type(self).workspace, case + '_file.txt')}"
            msg = {
                "role": "assistant", "content": "",
                "tool_calls": [{"id": "call_" + case, "type": "function",
                                "function": {"name": "shell", "arguments": json.dumps({"command": cmd})}}],
            }
        else:
            msg = {"role": "assistant", "content": "FINISHED_" + case}
        body = json.dumps({"choices": [{"message": msg}]}, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def query_events(db_path: str, title: str) -> list[str]:
    con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        return [r[0] for r in con.execute(
            "SELECT text FROM events WHERE title=? ORDER BY seq", (title,)
        ).fetchall()]
    finally:
        con.close()


def set_app_setting(db_path: str, key: str, value: str):
    con = sqlite3.connect(db_path, timeout=5)
    try:
        con.execute(
            "INSERT INTO app_settings(key, value, updated_at) VALUES(?, ?, ?) "
            "ON CONFLICT(key) DO UPDATE SET value=excluded.value, updated_at=excluded.updated_at",
            (key, value, int(time.time() * 1000)),
        )
        con.commit()
    finally:
        con.close()


def unwrap(d):
    cur = d
    for _ in range(4):
        if isinstance(cur, dict) and "actor" not in cur and "scope" not in cur and isinstance(cur.get("result"), dict):
            cur = cur["result"]
        else:
            break
    return cur if isinstance(cur, dict) else {}


def scenario_actor_and_host_only(binary: str) -> None:
    srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(prefix="libliui-p3g-actor-") as d:
        ws = os.path.join(d, "ws")
        os.makedirs(ws, exist_ok=True)
        ModelHandler.workspace = ws
        sock_path = os.path.join(d, "jing.sock")
        db_path = os.path.join(d, "jing.sqlite3")
        env = os.environ.copy()
        env.update({
            "JING_ENDPOINT": f"http://127.0.0.1:{srv.server_port}/chat/completions",
            "JING_API_KEY": "k",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": d,
            "JING_WORKSPACE": ws,
            "JING_DESKTOP_NOTIFY": "0",
        })
        proc = subprocess.Popen(
            [binary, "--agency", sock_path],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        w = None
        try:
            w = LapWorld(sock_path, timeout=15.0, connect_timeout=10.0)
            w.wait_node("jing.session", timeout=10.0)

            # 1. remember via act -> scope=coverage & actor=lap_client:
            rb = w.command("wish.submit", {"text": "run case=remember1"})
            w.wait_node("jing.approval.remember", timeout=8.0)
            r1 = unwrap(w.act("jing.approval.remember", "invoke"))
            assert r1.get("scope") == "session", f"remember scope missing: {r1}"
            assert isinstance(r1.get("actor"), str) and r1["actor"].startswith("lap_client:") and r1["actor"] != "human_ui", r1
            cov1 = r1.get("coverage", {})
            assert "remember1_file.txt" in str(cov1.get("remembered_command_for_session", "")), cov1
            assert any("remember1_file.txt" in str(x) for x in cov1.get("trusted_commands_for_session", [])), cov1
            traces = query_events(db_path, "审批 · 结果留痕")
            assert any("actor=lap_client:" in t and "由外部连接代批" in t for t in traces), traces
            # Visible in current view session entries too (UI card/list):
            cur_sid = w.require_node("jing.session")["description"]
            rd = w.command("session.read", {"session_id": cur_sid})
            assert any("由外部连接代批" in str(e.get("text", "")) for e in rd.get("entries", [])), "UI session stream missing external delegation text"

            # Wait turn finish:
            time.sleep(0.8)
            # 2. allow_turn via command -> scope=turn:
            w.command("wish.submit", {"text": "run case=turn1"})
            w.wait_node("jing.approval.allow_turn", timeout=8.0)
            # Default HOST_ONLY is false -> approval nodes visible to LAP agent:
            assert w.node("jing.approval.allow", w.nodes()) is not None
            r2 = unwrap(w.command("approval.allow_turn"))
            assert r2.get("scope") == "turn" and r2.get("actor", "").startswith("lap_client:"), r2
            cov2 = r2.get("coverage", {})
            assert cov2.get("all_subsequent_commands_in_turn") is True and "turn1_file.txt" in str(cov2.get("current_command", "")), cov2
            time.sleep(0.8)

            # 3. permission.set actor and before/after change:
            st0 = w.command("permission.set", {"mode": "workspace_write"})
            r3 = w.command("permission.set", {"mode": "read_only"})
            assert r3.get("actor", "").startswith("lap_client:"), r3
            assert r3.get("previous_mode") == "workspace_write" and r3.get("mode") == "read_only", r3
            p_traces = query_events(db_path, "权限模式 · 变更留痕")
            assert any("actor=lap_client:" in t and "workspace_write -> read_only" in t for t in p_traces), p_traces

            # 4. model.set actor and before/after change:
            r4 = w.command("model.set", {"model": "deepseek-chat", "effort": "high"})
            assert r4.get("actor", "").startswith("lap_client:") and r4.get("model") == "deepseek-chat", r4
            m_traces = query_events(db_path, "模型设置 · 变更留痕")
            assert any("actor=lap_client:" in t and "deepseek-chat" in t for t in m_traces), m_traces

            # Restore permission to workspace_write so shell touch prompts for approval again:
            w.command("permission.set", {"mode": "workspace_write"})
            # 5. HOST_ONLY optional switch (default false checked above; turn on while card is visible):
            w.command("wish.submit", {"text": "run case=host1"})
            w.wait_node("jing.approval.allow", timeout=8.0)
            assert w.node("jing.approval.allow") is not None, "approval card must exist before HOST_ONLY test"

            set_app_setting(db_path, "approval_host_only", "1")
            w.command("session.list")  # triggers app->sync_world() to re-project flags
            assert w.node("jing.approval.allow") is None, "HOST_ONLY approval button leaked into Agent snapshot"

            refused = False
            try:
                resp = w.call("command", {"name": "approval.allow"})
                if isinstance(resp, dict) and ("error" in resp or (isinstance(resp.get("result"), dict) and "error" in resp["result"])):
                    refused = True
            except Exception:
                refused = True
            assert refused, "approval.allow LAP command should be refused when approval_host_only=1"

            # Restore to false -> button reappears on next sync_world and card is still pending (not auto-run):
            set_app_setting(db_path, "approval_host_only", "0")
            w.command("session.list")
            w.wait_node("jing.approval.deny", timeout=5.0)
            w.command("approval.deny")

            print("ACTOR_TRACE_PART_OK", json.dumps({
                "remember_scope": r1["scope"], "turn_scope": r2["scope"],
                "actor": r1["actor"], "perm_actor": r3["actor"],
            }, ensure_ascii=False), flush=True)
        finally:
            if w is not None:
                w.close()
            proc.terminate()
            try:
                proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)
            srv.shutdown()
            srv.server_close()


class RawLineReader:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.buf = b""

    def next_line(self, timeout: float = 5.0):
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buf:
            rem = deadline - time.monotonic()
            if rem <= 0:
                return None
            self.sock.settimeout(max(0.05, rem))
            try:
                chunk = self.sock.recv(4096)
            except socket.timeout:
                return None
            if not chunk:
                return None
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return json.loads(line.decode("utf-8"))


def send_lap_hello(sock: socket.socket, rid: int):
    sock.sendall((json.dumps({
        "jsonrpc": "2.0", "id": rid, "method": "session.hello",
        "params": {"protocol": "libliui-agency/0.3", "profile": "agent", "capabilities": ["observe", "act"]},
    }) + "\n").encode("utf-8"))


def scenario_agency_ask(binary: str) -> None:
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi

    with tempfile.TemporaryDirectory(prefix="libliui-p3g-ask-") as d:
        sock_path = os.path.join(d, "jing.sock")
        env = os.environ.copy()
        env.update({
            "JING_STATE_DIR": d,
            "JING_WORKSPACE": os.path.join(d, "ws"),
            "JING_DESKTOP_NOTIFY": "0",
        })
        os.makedirs(env["JING_WORKSPACE"], exist_ok=True)
        proc = subprocess.Popen(
            [binary, "--atspi", "--agency", sock_path, "--agency-ask"],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        a = b = None
        try:
            Atspi.init()
            desktop = Atspi.get_desktop(0)
            app = None
            deadline = time.monotonic() + 10.0
            while time.monotonic() < deadline:
                for i in range(desktop.get_child_count()):
                    ch = desktop.get_child_at_index(i)
                    if ch is not None and ch.get_process_id() == proc.pid:
                        app = ch
                        break
                if app is not None:
                    break
                time.sleep(0.05)
            assert app is not None, "jing AT-SPI app not registered"

            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline and not os.path.exists(sock_path):
                time.sleep(0.03)

            # Client A: hello pends (session.authorization_pending), NOT immediately granted.
            a = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            a.connect(sock_path)
            ra = RawLineReader(a)
            send_lap_hello(a, 101)
            n1 = ra.next_line(timeout=5.0)
            assert n1 and n1.get("method") == "session.authorization_pending", f"expected pending notification, got {n1}"
            assert n1["params"]["timeout_ms"] == 60000, n1
            early = ra.next_line(timeout=0.4)
            assert early is None, f"hello must not be granted before user allows: {early}"

            # Human/AT clicks Allow on UI:
            allow_btn = find_atspi(app, lambda n: (n.get_name() or "") == "允许接入", timeout=8.0)
            assert allow_btn is not None, "Allow connection button not found via AT-SPI"
            assert atspi_click(allow_btn), "click allow failed"
            a_res = None
            for _ in range(10):
                m = ra.next_line(timeout=4.0)
                if m and m.get("id") == 101:
                    a_res = m
                    break
            assert a_res and a_res.get("result", {}).get("capabilities"), f"A was not granted after AT allow: {a_res}"

            # Client B: hello pends -> AT clicks Deny -> B gets -32001 denied error.
            b = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            b.connect(sock_path)
            rb = RawLineReader(b)
            send_lap_hello(b, 202)
            b1 = rb.next_line(timeout=5.0)
            assert b1 and b1.get("method") == "session.authorization_pending", b1
            deny_btn = find_atspi(app, lambda n: (n.get_name() or "") == "拒绝接入", timeout=5.0)
            assert deny_btn is not None and atspi_click(deny_btn), "click deny failed"
            b_res = None
            for _ in range(10):
                m = rb.next_line(timeout=4.0)
                if m and m.get("id") == 202:
                    b_res = m
                    break
            assert b_res and b_res.get("error", {}).get("code") == -32001, f"B was not denied: {b_res}"
            print("AGENCY_ASK_PART_OK", json.dumps({"allow_a": True, "deny_b_code": -32001}), flush=True)
        finally:
            if a is not None:
                a.close()
            if b is not None:
                b.close()
            proc.terminate()
            try:
                proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)


def scenario_rpc_actor(binary: str) -> None:
    with tempfile.TemporaryDirectory(prefix="libliui-p3g-rpc-") as d:
        env = os.environ.copy()
        env.update({
            "JING_STATE_DIR": d,
            "JING_WORKSPACE": os.path.join(d, "ws"),
            "JING_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_API_KEY": "k",
            "JING_MODEL": "fake-model",
        })
        os.makedirs(env["JING_WORKSPACE"], exist_ok=True)
        proc = subprocess.Popen([binary, "--mode", "rpc"], env=env,
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            proc.stdin.write(json.dumps({"id": 1, "type": "settings.set", "permission_mode": "read_only"}) + "\n")
            proc.stdin.flush()
            actor = None
            deadline = time.monotonic() + 8.0
            while time.monotonic() < deadline:
                line = proc.stdout.readline()
                if not line:
                    break
                obj = json.loads(line)
                if obj.get("type") == "response" and obj.get("id") == 1:
                    assert obj.get("ok") is True, obj
                    actor = obj.get("data", {}).get("actor", "")
                    break
            assert actor and actor.startswith("rpc_client:") and actor != "human_ui", actor
            proc.stdin.write(json.dumps({"id": 2, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=8)
            db_path = os.path.join(d, "jing.sqlite3")
            con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
            rows = [r[0] for r in con.execute("SELECT text FROM events WHERE title=?", ("设置 · 变更留痕",)).fetchall()]
            con.close()
            assert any("actor=rpc_client:" in t and "read_only" in t for t in rows), rows
            print("RPC_ACTOR_PART_OK", json.dumps({"actor": actor}), flush=True)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)


def main() -> int:
    if len(sys.argv) != 2:
        return 2
    ensure_isolated_atspi_display()
    binary = os.path.abspath(sys.argv[1])
    scenario_actor_and_host_only(binary)
    scenario_agency_ask(binary)
    scenario_rpc_actor(binary)
    print("P3-G actor & --agency-ask all checks passed", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
