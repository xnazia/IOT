/*
  Elephant Detection — ESP32  Node (live monitoring, prototype)
  Hardware: ESP32 Dev Module + PIR + US-100 only. NO LED / ML / gateway.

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
void showLive();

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

bool appendEvent(const char *json, size_t len) {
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

void showPending() {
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
      while (file.available()) Serial.write(file.read());
      file.close();
    }
  }
  Serial.println("END_PENDING");
}

void showStatus() {
  showLive();
  if (storageReady && LittleFS.exists(QUEUE_PATH)) {
    File file = LittleFS.open(QUEUE_PATH, FILE_READ);
    if (file) {
      Serial.printf("Queue: %lu / %lu bytes\n",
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
      if (LittleFS.format() && LittleFS.begin(false)) {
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
  storageReady = LittleFS.begin(false); // Never autoformat: preserve unsent events.
  Serial.printf("ESP32 SENTINEL STARTED: %s (PIR + US-100; range 2-200 cm)\n", NODE_ID);
  Serial.println("LIVE MONITOR ON | No 60-second software delay | 115200 baud");
  Serial.println("NOTE: physical PIR can be unstable for 30-60 seconds after power-on.");
  Serial.printf("FLASH: %s | commands: MONITOR OFF, MONITOR ON, STATUS, SHOW, HELP\n",
                storageReady ? "READY" : "NOT_READY");
  if (storageReady) recordEvent("node_started");
  showLive();
}

void loop() {
  handleCommands();
  uint32_t now = millis();
  pollPir(now);             // Raw PIR sampled frequently and independently
  pollSonar(now);           // Distance sampled every 80 ms, even without PIR motion
  now = millis();
  if (liveMonitor && now - lastLiveMs >= LIVE_EVERY_MS) {
    lastLiveMs = now;
    showLive();
  }
}
