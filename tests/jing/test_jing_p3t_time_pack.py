#!/usr/bin/env python3
"""P3-T acceptance: Time TM-step1 (step independent of rate=0, time.changed+seq, smooth resume without AT-SPI,
pause->step scroll advance) and ST-01 self-contained open export pack."""

from __future__ import annotations

import json
import os
import shutil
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
from testkit.kwin_sandbox import ensure_isolated_display


def tool_call(call_id: str, name: str, args: dict) -> dict:
    return {
        "role": "assistant",
        "content": "",
        "tool_calls": [{
            "id": call_id, "type": "function",
            "function": {"name": name, "arguments": json.dumps(args)},
        }],
    }


class ModelHandler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(length).decode("utf-8"))
        messages = req.get("messages", [])
        last_user = ""
        for m in reversed(messages):
            if isinstance(m, dict) and m.get("role") == "user":
                last_user = m.get("content") if isinstance(m.get("content"), str) else ""
                break
        if "toolcase" in last_user and not any(
            isinstance(m, dict) and m.get("role") == "tool" and m.get("tool_call_id") == "call_todo_p3t"
            for m in messages
        ):
            msg = tool_call("call_todo_p3t", "todo_read", {})
        elif "toolcase" in last_user:
            msg = {"role": "assistant", "content": "B_DONE_open_pack_marker"}
        else:
            msg = {"role": "assistant", "content": ("多行测试回答文本行。\n" * 30) + "END"}
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        lines = []
        if "tool_calls" in msg:
            for tc in msg["tool_calls"]:
                lines.append(json.dumps({"choices": [{"delta": {"tool_calls": [{"index": 0, "id": tc["id"], "type": "function", "function": tc["function"]}]}, "index": 0}]}, ensure_ascii=False))
            lines.append(json.dumps({"choices": [{"delta": {}, "finish_reason": "tool_calls", "index": 0}]}, ensure_ascii=False))
        else:
            content = msg["content"]
            for start in range(0, len(content), 40):
                lines.append(json.dumps({"choices": [{"delta": {"content": content[start:start+40]}, "index": 0}]}, ensure_ascii=False))
            lines.append(json.dumps({"choices": [{"delta": {}, "finish_reason": "stop", "index": 0}]}, ensure_ascii=False))
        lines.append(json.dumps({"choices": [], "usage": {"prompt_tokens": 10, "completion_tokens": 10, "total_tokens": 20}}, ensure_ascii=False))
        for ln in lines:
            self.wfile.write(("data: " + ln + "\n\n").encode("utf-8"))
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args):
        pass


def chat_scroll_pos(w: LapWorld) -> float:
    n = w.node("jing.chat")
    assert n is not None, "jing.chat node missing"
    return float(n.get("value") or "0")


def count_bad_pairing(msgs: list[dict]) -> int:
    bad = 0
    pending = []
    in_group = False
    for m in msgs:
        role = m.get("role")
        if role == "assistant":
            if in_group:
                bad += 1
                in_group = False
                pending = []
            tcs = m.get("tool_calls")
            if isinstance(tcs, list) and tcs:
                ids = [tc.get("id") for tc in tcs if isinstance(tc, dict) and isinstance(tc.get("id"), str)]
                if len(ids) != len(tcs) or len(set(ids)) != len(ids):
                    bad += 1
                    in_group = False
                    pending = []
                else:
                    pending = list(ids)
                    in_group = True
        elif role == "tool":
            if not in_group or not pending:
                bad += 1
                in_group = False
                pending = []
            else:
                if m.get("tool_call_id") != pending[0]:
                    bad += 1
                pending = pending[1:]
                if not pending:
                    in_group = False
        else:
            if in_group:
                bad += 1
                in_group = False
                pending = []
    if in_group:
        bad += 1
    return bad


