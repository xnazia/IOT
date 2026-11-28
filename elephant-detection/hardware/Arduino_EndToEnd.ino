#include <Arduino.h>
#include <WiFiNINA.h>
#include <PubSubClient.h>
#include <TinyGPS++.h>
#include <Adafruit_Sensor.h>
#include <DHT.h>
#include <Adafruit_NeoPixel.h>
#include <math.h>


// ========================================
// CONFIGURATION
// ========================================

const char WIFI_SSID[] = "EEES34-IOT";
const char WIFI_PASSWORD[] = "@hsluIOT2019";

// Replace with the CURRENT Raspberry Pi IP.
// The ESP32 reference code used 172.20.10.2.
const char MQTT_HOST[] = "172.20.10.2"; //
const uint16_t MQTT_PORT = 1883;

const char MQTT_USERNAME[] = "mqtt_user";
const char MQTT_PASSWORD[] = "mqtt_pass";

const char NODE_ID[] = "node-02";
const char MQTT_CLIENT_ID[] = "elephant-node-02";

const char TOPIC_TELEMETRY[] = "elephant/node-02/telemetry";
const char TOPIC_EVENTS[] = "elephant/node-02/events";
const char TOPIC_STATUS[] = "elephant/node-02/status";
const char TOPIC_ALARM[] = "projekt/alarm";

// ========================================
// HARDWARE
// ========================================

const uint8_t TRIG_PIN = 8;
const uint8_t ECHO_PIN = 9;
const uint8_t LED_PIN = 6;
const uint8_t LED_COUNT = 8;
const uint8_t PIEZO_PIN = 3;
const uint8_t DHT_PIN = 4;
#define DHT_TYPE DHT22

// GPS TX -> Arduino RX1 (D0)
// Arduino TX1 (D1) is not needed.
const unsigned long GPS_BAUD = 9600;

// ========================================
// TIMING
// ========================================

const unsigned long SONAR_INTERVAL_MS = 250;
const unsigned long ENV_INTERVAL_MS = 2000;
const unsigned long TELEMETRY_INTERVAL_MS = 1000;

const unsigned long WIFI_RETRY_MS = 20000;
const unsigned long MQTT_RETRY_MS = 5000;
const unsigned long STATUS_INTERVAL_MS = 5000;

const unsigned long GPS_MAX_AGE_MS = 15000;
const unsigned long ALARM_TIMEOUT_MS = 30000;

const unsigned long ALARM_BLINK_MS = 300;
const unsigned long INTRUSION_CLEAR_MS = 1500;

const unsigned long SONAR_TIMEOUT_US = 16000;
const float DETECTION_DISTANCE_CM = 200.0f;

// ========================================
// OBJECTS
// ========================================

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
TinyGPSPlus gps;
DHT dht(DHT_PIN, DHT_TYPE);

Adafruit_NeoPixel leds(
  LED_COUNT,
  LED_PIN,
  NEO_GRB + NEO_KHZ800
);

// ========================================
// SENSOR STATE
// ========================================

float distanceCm = NAN;
bool distanceValid = false;

float temperatureC = NAN;
float humidityPct = NAN;
float pressureHpa = NAN;

bool intrusion = false;
uint8_t nearSamples = 0;
unsigned long lastNearMs = 0;

bool alarmActive = false;
unsigned long lastAlarmCommandMs = 0;

bool wifiAttempted = false;
unsigned long lastWifiAttemptMs = 0;

bool mqttAttempted = false;
unsigned long lastMqttAttemptMs = 0;
bool wifiWasConnected = false;
bool mqttWasConnected = false;
unsigned long lastStatusMs = 0;

unsigned long lastSonarMs = 0;
unsigned long lastEnvMs = 0;
unsigned long lastTelemetryMs = 0;
unsigned long lastBlinkMs = 0;

bool blinkState = false;

// ========================================
// HELPERS
// ========================================

String numberOrNull(float value, uint8_t decimals) {
  if (!isfinite(value)) {
    return "null";
  }
  return String(value, decimals);
}

