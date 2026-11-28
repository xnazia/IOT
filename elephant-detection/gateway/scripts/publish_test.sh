#!/bin/sh
# Run on the Pi, on the lecturer's already-running authenticated Mosquitto broker.
set -eu
if [ -z "${ELEPHANT_MQTT_PASSWORD:-}" ]; then
  printf 'MQTT password for mqtt_user: ' >&2
  stty -echo
  IFS= read -r ELEPHANT_MQTT_PASSWORD
  stty echo
  printf '\n' >&2
fi
BROKER=${ELEPHANT_MQTT_HOST:-127.0.0.1}
USER=${ELEPHANT_MQTT_USERNAME:-mqtt_user}
# Use a fresh randomized boot ID so repeated smoke tests create new events.
BOOT=$(od -An -N8 -tx1 /dev/urandom | tr -d ' \n')
TOPIC=elephant/node-01/events
mosquitto_pub -h "$BROKER" -p 1883 -u "$USER" -P "$ELEPHANT_MQTT_PASSWORD" \
  -t "$TOPIC" -q 1 \
  -m "{\"schema_version\":2,\"event_id\":\"node-01-$BOOT-1\",\"node_id\":\"node-01\",\"boot_id\":\"$BOOT\",\"sequence\":1,\"event_type\":\"node_started\",\"uptime_ms\":100,\"pir_motion\":false,\"distance_cm\":null,\"distance_valid\":false,\"intrusion\":false}"
mosquitto_pub -h "$BROKER" -p 1883 -u "$USER" -P "$ELEPHANT_MQTT_PASSWORD" \
  -t "$TOPIC" -q 1 \
  -m "{\"schema_version\":2,\"event_id\":\"node-01-$BOOT-2\",\"node_id\":\"node-01\",\"boot_id\":\"$BOOT\",\"sequence\":2,\"event_type\":\"intrusion_started\",\"uptime_ms\":2500,\"pir_motion\":true,\"distance_cm\":38.6,\"distance_valid\":true,\"intrusion\":true}"
printf 'Published two schema-v2 TEST events. Check gateway logs and SQLite.\n'
