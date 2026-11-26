#include "coreiot.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <HTTPUpdate.h>
#include <cmath>

#include "global.h"

// ================= CẤU HÌNH COREIOT =================
const char *COREIOT_SERVER = "app.coreiot.io";
const int COREIOT_PORT = 1883;
const char *COREIOT_TOKEN = "dazm3rb7mjpnoq7oowy0";

// Giữ "1.0.0" khi Upload qua USB; chỉ đổi thành "1.0.1" lúc bấm Build xuất file .bin
const char *CURRENT_FW_TITLE = "YoloUNO_SmartAC";
const char *CURRENT_FW_VERSION = "1.0.1";
// ====================================================

bool glob_ac_state = false;
int glob_ac_temp = 25;
bool glob_auto_tinyml = true;

namespace
{
    WiFiClient espClient;
    PubSubClient mqttClient(espClient);
    unsigned long lastTelemetryMs = 0;
    const unsigned long TELEMETRY_INTERVAL_MS = 3000;

    void performCoreIotOTA(const String &fwTitle, const String &fwVersion)
    {
        Serial.printf("[CoreIOT OTA] Bat dau tai ban moi: %s v%s (Hien tai: v%s)\n",
                      fwTitle.c_str(), fwVersion.c_str(), CURRENT_FW_VERSION);

        mqttClient.publish("v1/devices/me/telemetry", "{\"fw_state\":\"DOWNLOADING\"}");

        String otaUrl = String("https://") + COREIOT_SERVER + "/api/v1/" + COREIOT_TOKEN +
                        "/firmware?title=" + fwTitle + "&version=" + fwVersion;

        WiFiClientSecure otaClient;
        otaClient.setInsecure();
        httpUpdate.setLedPin(LED_BUILTIN, LOW);

        t_httpUpdate_return ret = httpUpdate.update(otaClient, otaUrl);

        switch (ret)
        {
        case HTTP_UPDATE_FAILED:
            Serial.printf("[CoreIOT OTA] Loi tai (%d): %s\n",
                          httpUpdate.getLastError(), httpUpdate.getLastErrorString().c_str());
            mqttClient.publish("v1/devices/me/telemetry", "{\"fw_state\":\"FAILED\"}");
            break;
        case HTTP_UPDATE_NO_UPDATES:
            Serial.println("[CoreIOT OTA] Khong co ban cap nhat moi.");
            break;
        case HTTP_UPDATE_OK:
            Serial.println("[CoreIOT OTA] Cap nhat thanh cong! Dang khoi dong lai...");
            break;
        }
    }

    void mqttCallback(char *topic, byte *payload, unsigned int length)
    {
        String topicStr(topic);
        String msgStr;
        msgStr.reserve(length);
        for (unsigned int i = 0; i < length; i++)
        {
            msgStr += (char)payload[i];
        }

        JsonDocument doc;
        DeserializationError err = deserializeJson(doc, msgStr);
        if (err)
        {
            Serial.println("[CoreIOT] Loi phan tich JSON!");
            return;
        }

        // 1. XU LY LENH DIEU KHIEN RPC TU DASHBOARD
        if (topicStr.startsWith("v1/devices/me/rpc/request/"))
        {
            String requestId = topicStr.substring(strlen("v1/devices/me/rpc/request/"));
            String method = doc["method"] | "";
            String respTopic = "v1/devices/me/rpc/response/" + requestId;

            if (method == "getStateAC")
            {
                mqttClient.publish(respTopic.c_str(), glob_ac_state ? "true" : "false");
            }
            else if (method == "setStateAC")
            {
                glob_ac_state = doc["params"].as<bool>();
                Serial.printf("[CoreIOT RPC] AC Power -> %s\n", glob_ac_state ? "ON" : "OFF");

                String attr = String("{\"ac_state\":") + (glob_ac_state ? "true" : "false") + "}";
                mqttClient.publish("v1/devices/me/attributes", attr.c_str());
                mqttClient.publish(respTopic.c_str(), glob_ac_state ? "true" : "false");
            }
            else if (method == "getTempAC")
            {
                String tempStr = String(glob_ac_temp);
                mqttClient.publish(respTopic.c_str(), tempStr.c_str());
            }
            else if (method == "setTempAC")
            {
                int targetTemp = static_cast<int>(round(doc["params"].as<float>()));
                glob_ac_temp = constrain(targetTemp, 16, 30);
                Serial.printf("[CoreIOT RPC] AC Target Temp -> %d°C\n", glob_ac_temp);

                String attr = String("{\"ac_temp\":") + String(glob_ac_temp) + "}";
                mqttClient.publish("v1/devices/me/attributes", attr.c_str());

                String tempStr = String(glob_ac_temp);
                mqttClient.publish(respTopic.c_str(), tempStr.c_str());
            }
            else if (method == "getStateAUTO")
            {
                mqttClient.publish(respTopic.c_str(), glob_auto_tinyml ? "true" : "false");
            }
            else if (method == "setStateAUTO")
            {
                glob_auto_tinyml = doc["params"].as<bool>();
                Serial.printf("[CoreIOT RPC] AUTO_TINYML -> %s\n", glob_auto_tinyml ? "ON" : "OFF");

                String attr = String("{\"auto_tinyml\":") + (glob_auto_tinyml ? "true" : "false") + "}";
                mqttClient.publish("v1/devices/me/attributes", attr.c_str());
                mqttClient.publish(respTopic.c_str(), glob_auto_tinyml ? "true" : "false");
            }
        }
        // 2. XU LY CAP NHAT FIRMWARE OTA (CA KHI PUSH TRUC TIEP VA KHI HOI LUC KHOI DONG)
        else if (topicStr == "v1/devices/me/attributes" ||
                 topicStr.startsWith("v1/devices/me/attributes/response/"))
        {
            Serial.print("[CoreIOT Attr] ");
            Serial.println(msgStr);

            JsonVariantConst attrObj = doc["shared"].is<JsonObjectConst>()
                                           ? doc["shared"].as<JsonVariantConst>()
                                           : doc.as<JsonVariantConst>();

            if (attrObj["fw_version"].is<const char *>())
            {
                String newVersion = attrObj["fw_version"].as<String>();
                String newTitle = attrObj["fw_title"] | CURRENT_FW_TITLE;

                Serial.printf("[CoreIOT OTA Check] Server: %s v%s | Mach hien tai: %s v%s\n",
                              newTitle.c_str(), newVersion.c_str(),
                              CURRENT_FW_TITLE, CURRENT_FW_VERSION);

                if (newVersion != CURRENT_FW_VERSION)
                {
                    performCoreIotOTA(newTitle, newVersion);
                }
                else
                {
                    Serial.println("[CoreIOT OTA Check] Mach da chay dung phien ban nay.");
                }
            }
        }
    }

