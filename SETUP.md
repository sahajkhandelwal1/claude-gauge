# claude-gauge — setup guide

A hardware Claude usage monitor: ESP32 + circular display, fed by a mitmproxy
intercepting your local browser traffic.

---

## Architecture

```
claude.ai (Chrome)
  → mitmproxy on :8080 (intercepts HTTPS, reads usage API responses)
      → addon.py POSTs extracted state to Flask server
          → server.py serves /usage on :5001
              → ESP32 polls every 30s → draws gauge on circular display
```

---

## 1. Mac setup

### Install dependencies

```bash
pip install mitmproxy flask requests
```

### Make run.sh executable

```bash
chmod +x proxy/run.sh
```

### Start the stack

```bash
cd proxy
./run.sh
```

---

## 2. Install mitmproxy CA certificate (one-time)

mitmproxy needs to decrypt HTTPS. This requires installing its root cert.

1. With the proxy running, set your browser proxy to `127.0.0.1:8080`
2. Visit **http://mitm.it** in that browser
3. Click **macOS** → download and open the cert
4. In Keychain Access → double-click the cert → Trust → **Always Trust**
5. You only need to do this once

> **Security note:** This cert only affects traffic routed through the proxy.
> When you stop mitmproxy, nothing is intercepted. The cert stays installed
> but is harmless when the proxy isn't running.

---

## 3. Set Chrome to use the proxy

**Quickest way — launch Chrome from Terminal:**

```bash
open -a "Google Chrome" --args \
  --proxy-server="http://127.0.0.1:8080" \
  --ignore-certificate-errors-spki-list
```

Or set it in Chrome Settings → System → Open proxy settings → Web Proxy: `127.0.0.1:8080`

---

## 4. Trigger a data fetch

Open **claude.ai** in the proxied browser and send any message.
You should see output like this in your terminal:

```
[claude-gauge] limits: 23/45
[claude-gauge] plan: pro
```

Verify the state server is working:

```bash
curl http://localhost:5001/usage
```

Expected response:
```json
{
  "remaining": 23,
  "limit": 45,
  "used_pct": 49,
  "plan": "pro",
  "status": "ok",
  "seconds_until_reset": 8432,
  "last_updated": "2026-05-25T..."
}
```

---

## 5. Find your Mac's LAN IP

```bash
ipconfig getifaddr en0
```

Note this IP — you'll put it in the Arduino sketch.

---

## 6. ESP32 + Display wiring (GC9A01, 240×240 round LCD)

| GC9A01 Pin | ESP32 Pin |
|-----------|-----------|
| VCC       | 3.3V      |
| GND       | GND       |
| SCL (SCLK)| GPIO 18   |
| SDA (MOSI)| GPIO 23   |
| DC        | GPIO 2    |
| CS        | GPIO 15   |
| RST       | GPIO 4    |
| BL        | GPIO 32 (or 3.3V for always-on) |

---

## 7. Arduino setup

### Install libraries (Arduino Library Manager)
- **TFT_eSPI** by Bodmer
- **ArduinoJson** by Benoit Blanchon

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

### Edit the sketch

In `esp32/claude_gauge.ino`, set:
```cpp
const char* WIFI_SSID     = "your_network";
const char* WIFI_PASSWORD = "your_password";
const char* SERVER_IP     = "192.168.1.X";   // your Mac's LAN IP
```

### Flash to ESP32

Open `claude_gauge.ino` in Arduino IDE, select your board (ESP32 Dev Module),
upload.

---

## Display layout

```
        ┌─────────────────┐
       ╱   CLAUDE          ╲    ← small label
      │                     │
      │        23           │   ← remaining messages (large)
      │    / 45 messages    │   ← limit
      │                     │
       ╲   resets in 2h 14m ╱   ← countdown
        └─────────────────┘
              claude pro          ← plan badge
```

The outer ring fills clockwise as you use messages:
- Green (< 60% used)
- Yellow (60–85% used)  
- Red (> 85% used)

---

## Troubleshooting

**"open claude.ai" shown on display** — The server is running but hasn't received
data yet. Open claude.ai in the proxied browser and send a message.

**Numbers not updating** — Check `curl http://localhost:5001/usage` from your Mac.
If it returns `remaining: null`, the limits endpoint hasn't been intercepted yet.
Navigate around claude.ai to trigger API calls.

**ESP32 not connecting to server** — Make sure your Mac's firewall allows
port 5001. System Settings → Firewall → Options → add Python as allowed.

**SSL errors in browser** — The mitmproxy cert isn't trusted yet. Revisit step 2.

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
    <string>/path/to/proxy/run.sh</string>
  </array>
  <key>RunAtLoad</key>
  <true/>
  <key>KeepAlive</key>
  <true/>
</dict>
</plist>
```

Then: `launchctl load ~/Library/LaunchAgents/com.claudegauge.plist`
