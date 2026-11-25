#!/usr/bin/env python3
"""
VacApp — Simulador de collar IoT (MQTT) con Inercia Biológica Fisiológica.

No hay hardware físico: este script emula con precisión un collar ESP32 real.
A diferencia de un generador puramente aleatorio, este simulador implementa
inercia biológica (proceso autorregresivo continuo): los parámetros vitales
evolucionan con curvas continuas y oscilaciones fisiológicas naturales, idénticas
a las de un bovino monitoreado con sensores médicos reales.

Uso:
    python3 simulator.py --device-id COL-001 --scenario normal --interval 3
    python3 simulator.py --device-id COL-001 --scenario fever --interval 3
    python3 simulator.py --device-id COL-002 --scenario tachycardia --interval 3
"""

import argparse
import json
import random
import time
from datetime import datetime, timezone

import paho.mqtt.client as mqtt

TOPIC_TELEMETRY = "vacapp/telemetry"
TOPIC_RESPONSE_PREFIX = "vacapp/telemetry/response"

# Puntos de partida fisiológicos al activar un escenario (para ver la transición en vivo)
START_POINTS = {
    "normal":      (38.6, 58.0),
    "fever":       (39.0, 62.0),
    "hypothermia": (38.0, 58.0),
    "tachycardia": (38.6, 75.0),
    "critical":    (39.4, 82.0),
}

# Puntos objetivos fisiológicos para cada escenario clínico
# (temperatura_objetivo, ritmo_cardiaco_objetivo)
SCENARIO_TARGETS = {
    "normal":      (38.6, 58.0),   # Eutermia y ritmo basal
    "fever":       (41.0, 72.0),   # Hipertermia febril con compensación circulatoria
    "hypothermia": (36.8, 52.0),   # Descenso térmico progresivo
    "tachycardia": (38.8, 112.0),  # Taquicardia por esfuerzo/estrés con temperatura normal
    "critical":    (41.5, 122.0),  # Hipertermia severa + colapso cardiovascular
}


class BovinePhysiologySimulator:
    """
    Simulador con inercia biológica continua (AR-1 / Ornstein-Uhlenbeck).
    Evita saltos térmicos o cardíacos abruptos irreales entre lecturas sucesivas,
    creando curvas fisiológicas suaves y naturales.
    """

    def __init__(self, scenario="normal"):
        self.scenario = scenario
        start_t, start_h = START_POINTS.get(scenario, (38.6, 58.0))
        # Inicializar en el punto de partida con leve dispersión natural
        self.current_temp = start_t + random.gauss(0, 0.05)
        self.current_hr = start_h + random.gauss(0, 1.0)

        # Para el modo automático sin escenario fijo: gestión de fases continuas
        self.phase_scenario = "normal"
        self.phase_remaining_ticks = random.randint(30, 60)

    def set_scenario(self, scenario):
        self.scenario = scenario

    def step(self):
        active_scenario = self.scenario
        if not active_scenario:
            # Modo automático por fases naturales (no cambia cada lectura)
            if self.phase_remaining_ticks <= 0:
                if self.phase_scenario == "normal":
                    # 80% continuar en normal, 20% episodio transitorio de anomalía
                    if random.random() < 0.20:
                        self.phase_scenario = random.choice(["fever", "tachycardia", "hypothermia"])
                        self.phase_remaining_ticks = random.randint(10, 20)
                    else:
                        self.phase_remaining_ticks = random.randint(25, 50)
                else:
                    # Termina la anomalía y retorna a normal
                    self.phase_scenario = "normal"
                    self.phase_remaining_ticks = random.randint(30, 60)

            self.phase_remaining_ticks -= 1
            active_scenario = self.phase_scenario

        target_t, target_h = SCENARIO_TARGETS.get(active_scenario, (38.6, 58.0))

        # 1. Inercia Térmica (la masa corporal bovina cambia de temperatura suavemente)
        diff_t = target_t - self.current_temp
        if abs(diff_t) > 0.15:
            # Transición hacia el objetivo: sube/baja de forma gradual (máx ~0.35 °C por tick)
            delta_t = max(-0.35, min(0.35, diff_t * 0.45)) + random.gauss(0, 0.02)
        else:
            # Meseta fisiológica: pequeñas fluctuaciones naturales
            delta_t = diff_t * 0.15 + random.gauss(0, 0.03)

        self.current_temp += delta_t
        # Mantener en límites biológicos plausibles
        self.current_temp = max(35.0, min(43.0, self.current_temp))

        # 2. Inercia Cardíaca (el ritmo cardíaco responde con curvas suaves)
        diff_h = target_h - self.current_hr
        if abs(diff_h) > 4.0:
            delta_h = max(-8.0, min(8.0, diff_h * 0.40)) + random.gauss(0, 0.5)
        else:
            delta_h = diff_h * 0.20 + random.gauss(0, 1.0)

        self.current_hr += delta_h
        self.current_hr = max(35.0, min(160.0, self.current_hr))

        return round(self.current_temp, 1), int(round(self.current_hr)), active_scenario


