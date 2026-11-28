#include "coreiot.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <HTTPUpdate.h>
#include <cmath>
#include <cstring>

#include "global.h"
#include "mainserver.h"

// ================= CẤU HÌNH COREIOT =================
const char *COREIOT_SERVER = "app.coreiot.io";
const int COREIOT_PORT = 1883;
#ifndef COREIOT_TOKEN
#define COREIOT_TOKEN ""
#endif
const char *kCoreIotToken = COREIOT_TOKEN;

// Giữ "1.0.0" khi Upload qua USB; chỉ đổi thành "1.0.1" lúc bấm Build xuất file .bin
const char *CURRENT_FW_TITLE = "YoloUNO_SmartAC";
const char *CURRENT_FW_VERSION = "1.0.1";
// ====================================================

namespace
{
    portMUX_TYPE acStateMux = portMUX_INITIALIZER_UNLOCKED;
    ACStateSnapshot acState = {false, 25, 2, false, false, "cool", false, 0};
    bool acStateTelemetryPending = true;
} // namespace

ACStateSnapshot getACStateSnapshot()
{
    portENTER_CRITICAL(&acStateMux);
    const ACStateSnapshot snapshot = acState;
    portEXIT_CRITICAL(&acStateMux);
    return snapshot;
}

void setACOperationalState(const ACStateSnapshot &snapshot)
{
    portENTER_CRITICAL(&acStateMux);
    const bool autoTinyml = acState.autoTinyml;
    acState = snapshot;
    acState.autoTinyml = autoTinyml;
    acStateTelemetryPending = true;
    portEXIT_CRITICAL(&acStateMux);
}

void setAutoTinymlState(bool enabled)
{
    portENTER_CRITICAL(&acStateMux);
    acState.autoTinyml = enabled;
    acStateTelemetryPending = true;
    portEXIT_CRITICAL(&acStateMux);
}

namespace
{
    bool consumeACStateTelemetryPending()
    {
        portENTER_CRITICAL(&acStateMux);
        const bool pending = acStateTelemetryPending;
        acStateTelemetryPending = false;
        portEXIT_CRITICAL(&acStateMux);
        return pending;
    }

    void markACStateTelemetryPending()
    {
        portENTER_CRITICAL(&acStateMux);
        acStateTelemetryPending = true;
        portEXIT_CRITICAL(&acStateMux);
    }

    WiFiClient espClient;
    PubSubClient mqttClient(espClient);
    unsigned long lastTelemetryMs = 0;
    const unsigned long TELEMETRY_INTERVAL_MS = 3000;

