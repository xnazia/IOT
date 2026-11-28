# ESP32 Wi-Fi/MQTT companion (optional)

This is a **separate, uncompiled experimental integration copy** of the working `firmware/esp32-node/esp32-node.ino`. The original remains untouched. All PIR/US-100 detection constants, schema v2 JSON, LittleFS queue, original Serial commands and Serial LIVE output remain in this sketch. Network communication is in a FreeRTOS task pinned to core 0 on the **classic dual-core ESP32 Dev Module**, leaving the Arduino sensor loop on core 1.

## Prepare

1. Install ESP32 Arduino board package and **MQTT by Joel Gaehwiler / 256dpi** in Arduino IDE Library Manager (`MQTT.h`).
2. Select **ESP32 Dev Module**, matching USB port and a partition scheme **with LittleFS space**.
3. Edit `WIFI_SSID`, `WIFI_PASSWORD`, `MQTT_HOST`, `MQTT_USERNAME`, `MQTT_PASSWORD` near the top. `MQTT_HOST=172.20.10.11` is only the Pi's last confirmed DHCP address.
4. Ensure the Pi Mosquitto broker, MQTT credentials, Python receiver and `elephant/node-01/ack` are working first.
5. Back up any existing important flash events before changing firmware/partitions; this sketch uses the same `/pending.ndjson` path, but partition changes can erase data.
6. Upload and observe Serial Monitor at **115200**. `SHOW`, `STATUS`, `MONITOR ON`, `MONITOR OFF`, `DISTANCE`, `HELP`, `INITFS` remain supported.

MQTT topics: `elephant/node-01/events` (schema v2 JSON QoS1), `elephant/node-01/ack` (plain event ID QoS1 after SQLite commit), `elephant/node-01/telemetry` (periodic heartbeat), `elephant/node-01/status` (retained online/offline).

**Limitations:** Not compiled or hardware-tested here. FreeRTOS task separation reduces, but does not guarantee elimination of, sensing jitter due to shared Wi-Fi system activity and flash writes. The 64 KB offline queue can still fill; events that exceed the limit are explicitly reported as not saved. Abrupt power failures can replay already acknowledged records; SQLite deduplicates by event ID. No species identification or field-ready animal deterrence is claimed. Only test on a private bench LAN.
