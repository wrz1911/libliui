"""Shared Python testkit for libliui and Jing (AI-first testing primitives)."""

from testkit.kwin_sandbox import (
    KwinSandboxUnavailable,
    VirtualKWinSandbox,
    ensure_isolated_display,
)
from testkit.fake_model import FakeModelServer, sse_text_chunks, sse_tool_chunks
from testkit.lap_client import (
    LapWorld,
    LapClient,
    JsonRpcError,
    LapError,
    LapTimeoutError,
    LapConnectionError,
    wait_sql_row,
    Agent,
    connect_with_retry,
    wait_for,
)
