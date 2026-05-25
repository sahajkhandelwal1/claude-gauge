"""
claude_gauge addon.py
---------------------
Runs inside mitmproxy. Intercepts claude.ai API responses and extracts
usage data, then POSTs it to the local Flask server on port 5001.

What it intercepts:
  - /api/organizations/*/limits          → plan limits (messages allowed)
  - /api/account/entitlements           → plan type (pro/max/team)
  - Any SSE stream that contains usage  → message-level token counts

Usage:
    mitmdump -s addon.py --listen-port 8080 --ssl-insecure
"""

import json
import re
import requests
from mitmproxy import http
from datetime import datetime

# Local Flask server
STATE_SERVER = "http://127.0.0.1:5001/update"

# Patterns to intercept
USAGE_PATTERNS = [
    r"/api/organizations/[^/]+/limits",
    r"/api/account/entitlements",
    r"/api/organizations/[^/]+/usage",
]


def _post_state(data: dict):
    """Push extracted data to the local state server."""
    try:
        requests.post(STATE_SERVER, json=data, timeout=2)
    except Exception:
        pass  # Server might not be up yet, that's fine


def response(flow: http.HTTPFlow):
    """Called for every HTTP response passing through the proxy."""
    url = flow.request.pretty_url

    # Only care about claude.ai API calls
    if "claude.ai" not in url:
        return

    # Check if this URL matches any of our patterns
    matched = any(re.search(p, url) for p in USAGE_PATTERNS)
    if not matched:
        return

    # Try to parse the response body as JSON
    try:
        body = flow.response.get_text()
        data = json.loads(body)
    except Exception:
        return

    payload = {"timestamp": datetime.utcnow().isoformat(), "source_url": url}

    # --- /limits endpoint ---
    # Returns something like:
    # { "messages_remaining": 23, "messages_limit": 45, "reset_at": "...", ... }
    if "limits" in url:
        if "messages_remaining" in data:
            payload["messages_remaining"] = data.get("messages_remaining")
            payload["messages_limit"] = data.get("messages_limit")
            payload["reset_at"] = data.get("reset_at", "")
            payload["type"] = "limits"
            _post_state(payload)
            print(f"[claude-gauge] limits: {payload['messages_remaining']}/{payload['messages_limit']}")

    # --- /entitlements endpoint ---
    # Returns plan info
    elif "entitlements" in url:
        plan = data.get("plan_name", data.get("subscription_tier", "unknown"))
        payload["plan"] = plan
        payload["type"] = "entitlements"
        _post_state(payload)
        print(f"[claude-gauge] plan: {plan}")

    # --- /usage endpoint (if it exists for your account tier) ---
    elif "usage" in url:
        payload["type"] = "usage_raw"
        payload["data"] = data
        _post_state(payload)
        print(f"[claude-gauge] usage raw: {json.dumps(data)[:100]}")


def request(flow: http.HTTPFlow):
    """Optionally log outgoing message sends to count messages client-side."""
    url = flow.request.pretty_url

    # Detect when a message is sent (POST to the completions/messages endpoint)
    if "claude.ai" in url and re.search(r"/api/organizations/[^/]+/chat_conversations/[^/]+/completion", url):
        if flow.request.method == "POST":
            _post_state({
                "type": "message_sent",
                "timestamp": datetime.utcnow().isoformat(),
            })
            print("[claude-gauge] message sent detected")
