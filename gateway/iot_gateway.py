import csv
import json
import math
import os
import time
from collections import deque
from datetime import datetime
from pathlib import Path

import paho.mqtt.client as mqtt
import requests


ESP32_BASE_URL = os.getenv("ESP32_BASE_URL", "").rstrip("/")
COREIOT_HOST = os.getenv("COREIOT_HOST", "app.coreiot.io")
COREIOT_PORT = int(os.getenv("COREIOT_PORT", "1883"))
COREIOT_GATEWAY_TOKEN = os.getenv("COREIOT_GATEWAY_TOKEN", "").strip()
COREIOT_CHILD_DEVICE_NAME = os.getenv(
    "COREIOT_CHILD_DEVICE_NAME", "YoloUNO_ESP32S3"
).strip()
GATEWAY_API_TOKEN = os.getenv("GATEWAY_API_TOKEN", "").strip()
POLL_INTERVAL_SEC = max(1, int(os.getenv("POLL_INTERVAL_SEC", "4")))
CSV_LOG_FILE = os.getenv(
    "CSV_LOG_FILE", str(Path(__file__).with_name("gateway_edge_log.csv"))
)
ESP32_API_URL = f"{ESP32_BASE_URL}/api/gateway/telemetry"
ESP32_CTRL_URL = f"{ESP32_BASE_URL}/api/gateway/control"
CSV_HEADER = [
    "timestamp",
    "temperature",
    "humidity",
    "temp_moving_avg",
    "hum_moving_avg",
    "anomaly_score",
    "is_anomaly",
    "ac_state",
    "ac_temp",
    "auto_tinyml",
    "rssi",
]

temp_window = deque(maxlen=5)
hum_window = deque(maxlen=5)
total_anomaly_events = 0
last_anomaly_state = False


def init_csv():
    if not os.path.exists(CSV_LOG_FILE) or os.path.getsize(CSV_LOG_FILE) == 0:
        with open(CSV_LOG_FILE, mode="w", newline="", encoding="utf-8") as file:
            csv.writer(file).writerow(CSV_HEADER)
        return

    with open(CSV_LOG_FILE, mode="r", newline="", encoding="utf-8") as file:
        existing_header = next(csv.reader(file), [])
    if existing_header != CSV_HEADER:
        raise RuntimeError(
            f"CSV schema does not match {CSV_LOG_FILE}; choose a new CSV_LOG_FILE path."
        )


def append_csv(row):
    with open(CSV_LOG_FILE, mode="a", newline="", encoding="utf-8") as file:
        csv.writer(file).writerow(row)


def publish_json(client, topic, payload):
    result = client.publish(topic, json.dumps(payload), qos=1)
    if result.rc != mqtt.MQTT_ERR_SUCCESS:
        print(f"[MQTT] Khong the xep hang telemetry (ma loi {result.rc})")
        return False
    return True


def on_connect(client, _userdata, _flags, reason_code, _properties=None):
    if reason_code == 0:
        print(f"[MQTT] Da ket noi CoreIoT ({COREIOT_HOST})")
        client.subscribe("v1/gateway/rpc")
        result = client.publish(
            "v1/gateway/connect",
            json.dumps({"device": COREIOT_CHILD_DEVICE_NAME}),
            qos=1,
        )
        if result.rc != mqtt.MQTT_ERR_SUCCESS:
            print(
                "[Gateway] Khong the dang ky child device sau khi ket noi lai "
                f"(ma loi {result.rc})"
            )
    else:
        print(f"[MQTT] Ket noi CoreIoT that bai: {reason_code}")


