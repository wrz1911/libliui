#!/usr/bin/env python3
"""End-to-end JSONL RPC mode test for Jing."""

from __future__ import annotations

import json
import os
import queue
import sqlite3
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
        last_user = ""
        for item in reversed(request.get("messages", [])):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break
        with self.lock:
            type(self).requests.append(request)
            count = len(type(self).requests)
        def last_history_message(messages: list[dict]) -> dict:
            # Runtime state (time/usage/todos/goal) is sent as trailing
            # system messages after the history; ignore only those.
            for item in reversed(messages):
                if item.get("role") != "system":
                    return item
            return {}

        if "big-output-test" in last_user:
            messages = request.get("messages", [])
            last = last_history_message(messages)
            if last.get("role") == "tool":
                tool_text = str(last.get("content", ""))
                if '"artifact_id"' in tool_text and '"preview_head"' in tool_text:
                    message = {"role": "assistant", "content": "大输出已折叠"}
                else:
                    message = {"role": "assistant", "content": "UNFOLDED"}
            else:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "rpc-big",
                            "type": "function",
                            "function": {
                                "name": "shell",
                                "arguments": json.dumps(
                                    {"command": "seq 1 20000"}
                                ),
                            },
                        }
                    ],
                }
        elif "question-test" in last_user or "question-skip-test" in last_user:
            messages = request.get("messages", [])
            last = last_history_message(messages)
            tool_text = (
                str(last.get("content", ""))
                if last.get("role") == "tool"
                else ""
            )
            if not tool_text:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "rpc-question",
                            "type": "function",
                            "function": {
                                "name": "ask_user_question",
                                "arguments": json.dumps(
                                    {
                                        "header": "选择分支",
                                        "question": "先走哪条路？",
                                        "options": [
                                            {"label": "选项甲"},
                                            {"label": "选项乙"},
                                        ],
                                    },
                                    ensure_ascii=False,
                                ),
                            },
                        }
                    ],
                }
            else:
                prefix = (
                    "跳过了"
                    if "question-skip-test" in last_user
                    else "选择结果："
                )
                message = {"role": "assistant", "content": prefix + tool_text}
        elif "question-free-test" in last_user:
            messages = request.get("messages", [])
            last = last_history_message(messages)
            tool_text = (
                str(last.get("content", ""))
                if last.get("role") == "tool"
                else ""
            )
            if not tool_text:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "rpc-question-free",
                            "type": "function",
                            "function": {
                                "name": "ask_user_question",
                                "arguments": json.dumps(
                                    {
                                        "header": "自由回答",
                                        "question": "还有什么需要补充？",
                                        "allow_free_text": True,
                                        "options": [
                                            {"label": "无需补充"},
                                        ],
                                    },
                                    ensure_ascii=False,
                                ),
                            },
                        }
                    ],
                }
            else:
                message = {"role": "assistant",
                           "content": "自由回答结果：" + tool_text}
        elif "abort-test" in last_user:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "rpc-abort",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps(
                                {"command": "printf rpc-abort"}
                            ),
                        },
                    }
                ],
            }
        elif "slow-abort" in last_user:
            time.sleep(4.0)
            message = {"role": "assistant", "content": "slow done"}
        elif "RPC after abort" in last_user:
            message = {"role": "assistant", "content": "RPC recovered"}
        elif "full-access-test" in last_user:
            messages = request.get("messages", [])
            last = last_history_message(messages)
            if last.get("role") == "tool":
                message = {"role": "assistant", "content": "完全权限通过"}
            else:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "rpc-full-access",
                            "type": "function",
                            "function": {
                                "name": "shell",
                                "arguments": json.dumps(
                                    {"command": "printf full-access-ok"}
                                ),
                            },
                        }
                    ],
                }
        elif "timer-test" in last_user:
            messages = request.get("messages", [])
            last = last_history_message(messages)
            if last.get("role") == "tool":
                message = {"role": "assistant", "content": "定时器已安排"}
            else:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "rpc-timer",
                            "type": "function",
                            "function": {
                                "name": "schedule_timer",
                                "arguments": json.dumps(
                                    {"delay_ms": 1000,
                                     "prompt": "timer fired"},
                                    ensure_ascii=False,
                                ),
                            },
                        }
                    ],
                }
        elif "timer fired" in last_user:
            message = {"role": "assistant",
                       "content": "定时回合完成"}
        elif count == 1:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "rpc-shell",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps(
                                {"command": "printf rpc-shell"}
                            ),
                        },
                    }
                ],
            }
        else:
            message = {"role": "assistant", "content": "RPC OK"}
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_rpc.py <jing>", file=sys.stderr)
        return 2
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-rpc-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    environment = os.environ.copy()
    environment.update(
        {
            "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_ENDPOINT": f"http://127.0.0.1:{model.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    process = subprocess.Popen(
        [sys.argv[1], "--mode", "rpc"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        bufsize=1,
        env=environment,
    )
    assert process.stdin is not None and process.stdout is not None
    incoming: queue.Queue[dict] = queue.Queue()
    seen: list[dict] = []

    def reader() -> None:
        for line in process.stdout:
            try:
                incoming.put(json.loads(line))
            except Exception:
                incoming.put({"raw": line})

    threading.Thread(target=reader, daemon=True).start()

    def send(value: dict) -> None:
        process.stdin.write(json.dumps(value, ensure_ascii=False) + "\n")
        process.stdin.flush()

    def wait_for(predicate, timeout: float = 15.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = incoming.get(timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            seen.append(value)
            if predicate(value):
                return value
        raise RuntimeError(f"timeout waiting for RPC output (last_seen={seen[-6:]!r})")

    def response_for(command_id: int) -> dict:
        return wait_for(
            lambda value: value.get("type") == "response"
            and value.get("id") == command_id
        )

    try:
        send({"id": 1, "type": "get_state"})
        first = response_for(1)
        if not first.get("ok"):
            raise RuntimeError(f"get_state failed: {first!r}")
        session_id = first["data"]["session_id"]

        send({"id": 2, "type": "prompt", "text": "测试 RPC"})
        accepted = response_for(2)
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"prompt not accepted: {accepted!r}")
        approval = wait_for(lambda value: value.get("type") == "approval_request")
        if "printf rpc-shell" not in approval.get("command", ""):
            raise RuntimeError(f"unexpected approval command: {approval!r}")
        send({"id": 21, "type": "get_state"})
        pending_state = response_for(21)
        if (not pending_state.get("ok")
                or not pending_state["data"].get("approval_pending")
                or "printf rpc-shell" not in
                str(pending_state["data"].get("approval_command", ""))
                or pending_state["data"].get("question_pending") is not False):
            raise RuntimeError(
                f"get_state pending approval fields wrong: {pending_state!r}"
            )
        send({"id": 3, "type": "approval", "allow": True})
        approval_response = response_for(3)
        if not approval_response.get("ok"):
            raise RuntimeError(f"approval failed: {approval_response!r}")
        finished = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        if finished.get("title") != "景":
            raise RuntimeError(f"unexpected turn_finished: {finished!r}")

        send({"id": 100, "type": "prompt", "text": "abort-test"})
        abort_accepted = response_for(100)
        if not abort_accepted.get("ok"):
            raise RuntimeError(f"abort scenario prompt failed: {abort_accepted!r}")
        abort_approval = wait_for(
            lambda value: value.get("type") == "approval_request"
            and "printf rpc-abort" in value.get("command", "")
        )
        if not abort_approval:
            raise RuntimeError("abort scenario approval missing")
        send({"id": 101, "type": "prompt", "text": "queued-rpc"})
        queued = response_for(101)
        if not queued.get("ok") or not queued["data"].get("queued"):
            raise RuntimeError(f"queued prompt not accepted: {queued!r}")
        send({"id": 102, "type": "abort"})
        aborted = response_for(102)
        if not aborted.get("ok") or not aborted["data"].get("aborting"):
            raise RuntimeError(f"abort failed: {aborted!r}")
        if aborted["data"].get("queued") != ["queued-rpc"]:
            raise RuntimeError(f"abort did not return queued messages: {aborted!r}")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_cancelled"
        )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        send({"id": 103, "type": "prompt", "text": "RPC after abort"})
        after_abort = response_for(103)
        if not after_abort.get("ok") or not after_abort["data"].get("accepted"):
            raise RuntimeError(f"prompt after abort failed: {after_abort!r}")
        recovered = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and value.get("text") == "RPC recovered"
        )
        if not recovered:
            raise RuntimeError("RPC did not recover after abort")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )

        send({"id": 104, "type": "prompt", "text": "slow-abort"})
        slow_accepted = response_for(104)
        if not slow_accepted.get("ok") or not slow_accepted["data"].get("accepted"):
            raise RuntimeError(f"slow prompt failed: {slow_accepted!r}")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "model_started"
        )
        started_abort = time.monotonic()
        send({"id": 105, "type": "abort"})
        slow_aborted = response_for(105)
        if not slow_aborted.get("ok") or not slow_aborted["data"].get("aborting"):
            raise RuntimeError(f"model abort failed: {slow_aborted!r}")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_cancelled"
        )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        if time.monotonic() - started_abort > 3.0:
            raise RuntimeError("model request was not aborted promptly")

        send({"id": 106, "type": "session.export"})
        exported = response_for(106)
        if not exported.get("ok"):
            raise RuntimeError(f"fork source export failed: {exported!r}")
        with open(exported["data"]["jsonl"], encoding="utf-8") as handle:
            source_entries = [
                json.loads(line)
                for line in handle
                if line.strip()
            ]
        source_seq = next(
            (
                entry.get("seq")
                for entry in source_entries
                if entry.get("type") == "entry"
                and entry.get("text") == "测试 RPC"
            ),
            None,
        )
        if not source_seq:
            raise RuntimeError(f"fork source entry missing: {source_entries!r}")
        send(
            {
                "id": 107,
                "type": "session.fork_from",
                "entry_seq": source_seq,
            }
        )
        forked_from = response_for(107)
        if (
            not forked_from.get("ok")
            or not forked_from["data"].get("id")
            or forked_from["data"].get("prefill") != "测试 RPC"
        ):
            raise RuntimeError(f"RPC fork_from failed: {forked_from!r}")
        send(
            {
                "id": 108,
                "type": "session.open",
                "session_id": session_id,
            }
        )
        reopened = response_for(108)
        if not reopened.get("ok") or reopened["data"].get("id") != session_id:
            raise RuntimeError(f"RPC session.open after fork failed: {reopened!r}")

        send({"id": 4, "type": "session.fork"})
        forked = response_for(4)
        if not forked.get("ok") or forked["data"]["id"] == session_id:
            raise RuntimeError(f"session.fork failed: {forked!r}")
        branch_id = forked["data"]["id"]

        send({"id": 5, "type": "session.list"})
        listing = response_for(5)
        branch = next(
            (item for item in listing["data"]["sessions"] if item["id"] == branch_id),
            None,
        )
        if branch is None or branch.get("parent_id") != session_id:
            raise RuntimeError(f"fork metadata missing: {listing!r}")

        send({"id": 6, "type": "session.export"})
        exported = response_for(6)
        if not exported.get("ok"):
            raise RuntimeError(f"session.export failed: {exported!r}")
        for path in exported["data"].values():
            if not os.path.exists(path):
                raise RuntimeError(f"export file missing: {path}")
        with open(exported["data"]["jsonl"], encoding="utf-8") as handle:
            if "RPC OK" not in handle.read():
                raise RuntimeError("exported JSONL does not contain assistant answer")
        database = sqlite3.connect(
            "file:" + os.path.join(state.name, "jing.sqlite3") + "?mode=ro",
            uri=True,
        )
        try:
            operation = database.execute(
                "SELECT tool, command, workspace_root, result_seq, "
                "exec_host_kind, exec_host_id, pid "
                "FROM operations WHERE command = 'printf rpc-shell' "
                "ORDER BY id DESC LIMIT 1"
            ).fetchone()
        finally:
            database.close()
        if (
            operation is None
            or operation[0] != "shell"
            or operation[2] != os.path.join(state.name, "workspace")
            or not operation[3]
        ):
            raise RuntimeError(f"RPC operation ledger missing: {operation!r}")
        if (
            operation[4] != "local"
            or not operation[5]
            or not operation[6]
            or operation[6] <= 0
        ):
            raise RuntimeError(
                f"RPC operation is not attributed to the local host: {operation!r}"
            )

        send({"id": 109, "type": "prompt", "text": "question-test"})
        qaccepted = response_for(109)
        if not qaccepted.get("ok") or not qaccepted["data"].get("accepted"):
            raise RuntimeError(f"question prompt failed: {qaccepted!r}")
        question_request = wait_for(
            lambda value: value.get("type") == "question_request"
        )
        question = question_request.get("question", {})
        if (
            question.get("question") != "先走哪条路？"
            or [item.get("label") for item in question.get("options", [])]
            != ["选项甲", "选项乙"]
        ):
            raise RuntimeError(
                f"unexpected question_request: {question_request!r}"
            )
        send(
            {
                "id": 110,
                "type": "question",
                "skipped": False,
                "selected": "选项乙",
            }
        )
        qresolved = response_for(110)
        if (
            not qresolved.get("ok")
            or qresolved["data"].get("selected") != "选项乙"
        ):
            raise RuntimeError(f"question resolve failed: {qresolved!r}")
        qanswered = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and str(value.get("text", "")).startswith("选择结果")
        )
        if "选项乙" not in qanswered.get("text", ""):
            raise RuntimeError(
                f"question selection did not reach the model: {qanswered!r}"
            )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        send({"id": 111, "type": "prompt", "text": "question-skip-test"})
        qaccepted2 = response_for(111)
        if not qaccepted2.get("ok") or not qaccepted2["data"].get("accepted"):
            raise RuntimeError(f"skip prompt failed: {qaccepted2!r}")
        wait_for(lambda value: value.get("type") == "question_request")
        send({"id": 112, "type": "question", "skipped": True})
        qresolved2 = response_for(112)
        if not qresolved2.get("ok") or not qresolved2["data"].get("skipped"):
            raise RuntimeError(f"question skip failed: {qresolved2!r}")
        qskipped = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and str(value.get("text", "")).startswith("跳过了")
        )
        if "skipped" not in qskipped.get("text", ""):
            raise RuntimeError(
                f"skipped question did not reach the model: {qskipped!r}"
            )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        send({"id": 114, "type": "prompt", "text": "question-free-test"})
        qaccepted3 = response_for(114)
        if (not qaccepted3.get("ok")
                or not qaccepted3["data"].get("accepted")):
            raise RuntimeError(
                f"free-text question prompt failed: {qaccepted3!r}")
        free_request = wait_for(
            lambda value: value.get("type") == "question_request"
        )
        free_question = free_request.get("question", {})
        if not free_question.get("allow_free_text"):
            raise RuntimeError(
                f"question_request lacks allow_free_text: {free_request!r}")
        send(
            {
                "id": 115,
                "type": "question",
                "skipped": False,
                "selected": "",
                "text": "自定义回答",
            }
        )
        free_resolved = response_for(115)
        if (not free_resolved.get("ok")
                or free_resolved["data"].get("text") != "自定义回答"):
            raise RuntimeError(
                f"free-text question resolve failed: {free_resolved!r}")
        free_answer = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and str(value.get("text", "")).startswith("自由回答结果")
        )
        if "自定义回答" not in free_answer.get("text", ""):
            raise RuntimeError(
                f"free-text answer did not reach the model: {free_answer!r}")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        send({"id": 113, "type": "prompt", "text": "big-output-test"})
        bigaccepted = response_for(113)
        if not bigaccepted.get("ok") or not bigaccepted["data"].get("accepted"):
            raise RuntimeError(f"big output prompt failed: {bigaccepted!r}")
        big_folded = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and str(value.get("text", "")) in ("大输出已折叠", "UNFOLDED")
        )
        if big_folded.get("text") != "大输出已折叠":
            raise RuntimeError(
                f"RPC large tool result was not folded: {big_folded!r}"
            )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        with ModelHandler.lock:
            tools = ModelHandler.requests[0].get("tools", [])
        tool_names = {
            item.get("function", {}).get("name", "")
            for item in tools
        }
        if "memory_note" not in tool_names or "fs_edit" not in tool_names \
                or "session_search" not in tool_names:
            raise RuntimeError(
                f"RPC tool list misses always-on tools: {sorted(tool_names)!r}"
            )
        if any(name.startswith("desktop_") for name in tool_names):
            raise RuntimeError(
                "RPC mode must not expose desktop tools: "
                f"{sorted(n for n in tool_names if n.startswith('desktop_'))!r}"
            )
        # session.entries pagination: has_more + next_after_seq drive the
        # remote-session mirror (and old clients ignore the extra fields).
        send({
            "id": 114,
            "type": "session.entries",
            "session_id": session_id,
            "after_seq": 0,
            "limit": 2,
        })
        page_one = response_for(114)
        if not page_one.get("ok"):
            raise RuntimeError(f"session.entries page one failed: {page_one!r}")
        data_one = page_one["data"]
        if (
            len(data_one.get("entries", [])) != 2
            or not data_one.get("has_more")
            or data_one.get("next_after_seq")
            != data_one["entries"][-1]["seq"]
        ):
            raise RuntimeError(f"session.entries page one wrong: {data_one!r}")
        send({
            "id": 115,
            "type": "session.entries",
            "session_id": session_id,
            "after_seq": data_one["next_after_seq"],
            "limit": 2,
        })
        page_two = response_for(115)
        data_two = page_two.get("data", {})
        if (
            not page_two.get("ok")
            or len(data_two.get("entries", [])) != 2
            or data_two["entries"][0]["seq"] <= data_one["next_after_seq"]
        ):
            raise RuntimeError(f"session.entries page two wrong: {data_two!r}")
        # settings.set: the headless server owns the Agent settings for
        # remote-session GUIs. Permission/model changes sent from the GUI
        # must persist on the server, show up in get_state/state broadcasts,
        # and full_access must run shell tools without approval prompts.
        send({"id": 116, "type": "settings.set",
              "permission_mode": "full_access"})
        updated = response_for(116)
        if (not updated.get("ok")
                or updated["data"].get("permission_mode") != "full_access"):
            raise RuntimeError(f"settings.set permission failed: {updated!r}")
        send({"id": 117, "type": "get_state"})
        state_after = response_for(117)
        if state_after["data"].get("permission_mode") != "full_access":
            raise RuntimeError(f"get_state missed full_access: {state_after!r}")
        # A state broadcast must carry the new permission too (it may have
        # arrived just before the response, so look at everything seen).
        if not any(
            item.get("type") == "state"
            and item.get("permission_mode") == "full_access"
            for item in seen
        ):
            raise RuntimeError("state broadcast missed permission_mode")
        send({"id": 118, "type": "settings.set", "permission_mode": "bogus"})
        invalid = response_for(118)
        if invalid.get("ok"):
            raise RuntimeError(f"invalid permission_mode accepted: {invalid!r}")
        send({"id": 119, "type": "settings.set", "model": "deepseek-flash",
              "reasoning_effort": "low"})
        model_updated = response_for(119)
        if (not model_updated.get("ok")
                or model_updated["data"].get("reasoning_effort") != "low"):
            raise RuntimeError(f"settings.set model failed: {model_updated!r}")
        send({"id": 120, "type": "prompt", "text": "full-access-test"})
        full_accepted = response_for(120)
        if not full_accepted.get("ok") or not full_accepted["data"].get("accepted"):
            raise RuntimeError(f"full access prompt failed: {full_accepted!r}")
        saw_approval = False
        saw_answer = False
        deadline = time.time() + 15.0
        while time.time() < deadline:
            value = wait_for(lambda item: True,
                             timeout=max(0.1, deadline - time.time()))
            if value.get("type") == "approval_request":
                saw_approval = True
                break
            if (value.get("type") == "event"
                    and value.get("event") == "assistant_message"
                    and value.get("text") == "完全权限通过"):
                saw_answer = True
                break
        if saw_approval or not saw_answer:
            raise RuntimeError(
                "full_access still asked for approval or did not answer: "
                f"approval={saw_approval} answer={saw_answer}"
            )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        # The state DB persisted the per-session setting.
        state_db = os.path.join(state.name, "jing.sqlite3")
        db = sqlite3.connect("file:" + state_db + "?mode=ro", uri=True)
        row = db.execute(
            "SELECT permission_mode, reasoning_effort FROM session_settings "
            "WHERE session_id = ?",
            (state_after["data"]["session_id"],),
        ).fetchone()
        db.close()
        if row != ("full_access", "low"):
            raise RuntimeError(f"session_settings not persisted: {row!r}")
        send({"id": 121, "type": "compact"})
        compacted = response_for(121)
        if compacted.get("type") != "response":
            raise RuntimeError(f"compact returned no response: {compacted!r}")
        if compacted.get("ok"):
            if not compacted.get("data", {}).get("compacted"):
                raise RuntimeError(
                    f"compact success lacks compacted flag: {compacted!r}")
        elif "没有可压缩" not in str(compacted.get("error", "")):
            raise RuntimeError(
                f"compact failed for a non-capacity reason: {compacted!r}")
        send({"id": 122, "type": "prompt", "text": "timer-test"})
        timer_accepted = response_for(122)
        if (not timer_accepted.get("ok")
                or not timer_accepted["data"].get("accepted")):
            raise RuntimeError(
                f"timer prompt failed: {timer_accepted!r}")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and value.get("text") == "定时器已安排"
        )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        fired = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "timer_fired"
            and "timer fired" in value.get("text", ""),
            timeout=5.0,
        )
        if not fired:
            raise RuntimeError("RPC timer did not fire")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and value.get("text") == "定时回合完成",
            timeout=5.0,
        )
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished",
            timeout=5.0,
        )
        send({"id": 7, "type": "shutdown"})
        shutdown = response_for(7)
        if not shutdown.get("ok"):
            raise RuntimeError(f"shutdown failed: {shutdown!r}")
        process.wait(timeout=15)
    except Exception as error:
        process.kill()
        print(f"RPC test failed: {error}", file=sys.stderr)
        stderr = process.stderr.read() if process.stderr else ""
        if stderr:
            print(stderr, file=sys.stderr)
        return 1
    finally:
        model.shutdown()
        model.server_close()
        state.cleanup()
    if process.returncode != 0:
        print(f"Jing RPC exited with {process.returncode}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
