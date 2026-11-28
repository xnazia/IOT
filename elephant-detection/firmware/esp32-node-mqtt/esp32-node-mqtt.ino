/*
  Elephant Detection — ESP32  Node (live monitoring, prototype)
  Hardware: ESP32 Dev Module + PIR + US-100. NO LED / ML.
  This is a *separate* MQTT-enabled copy; original esp32-node.ino is unchanged.
  All PIR/US-100 timing, original Serial commands and schema-v2 JSON are retained.
  Recovery revision: one-shot Wi-Fi begin, reconnection diagnostics,
  crash-recoverable acknowledged-prefix compaction. Compaction requires testing
  with simulated events before depending on it for unattended operation.
  Network operations run on ESP32 core 0 to avoid deliberate Wi-Fi blocking in
  core-1 sensor loop. Requires 256dpi MQTT library (MQTT.h).

  PIR OUT -> GPIO27 (must be 3.3 V logic or use suitable level shifting)
  US-100 TRIG/TX -> GPIO13; ECHO/RX -> GPIO14
  US-100 VCC -> 3V3; GND -> common GND; rear jumper REMOVED.
  PIR VCC -> power required by your specific PIR module.

  Monitor PIR immediately and ultrasound about every 80 ms.
  Serial LIVE output every 500 ms by default (MONITOR OFF disables it).
  Every change-of-state event is queued as schema v2 NDJSON in LittleFS.

  WARNING: a physical PIR module may take 30–60 seconds after power-on
  to stabilize. For prototype diagnostics we do not block that period;
  therefore detections during warm-up can be false positives.
*/

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_system.h>
#include <cstring>
#include <WiFi.h>
#include <MQTT.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

// --- Board pins ---
constexpr uint8_t PIR_PIN = 27;
constexpr uint8_t TRIG_PIN = 13;
constexpr uint8_t ECHO_PIN = 14;

// --- Prototype configuration ---
const char NODE_ID[] = "node-01";
const char QUEUE_PATH[] = "/pending.ndjson";
constexpr uint32_t SCHEMA_VERSION = 2;
constexpr float MIN_VALID_CM = 2.0f;
constexpr float MAX_VALID_CM = 200.0f;
constexpr float INTRUSION_CM = 200.0f;

constexpr uint32_t PIR_POLL_MS = 10UL;       // Poll PIR ~100 times/second
constexpr uint32_t SONAR_POLL_MS = 80UL;     // US-100: allow echoes to settle
constexpr uint32_t SONAR_TIMEOUT_US = 16000UL;
constexpr uint32_t LIVE_EVERY_MS = 500UL;   // Two visible updates per second
constexpr uint32_t PIR_HOLD_MS = 1500UL;
constexpr uint32_t INTRUSION_CLEAR_MS = 3500UL;
constexpr uint8_t REQUIRED_NEAR_SAMPLES = 2;
constexpr uint32_t PIR_PHYSICAL_WARMUP_MS = 60000UL; // Warning only; NOT a delay
constexpr size_t MAX_QUEUE_BYTES = 64UL * 1024UL;

// --- MQTT configuration: replace placeholders locally; do not commit secrets ---
const char WIFI_SSID[] = "EEES34-IOT";
const char WIFI_PASSWORD[] = "@hsluIOT2019";
const char MQTT_HOST[] = "172.20.10.11";  // Pi IP on the currently connected hotspot
const char MQTT_USERNAME[] = "mqtt_user";
const char MQTT_PASSWORD[] = "mqtt_pass";
const char MQTT_EVENTS_TOPIC[] = "elephant/node-01/events";
const char MQTT_ACK_TOPIC[] = "elephant/node-01/ack";
const char MQTT_STATUS_TOPIC[] = "elephant/node-01/status";
const char MQTT_TELEMETRY_TOPIC[] = "elephant/node-01/telemetry";
const char CURSOR_PATH[] = "/mqtt_cursor.txt";
const char CURSOR_TMP_PATH[] = "/mqtt_cursor.tmp";
const char QUEUE_STAGING_PATH[] = "/pending-stage.ndjson";
const char QUEUE_BACKUP_PATH[] = "/pending-backup.ndjson";
// Compact acknowledged records when the queue is at least half consumed or near its file limit.
constexpr size_t MIN_COMPACT_BYTES = 4096;
constexpr uint32_t MQTT_RETRY_MS = 5000UL;
constexpr uint32_t WIFI_RETRY_MS = 10000UL;
constexpr uint32_t APP_ACK_RETRY_MS = 5000UL;
constexpr uint32_t TELEMETRY_MS = 10000UL;
SemaphoreHandle_t flashMutex = nullptr;
WiFiClient networkClient;
MQTTClient mqttClient(768);

