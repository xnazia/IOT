# ESP32 Sentinel Node — PIR + US-100 + Event Queue

**Stage:** standalone sensor node. **No ML, no Wi-Fi, no MQTT, no gateway integration yet.**

## 1. Purpose

The ESP32:
1. Reads a PIR motion sensor.
2. Measures proximity with a **US-100** ultrasonic sensor.
3. Records `node_started`, PIR changes, and intrusion changes as newline-delimited JSON in ESP32 flash (`/pending.ndjson`).
5. Keeps queued events after power cycles (subject to normal flash/filesystem limitations) until later gateway code explicitly acknowledges and removes them.

A PIR + ultrasonic reading **cannot identify an elephant**. The current prototype detects a generic potential intrusion. The initial **50 cm threshold is for tabletop testing only**, not perimeter protection.

## 2. Hardware and wiring

**Assumption:** a conventional ESP32 Dev Module, US-100 with TRIG/TX and ECHO/RX pins, a PIR motion sensor, 330 Ω resistor, USB data cable, jumper wires, breadboard.


#### ESP32 Component Wiring Connections

| Component Pin | Connect To | Notes |
| --- | --- | --- |
| PIR `OUT` / `AL` | GPIO 27 | Signal must not exceed 3.3 V |
| PIR `GND` / `−` | GND | Share common ground |
| PIR `VCC` / `+` | PIR's supported supply (often ESP32 `5V/VIN` on USB-powered board) | Check exact PIR model first |
| US-100 `VCC` | `3V3` | Keeps US-100 Echo at 3.3 V |
| US-100 `TRIG/TX` | GPIO 13 | Remove jumper on the back (pulse mode) |
| US-100 `ECHO/RX` | GPIO 14 | Direct connection safe when genuine US-100 is powered from 3.3 V |
| US-100 `GND` | GND | Either of the ESP32 GND pins |


#### Important Electrical Safety Requirements

| Parameter | Requirement |
| --- | --- |
| ESP32 GPIO logic | 3.3 V |
| Maximum GPIO signal voltage | 3.3 V |
| PIR supply voltage | Must match the exact sensor model |
| US-100 supply | 3.3 V |
| US-100 Echo output | Compatible with 3.3 V GPIO when powered as specified |
| Ground connections | All components must share common GND |

Critical warning: Never connect a 5 V output directly to an ESP32 GPIO pin. Verify sensor voltage specifications before powering or reconnecting components.

**Do not swap in a generic HC-SR04 without altering wiring.** 

A common 5V HC-SR04 sends a 5V echo and needs a logic-level divider for ESP32 GPIO. Confirm the ultrasonic board's actual markings; the attached reference shows **US-100**. Check and repair any PIR wiring that has come loose before applying power.

Disconnect USB before rewiring. Keep all grounds common and do not connect 5V outputs directly to ESP32 pins.

## 3. Install Arduino support

1. Install Arduino IDE 2.x if needed.
2. In Arduino IDE settings, add the stable ESP32 Boards Manager URL:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. Open **Boards Manager**, install **esp32 by Espressif Systems**.
4. Open `firmware/sentinel-node/sentinel-node.ino` in Arduino IDE.
5. Select the exact ESP32 board; for a generic classic ESP32 development board use **ESP32 Dev Module**.
6. Under **Tools > Partition Scheme**, choose an option with a SPIFFS/LittleFS-compatible data partition (typical ESP32 4MB default scheme does). Do not use a scheme with **No OTA / no filesystem**.
7. Plug in the ESP32 with a **data** USB cable, choose its serial port, then **Verify** and **Upload**.

There are **no third-party Arduino libraries** for this sketch: `Arduino`, `LittleFS`, and `esp_system` are part of the ESP32 board package.

## 4. First boot: initialize the event storage once

1. Open **Serial Monitor** at **115200 baud**, with line ending **Newline**.
2. If the sketch says `Event queue mounted`, proceed. **Do not** type `INITFS`.
3. If a **brand-new, empty** board says `Flash not mounted`, type `INITFS` and click **Send**. This formats the filesystem and **erases any previous event data**. Only do this after confirming no stored data needs recovery.
4. Expect `Flash event queue ready` and a JSON `node_started` event.
5. Allow the PIR **60 seconds** to stabilize following boot. Other sensors still operate after warm-up.

Flash initialization is **not automatic**: the firmware never reformats a failed mount silently, because that would risk deleting unsent events.

## 5. Test the node step by step

