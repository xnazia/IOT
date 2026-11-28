"""Regression tests for Node 02; run with unittest discovery."""
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
from gateway_logger import connect_db, on_message_factory


class ArduinoTests(unittest.TestCase):
    def test_storage_and_validation(self):
        with tempfile.TemporaryDirectory() as directory:
            db = Path(directory) / "events.sqlite3"
            con = connect_db(db)
            try:
                callback = on_message_factory(con)
                client = SimpleNamespace(publish=lambda *a, **k: self.fail("Unexpected ACK"))
                base = dict(node_id="node-02", distance_cm=85.4, distance_valid=True,
                            intrusion=True, uptime_ms=1000)
                def send(kind, data):
                    callback(client, None, SimpleNamespace(
                        topic="elephant/node-02/" + kind, payload=json.dumps(data).encode()))
                send("telemetry", dict(base, temp=23.5, gps_valid=True,
                                       latitude=47.05, longitude=8.3))
                send("events", dict(base, event_type="intrusion_started"))
                row = con.execute("SELECT * FROM nodes WHERE node_id='node-02'").fetchone()
                self.assertEqual(row["temp"], 23.5)
                self.assertIsNone(row["pir_motion"])
                self.assertEqual(row["latitude"], 47.05)
                self.assertEqual(con.execute("SELECT COUNT(*) FROM arduino_events").fetchone()[0], 1)
                send("events", dict(base, event_type="intrusion_started", intrusion=False))
                self.assertEqual(con.execute("SELECT COUNT(*) FROM arduino_events").fetchone()[0], 1)
                self.assertEqual(con.execute("SELECT COUNT(*) FROM events").fetchone()[0], 0)
            finally:
                con.close()
            con = connect_db(db)
            try:
                self.assertEqual(con.execute("SELECT COUNT(*) FROM arduino_events").fetchone()[0], 1)
            finally:
                con.close()


if __name__ == "__main__":
    unittest.main()
