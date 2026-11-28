
# Project Structure


Below is the complete project structure:

``` bash
elephant-detection/
├── frontend/
│   ├── index.html
│   ├── events.html
│   ├── nodes.html
│   ├── css/
│   │   ├── styles.css
│   │   └── dashboard.css
│   ├── js/
│   │   ├── config.js
│   │   ├── api.js
│   │   ├── main.js
│   │   ├── dashboard.js
│   │   ├── events.js
│   │   ├── nodes.js
│   │   └── ui.js
│   └── assets/
│
├── backend/
│   ├── requirements.txt
│   ├── app/
│   │   ├── main.py
│   │   ├── api/
│   │   ├── core/
│   │   ├── schemas/
│   │   ├── services/
│   │   └── db/
│   ├── migrations/
│   └── tests/
│
├── firmware/
├── gateway/
├── shared/
├── hardware/
├── tests/
├── docs/
└── structure.md
```

## Technology Choice

* **Frontend** - HTML, CSS, JavaScript:	*Responsible for* Dashboard, alerts, event history, sensor status
* **Backend** - Python + FastAPI: *Responsible for* REST API, MQTT ingestion, event processing
* **Database** - SQLite: *Responsible for*Store intrusion events and sensor status
* **Communication** - MQTT / Mosquitto: *Responsible for* ESP32-to-gateway messages
* **Automation** -	Node-RED: *Responsible for*	Alert handling and optional SMS
* **Hardware** - ESP32 + Raspberry Pi: *Responsible for* Sensor monitoring and local processing










