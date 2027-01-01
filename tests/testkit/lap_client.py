"""High-level LAP session wrapper built on F2's routed LapClient.

- LapClient (from scripts/lap) handles id-routed responses and push queue.
- LapWorld unwraps result payloads and provides concise node/act/command/wait
  helpers so GUI/World tests read like specifications without losing assertions.
"""

from __future__ import annotations

import base64
import importlib.machinery
import importlib.util
import os
import sqlite3
import time
from pathlib import Path
from typing import Any, Callable


_LAP_CACHE = None


def load_lap_module():
    global _LAP_CACHE
    if _LAP_CACHE is not None:
        return _LAP_CACHE
    root = Path(__file__).resolve().parents[2]
    script = root / "scripts" / "lap"
    loader = importlib.machinery.SourceFileLoader("testkit_lap_cli", str(script))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    _LAP_CACHE = module
    return module


_lap_mod = load_lap_module()
LapClient = _lap_mod.LapClient
LapError = _lap_mod.LapError
JsonRpcError = _lap_mod.JsonRpcError
LapTimeoutError = _lap_mod.LapTimeoutError
LapConnectionError = _lap_mod.LapConnectionError

_UNSET = object()


def by_id(nodes: list[dict], nid: str) -> dict | None:
    for n in nodes:
        if n.get("id") == nid:
            return n
    return None


def dig(obj: Any, dotted: str) -> Any:
    cur = obj
    for part in dotted.split("."):
        if isinstance(cur, dict):
            cur = cur.get(part)
        else:
            return None
    return cur


def connect_socket(path: str, timeout: float = 10.0):
    import socket as _socket
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        s = _socket.socket(_socket.AF_UNIX, _socket.SOCK_STREAM)
        s.settimeout(min(timeout, 5.0))
        try:
            s.connect(path)
            return s
        except OSError:
            s.close()
            time.sleep(0.03)
    raise TimeoutError(f"no LAP socket listener at {path} within {timeout}s")