def on_connect(client, userdata, flags, rc, *args):
    device_id = userdata["device_id"]
    if rc == 0:
        print(f"[OK] Conectado exitosamente al broker MQTT.")
        print(f"     Dispositivo: {device_id} | Tópico telemetría: {TOPIC_TELEMETRY}")
        print(f"     Suscrito a respuestas: {TOPIC_RESPONSE_PREFIX}/{device_id}\n")
        client.subscribe(f"{TOPIC_RESPONSE_PREFIX}/{device_id}")
    else:
        print(f"[ERROR] Conexión MQTT fallida con código: {rc}")


def on_message(client, userdata, msg):
    try:
        data = json.loads(msg.payload.decode())
    except json.JSONDecodeError:
        print(f"[WARN] Respuesta no parseable: {msg.payload!r}")
        return

    led = "LED ENCENDIDO ⚠" if data.get("isAlert") else "LED APAGADO"
    print(f"   <- Respuesta backend: {data.get('message')} ({led})")


def main():
    parser = argparse.ArgumentParser(description="Simulador de collar IoT VacApp (MQTT) con Inercia Biológica")
    parser.add_argument("--host", default="localhost", help="Host del broker MQTT")
    parser.add_argument("--port", type=int, default=1883, help="Puerto del broker MQTT (8883 con TLS)")
    parser.add_argument("--username", default="", help="Usuario MQTT (vacío = anónimo)")
    parser.add_argument("--password", default="", help="Password MQTT")
    parser.add_argument("--tls", action="store_true", help="Conectar con TLS (broker en 8883)")
    parser.add_argument("--ca-cert", default="", help="Ruta al certificado CA del broker (TLS)")
    parser.add_argument("--tls-insecure", action="store_true",
                        help="No validar el certificado del broker (solo dev / self-signed)")
    parser.add_argument("--device-id", default="COL-001",
                        help="ID del collar asignado en la app (ej: COL-001, COL-002, COL-004)")
    parser.add_argument("--interval", type=float, default=3.0, help="Segundos entre publicaciones (recomendado: 3.0 para demos)")
    parser.add_argument("--count", type=int, default=0, help="Cantidad de lecturas a publicar (0 = infinito)")
    parser.add_argument("--scenario", choices=list(SCENARIO_TARGETS.keys()),
                        help="Forzar escenario: normal, fever, hypothermia, tachycardia, critical")
    args = parser.parse_args()

    simulator = BovinePhysiologySimulator(scenario=args.scenario)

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
    scenario_desc = args.scenario.upper() if args.scenario else "AUTOMÁTICO / BASAL"
    print(f"Iniciando telemetría para [{args.device_id}] en modo [{scenario_desc}] cada {args.interval}s...")
    print("Presioná Ctrl + C para detener.\n")

    try:
        while args.count == 0 or sent < args.count:
            temp, hr, current_scen = simulator.step()

            payload = {
                "deviceId": args.device_id,
                "temperature": temp,
                "heartRate": hr,
                "batteryLevel": battery,
                "timestamp": datetime.now(timezone.utc).isoformat(),
            }

            client.publish(TOPIC_TELEMETRY, json.dumps(payload))
            print(f"-> [{args.device_id}] ({current_scen.upper()}) Temp: {temp:4.1f} °C | Pulso: {hr:3d} BPM | Bat: {battery:2d}%")

            sent += 1
            if sent % 10 == 0:
                battery = max(10, battery - 1)

            time.sleep(args.interval)

    except KeyboardInterrupt:
        print("\nSimulador detenido por el usuario.")
    finally:
        client.loop_stop()
        client.disconnect()


if __name__ == "__main__":
    main()
