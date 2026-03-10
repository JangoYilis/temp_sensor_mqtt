# ESP32-C3 + BME280 — Temperature Sensor for Home Assistant

Wi-Fi temperature, humidity and pressure sensor with MQTT integration for Home Assistant.

## Hardware

- **ESP32-C3 SuperMini** (RISC-V, 4 MB flash)
- **BME280** (I2C, address 0x76)
- **HLK-PM01** (220V AC → 5V DC)

Wiring diagram — see [wiring.txt](wiring.txt)

## Features

- **Captive Portal** — first boot creates AP `SmartIOT-Setup` for Wi-Fi/MQTT configuration
- **Home Assistant Auto-Discovery** — temperature, humidity, pressure appear automatically
- **NVS Storage** — credentials saved in flash, survive reboots
- **Smart MQTT Watchdog** — Wi-Fi-aware reconnection logic:
  - Wi-Fi DOWN + MQTT down → reboot after 5 min
  - Wi-Fi UP + MQTT down → reboot after 10 min
- **Smart Publish** — sends data only on significant change (dT > 0.1°C, dH > 0.1%)
- **LWT (Last Will)** — Home Assistant detects offline status
- **Factory Reset** — hold BOOT button within 3 sec after power on
- **Wi-Fi Power Save OFF** — maximum connection stability
- **Random Boot Delay** — avoids router collision on rapid reboots

## Sensor Ranges (BME280)

| Parameter   | Range           | Accuracy        |
|-------------|-----------------|-----------------|
| Temperature | −40 … +85 °C   | ±1.0 °C         |
| Humidity    | 0 … 100 % RH   | ±3 % RH         |
| Pressure    | 300 … 1100 hPa | ±1.0 hPa        |

## Build

Requires **ESP-IDF v5.4+** on Windows.

```bat
cd esp-idf
build.bat
```

Flash and monitor:
```bat
build.bat        :: builds, flashes to COM6
monitor.bat      :: serial monitor COM6
```

## Project Structure

```
├── wiring.txt                  # Wiring diagram
└── esp-idf/
    ├── CMakeLists.txt
    ├── build.bat               # Build & flash script
    ├── monitor.bat             # Serial monitor
    ├── sdkconfig.defaults      # ESP-IDF config
    └── main/
        ├── main.c              # App entry, sensor loop, watchdog
        ├── wifi.c / wifi.h     # Wi-Fi STA with retry & reconnect
        ├── mqtt.c / mqtt.h     # MQTT client, HA discovery, LWT
        ├── captive_portal.c/h  # SoftAP + HTTP + DNS for setup
        ├── nvs_config.c / .h   # NVS read/write for credentials
        ├── config.h            # Device name, intervals
        └── bme280/             # BME280 I2C driver
```

## First Setup

1. Flash firmware via USB
2. Connect to Wi-Fi AP `SmartIOT-Setup`
3. Open captive portal → enter Wi-Fi SSID, password, MQTT broker, user, password
4. Save → ESP reboots → connects to Wi-Fi → connects to MQTT → sensors appear in HA

## License

MIT