class LapWorld:
    """LAP client wrapper where call() returns the unwrapped JSON-RPC result."""

    def __init__(self, socket_path: str, timeout: float = 15.0,
                 profile: str = "agent", connect_timeout: float = 12.0,
                 hello_params: dict | None = None):
        sock = connect_socket(socket_path, connect_timeout)
        self.client = LapClient(sock, timeout)
        hp = hello_params or {"protocol": "libliui-agency/0.2", "profile": profile}
        self.hello = self.client.call("session.hello", hp)
        self.timeout = timeout

    def call(self, method: str, params: dict | None = None, timeout: float | None = None) -> Any:
        return self.client.call(method, params, timeout=timeout)

    def snapshot(self, include: Any = None) -> dict:
        params = {"include": include} if include is not None else None
        return self.client.call("observe.snapshot", params)

    def nodes(self) -> list[dict]:
        snap = self.snapshot()
        return list(snap.get("nodes") or []) if isinstance(snap, dict) else []

    def ids(self) -> list[str]:
        return [str(n.get("id", "")) for n in self.nodes()]

    def node(self, nid: str, nodes: list[dict] | None = None) -> dict | None:
        ns = self.nodes() if nodes is None else nodes
        return by_id(ns, nid)

    def require_node(self, nid: str, nodes: list[dict] | None = None) -> dict:
        n = self.node(nid, nodes)
        if n is None:
            raise AssertionError(f"node {nid!r} not present in World snapshot")
        return n

    def by_prefix(self, prefix: str, nodes: list[dict] | None = None) -> list[dict]:
        ns = self.nodes() if nodes is None else nodes
        return [n for n in ns if str(n.get("id", "")).startswith(prefix)]

    def describe(self) -> dict:
        return self.client.call("describe")

    def act(self, node: str, action: str = "invoke", args: dict | None = None, **extra) -> Any:
        p: dict[str, Any] = {"node": node, "action": action}
        if args is not None:
            p["args"] = args
        p.update(extra)
        return self.client.call("act", p)

    def command(self, name: str, args: dict | None = None, *, raw: bool = False) -> Any:
        p: dict[str, Any] = {"name": name}
        if args is not None:
            p["args"] = args
        res = self.client.call("command", p)
        if raw:
            return res
        if isinstance(res, dict) and "result" in res:
            return res["result"]
        return res

    def inject(self, event: dict) -> Any:
        return self.client.call("input.inject", {"event": event})

    def key(self, key: str, phase: str = "press") -> Any:
        return self.inject({"type": "key", "phase": phase, "key": key})

    def type_text(self, text: str) -> Any:
        return self.inject({"type": "text", "text": text})

    def ime(self, **kw) -> Any:
        return self.inject({"type": "ime", **kw})

    def click_node(self, nid: str, step_delay: float = 0.04) -> None:
        b = self.require_node(nid)["bounds"]
        cx, cy = b[0] + b[2] * 0.5, b[1] + b[3] * 0.5
        for ev in (
            {"type": "pointer", "phase": "move", "x": cx, "y": cy},
            {"type": "pointer", "phase": "press", "button": "left", "x": cx, "y": cy},
            {"type": "pointer", "phase": "release", "button": "left", "x": cx, "y": cy},
        ):
            self.inject(ev)
            time.sleep(step_delay)

    def pointer_seq(self, x: float, y: float, phases: list[tuple[str, dict]]) -> None:
        for phase, extra in phases:
            self.inject({"type": "pointer", "phase": phase, "x": x, "y": y, **extra})

    def wait_for(self, pred: Callable[[list[dict]], Any], timeout: float = 8.0,
                 desc: str = "predicate") -> list[dict]:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            ns = self.nodes()
            if pred(ns):
                return ns
            time.sleep(0.05)
        raise AssertionError(f"World state did not satisfy condition within {timeout}s: {desc}")

    def wait_node(self, nid: str, *, present: bool = True, match: Callable[[dict], bool] | None = None,
                  timeout: float = 8.0, desc: str | None = None) -> dict | None:
        def pred(ns: list[dict]) -> bool:
            n = by_id(ns, nid)
            if not present:
                return n is None
            if n is None:
                return False
            return match(n) if match is not None else True

        ns = self.wait_for(pred, timeout=timeout, desc=desc or f"node {nid} present={present}")
        return by_id(ns, nid)

    def wait_value(self, nid: str, expected: Any, field: str = "value",
                   timeout: float = 8.0) -> dict:
        n = self.wait_node(
            nid,
            match=lambda node: dig(node, field) == expected,
            timeout=timeout,
            desc=f"{nid}.{field} == {expected!r}",
        )
        assert n is not None
        return n

    def wait_all(self, node_ids: list[str] | tuple[str, ...], action: str | None = None,
                 timeout: float = 8.0) -> list[dict]:
        def pred(ns: list[dict]) -> bool:
            for nid in node_ids:
                n = by_id(ns, nid)
                if n is None:
                    return False
                if action is not None and action not in (n.get("actions") or []):
                    return False
            return True
        return self.wait_for(pred, timeout=timeout, desc=f"nodes {node_ids} (action={action})")

    def assert_ids_present(self, ids: list[str], *, bounds_valid: bool = True,
                           timeout: float = 8.0, label: str = "") -> None:
        ns = self.wait_all(ids, timeout=timeout)
        missing = [i for i in ids if by_id(ns, i) is None]
        assert not missing, f"missing IDs ({label}): {missing}"
        if bounds_valid:
            for nid in ids:
                b = by_id(ns, nid).get("bounds")
                assert isinstance(b, list) and len(b) == 4 and b[2] >= 0 and b[3] >= 0, (
                    f"invalid bounds for {nid}: {b}"
                )

    def assert_no_overlap(self, node_ids: list[str]) -> None:
        ns = self.nodes()
        items = [self.require_node(nid, ns) for nid in node_ids]
        for i, left in enumerate(items):
            for right in items[i + 1:]:
                lb, rb = left["bounds"], right["bounds"]
                overlap = (
                    lb[0] < rb[0] + rb[2] and rb[0] < lb[0] + lb[2]
                    and lb[1] < rb[1] + rb[3] and rb[1] < lb[1] + lb[3]
                )
                assert not overlap, (
                    f"nodes overlap: {left.get('id')}={lb} vs {right.get('id')}={rb}"
                )

    def wait_render_artifact(self, timeout: float = 8.0) -> dict:
        deadline = time.monotonic() + timeout
        last_error: Any = None
        while time.monotonic() < deadline:
            try:
                result = self.client.call(
                    "render.snapshot",
                    {"target": "window", "format": "bgra8", "transport": "artifact"},
                )
            except (LapError, OSError) as error:
                last_error = error
                time.sleep(0.05)
                continue
            artifact = result.get("artifact") if isinstance(result, dict) else None
            if result.get("transport") != "artifact" or not isinstance(artifact, dict):
                last_error = RuntimeError(f"no artifact in render result: {result}")
                time.sleep(0.05)
                continue
            try:
                chunk = self.client.call(
                    "blob.read",
                    {"id": artifact.get("id", ""), "offset": 0, "max_bytes": 256 * 1024},
                )
                part = base64.b64decode(chunk.get("data_base64", ""), validate=True)
            except (LapError, ValueError) as error:
                last_error = error
                time.sleep(0.05)
                continue
            if (int(chunk.get("size", 0)) == len(part) and part
                    and int(result.get("width", 0)) > 0
                    and int(result.get("height", 0)) > 0
                    and int(artifact.get("size", 0)) == int(result["width"]) * int(result["height"]) * 4):
                return result
            last_error = RuntimeError("blob.read chunk invalid")
            time.sleep(0.05)
        raise TimeoutError(f"render artifact did not complete: {last_error}")

    def check_png(self, timeout: float = 8.0) -> None:
        if os.environ.get("LIBLIUI_EXPECT_PNG") != "1":
            try:
                result = self.client.call(
                    "render.snapshot",
                    {"target": "window", "format": "png", "transport": "artifact"},
                )
            except LapError:
                return
            raise AssertionError(f"render.snapshot unexpectedly supported PNG without image: {result}")
        deadline = time.monotonic() + timeout
        last_error: Any = None
        while time.monotonic() < deadline:
            try:
                result = self.client.call(
                    "render.snapshot",
                    {"target": "window", "format": "png", "transport": "artifact"},
                )
            except (LapError, OSError) as error:
                last_error = error
                time.sleep(0.05)
                continue
            artifact = result.get("artifact")
            if result.get("encoding") != "png" or not isinstance(artifact, dict):
                last_error = RuntimeError(f"no PNG artifact in {result}")
                time.sleep(0.05)
                continue
            try:
                chunk = self.client.call(
                    "blob.read",
                    {"id": artifact.get("id", ""), "offset": 0, "max_bytes": 256 * 1024},
                )
                data = base64.b64decode(chunk.get("data_base64", ""), validate=True)
            except (LapError, ValueError) as error:
                last_error = error
                time.sleep(0.05)
                continue
            if data.startswith(b"\x89PNG\r\n\x1a\n"):
                return
            last_error = RuntimeError("PNG snapshot has no PNG signature")
            time.sleep(0.05)
        raise TimeoutError(f"PNG render snapshot did not complete: {last_error}")

    def close(self) -> None:
        try:
            self.client.close()
        except Exception:
            pass

    def __enter__(self) -> "LapWorld":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()


