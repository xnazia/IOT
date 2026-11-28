# ESP32 Node: Sensor Detection and Event Collection

## Placement in monorepo

```text
elephant-detection/
├── firmware/
│   └── esp32-node/
│       ├── esp32-node.ino  # ESP32 firmware
│       └── README.md          # wiring, installation, testing
├── shared/
│   └── schemas/
│       ├── esp32-event.schema.json
│       └── esp32-event.example.json
└── docs/
    └── esp32-node-events.md
```


## Sensor → decision → local event

1. Power ESP32 from USB and allow PIR to stabilize for about 60 seconds.
2. Sample PIR and Ultra Sonic-100 every 250 ms.
3. If PIR state changes, save `pir_motion_started` / `pir_motion_ended`.
4. If PIR = HIGH **and** a valid ultrasonic reading is within **200 cm for 2 consecutive samples**, mark a *possible intrusion*.
5. Turn on a simple LED and save `intrusion_started`.
6. If the near-intrusion condition is missing for at least 1.5 seconds, switch the LED off and save `intrusion_cleared`.
7. Store each event as one JSON line in LittleFS `/pending.ndjson`. The serial `SHOW` command displays the queue. A reboot must not silently clear it.

## Sensor and wiring notes

#### 1. PIR Motion Sensor – ESP32 Wiring Connections

| PIR Sensor Pin | ESP32 Connection | Description / Requirement |
| --- | --- | --- |
| `OUT / AL` | GPIO27 | Signal output; voltage must not exceed 3.3V |
| `GND / −` | GND | Ground connection; share common ground with ESP32 |
| `VCC / +` | Supported power supply | Use the PIR sensor's specified supply voltage (often ESP32 5V/VIN when USB-powered) |

| PIR pin | ESP32 |
|---|---|
| `+` | `5V / VIN` |
| `-` | `GND` |
| `AL` | `GPIO 27` |

Important safety notes:

- Verify the exact PIR model's operating voltage before connecting VCC.
- Ensure the PIR output signal never exceeds 3.3V.
- Repair and inspect any damaged or detached wires before reconnecting.
- Confirm common GND between the PIR sensor and ESP32.

#### 2. Ultra Sonic-100 Ultrasonic Sensor Connections

| US-100 Pin | ESP32 Connection | Description |
| --- | --- | --- |
| `VCC` | 3V3 | Power supply |
| `TRIG/TX` | GPIO13 | Trigger signal |
| `ECHO/RX` | GPIO14 | Echo signal |
| `GND` | GND | Common ground |

Important notes:

- Remove the sensor's rear jumper before connecting.
- Ensure all connections are secure.

#### 3. ESP32 GPIO Voltage and Safety Requirements

| Parameter | Requirement |
| --- | --- |
| ESP32 GPIO logic voltage | 3.3V |
| Sensor output voltage | Must be compatible with 3.3V GPIO |
| 5V HC-SR04 | Do not connect its ECHO pin directly to ESP32 GPIO |
| PIR output voltage | Verify compatibility with ESP32 GPIO |
| Common ground | Required for connected components |

**Critical warning**: 

ESP32 GPIO pins use 3.3V logic. Never apply a 5V signal directly to an ESP32 GPIO pin. A suitable voltage-level conversion circuit is required when interfacing with a 5V HC-SR04.

## Event queue design

* `node_id`: configurable identifier. 
* `boot_id`: generated when device boots. 
* `sequence`: increments for each event during boot. 
* `event_id`: combine all three so a gateway can ignore duplicates.

`uptime_ms` counts milliseconds since current ESP32 boot. **No actual UTC timestamp** is known, so the gateway will add a UTC receive time when it later processes an event.

Events are *pending*, not transmitted. LittleFS is mounted without auto-formatting. On **brand-new empty filesystem only**, enter `INITFS` in Serial Monitor to initialize (destructive). Max pending log size for this prototype is **64 KiB**. A full queue causes a clear error, without deleting existing pending events.

<div align="center">
  <img
    src="img/esp32_complete_setup.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="ESP32 Complete Setup"
  />

  <p><strong>Complete ESP32 Node Setup</strong></p>
</div>


<div align="center">
  <img
    src="img/esp32_setup_visual_backside.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="ESP32 Setup Visual Backside"
  />

  <p><strong>ESP32 Setup Visual Backside</strong></p>
</div>


## Evidence to capture for your project report

- Photo showing ESP32, PIR, US-100 and LED wiring.
- Serial Monitor output for idle state, PIR event, nearby-object event.
- LED ON when both sensors agree; LED OFF after clear.
- `SHOW` output containing JSON event lines.
- Reboot and another `SHOW` output proving the prior events persist.

<div align="center">
  <img
    src="img/esp32_node_schema_data_output.png"
    height="500"
    style="width: auto; object-fit: contain;"
    alt="ESP32 Node Data or Schema Output/Results"
  />

  <p><strong>ESP32 Node Data or Schema Output/Results</strong></p>
</div>

## Hand-off to gateway phase

The next module should read pending JSON events, transmit using local Wi-Fi + MQTT (or agreed transport), receive acknowledgements carrying `event_id`, and remove only acknowledged events. The Raspberry Pi will then write the received events to SQLite and expose them to the dashboard. **No send/ACK logic is included in this firmware.**
