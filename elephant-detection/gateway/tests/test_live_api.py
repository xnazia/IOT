"""Integration tests: simulated ESP32 MQTT payload -> real SQLite -> HTTP/WebSocket."""
import asyncio
from contextlib import closing
import json
import os
import sys
import tempfile
import unittest
import uuid
from datetime import datetime, timedelta, timezone
from pathlib import Path

from aiohttp.test_utils import TestClient, TestServer

SRC = Path(__file__).parents[1] / "src"
sys.path.insert(0, str(SRC))
from gateway_logger import connect_db, on_message_factory, store_event
from dashboard_api import create_app, make_dashboard


class FakeMqttClient:
    def __init__(self):
        self.acks = []

    def publish(self, *args, **kwargs):
        self.acks.append((args, kwargs))


def make_event(kind, seq, *, boot_id="deadbeefcafebabe", node_id="node-01"):
    intrusion = kind == "intrusion_started"
    return {
        "schema_version": 2,
        "event_id": f"{node_id}-{boot_id}-{seq}",
        "node_id": node_id,
        "boot_id": boot_id,
        "sequence": seq,
        "event_type": kind,
        "uptime_ms": 1234 + seq,
        "pir_motion": kind in ("pir_motion_started", "intrusion_started"),
        "distance_cm": 63.3 if intrusion else None,
        "distance_valid": intrusion,
        "intrusion": intrusion,
    }


class TestLivePipeline(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "events.sqlite3"
        self.logger_db = connect_db(self.path)
        self.mqtt = FakeMqttClient()
        self.receiver = on_message_factory(self.logger_db)
        self.api = create_app(db_path=self.path, monitor_interval=0.05)
        self.server = TestServer(self.api)
        self.http = TestClient(self.server)
        await self.http.start_server()

    async def asyncTearDown(self):
        await self.http.close()
        self.logger_db.close()
        self.tmp.cleanup()

    def emit(self, event):
        class Msg:
            topic = f"elephant/{event['node_id']}/events"
            payload = json.dumps(event).encode()
        self.receiver(self.mqtt, None, Msg())

    async def get_stream_data(self, ws, *, expected_id=None):
        for _ in range(20):
            packet = await ws.receive_json(timeout=2)
            self.assertEqual(packet["type"], "dashboard")
            data = packet["data"]
            if expected_id is None or any(e["id"] == expected_id for e in data["events"]):
                return data
        self.fail("Timed out waiting for the expected WebSocket snapshot")

    async def test_full_flow_api_websocket_and_operator_ack(self):
        ws = await self.http.ws_connect("/api/ws")
        first = await self.get_stream_data(ws)
        self.assertEqual(first["nodes"], [])
        self.assertEqual(first["events"], [])
        self.emit(make_event("pir_motion_started", 1))
        event = make_event("intrusion_started", 2)
        self.emit(event)
        streamed = await self.get_stream_data(ws, expected_id=event["event_id"])
        self.assertEqual(streamed["nodes"][0]["status"], "alert")
        self.assertEqual(streamed["nodes"][0]["distanceCm"], 63.3)
        self.assertEqual(streamed["metrics"]["motionEventsToday"], 1)
        self.assertEqual(streamed["metrics"]["openAlerts"], 1)
        self.assertEqual(len(self.mqtt.acks), 2)
        self.assertEqual(self.mqtt.acks[-1][0][0], "elephant/node-01/ack")

        res = await self.http.get("/api/dashboard")
        self.assertEqual(res.status, 200)
        snapshot = await res.json()
        self.assertEqual(len(snapshot["events"]), 2)
        self.assertEqual(snapshot["events"][0]["id"], event["event_id"])

        res = await self.http.post(f"/api/events/{event['event_id']}/ack")
        self.assertEqual(res.status, 200)
        self.assertTrue((await res.json())["acknowledged"])
        for _ in range(20):
            after_ack = await self.get_stream_data(ws)
            if after_ack["metrics"]["openAlerts"] == 0:
                break
        self.assertEqual(after_ack["metrics"]["openAlerts"], 0)
        self.assertTrue(next(e for e in after_ack["events"] if e["id"] == event["event_id"])["acknowledged"])
        self.assertEqual(len(self.mqtt.acks), 2, "Browser ACK must not generate an ESP32 MQTT ACK")

        self.emit(make_event("intrusion_cleared", 3))
        cleared = await self.get_stream_data(ws, expected_id="node-01-deadbeefcafebabe-3")
        self.assertEqual(cleared["nodes"][0]["status"], "online")
        await ws.close()

    async def test_missing_db_and_prohibited_origin(self):
        res = await self.http.get("/api/dashboard", headers={"Origin": "https://untrusted.example"})
        self.assertEqual(res.status, 403)
        res = await self.http.get("/api/dashboard", headers={"Origin": "http://localhost:4173"})
        self.assertEqual(res.status, 200)
        self.assertEqual(res.headers["Access-Control-Allow-Origin"], "http://localhost:4173")
        res = await self.http.post("/api/events/unknown/ack")
        self.assertEqual(res.status, 404)
        self.logger_db.close()
        self.path.unlink()
        res = await self.http.get("/api/dashboard")
        self.assertEqual(res.status, 503)
        self.logger_db = connect_db(self.path)

    async def test_frontend_and_stream_static_assets(self):
        home = await self.http.get("/")
        self.assertEqual(home.status, 200)
        self.assertIn("ELEPHANTDETECTION", await home.text())
        js = await self.http.get("/api.js")
        self.assertEqual(js.status, 200)
        self.assertIn("connectDashboardStream", await js.text())
        options = await self.http.options("/api/dashboard", headers={
            "Origin": "http://localhost:4173", "Access-Control-Request-Method": "GET"
        })
        self.assertEqual(options.status, 204)
        self.assertEqual(options.headers["Access-Control-Allow-Origin"], "http://localhost:4173")

    async def test_node_stale_uses_received_heartbeat(self):
        self.emit(make_event("node_started", 1))
        at = datetime.now(timezone.utc) + timedelta(minutes=2)
        with closing(connect_db(self.path)) as con:
            data = make_dashboard(con, now=at)
        self.assertEqual(data["nodes"][0]["status"], "offline")


if __name__ == "__main__":
    unittest.main()
