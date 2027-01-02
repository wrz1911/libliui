"""Minimal fault reproduction pack v1 (external boundary, no virtual clock needed).

A pack is a directory containing:
- meta.json                 version, app metadata, settle_ms, step count
- steps.jsonl               method/params with relative offset_ms and actual_offset_ms
- events.jsonl              subscribed observe.event notifications with offsets
- model_trace.jsonl         per-request actual HTTP status/headers/body bytes + usage
- stderr.log                captured process stderr
- usage_ledger.json         ledger totals snapshot (count/prompt/completion/total)
- final_world_summary.json  deterministic key World state summary
- jing.sqlite3 (optional)   consistent DB snapshot via SQLite backup API

Model replay matches by request order index (never strict byte-hash of prompts,
which contain varying tmp paths/session ids); replayed response bytes are the
exact recorded HTTP response bytes so usage fields match bit-for-bit.
"""

from __future__ import annotations

import json
import os
import shutil
import signal
import sqlite3
import subprocess
import tempfile
import threading
import time
from pathlib import Path
from typing import Any, Callable

from testkit.fake_model import FakeModelServer

TIMEOUT_KEYS = (
    "model_first_byte_timeout_ms",
    "model_stream_idle_timeout_ms",
    "model_retry_backoff_ms",
    "model_retry_max_backoff_ms",
)


def _write_timeout_kv(db_path: Path, mapping: dict[str, Any], sid: str | None = None) -> None:
    """Write real-wall-clock millisecond timeout settings into app_settings KV (no schema change)."""
    if not mapping:
        return
    rows: list[tuple[str, str]] = []
    for k, v in mapping.items():
        if k not in TIMEOUT_KEYS:
            continue
        iv = int(v)
        rows.append((f"{k}:{sid}" if sid else k, str(iv)))
    if not rows:
        return
    con = sqlite3.connect(str(db_path), timeout=5.0)
    try:
        con.execute("PRAGMA busy_timeout=5000")
        con.executemany("INSERT OR REPLACE INTO app_settings(key, value, updated_at) VALUES(?, ?, ?)", [(k, v, int(time.time() * 1000)) for (k, v) in rows])
        con.commit()
    finally:
        con.close()


def _read_timeout_kv_snapshot(db_path: Path) -> dict[str, int]:
    """Collect effective timeout overrides recorded in app_settings (session keys win over global)."""
    out: dict[str, int] = {}
    if not db_path.exists():
        return out
    con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        for key, val in con.execute("SELECT key, value FROM app_settings"):
            for tk in TIMEOUT_KEYS:
                if key == tk or key.endswith(":" + tk):
                    try:
                        iv = int(str(val))
                    except Exception:
                        continue
                    # Session-specific keys overwrite global in deterministic order:
                    if key != tk:
                        out[tk] = iv
                    elif tk not in out:
                        out[tk] = iv
    finally:
        con.close()
    return out
from testkit.kwin_sandbox import VirtualKWinSandbox
from testkit.lap_client import LapWorld, LapError


def ledger_totals(db_path: Path) -> dict[str, int]:
    if not db_path.exists():
        return {"row_count": 0, "prompt_tokens": 0, "completion_tokens": 0, "total_tokens": 0}
    con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        row = con.execute(
            "SELECT COUNT(*), COALESCE(SUM(prompt_tokens),0), "
            "COALESCE(SUM(completion_tokens),0), COALESCE(SUM(total_tokens),0) "
            "FROM usage_ledger"
        ).fetchone()
    finally:
        con.close()
    return {
        "row_count": int(row[0]),
        "prompt_tokens": int(row[1]),
        "completion_tokens": int(row[2]),
        "total_tokens": int(row[3]),
    }


