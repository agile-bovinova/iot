#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

#include "Max30102Reader.h"
#include "Mlx90614Reader.h"

// ============================================
// MODO DE CONEXION MQTT
// 0 = Mosquitto local en Docker (puerto 1883, sin TLS — recomendado para pruebas locales)
// 1 = Broker en la nube con TLS (puerto 8883, ej. Azure)
// ============================================
#define USE_MQTT_TLS 0

// ============================================
// CONFIGURACION - MODIFICAR SEGUN TU RED
// ============================================
const char* WIFI_SSID     = "TU_SSID";       // Nota: ESP32 solo soporta WiFi 2.4 GHz
const char* WIFI_PASSWORD = "TU_PASSWORD";

// ============================================
// CONFIGURACION DEL BROKER MQTT
// El collar NO habla directo con el backend (constraint CON2):
// publica al broker, y el backend consume desde ahi.
// ============================================
#if USE_MQTT_TLS
const char* MQTT_HOST = "vacapp-mqtt.eastus.cloudapp.azure.com";
const int   MQTT_PORT = 8883;
const char* MQTT_USER = "vacapp";
const char* MQTT_PASS = "TU_PASSWORD";
#else
const char* MQTT_HOST = "192.168.1.100"; // <-- IP local de tu PC donde corre Docker Mosquitto
const int   MQTT_PORT = 1883;
const char* MQTT_USER = "";              // vacio para Mosquitto local sin auth
const char* MQTT_PASS = "";
#endif

const char* TOPIC_TELEMETRY = "vacapp/telemetry";
// El backend responde en vacapp/telemetry/response/<deviceId>. El topic se arma
// con DEVICE_ID en connectMqtt() para que siempre matchee el id real del collar.
const char* TOPIC_RESPONSE_PREFIX = "vacapp/telemetry/response";

// ============================================
// CONFIGURACION DEL DISPOSITIVO
// ============================================
// Unico id que vive en el firmware: identidad de hardware de ESTE collar.
// Debe COINCIDIR con el deviceId que la app muestra al registrar el collar (ej: "COL-004").
// El bovino y el ganadero los resuelve el backend desde el Collar registrado;
// por eso NO van aca (reasignar bovino = en la app, sin reflashear).
const char*  DEVICE_ID = "COL-004"; // <-- pegar aca el deviceId que muestra la app

// ============================================
// ACTUADORES
// ============================================
const int LED_PIN = 2;

// Pin analogico para medir el nivel de bateria (divisor resistivo).
const int BATTERY_PIN = 34;

// ============================================
// TIEMPOS DE LECTURA (en milisegundos)
// ============================================
const unsigned long TIEMPO_LECTURA_MAX = 40000;  // 40s para BPM
const unsigned long TIEMPO_LECTURA_MLX = 10000;  // 10s para temperatura

// ============================================
// MAQUINA DE ESTADOS
// ============================================
enum AppState {
  STATE_INIT,
  STATE_WAIT_MAX_PROMPT,
  STATE_READING_MAX,
  STATE_WAIT_MLX_PROMPT,
  STATE_READING_MLX,
  STATE_SENDING_DATA,
  STATE_DONE
};

AppState appState = STATE_INIT;
unsigned long stateStartMs = 0;

// ============================================
// SENSORES Y CLIENTE MQTT
// ============================================
Max30102Reader maxReader;
Mlx90614Reader tempReader;

#if USE_MQTT_TLS
WiFiClientSecure wifiClient;   // TLS (puerto 8883)
#else
WiFiClient wifiClient;         // TCP plano (puerto 1883 local)
#endif
PubSubClient mqtt(wifiClient);

bool donePromptShown = false;

// ============================================
// ACUMULADORES
// ============================================
struct VitalSigns {
  float bpmSum;
  int   bpmCount;
  double tempSum;
  int   tempCount;

  void reset() {
    bpmSum = 0; bpmCount = 0;
    tempSum = 0; tempCount = 0;
  }

  float  getBpmAvg()  { return (bpmCount  > 0) ? bpmSum  / bpmCount  : 0; }
  double getTempAvg() { return (tempCount > 0) ? tempSum / tempCount : 0; }
} vitals;

// ============================================
// FUNCIONES AUXILIARES
// ============================================

void printHeader(const char* title) {
  Serial.println();
  Serial.println(F("============================================"));
  Serial.print(F("  "));
  Serial.println(title);
  Serial.println(F("============================================"));
  Serial.println();
}

void printProgress(unsigned long elapsed, unsigned long total) {
  int percent = (elapsed * 100) / total;
  int seconds = (total - elapsed) / 1000;
  Serial.print(F("["));
  for (int i = 0; i < 20; i++) {
    if (i < percent / 5) Serial.print(F("#"));
    else Serial.print(F("-"));
  }
  Serial.print(F("] "));
  Serial.print(percent);
  Serial.print(F("% - "));
  Serial.print(seconds);
  Serial.println(F("s restantes"));
}

