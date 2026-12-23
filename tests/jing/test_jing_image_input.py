#!/usr/bin/env python3
"""Native image attachment through Jing RPC and a provider image adapter."""

from __future__ import annotations

import base64
import json
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    user_contents: list[object] = []
    image_urls: list[str] = []

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length).decode("utf-8"))
        type(self).requests.append(request)
        user = {}
        for item in reversed(request.get("messages", [])):
            if item.get("role") == "user":
                user = item
                break
        content = user.get("content", "")
        type(self).user_contents.append(content)
        if isinstance(content, list):
            for part in content:
                if part.get("type") == "image_url":
                    type(self).image_urls.append(part["image_url"]["url"])
        body = json.dumps({
            "choices": [{"message": {"role": "assistant",
                                     "content": "已收到图片"}}],
            "usage": {"prompt_tokens": 100, "completion_tokens": 5},
        }).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def find_artifact_id(value: object) -> str:
    if isinstance(value, dict):
        found = value.get("image_artifact_id")
        if isinstance(found, str):
            return found
        for child in value.values():
            found = find_artifact_id(child)
            if found:
                return found
    elif isinstance(value, list):
        for child in value:
            found = find_artifact_id(child)
            if found:
                return found
    return ""


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_jing_image_input.py <jing> <png>", file=sys.stderr)
        return 2
    jing = os.path.abspath(sys.argv[1])
    png = os.path.abspath(sys.argv[2])
    with open(png, "rb") as handle:
        expected = handle.read()
    if not expected:
        raise RuntimeError("empty PNG fixture")

    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    process = None
    try:
        with tempfile.TemporaryDirectory(prefix="libliui-jing-image-input-") as state:
            environment = os.environ.copy()
            environment.update({
                "JING_ENDPOINT": (
                    f"http://127.0.0.1:{model.server_port}/chat/completions"
                ),
                "JING_API_KEY": "test-key",
                "JING_MODEL": "fake-vision",
                "JING_MODEL_IMAGE": "1",
                "JING_STATE_DIR": state,
                "JING_WORKSPACE": state,
                "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
                "JING_DESKTOP_NOTIFY": "0",
            })
            process = subprocess.Popen(
                [jing, "--mode", "rpc"],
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

            def run_prompt(request_id: int, text: str, **extra: object) -> str:
                payload = {"id": request_id, "type": "prompt",
                           "text": text, **extra}
                process.stdin.write(json.dumps(payload) + "\n")
                process.stdin.flush()
                artifact_id = ""
                errors: list[str] = []
                finished = False
                deadline = time.monotonic() + 25
                while time.monotonic() < deadline:
                    try:
                        value = incoming.get(timeout=0.5)
                    except queue.Empty:
                        continue
                    artifact_id = artifact_id or find_artifact_id(value)
                    if value.get("type") == "approval_request":
                        raise RuntimeError("image prompt unexpectedly asked approval")
                    if (value.get("type") == "event" and
                            value.get("event") == "error"):
                        errors.append(str(value.get("text", "")))
                    if (value.get("type") == "event" and
                            value.get("event") == "turn_finished"):
                        finished = True
                        break
                if errors:
                    raise RuntimeError("image turn errors: " + " | ".join(errors))
                if not finished:
                    raise RuntimeError("image prompt did not finish")
                if not artifact_id:
                    raise RuntimeError("prompt did not return image_artifact_id")
                return artifact_id

            first_id = run_prompt(1, "描述这张图片", image_path=png)
            second_id = run_prompt(2, "再次描述同一张图片",
                                   image_artifact_id=first_id)
            if second_id != first_id:
                raise RuntimeError("existing image artifact was not reused")
            process.stdin.write(json.dumps({"id": 9, "type": "shutdown"}) + "\n")
            process.stdin.flush()
            process.wait(timeout=15)
            if process.returncode != 0:
                raise RuntimeError(f"Jing exited with {process.returncode}")

        if len(ModelHandler.requests) != 2:
            raise RuntimeError(f"expected 2 model requests, got {len(ModelHandler.requests)}")
        for index, content in enumerate(ModelHandler.user_contents):
            if not isinstance(content, list) or len(content) != 2:
                raise RuntimeError(f"request {index} lacks text/image content parts")
            if content[0].get("type") != "text":
                raise RuntimeError(f"request {index} lacks text content")
            if content[1].get("type") != "image_url":
                raise RuntimeError(f"request {index} lacks image_url content")
        if len(ModelHandler.image_urls) != 2:
            raise RuntimeError("provider adapter did not emit both images")
        for url in ModelHandler.image_urls:
            prefix = "data:image/png;base64,"
            if not url.startswith(prefix):
                raise RuntimeError(f"wrong image URL prefix: {url[:80]}")
            if base64.b64decode(url[len(prefix):]) != expected:
                raise RuntimeError("image base64 differs from the source PNG")
        print("native image input RPC test passed")
        return 0
    except Exception as error:
        print(f"native image input test failed: {error}", file=sys.stderr)
        if process is not None and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        if process is not None and process.stderr is not None:
            stderr = process.stderr.read()
            if stderr:
                print(stderr, file=sys.stderr)
        return 1
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        model.shutdown()
        model.server_close()


if __name__ == "__main__":
    raise SystemExit(main())
