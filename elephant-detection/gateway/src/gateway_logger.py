#!/usr/bin/env python3
"""Elephant Detection gateway: schema-v2 MQTT events -> SQLite -> application ACK.

This consumes the *existing* firmware event schema, without changing the detector.
The MQTT acknowledgment is sent only after the database transaction commits.
"""
from __future__ import annotations

import json
import logging
import math
import os
import sqlite3
from datetime import datetime, timezone
from pathlib import Path

LOG = logging.getLogger("elephant.gateway")
EVENT_TYPES = frozenset({
    "node_started", "pir_motion_started", "pir_motion_ended",
    "intrusion_started", "intrusion_cleared",
})
DEFAULT_DB = Path.home() / "elephant-gateway" / "data" / "events.sqlite3"


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def connect_db(db_path: Path | str = DEFAULT_DB) -> sqlite3.Connection:
    path = Path(db_path)
    path.parent.mkdir(parents=True, exist_ok=True)
    con = sqlite3.connect(str(path), timeout=15)
    con.row_factory = sqlite3.Row
    con.execute("PRAGMA busy_timeout=15000")
    con.execute("PRAGMA journal_mode=WAL")
    con.executescript("""
    CREATE TABLE IF NOT EXISTS events (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        event_id TEXT NOT NULL UNIQUE,
        node_id TEXT NOT NULL,
        schema_version INTEGER NOT NULL,
        boot_id TEXT NOT NULL,
        sequence INTEGER NOT NULL,
        event_type TEXT NOT NULL,
        uptime_ms INTEGER NOT NULL,
        pir_motion INTEGER NOT NULL,
        distance_cm REAL,
        distance_valid INTEGER NOT NULL,
        intrusion INTEGER NOT NULL,
        received_at_utc TEXT NOT NULL,
        operator_acknowledged INTEGER NOT NULL DEFAULT 0,
        original_json TEXT NOT NULL
    );
    CREATE INDEX IF NOT EXISTS events_node_id_idx ON events(node_id, id);
    CREATE TABLE IF NOT EXISTS nodes (
        node_id TEXT PRIMARY KEY,
        last_seen_utc TEXT NOT NULL,
        mqtt_status TEXT NOT NULL DEFAULT 'unknown',
        intrusion INTEGER,
        pir_motion INTEGER,
        distance_cm REAL
    );
    CREATE TABLE IF NOT EXISTS arduino_events (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        node_id TEXT NOT NULL,
        event_type TEXT NOT NULL,
        uptime_ms INTEGER NOT NULL,
        distance_cm REAL,
        distance_valid INTEGER NOT NULL,
        intrusion INTEGER NOT NULL,
        received_at_utc TEXT NOT NULL,
        operator_acknowledged INTEGER NOT NULL DEFAULT 0,
        original_json TEXT NOT NULL
    );
    CREATE INDEX IF NOT EXISTS arduino_events_node_idx ON arduino_events(node_id,id);
    """)
    columns = {row["name"] for row in con.execute("PRAGMA table_info(nodes)")}
    with con:
        for name, kind in (("temp", "REAL"), ("latitude", "REAL"),
                           ("longitude", "REAL"), ("gps_valid", "INTEGER"),
                           ("distance_valid", "INTEGER")):
            if name not in columns:
                con.execute(f"ALTER TABLE nodes ADD COLUMN {name} {kind}")
    return con