def default_world_summary(snapshot: dict[str, Any]) -> dict[str, Any]:
    nodes = snapshot.get("nodes") or []
    roles: dict[str, int] = {}
    for n in nodes:
        if isinstance(n, dict):
            r = str(n.get("role", "unknown"))
            roles[r] = roles.get(r, 0) + 1
    biz_msgs = []
    msg_total = 0
    msg_names = []
    for n in nodes:
        nid = str(n.get("id", ""))
        if nid.startswith("jing.message."):
            msg_total += 1
            nm = str(n.get("name", ""))
            val = str(n.get("value", ""))
            msg_names.append(nm)
            # Wall-clock latency summary cards (回合统计) are non-deterministic
            # timing telemetry, not semantic state; count them but do not diff ms.
            if nm != "回合统计" and not val.startswith("耗时 "):
                biz_msgs.append([nm, val])
    biz_msgs.sort(key=lambda item: (item[0], item[1]))
    msg_names.sort()
    wish = next((n for n in nodes if n.get("id") == "jing.wish"), {}) or {}
    status = next((n for n in nodes if n.get("id") == "jing.status"), {}) or {}
    approval = any(n.get("id") == "jing.approval" for n in nodes)
    return {
        "node_count": len(nodes),
        "message_node_count": msg_total,
        "message_kinds": msg_names,
        "message_texts": biz_msgs,
        "wish_text": str(wish.get("value", "")),
        "status_text": str(status.get("value", "")),
        "approval_present": approval,
    }


def _subst_path(value: Any, work_dir: str) -> Any:
    if isinstance(value, str):
        return value.replace("@WORKDIR@", work_dir)
    if isinstance(value, dict):
        return {k: _subst_path(v, work_dir) for k, v in value.items()}
    if isinstance(value, list):
        return [_subst_path(v, work_dir) for v in value]
    return value


def _terminate_group(proc: subprocess.Popen | None) -> None:
    if proc is None or proc.poll() is not None:
        return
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


def _backup_db(state_dir: Path, dest: Path) -> None:
    src_path = state_dir / "jing.sqlite3"
    if not src_path.exists():
        return
    src = sqlite3.connect(str(src_path))
    dst = sqlite3.connect(str(dest))
    try:
        src.backup(dst)
        dst.commit()
    finally:
        dst.close()
        src.close()


