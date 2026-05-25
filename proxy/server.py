"""
claude_gauge server.py
----------------------
Lightweight Flask server with two jobs:
  1. Receive POSTs from the mitmproxy addon (on /update)
  2. Serve the current usage state to the ESP32 (on /usage)

Run this before starting mitmproxy:
    python server.py
"""

from flask import Flask, request, jsonify
from datetime import datetime, timezone
import threading
import time

app = Flask(__name__)

# ── Shared state ──────────────────────────────────────────────────────────────
state = {
    "messages_remaining": None,
    "messages_limit":     None,
    "reset_at":           None,
    "plan":               "pro",
    "message_count":      0,       # client-side counter (increments on sends)
    "last_updated":       None,
    "status":             "waiting",  # waiting | ok | warning | critical
}
lock = threading.Lock()


def compute_status(remaining, limit):
    if remaining is None or limit is None:
        return "waiting"
    pct = remaining / limit if limit > 0 else 1.0
    if pct > 0.4:
        return "ok"
    elif pct > 0.15:
        return "warning"
    else:
        return "critical"


# ── Receive updates from mitmproxy addon ──────────────────────────────────────
@app.route("/update", methods=["POST"])
def update():
    data = request.get_json(force=True, silent=True) or {}
    kind = data.get("type")

    with lock:
        state["last_updated"] = datetime.utcnow().isoformat()

        if kind == "limits":
            state["messages_remaining"] = data.get("messages_remaining")
            state["messages_limit"]     = data.get("messages_limit")
            state["reset_at"]           = data.get("reset_at", "")
            state["status"] = compute_status(
                state["messages_remaining"], state["messages_limit"]
            )

        elif kind == "entitlements":
            state["plan"] = data.get("plan", "pro")

        elif kind == "message_sent":
            # Fallback: increment local counter if limits endpoint hasn't fired
            state["message_count"] += 1
            if state["messages_remaining"] is not None:
                state["messages_remaining"] = max(0, state["messages_remaining"] - 1)
            state["status"] = compute_status(
                state["messages_remaining"], state["messages_limit"]
            )

    return jsonify({"ok": True})


# ── Serve current state to ESP32 ──────────────────────────────────────────────
@app.route("/usage")
def usage():
    with lock:
        snap = dict(state)

    remaining = snap["messages_remaining"]
    limit     = snap["messages_limit"]

    # Compute percentage for the gauge ring (0-100)
    if remaining is not None and limit and limit > 0:
        used_pct = round((1 - remaining / limit) * 100)
    else:
        used_pct = 0

    # Seconds until reset (for the ESP32 countdown)
    seconds_until_reset = None
    if snap["reset_at"]:
        try:
            reset_dt = datetime.fromisoformat(
                snap["reset_at"].replace("Z", "+00:00")
            )
            now = datetime.now(timezone.utc)
            delta = (reset_dt - now).total_seconds()
            seconds_until_reset = max(0, int(delta))
        except Exception:
            pass

    return jsonify({
        "remaining":           remaining,
        "limit":               limit,
        "used_pct":            used_pct,
        "plan":                snap["plan"],
        "status":              snap["status"],    # "ok" | "warning" | "critical" | "waiting"
        "seconds_until_reset": seconds_until_reset,
        "last_updated":        snap["last_updated"],
    })


# ── Health check ──────────────────────────────────────────────────────────────
@app.route("/health")
def health():
    return jsonify({"ok": True, "uptime": time.time()})


if __name__ == "__main__":
    print("claude-gauge server starting on http://0.0.0.0:5001")
    print("  /usage  → ESP32 polls this")
    print("  /update → mitmproxy addon posts here")
    app.run(host="0.0.0.0", port=5001, debug=False)