bool waitForUserConfirmation() {
  if (!Serial.available()) return false;
  String input = Serial.readStringUntil('\n');
  input.trim();
  input.toLowerCase();
  if (input == "si" || input == "s" || input == "yes" || input == "y") return true;
  Serial.println(F("Escribe 'si' o 's' para continuar."));
  return false;
}

void connectWiFi() {
  Serial.print(F("Conectando a WiFi"));
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int retries = 30;
  while (WiFi.status() != WL_CONNECTED && retries-- > 0) {
    delay(500);
    Serial.print(F("."));
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(F("Conectado! IP: "));
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(F("No se pudo conectar a WiFi (continuando offline)"));
  }
}

// Lee el nivel de bateria como porcentaje 0-100.
// Asume divisor resistivo en BATTERY_PIN (ADC 12 bits, 0-4095).
int readBatteryLevel() {
  int raw = analogRead(BATTERY_PIN);
  int percent = map(raw, 0, 4095, 0, 100);
  if (percent < 0)   percent = 0;
  if (percent > 100) percent = 100;
  return percent;
}

// ============================================
// CALLBACK MQTT — respuesta del backend
// El backend publica { id, isAlert, message }; el collar prende el LED.
// ============================================
void onMqttMessage(char* topic, byte* payload, unsigned int length) {
#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<256> doc;
#endif
  DeserializationError error = deserializeJson(doc, payload, length);
  if (error) {
    Serial.print(F("Error parseando respuesta: "));
    Serial.println(error.c_str());
    return;
  }

  bool isAlert        = doc["isAlert"] | (doc["IsAlert"] | false);
  const char* message = doc["message"] | (doc["Message"] | "Sin mensaje");

  Serial.print(F("Respuesta backend: "));
  Serial.println(message);

  if (isAlert) {
    digitalWrite(LED_PIN, HIGH);
    Serial.println(F("⚠ ALERTA: Signo vital fuera de rango. LED ENCENDIDO"));
  } else {
    digitalWrite(LED_PIN, LOW);
    Serial.println(F("OK: Signos vitales normales. LED APAGADO"));
  }
}

// Conecta/reconecta al broker y se suscribe al topic de respuesta.
void connectMqtt() {
  if (WiFi.status() != WL_CONNECTED) return;

  // TLS: en produccion reemplazar por wifiClient.setCACert(CA_CERT) con el
  // certificado del broker. setInsecure() acepta self-signed (dev).
#if USE_MQTT_TLS
  wifiClient.setInsecure();
#endif

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  mqtt.setKeepAlive(60);

  int retries = 5;
  while (!mqtt.connected() && retries-- > 0) {
    Serial.print(F("Conectando a broker MQTT..."));
    String clientId = String(DEVICE_ID) + "-" + String(random(0xffff), HEX);

    bool ok = (strlen(MQTT_USER) > 0)
      ? mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS)
      : mqtt.connect(clientId.c_str());

    if (ok) {
      Serial.println(F(" conectado!"));
      String respTopic = String(TOPIC_RESPONSE_PREFIX) + "/" + DEVICE_ID;
      mqtt.subscribe(respTopic.c_str());
      Serial.print(F("Suscrito a "));
      Serial.println(respTopic);
    } else {
      Serial.print(F(" fallo, rc="));
      Serial.print(mqtt.state());
      Serial.println(F(" reintentando en 3s"));
      delay(3000);
    }
  }
}

// ============================================
// PUBLICACION DE TELEMETRIA AL BROKER MQTT
// Payload: { deviceId, temperature, heartRate, batteryLevel, timestamp }
// El collar NO manda bovineId ni userId: el backend los resuelve desde el
// Collar registrado para este deviceId. Reasignar el collar a otro bovino se
// hace en la app, sin reflashear el ESP32.
// ============================================
void publishTelemetry(float heartRate, double temperature) {
  if (!mqtt.connected()) connectMqtt();
  if (!mqtt.connected()) {
    Serial.println(F("Sin conexion MQTT. No se pudo publicar."));
    return;
  }

  int battery = readBatteryLevel();

#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<256> doc;
#endif
  doc["deviceId"]     = DEVICE_ID;
  doc["temperature"]  = round(temperature * 100) / 100.0;
  doc["heartRate"]    = round(heartRate * 10) / 10.0;
  doc["batteryLevel"] = battery;
  doc["timestamp"]    = String(millis()); // string para compatibilidad con TelemetryMessage.Timestamp (string?) en .NET

  char buffer[256];
  size_t n = serializeJson(doc, buffer);

  Serial.print(F("Publicando telemetria: "));
  Serial.println(buffer);

  if (mqtt.publish(TOPIC_TELEMETRY, buffer, n)) {
    Serial.println(F("Telemetria publicada. Esperando respuesta del backend..."));
  } else {
    Serial.println(F("Error al publicar telemetria."));
  }
}

