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
            words = last_user.split()
            command = words[0] if words else ""
            name = "fs_edit"
            call_id = "remote-edit"
            arguments = {
                "path": words[-1] if words else "",
                "old_string": "alpha",
                "new_string": "ALPHA",
            }
            if command == "watch-create":
                name = "fs_watch"
                call_id = "remote-watch-create"
                arguments = {"path": words[-1], "recursive": True}
            elif command == "watch-poll":
                name = "fs_watch_poll"
                call_id = "remote-watch-poll"
                arguments = {"watch_id": words[-1], "wait_ms": 0}
            elif command == "watch-close":
                name = "fs_watch_close"
                call_id = "remote-watch-close"
                arguments = {"watch_id": words[-1]}
            elif command == "process-list":
                name = "process_list"
                call_id = "remote-process-list"
                arguments = {"limit": 1000}
            elif command == "process-inspect":
                name = "process_inspect"
                call_id = "remote-process-inspect"
                arguments = {"pid": int(words[-1])}
            elif command == "process-tree":
                name = "process_tree"
                call_id = "remote-process-tree"
                arguments = {"pid": int(words[-1]), "limit": 1000}
            elif command == "journal-query":
                name = "journal_query"
                call_id = "remote-journal-query"
                arguments = {"scope": "all", "boot": "current", "limit": 1}
            elif command == "operation-search":
                name = "operation_search"
                call_id = "remote-operation-search"
                arguments = {"query": "", "limit": 100}
            elif command == "operation-context":
                name = "operation_context"
                call_id = "remote-operation-context"
                arguments = {"operation_id": int(words[-1]),
                             "journal_limit": 5}
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": call_id,
                        "type": "function",
                        "function": {
                            "name": name,
                            "arguments": json.dumps(arguments),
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

        def call_remote_tool(request_id: int, text: str,
                             title: str) -> str:
            process.stdin.write(
                json.dumps({"id": request_id, "type": "prompt",
                            "text": text}) + "\n"
            )
            process.stdin.flush()
            result_text = ""
            deadline = time.time() + 20.0
            while time.time() < deadline:
                value = wait_for(
                    lambda item: True,
                    timeout=max(0.1, deadline - time.time()),
                )
                if value.get("type") == "approval_request":
                    raise RuntimeError(f"{title} unexpectedly asked approval")
                if value.get("type") != "event":
                    continue
                if (value.get("event") == "tool_result"
                        and value.get("title", "").startswith(title)):
                    result_text = str(value.get("text", ""))
                if value.get("event") == "turn_finished":
                    break
            if not result_text:
                raise RuntimeError(f"{title} returned no result")
            return result_text

        watch_text = call_remote_tool(
            10, f"watch-create {workspace}", "fs_watch"
        )
        watch = json.loads(watch_text)
        watch_id = watch.get("watch_id", "")
        if not watch_id or watch.get("polling") is not False:
            raise RuntimeError(f"remote watch is not polling: {watch_text}")
        nested = os.path.join(workspace, "nested")
        os.makedirs(nested, exist_ok=True)
        watched_file = os.path.join(nested, "event.txt")
        with open(watched_file, "w", encoding="utf-8") as handle:
            handle.write("created")
        created = json.loads(call_remote_tool(
            11, f"watch-poll {watch_id}", "fs_watch_poll"
        ))
        if not any(event.get("path") == watched_file and
                   event.get("events") == "create"
                   for event in created.get("events", [])):
            raise RuntimeError(f"remote watch missed create: {created}")
        with open(watched_file, "a", encoding="utf-8") as handle:
            handle.write("-modified")
        modified = json.loads(call_remote_tool(
            12, f"watch-poll {watch_id}", "fs_watch_poll"
        ))
        if not any(event.get("path") == watched_file and
                   event.get("events") == "modify"
                   for event in modified.get("events", [])):
            raise RuntimeError(f"remote watch missed modify: {modified}")
        os.unlink(watched_file)
        deleted = json.loads(call_remote_tool(
            13, f"watch-poll {watch_id}", "fs_watch_poll"
        ))
        if not any(event.get("path") == watched_file and
                   event.get("events") == "delete"
                   for event in deleted.get("events", [])):
            raise RuntimeError(f"remote watch missed delete: {deleted}")
        closed = json.loads(call_remote_tool(
            14, f"watch-close {watch_id}", "fs_watch_close"
        ))
        if closed.get("closed") is not True:
            raise RuntimeError(f"remote watch close failed: {closed}")

        listed = json.loads(call_remote_tool(
            15, "process-list", "process_list"
        ))
        if not any(item.get("pid") == daemon.pid
                   for item in listed.get("processes", [])):
            raise RuntimeError(f"remote process list missed unixd: {listed}")
        inspected = json.loads(call_remote_tool(
            16, f"process-inspect {daemon.pid}", "process_inspect"
        ))
        if (inspected.get("pid") != daemon.pid or
                unixd_binary not in inspected.get("cmdline", "")):
            raise RuntimeError(f"remote process inspect mismatch: {inspected}")
        tree = json.loads(call_remote_tool(
            17, f"process-tree {daemon.pid}", "process_tree"
        ))
        nodes = tree.get("nodes", [])
        if not nodes or nodes[0].get("pid") != daemon.pid:
            raise RuntimeError(f"remote process tree has wrong root: {tree}")
        missing = call_remote_tool(
            18, "process-inspect 99999999", "process_inspect"
        )
        if not missing or missing.lstrip().startswith("{"):
            raise RuntimeError(f"missing process returned a fake object: {missing}")
        journal = json.loads(call_remote_tool(
            19, "journal-query", "journal_query"
        ))
        if (not isinstance(journal.get("entries"), list) or
                not journal.get("host", {}).get("host_id") or
                not journal.get("host", {}).get("boot_id")):
            raise RuntimeError(f"remote journal result lacks host identity: {journal}")
        operation_list = json.loads(call_remote_tool(
            20, "operation-search", "operation_search"
        ))
        operations = operation_list.get("operations", [])
        operation_id = next(
            (item.get("id") for item in operations
             if item.get("tool") == "fs_edit"),
            None,
        )
        if operation_id is None:
            raise RuntimeError(f"remote operation_search missed fs_edit: {operation_list}")
        context = json.loads(call_remote_tool(
            21, f"operation-context {operation_id}", "operation_context"
        ))
        context_journal = context.get("journal", {})
        if (context_journal.get("available") is not True or
                context_journal.get("exec_host_kind") != "remote" or
                not context_journal.get("exec_host_id") or
                not context_journal.get("exec_boot_id")):
            raise RuntimeError(f"remote operation journal attribution failed: {context}")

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
