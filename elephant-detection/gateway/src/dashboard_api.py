#!/usr/bin/env python3
"""Local farm dashboard: SQLite snapshot API, WebSocket stream and static frontend.

The MQTT logger owns all event inserts and sends the ESP32 its MQTT ACK.
This API only reads those committed records and records *operator* acknowledgements.
No outside cloud or Node-RED service is needed for the dashboard.
"""
from __future__ import annotations

import asyncio
from contextlib import closing
import json
import logging
import os
import sqlite3
from datetime import datetime, timedelta, timezone
from pathlib import Path

from aiohttp import WSMsgType, web

LOG = logging.getLogger("elephant.dashboard")
DEFAULT_DB = Path.home() / "elephant-gateway" / "data" / "events.sqlite3"
DEFAULT_FRONTEND = Path(__file__).resolve().parents[2] / "frontend"
DB_KEY = web.AppKey("db_path", Path)
CLIENTS_KEY = web.AppKey("clients", set)
INTERVAL_KEY = web.AppKey("monitor_interval", float)


def db_connect(path: Path | str | None = None):
    """Read-only when used for GET; never silently create an empty database."""
    path = Path(path or os.getenv("ELEPHANT_DB_PATH", os.getenv("DB_PATH", str(DEFAULT_DB))))
    con = sqlite3.connect(f"file:{path.resolve().as_posix()}?mode=ro", uri=True, timeout=5)
    con.row_factory = sqlite3.Row
    con.execute("PRAGMA busy_timeout=5000")
    return con


