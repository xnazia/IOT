
# Raspberry Pi ↔ ESP32 Implementation Guide

## 101: Understanding what we are building

Imagine our elephant-detection system installed along the boundary of a farm in `location X`.

An ESP32 is stationed near the fence, connected to a PIR motion sensor and a US-100 ultrasonic distance sensor. Its job is to continuously monitor movement and proximity.

Some distance away, inside the farm's monitoring station, we have a Raspberry Pi Zero W.

The Raspberry Pi does not need to measure the distance itself. Instead, it receives information from the ESP32, processes it, and makes the information available for monitoring.

Our goal is to establish reliable communication between these two devices without connecting them directly using wires.


We will use Wi-Fi and MQTT, keeping communication within the local network so the system can operate without an internet connection.

<div align="center">
  <img
    src="docs/img/raspberry_pi_esp32_implementation_guide.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="Raspberry Pi ↔ ESP32 Implementation Guide"
  />

  <p><strong>Raspberry Pi ↔ ESP32 Implementation Guide</strong></p>
</div>

## System Components and Responsibilities

| Component | Responsibility |
| --- | --- |
| Wi-Fi/ hotspot | Provides the local network connecting both devices |
| MQTT broker (Mosquitto) | Transfers messages between the ESP32 and the gateway |
| Raspberry Pi Zero W | Receives messages and acts as our local IoT gateway |
| Node-RED | Processes events and connects them to the dashboard |
| SQLite | Stores event history locally |


**Important**: 

The Raspberry Pi and ESP32 do not need to be connected with electrical wires. Each device has its own power supply, and they communicate over Wi-Fi.
