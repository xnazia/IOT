#!/usr/bin/env python3
"""Publish a simulated original schema-v2 ESP32 event; not physical hardware."""
import json
import os
import uuid
import paho.mqtt.client as mqtt

node_id = 'node-01'
boot_id = uuid.uuid4().hex[:16]
event = dict(
    schema_version=2, event_id=f'{node_id}-{boot_id}-1', node_id=node_id,
    boot_id=boot_id, sequence=1, event_type='intrusion_started', uptime_ms=12000,
    pir_motion=True, distance_cm=86.4, distance_valid=True, intrusion=True,
)
c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,client_id=f'gateway-test-{uuid.uuid4().hex[:8]}')
c.username_pw_set(os.getenv('MQTT_USERNAME','mqtt_user'),os.environ['MQTT_PASSWORD'])
c.connect(os.getenv('MQTT_HOST','127.0.0.1'),int(os.getenv('MQTT_PORT','1883')),30)
c.loop_start()
info = c.publish(f'elephant/{node_id}/events',json.dumps(event),qos=1)
info.wait_for_publish(timeout=10)
if not info.is_published():
    raise SystemExit('Failed to publish MQTT test event')
c.disconnect();c.loop_stop()
print('Published schema-v2 fixture:',json.dumps(event,indent=2))
