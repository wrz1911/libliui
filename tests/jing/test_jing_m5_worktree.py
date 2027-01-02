#!/usr/bin/env python3
"""M5 thin git worktree optional primitive acceptance.
All git repositories manipulated here are fresh temporary git repos created inside tempfile dirs.
NEVER touches the project's own repo or the user desktop.
Part 1: headless RPC full lifecycle (session.new workspace_mode, settings/session.workspace enable, env_links,
        parallel non-overwrite, cwd/within_workspace worktree alignment, base_dirty & include_uncommitted,
        patch export + git apply --check on clean clone, safe cleanup protection & force cleanup with cwd restore).
Part 2: LAP command session.workspace smoke inside a private VirtualKWinSandbox."""

from __future__ import annotations

import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

NL = chr(10)
PROTO = "libliui-jing-rpc/2"


def sh(args: list[str], cwd: str | None = None) -> str:
    r = subprocess.run(args, cwd=cwd, capture_output=True, text=True, timeout=30)
    if r.returncode != 0:
        raise RuntimeError(f"cmd failed {args}: rc={r.returncode} stderr={r.stderr} stdout={r.stdout}")
    return r.stdout.strip()


def init_git_repo(path: str) -> None:
    os.makedirs(path, exist_ok=True)
    sh(["git", "init", "-b", "main"], cwd=path)
    sh(["git", "config", "user.name", "Test User"], cwd=path)
    sh(["git", "config", "user.email", "test@example.invalid"], cwd=path)
    sh(["git", "config", "commit.gpgsign", "false"], cwd=path)
    Path(path, ".gitignore").write_text("node_modules/\nbuild-jing/\n", encoding="utf-8")
    Path(path, "foo.txt").write_text("BASE_CONTENT\n", encoding="utf-8")
    os.makedirs(os.path.join(path, "node_modules"), exist_ok=True)
    Path(path, "node_modules", "pkg.js").write_text("export default 1;\n", encoding="utf-8")
    os.makedirs(os.path.join(path, "build-jing"), exist_ok=True)
    Path(path, "build-jing", "bin.cache").write_text("cached binary\n", encoding="utf-8")
    sh(["git", "add", "."], cwd=path)
    sh(["git", "commit", "-m", "init"], cwd=path)


class ModelHandler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = json.loads(self.rfile.read(length).decode("utf-8"))
        msgs = body.get("messages") or []
        last_user = ""
        last_u_idx = -1
        for i, m in enumerate(msgs):
            if isinstance(m, dict) and m.get("role") == "user":
                last_u_idx = i
                last_user = str(m.get("content", ""))
        has_shell_after = any(isinstance(m, dict) and m.get("role") == "tool" for m in msgs[last_u_idx + 1:])
        has_fs_after = has_shell_after

        def sse(chunks: list[dict]) -> None:
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Connection", "close")
            self.end_headers()
            for c in chunks:
                self.wfile.write(("data: " + json.dumps(c, ensure_ascii=False) + NL + NL).encode("utf-8"))
                self.wfile.flush()
            self.wfile.write(("data: [DONE]" + NL + NL).encode("utf-8"))
            self.wfile.flush()

        def tool_chunk(name: str, args: dict, cid: str) -> list[dict]:
            return [
                {"choices": [{"delta": {"tool_calls": [{"index": 0, "id": cid, "type": "function", "function": {"name": name, "arguments": json.dumps(args)}}]}, "index": 0}]},
                {"choices": [{"delta": {}, "finish_reason": "tool_calls", "index": 0}]},
            ]

        if last_user == "run_pwd_in_ws" and not has_shell_after:
            sse(tool_chunk("shell", {"command": "pwd"}, "call_m5_pwd"))
            return
        if last_user.startswith("edit_file_in_ws:") and not has_fs_after:
            target = last_user.split(":", 1)[1]
            sse(tool_chunk("fs_edit", {"path": target, "old_string": "BASE_CONTENT", "new_string": "WS_ALLOWED_EDIT"}, "call_m5_fedit"))
            return
        text = "M5_MODEL_DONE_OK"
        sse([
            {"choices": [{"delta": {"content": text}, "index": 0}]},
            {"choices": [{"delta": {}, "finish_reason": "stop", "index": 0}]},
        ])

    def log_message(self, *a):
        pass


