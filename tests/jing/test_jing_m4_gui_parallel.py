#!/usr/bin/env python3
"""M4 GUI hard acceptance: fixed per-session slots, zero detach/reattach.

Scenario:
  - Session A runs a 5.0s slow streaming fake-model turn;
  - While A runs, switch to new session B immediately (assert switch returns < 1s)
    and submit a wish in B (assert B answers quickly while A still runs);
  - Do 50 round-trip view switches A<->B during A's turn, ending on B;
  - Stay on B until A finishes in the background:
      * A completes normally (~5s, its full answer persisted in A's entries);
      * B's current-view live_assistant_ preview and B's entries never contain A's reply marker;
      * Sidebar World descriptions switch accurately from 运行中 to 空闲.
"""
from __future__ import annotations

import json
import os
import re
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit import FakeModelServer, LapWorld
from testkit.kwin_sandbox import ensure_isolated_display

TASK_RE = re.compile(r"task=(TASK_[A-Za-z0-9_]+)")


def safe_last_user(req: dict) -> str:
    for m in reversed(req.get("messages", [])):
        if isinstance(m, dict) and m.get("role") == "user":
            c = m.get("content", "")
            if isinstance(c, str):
                return c
            if isinstance(c, list):
                return " ".join(
                    str(p.get("text", "")) for p in c if isinstance(p, dict)
                )
            return "" if c is None else str(c)
    return ""