// --- Runtime ---
enum class EchoState { NOT_SAMPLED, VALID, NO_ECHO, OUT_OF_RANGE };
EchoState echoState = EchoState::NOT_SAMPLED;
bool storageReady = false;
bool liveMonitor = true;           // ON for development; MONITOR OFF for quiet deployment
bool pirRaw = false;
bool pirHeld = false;
bool pirEverHigh = false;
bool intrusion = false;
bool distanceValid = false;
float distanceCm = -1.0f;
uint8_t consecutiveNear = 0;
uint32_t eventSequence = 0;
char bootId[17] = {};
uint32_t startMs = 0;
uint32_t lastPirPollMs = 0;
uint32_t lastSonarPollMs = 0;
uint32_t lastLiveMs = 0;
uint32_t lastPirHighMs = 0;
uint32_t lastNearMs = 0;

// Forward declarations to keep the sketch valid with Arduino's auto-generated prototypes.
void recordEvent(const char *eventType);
size_t readCursorUnlocked();
void showLive();
bool compactAcknowledgedPrefixUnlocked(size_t cursor, size_t currentSize);
bool recoverInterruptedCompactionUnlocked();

float measureDistanceCm() {
  // US-100 pulse-width mode needs the rear jumper REMOVED.
  // Some US-100 variants specify a trigger HIGH pulse >= 50 us;
  // using 60 us helps avoid missed readings with those modules.
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(60);
  digitalWrite(TRIG_PIN, LOW);

  const unsigned long microseconds = pulseIn(ECHO_PIN, HIGH, SONAR_TIMEOUT_US);
  if (microseconds == 0) {
    echoState = EchoState::NO_ECHO;
    return -1.0f;
  }
  const float cm = microseconds * 0.0343f / 2.0f;
  if (cm < MIN_VALID_CM || cm > MAX_VALID_CM) {
    echoState = EchoState::OUT_OF_RANGE;
    return -1.0f;
  }
  echoState = EchoState::VALID;
  return cm;
}

void printUptime(uint32_t ms) {
  const uint32_t seconds = ms / 1000;
  Serial.printf("%02lu:%02lu:%02lu.%03lu",
                static_cast<unsigned long>(seconds / 3600),
                static_cast<unsigned long>((seconds / 60) % 60),
                static_cast<unsigned long>(seconds % 60),
                static_cast<unsigned long>(ms % 1000));
}

bool appendEventUnlocked(const char *json, size_t len) {
  if (!storageReady) {
    Serial.println("WARNING: LittleFS NOT_READY; event NOT saved");
    return false;
  }
  size_t used = 0;
  if (LittleFS.exists(QUEUE_PATH)) {
    File f = LittleFS.open(QUEUE_PATH, FILE_READ);
    if (!f) {
      Serial.println("WARNING: cannot inspect pending queue");
      return false;
    }
    used = f.size();
    f.close();
  }
  if (used + len + 1 > MAX_QUEUE_BYTES) {
    Serial.println("WARNING: queue full; previous events preserved");
    return false;
  }
  File file = LittleFS.open(QUEUE_PATH, FILE_APPEND);
  if (!file) {
    Serial.println("WARNING: cannot open pending event queue");
    return false;
  }
  const size_t written = file.print(json);
  const size_t lineEnding = file.print('\n');
  file.close();
  if (written != len || lineEnding != 1) {
    Serial.println("WARNING: incomplete event write; inspect SHOW output");
    return false;
  }
  return true;
}

