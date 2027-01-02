#!/usr/bin/env python3
"""Remote-session server with two clients: the second client is locked out
while the first client's turn runs, and its prompt is queued until A's
turn finishes.

The server is `libliui_jing --mode rpc --serve` (its stdin/stdout is
client A). A second `libliui_jing --mode rpc --serve` on the same state
dir cannot take the rpc-server lock, so it connects to the first server's
Unix socket (<state>/rpc-server.sock) and relays its stdin/stdout there as
client B.

Checks:
  - both clients get their own get_state ("client": "A"/"B");
  - state pushes carry per-client identity: `you`, `mine` (generation-based
    lock ownership), `dropped`;
  - while A's slow turn is running, B's prompt is rejected with the
    "A 正在工作中（会话已锁定）… 已排队" message and B sees an error event;
  - the prompt's `client_msg_id` comes back on the broadcast
    `queued_message` event (both for the immediate and the queued path);
  - B's write commands (session.new, host.select, abort, approval) are
    rejected while locked;
  - after A's turn finishes, B's queued prompt runs on its own and B gets
    the answer;
  - protocol limits: a 2 MiB prompt is rejected ("prompt 文本过长"), the
    per-client queue cap (8) rejects that client's 9th queued prompt
    ("该客户端排队已满"), the global cap (32 across clients) rejects the
    33rd ("排队已满"), and a single line over 4 MiB without a newline
    disconnects that raw client (without affecting the others);
  - a client's `shutdown` only leaves that client; the server keeps
    serving the other one; the freed client id is reused (new client is
    "B" again, not "C");
  - when the lock holder disconnects (A closes stdin), the session lock is
    handed off to the remaining client: B gets an error event saying the
    lock was transferred, state says lock_owner=B, and B's abort stops the
    orphaned turn; the server then exits when the last client leaves.
"""

from __future__ import annotations

import json
import os
import queue
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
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
        if "slow-handoff" in last_user:
            time.sleep(5.0)
            message = {"role": "assistant", "content": "handoff done"}
        elif "slow-a" in last_user:
            time.sleep(3.0)
            message = {"role": "assistant", "content": "A慢回合完成"}
        elif "from-b" in last_user:
            message = {"role": "assistant", "content": "B排队完成"}
        else:
            message = {"role": "assistant", "content": "OK"}
        body = json.dumps(
            {"choices": [{"message": message}]}
        ).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


