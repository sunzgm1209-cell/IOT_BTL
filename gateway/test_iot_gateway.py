import csv
import json
import os
import tempfile
import unittest
from unittest.mock import Mock, patch

import iot_gateway


class FakeMqttClient:
    def __init__(self):
        self.published = []

    def publish(self, topic, payload, qos=0):
        self.published.append((topic, payload, qos))
        return Mock(rc=iot_gateway.mqtt.MQTT_ERR_SUCCESS)


class GatewayRpcTests(unittest.TestCase):
    def setUp(self):
        self.client = FakeMqttClient()
        self.message = lambda request_id, payload: Mock(
            topic="v1/gateway/rpc",
            payload=json.dumps(
                {
                    "device": iot_gateway.COREIOT_CHILD_DEVICE_NAME,
                    "data": {
                        **json.loads(payload.decode("utf-8")),
                        "id": int(request_id),
                    },
                }
            ).encode("utf-8"),
        )
        response = Mock()
        response.raise_for_status.return_value = None
        self.post_response = response

    @patch.object(iot_gateway.requests, "post")
    def test_forwards_power_rpc_to_authenticated_esp32_endpoint(self, post):
        post.return_value = self.post_response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("42", b'{"method":"setStateAC","params":true}'),
        )

        post.assert_called_once_with(
            iot_gateway.ESP32_CTRL_URL,
            params={"power": "on"},
            headers={"X-Gateway-Token": iot_gateway.GATEWAY_API_TOKEN},
            timeout=3,
        )
        self.assertEqual(
            self.client.published[-1],
            (
                "v1/gateway/rpc",
                json.dumps(
                    {
                        "device": iot_gateway.COREIOT_CHILD_DEVICE_NAME,
                        "id": 42,
                        "data": True,
                    }
                ),
                1,
            ),
        )

    @patch.object(iot_gateway.requests, "post")
    def test_temperature_rounding_matches_firmware(self, post):
        post.return_value = self.post_response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("43", b'{"method":"setTempAC","params":24.5}'),
        )
        self.assertEqual(post.call_args.kwargs["params"], {"temp": "25"})
        self.assertEqual(
            self.client.published[-1],
            (
                "v1/gateway/rpc",
                json.dumps(
                    {
                        "device": iot_gateway.COREIOT_CHILD_DEVICE_NAME,
                        "id": 43,
                        "data": 25,
                    }
                ),
                1,
            ),
        )

    @patch.object(iot_gateway.requests, "post")
    def test_forwards_half_hour_sleep_timer_setting(self, post):
        post.return_value = self.post_response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("53", b'{"method":"setSleepTimerAC","params":5.5}'),
        )

        self.assertEqual(post.call_args.kwargs["params"], {"timer": "5.5"})
        self.assertEqual(
            json.loads(self.client.published[-1][1])["data"],
            5.5,
        )

    @patch.object(iot_gateway.requests, "post")
    def test_rejects_sleep_timer_values_outside_half_hour_steps(self, post):
        iot_gateway.on_message(
            self.client,
            None,
            self.message("54", b'{"method":"setSleepTimerAC","params":5.25}'),
        )

        post.assert_not_called()
        error_response = json.loads(self.client.published[-1][1])
        self.assertEqual(error_response["id"], 54)
        self.assertIn("error", error_response["data"])

    @patch.object(iot_gateway.requests, "get")
    def test_reads_sleep_timer_in_half_hour_units(self, get):
        response = Mock()
        response.raise_for_status.return_value = None
        response.json.return_value = {"ac_timer_half_hours": 11}
        get.return_value = response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("55", b'{"method":"getSleepTimerAC","params":null}'),
        )

        self.assertEqual(
            json.loads(self.client.published[-1][1])["data"],
            5.5,
        )

    @patch.object(iot_gateway.requests, "post")
    def test_forwards_maximum_supported_temperature(self, post):
        post.return_value = self.post_response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("47", b'{"method":"setTempAC","params":32}'),
        )

        self.assertEqual(post.call_args.kwargs["params"], {"temp": "32"})
        self.assertEqual(
            json.loads(self.client.published[-1][1])["data"],
            32,
        )

    @patch.object(iot_gateway.requests, "post")
    def test_rejects_out_of_range_temperature(self, post):
        iot_gateway.on_message(
            self.client,
            None,
            self.message("44", b'{"method":"setTempAC","params":40}'),
        )

        post.assert_not_called()
        self.assertEqual(
            self.client.published[-1][0], "v1/gateway/rpc"
        )
        error_response = json.loads(self.client.published[-1][1])
        self.assertEqual(
            error_response["device"], iot_gateway.COREIOT_CHILD_DEVICE_NAME
        )
        self.assertEqual(error_response["id"], 44)
        self.assertIn("error", error_response["data"])

    @patch.object(iot_gateway.requests, "get")
    def test_reads_power_state_for_coreiot_rpc(self, get):
        response = Mock()
        response.raise_for_status.return_value = None
        response.json.return_value = {"ac_state": True}
        get.return_value = response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("45", b'{"method":"getStateAC","params":null}'),
        )

        get.assert_called_once_with(iot_gateway.ESP32_API_URL, timeout=3)
        self.assertEqual(
            self.client.published[-1],
            (
                "v1/gateway/rpc",
                json.dumps(
                    {
                        "device": iot_gateway.COREIOT_CHILD_DEVICE_NAME,
                        "id": 45,
                        "data": True,
                    }
                ),
                1,
            ),
        )

    @patch.object(iot_gateway.requests, "post")
    def test_forwards_auto_tinyml_state(self, post):
        post.return_value = self.post_response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("46", b'{"method":"setStateAUTO","params":true}'),
        )

        self.assertEqual(post.call_args.kwargs["params"], {"auto_tinyml": "true"})
        self.assertEqual(
            post.call_args.kwargs["headers"]["X-Gateway-Token"],
            iot_gateway.GATEWAY_API_TOKEN,
        )
        self.assertEqual(
            self.client.published[-1],
            (
                "v1/gateway/rpc",
                json.dumps(
                    {
                        "device": iot_gateway.COREIOT_CHILD_DEVICE_NAME,
                        "id": 46,
                        "data": True,
                    }
                ),
                1,
            ),
        )

    @patch.object(iot_gateway.requests, "get")
    def test_reads_maximum_supported_temperature(self, get):
        response = Mock()
        response.raise_for_status.return_value = None
        response.json.return_value = {"ac_temp": 32}
        get.return_value = response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("48", b'{"method":"getTempAC","params":null}'),
        )

        self.assertEqual(
            json.loads(self.client.published[-1][1])["data"],
            32,
        )

    @patch.object(iot_gateway.requests, "post")
    def test_forwards_fan_mode_and_features_rpcs(self, post):
        post.return_value = self.post_response

        iot_gateway.on_message(
            self.client,
            None,
            self.message("49", b'{"method":"setFanAC","params":"high"}'),
        )
        self.assertEqual(post.call_args.kwargs["params"], {"fan": "3"})
        self.assertEqual(json.loads(self.client.published[-1][1])["data"], "3")

        iot_gateway.on_message(
            self.client,
            None,
            self.message("50", b'{"method":"setModeAC","params":"dry"}'),
        )
        self.assertEqual(post.call_args.kwargs["params"], {"mode": "dry"})
        self.assertEqual(json.loads(self.client.published[-1][1])["data"], "dry")

        iot_gateway.on_message(
            self.client,
            None,
            self.message("51", b'{"method":"setTurboAC","params":true}'),
        )
        self.assertEqual(post.call_args.kwargs["params"], {"turbo": "on"})
        self.assertIs(json.loads(self.client.published[-1][1])["data"], True)

        iot_gateway.on_message(
            self.client,
            None,
            self.message("52", b'{"method":"setSilenceAC","params":false}'),
        )
        self.assertEqual(post.call_args.kwargs["params"], {"silence": "off"})
        self.assertIs(json.loads(self.client.published[-1][1])["data"], False)

    def test_registers_child_device_with_gateway_mqtt_api(self):
        publish_info = Mock(
            rc=iot_gateway.mqtt.MQTT_ERR_SUCCESS,
            is_published=Mock(return_value=True),
        )
        self.client.publish = Mock(return_value=publish_info)

        iot_gateway.connect_child_device(self.client)

        self.client.publish.assert_called_once_with(
            "v1/gateway/connect",
            json.dumps({"device": iot_gateway.COREIOT_CHILD_DEVICE_NAME}),
            qos=1,
        )
        publish_info.wait_for_publish.assert_called_once_with(timeout=10)

    def test_publishes_telemetry_for_child_device(self):
        values = {"temperature": 23.5}

        iot_gateway.publish_child_telemetry(self.client, values)

        topic, payload, qos = self.client.published[-1]
        self.assertEqual(topic, "v1/gateway/telemetry")
        self.assertEqual(qos, 1)
        telemetry = json.loads(payload)
        self.assertEqual(
            telemetry[iot_gateway.COREIOT_CHILD_DEVICE_NAME][0]["values"],
            values,
        )


class GatewayCsvTests(unittest.TestCase):
    def test_creates_csv_with_current_schema(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "gateway.csv")
            with patch.object(iot_gateway, "CSV_LOG_FILE", path):
                iot_gateway.init_csv()

            with open(path, newline="", encoding="utf-8") as file:
                self.assertEqual(next(csv.reader(file)), iot_gateway.CSV_HEADER)

    def test_rejects_existing_csv_with_different_schema(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "gateway.csv")
            with open(path, "w", newline="", encoding="utf-8") as file:
                csv.writer(file).writerow(["timestamp", "temperature"])

            with patch.object(iot_gateway, "CSV_LOG_FILE", path):
                with self.assertRaisesRegex(RuntimeError, "choose a new CSV_LOG_FILE"):
                    iot_gateway.init_csv()


if __name__ == "__main__":
    unittest.main()
