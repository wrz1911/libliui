#!/usr/bin/env python3
"""L2-5: Human input (mouse click + keyboard keys) advances World seq passively.

Uses KWin's own org_kde_kwin_fake_input protocol inside a private
VirtualKWinSandbox (kwin_wayland --virtual does not expose upstream virtual-keyboard
nor libinput uinput). After subscribing, sends ZERO Agency requests until a push
with seq > sub_seq arrives.
"""
from __future__ import annotations

import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit.kwin_sandbox import ensure_isolated_display, KwinSandboxUnavailable  # noqa: E402
from testkit.lap_client import LapWorld  # noqa: E402


def build_helper(out_dir: str) -> str:
    src = Path(__file__).resolve().parents[1] / "testkit" / "kwin_fake_input.cpp"
    out = os.path.join(out_dir, "kwin_fake_input")
    flags = subprocess.run(
        ["pkg-config", "--cflags", "--libs", "wayland-client"],
        capture_output=True, text=True, timeout=10, check=True,
    ).stdout.split()
    compiler = shutil.which("clang++") or shutil.which("g++")
    subprocess.run(
        [compiler, "-std=c++20", str(src), "-o", out, *flags],
        capture_output=True, text=True, timeout=60, check=True,
    )
    return out


def main() -> int:
    if shutil.which("pkg-config") is None:
        print("SKIP: pkg-config missing")
        return 0
    try:
        ensure_isolated_display()
    except KwinSandboxUnavailable as exc:
        print(f"SKIP: {exc}")
        return 0
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland display available")
        return 0

    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="jing-human-seq-") as root:
        helper = build_helper(root)
        state = os.path.join(root, "state")
        ws = os.path.join(root, "ws")
        os.makedirs(ws, exist_ok=True)
        env = os.environ.copy()
        env.update({
            "JING_STATE_DIR": state,
            "JING_WORKSPACE": ws,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_API_KEY": "test",
        })
        subprocess.run(
            [binary, "--mode", "rpc"],
            input='{"id":1,"type":"shutdown"}\n',
            env=env, capture_output=True, text=True, timeout=30, check=True,
        )
        sock_path = os.path.join(root, "agency.sock")
        proc = subprocess.Popen(
            [binary, "--agency", sock_path, "--quit-after-ms", "60000"],
            env=env, cwd=ws, stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        lw = None
        try:
            lw = LapWorld(sock_path, connect_timeout=15.0)
            snap0 = lw.snapshot()
            target = next(
                (n for n in snap0.get("nodes", []) if n.get("id") == "jing.wish"),
                None,
            )
            if target is None:
                target = next(
                    (n for n in snap0.get("nodes", [])
                     if "set_text" in (n.get("actions") or [])
                     and n.get("role") in ("text_field", "text_area")),
                    None,
                )
            if target is None:
                print("FAIL: no input node found")
                return 1
            b = target.get("bounds") or [0, 0, 0, 0]
            cx = b[0] + max(10.0, b[2] / 2.0)
            cy = b[1] + max(5.0, b[3] / 2.0)

            # Activate Jing surface in KWin first (Wayland routes keys by wl_keyboard.enter).
            subprocess.run([helper, "click", "900", "500"], env=env, timeout=15, check=True)
            time.sleep(0.35)
            lw.act(target["id"], "focus")
            time.sleep(0.25)
            snap_ready = lw.snapshot()
            node_ready = next((n for n in snap_ready.get("nodes", []) if n.get("id") == target["id"]), {})
            base_seq = int(snap_ready["seq"])
            sub = lw.call("observe.subscribe", {"diff": True})
            sub_seq = max(base_seq, int(sub.get("seq", base_seq)))
            while lw.client.next_event(timeout=0.05) is not None:
                pass

            # From here on: ZERO Agency requests until passive push arrives.
            # Pure keyboard presses of KEY_Z (44) via KWin fake_input -> wl_keyboard.
            subprocess.run([helper, "key", "44", "4"], env=env, timeout=15, check=True)

            got_push = None
            pushes = []
            targets_seen = []
            deadline = time.monotonic() + 6.0
            while time.monotonic() < deadline:
                ev = lw.client.next_event(timeout=max(0.05, deadline - time.monotonic()))
                if ev is None:
                    break
                pushes.append(ev)
                params = ev.get("params", {}) if isinstance(ev, dict) else {}
                seq = int(params.get("seq", 0) or 0)
                tname = params.get("target", "")
                targets_seen.append((params.get("type"), tname, seq))
                if (ev.get("method") == "observe.event" and seq > sub_seq
                        and params.get("type") == "node.changed" and tname == target["id"]):
                    got_push = ev
                    break

            snap_after = lw.snapshot()
            node_after = next((n for n in snap_after.get("nodes", []) if n.get("id") == target["id"]), {})
            val_after = str(node_after.get("value", ""))
            ok = got_push is not None and "zzzz" in val_after and int(snap_after["seq"]) > sub_seq
            print(
                f"human-input-seq: target={target['id']} focused_before={node_ready.get('focused')} "
                f"base_seq={base_seq} sub_seq={sub_seq} after_seq={snap_after['seq']} "
                f"passive_push_seq={(got_push or {}).get('params', {}).get('seq')} "
                f"pushes={len(pushes)} text_landed={'zzzz' in val_after}"
            )
            if not ok:
                print(f"FAIL: targets_seen={targets_seen[:12]} val_after={val_after!r}")
                return 1
            print("PASS: human keyboard keys advanced World seq and pushed target change without Agent polling")
            return 0
        finally:
            if lw is not None:
                try:
                    lw.client.close()
                except Exception:
                    pass
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())