    void performCoreIotOTA(const String &fwTitle, const String &fwVersion)
    {
        Serial.printf("[CoreIOT OTA] Bat dau tai ban moi: %s v%s (Hien tai: v%s)\n",
                      fwTitle.c_str(), fwVersion.c_str(), CURRENT_FW_VERSION);

        mqttClient.publish("v1/devices/me/telemetry", "{\"fw_state\":\"DOWNLOADING\"}");

        String otaUrl = String("https://") + COREIOT_SERVER + "/api/v1/" + kCoreIotToken +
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
                const ACStateSnapshot state = getACStateSnapshot();
                mqttClient.publish(respTopic.c_str(), state.power ? "true" : "false");
            }
            else if (method == "getSleepTimerAC")
            {
                const ACStateSnapshot state = getACStateSnapshot();
                const String timerHours = String(state.timerHalfHours / 2.0f, 1);
                mqttClient.publish(respTopic.c_str(), timerHours.c_str());
            }
            else if (method == "setSleepTimerAC")
            {
                if (doc["params"].is<bool>() ||
                    (!doc["params"].is<int>() && !doc["params"].is<float>())) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const float timerHours = doc["params"].as<float>();
                const int timerHalfHours = static_cast<int>(roundf(timerHours * 2.0f));
                if (!std::isfinite(timerHours) || timerHours < 0.0f ||
                    timerHours > 8.0f ||
                    fabsf(timerHours * 2.0f - timerHalfHours) > 0.001f) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                if (queueACCommand("timer", String(timerHours, 1))) {
                    const String response = String(timerHours, 1);
                    mqttClient.publish(respTopic.c_str(), response.c_str());
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "setStateAC")
            {
                if (!doc["params"].is<bool>()) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const bool requestedState = doc["params"].as<bool>();
                if (queueACCommand("power", requestedState ? "on" : "off")) {
                    mqttClient.publish(respTopic.c_str(), requestedState ? "true" : "false");
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "getTempAC")
            {
                const ACStateSnapshot state = getACStateSnapshot();
                String tempStr = String(state.temp);
                mqttClient.publish(respTopic.c_str(), tempStr.c_str());
            }
            else if (method == "setTempAC")
            {
                if (!doc["params"].is<int>() && !doc["params"].is<float>()) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const float requestedTemp = doc["params"].as<float>();
                if (!std::isfinite(requestedTemp) || requestedTemp < 16.0f || requestedTemp > 32.0f) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const int targetTemp = static_cast<int>(round(requestedTemp));
                if (queueACCommand("temp", String(targetTemp))) {
                    const String tempStr = String(targetTemp);
                    mqttClient.publish(respTopic.c_str(), tempStr.c_str());
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "getFanAC")
            {
                const ACStateSnapshot state = getACStateSnapshot();
                const String fanValue = state.fan == 0 ? "auto" : String(state.fan);
                mqttClient.publish(respTopic.c_str(), fanValue.c_str());
            }
            else if (method == "setFanAC")
            {
                String fanValue;
                if (doc["params"].is<const char *>()) {
                    fanValue = doc["params"].as<String>();
                } else if (doc["params"].is<int>()) {
                    fanValue = String(doc["params"].as<int>());
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                if (queueACCommand("fan", fanValue)) {
                    mqttClient.publish(respTopic.c_str(), fanValue.c_str());
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "getModeAC")
            {
                const ACStateSnapshot acState = getACStateSnapshot();
                mqttClient.publish(respTopic.c_str(), acState.mode);
            }
            else if (method == "setModeAC")
            {
                if (!doc["params"].is<const char *>()) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const String mode = doc["params"].as<String>();
                if (queueACCommand("mode", mode)) {
                    mqttClient.publish(respTopic.c_str(), mode.c_str());
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "getTurboAC")
            {
                const ACStateSnapshot state = getACStateSnapshot();
                mqttClient.publish(respTopic.c_str(), state.turbo ? "true" : "false");
            }
            else if (method == "setTurboAC")
            {
                if (!doc["params"].is<bool>()) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const bool enabled = doc["params"].as<bool>();
                if (queueACCommand("turbo", enabled ? "on" : "off")) {
                    mqttClient.publish(respTopic.c_str(), enabled ? "true" : "false");
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "getSilenceAC")
            {
                const ACStateSnapshot state = getACStateSnapshot();
                mqttClient.publish(respTopic.c_str(), state.silence ? "true" : "false");
            }
            else if (method == "setSilenceAC")
            {
                if (!doc["params"].is<bool>()) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const bool enabled = doc["params"].as<bool>();
                if (queueACCommand("silence", enabled ? "on" : "off")) {
                    mqttClient.publish(respTopic.c_str(), enabled ? "true" : "false");
                } else {
                    mqttClient.publish(respTopic.c_str(), "false");
                }
            }
            else if (method == "getStateAUTO")
            {
                const ACStateSnapshot state = getACStateSnapshot();
                mqttClient.publish(respTopic.c_str(), state.autoTinyml ? "true" : "false");
            }
            else if (method == "setStateAUTO")
            {
                if (!doc["params"].is<bool>()) {
                    mqttClient.publish(respTopic.c_str(), "false");
                    return;
                }
                const bool autoEnabled = doc["params"].as<bool>();
                setAutoTinymlState(autoEnabled);
                Serial.printf("[CoreIOT RPC] AUTO_TINYML -> %s\n", autoEnabled ? "ON" : "OFF");

                String attr = String("{\"auto_tinyml\":") + (autoEnabled ? "true" : "false") + "}";
                mqttClient.publish("v1/devices/me/attributes", attr.c_str());
                mqttClient.publish(respTopic.c_str(), autoEnabled ? "true" : "false");
                sendACStatusToWeb();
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
        if (kCoreIotToken[0] == '\0') return;

        while (!mqttClient.connected() && WiFi.status() == WL_CONNECTED)
        {
            Serial.print("[CoreIOT] Dang ket noi MQTT...");
            String clientId = "ESP32S3_" + String((uint32_t)ESP.getEfuseMac(), HEX);

            if (mqttClient.connect(clientId.c_str(), kCoreIotToken, ""))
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

        if (mqttClient.connected())
        {
            const unsigned long now = millis();
            const bool periodicTelemetryDue =
                now - lastTelemetryMs >= TELEMETRY_INTERVAL_MS;
            const bool acStateChanged = consumeACStateTelemetryPending();

            if (periodicTelemetryDue || acStateChanged)
            {
                lastTelemetryMs = now;
                const ACStateSnapshot acState = getACStateSnapshot();
                const SensorSnapshot sensor = getSensorSnapshot();
                const bool sensorIsFresh =
                    sensor.ready &&
                    now - sensor.updatedAtMs <= SENSOR_STALE_TIMEOUT_MS &&
                    std::isfinite(sensor.temperature) &&
                    std::isfinite(sensor.humidity);

                if (sensorIsFresh || acStateChanged)
                {
                    JsonDocument doc;
                    if (sensorIsFresh)
                    {
                        doc["temperature"] = sensor.temperature;
                        doc["humidity"] = sensor.humidity;
                        doc["anomaly_score"] = glob_anomaly_score;
                        doc["is_anomaly"] = glob_is_anomaly;
                    }
                    doc["ac_state"] = acState.power;
                    doc["ac_temp"] = acState.temp;
                    doc["ac_fan"] = acState.fan == 0 ? "auto" : String(acState.fan);
                    doc["ac_turbo"] = acState.turbo;
                    doc["ac_silence"] = acState.silence;
                    doc["ac_mode"] = acState.mode;
                    doc["ac_timer_half_hours"] = acState.timerHalfHours;
                    doc["auto_tinyml"] = acState.autoTinyml;

                    String payload;
                    serializeJson(doc, payload);

                    if (mqttClient.publish("v1/devices/me/telemetry", payload.c_str()))
                    {
                        Serial.print("[CoreIOT Sent] ");
                        Serial.println(payload);
                    }
                    else if (acStateChanged)
                    {
                        markACStateTelemetryPending();
                    }
                }
            }
        }

        if (kCoreIotToken[0] == '\0') {
            static bool tokenWarningLogged = false;
            if (!tokenWarningLogged) {
                Serial.println("[CoreIOT] Chua cau hinh COREIOT_TOKEN; MQTT/OTA dang tat.");
                tokenWarningLogged = true;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}