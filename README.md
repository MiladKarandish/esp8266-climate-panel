# ESP8266 Climate Control Panel

Real-time climate monitoring and relay control for ESP-01 + SHT31-D + 2-Channel Relay. Web panel served directly from the ESP8266 with live WebSocket updates.

![Platform](https://img.shields.io/badge/Platform-ESP8266-orange) ![Sensor](https://img.shields.io/badge/Sensor-SHT31--D-blue) ![Relay](https://img.shields.io/badge/Relay-2--CH-red) ![WebSocket](https://img.shields.io/badge/Protocol-WebSocket-green)

## Features

- Live temperature and humidity readings (2-second refresh)
- Per-relay auto mode: Relay 1 follows temperature threshold, Relay 2 follows humidity threshold
- Manual relay control for both channels
- Adjustable trigger thresholds with +/- controls
- All settings (thresholds + auto modes) saved to EEPROM — survive power cycles
- Dark-themed responsive web panel, works on desktop and mobile
- WebSocket for instant bidirectional communication

## Hardware

| Component | Quantity | Notes |
|-----------|----------|-------|
| ESP-01 (ESP8266) | 1 | Any ESP-01 or ESP-01S module |
| SHT31-D breakout | 1 | I2C temperature + humidity sensor |
| 2-Channel relay module | 1 | Active-LOW, optoisolated |
| USB-to-serial adapter | 1 | CH340, CP2102, or FTDI (for flashing only) |
| 4.7k resistors | 2 | I2C pull-ups on SDA and SCL |
| 10k resistor | 1 | CH_PD/EN pull-up |
| Jumper wires | ~10 | For all connections |

## Pin Wiring

### ESP-01 Pinout Reference

```
        ┌──────────┐
  VCC ──┤ 1      8 ├── RST
  GND ──┤ 2      7 ├── CH_PD (EN)
   TX ──┤ 3      6 ├── GPIO2
   RX ──┤ 4      5 ├── GPIO0
        └──────────┘
```

### Complete Wiring Table

#### ESP-01 to SHT31-D (I2C Bus)

| ESP-01 Pin | Wire To | SHT31-D Pin | Resistor |
|------------|---------|-------------|----------|
| **GPIO0** (pin 5) | SDA | **SDA** | 4.7k pull-up to 3.3V |
| **GPIO2** (pin 6) | SCL | **SCL** | 4.7k pull-up to 3.3V |
| **3.3V** | VCC | **VCC** | — |
| **GND** | GND | **GND** | — |

#### ESP-01 to Relay Module

| ESP-01 Pin | Wire To | Relay Module Pin | Notes |
|------------|---------|------------------|-------|
| **TX / GPIO1** (pin 3) | IN1 | **IN1** | Controls Relay 1 |
| **RX / GPIO3** (pin 4) | IN2 | **IN2** | Controls Relay 2 |
| **5V** (from USB adapter) | VCC | **VCC** | Relay coils need 5V |
| **GND** | GND | **GND** | Must share common ground |

#### ESP-01 Power & Control

| ESP-01 Pin | Wire To | Notes |
|------------|---------|-------|
| **VCC** (pin 1) | 3.3V | From USB adapter or regulator |
| **GND** (pin 2) | GND | Common ground with relay & sensor |
| **CH_PD / EN** (pin 7) | 3.3V | Via 10k pull-up resistor (required) |
| **RST** (pin 8) | 3.3V | Via 10k pull-up (optional, keeps module running) |
| **GPIO0** (pin 5) | SDA + pull-up | See I2C section above |
| **GPIO2** (pin 6) | SCL + pull-up | See I2C section above |

### I2C Pull-up Resistors

The SHT31-D communicates over I2C, which requires pull-up resistors on both the SDA and SCL lines.

```
        3.3V          3.3V
         │              │
       ┌─┴─┐          ┌─┴─┐
       │4.7k│          │4.7k│
       └─┬─┘          └─┬─┘
         │              │
  GPIO0 ─┼──── SDA ──── SHT31-D
  GPIO2 ─┼──── SCL ──── SHT31-D
```

- Use **4.7k ohm** resistors (acceptable range: 2.2k to 10k)
- One resistor on SDA line, one on SCL line
- Both pull up to **3.3V** (not 5V)
- If your SHT31-D breakout already has on-board pull-ups, external resistors may not be needed — check the board documentation

### Relay Module — Active LOW

Most relay modules are **active-low**: the relay activates when the control pin is driven **LOW**.

| Control Pin State | Relay State |
|-------------------|-------------|
| LOW (0V) | ON (coil energized) |
| HIGH (3.3V) | OFF (coil de-energized) |

During ESP-01 boot, GPIO1 (TX) outputs serial data which may briefly toggle Relay 1. This is usually too short to activate the relay coil. If it causes issues, add a **10k pull-up resistor** from Relay IN1 to 5V.

### Flash Mode Wiring

To flash firmware, GPIO0 must be held LOW during boot:

```
GPIO0 ──── GND    (connect during flash, disconnect after)
```

1. Connect GPIO0 to GND
2. Power-cycle or reset the module
3. Upload firmware
4. Disconnect GPIO0 from GND
5. Reset again — module boots normally

## Power Supply

| Component | Voltage | Current | Source |
|-----------|---------|---------|--------|
| ESP-01 | 3.3V | ~170mA peak (WiFi TX) | USB adapter 3.3V pin |
| SHT31-D | 2.1V–5.5V | ~0.5mA | Shared 3.3V with ESP-01 |
| Relay module | 5V coil | ~70–80mA per relay | USB adapter 5V pin |

- ESP-01 and SHT31-D share the same 3.3V rail
- Relay module needs its own 5V supply (most USB adapters provide both 3.3V and 5V)
- **All modules must share a common GND**
- If using an external relay power supply, connect its GND to the ESP-01 GND

## Schematic Overview

```
                    USB-to-Serial Adapter
                    ┌─────────────────┐
                    │  3.3V    5V     │
                    │   │      │      │
                    └───┼──────┼──────┘
                        │      │
           ┌────────────┼──────┼────────────────┐
           │            │      │                │
     ┌─────┴─────┐  ┌──┴──┐  ┌┴──────────┐  ┌─┴──────────────┐
     │  ESP-01   │  │ SHT │  │  2-CH     │  │   Resistors    │
     │           │  │31-D │  │  Relay    │  │                │
     │ VCC ──────┼──┤ VCC │  │           │  │ 4.7k SDA pull  │
     │ GND ──────┼──┤ GND │  │ VCC ──────┼──┤ 4.7k SCL pull  │
     │ CH_PD ─┬──┤  │     │  │ GND ──────┼──┤ 10k EN pull    │
     │ GPIO0 ─┼──┼──┤ SDA │  │ IN1 ← TX  │  └────────────────┘
     │ GPIO2 ─┼──┼──┤ SCL │  │ IN2 ← RX  │
     │ TX ────┼──┼──┤     │  │           │
     │ RX ────┼──┼──┤     │  │           │
     └────────┼──┼──┴─────┘  └───────────┘
              │  │
              │  └── Pull-up resistors to 3.3V
              └───── Common GND
```

## Software Setup

### Arduino IDE

1. Install **ESP8266** board package via Board Manager
2. Install **WebSockets** library via Library Manager (by Markus Sattler)
3. Select board: `Tools → Board → ESP8266 Boards → Generic ESP8266 Module`

### arduino-cli

```bash
arduino-cli config set board_manager.additional_urls https://arduino.esp8266.com/stable/package_esp8266com_index.json
arduino-cli core install esp8266:esp8266
arduino-cli lib install "WebSockets"
```

## Configuration

Edit the WiFi credentials at the top of `esp8266-climate-panel.ino`:

```cpp
const char* ssid     = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";
```

## Uploading

```bash
arduino-cli compile --fqbn esp8266:esp8266:generic ./esp8266-climate-panel.ino
arduino-cli upload --fqbn esp8266:esp8266:generic --port /dev/ttyUSB0 ./esp8266-climate-panel.ino
```

For flashing: hold GPIO0 to GND during power-on, upload, then disconnect GPIO0 and reset.

## Usage

1. Flash the firmware
2. Open Serial Monitor at 115200 baud to see the assigned IP address
3. Open `http://<ESP_IP>` in a browser on the same network
4. Use the panel to:
   - View live temperature and humidity
   - Adjust trigger thresholds with +/- buttons
   - Toggle Auto mode per relay
   - Manually turn relays on/off

## Auto Mode Logic

| Relay | Auto Mode ON | Threshold |
|-------|-------------|-----------|
| Relay 1 | Tracks **temperature** | Turns ON when temp > trigger temp |
| Relay 2 | Tracks **humidity** | Turns ON when humidity > trigger humidity |

- Auto modes are independent — each relay can be set to auto or manual separately
- Manual override: turn off Auto mode, then use the ON/OFF buttons directly
- Threshold changes take effect immediately (no delay)
- All settings persist across power cycles via EEPROM

## WebSocket Protocol

### Server → Client (JSON, broadcast every 2s)

```json
{"temp":28.5,"hum":55.2,"r1":0,"r2":0,"tt":30.0,"th":60.0,"a1":0,"a2":0}
```

### Client → Server (plain text commands)

| Command | Action |
|---------|--------|
| `r1on` | Turn Relay 1 ON |
| `r1off` | Turn Relay 1 OFF |
| `r2on` | Turn Relay 2 ON |
| `r2off` | Turn Relay 2 OFF |
| `a1on` | Enable Auto mode for Relay 1 |
| `a1off` | Disable Auto mode for Relay 1 |
| `a2on` | Enable Auto mode for Relay 2 |
| `a2off` | Disable Auto mode for Relay 2 |
| `tt:<value>` | Set temperature threshold |
| `th:<value>` | Set humidity threshold |

## Troubleshooting

| Symptom | Cause | Fix |
|---------|-------|-----|
| Relay clicks during boot | TX outputs serial data on GPIO1 | Add 10k pull-up from IN1 to 5V |
| Sensor shows `--` | SHT31-D not connected or wrong address | Check wiring, verify I2C address (0x44) |
| Relay always ON | Threshold below current reading | Lower the threshold or check sensor reading |
| Panel not loading | ESP not on WiFi | Check credentials, verify with Serial Monitor |
| Values don't persist | EEPROM not saving | Ensure `EEPROM.commit()` is called (it is by default) |

## Project Structure

```
esp8266-climate-panel/
├── esp8266-climate-panel.ino   # Single-file sketch (all logic + embedded panel)
└── README.md
```

## License

MIT
