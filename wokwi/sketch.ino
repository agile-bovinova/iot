#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

// ============================================
// CONFIGURACION WOKWI (ESP32 SIMULADO EN LA NUBE)
// ============================================
const char* WIFI_SSID     = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";

// IMPORTANTE: Wokwi corre en internet y NO puede ver "localhost".
// Opcion A (mas facil): usa "broker.hivemq.com" (1883) aqui y en el .env del backend.
// Opcion B (Docker local): ejecuta "ngrok tcp 1883" y pega aqui el host y puerto que te da ngrok.
const char* MQTT_HOST = "broker.hivemq.com";
const int   MQTT_PORT = 1883;
const char* MQTT_USER = "";
const char* MQTT_PASS = "";

const char* TOPIC_TELEMETRY       = "vacapp/telemetry";
const char* TOPIC_RESPONSE_PREFIX = "vacapp/telemetry/response";

// Debe coincidir con un collar ACTIVO en tu app web (ej: COL-001, COL-002, COL-003 o COL-004).
// Tip: si queres ver alertas y reaccion de la IA de una vez sobre Margarita, usa "COL-001".
const char* DEVICE_ID = "COL-001";

// ============================================
// PINES DEL CIRCUITO EN WOKWI (diagram.json)
// ============================================
const int TEMP_POT_PIN = 34; // Potenciometro 1: Temperatura (36.0 C - 42.0 C)
const int HR_POT_PIN   = 35; // Potenciometro 2: Ritmo cardiaco (40 - 140 BPM)
const int LED_PIN      = 2;  // LED rojo de alerta + LED interno de la placa ESP32

const unsigned long PUBLISH_INTERVAL_MS = 1000;

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

unsigned long lastPublishMs = 0;
int batteryLevel = 96;

void connectWiFi() {
  Serial.print(F("Conectando a WiFi Wokwi"));
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(F("."));
  }
  Serial.println();
  Serial.print(F("[OK] WiFi conectado. IP: "));
  Serial.println(WiFi.localIP());
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<256> doc;
#endif
  DeserializationError error = deserializeJson(doc, payload, length);
  if (error) {
    Serial.print(F("[WARN] Error parseando respuesta backend: "));
    Serial.println(error.c_str());
    return;
  }

  bool isAlert        = doc["isAlert"] | (doc["IsAlert"] | false);
  const char* message = doc["message"] | (doc["Message"] | "Sin mensaje");

  Serial.print(F("   <- Respuesta backend: "));
  Serial.print(message);

  if (isAlert) {
    digitalWrite(LED_PIN, HIGH);
    Serial.println(F(" (LED ENCENDIDO - ALERTA)"));
  } else {
    digitalWrite(LED_PIN, LOW);
    Serial.println(F(" (LED APAGADO - NORMAL)"));
  }
}

void connectMqtt() {
  if (WiFi.status() != WL_CONNECTED) return;

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  mqtt.setKeepAlive(60); // Evita desconexiones en Wokwi cuando el reloj del navegador corre lento

  while (!mqtt.connected()) {
    Serial.print(F("Conectando a broker MQTT ("));
    Serial.print(MQTT_HOST);
    Serial.print(F(":"));
    Serial.print(MQTT_PORT);
    Serial.print(F(")... "));

    String clientId = String("wokwi-") + DEVICE_ID + "-" + String(random(0xffff), HEX);

    bool ok = (strlen(MQTT_USER) > 0)
      ? mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS)
      : mqtt.connect(clientId.c_str());

    if (ok) {
      Serial.println(F("[OK] Conectado!"));
      String respTopic = String(TOPIC_RESPONSE_PREFIX) + "/" + DEVICE_ID;
      mqtt.subscribe(respTopic.c_str());
      Serial.print(F("Suscrito a respuestas: "));
      Serial.println(respTopic);
    } else {
      Serial.print(F("fallo, rc="));
      Serial.print(mqtt.state());
      Serial.println(F(". Reintentando en 3s..."));
      delay(3000);
    }
  }
}

double readSimulatedTemperature() {
  int raw = analogRead(TEMP_POT_PIN); // 0 .. 4095
  // Mapea 0 -> 36.0 C, ~43% -> 38.6 C (normal), 100% -> 42.0 C (fiebre critica)
  double temp = 36.0 + (raw / 4095.0) * 6.0;
  return round(temp * 10.0) / 10.0;
}

int readSimulatedHeartRate() {
  int raw = analogRead(HR_POT_PIN); // 0 .. 4095
  // Mapea 0 -> 40 BPM, ~22% -> 62 BPM (normal), 100% -> 140 BPM (taquicardia)
  int bpm = 40 + (int)round((raw / 4095.0) * 100.0);
  return bpm;
}

void publishTelemetry(double temp, int bpm) {
#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<256> doc;
#endif
  doc["deviceId"]     = DEVICE_ID;
  doc["temperature"]  = temp;
  doc["heartRate"]    = bpm;
  doc["batteryLevel"] = batteryLevel;
  doc["timestamp"]    = String(millis());

  char buffer[256];
  size_t n = serializeJson(doc, buffer);

  Serial.print(F("-> Publicando ["));
  Serial.print(DEVICE_ID);
  Serial.print(F("]: "));
  Serial.println(buffer);

  if (!mqtt.publish(TOPIC_TELEMETRY, buffer, n)) {
    Serial.println(F("[ERROR] No se pudo publicar al topic MQTT."));
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  analogReadResolution(12); // ESP32 ADC 0-4095

  Serial.println();
  Serial.println(F("============================================"));
  Serial.println(F("  VacApp / BoviSense — Simulacion ESP32 Wokwi"));
  Serial.println(F("============================================"));
  Serial.print(F("Collar configurado (DEVICE_ID): "));
  Serial.println(DEVICE_ID);
  Serial.println(F("Mueve los potenciometros para cambiar Temp (D34) y BPM (D35)."));
  Serial.println();

  connectWiFi();
  connectMqtt();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqtt.connected()) connectMqtt();
  mqtt.loop();

  unsigned long now = millis();
  if (now - lastPublishMs >= PUBLISH_INTERVAL_MS) {
    lastPublishMs = now;
    double temp = readSimulatedTemperature();
    int bpm     = readSimulatedHeartRate();
    publishTelemetry(temp, bpm);
  }
}
