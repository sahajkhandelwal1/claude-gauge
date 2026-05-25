#!/bin/bash
# run.sh — Start the claude-gauge proxy stack
# Usage: ./run.sh
# Stop:  Ctrl+C

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PORT=8080

# ── Check dependencies ────────────────────────────────────────────────────────
for cmd in python3 mitmdump; do
  if ! command -v "$cmd" &>/dev/null; then
    echo "❌  Missing: $cmd"
    echo "   Install with: pip install mitmproxy flask requests"
    exit 1
  fi
done

echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "  claude-gauge proxy stack"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo ""
echo "  State server  →  http://0.0.0.0:5001"
echo "  Proxy port    →  $PORT"
echo ""

# ── Start Flask server in background ─────────────────────────────────────────
python3 "$SCRIPT_DIR/server.py" &
SERVER_PID=$!
echo "▶ Flask server started (PID $SERVER_PID)"
sleep 1

# ── Start mitmproxy ───────────────────────────────────────────────────────────
echo "▶ Starting mitmproxy on port $PORT..."
echo ""
echo "  ⚠️  Make sure your browser proxy is set to:"
echo "      Host: 127.0.0.1   Port: $PORT"
echo ""
echo "  ⚠️  First run? Install the mitmproxy CA cert:"
echo "      Visit http://mitm.it in your proxied browser"
echo "      and follow instructions for macOS."
echo ""

mitmdump \
  --listen-port "$PORT" \
  --scripts "$SCRIPT_DIR/addon.py" \
  --quiet

# ── Cleanup on exit ───────────────────────────────────────────────────────────
kill $SERVER_PID 2>/dev/null
echo "Stopped."