def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def validate_event(event: dict, topic: str) -> None:
    """Raise ValueError for any malformed or inconsistent schema-v2 event."""
    if not isinstance(event, dict):
        raise ValueError("event must be a JSON object")
    node_id = event.get("node_id")
    if not isinstance(node_id, str) or not node_id or len(node_id) > 64 or "/" in node_id:
        raise ValueError("invalid node_id")
    if topic != f"elephant/{node_id}/events":
        raise ValueError("MQTT topic and node_id do not match")
    if not _is_int(event.get("schema_version")) or event["schema_version"] != 2:
        raise ValueError("schema_version must be 2")
    boot_id = event.get("boot_id")
    if not isinstance(boot_id, str) or not boot_id or len(boot_id) > 64:
        raise ValueError("invalid boot_id")
    seq = event.get("sequence")
    if not _is_int(seq) or seq <= 0:
        raise ValueError("invalid sequence")
    if event.get("event_id") != f"{node_id}-{boot_id}-{seq}":
        raise ValueError("invalid event_id")
    kind = event.get("event_type")
    if kind not in EVENT_TYPES:
        raise ValueError("unsupported event_type")
    if not _is_int(event.get("uptime_ms")) or event["uptime_ms"] < 0:
        raise ValueError("invalid uptime_ms")
    for key in ("pir_motion", "distance_valid", "intrusion"):
        if not isinstance(event.get(key), bool):
            raise ValueError(f"{key} must be a boolean")
    distance = event.get("distance_cm")
    if event["distance_valid"]:
        if not isinstance(distance, (int, float)) or isinstance(distance, bool) or not (2 <= distance <= 200):
            raise ValueError("distance_valid requires 2-200 cm distance")
    elif distance is not None:
        raise ValueError("distance_cm must be null if invalid")
    if kind == "intrusion_started" and not (
        event["pir_motion"] and event["distance_valid"] and event["intrusion"]
    ):
        raise ValueError("intrusion_started requires PIR + valid echo + intrusion")
    if kind == "intrusion_cleared" and event["intrusion"]:
        raise ValueError("intrusion_cleared must set intrusion=false")
    if kind == "pir_motion_started" and not event["pir_motion"]:
        raise ValueError("pir_motion_started must set pir_motion=true")
    if kind == "pir_motion_ended" and event["pir_motion"]:
        raise ValueError("pir_motion_ended must set pir_motion=false")


def store_event(con: sqlite3.Connection, event: dict, topic: str) -> bool:
    """Insert one event, returning True on insertion or False for identical replay.

    Raises on event_id collision with differing payload. Commit happens before return.
    """
    validate_event(event, topic)
    canonical = json.dumps(event, sort_keys=True, separators=(",", ":"), allow_nan=False)
    node_id = event["node_id"]
    now = utc_now()
    old = con.execute("SELECT original_json FROM events WHERE event_id=?", (event["event_id"],)).fetchone()
    if old:
        if old["original_json"] != canonical:
            raise ValueError("event_id collision: payload differs from stored event")
        return False
    with con:
        con.execute("""
        INSERT INTO events(event_id,node_id,schema_version,boot_id,sequence,event_type,
                           uptime_ms,pir_motion,distance_cm,distance_valid,intrusion,
                           received_at_utc,original_json)
        VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)
        """, (
            event["event_id"], node_id, event["schema_version"], event["boot_id"],
            event["sequence"], event["event_type"], event["uptime_ms"],
            int(event["pir_motion"]), event["distance_cm"], int(event["distance_valid"]),
            int(event["intrusion"]), now, canonical,
        ))
        con.execute("""
        INSERT INTO nodes(node_id,last_seen_utc,mqtt_status,intrusion,pir_motion,distance_cm)
        VALUES (?,?,'online',?,?,?)
        ON CONFLICT(node_id) DO UPDATE SET
          last_seen_utc=excluded.last_seen_utc,
          intrusion=excluded.intrusion,
          pir_motion=excluded.pir_motion,
          distance_cm=excluded.distance_cm
        """, (node_id, now, int(event["intrusion"]), int(event["pir_motion"]), event["distance_cm"]))
    LOG.info("stored: %s from %s (%s)", event["event_type"], node_id, event["event_id"])
    return True


def _handle_status(con: sqlite3.Connection, topic: str, payload: bytes) -> None:
    parts = topic.split("/")
    if len(parts) != 3 or parts[0] != "elephant" or parts[2] != "status":
        raise ValueError("invalid status topic")
    node_id = parts[1]
    status = payload.decode("utf-8").strip()
    if status not in {"online", "offline"}:
        raise ValueError("invalid status")
    with con:
        con.execute("""
        INSERT INTO nodes(node_id,last_seen_utc,mqtt_status)
        VALUES (?,?,?)
        ON CONFLICT(node_id) DO UPDATE SET
          last_seen_utc=excluded.last_seen_utc,
          mqtt_status=excluded.mqtt_status
        """, (node_id, utc_now(), status))