class RpcClient:
    def __init__(self, path: str, auto_approve: bool = False):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(5.0)
        deadline = time.monotonic() + 10.0
        while True:
            try:
                self.sock.connect(path)
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        self.sock.settimeout(None)
        self.f = self.sock.makefile("rb")
        self.resp = {}
        self.approvals_seen = []
        self.auto_approve = auto_approve
        self.cv = threading.Condition()
        self.next_id = 0
        self.alive = True
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        for line in self.f:
            try:
                obj = json.loads(line.decode("utf-8"))
            except Exception:
                continue
            if obj.get("type") == "approval_request":
                self.approvals_seen.append(obj)
                if self.auto_approve:
                    self.send_raw({"type": "approval", "request_id": obj.get("request_id", ""), "allow": True})
                continue
            with self.cv:
                if obj.get("type") == "response" and isinstance(obj.get("id"), int):
                    self.resp[obj["id"]] = obj
                self.cv.notify_all()
        with self.cv:
            self.alive = False
            self.cv.notify_all()

    def send_raw(self, msg: dict):
        with self.cv:
            self.sock.sendall((json.dumps(msg, ensure_ascii=False) + NL).encode("utf-8"))

    def call(self, payload: dict, timeout: float = 20.0) -> dict:
        with self.cv:
            self.next_id += 1
            cid = self.next_id
            self.send_raw(dict(payload, id=cid))
            deadline = time.monotonic() + timeout
            while cid not in self.resp:
                if not self.alive:
                    raise RuntimeError("rpc socket closed")
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError(f"rpc timeout {payload.get('type')}")
                self.cv.wait(min(rem, 0.2))
            return self.resp.pop(cid)

    def close(self):
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


def start_rpc_jing(binary: str, state_dir: str, ws_dir: str, endpoint: str) -> subprocess.Popen:
    env = dict(os.environ)
    for k in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "XAUTHORITY"):
        env.pop(k, None)
    env.update({
        "JING_ENDPOINT": endpoint,
        "JING_API_KEY": "k",
        "JING_MODEL": "fake-model",
        "JING_STATE_DIR": state_dir,
        "JING_WORKSPACE": ws_dir,
        "JING_DESKTOP_NOTIFY": "0",
        "JING_LANDLOCK_SANDBOX": "0",
    })
    proc = subprocess.Popen([binary, "--mode", "rpc", "--serve", "--headless"], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    sock = os.path.join(state_dir, "rpc-server.sock")
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline and not os.path.exists(sock):
        time.sleep(0.05)
    assert os.path.exists(sock), "rpc socket missing"
    return proc


def stop_proc(proc: subprocess.Popen | None):
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=6)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)
    if proc is not None:
        try:
            proc.communicate(timeout=3)
        except Exception:
            pass


def ws_call(cl: RpcClient, payload: dict) -> dict:
    return cl.call(dict({"type": "session.workspace"}, **payload))


def run_session_turn(cl: RpcClient, sid: str, text: str, marker: str) -> list[dict]:
    ents0 = cl.call({"type": "session.entries", "session_id": sid, "limit": 500})["data"]["entries"]
    bseq = max((int(e["seq"]) for e in ents0), default=0)
    cl.call({"type": "prompt", "session_id": sid, "text": text})
    time.sleep(0.05)
    deadline = time.monotonic() + 15.0
    while time.monotonic() < deadline:
        st = cl.call({"type": "get_state", "session_id": sid})["data"]
        ents = cl.call({"type": "session.entries", "session_id": sid, "limit": 500})["data"]["entries"]
        new_ents = [e for e in ents if int(e["seq"]) > bseq]
        if not st.get("busy") and any(marker in str(e.get("text", "")) for e in new_ents):
            return new_ents
        time.sleep(0.05)
    raise AssertionError(f"turn timeout for {sid} text={text}")


