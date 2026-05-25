# claude-gauge

A physical Claude usage monitor: an ESP32 driving a 240×240 circular display that shows your remaining Claude messages in real-time, with a color-coded arc and reset countdown.

```
        ┌─────────────────┐
       ╱   CLAUDE          ╲
      │                     │
      │        23           │   ← remaining messages
      │    / 45 messages    │   ← limit
      │                     │
       ╲   resets in 2h 14m ╱   ← countdown
        └─────────────────┘
              claude pro
```

The outer ring fills clockwise as you use messages — green → yellow → red.

---

## How it works

```
claude.ai (browser)
  → mitmproxy :8080     — intercepts HTTPS, reads usage API responses
      → addon.py        — extracts limits/plan, POSTs to Flask
          → server.py   — holds state, serves /usage on :5001
              → ESP32   — polls every 30s, draws gauge on circular display
```

Claude's web app calls internal endpoints (`/api/organizations/.../limits`) on every page load. The mitmproxy addon intercepts these responses, pulls out `messages_remaining` / `messages_limit` / `reset_at`, and forwards them to a local Flask server. The ESP32 polls that server over Wi-Fi and renders the gauge.

---

## Hardware

| Part | Notes |
|------|-------|
| ESP32 Dev Module | Any variant with SPI — WROOM-32, WROVER, etc. |
| GC9A01 240×240 round LCD | 1.28" circular display, SPI interface |
| Micro-USB cable | For flashing and power |

### Wiring

| GC9A01 Pin | ESP32 GPIO |
|-----------|-----------|
| VCC | 3.3V |
| GND | GND |
| SCL (SCLK) | 18 |
| SDA (MOSI) | 23 |
| DC | 2 |
| CS | 15 |
| RST | 4 |
| BL | 32 (or tie to 3.3V for always-on) |

---

## Mac setup

### 1. Install Python dependencies

```bash
pip install mitmproxy flask requests
```

### 2. Start the proxy stack

```bash
chmod +x proxy/run.sh
cd proxy && ./run.sh
```

This starts:
- **Flask server** on `http://0.0.0.0:5001` (receives addon POSTs, serves ESP32)
- **mitmproxy** on port `8080` (intercepts browser traffic)

### 3. Install the mitmproxy CA certificate (one-time)

mitmproxy needs to decrypt HTTPS. On first run:

1. Set your browser proxy to `127.0.0.1:8080`
2. Visit **http://mitm.it** in the proxied browser
3. Click **macOS** → download and open the cert
4. In Keychain Access → double-click cert → Trust → **Always Trust**

> The cert only affects traffic routed through the proxy. When mitmproxy isn't running, nothing is intercepted.

### 4. Launch Chrome with the proxy

```bash
open -a "Google Chrome" --args \
  --proxy-server="http://127.0.0.1:8080" \
  --ignore-certificate-errors-spki-list
```

Or set it manually: Chrome Settings → System → Open proxy settings → Web Proxy: `127.0.0.1:8080`

### 5. Trigger a data fetch

Open **claude.ai** in the proxied browser and send any message. You should see:

```
[claude-gauge] limits: 23/45
[claude-gauge] plan: pro
```

Verify:

```bash
curl http://localhost:5001/usage
```

```json
{
  "remaining": 23,
  "limit": 45,
  "used_pct": 49,
  "plan": "pro",
  "status": "ok",
  "seconds_until_reset": 8432,
  "last_updated": "2026-05-25T12:34:56"
}
```

### 6. Find your Mac's LAN IP

```bash
ipconfig getifaddr en0
```

You'll need this for the Arduino sketch.

---

## ESP32 setup

### Install Arduino libraries

Via **Arduino Library Manager**:
- `TFT_eSPI` by Bodmer
- `ArduinoJson` by Benoit Blanchon

### Configure TFT_eSPI

Edit `Arduino/libraries/TFT_eSPI/User_Setup.h`:

```cpp
#define GC9A01_DRIVER

#define TFT_MOSI 23
#define TFT_SCLK 18
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST   4
#define TFT_BL   32

#define SPI_FREQUENCY 40000000
```

### Configure the sketch

In `esp32/claude_gauge.ino`, fill in your network and server details:

```cpp
const char* WIFI_SSID     = "your_network";
const char* WIFI_PASSWORD = "your_password";
const char* SERVER_IP     = "192.168.1.X";   // Mac's LAN IP from step 6
```

### Flash

Open `esp32/claude_gauge.ino` in Arduino IDE, select **ESP32 Dev Module**, and upload.

---

## Display states

| Status | Arc color | Condition |
|--------|-----------|-----------|
| `ok` | Green | > 40% messages remaining |
| `warning` | Yellow | 15–40% remaining |
| `critical` | Red | < 15% remaining |
| `waiting` | Dim | No data yet — open claude.ai |

A pulsing dot sits at the arc tip. The center shows remaining count, below it the limit, and the bottom shows either a reset countdown or the plan badge.

---

## Troubleshooting

**"open claude.ai" on display** — Server running but no data yet. Open claude.ai in the proxied browser and send a message.

**Numbers not updating** — Run `curl http://localhost:5001/usage`. If `remaining` is `null`, the limits endpoint hasn't been hit. Navigate around claude.ai (load the page, open a conversation).

**ESP32 can't reach server** — Check your Mac's firewall: System Settings → Firewall → Options → allow Python on port 5001.

**SSL errors in browser** — The mitmproxy cert isn't trusted yet. Redo step 3.

**Display flickers** — The sketch uses a full-screen sprite (`TFT_eSprite`) to batch all drawing off-screen before a single `pushSprite()`, so flicker should be minimal. If you see it, check your SPI frequency and cable lengths.

---

## Auto-start on Mac login (optional)

Create `~/Library/LaunchAgents/com.claudegauge.plist`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key>
  <string>com.claudegauge</string>
  <key>ProgramArguments</key>
  <array>
    <string>/bin/bash</string>
    <string>/path/to/claude-gauge/proxy/run.sh</string>
  </array>
  <key>RunAtLoad</key>
  <true/>
  <key>KeepAlive</key>
  <true/>
</dict>
</plist>
```

```bash
launchctl load ~/Library/LaunchAgents/com.claudegauge.plist
```

---

## Project structure

```
claude-gauge/
├── esp32/
│   └── claude_gauge.ino   # Arduino sketch — display rendering + WiFi polling
└── proxy/
    ├── addon.py            # mitmproxy addon — intercepts claude.ai API responses
    ├── server.py           # Flask server — state store + /usage endpoint
    └── run.sh              # Launcher — starts Flask + mitmproxy together
```

---

## License

MIT