// ============================================
// SETUP
// ============================================
void setup() {
  Serial.begin(115200);
  unsigned long serialWaitStart = millis();
  while (!Serial && (millis() - serialWaitStart < 2000)) delay(10);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  printHeader("VacApp — Monitor de Signos Vitales Bovinos (MQTT)");
  Serial.println(F("MAX30102 (BPM) + MLX90614 (Temperatura)"));
  Serial.print(F("Dispositivo (DEVICE_ID): "));
  Serial.println(DEVICE_ID);
  Serial.println();

  connectWiFi();
  connectMqtt();
  Serial.println();

  Serial.println(F("Inicializando sensores..."));
  maxReader.begin();
  tempReader.begin();
  Serial.println();

  appState = STATE_WAIT_MAX_PROMPT;
}

// ============================================
// LOOP — MAQUINA DE ESTADOS
// ============================================
void loop() {
  // Mantener viva la conexion MQTT y procesar mensajes entrantes (respuestas).
  if (!mqtt.connected()) connectMqtt();
  mqtt.loop();

  switch (appState) {

    case STATE_WAIT_MAX_PROMPT:
      Serial.println(F("Listo para medir ritmo cardiaco (BPM)."));
      Serial.println(F("Escribe 'si' para comenzar:"));
      appState = STATE_INIT;
      break;

    case STATE_INIT:
      if (waitForUserConfirmation()) {
        vitals.reset();
        maxReader.fillInitialBuffers();
        stateStartMs = millis();
        appState = STATE_READING_MAX;
      }
      break;

    case STATE_READING_MAX: {
      unsigned long elapsed = millis() - stateStartMs;

      if (elapsed >= TIEMPO_LECTURA_MAX) {
        printHeader("Lectura BPM Completada");
        Serial.println(F("Ahora mide temperatura corporal."));
        Serial.println(F("Escribe 'si' para continuar:"));
        appState = STATE_WAIT_MLX_PROMPT;
        break;
      }

      maxReader.stepAndComputeAndPrint();

      if (maxReader.isHeartRateValid()) {
        vitals.bpmSum += maxReader.getHeartRate();
        vitals.bpmCount++;
      }

      static unsigned long lastProgress = 0;
      if (millis() - lastProgress >= 5000) {
        lastProgress = millis();
        printProgress(elapsed, TIEMPO_LECTURA_MAX);
      }

      delay(10);
      break;
    }

    case STATE_WAIT_MLX_PROMPT:
      if (waitForUserConfirmation()) {
        printHeader("Midiendo Temperatura Corporal");
        Serial.println(F("Acerca el sensor al bovino."));
        stateStartMs = millis();
        appState = STATE_READING_MLX;
      }
      break;

    case STATE_READING_MLX: {
      unsigned long elapsed = millis() - stateStartMs;

      if (elapsed >= TIEMPO_LECTURA_MLX) {
        appState = STATE_SENDING_DATA;
        break;
      }

      double temp = tempReader.readObjectTemp();
      if (temp > 0) {
        vitals.tempSum += temp;
        vitals.tempCount++;
        Serial.print(F("Temperatura: "));
        Serial.print(temp, 1);
        Serial.println(F(" C"));
      } else {
        Serial.println(F("Acerca mas el sensor al bovino..."));
      }

      delay(500);
      break;
    }

    case STATE_SENDING_DATA: {
      printHeader("Resumen de Mediciones");

      float  bpmAvg  = vitals.getBpmAvg();
      double tempAvg = vitals.getTempAvg();

      Serial.print(F("Ritmo Cardiaco: "));
      if (vitals.bpmCount > 0) {
        Serial.print(bpmAvg, 0);
        Serial.print(F(" BPM ("));
        Serial.print(vitals.bpmCount);
        Serial.println(F(" muestras)"));
      } else {
        Serial.println(F("Sin datos validos"));
      }

      Serial.print(F("Temperatura:    "));
      if (vitals.tempCount > 0) {
        Serial.print(tempAvg, 1);
        Serial.print(F(" C ("));
        Serial.print(vitals.tempCount);
        Serial.println(F(" muestras)"));
      } else {
        Serial.println(F("Sin datos validos"));
      }

      Serial.print(F("Bateria:        "));
      Serial.print(readBatteryLevel());
      Serial.println(F(" %"));

      // Rango normal bovino: 38.0–39.5 C / 40–80 BPM
      Serial.println(F("Rango normal bovino: 38.0-39.5 C | 40-80 BPM"));
      Serial.println();

      if (vitals.bpmCount > 0 && vitals.tempCount > 0) {
        publishTelemetry(bpmAvg, tempAvg);
      } else {
        Serial.println(F("Datos insuficientes para publicar."));
      }

      appState = STATE_DONE;
      donePromptShown = false;
      break;
    }

    case STATE_DONE:
      if (!donePromptShown) {
        printHeader("Medicion Finalizada");
        Serial.println(F("Escribe 'si' para medir de nuevo."));
        donePromptShown = true;
      }
      if (waitForUserConfirmation()) {
        appState = STATE_WAIT_MAX_PROMPT;
      }
      delay(10);
      break;
  }
}