1. **Idle test:** Keep the sensor area clear; type `STATUS`. Output shows `intrusion=NO`.
2. **PIR only:** Move beyond the ultrasonic 50 cm bench range but within PIR detection. Expect a `pir_motion_started` JSON event;
3. **PIR + near distance:** With PIR activated, place a suitable object approximately **20–40 cm** in front of the US-100. After **two valid consecutive** readings, `intrusion_started` JSON event appears.
4. **Clear event:** Remove the object and cease motion. After roughly **1.5 seconds** without a confirmed near reading. and `intrusion_cleared` appears. When PIR goes LOW, `pir_motion_ended` is also recorded.
5. **Inspect events:** Type `SHOW`. The firmware prints `BEGIN_PENDING`, one JSON object per line, then `END_PENDING`.
6. **Restart:** Press the ESP32 `EN/RESET` button or unplug/replug USB. Once booted, type `SHOW` again. **Older events should still be listed**, followed by a new `node_started` event if filesystem mounting succeeded.

**Useful Serial Monitor commands:**

| Command | Behavior |
| --- | --- |
| `HELP` | Shows commands |
| `STATUS` | Shows live PIR state, last distance, intrusion, storage, queue size |
| `SHOW` | Prints every pending JSON event, without deleting it |
| `INITFS` | Formats **only if filesystem is not mounted**; destructive |

The firmware does not delete or acknowledge any events yet. `SHOW` means **view**, not **sent**.

## 6. Expected event

```json
{"schema_version":1,"event_id":"sentinel-01-8ad19c42ec628b9a-3","node_id":"sentinel-01","boot_id":"8ad19c42ec628b9a","sequence":3,"event_type":"intrusion_started","uptime_ms":87512,"pir_motion":true,"distance_cm":38.6,"distance_valid":true,"intrusion":true}
```

`event_id` is the intended **deduplication key** (`node_id + boot_id + sequence`). `uptime_ms` is only **milliseconds since startup**. The ESP32 has **no valid UTC clock** at this stage; future gateway code must add a timestamp such as `received_at_utc` without pretending `uptime_ms` is a wall-clock time.

`distance_cm: null` and `distance_valid: false` mean **no usable echo**, not necessarily a defective sensor.

Event types:
- `node_started`
- `pir_motion_started`
- `pir_motion_ended`
- `intrusion_started`
- `intrusion_cleared`

Event schema: `shared/schemas/sentinel-event.schema.json`. Example message: `shared/schemas/sentinel-event.example.json`.

## 7. Preparing for the Raspberry Pi gateway

Later, the ESP32 sender will:
1. Connect to the local gateway network.
2. Read **unsent lines** from `/pending.ndjson`.
3. Publish each JSON object, e.g. as MQTT payload to `elephant/nodes/sentinel-01/events`.
4. Wait for the gateway to acknowledge receipt by `event_id`.
5. Remove **only acknowledged events** from persistent storage (use a safe queue-compaction method).
6. Retry unacknowledged events when local network access returns. The gateway deduplicates by `event_id`.

**None of these networking or ACK actions are implemented yet.** Current readiness means the queue, IDs, and event format are in place, **not that the node is transmitting**.

The queue has a **64 KiB software cap** in this test firmware. If it fills, the node prints `ERROR: pending event queue full` and preserves old events; new events are **not saved**. For a real deployment, add queue-pressure monitoring, a tested acknowledgement process, and controlled retention. Flash is not unlimited and local event storage alone is not a guarantee against all power failures.

## 8. Troubleshooting

| Symptom | Check |
| --- | --- |
| No serial port | USB **data** cable, board USB driver, port selected, avoid USB hubs |
| Upload stuck at `Connecting...` | Correct board/port; for some boards hold **BOOT** while upload starts |
| `Flash not mounted` | Check partition scheme; on genuinely new/empty flash use `INITFS` only when safe to erase |
| No PIR events | Wait 60 seconds; correct OUT/AL to GPIO27, power/GND, sensor orientation and sensitivity |
| `distance=NO_ECHO` | Remove US-100 back jumper, check 3.3V, TRIG GPIO13, ECHO GPIO14, distance and aim |
| Events missing after reset | Check LittleFS mount, avoid changing flash partition/erasing all flash, inspect errors while saving |
| Too many events | Events are only on state transitions, not every sensor measurement; check unstable PIR wiring |

## 9. Limitations / next implementation

- Not elephant-specific: classifies *potential near intrusion*, not species.
- A 50 cm US-100 trigger is **bench-only**; adjust after safe field measurement and testing. US-100 typically senses only a few metres, not a farm-scale early-warning distance.
- One ultrasonic sensor, as scoped here. The previous design with **two** ultrasonics and piezo is **not included in this build**.
- No Wi-Fi, MQTT, Node-RED, SQLite, SMS, or dashboard logic has been implemented yet.
- Event queue is append-only and bounded until a future ACK-aware sender is implemented.
