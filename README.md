# CVProject

## Firmware layout

- `src/main.cpp`: hardware initialization and FreeRTOS task startup.
- `src/sensor_task.cpp`: DHT20 acquisition.
- `src/tinyml.cpp`: on-device TensorFlow Lite Micro inference and anomaly reporting.
- `src/ai_task.cpp`: queued web chat processing.
- `src/internet_task.cpp`: internet-ready event handling.
- `src/mainserver.cpp`: web server, WebSocket, Wi-Fi, history and IR control.
- `src/global.cpp`: synchronized sensor snapshots shared between tasks.
- `tinyML/TFL_For_MCU.py`: host-side model training and TFLite export; training does not run on the ESP32.

Build the firmware with `pio run`. The model expects two `float32` inputs in this order:
temperature in °C, then humidity in percent. It returns one anomaly probability.
The current alert threshold is configured in `src/tinyml.cpp`; validate it against
new, independently collected sensor data before relying on alerts.

To enable Groq chat, provide `GROQ_API_KEY` as a local build define and do not commit
the key. The firmware intentionally builds without it and reports that chat is not
configured.

