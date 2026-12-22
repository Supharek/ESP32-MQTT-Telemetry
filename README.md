# ESP32 MQTT Telemetry — IoT Practice Lab

**Pre-competition IoT practice setup · ESP32, C++ (Arduino), Wi-Fi, MQTT (`PubSubClient`)**

This practice lab was built separately from the TESA Top Gun Rally competition firmware to test sending ESP32 capacitive touch readings (`touchRead(GPIO 32)`) as JSON payloads over MQTT to a Raspberry Pi 5 broker (the broker itself was set up separately for lab practice).

## Data Flow & Network Troubleshooting

```text
ESP32 Touch Sensor (GPIO 32) → JSON Payload → MQTT over Wi-Fi → Raspberry Pi 5 Broker
```

- Built and tested the ESP32 client firmware (`firmware/esp32_mqtt_telemetry.ino`) with NTP/HTTPS time sync fallback and MQTT reconnect diagnostics.
- Investigated why telemetry packets failed to reach the broker on campus Wi-Fi (`KMITL-WiFi`), separating weak radio signal (**RSSI**) issues from **captive-portal authentication** blocking outbound/local traffic.
- *Calibration note:* Values sent in this practice firmware represent uncalibrated baseline delta readings for telemetry testing, not laboratory-calibrated coffee moisture percentages.

[← Back to Profile](https://github.com/Supharek)
