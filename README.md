# VacApp — ESP32 Bovine Monitor (MQTT)

ESP32 firmware for real-time bovine vital sign monitoring. The collar does **not**
talk to the backend directly: per constraint **CON2** it **publishes telemetry to an
MQTT broker**, and the VacApp .NET backend (IoTMonitoring BC) consumes from there.

```
[Collar ESP32] --publish--> [MQTT Broker] --consume--> [Backend IoTMonitoring]
   vacapp/telemetry                                            |
[Collar] <--response-- vacapp/telemetry/response/<deviceId> <--+  (drives the LED)
```

## Sensors

| Sensor | Measures | Pin |
|--------|----------|-----|
| MAX30102 | Heart rate (BPM) | I2C |
| MLX90614 | Body temperature (°C) | I2C |

## Normal Bovine Ranges

| Vital Sign | Min | Max |
|------------|-----|-----|
| Temperature | 38.0 °C | 39.5 °C |
| Heart Rate | 40 BPM | 80 BPM |

If any reading is outside these ranges the backend replies with `isAlert: true`
on the response topic, and the LED on pin 2 turns on.

## Configuration

Edit `vacapp_bovine_monitor.ino` before flashing:

```cpp
#define USE_MQTT_TLS 0 // 0 = Mosquitto local (1883), 1 = Cloud TLS (8883)

const char* WIFI_SSID     = "TU_SSID";       // ESP32 only supports 2.4 GHz Wi-Fi
const char* WIFI_PASSWORD = "TU_PASSWORD";
const char* MQTT_HOST     = "192.168.1.100"; // Local IP of the Mosquitto broker
const int   MQTT_PORT     = 1883;
const char* DEVICE_ID     = "COL-004";       // Must match the collar registered in the app
```

## MQTT Topics & Payloads

**Telemetry — collar publishes to `vacapp/telemetry`:**
```json
{
  "deviceId": "COL-004",
  "temperature": 38.7,
  "heartRate": 62.0,
  "batteryLevel": 85,
  "timestamp": "123456"
}
```

**Response — backend publishes to `vacapp/telemetry/response/COL-004`:**
```json
{ "id": 5, "isAlert": false, "message": "OK: vital signs within normal range." }
```

`batteryLevel` (0–100 %) reports the collar charge so the rancher can be warned
before a device goes dark (User Story E01).

## Dependencies (Arduino Library Manager)

- `MAX3010x` by Sparkfun
- `MLX90614` by Adafruit
- `ArduinoJson` by Benoit Blanchon
- `PubSubClient` by Nick O'Leary  ← MQTT client
- `WiFi` (built-in ESP32)

## Simulation Options (No Physical Sensors Needed)

1. **Wokwi (virtual ESP32 circuit in browser):** see [`wokwi/README.md`](wokwi/README.md) for `sketch.ino`, `diagram.json` (potentiometers + alert LED), and Pinggy TCP tunnel instructions.
2. **Python MQTT simulator (physiological curves):** see [`simulator/README.md`](simulator/README.md).