bool appendEvent(const char *json, size_t len) {
  // The network task and the detector must never edit LittleFS simultaneously.
  if (!flashMutex || xSemaphoreTake(flashMutex, pdMS_TO_TICKS(500)) != pdTRUE) {
    Serial.println("WARNING: queue busy; could not save event");
    return false;
  }
  const bool saved = appendEventUnlocked(json, len);
  xSemaphoreGive(flashMutex);
  return saved;
}

void printIntrusionEvent(const char* eventType, const char* eventId,
                         uint32_t uptime, const char* distanceJson, bool saved) {
  const bool started = strcmp(eventType, "intrusion_started") == 0;
  Serial.println();
  Serial.println("----------------------------------------");
  Serial.println(started ? "!!! 🚨 INTRUSION DETECTED !!!" : "--- INTRUSION CLEARED ---");
  Serial.println("----------------------------------------");
  Serial.print("Uptime: ");
  printUptime(uptime);
  Serial.println();
  Serial.println("{");
  Serial.printf("  \"schema_version\": %lu,\n", static_cast<unsigned long>(SCHEMA_VERSION));
  Serial.printf("  \"event_id\": \"%s\",\n", eventId);
  Serial.printf("  \"node_id\": \"%s\",\n", NODE_ID);
  Serial.printf("  \"boot_id\": \"%s\",\n", bootId);
  Serial.printf("  \"sequence\": %lu,\n", static_cast<unsigned long>(eventSequence));
  Serial.printf("  \"event_type\": \"%s\",\n", eventType);
  Serial.printf("  \"uptime_ms\": %lu,\n", static_cast<unsigned long>(uptime));
  Serial.printf("  \"pir_motion\": %s,\n", pirHeld ? "true" : "false");
  Serial.printf("  \"distance_cm\": %s,\n", distanceJson);
  Serial.printf("  \"distance_valid\": %s,\n", distanceValid ? "true" : "false");
  Serial.printf("  \"intrusion\": %s\n", intrusion ? "true" : "false");
  Serial.println("}");
  if (!saved) Serial.println("WARNING: event NOT saved to flash");
  Serial.println();
}

void recordEvent(const char* eventType) {
  ++eventSequence;
  const uint32_t uptime = millis() - startMs;
  const String distanceJson = distanceValid ? String(distanceCm, 1) : String("null");
  char eventId[96];
  const int idN = snprintf(eventId, sizeof(eventId), "%s-%s-%lu",
                           NODE_ID, bootId, static_cast<unsigned long>(eventSequence));
  if (idN <= 0 || static_cast<size_t>(idN) >= sizeof(eventId)) {
    Serial.println("ERROR: event ID too long");
    return;
  }
  char json[480];
  const int n = snprintf(json, sizeof(json),
      "{\"schema_version\":%lu,\"event_id\":\"%s\","
      "\"node_id\":\"%s\",\"boot_id\":\"%s\",\"sequence\":%lu,"
      "\"event_type\":\"%s\",\"uptime_ms\":%lu,"
      "\"pir_motion\":%s,\"distance_cm\":%s,\"distance_valid\":%s,"
      "\"intrusion\":%s}",
      static_cast<unsigned long>(SCHEMA_VERSION), eventId,
      NODE_ID, bootId, static_cast<unsigned long>(eventSequence),
      eventType, static_cast<unsigned long>(uptime),
      pirHeld ? "true" : "false", distanceJson.c_str(),
      distanceValid ? "true" : "false", intrusion ? "true" : "false");
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(json)) {
    Serial.println("ERROR: event JSON too long");
    return;
  }
  const bool saved = appendEvent(json, static_cast<size_t>(n));
  if (strcmp(eventType, "intrusion_started") == 0 ||
      strcmp(eventType, "intrusion_cleared") == 0) {
    printIntrusionEvent(eventType, eventId, uptime, distanceJson.c_str(), saved);
  } else if (strcmp(eventType, "pir_motion_started") == 0) {
    Serial.print("MOTION DETECTED (PIR) at uptime=");
    printUptime(uptime);
    Serial.println();
  } else if (strcmp(eventType, "pir_motion_ended") == 0) {
    Serial.print("MOTION ENDED (PIR) at uptime=");
    printUptime(uptime);
    Serial.println();
  }
}

