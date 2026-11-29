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
const char* MQTT_HOST = "192.168.1.100"; // <-- IP local de la PC donde corre Docker Mosquitto (o host de Pinggy)
const int   MQTT_PORT = 1883;            // <-- 1883 local (o puerto de Pinggy)
const char* MQTT_USER = "";              // vacio para Mosquitto local sin auth
const char* MQTT_PASS = "";
#endif

const char* TOPIC_TELEMETRY       = "vacapp/telemetry";
const char* TOPIC_RESPONSE_PREFIX = "vacapp/telemetry/response";

// ============================================
// CONFIGURACION DEL DISPOSITIVO
// ============================================
// Debe COINCIDIR con el deviceId de un collar ACTIVO en la app (ej: "COL-001" o "COL-004").
const char* DEVICE_ID = "COL-004";

// ============================================
// INTERVALO DE ENVIO AUTOMATICO (BUCLE CONTINUO)
// ============================================
const unsigned long PUBLISH_INTERVAL_MS = 3000; // Publica cada 3 segundos sin pedir confirmacion

// ============================================
// PINES Y ACTUADORES
// ============================================
const int LED_PIN         = 2;  // LED integrado + LED externo de alerta
const int BOOT_BUTTON_PIN = 0;  // Boton fisico BOOT del ESP32 (respaldo si no hay sensores I2C)
const int BATTERY_PIN     = 34; // Pin analogico bateria

// ============================================
// SENSORES Y CLIENTE MQTT
// ============================================
Max30102Reader maxReader;
Mlx90614Reader tempReader;

bool maxOk = false;
bool mlxOk = false;

#if USE_MQTT_TLS
WiFiClientSecure wifiClient;   // TLS (puerto 8883)
#else
WiFiClient wifiClient;         // TCP plano (puerto 1883 local)
#endif
PubSubClient mqtt(wifiClient);

unsigned long lastPublishMs = 0;
float lastValidBpm        = 0.0f;
unsigned long lastBpmMs   = 0;

// Modo respaldo con boton BOOT (solo se usa si no hay ningun sensor I2C conectado)
bool demoFeverMode      = false;
bool lastBootState      = HIGH;

// ============================================
// CONEXION WIFI Y MQTT
// ============================================
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.print(F("Conectando a WiFi ("));
  Serial.print(WIFI_SSID);
  Serial.print(F(")"));
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int retries = 30;
  while (WiFi.status() != WL_CONNECTED && retries-- > 0) {
    delay(500);
    Serial.print(F("."));
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(F("[OK] WiFi conectado! IP ESP32: "));
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(F("[ERROR] No se pudo conectar a WiFi (verifica que sea red 2.4 GHz y clave correcta)."));
  }
}

int readBatteryLevel() {
  int raw = analogRead(BATTERY_PIN);
  int percent = map(raw, 0, 4095, 0, 100);
  if (percent < 0)   percent = 0;
  if (percent > 100) percent = 100;
  return percent;
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<256> doc;
#endif
  DeserializationError error = deserializeJson(doc, payload, length);
  if (error) {
    Serial.print(F("[WARN] Error parseando respuesta: "));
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

#if USE_MQTT_TLS
  wifiClient.setInsecure();
#endif

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  mqtt.setKeepAlive(60);

  int retries = 3;
  while (!mqtt.connected() && retries-- > 0) {
    Serial.print(F("Conectando a broker MQTT ("));
    Serial.print(MQTT_HOST);
    Serial.print(F(":"));
    Serial.print(MQTT_PORT);
    Serial.print(F(")... "));

    String clientId = String(DEVICE_ID) + "-" + String(random(0xffff), HEX);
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
      Serial.println(F(". Reintentando en 2s..."));
      delay(2000);
    }
  }
}

void publishTelemetry(float heartRate, double temperature) {
  if (!mqtt.connected()) connectMqtt();
  if (!mqtt.connected()) {
    Serial.println(F("[ERROR] Sin conexion MQTT. No se pudo publicar."));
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
  doc["timestamp"]    = String(millis());

  char buffer[256];
  size_t n = serializeJson(doc, buffer);

  Serial.print(F("-> Publicando: "));
  Serial.println(buffer);

  if (!mqtt.publish(TOPIC_TELEMETRY, buffer, n)) {
    Serial.println(F("[ERROR] Error al publicar telemetria."));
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
  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);

  Serial.println();
  Serial.println(F("============================================"));
  Serial.println(F("  VacApp — Monitor Bovino Continuo (MQTT)"));
  Serial.println(F("============================================"));
  Serial.print(F("Dispositivo (DEVICE_ID): "));
  Serial.println(DEVICE_ID);

  connectWiFi();
  connectMqtt();

  Serial.println(F("\nInicializando sensores I2C (SDA=21, SCL=22)..."));
  maxOk = maxReader.begin();
  mlxOk = tempReader.begin();

  if (maxOk) {
    maxReader.fillInitialBuffers();
  }

  if (!maxOk && !mlxOk) {
    Serial.println(F("[WARN] Ningun sensor I2C detectado. Modo prueba con boton BOOT (GPIO0):"));
    Serial.println(F("       Presiona BOOT para alternar entre NORMAL (38.6 C) y FIEBRE (41.0 C)."));
  }

  Serial.println(F("\n[OK] Iniciando envio automatico continuo cada 3s...\n"));
}

// ============================================
// LOOP CONTINUO AUTOMATICO
// ============================================
void loop() {
  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqtt.connected()) connectMqtt();
  mqtt.loop();

  // Lectura continua no bloqueante del MAX30102 (para mantener FIFO limpio y detectar latidos)
  if (maxOk) {
    maxReader.stepAndComputeAndPrint();
    if (maxReader.isHeartRateValid()) {
      lastValidBpm = (float)maxReader.getHeartRate();
      lastBpmMs    = millis();
    }
  }

  // Si no hay sensores I2C conectados, permitir alternar fiebre con el boton BOOT
  if (!maxOk && !mlxOk) {
    bool bootState = digitalRead(BOOT_BUTTON_PIN);
    if (lastBootState == HIGH && bootState == LOW) {
      demoFeverMode = !demoFeverMode;
      Serial.println(demoFeverMode ? F("[BOTON] Modo FIEBRE activado") : F("[BOTON] Modo NORMAL activado"));
      delay(50);
    }
    lastBootState = bootState;
  }

  // Publicacion periodica automatica cada PUBLISH_INTERVAL_MS
  unsigned long now = millis();
  if (now - lastPublishMs >= PUBLISH_INTERVAL_MS) {
    lastPublishMs = now;

    double tempToSend = 38.6;
    float  bpmToSend  = 60.0f;

    if (mlxOk) {
      double realTemp = tempReader.readObjectTemp();
      if (realTemp > 0) {
        tempToSend = realTemp;
      } else {
        Serial.println(F("[WARN] Lectura MLX90614 fuera de rango (5-60 C)."));
      }
    } else if (!maxOk) {
      // Sin ningun sensor: usar modo boton BOOT
      tempToSend = demoFeverMode ? 41.0 : 38.6;
    }

    if (maxOk) {
      if (lastValidBpm > 0 && (now - lastBpmMs) < 15000) {
        bpmToSend = lastValidBpm;
      } else {
        Serial.println(F("[INFO] Esperando dedo quieto en MAX30102 para BPM real (enviando base 60 BPM)..."));
        bpmToSend = 60.0f;
      }
    } else if (!mlxOk) {
      bpmToSend = demoFeverMode ? 110.0f : 60.0f;
    }

    publishTelemetry(bpmToSend, tempToSend);
  }
}