def _handle_telemetry(con: sqlite3.Connection, topic: str, payload: bytes) -> None:
    node_id = topic.split("/")[1]
    data = json.loads(payload)
    if not isinstance(data, dict) or data.get("node_id") != node_id:
        raise ValueError("telemetry node_id mismatch")
    pir = data.get("pir_motion")
    intrusion = data.get("intrusion")
    distance = data.get("distance_cm")
    if not isinstance(pir, bool) or not isinstance(intrusion, bool):
        raise ValueError("invalid telemetry booleans")
    if distance is not None and (not isinstance(distance, (float, int)) or isinstance(distance, bool)):
        raise ValueError("invalid telemetry distance")
    with con:
        con.execute("""
        INSERT INTO nodes(node_id,last_seen_utc,mqtt_status,intrusion,pir_motion,distance_cm)
        VALUES (?,?,'online',?,?,?)
        ON CONFLICT(node_id) DO UPDATE SET
          last_seen_utc=excluded.last_seen_utc,
          mqtt_status='online',
          intrusion=excluded.intrusion,
          pir_motion=excluded.pir_motion,
          distance_cm=excluded.distance_cm
        """, (node_id, utc_now(), int(intrusion), int(pir), distance))


def _arduino_number(value, low, high):
    return (isinstance(value, (int, float)) and not isinstance(value, bool)
            and low <= value <= high and math.isfinite(value))


def validate_arduino(data, topic, *, event):
    common = {"node_id", "distance_cm", "distance_valid", "intrusion", "uptime_ms"}
    fields = common | ({"event_type"} if event else
                       {"temp", "gps_valid", "latitude", "longitude"})
    if not isinstance(data, dict) or set(data) != fields or data["node_id"] != "node-02":
        raise ValueError("invalid Arduino fields or node_id")
    if topic != "elephant/node-02/" + ("events" if event else "telemetry"):
        raise ValueError("Arduino topic mismatch")
    if not _is_int(data["uptime_ms"]) or not 0 <= data["uptime_ms"] <= 4294967295:
        raise ValueError("invalid Arduino uptime")
    for key in ("distance_valid", "intrusion"):
        if not isinstance(data[key], bool):
            raise ValueError(f"{key} must be boolean")
    if data["distance_valid"]:
        if not _arduino_number(data["distance_cm"], 2, 200):
            raise ValueError("invalid Arduino distance")
    elif data["distance_cm"] is not None:
        raise ValueError("invalid distance must be null")
    if event:
        kind = data["event_type"]
        if kind == "intrusion_started":
            if not (data["intrusion"] and data["distance_valid"]):
                raise ValueError("intrusion_started requires valid distance and intrusion")
        elif kind == "intrusion_cleared":
            if data["intrusion"]:
                raise ValueError("intrusion_cleared requires intrusion=false")
        else:
            raise ValueError("unsupported Arduino event")
    else:
        if data["temp"] is not None and not _arduino_number(data["temp"], -40, 80):
            raise ValueError("invalid temperature")
        if not isinstance(data["gps_valid"], bool):
            raise ValueError("gps_valid must be boolean")
        for key, low, high in (("latitude", -90, 90), ("longitude", -180, 180)):
            if data["gps_valid"]:
                if not _arduino_number(data[key], low, high):
                    raise ValueError("invalid GPS coordinates")
            elif data[key] is not None:
                raise ValueError("invalid GPS coordinates must be null")


