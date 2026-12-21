# Bill of Materials (BOM) — Smart Irrigation Controller

| Item | Qty | Specification / Role | Notes |
| :--- | :---: | :--- | :--- |
| Microcontroller | 1 | ESP32-WROOM-32 Dev Module | Wi-Fi STA/AP, Blynk v2.x, local RTL Web UI, NVS recovery |
| Relay Modules | 2 | Dual-channel relay module (Active LOW) | Drives 4 zone valves (`GPIO25`, `GPIO26`, `GPIO27`, `GPIO14`) |
| Soil Moisture Sensors | 4 | Capacitive soil moisture sensors | Analog inputs on `GPIO34`, `GPIO35`, `GPIO32`, `GPIO33` |
| Zone Solenoid Valves | 4 | 220V AC, 1/2" solenoid valves | Controlled via the 4 zone relays |
| Manual Bypass Valves | 4 | 1/2" manual ball/gate valves | Installed in parallel with each zone valve for emergency override |
| Power Supply | 1 | 220V AC to 5V DC, 1.5A module | Main DC rail for MCU, sensors, and relay logic |
| Master Valve Node *(Planned)* | 1 | ESP8266 + relay/driver (via ESP-NOW) | Deferred to future release; firmware currently reserves `GPIO15` (Active HIGH) |
| Series Current-Limiting Resistors *(Planned)* | 4 | `< 100Ω` resistor (e.g., `47Ω–68Ω`, 1 per ADC channel) | Placed in series before the Schottky clamp diodes to limit inrush/transient current |

## Installation & Safety Notes

- **220V AC Safety:** Keep AC switching circuits isolated from low-voltage sensor/ADC wiring and use snubber/RC or varistor protection on inductive valve coils where needed.
- **Common Ground:** Maintain a shared reference `GND` on the low-voltage side (`ESP32`, sensors, relay logic).
- **Emergency Bypasses:** Label each parallel `1/2"` manual valve so manual operation is clear during maintenance or winter shutdown.
- **Power Budget:** Verify peak 5V load (ESP32 with `WIFI_PS_NONE` + active relay coils) stays within the `1.5A` supply rating.
````[cite: 2]