    void reconnectCoreIOT()
    {
        while (!mqttClient.connected() && WiFi.status() == WL_CONNECTED)
        {
            Serial.print("[CoreIOT] Dang ket noi MQTT...");
            String clientId = "ESP32S3_" + String((uint32_t)ESP.getEfuseMac(), HEX);

            if (mqttClient.connect(clientId.c_str(), COREIOT_TOKEN, ""))
            {
                Serial.println(" Connected to CoreIOT!");

                // Dang ky nhan RPC, Shared Attributes day truc tiep va phan hoi hoi thuoc tinh
                mqttClient.subscribe("v1/devices/me/rpc/request/+");
                mqttClient.subscribe("v1/devices/me/attributes");
                mqttClient.subscribe("v1/devices/me/attributes/response/+");

                // Bao cao phien ban firmware hien tai len CoreIOT
                JsonDocument fwDoc;
                fwDoc["current_fw_title"] = CURRENT_FW_TITLE;
                fwDoc["current_fw_version"] = CURRENT_FW_VERSION;
                fwDoc["fw_state"] = "UPDATED";
                String fwPayload;
                serializeJson(fwDoc, fwPayload);
                mqttClient.publish("v1/devices/me/telemetry", fwPayload.c_str());

                // Chu dong hoi CoreIOT xem co ban firmware nao dang duoc gan san khong
                mqttClient.publish("v1/devices/me/attributes/request/1",
                                   "{\"sharedKeys\":\"fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm\"}");
            }
            else
            {
                Serial.printf(" That bai (rc=%d), thu lai sau 3s...\n", mqttClient.state());
                vTaskDelay(pdMS_TO_TICKS(3000));
            }
        }
    }
} // namespace

void coreiot_task(void *pvParameters)
{
    while (WiFi.status() != WL_CONNECTED)
    {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    mqttClient.setServer(COREIOT_SERVER, COREIOT_PORT);
    mqttClient.setBufferSize(2048);
    mqttClient.setCallback(mqttCallback);

    while (1)
    {
        if (!mqttClient.connected())
        {
            reconnectCoreIOT();
        }
        mqttClient.loop();

        if (millis() - lastTelemetryMs >= TELEMETRY_INTERVAL_MS)
        {
            lastTelemetryMs = millis();

            const SensorSnapshot sensor = getSensorSnapshot();
            if (sensor.ready &&
                millis() - sensor.updatedAtMs <= SENSOR_STALE_TIMEOUT_MS &&
                std::isfinite(sensor.temperature) &&
                std::isfinite(sensor.humidity))
            {
                JsonDocument doc;
                doc["temperature"] = serialized(String(sensor.temperature, 1));
                doc["humidity"] = serialized(String(sensor.humidity, 1));
                doc["anomaly_score"] = serialized(String(glob_anomaly_score, 2));
                doc["is_anomaly"] = glob_is_anomaly;

                String payload;
                serializeJson(doc, payload);

                if (mqttClient.publish("v1/devices/me/telemetry", payload.c_str()))
                {
                    Serial.print("[CoreIOT Sent] ");
                    Serial.println(payload);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}