def on_message(client, _userdata, msg):
    request_id = None
    device_name = None
    try:
        payload = json.loads(msg.payload.decode("utf-8"))
        if not isinstance(payload, dict):
            raise ValueError("RPC payload must be a JSON object")

        device_name = payload.get("device")
        if device_name != COREIOT_CHILD_DEVICE_NAME:
            print(f"[MQTT RPC] Bo qua thiet bi khong ho tro: {device_name!r}")
            return

        data = payload.get("data")
        if not isinstance(data, dict):
            raise ValueError("Gateway RPC data must be an object")
        request_id = data.get("id")
        if isinstance(request_id, bool) or not isinstance(request_id, int):
            raise ValueError("Gateway RPC id must be an integer")

        method = data.get("method")
        params = data.get("params")
        if method in ("setStateAC", "gwSetAC"):
            if not isinstance(params, bool):
                raise ValueError("AC power parameter must be boolean")
            response = requests.post(
                ESP32_CTRL_URL,
                params={"power": "on" if params else "off"},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = params
        elif method == "setTempAC":
            if isinstance(params, bool) or not isinstance(params, (int, float)):
                raise ValueError("AC temperature parameter must be numeric")
            if not math.isfinite(params) or not 16 <= params <= 32:
                raise ValueError("AC temperature must be between 16 and 32")
            target_temp = int(math.floor(params + 0.5))
            response = requests.post(
                ESP32_CTRL_URL,
                params={"temp": str(target_temp)},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = target_temp
        elif method == "setSleepTimerAC":
            if isinstance(params, bool) or not isinstance(params, (int, float)):
                raise ValueError("Sleep timer parameter must be numeric")
            if (
                not math.isfinite(params)
                or not 0 <= params <= 8
                or abs(params * 2 - round(params * 2)) > 1e-9
            ):
                raise ValueError("Sleep timer must be between 0 and 8 in 0.5-hour steps")
            timer_hours = round(params * 2) / 2
            response = requests.post(
                ESP32_CTRL_URL,
                params={"timer": f"{timer_hours:.1f}"},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = timer_hours
        elif method == "setStateAUTO":
            if not isinstance(params, bool):
                raise ValueError("AUTO TinyML parameter must be boolean")
            response = requests.post(
                ESP32_CTRL_URL,
                params={"auto_tinyml": "true" if params else "false"},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = params
        elif method == "getTempAC":
            response = requests.get(ESP32_API_URL, timeout=3)
            response.raise_for_status()
            telemetry = response.json()
            if not isinstance(telemetry, dict):
                raise ValueError("ESP32 telemetry response must be a JSON object")
            value = int(telemetry["ac_temp"])
            if not 16 <= value <= 32:
                raise ValueError("ESP32 AC temperature response is invalid")
            response_data = value
        elif method == "setFanAC":
            if isinstance(params, bool) or not isinstance(params, (str, int)):
                raise ValueError("AC fan parameter must be string or integer")
            fan_value = str(params).strip().lower()
            fan_aliases = {
                "low": "1",
                "min": "1",
                "med": "2",
                "medium": "2",
                "high": "3",
                "max": "3",
            }
            fan_value = fan_aliases.get(fan_value, fan_value)
            if fan_value not in ("1", "2", "3", "auto", "turbo", "silence"):
                raise ValueError("Unsupported AC fan value")
            response = requests.post(
                ESP32_CTRL_URL,
                params={"fan": fan_value},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = fan_value
        elif method == "setModeAC":
            if not isinstance(params, str):
                raise ValueError("AC mode parameter must be a string")
            mode_value = params.strip().lower()
            if mode_value not in ("cool", "dry", "auto", "heat", "fan"):
                raise ValueError("Unsupported AC mode")
            response = requests.post(
                ESP32_CTRL_URL,
                params={"mode": mode_value},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = mode_value
        elif method in ("setTurboAC", "setSilenceAC"):
            if not isinstance(params, bool):
                raise ValueError("AC feature parameter must be boolean")
            param_name = "turbo" if method == "setTurboAC" else "silence"
            response = requests.post(
                ESP32_CTRL_URL,
                params={param_name: "on" if params else "off"},
                headers={"X-Gateway-Token": GATEWAY_API_TOKEN},
                timeout=3,
            )
            response.raise_for_status()
            response_data = params
        elif method in (
            "getStateAC",
            "getStateAUTO",
            "getFanAC",
            "getModeAC",
            "getTurboAC",
            "getSilenceAC",
            "getSleepTimerAC",
        ):
            response = requests.get(ESP32_API_URL, timeout=3)
            response.raise_for_status()
            telemetry = response.json()
            if not isinstance(telemetry, dict):
                raise ValueError("ESP32 telemetry response must be a JSON object")
            key = {
                "getStateAC": "ac_state",
                "getStateAUTO": "auto_tinyml",
                "getFanAC": "ac_fan",
                "getModeAC": "ac_mode",
                "getTurboAC": "ac_turbo",
                "getSilenceAC": "ac_silence",
                "getSleepTimerAC": "ac_timer_half_hours",
            }[method]
            value = telemetry[key]
            if method == "getSleepTimerAC":
                if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= 16:
                    raise ValueError("ESP32 sleep timer response is invalid")
                response_data = value / 2
            elif method in ("getStateAC", "getStateAUTO", "getTurboAC", "getSilenceAC"):
                if not isinstance(value, bool):
                    raise ValueError("ESP32 state response must be boolean")
                response_data = value
            elif method in ("getFanAC", "getModeAC"):
                if not isinstance(value, str):
                    raise ValueError("ESP32 string state response is invalid")
                response_data = value
            else:
                response_data = value
        else:
            raise ValueError(f"Unsupported RPC method: {method!r}")

        publish_json(
            client,
            "v1/gateway/rpc",
            {"device": device_name, "id": request_id, "data": response_data},
        )
    except (
        UnicodeDecodeError,
        json.JSONDecodeError,
        KeyError,
        TypeError,
        ValueError,
        OverflowError,
        requests.RequestException,
    ) as error:
        print(f"[Gateway RPC] Khong the chuyen tiep RPC: {error}")
        if (
            isinstance(request_id, int)
            and not isinstance(request_id, bool)
            and device_name == COREIOT_CHILD_DEVICE_NAME
        ):
            publish_json(
                client,
                "v1/gateway/rpc",
                {
                    "device": device_name,
                    "id": request_id,
                    "data": {"error": str(error)},
                },
            )


def create_mqtt_client():
    try:
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:
        client = mqtt.Client()
    client.username_pw_set(COREIOT_GATEWAY_TOKEN)
    client.on_connect = on_connect
    client.on_message = on_message
    client.reconnect_delay_set(min_delay=1, max_delay=30)
    return client


def connect_mqtt(client):
    while True:
        try:
            client.connect(COREIOT_HOST, COREIOT_PORT, keepalive=60)
            return
        except OSError as error:
            print(f"[MQTT] Chua ket noi duoc CoreIoT: {error}; thu lai sau 5 giay")
            time.sleep(5)


def connect_child_device(client):
    payload = {"device": COREIOT_CHILD_DEVICE_NAME}
    result = client.publish(
        "v1/gateway/connect", json.dumps(payload), qos=1
    )
    if result.rc != mqtt.MQTT_ERR_SUCCESS:
        raise RuntimeError(
            f"Khong the dang ky child device voi CoreIoT (ma loi {result.rc})"
        )
    result.wait_for_publish(timeout=10)
    if not result.is_published():
        raise RuntimeError("Het thoi gian cho CoreIoT xac nhan child device")
    print(f"[Gateway] Da dang ky child device: {COREIOT_CHILD_DEVICE_NAME}")


def disconnect_child_device(client):
    result = client.publish(
        "v1/gateway/disconnect",
        json.dumps({"device": COREIOT_CHILD_DEVICE_NAME}),
        qos=1,
    )
    if result.rc != mqtt.MQTT_ERR_SUCCESS:
        print(
            "[Gateway] Khong the thong bao child device ngat ket noi "
            f"(ma loi {result.rc})"
        )
        return
    result.wait_for_publish(timeout=5)


def publish_child_telemetry(client, values):
    payload = {
        COREIOT_CHILD_DEVICE_NAME: [
            {"ts": int(time.time() * 1000), "values": values}
        ]
    }
    return publish_json(client, "v1/gateway/telemetry", payload)


def run_gateway():
    global total_anomaly_events, last_anomaly_state

    if not ESP32_BASE_URL:
        raise RuntimeError("Can cau hinh ESP32_BASE_URL, vi du http://192.168.1.15")
    if not COREIOT_GATEWAY_TOKEN:
        raise RuntimeError(
            "Can cau hinh COREIOT_GATEWAY_TOKEN bang access token cua gateway device."
        )
    if not COREIOT_CHILD_DEVICE_NAME:
        raise RuntimeError("COREIOT_CHILD_DEVICE_NAME khong duoc de trong.")
    if not GATEWAY_API_TOKEN:
        raise RuntimeError("Can cau hinh GATEWAY_API_TOKEN de xac thuc lenh toi ESP32.")

    init_csv()
    client = create_mqtt_client()
    session = requests.Session()
    connect_mqtt(client)
    client.loop_start()

    child_connected = False
    try:
        connect_child_device(client)
        child_connected = True
        print(
            f"[Gateway] Lay du lieu cho {COREIOT_CHILD_DEVICE_NAME} "
            f"tu ESP32 tai {ESP32_API_URL}"
        )
        while True:
            now_str = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
            try:
                response = session.get(ESP32_API_URL, timeout=3)
                response.raise_for_status()
                data = response.json()
                if not isinstance(data, dict):
                    raise ValueError("ESP32 telemetry response must be a JSON object")

                if not data.get("ready", False) or not data.get("node_online", False):
                    publish_child_telemetry(client, {"gw_node_online": False})
                    print(f"[{now_str}] Node ESP32 chua co du lieu moi.")
                    time.sleep(POLL_INTERVAL_SEC)
                    continue

                temp = float(data["temperature"])
                hum = float(data["humidity"])
                score = float(data["anomaly_score"])
                is_anomaly = data["is_anomaly"]
                ac_state = data["ac_state"]
                ac_temp = int(data["ac_temp"])
                auto_tinyml = data["auto_tinyml"]
                rssi = int(data["rssi"])

                if (
                    not all(math.isfinite(value) for value in (temp, hum, score))
                    or not 0 <= hum <= 100
                    or not 0 <= score <= 1
                    or not isinstance(is_anomaly, bool)
                    or not isinstance(ac_state, bool)
                    or not isinstance(auto_tinyml, bool)
                    or not 16 <= ac_temp <= 32
                ):
                    raise ValueError("ESP32 telemetry contains invalid sensor or AC values")

                temp_window.append(temp)
                hum_window.append(hum)
                temp_avg = round(sum(temp_window) / len(temp_window), 2)
                hum_avg = round(sum(hum_window) / len(hum_window), 2)

                if is_anomaly and not last_anomaly_state:
                    total_anomaly_events += 1
                last_anomaly_state = is_anomaly

                append_csv(
                    [
                        now_str,
                        temp,
                        hum,
                        temp_avg,
                        hum_avg,
                        score,
                        is_anomaly,
                        ac_state,
                        ac_temp,
                        auto_tinyml,
                        rssi,
                    ]
                )

                telemetry = {
                    "temperature": temp_avg,
                    "humidity": hum_avg,
                    "anomaly_score": score,
                    "is_anomaly": is_anomaly,
                    "ac_state": ac_state,
                    "ac_temp": ac_temp,
                    "auto_tinyml": auto_tinyml,
                    "gw_temp_avg": temp_avg,
                    "gw_hum_avg": hum_avg,
                    "gw_anomaly_count": total_anomaly_events,
                    "gw_node_online": True,
                    "gw_wifi_rssi": rssi,
                }
                for optional_key in (
                    "ac_fan",
                    "ac_mode",
                    "ac_turbo",
                    "ac_silence",
                    "ac_timer_half_hours",
                ):
                    if optional_key in data:
                        telemetry[optional_key] = data[optional_key]
                publish_child_telemetry(client, telemetry)
                print(
                    f"[{now_str}] LAN->CoreIoT OK | Temp: {temp:.1f}°C "
                    f"(TB: {temp_avg:.1f}°C) | Hum: {hum:.1f}% "
                    f"(TB: {hum_avg:.1f}%) | AnomalyCount: {total_anomaly_events}"
                )
            except (
                requests.RequestException,
                KeyError,
                TypeError,
                ValueError,
                OverflowError,
            ) as error:
                print(f"[{now_str}] Loi doc telemetry ESP32: {error}")
                publish_child_telemetry(client, {"gw_node_online": False})

            time.sleep(POLL_INTERVAL_SEC)
    finally:
        session.close()
        if child_connected:
            disconnect_child_device(client)
        client.loop_stop()
        client.disconnect()


if __name__ == "__main__":
    try:
        run_gateway()
    except KeyboardInterrupt:
        print("\n[Gateway] Da dung chuong trinh.")
