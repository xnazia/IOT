# EcoElephant Shield - MQTT Payload Specifications

## 1. ESP32 Alert Message (Topic: farm/esp32_sentinel_1/alert)
```json
{
  "node_id": "esp32_sentinel_1",
  "pir_triggered": true,
  "alert_triggered": true,
  "distance_upper_cm": 140,
  "distance_lower_cm": 145
}


## 2. Arduino Weather Message (Topic: farm/arduino_weather_1/telemetry)
{
  "node_id": "arduino_weather_1",
  "temperature_c": 24.5,
  "humidity_percent": 68.2,
  "gps_lat": -1.286389,
  "gps_long": 36.817223,
  "gps_fix": true
}