def record_repro(
    app_binary: str,
    steps: list[dict[str, Any]],
    pack_dir: str,
    *,
    model_handler: Callable | None = None,
    default_reply: str = "复现包默认回答完成。",
    extra_env: dict[str, str] | None = None,
    app_extra_args: list[str] | None = None,
    settle_ms: int = 2500,
    export_db: bool = True,
    use_sandbox: bool = True,
    session_timeout_settings: dict[str, int] | None = None,
) -> dict[str, Any]:
    pack = Path(pack_dir)
    pack.mkdir(parents=True, exist_ok=True)
    work = tempfile.mkdtemp(prefix="repro-rec-")
    stderr_path = os.path.join(work, "stderr.log")
    stdout_path = os.path.join(work, "stdout.log")
    state_dir = os.path.join(work, "state")
    workspace = os.path.join(work, "workspace")
    sock_path = os.path.join(work, "agency.sock")
    os.makedirs(workspace, exist_ok=True)

    traces: list[dict[str, Any]] = []
    events: list[dict[str, Any]] = []
    t_start = time.monotonic()

    def on_resp(rec: dict[str, Any]) -> None:
        traces.append(rec)

    model = FakeModelServer(
        handler=model_handler, default_text=default_reply, record_responses=on_resp
    )
    sb: VirtualKWinSandbox | None = None
    proc: subprocess.Popen | None = None
    world: LapWorld | None = None
    stop_ev = threading.Event()
    try:
        if use_sandbox:
            sb = VirtualKWinSandbox()
            sb.__enter__()
        env = sb.wrapped_env() if sb is not None else dict(os.environ)
        env.update({
            "JING_STATE_DIR": state_dir,
            "JING_WORKSPACE": workspace,
            "JING_ENDPOINT": model.endpoint,
            "JING_API_KEY": "repro-fake-key",
            "JING_MODEL": "deepseek-flash",
            "JING_DESKTOP_NOTIFY": "0",
            "JING_MODEL_RETRY_BACKOFF_MS": "20",
        })
        if extra_env:
            env.update(extra_env)
        with open(stderr_path, "wb") as ef, open(stdout_path, "wb") as of:
            pass
        err_f = open(stderr_path, "ab")
        out_f = open(stdout_path, "ab")
        try:
            proc = subprocess.Popen(
                [app_binary, "--agency", sock_path, *(app_extra_args or [])],
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=out_f,
                stderr=err_f,
                start_new_session=True,
            )
        finally:
            err_f.close()
            out_f.close()

        world = LapWorld(sock_path, timeout=20.0, connect_timeout=20.0)
        if session_timeout_settings:
            sid_now = None
            try:
                sl = world.command("session.list")
                sid_now = sl.get("current") if isinstance(sl, dict) else None
            except Exception:
                sid_now = None
            _write_timeout_kv(Path(state_dir) / "jing.sqlite3", session_timeout_settings, sid=sid_now)
            _write_timeout_kv(Path(state_dir) / "jing.sqlite3", session_timeout_settings, sid=None)
        time.sleep(0.8)  # let initial frame and World projection settle
        try:
            world.client.call("observe.subscribe", {})
        except LapError:
            pass

        def collect_events() -> None:
            while not stop_ev.is_set():
                try:
                    ev = world.client.next_event(timeout=0.1)
                except LapError:
                    break
                if ev is not None and ev.get("method") == "observe.event":
                    events.append({
                        "offset_ms": round((time.monotonic() - t_start) * 1000, 2),
                        "event": ev,
                    })

        collector = threading.Thread(target=collect_events, daemon=True)
        collector.start()

        recorded_steps: list[dict[str, Any]] = []
        rel_base = time.monotonic()
        prev_target = 0.0
        for st in steps:
            if "delay_ms" in st:
                target_ms = prev_target + float(st["delay_ms"])
            else:
                target_ms = float(st.get("offset_ms", prev_target + 200.0))
            prev_target = target_ms
            due = rel_base + target_ms / 1000.0
            wait_s = due - time.monotonic()
            if wait_s > 0:
                time.sleep(wait_s)
            actual_ms = round((time.monotonic() - rel_base) * 1000, 2)
            method = st["method"]
            params = _subst_path(st.get("params"), work)
            entry = {
                "method": method,
                "params": st.get("params"),
                "target_offset_ms": target_ms,
                "actual_offset_ms": actual_ms,
            }
            try:
                entry["observed_result"] = world.call(method, params)
            except LapError as error:
                entry["observed_error"] = {
                    "code": getattr(error, "code", None),
                    "message": str(error),
                }
            recorded_steps.append(entry)

        time.sleep(max(0, settle_ms) / 1000.0)
        final_snap = world.snapshot()
        world_summary = default_world_summary(final_snap)
        stop_ev.set()
        collector.join(timeout=2.0)
    finally:
        stop_ev.set()
        if world is not None:
            world.close()
        _terminate_group(proc)
        if sb is not None:
            sb.__exit__(None, None, None)

    # Persist pack artifacts (after process stopped & logs flushed).
    try:
        shutil.copyfile(stderr_path, pack / "stderr.log")
    except OSError:
        (pack / "stderr.log").write_bytes(b"")
    (pack / "steps.jsonl").write_text(
        "".join(json.dumps(s, ensure_ascii=False) + "\n" for s in recorded_steps),
        encoding="utf-8",
    )
    (pack / "events.jsonl").write_text(
        "".join(json.dumps(e, ensure_ascii=False) + "\n" for e in events),
        encoding="utf-8",
    )
    traces.sort(key=lambda t: t["request_index"])
    (pack / "model_trace.jsonl").write_text(
        "".join(json.dumps(t, ensure_ascii=False) + "\n" for t in traces),
        encoding="utf-8",
    )
    ledger = ledger_totals(Path(state_dir) / "jing.sqlite3")
    (pack / "usage_ledger.json").write_text(
        json.dumps(ledger, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    (pack / "final_world_summary.json").write_text(
        json.dumps(world_summary, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    if export_db:
        _backup_db(Path(state_dir), pack / "jing.sqlite3")
    meta = {
        "version": 1,
        "app_binary": str(app_binary),
        "settle_ms": settle_ms,
        "step_count": len(recorded_steps),
        "model_trace_count": len(traces),
        "session_timeouts": _read_timeout_kv_snapshot(Path(state_dir) / "jing.sqlite3"),
        "timeout_clock_mode": "real_wall_clock_ms",
    }
    (pack / "meta.json").write_text(
        json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    shutil.rmtree(work, ignore_errors=True)
    return {
        "pack_dir": str(pack),
        "steps": len(recorded_steps),
        "traces": len(traces),
        "ledger": ledger,
        "world": world_summary,
    }


def replay_repro(
    pack_dir: str,
    app_binary: str | None = None,
    *,
    extra_env: dict[str, str] | None = None,
    speed: float = 1.0,
    use_sandbox: bool = True,
    app_extra_args: list[str] | None = None,
    session_timeout_settings: dict[str, int] | None = None,
    timeout_scale: float = 1.0,
) -> dict[str, Any]:
    pack = Path(pack_dir)
    meta = json.loads((pack / "meta.json").read_text(encoding="utf-8"))
    effective_timeouts = {
        k: int(v) for k, v in (meta.get("session_timeouts") or {}).items() if k in TIMEOUT_KEYS
    }
    if session_timeout_settings:
        for k, v in session_timeout_settings.items():
            if k in TIMEOUT_KEYS:
                effective_timeouts[k] = int(v)
    if timeout_scale != 1.0:
        effective_timeouts = {
            k: max(1, int(round(v * timeout_scale))) for k, v in effective_timeouts.items()
        }
    expected_world = json.loads((pack / "final_world_summary.json").read_text(encoding="utf-8"))
    expected_ledger = json.loads((pack / "usage_ledger.json").read_text(encoding="utf-8"))
    recorded_steps = [
        json.loads(l) for l in (pack / "steps.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()
    ]
    traces = [
        json.loads(l) for l in (pack / "model_trace.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()
    ]
    traces.sort(key=lambda t: t["request_index"])

    cursor = {"idx": 0}
    warnings: list[str] = []

    def replay_handler(req: dict[str, Any], index: int, ctx: dict[str, Any]) -> dict[str, Any]:
        i = cursor["idx"]
        cursor["idx"] += 1
        if i >= len(traces):
            warnings.append(f"model call #{i+1} exceeded recorded trace count {len(traces)}")
            return {"content": "[replay trace exhausted]"}
        t = traces[i]
        msg_count = len(req.get("messages") or [])
        rec_msgs = int(t.get("request_msg_count", msg_count))
        if abs(msg_count - rec_msgs) > max(4, rec_msgs // 2):
            warnings.append(
                f"call #{i+1} message count differs (replay {msg_count} vs recorded {rec_msgs}); replaying by index anyway"
            )
        return {
            "raw_response": {
                "status": int(t["status"]),
                "headers": dict(t.get("headers") or {}),
                "body_b64": t["body_b64"],
            }
        }

    model = FakeModelServer(handler=replay_handler)
    work = tempfile.mkdtemp(prefix="repro-replay-")
    stderr_path = os.path.join(work, "stderr.log")
    state_dir = os.path.join(work, "state")
    workspace = os.path.join(work, "workspace")
    sock_path = os.path.join(work, "agency.sock")
    os.makedirs(workspace, exist_ok=True)

    binary = app_binary or meta["app_binary"]
    sb: VirtualKWinSandbox | None = None
    proc: subprocess.Popen | None = None
    world: LapWorld | None = None
    replay_world: dict[str, Any] = {}
    try:
        if use_sandbox:
            sb = VirtualKWinSandbox()
            sb.__enter__()
        env = sb.wrapped_env() if sb is not None else dict(os.environ)
        env.update({
            "JING_STATE_DIR": state_dir,
            "JING_WORKSPACE": workspace,
            "JING_ENDPOINT": model.endpoint,
            "JING_API_KEY": "repro-fake-key",
            "JING_MODEL": "deepseek-flash",
            "JING_DESKTOP_NOTIFY": "0",
            "JING_MODEL_RETRY_BACKOFF_MS": "20",
        })
        if extra_env:
            env.update(extra_env)
        err_f = open(stderr_path, "ab")
        out_f = open(os.path.join(work, "stdout.log"), "ab")
        try:
            proc = subprocess.Popen(
                [binary, "--agency", sock_path, *(app_extra_args or [])],
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=out_f,
                stderr=err_f,
                start_new_session=True,
            )
        finally:
            err_f.close()
            out_f.close()

        world = LapWorld(sock_path, timeout=20.0, connect_timeout=20.0)
        if effective_timeouts:
            _write_timeout_kv(Path(state_dir) / "jing.sqlite3", effective_timeouts, sid=None)
        time.sleep(0.8)  # match record pre-roll before first scheduled step
        prev_actual = 0.0
        for st in recorded_steps:
            if "set_timeout_settings" in st:
                _write_timeout_kv(Path(state_dir) / "jing.sqlite3", st["set_timeout_settings"], sid=None)
                continue
            cur_actual = float(st.get("actual_offset_ms", st.get("target_offset_ms", 0)))
            delta_ms = max(0.0, cur_actual - prev_actual) / max(0.05, speed)
            prev_actual = cur_actual
            if delta_ms > 0:
                time.sleep(min(delta_ms / 1000.0, 10.0))
            params = _subst_path(st.get("params"), work)
            try:
                world.call(st["method"], params)
            except LapError as error:
                warnings.append(f"replay step {st['method']} raised: {error}")

        time.sleep(max(0, int(meta.get("settle_ms", 2500))) / 1000.0 / max(0.1, speed))
        replay_world = default_world_summary(world.snapshot())
    finally:
        if world is not None:
            world.close()
        _terminate_group(proc)
        if sb is not None:
            sb.__exit__(None, None, None)

    replay_ledger = ledger_totals(Path(state_dir) / "jing.sqlite3")
    try:
        replay_stderr = (Path(stderr_path)).read_text(encoding="utf-8", errors="replace")
        (pack / "replay_stderr.log").write_text(replay_stderr, encoding="utf-8")
    except OSError:
        pass
    shutil.rmtree(work, ignore_errors=True)
    model.close()

    ledger_error = {
        k: replay_ledger.get(k, 0) - expected_ledger.get(k, 0)
        for k in ("row_count", "prompt_tokens", "completion_tokens", "total_tokens")
    }
    ledger_ok = all(v == 0 for v in ledger_error.values())
    world_diffs: list[str] = []
    for key, val in expected_world.items():
        if replay_world.get(key) != val:
            world_diffs.append(f"{key}: expected {val!r}, got {replay_world.get(key)!r}")
    return {
        "ok": ledger_ok and not world_diffs,
        "ledger_ok": ledger_ok,
        "ledger_error": ledger_error,
        "ledger_recorded": expected_ledger,
        "ledger_replay": replay_ledger,
        "world_match": not world_diffs,
        "world_diffs": world_diffs,
        "traces_recorded": len(traces),
        "model_calls_replayed": cursor["idx"],
        "warnings": warnings,
        "applied_timeouts": effective_timeouts,
    }