def main() -> int:
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland display")
        return 0
    binary = os.path.abspath(sys.argv[1])
    srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    with tempfile.TemporaryDirectory(prefix="libliui-p3t-pack-") as d:
        sock_path = os.path.join(d, "jing.sock")
        db_path = os.path.join(d, "jing.sqlite3")
        ws = os.path.join(d, "ws")
        os.makedirs(ws, exist_ok=True)
        env = os.environ.copy()
        env.update({
            "JING_ENDPOINT": f"http://127.0.0.1:{srv.server_port}/chat/completions",
            "JING_API_KEY": "k",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": d,
            "JING_WORKSPACE": ws,
            "JING_DESKTOP_NOTIFY": "0",
        })
        # NOTE: intentionally NO --atspi flag: verifies clock advances without AT-SPI!
        jerr_path = os.path.join(d, "jing-stderr.log")
        jerr_f = open(jerr_path, "w")
        proc = subprocess.Popen([binary, "--agency", sock_path], env=env,
                                stdin=subprocess.DEVNULL, stdout=jerr_f, stderr=jerr_f)
        w = None
        try:
            w = LapWorld(sock_path, timeout=15.0, connect_timeout=10.0)
            w.wait_node("jing.session", timeout=10.0)

            # 1. Smooth clock advance after resume without AT-SPI:
            r_res = w.call("time.control", {"action": "resume"})
            assert r_res.get("paused") is False or r_res.get("result", {}).get("paused") is False, r_res
            time.sleep(0.1)
            samples = [w.snapshot().get("time")]
            for _ in range(3):
                time.sleep(0.15)
                samples.append(w.snapshot().get("time"))
            deltas = [samples[i + 1] - samples[i] for i in range(3)]
            assert all(50.0 <= dt <= 350.0 for dt in deltas), f"clock advance not smooth without AT-SPI: samples={samples} deltas={deltas}"

            # 2. rate=0 step(100) exact +100ms and time.changed + seq:
            w.call("time.control", {"action": "pause"})
            w.call("time.control", {"action": "set_rate", "rate": 0})
            s_before = w.snapshot()
            t0 = float(s_before["time"])
            seq0 = int(s_before["seq"])
            r_step = w.call("time.control", {"action": "step", "ms": 100})
            t_step = float(r_step.get("time", r_step.get("result", {}).get("time", -1)))
            seq_step = int(r_step["seq"])
            assert abs(t_step - (t0 + 100.0)) < 1e-6, f"rate=0 step(100) expected +100 got {t_step - t0}"
            assert seq_step > seq0, f"seq did not advance: {seq0} -> {seq_step}"

            r_replay = w.call("time.control", {"action": "replay", "from_seq": seq0 + 1, "limit": 50})
            replay_obj = r_replay.get("replay", r_replay.get("result", {}).get("replay", {}))
            ev_types = [e.get("type") for e in replay_obj.get("events", [])]
            assert "time.changed" in ev_types, f"time.changed not in journal events: {ev_types}"

            # frames still rejected with -32602:
            frames_rejected = False
            try:
                rf = w.call("time.control", {"action": "step", "frames": 1})
                if isinstance(rf, dict) and "error" in rf:
                    frames_rejected = True
            except Exception:
                frames_rejected = True
            assert frames_rejected, "frames param should be rejected"

            # Long pause (1.2s real time) then resume must NOT jump by paused wall duration:
            time.sleep(1.2)
            w.call("time.control", {"action": "set_rate", "rate": 1})
            w.call("time.control", {"action": "resume"})
            r_t0 = float(w.snapshot()["time"])
            time.sleep(0.15)
            r_t1 = float(w.snapshot()["time"])
            assert 0.0 < (r_t1 - r_t0) <= 250.0, f"clock jumped on resume after long pause: {r_t0} -> {r_t1} (delta={r_t1 - r_t0})"

            # 3. pause -> scroll -> step continues advancing scroll (no scroll_animation_active_ stuck):
            w.call("time.control", {"action": "pause"})
            time.sleep(0.05)
            w.call("time.control", {"action": "resume"})
            for i in range(4):
                w.command("wish.submit", {"text": f"fill scroll message {i}"})
                time.sleep(0.35)
            w.wait_for(
                lambda ns: (w.node("jing.chat", ns) and (w.node("jing.chat", ns).get("numeric") or {}).get("max", 0) > 200),
                timeout=10.0, desc="scrollable chat after 4 turns",
            )
            n = w.node("jing.chat")
            assert n and (n.get("numeric") or {}).get("max", 0) > 200, f"chat not scrollable enough: {n}"

            # Move position well above bottom (page up) so there is guaranteed room to scroll down:
            pos_top_ref = chat_scroll_pos(w)
            w.act("jing.chat", "scroll", {"type": 4})  # page up
            w.wait_for(
                lambda ns: (lambda v: v is not None and v < pos_top_ref - 60.0)(chat_scroll_pos(w)),
                timeout=6.0, desc="page up moved above bottom",
            )
            w.call("time.control", {"action": "pause"})
            time.sleep(0.2)
            pos_base = chat_scroll_pos(w)

            # Trigger scroll down while paused -> animation dt=0 cancels timer (old bug left active=true stuck here).
            w.act("jing.chat", "scroll", {"type": 5})  # page down sets larger target & starts animation
            time.sleep(0.25)
            pos_after_pause_scroll = chat_scroll_pos(w)

            # Issue steps back-to-back WITHOUT polling snapshots in between: host must tick/redraw/sync on its own.
            for _ in range(4):
                w.call("time.control", {"action": "step", "ms": 100})
            time.sleep(0.5)
            pos_after_steps = chat_scroll_pos(w)
            assert pos_after_steps > pos_after_pause_scroll + 1.0, (
                f"scroll did not advance on step after pause: base={pos_base}, after_pause={pos_after_pause_scroll}, after_steps={pos_after_steps}"
            )

            # 4. Build a second session with tool_calls/tool pairing for open pack export:
            sid_a = w.require_node("jing.session")["description"]
            rb = w.command("session.new")
            sid_b = rb.get("id") or w.require_node("jing.session")["description"]
            assert sid_b and sid_b != sid_a, f"expected distinct session B: sid_a={sid_a} sid_b={sid_b} rb={rb}"
            w.command("wish.submit", {"text": "toolcase produce todo pairing"})
            # R9 event sourcing: session_messages is the authoritative store; session_state.history is a legacy stub.
            t_end = time.monotonic() + 12.0
            found_b = False
            while time.monotonic() < t_end:
                con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
                msg_rows = con.execute(
                    "SELECT role, content_json FROM session_messages WHERE session_id=? AND is_barrier=0 ORDER BY msg_seq",
                    (sid_b,),
                ).fetchall()
                con.close()
                if any(r[0] == "assistant" and "B_DONE_open_pack_marker" in r[1] for r in msg_rows):
                    found_b = True
                    break
                time.sleep(0.1)
            assert found_b, f"session B tool turn not persisted to session_messages: {msg_rows}"
            time.sleep(0.4)
            w.close()
            w = None
            proc.terminate()
            try:
                proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)

            # 5. ST-01 CLI open pack export:
            pack_dir = os.path.join(d, "export-pack")
            r_cli = subprocess.run([binary, "--export-open-pack", pack_dir], env=env,
                                   capture_output=True, text=True, timeout=30)
            assert r_cli.returncode == 0, f"export CLI failed rc={r_cli.returncode}: {r_cli.stderr}"

            manifest_path = os.path.join(pack_dir, "manifest.json")
            assert os.path.isfile(manifest_path), "manifest.json missing"
            manifest = json.loads(Path(manifest_path).read_text(encoding="utf-8"))
            assert manifest["format"] == "libliui-jing-open-pack" and manifest["version"] == 1, manifest["format"]
            assert manifest["schema_version_at_export"] == 5
            assert manifest["session_count"] >= 2, manifest["session_count"]
            assert os.path.isdir(os.path.join(pack_dir, "artifacts")), "artifacts/ dir missing"

            total_bad = 0
            total_msgs = 0
            for sinfo in manifest["sessions"]:
                hp = os.path.join(pack_dir, sinfo["history_file"])
                ep = os.path.join(pack_dir, sinfo["events_file"])
                assert os.path.isfile(hp) and os.path.isfile(ep), (hp, ep)
                msgs = [json.loads(line) for line in Path(hp).read_text(encoding="utf-8").splitlines() if line.strip()]
                evs = [json.loads(line) for line in Path(ep).read_text(encoding="utf-8").splitlines() if line.strip()]
                assert len(msgs) == sinfo["message_count"], (len(msgs), sinfo["message_count"])
                assert len(evs) == sinfo["event_count"], (len(evs), sinfo["event_count"])
                assert all("role" in m for m in msgs)
                total_bad += count_bad_pairing(msgs)
                total_msgs += len(msgs)
                for a in sinfo["artifacts"]:
                    afp = os.path.join(pack_dir, a["file"])
                    assert os.path.isfile(afp) and os.path.getsize(afp) == a["bytes"], afp
            assert total_bad == 0, f"bad_pairing={total_bad} in exported history.jsonl"
            assert total_msgs > 0

            # Self-contained rebuild check: move SQLite away and reconstruct histories purely from pack!
            sqlite_quarantine = os.path.join(d, "quarantine")
            os.makedirs(sqlite_quarantine, exist_ok=True)
            for suffix in ("", "-wal", "-shm"):
                p = db_path + suffix
                if os.path.exists(p):
                    shutil.move(p, os.path.join(sqlite_quarantine, os.path.basename(p)))
            rebuilt_b_msgs = []
            for sinfo in manifest["sessions"]:
                if sinfo["id"] == sid_b:
                    rebuilt_b_msgs = [
                        json.loads(line)
                        for line in Path(os.path.join(pack_dir, sinfo["history_file"])).read_text(encoding="utf-8").splitlines()
                        if line.strip()
                    ]
            assert rebuilt_b_msgs and count_bad_pairing(rebuilt_b_msgs) == 0
            assert any("B_DONE_open_pack_marker" in str(m.get("content", "")) for m in rebuilt_b_msgs)

            # Restore DB then export single session pack via --export-session-id:
            for suffix in ("", "-wal", "-shm"):
                qp = os.path.join(sqlite_quarantine, "jing.sqlite3" + suffix)
                if os.path.exists(qp):
                    shutil.move(qp, db_path + suffix)
            single_pack = os.path.join(d, "single-pack")
            r_single = subprocess.run(
                [binary, "--export-open-pack", single_pack, "--export-session-id", sid_b],
                env=env, capture_output=True, text=True, timeout=30,
            )
            assert r_single.returncode == 0, r_single.stderr
            m_single = json.loads(Path(single_pack, "manifest.json").read_text(encoding="utf-8"))
            assert m_single["session_count"] == 1 and m_single["session_filter"] == sid_b
            assert m_single["sessions"][0]["id"] == sid_b

            print("P3_T_RESULT " + json.dumps({
                "clock_smooth_deltas_ms": [round(x, 1) for x in deltas],
                "rate0_step_delta_ms": round(t_step - t0, 6),
                "seq_advanced": [seq0, seq_step],
                "time_changed_event_seen": True,
                "scroll_pos_after_pause": round(pos_after_pause_scroll, 2),
                "scroll_pos_after_steps": round(pos_after_steps, 2),
                "pack_session_count": manifest["session_count"],
                "pack_total_messages": total_msgs,
                "bad_pairing": total_bad,
                "self_contained_without_sqlite": True,
                "schema_version": 5,
            }, ensure_ascii=False), flush=True)
            srv.shutdown()
            srv.server_close()
            return 0
        finally:
            if w is not None:
                try:
                    w.close()
                except Exception:
                    pass
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)
            jerr_f.close()
            srv.shutdown()
            srv.server_close()


if __name__ == "__main__":
    raise SystemExit(main())
