# ELEPHANTDETECTION — frontend

HTML, CSS, and vanilla JavaScript dashboard. **Live data comes from the Python Raspberry Pi gateway, not Node-RED.** See [`../docs/01-gateway-to-dashboard-live.md`](../docs/01-gateway-to-dashboard-live.md) for full ESP32 → MQTT → SQLite → WebSocket setup.

## 1. Fastest way: view on the Raspberry Pi

After installing and starting `gateway/src/dashboard_api.py` as described in the guide, open:

```text
http://<current-Pi-IP>:8765/
```

The Python service serves the frontend, HTTP API and WebSocket **on one origin**. There is **no need to install Node.js or Docker on the Pi**. On a previously configured browser, use **Settings → Connection → Gateway API** and leave API base URL empty. The first-time default is live mode; Sample preview is available in Settings.

## 2. Laptop development: macOS, Windows, Linux

Install Node.js **18+** from https://nodejs.org/en/download (npm is bundled). Extract the ZIP and open a terminal in `frontend/`:

```bash
node --version
npm run dev
```

Open http://localhost:4173. **No `npm install` is required**; the dev server uses only standard Node.js modules. For the dev server to read the Pi, open **Settings → Connection → Gateway API**, enter `http://<Pi-IP>:8765`, click **Test connection**, then **Save**. The Python API allows `http://localhost:4173` and `http://127.0.0.1:4173` as development origins by default. The Pi must bind its API to an accessible trusted LAN interface; the laptop must be able to reach it.

For a preview without a Pi, select **Sample preview** under Settings. Sample readings are never represented as real readings.

## 3. Docker (optional, not needed on the Pi)

Docker is an isolated container runtime. Install Docker Desktop (Mac/Windows) or Docker Engine + Compose plugin (Linux) from https://docs.docker.com/get-docker/.

```bash
cd frontend
docker compose up -d --build
# Open http://localhost:8080
docker compose down
```

The included nginx configuration proxies `/api/` and `/api/ws` to the **Python gateway on the same Docker host** at `host.docker.internal:8765` (not Node-RED). This requires the gateway to listen on an interface reachable from Docker, and the gateway API must be protected from untrusted networks. Change `frontend/deploy/nginx.conf` if the gateway runs on another computer. Docker is only a packaging option, not required for the recommended deployment.

## 4. Real data schema and behavior

- `GET /api/dashboard` returns `gateway`, `nodes[]`, `events[]`, `metrics`, and `activity`.
- `GET /api/ws` upgrades to WebSocket. Frames are JSON: `{ "type": "dashboard", "data": { ...the same dashboard object... } }`.
- `POST /api/events/<event_id>/ack` saves a **human review** acknowledgement for an intrusion alert, not a command to the ESP32.
- When streaming closes, the browser reconnects and continues to poll HTTP at its configured refresh interval.
- Battery, RSSI and GPS are **unknown** unless the deployed firmware actually provides them; the UI does not fabricate values. In Settings → Map, manual node positions may be entered.
- The **100 newest events** are shown in the event feed; all event records remain in SQLite. Motion count and open-alert total are calculated across the database.
- Browser and map information are separate from the sensor stream. Leaflet's public CDN and OSM tiles need internet until self-hosted; field alerts and event data do not.

## 5. Tests and troubleshooting

```bash
cd frontend
npm test
```

| Problem | Fix |
|---|---|
| `node` not found | Install Node.js 18+; reopen terminal. |
| Live mode says Connection lost | Check `http://<Pi-IP>:8765/api/dashboard` and the Pi API service. |
| WebSocket shows retrying | HTTP polling still works; check network, proxy upgrade, `/api/ws` and browser console. |
| Missing node position or map tiles | Enter accurate coordinates in Settings → Map; tiles need internet or a local tile server. |
| Wrong time | Set your laptop/phone timezone; gateway timestamps are in UTC. |
| Preview after deploying | Change saved browser settings to Gateway API. |
| Missing battery / RSSI | Source firmware currently does not report these values. |

**Security:** Prototype API and WebSocket have no login and run over HTTP on a trusted LAN. Do not expose them publicly. Keep MQTT credentials out of URL settings and source control.
