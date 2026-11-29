# VacApp — Simulador de collar IoT (MQTT)

Como el proyecto es **teórico** y no hay collar físico, este simulador hace de
ESP32: publica telemetría biométrica al broker MQTT igual que lo haría el
dispositivo real. Para el broker y el backend es indistinguible de un collar real.

## Requisitos

```bash
pip install -r requirements.txt
```

## Uso

Primero levantá el broker (desde el repo `Web-Services`):

```bash
docker compose -f docker-compose.mqtt.yml up -d
```

Luego corré el simulador:

```bash
# Broker en localhost, telemetría cada 5s (mezcla normal + anomalías)
python simulator.py

# Broker en otra máquina
python simulator.py --host 192.168.1.100 --interval 5

# Forzar un escenario puntual
python simulator.py --scenario fever
python simulator.py --scenario critical --count 3

# Broker desplegado en VM Azure con TLS (8883)
python simulator.py --host vacapp-mqtt.eastus.cloudapp.azure.com --port 8883 \
  --tls --tls-insecure --username vacapp --password TU_PASS
```

> `--tls-insecure` solo con certificado self-signed (demo). Con un certificado
> de Let's Encrypt, omitilo para que valide la cadena.

## Escenarios

| Escenario | Qué simula | ¿Alerta? |
|-----------|------------|----------|
| `normal` | Signos dentro de rango | No |
| `fever` | Temperatura alta (40–41.5 °C) | Sí (Yellow) |
| `hypothermia` | Temperatura baja (36–37.8 °C) | Sí (Yellow) |
| `tachycardia` | Ritmo cardíaco alto (90–130 BPM) | Sí (Yellow) |
| `critical` | Temperatura **y** ritmo fuera de rango | Sí (Red) |

Sin `--scenario`, el simulador manda mayormente lecturas normales con anomalías
ocasionales — ideal para una demo en vivo.

## Qué demuestra

```
[simulator.py] --publica--> [Mosquitto] --consume--> [Backend] --guarda en BD
 vacapp/telemetry                                       + si anómalo => Alerta
                                                              |
 imprime LED ON/OFF <-- vacapp/telemetry/response/esp32-001 <-+
```

El simulador se suscribe al topic de respuesta y muestra qué haría el LED del
collar (encendido si el backend detecta anomalía). La alerta generada aparece
además en la app móvil / dashboard.

## Argumentos

| Flag | Default | Descripción |
|------|---------|-------------|
| `--host` | `localhost` | Host del broker |
| `--port` | `1883` | Puerto del broker (8883 con TLS) |
| `--tls` | off | Conectar con TLS (auto si `--port 8883`) |
| `--tls-insecure` | off | No validar el certificado (self-signed, dev) |
| `--ca-cert` | — | Ruta al CA del broker (TLS con validación) |
| `--username` / `--password` | vacío | Credenciales (broker local = anónimo) |
| `--device-id` | `COL-001` | ID del collar registrado en VacApp (`COL-001`, `COL-002`, etc.) |
| `--interval` | `3.0` | Segundos entre publicaciones |
| `--count` | `0` | Cuántas publicar (0 = infinito) |
| `--scenario` | — | Forzar escenario fijo (`normal`, `fever`, `hypothermia`, `tachycardia`, `critical`) |
