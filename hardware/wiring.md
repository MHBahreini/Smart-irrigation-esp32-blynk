# Smart Irrigation Controller — ESP32 + Blynk (Final1)

4-zone smart garden irrigation controller built on **ESP32** with **Blynk** remote control, a local RTL web interface, automatic and manual (`0–4095`) soil ADC calibration, smart main-valve handling, NVS state recovery, task watchdog (`esp_task_wdt`), and multi-stage thermal protection.

## Key Features

- **4-Zone Monitoring & Control:** Analog soil moisture sensors on `GPIO34`, `GPIO35`, `GPIO32`, `GPIO33` with 10-sample averaging and progress bars.
- **Local Web UI:** Live zone moisture, ESP32 temperature, Auto/Manual toggle, main valve control, per-zone max duration (`1–300 min`), `NEXT`, `CONTINUE` after alarm, and automatic/manual calibration.
- **Blynk Integration:** Virtual pins `V1–V23` including `V20` send toggle, `V22` temperature telemetry, `V15` independent `NEXT`, and `V23` alarm `CONTINUE`.
- **Main Valve Logic:** Opens a closed master valve on watering start and closes it after completion; leaves it open if already open beforehand.
- **Persistence & Recovery:** Periodically saves watering state, active zone, valve states, alarms, and elapsed time to NVS (`Preferences`), plus Wi-Fi/Blynk auto-reconnect and `WIFI_PS_NONE`.
- **Thermal Protection:** Logs warnings at `70°C`, disables Wi-Fi/Blynk at `80°C`, enters `300 s` deep sleep at `90°C`, and recovers around `65°C`.
## Planned Hardware Revisions

- **ADC Input Protection (`GPIO34`, `GPIO35`, `GPIO32`, `GPIO33`):** Place one series resistor (`< 100Ω`, e.g., `47Ω–68Ω`) on each sensor line ahead of dual Schottky clamping diodes (to `3.3V` and `GND`) to limit inrush current and clamp environmental transients. Re-run dry/wet calibration after assembly.
- **Wireless Master Valve (`ESP8266` + `ESP-NOW`):** Relocate master valve control from local `GPIO15` to a remote **ESP8266** node communicating over **ESP-NOW**.

## Pinout Summary

| Function | ESP32 Pin | Notes |
| :--- | :--- | :--- |
| Soil Sensors 1–4 | `GPIO34`, `GPIO35`, `GPIO32`, `GPIO33` | Analog soil moisture inputs |
| Zone Relays 1–4 | `GPIO25`, `GPIO26`, `GPIO27`, `GPIO14` | Active LOW (`LOW` = ON) |
| Main Valve | `GPIO15` | Active HIGH (`HIGH` = OPEN) |

## Security Note Before Publishing

Replace `BLYNK_AUTH_TOKEN`, `STA_SSID`, `STA_PASSWORD`, and `AP_PASSWORD` with placeholders or a local secrets setup before pushing to a public repository.