def _utc(dt):
    return dt.astimezone(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def _activity(con, now):
    """Exact PIR-start counts from full SQLite history, not just the recent event feed."""
    since = _utc(now - timedelta(days=7))
    times = [datetime.fromisoformat(row[0].replace("Z", "+00:00")) for row in con.execute(
        "SELECT received_at_utc FROM events WHERE event_type='pir_motion_started' AND received_at_utc>=?",
        (since,)
    )]
    result = {}
    for name, size, step in (("6h", 6, timedelta(hours=1)),
                             ("24h", 8, timedelta(hours=3)),
                             ("7d", 7, timedelta(days=1))):
        end = now
        start = end - size * step
        values = [0] * size
        for when in times:
            offset = (when - start).total_seconds()
            if 0 <= offset <= (end - start).total_seconds():
                index = min(size - 1, int(offset / step.total_seconds()))
                values[index] += 1
        labels = []
        for i in range(size):
            at = start + (i + 1) * step
            if name == "7d":
                labels.append(at.strftime("%a") + " UTC")
            else:
                labels.append(at.strftime("%H:%M") + " UTC")
        result[name] = {"labels": labels, "values": values}
    return result


def make_dashboard(con: sqlite3.Connection, *, now=None):
    now = now or datetime.now(timezone.utc)
    raw_nodes = con.execute("SELECT * FROM nodes ORDER BY node_id").fetchall()
    nodes = []
    has_arduino = con.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='arduino_events'").fetchone() is not None
    for r in raw_nodes:
        last = datetime.fromisoformat(r["last_seen_utc"].replace("Z", "+00:00"))
        recent = timedelta(0) <= now - last < timedelta(seconds=90)
        status = "offline" if not recent or r["mqtt_status"] == "offline" else (
            "alert" if r["intrusion"] == 1 else "online"
        )
        nodes.append({
            "id": r["node_id"], "name": r["node_id"], "status": status,
            "lastSeen": r["last_seen_utc"],
            "pir": None if r["pir_motion"] is None else bool(r["pir_motion"]),
            "distanceCm": r["distance_cm"], "batteryPct": None, "rssiDbm": None,
        })
        if r["node_id"] == "node-02":
            for key, column in (("temperatureC", "temp"), ("latitude", "latitude"),
                                ("longitude", "longitude"), ("gpsValid", "gps_valid"),
                                ("distanceValid", "distance_valid")):
                value = r[column] if column in r.keys() else None
                nodes[-1][key] = bool(value) if key.endswith("Valid") and value is not None else value
            nodes[-1]["intrusion"] = None if r["intrusion"] is None else bool(r["intrusion"])
    rows = con.execute("""
      SELECT event_id,node_id,event_type,received_at_utc,distance_cm,
             operator_acknowledged FROM events ORDER BY id DESC LIMIT 100
    """).fetchall()
    if has_arduino:
        arduino_rows = con.execute("""
            SELECT 'arduino-event-' || id AS event_id,node_id,event_type,received_at_utc,
                   distance_cm,operator_acknowledged FROM arduino_events ORDER BY id DESC LIMIT 100
        """).fetchall()
        rows = sorted([*rows, *arduino_rows], key=lambda r: r["received_at_utc"], reverse=True)[:100]
    events = []
    for r in rows:
        kind = r["event_type"]
        alert = kind == "intrusion_started"
        motion = kind in ("pir_motion_started", "pir_motion_ended", "intrusion_cleared")
        descriptions = {
            "intrusion_started": "PIR and ultrasonic proximity condition met. Species not identified.",
            "intrusion_cleared": "Previously reported intrusion condition cleared.",
            "pir_motion_started": "PIR sensor detected movement; animal identity unknown.",
            "pir_motion_ended": "PIR movement condition ended.",
            "node_started": "Sensor node restarted or powered on.",
        }
        if r["node_id"] == "node-02" and alert:
            descriptions[kind] = "Ultrasonic proximity condition met. Species not identified."
        events.append({
            "id": r["event_id"], "nodeId": r["node_id"], "location": r["node_id"],
            "type": "alert" if alert else "motion" if motion else "system",
            "severity": "high" if alert else "info",
            "title": kind.replace("_", " ").capitalize(),
            "description": descriptions.get(kind, kind),
            "timestamp": r["received_at_utc"],
            "acknowledged": bool(r["operator_acknowledged"]),
        })
    today = _utc(now.replace(hour=0, minute=0, second=0, microsecond=0))
    motion_today = con.execute("""
        SELECT COUNT(*) FROM events WHERE received_at_utc >= ?
          AND event_type='pir_motion_started'
    """, (today,)).fetchone()[0]
    open_alerts = con.execute("""
        SELECT COUNT(*) FROM events WHERE event_type='intrusion_started'
          AND operator_acknowledged=0
    """).fetchone()[0]
    if has_arduino:
        open_alerts += con.execute("""
            SELECT COUNT(*) FROM arduino_events WHERE event_type='intrusion_started'
            AND operator_acknowledged=0
        """).fetchone()[0]
    # Do not claim MQTT is online: this process cannot infer broker health from SQLite.
    return {
        "site": {"name": os.getenv("ELEPHANT_SITE_NAME", "Pilot Farm")},
        "gateway": {"id": "GW-01", "name": "Raspberry Pi gateway", "status": "online",
                    "connection": "Farm LAN", "storage": "SQLite ready",
                    "mqtt": "Not monitored by API", "sms": "Not configured", "queueDepth": None,
                    "lastSeen": _utc(now)},
        "nodes": nodes, "events": events,
        "metrics": {"motionEventsToday": motion_today, "openAlerts": open_alerts},
        "activity": _activity(con, now),
    }


def _allowed_origin(request):
    origin = request.headers.get("Origin")
    if not origin:
        return True
    same_origin = f"{request.scheme}://{request.host}"
    extra = {value.strip() for value in os.getenv(
        "API_ALLOWED_ORIGINS", "http://localhost:4173,http://127.0.0.1:4173"
    ).split(",") if value.strip()}
    return origin == same_origin or origin in extra


@web.middleware
async def cors_and_origin(request, handler):
    if request.path.startswith("/api/"):
        if not _allowed_origin(request):
            raise web.HTTPForbidden(text="Origin not permitted")
        if request.method == "OPTIONS":
            response = web.Response(status=204)
        else:
            response = await handler(request)
        origin = request.headers.get("Origin")
        if origin:
            response.headers["Access-Control-Allow-Origin"] = origin
            response.headers["Vary"] = "Origin"
            response.headers["Access-Control-Allow-Methods"] = "GET, POST, OPTIONS"
            response.headers["Access-Control-Allow-Headers"] = "Content-Type"
        response.headers["Cache-Control"] = "no-store"
        return response
    return await handler(request)


async def snapshot(request):
    try:
        with closing(db_connect(request.app[DB_KEY])) as con:
            data = make_dashboard(con)
        return web.json_response(data)
    except (sqlite3.Error, ValueError) as exc:
        LOG.warning("SQLite unavailable: %s", exc)
        return web.json_response({"error": "SQLite unavailable"}, status=503)


async def acknowledge(request):
    event_id = request.match_info["event_id"]
    if not event_id or len(event_id) > 160 or "/" in event_id:
        raise web.HTTPBadRequest(text="Invalid event ID")
    try:
        # The operator ACK belongs in the gateway DB, *not* the ESP32 MQTT queue.
        path = request.app[DB_KEY]
        with sqlite3.connect(str(path), timeout=10) as con:
            updated = con.execute("""
                UPDATE events SET operator_acknowledged=1
                WHERE event_id=? AND event_type='intrusion_started'
            """, (event_id,)).rowcount
            if not updated and event_id.startswith("arduino-event-"):
                suffix = event_id.removeprefix("arduino-event-")
                if suffix.isascii() and suffix.isdigit() and len(suffix) <= 18 and con.execute(
                    "SELECT 1 FROM sqlite_master WHERE type='table' AND name='arduino_events'"
                ).fetchone():
                    updated = con.execute("""UPDATE arduino_events SET operator_acknowledged=1
                        WHERE id=? AND event_type='intrusion_started'""", (int(suffix),)).rowcount
        return web.json_response({"acknowledged": bool(updated), "event_id": event_id},
                                 status=200 if updated else 404)
    except sqlite3.Error as exc:
        LOG.warning("SQLite write failed: %s", exc)
        return web.json_response({"error": "SQLite unavailable"}, status=503)


async def websocket_dashboard(request):
    ws = web.WebSocketResponse(heartbeat=25, max_msg_size=1024)
    await ws.prepare(request)
    request.app[CLIENTS_KEY].add(ws)
    try:
        with closing(db_connect(request.app[DB_KEY])) as con:
            await ws.send_json({"type": "dashboard", "data": make_dashboard(con)})
        async for message in ws:
            # Dashboard stream is one-way; browser clients cannot inject events.
            if message.type == WSMsgType.ERROR:
                LOG.warning("Dashboard WebSocket error: %s", ws.exception())
    except (sqlite3.Error, ConnectionError) as exc:
        LOG.warning("WebSocket initial snapshot failed: %s", exc)
        await ws.close(code=1011, message=b"Database not ready")
    finally:
        request.app[CLIENTS_KEY].discard(ws)
    return ws


async def monitor_database(app):
    """Broadcast committed SQLite changes; refresh every 10s for stale/offline nodes.

    PRAGMA data_version changes when *another SQLite connection* commits. A
    dedicated monitor connection avoids polling every client independently.
    """
    con = None
    version = None
    next_status_refresh = 0.0
    try:
        while True:
            try:
                if con is None:
                    con = db_connect(app[DB_KEY])
                    version = None
                observed = con.execute("PRAGMA data_version").fetchone()[0]
                loop_time = asyncio.get_running_loop().time()
                if app[CLIENTS_KEY] and (version != observed or loop_time >= next_status_refresh):
                    # New connection reads only committed data, as the logger requires.
                    with closing(db_connect(app[DB_KEY])) as reader:
                        data = make_dashboard(reader)
                    stale = []
                    for ws in tuple(app[CLIENTS_KEY]):
                        if ws.closed:
                            stale.append(ws)
                            continue
                        try:
                            await ws.send_json({"type": "dashboard", "data": data})
                        except (ConnectionError, RuntimeError):
                            stale.append(ws)
                    for ws in stale:
                        app[CLIENTS_KEY].discard(ws)
                    next_status_refresh = loop_time + 10
                version = observed
            except (sqlite3.Error, ValueError) as exc:
                LOG.warning("Database stream waiting: %s", exc)
                if con is not None:
                    con.close()
                    con = None
            await asyncio.sleep(app[INTERVAL_KEY])
    finally:
        if con is not None:
            con.close()


async def monitor_context(app):
    task = asyncio.create_task(monitor_database(app))
    yield
    task.cancel()
    try:
        await task
    except asyncio.CancelledError:
        pass


def create_app(*, db_path=None, frontend_path=None, monitor_interval=1.0):
    app = web.Application(middlewares=[cors_and_origin])
    app[DB_KEY] = Path(db_path or os.getenv("ELEPHANT_DB_PATH", os.getenv("DB_PATH", str(DEFAULT_DB))))
    app[CLIENTS_KEY] = set()
    app[INTERVAL_KEY] = monitor_interval
    app.cleanup_ctx.append(monitor_context)
    app.router.add_get("/api/dashboard", snapshot)
    async def options(_):
        return web.Response(status=204)
    app.router.add_route("OPTIONS", "/api/{tail:.*}", options)
    app.router.add_post("/api/events/{event_id}/ack", acknowledge)
    app.router.add_get("/api/ws", websocket_dashboard)
    directory = Path(frontend_path or os.getenv("DASHBOARD_FRONTEND_DIR", str(DEFAULT_FRONTEND)))
    if directory.is_dir() and (directory / "index.html").is_file():
        async def homepage(_):
            return web.FileResponse(directory / "index.html")
        app.router.add_get("/", homepage)
        # Only the existing static assets are exposed, not gateway files or secrets.
        for name in ("index.html", "styles.css", "app.js", "data.js", "api.js",
                     "time.js", "country-location.js"):
            if (directory / name).is_file():
                async def static_file(_, f=directory / name):
                    return web.FileResponse(f)
                app.router.add_get("/" + name, static_file)
        if (directory / "assets").is_dir():
            app.router.add_static("/assets", directory / "assets", show_index=False)
    else:
        LOG.warning("Dashboard frontend directory not found: %s", directory)
    return app


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    host = os.getenv("API_HOST", "127.0.0.1")
    port = int(os.getenv("API_PORT", "8765"))
    LOG.info("Farm dashboard at http://%s:%d; set API_HOST explicitly for LAN access", host, port)
    web.run_app(create_app(), host=host, port=port, access_log=None)


if __name__ == "__main__":
    main()
