#!/usr/bin/env python3
"""
VacApp — Simulador de collar IoT (MQTT).

No hay hardware fisico: este script hace de collar ESP32. Publica telemetria
biometrica al broker MQTT exactamente como lo haria el dispositivo real, y se
suscribe al topic de respuesta para mostrar lo que el collar haria con su LED.

Para el broker y el backend, este simulador es indistinguible de un ESP32 real.

Uso:
    pip install -r requirements.txt
    python simulator.py                 # broker en localhost:1883
    python simulator.py --host 192.168.1.100 --interval 5
    python simulator.py --scenario fever   # fuerza un escenario puntual
"""

import argparse
import json
import random
import time
from datetime import datetime, timezone

import paho.mqtt.client as mqtt

TOPIC_TELEMETRY = "vacapp/telemetry"
TOPIC_RESPONSE_PREFIX = "vacapp/telemetry/response"

# Rangos normales bovinos (deben coincidir con BovineVitalRanges del backend).
TEMP_MIN, TEMP_MAX = 38.0, 39.5
HR_MIN, HR_MAX = 40.0, 80.0

# Escenarios de demo: (temperatura, ritmo cardiaco)
SCENARIOS = {
    "normal":      lambda: (round(random.uniform(38.2, 39.3), 1), round(random.uniform(45, 75))),
    "fever":       lambda: (round(random.uniform(40.0, 41.5), 1), round(random.uniform(45, 75))),
    "hypothermia": lambda: (round(random.uniform(36.0, 37.8), 1), round(random.uniform(45, 75))),
    "tachycardia": lambda: (round(random.uniform(38.2, 39.3), 1), round(random.uniform(90, 130))),
    "critical":    lambda: (round(random.uniform(40.5, 42.0), 1), round(random.uniform(95, 140))),
}


def on_connect(client, userdata, flags, rc, *args):
    device_id = userdata["device_id"]
    if rc == 0:
        print(f"[OK] Conectado al broker. Suscrito a respuestas de {device_id}.")
        client.subscribe(f"{TOPIC_RESPONSE_PREFIX}/{device_id}")
    else:
        print(f"[ERROR] Conexion fallida, codigo {rc}")


def on_message(client, userdata, msg):
    try:
        data = json.loads(msg.payload.decode())
    except json.JSONDecodeError:
        print(f"[WARN] Respuesta no parseable: {msg.payload!r}")
        return

    led = "LED ENCENDIDO ⚠" if data.get("isAlert") else "LED APAGADO"
    print(f"   <- Respuesta backend: {data.get('message')} ({led})\n")


def build_payload(args, battery):
    if args.scenario:
        temp, hr = SCENARIOS[args.scenario]()
    else:
        # Mayoria de lecturas normales, con anomalias ocasionales para la demo.
        name = random.choices(
            population=list(SCENARIOS.keys()),
            weights=[60, 12, 8, 12, 8],
            k=1,
        )[0]
        temp, hr = SCENARIOS[name]()
        print(f"-> Escenario: {name}")

    # No bovineId/userId: the backend resolves them from the Collar registered
    # for this deviceId. Register a collar with this deviceId in the app first.
    return {
        "deviceId": args.device_id,
        "temperature": temp,
        "heartRate": hr,
        "batteryLevel": battery,
        "timestamp": datetime.now(timezone.utc).isoformat(),
    }


def main():
    parser = argparse.ArgumentParser(description="Simulador de collar IoT VacApp (MQTT)")
    parser.add_argument("--host", default="localhost", help="Host del broker MQTT")
    parser.add_argument("--port", type=int, default=1883, help="Puerto del broker MQTT (8883 con TLS)")
    parser.add_argument("--username", default="", help="Usuario MQTT (vacio = anonimo)")
    parser.add_argument("--password", default="", help="Password MQTT")
    parser.add_argument("--tls", action="store_true", help="Conectar con TLS (broker en 8883)")
    parser.add_argument("--ca-cert", default="", help="Ruta al certificado CA del broker (TLS)")
    parser.add_argument("--tls-insecure", action="store_true",
                        help="No validar el certificado del broker (solo dev / self-signed)")
    parser.add_argument("--device-id", default="esp32-001",
                        help="ID del dispositivo (debe tener un Collar registrado en la app)")
    parser.add_argument("--interval", type=float, default=5.0, help="Segundos entre publicaciones")
    parser.add_argument("--count", type=int, default=0, help="Cuantas publicar (0 = infinito)")
    parser.add_argument("--scenario", choices=list(SCENARIOS.keys()),
                        help="Forzar un escenario en cada publicacion")
    args = parser.parse_args()

    # paho-mqtt 2.x requires an explicit callback API version; VERSION1 keeps the
    # classic on_connect/on_message signatures used below. Fall back for paho 1.x.
    try:
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION1, userdata={"device_id": args.device_id})
    except (AttributeError, TypeError):
        client = mqtt.Client(userdata={"device_id": args.device_id})
    if args.username:
        client.username_pw_set(args.username, args.password)
    if args.tls or args.port == 8883:
        client.tls_set(ca_certs=args.ca_cert or None)
        if args.tls_insecure:
            client.tls_insecure_set(True)
    client.on_connect = on_connect
    client.on_message = on_message

    print(f"Conectando a {args.host}:{args.port} ...")
    client.connect(args.host, args.port, keepalive=60)
    client.loop_start()

    battery = 100
    sent = 0
    try:
        while args.count == 0 or sent < args.count:
            payload = build_payload(args, battery)
            client.publish(TOPIC_TELEMETRY, json.dumps(payload))
            print(f"-> Publicado: {json.dumps(payload)}")

            sent += 1
            # La bateria del collar baja lentamente con el tiempo.
            battery = max(0, battery - random.randint(0, 2))
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("\nDetenido por el usuario.")
    finally:
        client.loop_stop()
        client.disconnect()


if __name__ == "__main__":
    main()