class Client:
    def __init__(self, command: list[str], environment: dict[str, str]):
        self.process = subprocess.Popen(
            command,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=environment,
        )
        assert self.process.stdin is not None
        assert self.process.stdout is not None
        self.incoming: queue.Queue[dict] = queue.Queue()
        self.next_id = 1
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        assert self.process.stdout is not None
        for line in self.process.stdout:
            try:
                self.incoming.put(json.loads(line))
            except Exception:
                self.incoming.put({"raw": line})

    def send(self, value: dict) -> int:
        command_id = self.next_id
        self.next_id += 1
        value = dict(value)
        value["id"] = command_id
        assert self.process.stdin is not None
        self.process.stdin.write(
            json.dumps(value, ensure_ascii=False) + "\n")
        self.process.stdin.flush()
        return command_id

    def wait_for(self, predicate, timeout: float = 20.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = self.incoming.get(
                    timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError(
            f"timeout waiting ({self.process.args[:3]})")

    def response_for(self, command_id: int, timeout: float = 20.0) -> dict:
        return self.wait_for(
            lambda value: value.get("type") == "response"
            and value.get("id") == command_id,
            timeout,
        )

    def stop(self) -> None:
        try:
            self.process.terminate()
            self.process.wait(timeout=3)
        except Exception:
            self.process.kill()


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_rpc_clients.py <jing>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    state = tempfile.TemporaryDirectory(prefix="libliui-rpc-clients-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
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
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    client_a = Client([binary, "--mode", "rpc", "--serve"], environment)
    client_b = None
    extra_clients: list[Client] = []
    try:
        state_a = client_a.response_for(
            client_a.send({"type": "get_state"}))
        if not state_a.get("ok") or state_a["data"].get("client") != "A":
            raise RuntimeError(f"client A get_state: {state_a!r}")

        client_b = Client([binary, "--mode", "rpc", "--serve"], environment)
        state_b = client_b.response_for(
            client_b.send({"type": "get_state"}), timeout=25.0)
        if not state_b.get("ok") or state_b["data"].get("client") != "B":
            raise RuntimeError(f"client B get_state: {state_b!r}")

        # A starts a slow turn; B's prompt is queued while A is locked in.
        accepted = client_a.response_for(
            client_a.send({"type": "prompt", "text": "slow-a",
                           "client_msg_id": "m-a-first"}))
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"A prompt not accepted: {accepted!r}")
        # The immediate prompt path broadcasts queued_message with the
        # sender's client_msg_id so the sender's window can dedupe by id.
        announced = client_b.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "queued_message"
            and value.get("client_msg_id") == "m-a-first")
        if not announced:
            raise RuntimeError("client_msg_id missing on queued_message")
        # State streams to every client: B sees A holding the lock.
        locked_state = client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("busy") is True
            and value.get("lock_owner") == "A"
            and value.get("you") == "B"
            and value.get("mine") is False
            and value.get("dropped") == 0)
        if locked_state.get("queued") != 0:
            raise RuntimeError(f"unexpected initial queue: {locked_state!r}")
        client_a.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("you") == "A"
            and value.get("busy") is True
            and value.get("mine") is True)

        accepted_b = client_b.response_for(
            client_b.send({"type": "prompt", "text": "from-b"}))
        if accepted_b.get("ok"):
            raise RuntimeError(
                f"B prompt should be locked out: {accepted_b!r}")
        error_text = str(accepted_b.get("error", ""))
        if "客户端 A 正在工作中" not in error_text \
                or "已排队" not in error_text:
            raise RuntimeError(f"unexpected lock error: {accepted_b!r}")
        event = client_b.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "error")
        if "会话已锁定" not in str(event.get("text", "")):
            raise RuntimeError(f"unexpected lock event: {event!r}")
        queued_state = client_a.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("you") == "A"
            and value.get("queued") == 1
            and value.get("lock_owner") == "A")
        if not queued_state:
            raise RuntimeError("queued state broadcast missing")

        # B's write commands are refused while locked, reads still work.
        for command in (
            {"type": "session.new"},
            {"type": "host.select", "name": "local"},
            {"type": "abort"},
            {"type": "approval", "allow": True},
        ):
            reply = client_b.response_for(client_b.send(command))
            if reply.get("ok"):
                raise RuntimeError(
                    f"B {command['type']} should be refused: {reply!r}")
            if "会话已锁定" not in str(reply.get("error", "")):
                raise RuntimeError(f"unexpected refusal: {reply!r}")
        listing = client_b.response_for(
            client_b.send({"type": "session.list"}))
        if not listing.get("ok"):
            raise RuntimeError(f"B session.list failed: {listing!r}")

        # A's turn finishes; B's queued prompt then runs and B gets the
        # answer (broadcast reaches both clients).
        done = client_a.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished", timeout=30.0)
        if not done:
            raise RuntimeError("A turn_finished missing")
        answer = client_b.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and "B排队完成" in str(value.get("text", "")),
            timeout=30.0,
        )
        if not answer:
            raise RuntimeError("B queued answer missing")
        # CC-04/R2：assistant_message 在 turn_finished 与 worker 收尾之前发出，不能拿它
        # 当 worker 已空闲的依据；先等 busy:false 的状态广播，再用 get_state 确认已归空闲。
        idle_state = client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("you") == "B"
            and value.get("busy") is False)
        if not idle_state:
            raise RuntimeError("idle state broadcast missing")
        state_a = client_a.response_for(
            client_a.send({"type": "get_state"}))
        if state_a["data"].get("busy"):
            raise RuntimeError(f"server still busy: {state_a!r}")

        # With the server idle, B creates a session in host_ui (shared) mode; the new session
        # snapshot streams to the other client too.
        created = client_b.response_for(
            client_b.send({"type": "session.new", "target": "host_ui"}))
        if not created.get("ok"):
            raise RuntimeError(f"B session.new failed: {created!r}")
        new_session = created["data"].get("id")
        if not new_session:
            raise RuntimeError(f"session.new returned no id: {created!r}")
        pushed = client_a.wait_for(
            lambda value: value.get("type") == "session"
            and value.get("current") == new_session)
        if not pushed or not any(
                item.get("id") == new_session
                for item in pushed.get("sessions", [])):
            raise RuntimeError(f"session broadcast incomplete: {pushed!r}")
        state_after = client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("session_id") == new_session)
        if not state_after:
            raise RuntimeError("state did not follow session switch")
        state_a = client_a.response_for(
            client_a.send({"type": "get_state"}))
        if state_a["data"].get("session_id") != new_session:
            raise RuntimeError(f"session switch not global: {state_a!r}")

        # prompt 文本上限（1 MiB）：太长直接拒绝。
        long_reply = client_b.response_for(
            client_b.send({"type": "prompt",
                           "text": "x" * (2 * 1024 * 1024)}),
            timeout=25.0)
        if long_reply.get("ok") or "prompt 文本过长" not in str(
                long_reply.get("error", "")):
            raise RuntimeError(f"long prompt not rejected: {long_reply!r}")

        # 排队上限：per-client 8 条（第 9 条拒）+ 全局 32 条（第 33 条拒）。
        # 先把 C/D/E/F 连上（在慢回合开始前启动进程，避免启动耗时把 3 秒
        # 的慢回合耗尽）。
        for name in ("C", "D", "E", "F"):
            extra = Client([binary, "--mode", "rpc", "--serve"], environment)
            extra_clients.append(extra)
            state_extra = extra.response_for(
                extra.send({"type": "get_state"}), timeout=25.0)
            if state_extra["data"].get("client") != name:
                raise RuntimeError(
                    f"expected client {name}: {state_extra!r}")
        accepted = client_a.response_for(
            client_a.send({"type": "prompt", "text": "slow-a"}))
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"A slow prompt not accepted: {accepted!r}")
        client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("you") == "B"
            and value.get("lock_owner") == "A"
            and value.get("busy") is True)
        for index in range(8):
            command = {"type": "prompt", "text": "from-b"}
            if index == 0:
                command["client_msg_id"] = "m-b-1"
            reply = client_b.response_for(client_b.send(command))
            if reply.get("ok") or "已排队" not in str(
                    reply.get("error", "")):
                raise RuntimeError(
                    f"queued prompt {index} unexpected: {reply!r}")
        over = client_b.response_for(
            client_b.send({"type": "prompt", "text": "from-b"}))
        if over.get("ok") or "该客户端排队已满" not in str(
                over.get("error", "")):
            raise RuntimeError(
                f"per-client queue cap not enforced: {over!r}")
        for extra in extra_clients[:3]:
            for _ in range(8):
                reply = extra.response_for(
                    extra.send({"type": "prompt", "text": "from-b"}))
                if reply.get("ok") or "已排队" not in str(
                        reply.get("error", "")):
                    raise RuntimeError(
                        f"extra queued prompt unexpected: {reply!r}")
        full = extra_clients[3].response_for(
            extra_clients[3].send({"type": "prompt", "text": "from-b"}))
        if full.get("ok") or "排队已满" not in str(
                full.get("error", "")):
            raise RuntimeError(f"global queue cap not enforced: {full!r}")
        # 放掉 C/D/E/F：它们排队的项随断线移除，只留下 B 的 8 条。
        for extra in extra_clients:
            extra.response_for(extra.send({"type": "shutdown"}))
            extra.process.wait(timeout=10)
        extra_clients = []
        # B 第一条排队带 client_msg_id，放行广播应回带同一个 id。
        released = client_b.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "queued_message"
            and value.get("client_msg_id") == "m-b-1",
            timeout=30.0)
        if not released:
            raise RuntimeError("queued client_msg_id missing on release")
        # 让 A 的慢回合跑完、B 的 8 条排队 prompt 依次执行完。
        client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("busy") is False
            and value.get("queued") == 0,
            timeout=120.0)

        # 单行超长（> 4 MiB 且一直没有换行）：server 断开这条连接而不是
        # 无限缓冲。
        raw = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        raw.connect(os.path.join(state.name, "rpc-server.sock"))
        try:
            raw.sendall(b"x" * (5 * 1024 * 1024))
        except OSError:
            pass
        raw.settimeout(8.0)
        closed = False
        deadline = time.time() + 8.0
        while time.time() < deadline:
            try:
                chunk = raw.recv(65536)
            except socket.timeout:
                break
            except OSError:
                closed = True
                break
            if chunk == b"":
                closed = True
                break
        raw.close()
        if not closed:
            raise RuntimeError("oversized line client not disconnected")
        after = client_a.response_for(client_a.send({"type": "get_state"}))
        if not after.get("ok"):
            raise RuntimeError(
                f"server broken after oversized line: {after!r}")

        # B says goodbye: only B leaves, the server keeps serving A.
        goodbye = client_b.response_for(
            client_b.send({"type": "shutdown"}))
        if not goodbye.get("ok"):
            raise RuntimeError(f"B shutdown failed: {goodbye!r}")
        client_b.process.wait(timeout=10)
        client_b = None
        still = client_a.response_for(
            client_a.send({"type": "get_state"}))
        if not still.get("ok") or still["data"].get("client") != "A":
            raise RuntimeError(f"server died after B left: {still!r}")

        # 新客户端接入：空闲编号被复用，标签重新是 B 而不是 C。
        client_b = Client([binary, "--mode", "rpc", "--serve"], environment)
        state_b2 = client_b.response_for(
            client_b.send({"type": "get_state"}), timeout=25.0)
        if not state_b2.get("ok") or state_b2["data"].get("client") != "B":
            raise RuntimeError(
                f"client id not reused: {state_b2!r}")

        # 持锁客户端（A）断线：会话锁转交给剩下的客户端 B。
        accepted = client_a.response_for(
            client_a.send({"type": "prompt", "text": "slow-handoff"}))
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(
                f"handoff prompt not accepted: {accepted!r}")
        client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("busy") is True
            and value.get("lock_owner") == "A")
        client_a.process.stdin.close()
        notice = client_b.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "error"
            and "会话锁已转交给你" in str(value.get("text", "")),
            timeout=20.0)
        if not notice:
            raise RuntimeError("lock handoff notice missing")
        handed = client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("you") == "B"
            and value.get("lock_owner") == "B"
            and value.get("busy") is True
            and value.get("mine") is True)
        if not handed:
            raise RuntimeError("lock handoff state missing")
        aborted = client_b.response_for(client_b.send({"type": "abort"}))
        if not aborted.get("ok"):
            raise RuntimeError(f"abort after handoff failed: {aborted!r}")
        client_b.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("busy") is False,
            timeout=30.0)
        client_b.response_for(client_b.send({"type": "shutdown"}))
        client_b.process.wait(timeout=10)
        client_b = None
        client_a.process.wait(timeout=15)
    except Exception as error:
        print(f"rpc clients test failed: {error}", file=sys.stderr)
        for name, who in (("A", client_a), ("B", client_b)):
            if who is None:
                continue
            try:
                who.process.kill()
                stderr = who.process.stderr.read() \
                    if who.process.stderr else ""
            except Exception:
                stderr = ""
            if stderr:
                print(f"--- client {name} stderr ---\n{stderr}",
                      file=sys.stderr)
        return 1
    finally:
        for who in [client_a, client_b, *extra_clients]:
            if who is not None:
                who.stop()
        model.shutdown()
        model.server_close()
        state.cleanup()
    if client_a.process.returncode != 0:
        print(f"server exited with {client_a.process.returncode}",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