bool gpsHasFreshFix() {
  return gps.location.isValid()
      && gps.location.age() <= GPS_MAX_AGE_MS;
}

void readGPS() {
  // Keep draining the GPS serial buffer whenever
  // the main loop is running.
  while (Serial1.available() > 0) {
    gps.encode(Serial1.read());
  }
}

// ========================================
// ULTRASONIC SENSOR
// ========================================

float measureDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);

  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(60);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long duration = pulseIn(
    ECHO_PIN,
    HIGH,
    SONAR_TIMEOUT_US
  );

  if (duration == 0) {
    return NAN;
  }

  float cm = duration * 0.0343f / 2.0f;

  if (cm < 2.0f || cm > 200.0f) {
    return NAN;
  }

  return cm;
}

void publishEvent(const char* eventType) {
  if (!mqtt.connected()) {
    Serial.println(
      "Event not sent: MQTT offline"
    );
    return;
  }

  String payload = "{";
  payload += "\"node_id\":\"node-02\",";
  payload += "\"event_type\":\"";
  payload += eventType;
  payload += "\",";
  payload += "\"distance_cm\":";
  payload += numberOrNull(distanceCm, 1);
  payload += ",";
  payload += "\"intrusion\":";
  payload += intrusion ? "true" : "false";
  payload += ",";
  payload += "\"uptime_ms\":";
  payload += String(millis());
  payload += "}";

  bool ok = mqtt.publish(
    TOPIC_EVENTS,
    payload.c_str()
  );

  Serial.println(
    ok ? "Event published" : "Event publish failed"
  );
}

void updateUltrasonic() {
  float measurement = measureDistance();

  distanceValid = isfinite(measurement);
  distanceCm = measurement;

  bool nearObject =
    distanceValid &&
    distanceCm <= DETECTION_DISTANCE_CM;

  if (nearObject) {
    if (nearSamples < 3) {
      nearSamples++;
    }
    lastNearMs = millis();
  } else {
    nearSamples = 0;
  }

  if (!intrusion && nearSamples >= 2) {
    intrusion = true;
    Serial.println("INTRUSION DETECTED");
    publishEvent("intrusion_started");
  }

  if (
    intrusion &&
    !nearObject &&
    millis() - lastNearMs >= INTRUSION_CLEAR_MS
  ) {
    intrusion = false;
    Serial.println("INTRUSION CLEARED");
    publishEvent("intrusion_cleared");
  }
}

// ========================================
// DHT22
// ========================================

void initDHT22() {
  dht.begin();
  lastEnvMs = millis();
  Serial.println("DHT22 initialized");
}

void readEnvironment() {
  temperatureC = dht.readTemperature();
  humidityPct = dht.readHumidity();
  // DHT22 does not measure atmospheric pressure.
  pressureHpa = NAN;

  if (!isfinite(temperatureC) || !isfinite(humidityPct)) {
    Serial.println("WARNING: DHT22 read failed");
  }
}

// ========================================
// MQTT ALARM CALLBACK
// ========================================

void mqttCallback(
  char* topic,
  byte* payload,
  unsigned int length
) {
  if (strcmp(topic, TOPIC_ALARM) != 0) {
    return;
  }

  String command;

  for (unsigned int i = 0; i < length; i++) {
    command += (char)payload[i];
  }

  command.trim();
  command.toUpperCase();

  if (command == "ON") {
    alarmActive = true;
    lastAlarmCommandMs = millis();
    Serial.println("ALARM ON");
  } else if (command == "OFF") {
    alarmActive = false;
    Serial.println("ALARM OFF");
  }
}

// ========================================
// WIFI CONNECTION
// ========================================

void maintainWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      wifiAttempted = false;
      mqttAttempted = false;
      Serial.print("WiFi connected. IP: ");
      Serial.println(WiFi.localIP());
    }
    return;
  }

  if (wifiWasConnected) {
    wifiWasConnected = false;
    wifiAttempted = false;
    Serial.println("WiFi connection lost");
    wifiClient.stop();
  }

  unsigned long now = millis();

  if (
    wifiAttempted &&
    now - lastWifiAttemptMs < WIFI_RETRY_MS
  ) {
    return;
  }

  wifiAttempted = true;
  lastWifiAttemptMs = now;

  Serial.println("Trying WiFi connection...");

  // Do not call WiFi.begin() continuously.
  // Give the WiFi module time between attempts.
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  if (WiFi.status() == WL_CONNECTED) {
    wifiWasConnected = true;
    wifiAttempted = false;
    mqttAttempted = false;
    Serial.print("WiFi connected. IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.print("WiFi unavailable. Status: ");
    Serial.println(WiFi.status());
  }
}

// ========================================
// MQTT CONNECTION
// ========================================

void maintainMQTT() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (mqtt.connected()) {
    return;
  }

  if (mqttWasConnected) {
    mqttWasConnected = false;
    Serial.print("MQTT disconnected. State: ");
    Serial.println(mqtt.state());
  }

  unsigned long now = millis();

  if (
    mqttAttempted &&
    now - lastMqttAttemptMs < MQTT_RETRY_MS
  ) {
    return;
  }

  mqttAttempted = true;
  lastMqttAttemptMs = now;

  Serial.println("Connecting to MQTT broker...");

  bool connected = mqtt.connect(
    MQTT_CLIENT_ID,
    MQTT_USERNAME,
    MQTT_PASSWORD,
    TOPIC_STATUS,
    0,
    true,
    "offline"
  );

  if (connected) {
    Serial.println("MQTT connected");

    mqttWasConnected = true;
    lastStatusMs = millis();
    if (!mqtt.publish(TOPIC_STATUS, "online", true)) {
      Serial.println("Online status publish failed");
      wifiClient.stop();
      return;
    }

    if (mqtt.subscribe(TOPIC_ALARM)) {
      Serial.println("Alarm topic subscribed");
    } else {
      Serial.println("Alarm subscription failed; reconnecting");
      wifiClient.stop();
    }
  } else {
    Serial.print("MQTT failed. State: ");
    Serial.println(mqtt.state());
  }
}

// Service MQTT frequently, including between sensor operations.
void serviceMQTT() {
  if (!mqttWasConnected) {
    return;
  }
  if (!mqtt.loop()) {
    Serial.print("MQTT connection lost. State: ");
    Serial.println(mqtt.state());
    mqttWasConnected = false;
  }
}

// Repeat retained online status while connected.
// The broker still publishes the existing offline Last Will on loss.
void publishOnlineStatus() {
  if (!mqtt.connected()) return;
  unsigned long now = millis();
  if (now - lastStatusMs < STATUS_INTERVAL_MS) return;
  lastStatusMs = now;
  if (!mqtt.publish(TOPIC_STATUS, "online", true)) {
    Serial.print("Status publish failed. MQTT state: ");
    Serial.println(mqtt.state());
  }
}

// ========================================
// MQTT TELEMETRY
// ========================================

void publishTelemetry() {
  if (!mqtt.connected()) {
    Serial.println("Telemetry skipped: MQTT offline");
    return;
  }

  bool gpsValid = gpsHasFreshFix();

  String latitude = gpsValid
      ? String(gps.location.lat(), 6)
      : "null";

  String longitude = gpsValid
      ? String(gps.location.lng(), 6)
      : "null";

  String payload;
  payload.reserve(320);

  payload = "{";

  payload += "\"node_id\":\"";
  payload += NODE_ID;
  payload += "\",";

  payload += "\"distance_cm\":";
  payload += numberOrNull(distanceCm, 1);
  payload += ",";

  payload += "\"distance_valid\":";
  payload += distanceValid ? "true" : "false";
  payload += ",";

  payload += "\"intrusion\":";
  payload += intrusion ? "true" : "false";
  payload += ",";

  payload += "\"temp\":";
  payload += numberOrNull(temperatureC, 2);
  payload += ",";

  payload += "\"hum\":";
  payload += numberOrNull(humidityPct, 2);
  payload += ",";

  payload += "\"press\":";
  payload += numberOrNull(pressureHpa, 2);
  payload += ",";

  payload += "\"gps_valid\":";
  payload += gpsValid ? "true" : "false";
  payload += ",";

  payload += "\"latitude\":";
  payload += latitude;
  payload += ",";

  payload += "\"longitude\":";
  payload += longitude;
  payload += ",";

  payload += "\"uptime_ms\":";
  payload += String(millis());

  payload += "}";

  bool ok = mqtt.publish(
    TOPIC_TELEMETRY,
    payload.c_str()
  );

  Serial.println(
    ok ? "TELEMETRY PUBLISHED" : "TELEMETRY SEND FAILED"
  );

  if (!ok) {
    Serial.print("MQTT state: ");
    Serial.println(mqtt.state());
  }
  Serial.println(payload);
}

