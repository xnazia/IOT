

# The Complete Implementation Guide 101

```
elephant-detection/
│
├── firmware/
│   └── esp32/
│       ├── src/
│       │   └── main.cpp             # PIR + US-100 + MQTT
│       ├── include/
│       ├── lib/
│       └── platformio.ini
│
├── gateway/
│   ├── implementation_guide.md
│   ├── config/
│   │   └── mosquitto.conf          # MQTT broker configuration
│   ├── src/
│   │   └── gateway_logger.py       # MQTT → SQLite
│   ├── services/
│   │   └── elephant-gateway.service
│   ├── node-red/
│   │   └── flows.json
│   ├── scripts/
│   │   └── setup.sh
│   ├── data/
│   │   └── .gitkeep               # SQLite database (not committed)
│   └── requirements.txt
│
├── frontend/
│   ├── index.html
│   ├── css/
│   └── js/
│
├── backend/
│   └── src/                       # API for dashboard
│
├── docs/
│   ├── architecture.md
│   └── raspberry-pi-esp32-setup.md
│
├── .gitignore
└── README.md
```

This gives the chronological setup plan.

# 🚨 PLEASE DO NOT TOUCH ANYTHING IN STEP 1 🚨
# 🚨 EVERYTHING HAS BEEN CONFIGURED GO STRAIGHT TO `STEP: 2:` 🚨

## STEP 1. Once Logged into the Raspberry PI Zero W
## READ-ONLY ACCESS 

Inspect the Pi:

```bash 
hostname 
hostname -I
ip -4 addr show wlan0
cat /etc/os-release
```


<div align="center">
  <img
    src="img/verification_step_101.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="verification_step_101r"
  />

  <!-- <p><strong>Instruction From Lecturer</strong></p> -->
</div>


| Command | Output / Result | Brief Explanation |
| --- | --- | --- |
| `hostname` | `raspberrypizerow7` | Displays the Raspberry Pi's network hostname. |
| `hostname -I` | `172.20.10.11` | Displays the IP address assigned to the Raspberry Pi. |
| `ip -4 addr show wlan0` | `172.20.10.11/28` | Displays the IPv4 address and network configuration of the Wi-Fi interface (`wlan0`). |
| `cat /etc/os-release` | `Raspbian GNU/Linux 13 (Trixie)` | Displays the installed operating system and its version. |


## 2. Install and configure Mosquitto on the Pi
```bash
sudo apt update
sudo apt install -y mosquitto mosquitto-clients
sudo systemctl status mosquitto
```

```bash 
sudo systemctl stop mosquitto
```

## Configure the Mosquitto Broker on RPI – Provide authenticated access:
Create a separate MQTT user/password (not the Pi SSH login):

Set up the Mosquitto Broker – Create a password file (set a passwd for mqtt_user)
```shell
sudo mosquitto_passwd -c /etc/mosquitto/passwd mqtt_user
sudo chown root:mosquitto /etc/mosquitto/passwd
sudo chmod 640 /etc/mosquitto/passwd
sudo nano /etc/mosquitto/conf.d/default.conf
```

```bash 
# Listen on MQTT port
listener 1883

# Enable password authentication
allow_anonymous false
password_file /etc/mosquitto/passwd
```


<div align="center">
  <img
    src="img/default_conf.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="verification_default.conf"
  />

  <!-- <p><strong>Instruction From Lecturer</strong></p> -->
</div>


Then:
```bash 
sudo systemctl restart mosquitto
sudo systemctl status mosquitto.service
```


## STEP 2: Test broker credentials (two SSH terminals on Pi)
## BEGIN HERE

Open two separate ssh terminals on Pi

Then execute the command:

```shell
read -rsp 'MQTT user password: ' MQTT_PASS; echo
```

- The command is executed separately in both terminals, before running the MQTT command.

- It prompts you to enter the password which is `mqtt_pass` without displaying it and stores it in the shell variable MQTT_PASS.


