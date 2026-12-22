# IoT Practice Lab

**Sensor telemetry · ESP32, Wi-Fi, MQTT, Raspberry Pi 5**

I built this practice setup separately from the TESA competition firmware. The question was how to tell where a sensor message stopped on its way to the broker.

## Data path

```text
ESP32 moisture reading → JSON payload → MQTT over Wi-Fi → Raspberry Pi 5 broker
```

I used PubSubClient on the ESP32 to publish moisture readings. When messages failed on campus Wi-Fi, I investigated two different network conditions.

| Check | What it tells me |
| --- | --- |
| Wi-Fi signal strength (RSSI) | Whether the radio signal at the ESP32 is weak. |
| Campus sign-in page (captive portal) | Whether the network requires a browser sign-in before allowing traffic. |

## What I learned

A strong Wi-Fi signal alone cannot confirm that a message reached the broker. For the next test, I would log the connection state and MQTT return code alongside RSSI, then compare the results with a subscriber on the Raspberry Pi.

[← All projects](https://github.com/Supharek#selected-projects)