void pollPir(uint32_t now) {
  if (now - lastPirPollMs < PIR_POLL_MS) return;
  lastPirPollMs = now;
  const bool raw = (digitalRead(PIR_PIN) == HIGH);
  if (raw != pirRaw && liveMonitor) {
    Serial.printf("PIR RAW changed -> %s at +%lu ms\n",
                  raw ? "HIGH" : "LOW", static_cast<unsigned long>(now - startMs));
  }
  pirRaw = raw;
  if (pirRaw) {
    pirEverHigh = true;
    lastPirHighMs = now;
  }
  const bool held = pirEverHigh && (now - lastPirHighMs <= PIR_HOLD_MS);
  if (held != pirHeld) {
    pirHeld = held;
    recordEvent(held ? "pir_motion_started" : "pir_motion_ended");
  }
}

void pollSonar(uint32_t now) {
  if (now - lastSonarPollMs < SONAR_POLL_MS) return;
  lastSonarPollMs = now;
  distanceCm = measureDistanceCm();
  distanceValid = (echoState == EchoState::VALID);

  const bool qualifying = pirHeld && distanceValid && distanceCm <= INTRUSION_CM;
  if (qualifying) {
    if (consecutiveNear < REQUIRED_NEAR_SAMPLES) ++consecutiveNear;
    lastNearMs = millis();
  } else {
    consecutiveNear = 0;
  }

  if (!intrusion && consecutiveNear >= REQUIRED_NEAR_SAMPLES) {
    intrusion = true;
    recordEvent("intrusion_started");
  }
  if (intrusion && !qualifying && millis() - lastNearMs >= INTRUSION_CLEAR_MS) {
    intrusion = false;
    recordEvent("intrusion_cleared");
  }
}

void showLive() {
  Serial.printf("LIVE +%lu ms | PIR_RAW=%s | MOTION=%s | US100=",
                static_cast<unsigned long>(millis() - startMs),
                pirRaw ? "HIGH" : "LOW", pirHeld ? "ACTIVE" : "IDLE");
  if (distanceValid) {
    Serial.print(distanceCm, 1);
    Serial.print(" cm");
  } else if (echoState == EchoState::NOT_SAMPLED) {
    Serial.print("WAITING");
  } else if (echoState == EchoState::OUT_OF_RANGE) {
    Serial.print("OUT_OF_RANGE");
  } else {
    Serial.print("NO_ECHO");
  }
  Serial.printf(" | INTRUSION=%s | FLASH=%s",
                intrusion ? "YES" : "NO", storageReady ? "READY" : "NOT_READY");
  if (millis() - startMs < PIR_PHYSICAL_WARMUP_MS) {
    Serial.print(" | PIR_WARMUP=POSSIBLE");
  }
  Serial.println();
}

void showPendingUnlocked() {
  if (!storageReady) {
    Serial.println("ERROR: flash unavailable; nothing to show");
    return;
  }
  Serial.println("BEGIN_PENDING");
  if (LittleFS.exists(QUEUE_PATH)) {
    File file = LittleFS.open(QUEUE_PATH, FILE_READ);
    if (!file) {
      Serial.println("ERROR: cannot open pending queue");
    } else {
      const size_t cursor = readCursorUnlocked();
      if (cursor <= file.size() && file.seek(cursor)) {
        while (file.available()) Serial.write(file.read());
      }
      file.close();
    }
  }
  Serial.println("END_PENDING");
}

void showPending() {
  if (!flashMutex || xSemaphoreTake(flashMutex, pdMS_TO_TICKS(500)) != pdTRUE) {
    Serial.println("ERROR: queue busy"); return;
  }
  showPendingUnlocked();
  xSemaphoreGive(flashMutex);
}