def part1_rpc(binary: str, tmp: str) -> dict:
    repo = os.path.join(tmp, "repo")
    init_git_repo(repo)
    srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    proc = start_rpc_jing(binary, os.path.join(tmp, "state_rpc"), os.path.join(tmp, "ws_def"),
                          f"http://127.0.0.1:{srv.server_port}/chat/completions")
    cl = RpcClient(os.path.join(tmp, "state_rpc", "rpc-server.sock"), auto_approve=False)
    try:
        assert cl.call({"type": "hello", "protocol": PROTO}).get("ok") is True

        # Default shared unchanged:
        rs_def = cl.call({"type": "session.new"})
        sid_def = rs_def["data"]["id"]
        assert rs_def["data"].get("workspace_mode") == "shared", rs_def
        q_def = ws_call(cl, {"session_id": sid_def})
        assert q_def.get("ok") and q_def["data"]["mode"] == "shared", q_def

        # Session A enabled via session.new workspace_mode="worktree":
        ra = cl.call({"type": "session.new", "workspace_mode": "worktree", "source_repo": repo})
        assert ra.get("ok") is True and ra["data"].get("workspace_mode") == "worktree", ra
        wsa = ra["data"]["workspace"]
        wt_a = wsa["worktree_path"]
        br_a = wsa["branch"]
        sid_a = ra["data"]["id"]
        assert os.path.isdir(wt_a), wt_a
        assert not wt_a.startswith(repo + os.sep), f"worktree must NOT be inside source repo: {wt_a}"
        assert Path(wt_a).parent.name == ".jing-worktrees", wt_a
        assert br_a.startswith("jing/session-"), br_a
        assert wsa.get("base_dirty") is False, wsa
        assert not os.path.lexists(os.path.join(wt_a, "node_modules")), "node_modules must NOT be linked by default"
        assert not os.path.lexists(os.path.join(wt_a, "build-jing")), "build dir must NOT be linked/copied by default"

        # Session B enabled via session.workspace workspace_mode="worktree" with env_links=["node_modules"]:
        rb = cl.call({"type": "session.new"})
        sid_b = rb["data"]["id"]
        r_en_b = ws_call(cl, {"session_id": sid_b, "workspace_mode": "worktree", "source_repo": repo, "env_links": ["node_modules"]})
        assert r_en_b.get("ok") and r_en_b["data"]["reused"] is False, r_en_b
        wsb = r_en_b["data"]
        wt_b, br_b = wsb["worktree_path"], wsb["branch"]
        assert wt_b != wt_a and br_b != br_a
        assert os.path.islink(os.path.join(wt_b, "node_modules")), "explicit env_links should create symlink"
        assert os.path.realpath(os.path.join(wt_b, "node_modules")) == os.path.realpath(os.path.join(repo, "node_modules"))
        assert not os.path.lexists(os.path.join(wt_b, "build-jing")), "build dir never linked"

        # Idempotent reuse on B:
        r_reuse = ws_call(cl, {"session_id": sid_b, "workspace_mode": "worktree", "source_repo": repo, "env_links": ["node_modules"]})
        assert r_reuse.get("ok") and r_reuse["data"]["reused"] is True and r_reuse["data"]["worktree_path"] == wt_b, r_reuse

        # Real parallel non-overwrite & independent git branch state:
        Path(wt_a, "foo.txt").write_text("AAA_BRANCH_A\n", encoding="utf-8")
        Path(wt_b, "foo.txt").write_text("BBB_BRANCH_B\n", encoding="utf-8")
        sh(["git", "checkout", "-b", "feature/in-a-only"], cwd=wt_a)
        assert Path(wt_a, "foo.txt").read_text(encoding="utf-8") == "AAA_BRANCH_A\n"
        assert Path(wt_b, "foo.txt").read_text(encoding="utf-8") == "BBB_BRANCH_B\n"
        assert Path(repo, "foo.txt").read_text(encoding="utf-8") == "BASE_CONTENT\n", "main repo must stay untouched"
        assert sh(["git", "rev-parse", "--abbrev-ref", "HEAD"], cwd=wt_b) == br_b

        # Slot cwd switched to worktree (shell pwd):
        cl.call({"type": "settings.set", "session_id": sid_a, "permission_mode": "full_access"})
        ents_a = run_session_turn(cl, sid_a, "run_pwd_in_ws", "M5_MODEL_DONE_OK")
        tool_outs = [str(e.get("text", "")) for e in ents_a if e.get("kind") == "tool"]
        assert any(os.path.realpath(wt_a) in t for t in tool_outs), f"slot shell cwd not worktree: {tool_outs}"

        # within_workspace boundary: in workspace_write mode, editing own worktree file is approved-free; editing main repo requires approval.
        cl.call({"type": "settings.set", "session_id": sid_a, "permission_mode": "workspace_write"})
        # Own worktree edit (old_string currently AAA_BRANCH_A, edit it):
        r_edit_own = run_session_turn(cl, sid_a, "edit_file_in_ws:" + os.path.join(wt_a, "foo.txt"), "M5_MODEL_DONE_OK")
        own_ok = any("WS_ALLOWED_EDIT" in str(Path(wt_a, "foo.txt").read_text(encoding="utf-8")) for _ in [0]) and "file_changed" not in str(r_edit_own)
        # fs_edit for old_string=BASE_CONTENT on own file (which is AAA_BRANCH_A) returns not-found (proves NO approval needed to reach edit check, or edit succeeds):
        own_tools = [str(e.get("text", "")) for e in r_edit_own if e.get("kind") == "tool"]
        assert any("未找到" in t or "WS_ALLOWED_EDIT" in t or '"replaced"' in t for t in own_tools), f"own worktree edit should not need approval: {own_tools}"

        # Main repo file is outside session worktree -> requires approval; our client auto_approve=False and won't approve it.
        # Verify get_state reports approval_pending OR write is blocked by workspace guard:
        ents0 = cl.call({"type": "session.entries", "session_id": sid_a, "limit": 500})["data"]["entries"]
        bseq = max((int(e["seq"]) for e in ents0), default=0)
        cl.call({"type": "prompt", "session_id": sid_a, "text": "edit_file_in_ws:" + os.path.join(repo, "foo.txt")})
        saw_pending_or_block = False
        deadline = time.monotonic() + 8.0
        while time.monotonic() < deadline:
            st = cl.call({"type": "get_state", "session_id": sid_a})["data"]
            if st.get("approval_pending"):
                saw_pending_or_block = True
                cl.call({"type": "approval", "session_id": sid_a, "allow": False})
                break
            time.sleep(0.1)
        # Wait turn finish after denial or immediate block:
        deadline = time.monotonic() + 8.0
        while time.monotonic() < deadline:
            st = cl.call({"type": "get_state", "session_id": sid_a})["data"]
            if not st.get("busy"):
                break
            time.sleep(0.1)
        assert saw_pending_or_block, "editing main repo outside session worktree should require approval in workspace_write mode"
        assert Path(repo, "foo.txt").read_text(encoding="utf-8") == "BASE_CONTENT\n", "main repo must not be modified after denied approval"

        # base_dirty & include_uncommitted:
        with open(os.path.join(repo, "foo.txt"), "a", encoding="utf-8") as f:
            f.write("UNCOMMITTED_LINE\n")
        r_c = cl.call({"type": "session.new", "workspace_mode": "worktree", "source_repo": repo})
        assert r_c.get("ok"), r_c
        wt_c = r_c["data"]["workspace"]["worktree_path"]
        assert r_c["data"]["workspace"]["base_dirty"] is True and r_c["data"]["workspace"]["base_dirty_files"], r_c["data"]["workspace"]
        assert "UNCOMMITTED_LINE" not in Path(wt_c, "foo.txt").read_text(encoding="utf-8")

        r_d = cl.call({"type": "session.new", "workspace_mode": "worktree", "source_repo": repo, "include_uncommitted": True})
        assert r_d.get("ok"), r_d
        wt_d = r_d["data"]["workspace"]["worktree_path"]
        assert "UNCOMMITTED_LINE" in Path(wt_d, "foo.txt").read_text(encoding="utf-8"), "include_uncommitted should apply source diff into new worktree"

        # Patch export and git apply --check on a clean clone:
        q_patch = ws_call(cl, {"session_id": sid_b, "export_patch": True})
        assert q_patch.get("ok") and os.path.isfile(q_patch["data"]["patch_path"]) and q_patch["data"]["patch_bytes"] > 0, q_patch
        assert q_patch["data"]["dirty"] is True and isinstance(q_patch["data"]["untracked_files"], list)
        clean_clone = os.path.join(tmp, "clean_clone")
        sh(["git", "clone", repo, clean_clone])
        # clean_clone needs .gitignore etc committed base file clean:
        subprocess.run(["git", "checkout", "--", "foo.txt"], cwd=clean_clone, check=True, capture_output=True)
        sh(["git", "apply", "--check", q_patch["data"]["patch_path"]], cwd=clean_clone)

        # Non-git source_repo rejected cleanly on an unbound fresh session:
        plain_dir = os.path.join(tmp, "not_a_repo")
        os.makedirs(plain_dir, exist_ok=True)
        sid_ng = cl.call({"type": "session.new"})["data"]["id"]
        r_ng = ws_call(cl, {"session_id": sid_ng, "workspace_mode": "worktree", "source_repo": plain_dir})
        assert r_ng.get("ok") is False and "git" in r_ng.get("error", ""), r_ng
        # Bound session with a DIFFERENT source_repo is rejected (never silently ignored):
        other_repo = os.path.join(tmp, "other_repo")
        init_git_repo(other_repo)
        r_diff_src = ws_call(cl, {"session_id": sid_b, "workspace_mode": "worktree", "source_repo": other_repo})
        assert r_diff_src.get("ok") is False and "已绑定源仓库" in r_diff_src.get("error", ""), r_diff_src

        # Safe cleanup protection (session A dirty -> cleanup without force must be rejected and preserve files):
        c_noforce = ws_call(cl, {"session_id": sid_a, "cleanup": True})
        assert c_noforce.get("ok") is True and c_noforce["data"].get("cleaned") is False and c_noforce["data"].get("refused") is True, c_noforce
        assert isinstance(c_noforce["data"].get("dirty_files"), list) and len(c_noforce["data"]["dirty_files"]) > 0, c_noforce
        assert os.path.isdir(wt_a), "dirty worktree must not be deleted without force"

        # force cleanup: deletes worktree, removes branch, restores workspace_root to source_repo and updates slot cwd:
        c_force = ws_call(cl, {"session_id": sid_a, "cleanup": True, "force": True})
        assert c_force.get("ok") and c_force["data"].get("cleaned") is True, c_force
        assert not os.path.exists(wt_a), f"worktree dir should be removed: {wt_a}"
        assert c_force["data"]["workspace_mode"] == "shared"
        assert os.path.realpath(c_force["data"]["workspace_root"]) == os.path.realpath(repo)
        # Slot cwd restored to repo (shell pwd works, no deleted dir error):
        cl.call({"type": "settings.set", "session_id": sid_a, "permission_mode": "full_access"})
        ents_after_clean = run_session_turn(cl, sid_a, "run_pwd_in_ws", "M5_MODEL_DONE_OK")
        clean_tools = [str(e.get("text", "")) for e in ents_after_clean if e.get("kind") == "tool"]
        assert any(os.path.realpath(repo) in t for t in clean_tools), f"slot cwd not restored after worktree cleanup: {clean_tools}"

        # Worktrees never removed by session list/other turns (C and D still on disk):
        assert os.path.isdir(wt_c) and os.path.isdir(wt_d)

        return {
            "worktree_outside_source_dir": True,
            "session_new_and_workspace_enable_both_work": True,
            "env_links_explicit_and_build_dir_never_linked": True,
            "parallel_writes_and_git_checkout_zero_overlap": True,
            "slot_shell_cwd_is_worktree": True,
            "within_workspace_main_repo_needs_approval_own_tree_free": True,
            "base_dirty_honest_and_include_uncommitted_works": True,
            "patch_export_git_apply_check_ok": True,
            "safe_cleanup_blocks_dirty_and_force_restores_cwd": True,
        }
    finally:
        cl.close()
        stop_proc(proc)
        srv.shutdown()
        srv.server_close()