def _store_arduino(con, data, topic, *, event):
    validate_arduino(data, topic, event=event)
    now = utc_now()
    with con:
        if event:
            con.execute("""
                INSERT INTO arduino_events(node_id,event_type,uptime_ms,distance_cm,
                    distance_valid,intrusion,received_at_utc,original_json)
                VALUES (?,?,?,?,?,?,?,?)
            """, (data["node_id"], data["event_type"], data["uptime_ms"],
                  data["distance_cm"], int(data["distance_valid"]), int(data["intrusion"]),
                  now, json.dumps(data, sort_keys=True, allow_nan=False)))
        con.execute("""
            INSERT INTO nodes(node_id,last_seen_utc,mqtt_status,intrusion,pir_motion,
                              distance_cm,distance_valid)
            VALUES (?,?,'online',?,NULL,?,?)
            ON CONFLICT(node_id) DO UPDATE SET last_seen_utc=excluded.last_seen_utc,
                mqtt_status='online', intrusion=excluded.intrusion,pir_motion=NULL,
                distance_cm=excluded.distance_cm,distance_valid=excluded.distance_valid
        """, (data["node_id"], now, int(data["intrusion"]), data["distance_cm"],
              int(data["distance_valid"])))
        if not event:
            con.execute("""
                UPDATE nodes SET temp=?,latitude=?,longitude=?,gps_valid=?
                WHERE node_id=?
            """, (data["temp"], data["latitude"], data["longitude"],
                  int(data["gps_valid"]), data["node_id"]))
    if event:
        LOG.info("stored Arduino event: %s", data["event_type"])


def on_message_factory(con: sqlite3.Connection):
    """Paho on_message callback; no ACK if validation or storage fails."""
    def on_message(client, userdata, msg):
        try:
            if not isinstance(msg.payload, (bytes, bytearray)) or len(msg.payload) > 4096:
                raise ValueError("MQTT payload exceeds supported size")
            topic = msg.topic
            if topic in ("elephant/node-02/events", "elephant/node-02/telemetry"):
                _store_arduino(con, json.loads(msg.payload), topic,
                               event=topic.endswith("/events"))
            elif topic.startswith("elephant/") and topic.endswith("/events"):
                event = json.loads(msg.payload)
                store_event(con, event, topic)
                # ACK idempotent replays too: database record is already committed.
                client.publish(f"elephant/{event['node_id']}/ack", event["event_id"], qos=1)
            elif topic.startswith("elephant/") and topic.endswith("/status"):
                _handle_status(con, topic, msg.payload)
            elif topic.startswith("elephant/") and topic.endswith("/telemetry"):
                _handle_telemetry(con, topic, msg.payload)
        except (ValueError, TypeError, UnicodeError, sqlite3.Error, json.JSONDecodeError) as exc:
            LOG.error("message rejected on %s; no application ACK: %s", msg.topic, exc)
    return on_message


def main() -> None:
    import paho.mqtt.client as mqtt

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    db_path = os.getenv("ELEPHANT_DB_PATH", str(DEFAULT_DB))
    con = connect_db(db_path)
    host = os.getenv("ELEPHANT_MQTT_HOST", "127.0.0.1")
    port = int(os.getenv("ELEPHANT_MQTT_PORT", "1883"))
    user = os.getenv("ELEPHANT_MQTT_USERNAME", "mqtt_user")
    password = os.getenv("ELEPHANT_MQTT_PASSWORD")
    if not password:
        raise SystemExit("ELEPHANT_MQTT_PASSWORD must be set in the private environment file")
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="elephant-gateway-logger")
    client.username_pw_set(user, password)

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code != 0:
            LOG.error("MQTT connection refused: %s", reason_code)
            return
        for topic in ("elephant/+/events", "elephant/+/status", "elephant/+/telemetry"):
            result, _ = client.subscribe(topic, qos=1)
            LOG.info("subscribe %s: rc=%s", topic, result)

    client.on_connect = on_connect
    client.on_message = on_message_factory(con)
    LOG.info("Gateway starting: MQTT=%s:%d SQLite=%s", host, port, db_path)
    client.connect(host, port, keepalive=30)
    try:
        client.loop_forever(retry_first_connection=True)
    except KeyboardInterrupt:
        LOG.info("Shutting down gateway logger")
    finally:
        client.disconnect()
        con.close()


if __name__ == "__main__":
    main()
