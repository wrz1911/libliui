#!/usr/bin/env python3
"""fs_edit through a remote libliui-unixd FileProvider (--unix-socket).

The fake model asks for one fs_edit of a workspace file. The edit goes
through RemoteFileProvider::replace: temp file + file.write + file.sync +
unixd file.rename. Checks the result is atomic, the file mode is preserved,
the content is replaced, and no temporary sibling file is left behind.
"""

from __future__ import annotations

import json
import os
import queue
import stat
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        messages = request.get("messages", [])
        last = {}
        for item in reversed(messages):
            if item.get("role") != "system":
                last = item
                break
        last_user = ""
        for item in reversed(messages):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break
        with self.lock:
            type(self).requests.append(request)
        if last.get("role") == "tool":
            message = {"role": "assistant", "content": "远端原子编辑完成"}
        else:
            path = last_user.split()[-1] if last_user.split() else ""
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "remote-edit",
                        "type": "function",
                        "function": {
                            "name": "fs_edit",
                            "arguments": json.dumps(
                                {
                                    "path": path,
                                    "old_string": "alpha",
                                    "new_string": "ALPHA",
                                }
                            ),
                        },
                    }
                ],
            }
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_jing_remote_fs_edit.py <jing> <unixd>",
              file=sys.stderr)
        return 2
    jing_binary = os.path.abspath(sys.argv[1])
    unixd_binary = os.path.abspath(sys.argv[2])
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-remote-fs-edit-")
    workspace = os.path.join(state.name, "workspace")
    os.makedirs(workspace, exist_ok=True)
    target = os.path.join(workspace, "remote-edit.txt")
    with open(target, "w", encoding="utf-8") as handle:
        handle.write("alpha\nbeta\n")
    os.chmod(target, 0o750)

    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    daemon_socket = os.path.join(state.name, "unixd.sock")
    daemon = subprocess.Popen(
        [unixd_binary, "--socket", daemon_socket],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        text=True,
        cwd=state.name,
    )
    environment = os.environ.copy()
    environment.update(
        {
            "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{model.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": workspace,
        }
    )
    process = subprocess.Popen(
        [jing_binary, "--mode", "rpc", "--unix-socket", daemon_socket],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        bufsize=1,
        env=environment,
    )
    assert process.stdin is not None and process.stdout is not None
    incoming: queue.Queue[dict] = queue.Queue()

    def reader() -> None:
        for line in process.stdout:
            try:
                incoming.put(json.loads(line))
            except Exception:
                incoming.put({"raw": line})

    threading.Thread(target=reader, daemon=True).start()

    def wait_for(predicate, timeout: float = 20.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = incoming.get(timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError("timeout waiting for RPC output")

    try:
        deadline = time.monotonic() + 8
        while True:
            try:
                probe = subprocess.run(
                    ["sh", "-c", f"test -S {daemon_socket}"],
                    check=False,
                )
                if probe.returncode == 0:
                    break
            except OSError:
                pass
            if time.monotonic() >= deadline:
                raise RuntimeError("unixd socket did not appear")
            time.sleep(0.03)
        process.stdin.write(
            json.dumps(
                {"id": 1, "type": "prompt",
                 "text": f"fs-edit-test {target}"}
            ) + "\n"
        )
        process.stdin.flush()
        saw_approval = False
        tool_text = ""
        finished = False
        deadline = time.time() + 25.0
        while time.time() < deadline:
            value = wait_for(lambda item: True,
                             timeout=max(0.1, deadline - time.time()))
            if value.get("type") == "approval_request":
                saw_approval = True
                break
            if value.get("type") == "event":
                if (value.get("event") == "tool_result"
                        and value.get("title", "").startswith("fs_edit")):
                    tool_text = str(value.get("text", ""))
                if value.get("event") == "turn_finished":
                    finished = True
                    break
        if saw_approval:
            raise RuntimeError("workspace fs_edit asked for approval")
        if not finished:
            raise RuntimeError("turn did not finish")
        if '"atomic":true' not in tool_text:
            raise RuntimeError(f"fs_edit result is not atomic: {tool_text!r}")
        if '"replaced":1' not in tool_text:
            raise RuntimeError(f"fs_edit result count wrong: {tool_text!r}")
        with open(target, encoding="utf-8") as handle:
            content = handle.read()
        if content != "ALPHA\nbeta\n":
            raise RuntimeError(f"remote fs_edit content wrong: {content!r}")
        mode = stat.S_IMODE(os.stat(target).st_mode)
        if mode != 0o750:
            raise RuntimeError(f"remote fs_edit lost the file mode: {oct(mode)}")
        leftovers = [
            name for name in os.listdir(workspace)
            if ".jing-tmp-" in name
        ]
        if leftovers:
            raise RuntimeError(f"remote fs_edit left temp files: {leftovers}")
        process.stdin.write(json.dumps({"id": 9, "type": "shutdown"}) + "\n")
        process.stdin.flush()
        process.wait(timeout=15)
        if process.returncode != 0:
            raise RuntimeError(f"Jing exited with {process.returncode}")
        print("remote fs edit test passed")
        return 0
    except Exception as error:
        process.kill()
        print(f"remote fs edit test failed: {error}", file=sys.stderr)
        stderr = process.stderr.read() if process.stderr else ""
        if stderr:
            print(stderr, file=sys.stderr)
        return 1
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
        daemon.terminate()
        try:
            daemon.wait(timeout=5)
        except subprocess.TimeoutExpired:
            daemon.kill()
        model.shutdown()
        model.server_close()
        state.cleanup()


if __name__ == "__main__":
    raise SystemExit(main())
