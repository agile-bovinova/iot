"""One-shot E2E publisher: sends a single telemetry reading for Ana at 39.4 C —
above her configured maxTemp (39.3) but below the global default (39.5). Under
the fix this MUST raise an alert.

PRECONDITION: a Collar must be registered in the app with deviceId "esp32-ana"
assigned to Ana's bovine. The server resolves bovineId/userId from that collar;
the payload no longer carries them."""
import json, ssl, sys, time
import paho.mqtt.client as mqtt

HOST = "43564d6c7fc64bdab87b74099fea2dc7.s1.eu.hivemq.cloud"
PORT = 8883
USER = "vacapp"
PASS = "8gLYvSJaGsZDiWvaF6pMw5-S"

payload = json.dumps({
    "deviceId": "esp32-ana",
    "temperature": 39.2,
    "heartRate": 60,
    "batteryLevel": 90,
})

c = mqtt.Client(client_id="e2e-pub")
c.username_pw_set(USER, PASS)
c.tls_set(cert_reqs=ssl.CERT_REQUIRED)

rc = c.connect(HOST, PORT, 30)
c.loop_start()
info = c.publish("vacapp/telemetry", payload, qos=1)
info.wait_for_publish(15)
print(f"[OK] published (rc={rc}, mid={info.mid}): {payload}")
time.sleep(2)
c.loop_stop()
c.disconnect()
