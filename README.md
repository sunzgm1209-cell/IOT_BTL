# CVProject

ESP32-S3 smart-room monitor and air-conditioner controller. The ESP32 reads a
DHT20 sensor, runs TinyML anomaly detection locally, serves a web dashboard,
and communicates with CoreIoT over MQTT.

## Data flow

```text
DHT20 -> ESP32 sensor task -> TinyML -> local dashboard / CoreIoT
                                   |
                                   +-> HTTP telemetry -> optional Python gateway -> CoreIoT
CoreIoT RPC / dashboard / gateway -> ESP32 command queue -> IR transmitter -> AC
```

The Python gateway is an optional edge bridge, not a replacement for the
firmware. It polls the ESP32 on the LAN, calculates a five-sample moving
average, logs readings to CSV, counts anomaly transitions, and publishes the
same standard sensor/AC telemetry keys plus `gw_*` aggregate fields. It can
also forward the AC state/temperature RPCs and `getStateAUTO`/`setStateAUTO`
to the ESP32. All AC commands share one firmware queue, and only the server
task sends IR. Automatic AC actions are off by default; enable them through
`setStateAUTO(true)` after validating the model and threshold.

Use a **separate CoreIoT device/access token for the gateway**. The ESP32 keeps
its own device token for direct telemetry and firmware OTA; running two MQTT
clients with the same device token can cause competing device sessions. Add
both devices to the dashboard if you want to compare raw ESP32 telemetry with
gateway aggregates.

## Firmware

- `src/main.cpp`: hardware initialization and FreeRTOS task startup.
- `src/sensor_task.cpp`: DHT20 acquisition.
- `src/tinyml.cpp`: on-device TensorFlow Lite Micro inference and anomaly reporting.
- `src/ai_task.cpp`: queued web chat processing.
- `src/internet_task.cpp`: internet-ready event handling.
- `src/mainserver.cpp`: web server, WebSocket, Wi-Fi, history and IR control.
- `src/coreiot.cpp`: CoreIoT MQTT telemetry, RPC and firmware OTA.
- `src/global.cpp`: synchronized sensor snapshots shared between tasks.
- `gateway/iot_gateway.py`: optional LAN-to-CoreIoT edge gateway.
- `tinyML/TFL_For_MCU.py`: host-side model training and TFLite export; training
  does not run on the ESP32.

Build the firmware with `pio run`. Configure secrets in the environment before
building; they are not stored in the repository:

```powershell
$env:COREIOT_TOKEN = "ESP32-device-access-token"
$env:GATEWAY_API_TOKEN = "random-local-shared-secret"
$env:GROQ_API_KEY = "your-Groq-key"
pio run
```

`GROQ_API_KEY` is optional; chat reports that it is unavailable when unset.
The model expects two `float32` inputs in this order: temperature in °C, then
humidity in percent. It returns one anomaly probability. The current alert
threshold is configured in `src/tinyml.cpp`; validate it against new,
independently collected sensor data before relying on alerts.

## Wi-Fi setup access point

When no Wi-Fi credentials are saved (or connection setup times out), the ESP32
starts the `AKIRA` access point with password `21122006`. This is a fixed,
convenient default and is not suitable for an untrusted/public environment.

## Optional Python gateway

This optional script polls the ESP32 over the LAN and uses CoreIOT's Gateway
MQTT API to register the ESP32 as a child device and forward telemetry/RPC.
Create a separate CoreIOT device for the Python gateway, enable **Is gateway**
for it, and use that device's access token below. This token is different from
the ESP32 firmware's `COREIOT_TOKEN`. The child device is created on first
connection; its default name is `YoloUNO_ESP32S3`.

```powershell
python -m pip install -r gateway/requirements.txt
$env:ESP32_BASE_URL = "http://192.168.1.15"
$env:COREIOT_GATEWAY_TOKEN = "gateway-device-access-token"
$env:COREIOT_CHILD_DEVICE_NAME = "YoloUNO_ESP32S3"
$env:GATEWAY_API_TOKEN = "same-random-local-shared-secret"
python gateway/iot_gateway.py
```

`COREIOT_GATEWAY_TOKEN` authenticates the Python gateway, while
`GATEWAY_API_TOKEN` must match the value used to build the ESP32 firmware and
authenticates local control requests. The ESP32 and host computer must be
reachable on the same LAN. Optional settings: `COREIOT_HOST`, `COREIOT_PORT`,
`POLL_INTERVAL_SEC`, and `CSV_LOG_FILE`.

This uses the Gateway MQTT API, not an IoT Gateway connector plugin. It creates
the child device relation in CoreIOT but does not add a connector to the
separate Gateway Management UI. Gateway RPC updates are accepted asynchronously;
the ESP32 may take a short time to send the IR command.

Run the gateway RPC tests with
`python -m unittest discover -s gateway -p "test_*.py"`.

## Credential hygiene

The previously hard-coded CoreIoT and Groq credentials must be revoked and
rotated in their respective services. Do not reuse the gateway token as the
ESP32 token, and do not commit credentials or local environment files.