def wait_sql_row(db_path: str, sql: str, params: tuple = (),
                 pred: Callable[[tuple], bool] | None = None,
                 timeout: float = 8.0, desc: str = "sql row") -> tuple | None:
    deadline = time.monotonic() + timeout
    row = None
    while time.monotonic() < deadline:
        con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
        try:
            row = con.execute(sql, params).fetchone()
        finally:
            con.close()
        if row is not None and (pred is None or pred(row)):
            return row
        time.sleep(0.05)
    return row


def spawn_detached_clean(cmd: list[str], env: dict[str, str] | None = None,
                         cwd: str | None = None, stderr_path: str | None = None):
    import subprocess
    stderr_target: Any = subprocess.PIPE
    fh = None
    if stderr_path is not None:
        fh = open(stderr_path, "ab")
        stderr_target = fh
    proc = subprocess.Popen(
        cmd,
        env=env,
        cwd=cwd,
        stdin=subprocess.DEVNULL,
        stdout=stderr_target if stderr_path is None else stderr_target,
        stderr=subprocess.STDOUT if stderr_path is not None else subprocess.PIPE,
        text=True,
        start_new_session=True,
    )
    if fh is not None:
        fh.close()
    return proc


def connect_with_retry(path: str, deadline_or_timeout: float) -> Any:
    """Connect to a Unix socket; accepts absolute monotonic deadline or seconds."""
    import socket as _socket
    timeout_val = float(deadline_or_timeout)
    deadline = timeout_val if timeout_val > time.monotonic() else time.monotonic() + timeout_val
    last_err: Exception | None = None
    while time.monotonic() < deadline:
        s = _socket.socket(_socket.AF_UNIX, _socket.SOCK_STREAM)
        s.settimeout(2.0)
        try:
            s.connect(path)
            return s
        except OSError as error:
            last_err = error
            s.close()
            time.sleep(0.03)
    raise TimeoutError(f"no Unix socket listener at {path}: {last_err}")


class Agent:
    """Thin LAP session wrapper returning {'result': ...} envelopes.

    Backed by F2's single-reader id-routed LapClient, so notifications never get
    mistaken for call responses and concurrent calls are safe. RPC errors raise
    JsonRpcError (subclass of LapError -> RuntimeError for legacy catch blocks).
    """

    def __init__(self, sock: Any, timeout: float = 15.0) -> None:
        self._client = LapClient(sock, timeout)
        self.sock = sock

    def call(self, method: str, params: dict | None = None) -> dict:
        result = self._client.call(method, params)
        return {"jsonrpc": "2.0", "result": result}

    def snapshot(self) -> list[dict]:
        return self.call("observe.snapshot")["result"]["nodes"]

    def close(self) -> None:
        self._client.close()


def wait_for(nodes_fn: Callable[[], list[dict]], predicate: Callable[[list[dict]], Any],
             deadline: float, description: str) -> list[dict]:
    deadline_val = float(deadline)
    if deadline_val <= time.monotonic() and deadline_val < 1000.0:
        deadline_val = time.monotonic() + deadline_val
    while time.monotonic() < deadline_val:
        nodes = nodes_fn()
        if predicate(nodes):
            return nodes
        time.sleep(0.05)
    raise TimeoutError(f"expected Jing World state did not appear: {description}")