**Terminal A - Subscriber**

First execute:
```bash 
mosquitto_sub -h 127.0.0.1 -p 1883 -u mqtt_user -P "$MQTT_PASS" -t 'elephant/#' -v
```

The subscriber waits for messages.

**Terminal B - Publisher**

Again, first execute:
```bash 
read -rsp 'MQTT user password: ' MQTT_PASS; echo
```

Enter the same MQTT password `mqtt_pass` and press Enter.

Then execute:
```shell 
mosquitto_pub -h 127.0.0.1 -p 1883 -u mqtt_user -P "$MQTT_PASS" -t elephant/test -m 'Pi broker ready'
```

Expected result

Terminal A should display:
<div align="center">
  <img
    src="img/test_broker_credentials.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="test_broker_credentials"
  />

  <p><strong>Test broker credentials</strong></p>
</div>


## STEP 3: Quick Start 

This provides getting started immediately with the elephant-detection 

**Start (normal use)**
1. Power the Pi. Wait for boot and ensure Pi + ESP32 join the same network preferably the hotspot setup.

2.  SSH from your laptop:
```bash 
ssh iotlabpi7@raspberrypizerow7.local
```

Then:

- Enter the password `@iotlabRPI7`

3. Check (Mosquitto and gateway if they are active):

Run the below commands chronologically:
```shell
hostname -I && iwgetid -r
systemctl is-active mosquitto elephant-gateway
systemctl is-enabled mosquitto elephant-gateway
sudo ss -ltnp | grep ':1883'
```
If all is `active` and `enabled` skip `step 4`


4. If services are not active, only then:
```bash 
sudo systemctl start mosquitto
sudo systemctl start elephant-gateway
```

5. Watch events:
```bash 
sudo journalctl -fu elephant-gateway
# Ctrl+C quits only the viewer
```

6. Inspect saved events:
```bash
sqlite3 -header -column ~/elephant-gateway/data/events.sqlite3 \
  'SELECT received_at_utc,event_type,node_id,distance_cm,event_id FROM events ORDER BY id DESC LIMIT 10;'
```

7. ## Safe shutdown
```bash 
sudo shutdown -h now
```

### Locations and credentials inside 

1. **The Pi** 

Ensure you are inside the Raspberry Pi

* Source code: `~/elephant-gateway/src/gateway_logger.py`
* SQLite: `~/elephant-gateway/data/events.sqlite3`
* Lecturer's one-listener Mosquitto config: `/etc/mosquitto/conf.d/default.conf`

2. **ESP32** 

Ensure you are on your laptop

* ESP32 sketch: `firmware/esp32-node-mqtt/esp32-node-mqtt.ino (on laptop)`
* MQTT username: `mqtt_user; the MQTT password is `mqtt_pass`.`

#### ESP32 Dev Board

#### ESP32 Dev Board Configurations in Arduino IDE:

```bash
Tools => Board => "ESP32 Dev Module"
```

```bash
Port => "/dev/ttyUSB0"
```

```bash
Serial Monitor => /dev/ttyUSB0 => "115200 baud"
```

```bash
Upload Speed => "921600"
```

```bash
Programmer => "AVRISP mkll"
```

```bash
Flash Mode => "QIO"
```

```bash
Flash Frequency => "80MHz"
```

```bash
Flash Size => "4MB"
```

```bash
PSRAM => "Disabled"
```

```bash
Partition Scheme => "Default"
```

```bash
Core Debug Level => "None"
```
## Documentation / References:
1. [Espressif ESP32-DevKitC](https://www.play-zone.ch/de/espressif-esp32-devkitc.html)
2. [ESP32-DevKitC Overview](https://www.espressif.com/en/products/hardware/esp32-devkitc/overview)
3. [ESP32-DevKitC Resources](https://www.espressif.com/en/products/hardware/esp32-devkitc/resources)
4. [ESP32-DevKitC Programming Guide](https://docs.espressif.com/projects/esp-idf/en/latest/)


