def main() -> int:
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0

    binary = os.path.abspath(sys.argv[1])
    tag = uuid.uuid4().hex[:8]
    task_a = f"TASK_A_{tag}"
    task_b = f"TASK_B_{tag}"
    mark_a = f"MARK_{uuid.uuid4().hex}"
    mark_b = f"MARK_{uuid.uuid4().hex}"

    a_req_entered = threading.Event()

    def handler(req: dict, index: int, ctx: dict):
        last_user = safe_last_user(req)
        tm = TASK_RE.search(last_user)
        task = tm.group(1) if tm else ""
        if task == task_a:
            # Phase 1: silent slow thinking for 3.5s, then 30 streaming chunks (50ms each = 1.5s).
            # Total ~5.0s. Reply marker MARK_A NEVER appears in user prompts.
            a_req_entered.set()
            time.sleep(3.5)
            chunks = [
                {
                    "choices": [
                        {
                            "delta": {"content": f"A_PART{i}_" + mark_a + " "},
                            "index": 0,
                        }
                    ]
                }
                for i in range(30)
            ]
            chunks.append(
                {"choices": [{"delta": {}, "finish_reason": "stop", "index": 0}]}
            )
            return {"sse": chunks, "chunk_delay_ms": 50}
        if task == task_b:
            return {"content": "B_REPLY_" + mark_b, "format": "sse"}
        return {"content": "OK", "format": "sse"}

    model = FakeModelServer(handler, models=["fake-model"])
    state = tempfile.TemporaryDirectory(prefix="libliui-m4-gui-par-")
    socket_path = os.path.join(state.name, "jing.sock")
    db_path = os.path.join(state.name, "jing.sqlite3")
    ws = os.path.join(state.name, "workspace")
    os.makedirs(ws, exist_ok=True)

    env = os.environ.copy()
    env.update({
        "JING_ENDPOINT": model.endpoint,
        "JING_API_KEY": "test-key",
        "JING_MODEL": "fake-model",
        "JING_STATE_DIR": state.name,
        "JING_DESKTOP_NOTIFY": "0",
        "JING_WORKSPACE": ws,
    })

    process = subprocess.Popen(
        [binary, "--agency", socket_path, "--wish", f"slow task={task_a}"],
        env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    w = None
    try:
        w = LapWorld(socket_path, timeout=10.0, connect_timeout=12.0)
        w.wait_node("jing.session", timeout=10.0)
        session_a = w.require_node("jing.session")["description"]

        assert a_req_entered.wait(timeout=8.0), "fake model did not receive A slow request"
        t_a_start = time.monotonic()

        # 1. Switch to new session B while A is running: must return immediately.
        t_sw0 = time.monotonic()
        w.act("jing.new_chat", "invoke")
        switch_ms = (time.monotonic() - t_sw0) * 1000.0
        assert switch_ms < 1000.0, f"session switch blocked on A: {switch_ms:.1f}ms"

        w.wait_node(
            "jing.session",
            match=lambda n: n.get("description") != session_a,
            timeout=5.0,
            desc="view switched to session B",
        )
        session_b = w.require_node("jing.session")["description"]
        assert session_b and session_b != session_a

        # Sidebar description for A must show 运行中 while running in background.
        node_a_running = w.wait_node(
            f"jing.session.{session_a}",
            match=lambda n: "运行中" in str(n.get("description", "")),
            timeout=4.0,
            desc="sidebar A shows running",
        )
        desc_a_running = node_a_running["description"]

        # 2. Submit wish in B: B must finish quickly while A is still running.
        t_b0 = time.monotonic()
        rb = w.command("wish.submit", {"text": f"wish task={task_b}"})
        deadline_b = time.monotonic() + 3.0
        b_done_ms = None
        while time.monotonic() < deadline_b:
            rd = w.command("session.read", {"session_id": session_b})
            texts = [str(e.get("text", "")) for e in rd.get("entries", [])]
            if any("B_REPLY_" + mark_b in t for t in texts):
                b_done_ms = (time.monotonic() - t_b0) * 1000.0
                break
            time.sleep(0.05)
        assert b_done_ms is not None and b_done_ms < 2500.0, f"B slow or blocked: {b_done_ms}"

        # A must not have finished yet (its 5s turn is still running).
        a_finish_check = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
        a_done_early = a_finish_check.execute(
            "SELECT COUNT(*) FROM events WHERE session_id=? AND text LIKE ?",
            (session_a, "%" + mark_a + "%"),
        ).fetchone()[0]
        a_finish_check.close()
        assert a_done_early == 0, "A finished before B concurrency check; A not slow enough"

        # 3. 50 round-trip view switches A<->B during A's turn, ending on B.
        # Wait until A's streaming phase starts so we cross A's streaming deltas.
        while time.monotonic() - t_a_start < 3.4:
            time.sleep(0.05)
        switches_done = 0
        live_violations = []
        for _ in range(50):
            ra = w.command("session.open", {"id": session_a})
            assert ra.get("id") == session_a, f"switch to A failed: {ra}"
            switches_done += 1
            rb2 = w.command("session.open", {"id": session_b})
            assert rb2.get("id") == session_b, f"switch back to B failed: {rb2}"
            switches_done += 1
            # On B view, B's live_assistant_ must NEVER contain A's streamed marker.
            rd_b = w.command("session.read", {"session_id": session_b})
            preview = str(rd_b.get("live_assistant_preview", ""))
            if mark_a in preview or "A_PART" in preview:
                live_violations.append(preview[:120])

        # 4. Stay on B and wait for A to finish in the background.
        deadline_a = t_a_start + 12.0
        a_completed_ms = None
        while time.monotonic() < deadline_a:
            ca = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
            rows_a = ca.execute(
                "SELECT text FROM events WHERE session_id=? AND kind='assistant' ORDER BY seq",
                (session_a,),
            ).fetchall()
            ca.close()
            if any(mark_a in r[0] for r in rows_a):
                a_completed_ms = (time.monotonic() - t_a_start) * 1000.0
                break
            time.sleep(0.05)
        assert a_completed_ms is not None, "A background turn did not complete"
        assert a_completed_ms < 10000.0, f"A slow turn disturbed: {a_completed_ms:.0f}ms"
        assert len(live_violations) == 0, f"A leaked into B live_assistant_: {live_violations[:3]}"

        # Allow drain tail to settle slot running=false and badges.
        node_a_idle = w.wait_node(
            f"jing.session.{session_a}",
            match=lambda n: "空闲" in str(n.get("description", ""))
            and "运行中" not in str(n.get("description", "")),
            timeout=5.0,
            desc="sidebar A transitions to idle",
        )
        node_b_idle = w.require_node(f"jing.session.{session_b}")
        assert "空闲" in str(node_b_idle.get("description", "")), node_b_idle
        cur_node = w.require_node("jing.session")
        assert cur_node.get("description") == session_b, cur_node

        # Final strict SQL cross-check: B events/entries never contain MARK_A, A never MARK_B.
        db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
        b_texts = [r[0] for r in db.execute(
            "SELECT text FROM events WHERE session_id=?", (session_b,)
        ).fetchall()]
        a_texts = [r[0] for r in db.execute(
            "SELECT text FROM events WHERE session_id=?", (session_a,)
        ).fetchall()]
        user_version = db.execute("PRAGMA user_version;").fetchone()[0]
        db.close()
        cross_in_b = sum(1 for t in b_texts if mark_a in t)
        cross_in_a = sum(1 for t in a_texts if mark_b in t)
        assert cross_in_b == 0 and cross_in_a == 0, (cross_in_b, cross_in_a)
        assert any(mark_a in t for t in a_texts)
        assert any(mark_b in t for t in b_texts)
        assert user_version == 5, user_version

        print(
            "M4_GUI_RESULT " + json.dumps({
                "switch_to_new_ms": round(switch_ms, 1),
                "b_turn_ms": round(b_done_ms, 1),
                "a_total_ms": round(a_completed_ms, 1),
                "view_switches": switches_done,
                "live_assistant_violations": len(live_violations),
                "cross_events_b": cross_in_b,
                "cross_events_a": cross_in_a,
                "desc_a_running": desc_a_running,
                "desc_a_idle": node_a_idle["description"],
                "desc_b_idle": node_b_idle["description"],
                "user_version": user_version,
            }, ensure_ascii=False),
            flush=True,
        )
        return 0
    finally:
        if w is not None:
            try:
                w.close()
            except Exception:
                pass
        process.terminate()
        try:
            process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
        model.close()
        state.cleanup()


if __name__ == "__main__":
    raise SystemExit(main())
