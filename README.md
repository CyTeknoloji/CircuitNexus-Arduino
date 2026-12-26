# CircuitNexus Arduino Library

Official library for the **CircuitNexus** Android IoT app.

**One package only** — search and install **CircuitNexus**. DHT and ESP32-CAM helpers ship inside this library (`CircuitNexusDht22.h`, `CircuitNexusCam.h`). Do **not** install a separate sensor library.

Supports:
- **ESP32** — WiFi, OTA, cloud commands
- **ESP8266** — WiFi, OTA, cloud commands
- **ESP32-CAM (AI Thinker)** — MJPEG stream + motion helpers (`CircuitNexusCam`)
- **DHT11 / DHT22** — temperature & humidity (`CircuitNexusDht22`)
- **Arduino Uno / Nano / Mega** — via ESP8266 serial bridge (`CircuitNexusAVR`)

## Install in Arduino IDE

### Method A — Library Manager (preferred, after index approval)

1. **Tools → Manage Libraries…**
2. Search **`CircuitNexus`**
3. **Install** (nothing else required for DHT / CAM)

### Method B — ZIP (works immediately)

1. Download `CircuitNexus-1.0.3.zip` from [releases](https://github.com/CyTeknoloji/CircuitNexus-Arduino/releases)  
   (or zip the `CircuitNexus` folder — the folder name inside the ZIP must be `CircuitNexus`).
2. **Sketch → Include Library → Add .ZIP Library…**
3. Select `CircuitNexus-1.0.3.zip`
4. Restart Arduino IDE
5. Check: **Sketch → Include Library → CircuitNexus**

### Method C — Manual copy

1. Copy the folder `CircuitNexus`
2. Paste into your Arduino libraries directory:
   - **Windows:** `Documents\Arduino\libraries\`
   - **macOS:** `~/Documents/Arduino/libraries/`
   - **Linux:** `~/Arduino/libraries/`
3. Restart Arduino IDE

## Includes

```cpp
#include <CircuitNexus.h>       // cloud / WiFi / OTA
#include <CircuitNexusDht22.h>  // DHT11/22 (same library)
#include <CircuitNexusCam.h>    // ESP32-CAM stream (same library)
#include <CircuitNexusAVR.h>    // Uno + ESP8266 bridge
```

## Board setup

### ESP32

1. **File → Preferences → Additional Board Manager URLs:**  
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. **Tools → Board → Boards Manager** → install **esp32**
3. Open example: **File → Examples → CircuitNexus → BasicWifi**
4. Set WiFi SSID, password, `CNX_AUTH_TOKEN`, `CNX_DEVICE_ID` (from CircuitNexus app)
5. **Upload**

### ESP8266

1. Board Manager URL: `https://arduino.esp8266.com/stable/package_esp8266com_index.json`
2. Install **esp8266**
3. Use **BasicWifi** example

### ESP32-CAM

1. Select **AI Thinker ESP32-CAM** (enable PSRAM if available)
2. Use app-generated sketch with `#include <CircuitNexusCam.h>`
3. Stream URL: `http://<device-ip>:81/stream`

### Arduino Uno + ESP8266 bridge

1. Flash **ESP8266_BridgeFirmware** on NodeMCU / D1 mini
2. Wire ESP8266 ↔ Uno (3.3V logic):
   - Uno D2 (RX) ← ESP TX  
   - Uno D3 (TX) → ESP RX  
   - Common GND
3. Flash **ArduinoUno_ESP8266Bridge** on Uno

## Get auth token & device ID

1. Install **CircuitNexus** Android app
2. Sign in with Google → Settings shows **Server Key** (`CNX-...`)
3. Add a device → copy **Device ID** from generated sketch or app

## Examples

| Example | Board |
|---------|--------|
| BasicWifi | ESP32, ESP8266 |
| ESP8266_BridgeFirmware | ESP8266 (co-processor for Uno) |
| ArduinoUno_ESP8266Bridge | Arduino Uno / Nano |

## License

MIT — see LICENSE
