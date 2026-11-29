# VacApp / BoviSense — Simulación ESP32 en Wokwi

Esta carpeta contiene un proyecto completo y listo para probar el flujo real de un ESP32 con Wi-Fi, MQTT, JSON y LED de alerta en **[Wokwi](https://wokwi.com/)**, sin necesidad de conectar los sensores físicos (`MAX30102` y `MLX90614`).

## ¿Qué hay en el circuito simulado?
* **ESP32 DevKit v1** conectado a `Wokwi-GUEST`.
* **Potenciómetro 1 (`GPIO34`):** Simula temperatura corporal (`36.0 °C` a `42.0 °C`). Inicia en ~`38.6 °C` (normal).
* **Potenciómetro 2 (`GPIO35`):** Simula frecuencia cardíaca (`40` a `140 BPM`). Inicia en ~`62 BPM` (normal).
* **LED Rojo (`GPIO2`):** Se enciende automáticamente cuando el backend responde `isAlert: true`.

---

## Cómo cargarlo en Wokwi.com (2 minutos)

1. Abrí **[wokwi.com](https://wokwi.com/)** y creá un proyecto nuevo **ESP32** (*Start from Scratch → ESP32*).
2. Copiá el contenido de [`sketch.ino`](./sketch.ino) y pegalo en la pestaña `sketch.ino` de Wokwi.
3. Hacé clic en la pestaña **`diagram.json`** en Wokwi, borrá su contenido y pegá el de [`diagram.json`](./diagram.json).
4. Andá a la pestaña **Library Manager** (el ícono de libros / pestaña `Library Manager` en Wokwi) y agregá estas 2 librerías (o creá el archivo `libraries.txt` con su contenido):
   - `PubSubClient`
   - `ArduinoJson`

---

## Cómo conectar Wokwi con tu Backend local

Como Wokwi se ejecuta en internet (en la nube), **no puede conectarse a `localhost:1883`** de tu computadora. Tenés dos formas de conectarlos:

### Opción A: Broker MQTT público temporal (La más rápida)
1. En [`sketch.ino`](./sketch.ino), dejá `MQTT_HOST = "broker.hivemq.com"` y `MQTT_PORT = 1883`.
2. En el `.env` de tu backend (`REPO/Web-Services/VacApp-Bovinova-Platform/.env`), cambiá temporalmente:
   ```env
   MQTT_HOST=broker.hivemq.com
   MQTT_PORT=1883
   ```
3. Reiniciá el backend (`dotnet run`) y dale **Play** en Wokwi.
4. *(Recordá volver a `MQTT_HOST=localhost` en tu `.env` cuando termines de probar Wokwi).*

> **Tip:** Si usás `broker.hivemq.com`, otro usuario podría publicar en el mismo topic público si coincide el nombre. Para evitar cruces, podés cambiar `vacapp/telemetry` por ejemplo a `vacapp-franco/telemetry` tanto en el `.env` como en `sketch.ino`.

### Opción B: Exponer tu Mosquitto local con túnel TCP (`ssh` Pinggy o `ngrok`)
1. Dejá tu backend con `MQTT_HOST=localhost`.
2. Asegurate de tener corriendo Docker Mosquitto (`docker compose -f docker-compose.mqtt.yml up -d`).
3. En una terminal ejecutá (sin instalar nada, vía SSH):
   ```bash
   ssh -T -p 443 -o StrictHostKeyChecking=no -o ServerAliveInterval=30 -R0:127.0.0.1:1883 tcp@free.pinggy.io
   ```
   *(O si ya usás ngrok: `ngrok tcp 1883`)*.
4. Copiá el host y puerto que te imprime (ej. `tcp://xxxxx.run.pinggy-free.link:41477`) y ponelos en `MQTT_HOST` y `MQTT_PORT` dentro de `sketch.ino`.

---

## Qué probar en vivo
1. Con `DEVICE_ID = "COL-001"` (Margarita), dale **Play** en Wokwi.
2. En el monitor serial de Wokwi verás publicarse lecturas normales (`~38.6 °C`, `~62 BPM`) cada 3 segundos y el backend responder `OK (LED APAGADO)`.
3. Girá la perilla de **Temperatura** hacia la derecha por encima de `40.0 °C`.
4. En el siguiente envío:
   - El backend guarda la lectura febril, crea la alerta y responde `ALERT`.
   - El **LED rojo en Wokwi se enciende**.
   - En tu app React (Monitoreo IoT), la tarjeta pasa a rojo y la IA predictiva sube el riesgo a **Alto (>90%)**.
5. Girá la perilla de vuelta a `~38.6 °C` y verás apagarse el LED y recuperarse el diagnóstico.
