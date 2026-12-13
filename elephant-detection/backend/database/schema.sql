-- Elephant Gateway – SQLite schema
-- Database on the Raspberry Pi: ~/elephant-gateway/data/events.sqlite3
-- Written by ~/elephant-gateway/src/gateway_logger.py (MQTT -> SQLite)
--
-- events          : events from the ESP32 node (node-01), schema v2 with event_id/boot_id/sequence
-- arduino_events  : events from the Arduino node (node-02), simple payload without event_id
-- nodes           : latest state per node (one row per node, updated on every message)
--
-- node_id links the tables logically (N:1 to nodes); no FOREIGN KEY is defined.

CREATE TABLE IF NOT EXISTS events (
    id                    INTEGER PRIMARY KEY AUTOINCREMENT,
    event_id              TEXT    NOT NULL UNIQUE,   -- "<node_id>-<boot_id>-<sequence>"
    node_id               TEXT    NOT NULL,
    schema_version        INTEGER NOT NULL,          -- currently 2
    boot_id               TEXT    NOT NULL,
    sequence              INTEGER NOT NULL,
    event_type            TEXT    NOT NULL,          -- intrusion_started/_cleared, pir_motion_started/_ended
    uptime_ms             INTEGER NOT NULL,
    pir_motion            INTEGER NOT NULL,          -- 0/1
    distance_cm           REAL,                      -- NULL if distance_valid = 0
    distance_valid        INTEGER NOT NULL,          -- 0/1
    intrusion             INTEGER NOT NULL,          -- 0/1
    received_at_utc       TEXT    NOT NULL,
    operator_acknowledged INTEGER NOT NULL DEFAULT 0,
    original_json         TEXT    NOT NULL
);
CREATE INDEX IF NOT EXISTS events_node_id_idx ON events(node_id, id);

CREATE TABLE IF NOT EXISTS arduino_events (
    id                    INTEGER PRIMARY KEY AUTOINCREMENT,
    node_id               TEXT    NOT NULL,
    event_type            TEXT    NOT NULL,          -- intrusion_started / intrusion_cleared
    uptime_ms             INTEGER NOT NULL,
    distance_cm           REAL,
    distance_valid        INTEGER NOT NULL,          -- 0/1
    intrusion             INTEGER NOT NULL,          -- 0/1
    received_at_utc       TEXT    NOT NULL,
    operator_acknowledged INTEGER NOT NULL DEFAULT 0,
    original_json         TEXT    NOT NULL
);
CREATE INDEX IF NOT EXISTS arduino_events_node_idx ON arduino_events(node_id, id);

CREATE TABLE IF NOT EXISTS nodes (
    node_id        TEXT PRIMARY KEY,
    last_seen_utc  TEXT NOT NULL,
    mqtt_status    TEXT NOT NULL DEFAULT 'unknown',  -- online / offline / unknown
    intrusion      INTEGER,
    pir_motion     INTEGER,
    distance_cm    REAL
);

-- Columns added later via ALTER TABLE (Arduino telemetry: temperature and GPS)
ALTER TABLE nodes ADD COLUMN temp           REAL;
ALTER TABLE nodes ADD COLUMN latitude       REAL;
ALTER TABLE nodes ADD COLUMN longitude      REAL;
ALTER TABLE nodes ADD COLUMN gps_valid      INTEGER;
ALTER TABLE nodes ADD COLUMN distance_valid INTEGER;
