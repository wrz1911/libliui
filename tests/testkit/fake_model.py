"""Standard programmable OpenAI-compatible fake model server for tests.

Features:
- ThreadingHTTPServer handling both streaming (SSE) and non-stream JSON requests;
- flexible handler(request_dict, index_1based, ctx) -> response_spec;
- convenience specs for text, tool_calls, finish_reason length/content_filter,
  HTTP 429 (+Retry-After) / 503 / 401, slow chunked SSE, mid-stream abort;
- automatic prompt_tokens estimate from request byte size (len(raw)//4) unless
  explicitly overridden in usage;
- completed_requests only records responses fully written without BrokenPipe,
  for exact token-ledger reconciliation; BrokenPipe on socket writes is swallowed;
- GET /models (and /v1/models) served with configurable model catalog.
"""

from __future__ import annotations

import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Callable


def _est_tokens(byte_len: int) -> int:
    return max(1, byte_len // 4) if byte_len > 0 else 0


def _usage(prompt_tokens: int, completion_text: str, override: dict | None = None) -> dict:
    base = {
        "prompt_tokens": int(prompt_tokens),
        "completion_tokens": _est_tokens(len(completion_text.encode("utf-8"))),
        "total_tokens": int(prompt_tokens) + _est_tokens(len(completion_text.encode("utf-8"))),
    }
    if override:
        base.update(override)
        if "total_tokens" not in override:
            base["total_tokens"] = base["prompt_tokens"] + base["completion_tokens"]
    return base


def sse_text_chunks(text: str, model: str = "deepseek-flash",
                    finish_reason: str = "stop",
                    usage: dict | None = None,
                    reasoning_content: str | None = None) -> list[dict]:
    chunks: list[dict] = []
    if reasoning_content:
        chunks.append({
            "choices": [{"index": 0, "delta": {"reasoning_content": reasoning_content}}],
        })
    # Emit in a few pieces so streaming delta path is genuinely exercised.
    pieces = [text] if len(text) <= 12 else [text[: len(text) // 2], text[len(text) // 2:]]
    for piece in pieces:
        if piece:
            chunks.append({
                "choices": [{"index": 0, "delta": {"role": "assistant", "content": piece}}],
            })
    chunks.append({
        "choices": [{"index": 0, "delta": {}, "finish_reason": finish_reason}],
    })
    if usage is not None:
        chunks.append({
            "choices": [],
            "usage": usage,
        })
    return chunks


def sse_tool_chunks(name: str, arguments: dict | str,
                    call_id: str = "call-fake-1",
                    model: str = "deepseek-flash",
                    usage: dict | None = None) -> list[dict]:
    args_str = arguments if isinstance(arguments, str) else json.dumps(
        arguments, ensure_ascii=False
    )
    chunks = [
        {
            "choices": [
                {
                    "index": 0,
                    "delta": {
                        "role": "assistant",
                        "content": "",
                        "tool_calls": [
                            {
                                "index": 0,
                                "id": call_id,
                                "type": "function",
                                "function": {"name": name, "arguments": ""},
                            }
                        ],
                    },
                }
            ]
        },
        {
            "choices": [
                {
                    "index": 0,
                    "delta": {
                        "tool_calls": [
                            {"index": 0, "function": {"arguments": args_str}}
                        ]
                    },
                }
            ]
        },
        {
            "choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}],
        },
    ]
    if usage is not None:
        chunks.append({"choices": [], "usage": usage})
    return chunks


class _QuietThreadingHTTPServer(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address) -> None:
        # BrokenPipe/ConnectionReset are normal on cancelled model streams.
        return


class FakeModelServer:
    """Programmable OpenAI-compatible server.

    handler signature: fn(request_body: dict, index: int (1-based), ctx: dict) -> spec
    ctx contains {"raw_bytes": bytes, "headers": dict, "path": str, "owner": self}.
    spec can be a str (assistant content), a list (SSE chunk dicts), or a dict with
    keys: content, reasoning_content, tool_calls, finish_reason, status, headers,
    body, format ("sse"|"json"|"auto"), first_byte_delay_ms (sleep BEFORE headers,
    exercises real socket/model_first_byte_timeout_ms), chunk_delay_ms, include_done,
    abort, abort_after_chunks, drop_after_chunks (alias of abort_after_chunks that forces
    TCP RST mid-stream, cutting finish_reason/usage), usage,
    raw_response {status, headers, body_b64}.
    Standard fault knobs compose: {"status": 429, "headers": {"Retry-After": "1"}},
    {"first_byte_delay_ms": 800}, {"content": "partial...", "drop_after_chunks": 1}.
    """

    def __init__(
        self,
        handler: Callable[[dict[str, Any], int, dict[str, Any]], Any] | None = None,
        *,
        default_text: str = "好的。",
        models: list[str] | None = None,
        record_responses: Callable[[dict[str, Any]], None] | None = None,
    ):
        self.handler = handler
        self.default_text = default_text
        self.models = list(models or ["deepseek-flash"])
        self.record_responses = record_responses
        self.requests: list[dict[str, Any]] = []
        self.completed_requests: list[dict[str, Any]] = []
        self.lock = threading.Lock()
        outer = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args) -> None:
                return

            def _write_bytes(self, data: bytes) -> bool:
                try:
                    self.wfile.write(data)
                    self.wfile.flush()
                    return True
                except (BrokenPipeError, ConnectionResetError, OSError):
                    return False

            def do_GET(self) -> None:
                if self.path.rstrip("/").endswith("/models") or self.path.endswith("models"):
                    body = json.dumps({
                        "object": "list",
                        "data": [{"id": m, "object": "model"} for m in outer.models],
                    }).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self._write_bytes(body)
                    return
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_POST(self) -> None:
                length = int(self.headers.get("Content-Length", "0"))
                raw = self.rfile.read(length)
                try:
                    req = json.loads(raw.decode("utf-8"))
                except Exception:
                    req = {}
                headers_dict = {k: v for k, v in self.headers.items()}
                with outer.lock:
                    outer.requests.append({
                        "index": len(outer.requests) + 1,
                        "body": req,
                        "raw_size": len(raw),
                        "received_at": time.time(),
                    })
                    index = len(outer.requests)
                req_id = self.headers.get("x-request-id") or f"fake-{index}-{int(time.time()*1000)}"

                if outer.handler is not None:
                    spec = outer.handler(req, index, {
                        "raw_bytes": raw,
                        "headers": headers_dict,
                        "path": self.path,
                        "owner": outer,
                    })
                else:
                    spec = outer.default_text

                norm = outer._normalize(spec, req, raw)
                if norm.get("first_byte_delay_ms", 0) > 0:
                    time.sleep(norm["first_byte_delay_ms"] / 1000.0)
                status = norm["status"]
                hdrs = norm["headers"]
                is_sse = norm["sse_chunks"] is not None

                completed = False
                body_bytes_for_trace = b""
                if norm.get("raw_response") is not None:
                    rr = norm["raw_response"]
                    status = rr.get("status", 200)
                    hdrs = dict(rr.get("headers", {}))
                    import base64 as _b64
                    raw_bytes = _b64.b64decode(rr["body_b64"])
                    hdrs.setdefault("Content-Length", str(len(raw_bytes)))
                    self.send_response(status)
                    for k, v in hdrs.items():
                        self.send_header(k, str(v))
                    self.end_headers()
                    ok_all = self._write_bytes(raw_bytes)
                    completed = ok_all and status == 200
                    body_bytes_for_trace = raw_bytes
                elif not is_sse:
                    payload = norm["json_body"]
                    body_bytes = json.dumps(payload, ensure_ascii=False).encode("utf-8")
                    body_bytes_for_trace = body_bytes
                    self.send_response(status)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(body_bytes)))
                    for k, v in hdrs.items():
                        self.send_header(k, str(v))
                    self.end_headers()
                    ok_all = self._write_bytes(body_bytes)
                    completed = ok_all and status == 200
                else:
                    # SSE streaming
                    body_parts: list[bytes] = []
                    self.send_response(status)
                    self.send_header("Content-Type", "text/event-stream")
                    self.send_header("Connection", "close")
                    for k, v in hdrs.items():
                        self.send_header(k, str(v))
                    self.end_headers()
                    chunks = norm["sse_chunks"]
                    abort_after = norm.get("abort_after_chunks")
                    delay_ms = norm.get("chunk_delay_ms", 0)
                    ok_all = True
                    sent_count = 0
                    for ci, ch in enumerate(chunks):
                        if abort_after is not None and ci >= abort_after:
                            break
                        line = ch if isinstance(ch, str) and ch.startswith("data:") else (
                            f"data: {json.dumps(ch, ensure_ascii=False)}".encode("utf-8") + b"\n\n"
                        )
                        if isinstance(line, str):
                            line = (line + "\n\n").encode("utf-8")
                        body_parts.append(line)
                        if not self._write_bytes(line):
                            ok_all = False
                            break
                        sent_count += 1
                        if delay_ms > 0 and ci + 1 < len(chunks):
                            time.sleep(delay_ms / 1000.0)
                    aborted = bool(norm.get("abort")) or (
                        abort_after is not None and abort_after < len(chunks)
                    )
                    if ok_all and not aborted and norm.get("include_done", True):
                        done_line = b"data: [DONE]\n\n"
                        body_parts.append(done_line)
                        ok_all = self._write_bytes(done_line)
                    if norm.get("abort") or aborted:
                        # Force TCP RST (SO_LINGER 0) so libcurl sees CURLE_RECV_ERROR
                        # (transport abort) rather than clean EOF, exercising the
                        # real mid-stream abort branch. Never count as completed.
                        completed = False
                        try:
                            import socket as _sock, struct as _st
                            self.connection.setsockopt(
                                _sock.SOL_SOCKET, _sock.SO_LINGER,
                                _st.pack("ii", 1, 0),
                            )
                        except OSError:
                            pass
                        try:
                            self.connection.close()
                        except OSError:
                            pass
                    else:
                        completed = ok_all and status == 200
                    body_bytes_for_trace = b"".join(body_parts)

                usage_record = norm.get("usage_record")
                with outer.lock:
                    if completed:
                        outer.completed_requests.append({
                            "index": index,
                            "request_id": req_id,
                            "model": req.get("model", ""),
                            "usage": usage_record,
                            "finished_at": time.time(),
                        })
                    else:
                        # Keep a non-completed record counter implicitly via len diff.
                        pass
                if outer.record_responses is not None:
                    try:
                        import base64 as _b64
                        outer.record_responses({
                            "request_index": index,
                            "status": status,
                            "headers": hdrs,
                            "body_b64": _b64.b64encode(body_bytes_for_trace).decode("ascii"),
                            "completed": completed,
                            "is_sse": bool(is_sse) and norm.get("raw_response") is None,
                            "abort": bool(norm.get("abort")),
                            "abort_after_chunks": norm.get("abort_after_chunks"),
                            "request_msg_count": len(req.get("messages") or []),
                            "usage": usage_record,
                        })
                    except Exception:
                        pass
                # Close connection so client never hangs waiting on keep-alive
                # after our SSE stream (client stops at [DONE], non-SSE closes).
                self.close_connection = True

        self.server = _QuietThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_port
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def _normalize(self, spec: Any, req: dict[str, Any], raw: bytes) -> dict[str, Any]:
        prompt_est = max(1, len(raw) // 4)
        if isinstance(spec, str):
            spec = {"content": spec}
        elif isinstance(spec, list):
            spec = {"sse": spec}
        elif not isinstance(spec, dict):
            spec = {"content": str(spec)}

        status = int(spec.get("status", 200))
        headers = dict(spec.get("headers", {}))
        fmt = spec.get("format", "auto")
        want_sse = ((bool(req.get("stream")) and fmt == "auto") or fmt == "sse") and status == 200 and "raw_response" not in spec

        out: dict[str, Any] = {
            "status": status,
            "headers": headers,
            "json_body": {},
            "sse_chunks": None,
            "first_byte_delay_ms": int(spec.get("first_byte_delay_ms", 0) or 0),
            "chunk_delay_ms": int(spec.get("chunk_delay_ms", 0) or 0),
            "include_done": spec.get("include_done", True),
            "abort": bool(spec.get("abort", False)) or spec.get("drop_after_chunks") is not None,
            "abort_after_chunks": spec.get("abort_after_chunks") if spec.get("abort_after_chunks") is not None else spec.get("drop_after_chunks"),
            "usage_record": None,
            "raw_response": spec.get("raw_response"),
        }

        if status != 200:
            body = spec.get("body")
            if body is None:
                body = {"error": {"message": str(spec.get("error", "fake model error")), "status": status}}
            out["json_body"] = body
            return out

        usage_ov = spec.get("usage")
        if "sse" in spec:
            chunks = list(spec["sse"])
            acc_text = ""
            for c in chunks:
                if isinstance(c, dict):
                    for ch in c.get("choices", []):
                        acc_text += str((ch.get("delta") or {}).get("content") or "")
            usage_obj = _usage(prompt_est, acc_text, usage_ov)
            if spec.get("include_usage", True):
                has_usage = any(isinstance(c, dict) and c.get("usage") for c in chunks)
                if not has_usage:
                    chunks.append({"choices": [], "usage": usage_obj})
            if out["abort"] and out["abort_after_chunks"] is None:
                out["abort_after_chunks"] = max(1, len(chunks) - 1)
            out["sse_chunks"] = chunks if want_sse else None
            out["usage_record"] = usage_obj
            if not want_sse:
                out["json_body"] = {
                    "id": "chatcmpl-fake",
                    "object": "chat.completion",
                    "model": req.get("model", "deepseek-flash"),
                    "choices": [{"index": 0, "message": {"role": "assistant", "content": acc_text}, "finish_reason": spec.get("finish_reason", "stop")}],
                    "usage": usage_obj,
                }
            return out

        text = str(spec.get("content", ""))
        finish = str(spec.get("finish_reason", "stop"))
        usage_obj = _usage(prompt_est, text, usage_ov)
        out["usage_record"] = usage_obj

        if want_sse:
            if spec.get("tool_calls"):
                tcs = spec["tool_calls"]
                chunks: list[Any] = [{
                    "choices": [{
                        "index": 0,
                        "delta": {
                            "role": "assistant",
                            "content": "",
                            "tool_calls": [
                                {
                                    "index": i,
                                    "id": tc.get("id", f"call-fake-{i+1}"),
                                    "type": "function",
                                    "function": {
                                        "name": tc["name"],
                                        "arguments": tc["arguments"] if isinstance(tc["arguments"], str) else json.dumps(tc["arguments"], ensure_ascii=False),
                                    },
                                }
                                for i, tc in enumerate(tcs)
                            ],
                        },
                    }]
                }, {
                    "choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}],
                }, {
                    "choices": [],
                    "usage": usage_obj,
                }]
            else:
                chunks = sse_text_chunks(
                    text,
                    model=str(req.get("model", "deepseek-flash")),
                    finish_reason=finish,
                    usage=usage_obj,
                    reasoning_content=spec.get("reasoning_content"),
                )
            if out["abort"] and out["abort_after_chunks"] is None:
                # Truncate trailing finish_reason and usage chunks: emit only
                # body delta chunks then sever the connection mid-stream.
                out["abort_after_chunks"] = max(1, len(chunks) - 2)
            out["sse_chunks"] = chunks
        else:
            m: dict[str, Any] = {"role": "assistant", "content": text}
            if spec.get("reasoning_content"):
                m["reasoning_content"] = spec["reasoning_content"]
            if spec.get("tool_calls"):
                m["tool_calls"] = [
                    {
                        "id": tc.get("id", f"call-fake-{i+1}"),
                        "type": "function",
                        "function": {
                            "name": tc["name"],
                            "arguments": tc["arguments"] if isinstance(tc["arguments"], str) else json.dumps(tc["arguments"], ensure_ascii=False),
                        },
                    }
                    for i, tc in enumerate(spec["tool_calls"])
                ]
            out["json_body"] = {
                "id": "chatcmpl-fake",
                "object": "chat.completion",
                "model": req.get("model", "deepseek-flash"),
                "choices": [{"index": 0, "message": m, "finish_reason": finish}],
                "usage": usage_obj,
            }
        return out

    @property
    def endpoint(self) -> str:
        return f"http://127.0.0.1:{self.port}/chat/completions"

    @property
    def base_url(self) -> str:
        return f"http://127.0.0.1:{self.port}/v1"

    def close(self) -> None:
        try:
            self.server.shutdown()
            self.server.server_close()
        except Exception:
            pass

    def __enter__(self) -> "FakeModelServer":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()