def part2_lap(binary: str, tmp: str) -> dict:
    try:
        from testkit import LapWorld
        from testkit.kwin_sandbox import VirtualKWinSandbox
    except Exception as e:
        return {"lap_part_skipped_reason": f"testkit import failed: {e}"}
    if not shutil.which("kwin_wayland"):
        return {"lap_part_skipped_reason": "kwin_wayland not installed"}
    repo2 = os.path.join(tmp, "repo2_lap")
    init_git_repo(repo2)
    with VirtualKWinSandbox() as sb:
        env = sb.wrapped_env()
        env.update({
            "JING_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_API_KEY": "k",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": os.path.join(tmp, "state_lap"),
            "JING_WORKSPACE": os.path.join(tmp, "ws_lap"),
            "JING_DESKTOP_NOTIFY": "0",
        })
        sock = os.path.join(tmp, "lap-agency.sock")
        proc = subprocess.Popen([binary, "--agency", sock], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        w = None
        try:
            w = LapWorld(sock, timeout=15.0, connect_timeout=10.0)
            w.wait_node("jing.session", timeout=10.0)
            desc = w.describe()
            cmd_names = {c.get("name") for c in desc.get("commands", [])}
            assert "session.workspace" in cmd_names, cmd_names
            # Query default shared:
            q0 = w.command("session.workspace", {})
            assert q0.get("mode") == "shared" or (isinstance(q0.get("result"), dict) and q0["result"].get("mode") == "shared"), q0
            r = w.command("session.workspace", {"workspace_mode": "worktree", "source_repo": repo2})
            # result layer may wrap ok/mode directly or under result.result depending on protocol wrapper:
            payload = r.get("result", r) if isinstance(r, dict) else {}
            wt = payload.get("worktree_path") or r.get("worktree_path")
            assert wt and os.path.isdir(wt), f"LAP session.workspace worktree failed: {r}"
            assert wt.startswith(os.path.dirname(repo2) + os.sep + ".jing-worktrees" + os.sep), wt
            # export patch via LAP:
            ep = w.command("session.workspace", {"export_patch": True})
            ep_p = ep.get("result", ep)
            assert ep_p.get("patch_path") and os.path.isfile(ep_p["patch_path"]), ep
            # cleanup force via LAP:
            clp = w.command("session.workspace", {"cleanup": True, "force": True})
            clp_p = clp.get("result", clp)
            assert clp_p.get("cleaned") is True and not os.path.exists(wt), clp
            return {"lap_describe_and_workspace_lifecycle_ok": True}
        finally:
            if w is not None:
                try:
                    w.close()
                except Exception:
                    pass
            stop_proc(proc)


def main() -> int:
    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="jing-m5-wt-test-") as tmp:
        try:
            out = {"rpc_part": part1_rpc(binary, tmp)}
            out["lap_part"] = part2_lap(binary, tmp)
            print("M5_WT_RESULT " + json.dumps(out, ensure_ascii=False), flush=True)
            return 0
        except Exception:
            import traceback
            traceback.print_exc()
            return 1


if __name__ == "__main__":
    raise SystemExit(main())