void showStatus() {
  showLive();
  if (storageReady && LittleFS.exists(QUEUE_PATH)) {
    File file = LittleFS.open(QUEUE_PATH, FILE_READ);
    if (file) {
      const size_t cursor = readCursorUnlocked();
      const size_t pendingBytes = file.size() > cursor ? file.size() - cursor : 0;
      Serial.printf("Queue: %lu pending bytes / %lu total file bytes / %lu limit\n",
                    static_cast<unsigned long>(pendingBytes),
                    static_cast<unsigned long>(file.size()),
                    static_cast<unsigned long>(MAX_QUEUE_BYTES));
      file.close();
    }
  }
}

void handleCommands() {
  if (!Serial.available()) return;
  String command = Serial.readStringUntil('\n');
  command.trim();
  command.toUpperCase();
  if (command == "MONITOR ON") {
    liveMonitor = true;
    Serial.println("Live monitor ON: updates every 500 ms");
    showLive();
  } else if (command == "MONITOR OFF") {
    liveMonitor = false;
    Serial.println("Live monitor OFF: intrusion and PIR state changes still shown");
  } else if (command == "STATUS") {
    showStatus();
  } else if (command == "DISTANCE") {
    showLive(); // Last recent measurement; no extra ultrasonic trigger
  } else if (command == "SHOW") {
    showPending();
  } else if (command == "HELP") {
    Serial.println("Commands: MONITOR ON, MONITOR OFF, STATUS, DISTANCE, SHOW, HELP, INITFS");
    Serial.println("INITFS formats LittleFS; use ONLY on a new/empty filesystem.");
  } else if (command == "INITFS") {
    if (storageReady) {
      Serial.println("REFUSED: flash already mounted; previous events protected");
    } else {
      Serial.println("WARNING: INITFS ERases ALL FILES in the LittleFS partition");
      if (!flashMutex || xSemaphoreTake(flashMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        Serial.println("ERROR: LittleFS mutex busy; INITFS aborted");
        return;
      }
      const bool mounted = LittleFS.format() && LittleFS.begin(false);
      xSemaphoreGive(flashMutex);
      if (mounted) {
        storageReady = true;
        Serial.println("LittleFS READY");
        recordEvent("node_started");
      } else {
        Serial.println("ERROR: could not mount LittleFS; check partition scheme");
      }
    }
  } else if (command.length() > 0) {
    Serial.println("Unknown command; type HELP");
  }
}


// ------------------- MQTT transport (separate ESP32 core) -------------------
// Gateway reply is a plain event_id (QoS 1), emitted *after* SQLite commit.
// The original /pending.ndjson remains the source of truth for queued events.
size_t readCursorUnlocked() {
  File f = LittleFS.open(CURSOR_PATH, FILE_READ);
  if (!f) return 0;
  const size_t pos = static_cast<size_t>(f.parseInt());
  f.close();
  return pos;
}

bool writeCursorUnlocked(size_t pos) {
  File f = LittleFS.open(CURSOR_TMP_PATH, FILE_WRITE);
  if (!f) return false;
  f.println(static_cast<unsigned long>(pos));
  f.flush();
  f.close();
  // Power loss here can lead to duplicate replay, which SQLite deduplicates.
  LittleFS.remove(CURSOR_PATH);
  return LittleFS.rename(CURSOR_TMP_PATH, CURSOR_PATH);
}

// Recover from a power failure while rotating the queue. Never format/erase
// all LittleFS data. When both main and backup exist, main is the newer queue.
bool recoverInterruptedCompactionUnlocked() {
  const bool mainExists = LittleFS.exists(QUEUE_PATH);
  const bool backupExists = LittleFS.exists(QUEUE_BACKUP_PATH);
  const bool stagingExists = LittleFS.exists(QUEUE_STAGING_PATH);
  if (!mainExists && backupExists) {
    // Restore the original queue; earlier acknowledged records may replay.
    if (!LittleFS.rename(QUEUE_BACKUP_PATH, QUEUE_PATH)) {
      Serial.println("ERROR: cannot restore pending backup; leave flash unchanged");
      return false;
    }
    Serial.println("Recovered original pending queue after interrupted compaction");
  } else if (!mainExists && stagingExists && !backupExists) {
    // Never treat an uncommitted/staged file as authoritative.
    Serial.println("ERROR: unexpected staged queue with no original; inspect flash");
    return false;
  }
  // At this point the main file, if any, is authoritative.
  if (LittleFS.exists(QUEUE_PATH)) {
    if (LittleFS.exists(QUEUE_BACKUP_PATH)) LittleFS.remove(QUEUE_BACKUP_PATH);
    if (LittleFS.exists(QUEUE_STAGING_PATH)) LittleFS.remove(QUEUE_STAGING_PATH);
  }
  return true;
}

// Caller holds flashMutex. On success cursor resets to 0 and QUEUE_PATH
// contains only not-yet-acknowledged events. Do not run with an event in flight.
bool compactAcknowledgedPrefixUnlocked(size_t cursor, size_t currentSize) {
  if (cursor == 0 || cursor >= currentSize) return false;
  // When near the queue's size limit, compact after even the first ACK;
  // otherwise wait for a substantial acknowledged prefix.
  if (currentSize < MAX_QUEUE_BYTES - 1024 &&
      (cursor < MIN_COMPACT_BYTES || cursor < currentSize / 2)) return false;
  File src = LittleFS.open(QUEUE_PATH, FILE_READ);
  if (!src || !src.seek(cursor)) { if (src) src.close(); return false; }
  File staged = LittleFS.open(QUEUE_STAGING_PATH, "w");
  if (!staged) { src.close(); return false; }
  uint8_t chunk[256];
  bool copied = true;
  size_t remaining = currentSize - cursor;
  while (remaining > 0) {
    const size_t count = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
    const size_t got = src.read(chunk, count);
    if (got != count || staged.write(chunk, got) != got) { copied = false; break; }
    remaining -= got;
  }
  staged.flush();
  staged.close();
  src.close();
  if (!copied) {
    LittleFS.remove(QUEUE_STAGING_PATH);
    Serial.println("WARNING: queue compaction copy failed; old queue preserved");
    return false;
  }
  // Save cursor=0 BEFORE replacing the queue. A reboot at this point can
  // replay acknowledged records but cannot skip unacknowledged records.
  if (!writeCursorUnlocked(0)) {
    LittleFS.remove(QUEUE_STAGING_PATH);
    return false;
  }
  if (!LittleFS.rename(QUEUE_PATH, QUEUE_BACKUP_PATH)) {
    Serial.println("WARNING: cannot stage original queue; pending events retained");
    return false;
  }
  if (!LittleFS.rename(QUEUE_STAGING_PATH, QUEUE_PATH)) {
    // Try restoring immediately; boot recovery retries if power fails here.
    LittleFS.rename(QUEUE_BACKUP_PATH, QUEUE_PATH);
    Serial.println("ERROR: queue compaction rename failed; recoverable backup retained");
    return false;
  }
  LittleFS.remove(QUEUE_BACKUP_PATH);
  Serial.printf("Compacted acknowledged queue prefix: %lu bytes\n",
                static_cast<unsigned long>(cursor));
  return true;
}

String extractId(const String &json) {
  const String tag = "\"event_id\":\"";
  int begin = json.indexOf(tag);
  if (begin < 0) return "";
  begin += tag.length();
  const int end = json.indexOf('"', begin);
  return end < 0 ? "" : json.substring(begin, end);
}

struct LiveSnapshot {
  bool pirHeld;
  bool intrusion;
  bool distanceValid;
  float distanceCm;
};
portMUX_TYPE liveMux = portMUX_INITIALIZER_UNLOCKED;
LiveSnapshot liveSnapshot = {};

String inFlightData;
String inFlightId;
size_t inFlightEnd = 0;
bool receivedAppAck = false;
uint32_t lastPublishMs = 0;

void mqttMessage(String &topic, String &payload) {
  if (topic == MQTT_ACK_TOPIC && payload == inFlightId && inFlightId.length()) {
    receivedAppAck = true;
  }
}

bool loadNextEvent() {
  if (!storageReady || !flashMutex ||
      xSemaphoreTake(flashMutex, pdMS_TO_TICKS(500)) != pdTRUE) return false;
  bool loaded = false;
  File f = LittleFS.open(QUEUE_PATH, FILE_READ);
  if (f) {
    size_t cursor = readCursorUnlocked();
    // Stale cursor is safe to reset: at worst an old event replays.
    if (cursor > f.size()) { cursor = 0; writeCursorUnlocked(0); }
    if (cursor < f.size() && f.seek(cursor)) {
      String line = f.readStringUntil('\n');
      const size_t end = f.position();
      line.trim();
      const String id = extractId(line);
      if (id.length() > 0) {
        inFlightData = line;
        inFlightId = id;
        inFlightEnd = end;
        loaded = true;
      } else {
        Serial.println("ERROR: queued JSON malformed; inspect SHOW; no record discarded");
      }
    }
    f.close();
  }
  xSemaphoreGive(flashMutex);
  return loaded;
}

bool commitAppAck() {
  if (!receivedAppAck || inFlightId.isEmpty() || !flashMutex ||
      xSemaphoreTake(flashMutex, pdMS_TO_TICKS(500)) != pdTRUE) return false;
  bool ok = false;
  File f = LittleFS.open(QUEUE_PATH, FILE_READ);
  if (f) {
    const size_t size = f.size();
    f.close();
    if (inFlightEnd <= size) {
      if (inFlightEnd < size) {
        ok = writeCursorUnlocked(inFlightEnd);
        if (ok) {
          // Compaction is best effort. Even if it fails, the ACK cursor stays
          // saved and pending data remains available for retry/recovery.
          compactAcknowledgedPrefixUnlocked(inFlightEnd, size);
        }
      } else {
        // Reset cursor BEFORE deleting: power loss can only cause replay.
        if (writeCursorUnlocked(0)) {
          ok = LittleFS.remove(QUEUE_PATH);
        }
      }
    }
  }
  xSemaphoreGive(flashMutex);
  if (ok) {
    Serial.println("SQLite ACK: " + inFlightId + " (queue advanced)");
    inFlightId = "";
    inFlightData = "";
    inFlightEnd = 0;
    receivedAppAck = false;
    lastPublishMs = 0;
  } else {
    Serial.println("ERROR: ACK received but flash update failed; event kept for retry");
  }
  return ok;
}

void mqttTransportTask(void *) {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // lab responsiveness; power consumption increases
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD); // start once; no repeated begin() during connection
  mqttClient.begin(MQTT_HOST, 1883, networkClient);
  mqttClient.onMessage(mqttMessage);
  mqttClient.setKeepAlive(20);
  mqttClient.setTimeout(1000);
  mqttClient.setWill(MQTT_STATUS_TOPIC, "offline", true, 1);
  uint32_t wifiTriedAt = millis() - WIFI_RETRY_MS;
  uint32_t mqttTriedAt = millis() - MQTT_RETRY_MS;
  uint32_t telemetryAt = millis();
  bool wifiWasConnected = false;
  while (true) {
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED) {
      if (wifiWasConnected) Serial.println("Wi-Fi disconnected; waiting for auto-reconnect");
      wifiWasConnected = false;
      if (now - wifiTriedAt >= WIFI_RETRY_MS) {
        wifiTriedAt = now;
        Serial.printf("Wi-Fi waiting: SSID=%s status=%d\n", WIFI_SSID,
                      static_cast<int>(WiFi.status()));
      }
      vTaskDelay(pdMS_TO_TICKS(25));
      continue;
    }
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      Serial.println("Wi-Fi connected; ESP32 IP=" + WiFi.localIP().toString());
    }
    if (!mqttClient.connected()) {
      if (now - mqttTriedAt >= MQTT_RETRY_MS) {
        mqttTriedAt = now;
        if (mqttClient.connect("elephant-node-01", MQTT_USERNAME, MQTT_PASSWORD)) {
          if (!mqttClient.subscribe(MQTT_ACK_TOPIC, 1)) {
            Serial.println("ERROR: MQTT ACK subscription rejected; do not clear queue");
          }
          mqttClient.publish(MQTT_STATUS_TOPIC, "online", true, 1);
          Serial.println("MQTT connected to Raspberry Pi at " + String(MQTT_HOST));
          lastPublishMs = 0;  // redeliver current record if previous ACK lost
        } else {
          Serial.println("MQTT connection failed: check broker IP, client isolation, and mqtt_user credentials");
        }
      }
      vTaskDelay(pdMS_TO_TICKS(25));
      continue;
    }
    mqttClient.loop();
    if (receivedAppAck) commitAppAck();
    if (storageReady && inFlightId.isEmpty()) loadNextEvent();
    if (!inFlightId.isEmpty() && !receivedAppAck &&
        (lastPublishMs == 0 || now - lastPublishMs >= APP_ACK_RETRY_MS)) {
      lastPublishMs = now;
      if (mqttClient.publish(MQTT_EVENTS_TOPIC, inFlightData, false, 1)) {
        Serial.println("MQTT event sent; waiting SQLite ACK: " + inFlightId);
      }
    }
    if (now - telemetryAt >= TELEMETRY_MS) {
      telemetryAt = now;
      LiveSnapshot snap;
      portENTER_CRITICAL(&liveMux);
      snap = liveSnapshot;
      portEXIT_CRITICAL(&liveMux);
      const String pulse = String("{\"node_id\":\"") + NODE_ID +
          "\",\"pir_motion\":" + (snap.pirHeld ? "true" : "false") +
          ",\"distance_cm\":" + (snap.distanceValid ? String(snap.distanceCm, 1) : String("null")) +
          ",\"distance_valid\":" + (snap.distanceValid ? "true" : "false") +
          ",\"intrusion\":" + (snap.intrusion ? "true" : "false") +
          ",\"uptime_ms\":" + String(millis() - startMs) + "}";
      mqttClient.publish(MQTT_TELEMETRY_TOPIC, pulse, false, 0);
    }
    vTaskDelay(pdMS_TO_TICKS(25));
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(20);
  delay(200);
  pinMode(PIR_PIN, INPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);
  snprintf(bootId, sizeof(bootId), "%08lx%08lx",
           static_cast<unsigned long>(esp_random()),
           static_cast<unsigned long>(esp_random()));
  startMs = millis();
  flashMutex = xSemaphoreCreateMutex();
  storageReady = LittleFS.begin(false); // Never autoformat: preserve unsent events.
  if (storageReady && !recoverInterruptedCompactionUnlocked()) {
    storageReady = false; // do not modify or overwrite an ambiguous queue
  }
  Serial.printf("ESP32 SENTINEL STARTED: %s (PIR + US-100; range 2-200 cm)\n", NODE_ID);
  Serial.println("LIVE MONITOR ON | No 60-second software delay | 115200 baud");
  Serial.println("NOTE: physical PIR can be unstable for 30-60 seconds after power-on.");
  Serial.printf("FLASH: %s | commands: MONITOR OFF, MONITOR ON, STATUS, SHOW, HELP\n",
                storageReady ? "READY" : "NOT_READY");
  if (storageReady) recordEvent("node_started");
  showLive();
  // TCP connect/reconnect happens on core 0; original sensor loop remains core 1.
  if (xTaskCreatePinnedToCore(mqttTransportTask, "mqttTransport", 8192, nullptr, 1,
                               nullptr, 0) != pdPASS) {
    Serial.println("ERROR: could not start MQTT task; sensors still run locally");
  }
}

void loop() {
  handleCommands();
  uint32_t now = millis();
  pollPir(now);             // Raw PIR sampled frequently and independently
  pollSonar(now);           // Distance sampled every 80 ms, even without PIR motion
  portENTER_CRITICAL(&liveMux);
  liveSnapshot.pirHeld = pirHeld;
  liveSnapshot.intrusion = intrusion;
  liveSnapshot.distanceValid = distanceValid;
  liveSnapshot.distanceCm = distanceCm;
  portEXIT_CRITICAL(&liveMux);
  now = millis();
  if (liveMonitor && now - lastLiveMs >= LIVE_EVERY_MS) {
    lastLiveMs = now;
    showLive();
  }
}