// ========================================
// LED + PIEZO ALARM
// ========================================

void updateAlarm() {
  // Safety timeout: Node-RED should repeat ON
  // at least every 10 seconds while alarm is active.
  if (
    alarmActive &&
    (
      !mqtt.connected() ||
      millis() - lastAlarmCommandMs > ALARM_TIMEOUT_MS
    )
  ) {
    alarmActive = false;
    Serial.println("Alarm disabled: timeout / MQTT offline");
  }

  if (!alarmActive) {
    if (blinkState) {
      leds.clear();
      leds.show();
      noTone(PIEZO_PIN);
      blinkState = false;
    }
    return;
  }

  if (millis() - lastBlinkMs < ALARM_BLINK_MS) {
    return;
  }

  lastBlinkMs = millis();
  blinkState = !blinkState;

  if (blinkState) {
    for (uint8_t i = 0; i < LED_COUNT; i++) {
      leds.setPixelColor(
        i,
        leds.Color(255, 0, 0)
      );
    }
    leds.show();
    tone(PIEZO_PIN, 1500);
  } else {
    leds.clear();
    leds.show();
    noTone(PIEZO_PIN);
  }
}

// ========================================
// SETUP
// ========================================

void setup() {
  Serial.begin(115200);
  Serial1.begin(GPS_BAUD);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(PIEZO_PIN, OUTPUT);

  digitalWrite(TRIG_PIN, LOW);

  leds.begin();
  leds.setBrightness(20);
  leds.clear();
  leds.show();

  initDHT22();

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(mqttCallback);
  if (!mqtt.setBufferSize(512)) {
    Serial.println("WARNING: MQTT buffer allocation failed");
  }
  mqtt.setKeepAlive(60);
  mqtt.setSocketTimeout(10);

  Serial.println("======================");
  Serial.println("ELEPHANT NODE 02");
  Serial.println("Ultrasonic + GPS + DHT22");
  Serial.println("======================");

  // First connection attempt.
  maintainWiFi();
  maintainMQTT();
}

// ========================================
// MAIN LOOP
// ========================================

void loop() {
  serviceMQTT();
  readGPS();

  // Connection recovery with retry intervals.
  maintainWiFi();
  maintainMQTT();
  serviceMQTT();
  readGPS();

  // Sensor sampling independent of MQTT.
  unsigned long now = millis();
  if (now - lastSonarMs >= SONAR_INTERVAL_MS) {
    lastSonarMs = now;
    updateUltrasonic();
  }
  serviceMQTT();
  readGPS();

  now = millis();
  if (now - lastEnvMs >= ENV_INTERVAL_MS) {
    lastEnvMs = now;
    readEnvironment();
  }
  serviceMQTT();
  readGPS();

  // Publish measurements every TELEMETRY_INTERVAL_MS (1 second).
  now = millis();
  if (now - lastTelemetryMs >= TELEMETRY_INTERVAL_MS) {
    lastTelemetryMs = now;
    publishTelemetry();
  }
  serviceMQTT();
  publishOnlineStatus();
  updateAlarm();
}
