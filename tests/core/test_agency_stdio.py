#!/usr/bin/env python3
"""Exercise the public stdio JSON-RPC transport with a real child process."""

from __future__ import annotations

import json
import subprocess
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_agency_stdio.py <fixture>", file=sys.stderr)
        return 2
    requests = [
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "session.hello",
            "params": {
                "protocol": "libliui-agency/0.1",
                "profile": "agent",
            },
        },
        {"jsonrpc": "2.0", "id": 2, "method": "observe.snapshot"},
        {
            "jsonrpc": "2.0",
            "id": 3,
            "method": "time.control",
            "params": {"action": "step", "ms": 7.0},
        },
        {"jsonrpc": "2.0", "id": 4, "method": "no.such.method"},
    ]
    result = subprocess.run(
        [sys.argv[1]],
        input="".join(json.dumps(request) + "\n" for request in requests),
        text=True,
        capture_output=True,
        timeout=10,
        check=False,
    )
    if result.returncode != 0:
        print(result.stderr, file=sys.stderr)
        return 1
    responses = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    if len(responses) != len(requests):
        print(f"expected {len(requests)} responses, got {len(responses)}", file=sys.stderr)
        return 1
    hello, snapshot, step, missing = responses
    assert hello["result"]["mode"] == "headless"
    assert hello["result"]["profile"] == "agent"
    assert any(capability == "input" for capability in hello["result"]["capabilities"])
    assert snapshot["result"]["seq"] >= 2
    nodes = {node["id"]: node for node in snapshot["result"]["nodes"]}
    assert nodes["root"]["children"] == ["editor"]
    assert nodes["editor"]["value"] == "hello"
    assert nodes["editor"]["text"]["editable"] is True
    assert abs(step["result"]["time"] - 7.0) < 0.0001
    assert missing["error"]["code"] == -32601

    oversize = subprocess.run(
        [sys.argv[1]],
        input="x" * (1024 * 1024 + 1),
        text=True,
        capture_output=True,
        timeout=10,
        check=False,
    )
    if oversize.returncode == 0:
        print("oversize stdio input was accepted", file=sys.stderr)
        return 1
    if "serve_stdio failed" not in oversize.stderr:
        print(
            f"oversize stdio fixture failed unexpectedly: {oversize.stderr}",
            file=sys.stderr,
        )
        return 1

    large = subprocess.run(
        [sys.argv[1], "--large-output"],
        input="".join(json.dumps(request) + "\n"
                      for request in requests[:3]),
        text=True,
        capture_output=True,
        timeout=10,
        check=False,
    )
    if large.returncode != 0:
        print(large.stderr, file=sys.stderr)
        return 1
    large_responses = [
        json.loads(line) for line in large.stdout.splitlines() if line.strip()
    ]
    if len(large_responses) != 3:
        print(
            f"expected 3 stdio responses, got {len(large_responses)}",
            file=sys.stderr,
        )
        return 1
    if large_responses[1].get("error", {}).get("code") != -32002:
        print("large stdio observe response was not capped", file=sys.stderr)
        return 1
    if "result" not in large_responses[2]:
        print("stdio connection did not survive output limit",
              file=sys.stderr)
        return 1
    print("Agency stdio transport test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
