"""R9 测试辅助：从 session_state + history_snapshots + session_messages 重放完整模型历史（支持 ZSTD JZ2 快照基线）。"""
import json
import sqlite3
import zstandard


def _decode_snap(blob: bytes) -> list:
    if not blob:
        return []
    data = bytes(blob)
    if data[:3] == b"JZ2":
        raw = zstandard.ZstdDecompressor().decompressobj().decompress(data[3:])
        return json.loads(raw.decode("utf-8"))
    if data[:3] == b"JZ1":
        import zlib
        return json.loads(zlib.decompress(data[3:]).decode("utf-8"))
    return json.loads(data.decode("utf-8"))


def read_session_history(conn: sqlite3.Connection, session_id: str | None = None):
    """返回重放后的消息 list；找不到行返回 None。"""
    if session_id:
        row = conn.execute(
            "SELECT session_id, base_snapshot_id, history_version FROM session_state WHERE session_id = ?",
            (session_id,),
        ).fetchone()
    else:
        row = conn.execute(
            "SELECT session_id, base_snapshot_id, history_version FROM session_state ORDER BY history_version DESC LIMIT 1"
        ).fetchone()
    if not row:
        return None
    sid, base_snap, ver = row
    out = []
    after_seq = 0
    if base_snap:
        srow = conn.execute(
            "SELECT msg_seq, base_history FROM history_snapshots WHERE snapshot_id = ? AND session_id = ?",
            (base_snap, sid),
        ).fetchone()
        if srow:
            after_seq = srow[0]
            out = _decode_snap(srow[1])
    mrows = conn.execute(
        "SELECT content_json FROM session_messages WHERE session_id = ? AND msg_seq > ? AND is_barrier = 0 ORDER BY msg_seq ASC",
        (sid, after_seq),
    ).fetchall()
    for (cj,) in mrows:
        out.append(json.loads(cj))
    return out
