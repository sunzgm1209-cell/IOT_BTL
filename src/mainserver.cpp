#include "mainserver.h"
#include <cmath>
#include <cstdlib>
#include <cstring>


bool isAPMode = true;
AsyncWebServer server(80); 
AsyncWebSocket ws("/ws");
Preferences preferences; // Đối tượng truy xuất Flash
#ifndef GROQ_API_KEY
#define GROQ_API_KEY ""
#endif
#ifndef GATEWAY_API_TOKEN
#define GATEWAY_API_TOKEN ""
#endif

namespace
{
const char kGroqApiKey[] = GROQ_API_KEY;
const char kGatewayApiToken[] = GATEWAY_API_TOKEN;

bool normalizeACCommand(const String &action, const String &value,
                        ACCommand::Item &command) {
  String normalizedAction = action;
  String normalizedValue = value;
  normalizedAction.trim();
  normalizedValue.trim();
  normalizedAction.toLowerCase();
  normalizedValue.toLowerCase();

  if (normalizedAction == "power") {
    if (normalizedValue == "1" || normalizedValue == "true") normalizedValue = "on";
    else if (normalizedValue == "0" || normalizedValue == "false") normalizedValue = "off";
    if (normalizedValue != "on" && normalizedValue != "off") return false;
  } else if (normalizedAction == "temp") {
    const char *temperatureUnits[] = {"°c", "độ c", "độ", "c"};
    bool removedUnit = false;
    do {
      removedUnit = false;
      for (const char *unitText : temperatureUnits) {
        const String unit(unitText);
        if (normalizedValue.endsWith(unit)) {
          normalizedValue.remove(normalizedValue.length() - unit.length());
          normalizedValue.trim();
          removedUnit = true;
          break;
        }
      }
    } while (removedUnit);

    const int temperature = normalizedValue.toInt();
    if (temperature < 16 || temperature > 32 || String(temperature) != normalizedValue) return false;
    normalizedValue = String(temperature);
  } else if (normalizedAction == "mode") {
    if (normalizedValue != "cool" && normalizedValue != "dry" &&
        normalizedValue != "auto" && normalizedValue != "heat" &&
        normalizedValue != "fan") return false;
  } else if (normalizedAction == "fan") {
    if (normalizedValue == "low" || normalizedValue == "min") normalizedValue = "1";
    else if (normalizedValue == "med" || normalizedValue == "medium") normalizedValue = "2";
    else if (normalizedValue == "high" || normalizedValue == "max") normalizedValue = "3";
    if (normalizedValue != "1" && normalizedValue != "2" &&
        normalizedValue != "3" && normalizedValue != "auto" &&
        normalizedValue != "turbo" && normalizedValue != "silence") return false;
  } else if (normalizedAction == "timer") {
    char *end = nullptr;
    const float timerHours = strtof(normalizedValue.c_str(), &end);
    if (end == normalizedValue.c_str() || *end != '\0' ||
        !std::isfinite(timerHours) || timerHours < 0.0f ||
        timerHours > 8.0f ||
        fabsf(timerHours * 2.0f - roundf(timerHours * 2.0f)) > 0.001f) {
      return false;
    }
    normalizedValue = String(timerHours, 1);
  } else if (normalizedAction == "turbo" || normalizedAction == "silence") {
    if (normalizedValue == "1" || normalizedValue == "true") normalizedValue = "on";
    else if (normalizedValue == "0" || normalizedValue == "false") normalizedValue = "off";
    if (normalizedValue != "on" && normalizedValue != "off") return false;
  } else {
    return false;
  }

  if (normalizedAction.length() >= sizeof(command.action) ||
      normalizedValue.length() >= sizeof(command.value)) return false;

  strlcpy(command.action, normalizedAction.c_str(), sizeof(command.action));
  strlcpy(command.value, normalizedValue.c_str(), sizeof(command.value));
  return true;
}
}

unsigned long connect_start_ms = 0;
bool connecting = false;

// THÊM 3 BIẾN NÀY DÙNG ĐỂ GIAO TIẾP TASK
QueueHandle_t acCommandQueue = NULL;

const uint16_t kIrLedPin = 4; 
IRElectraAc ac(kIrLedPin);
uint8_t currentAcState[13] = {
    0xCA, 0xF1, 0xE0, 0x00, 0x01, 0x00, 0x01,
    0x00, 0x80, 0x00, 0x00, 0x45, 0x62};

SensorDataPoint history24h[MAX_HISTORY];
int historyIndex = 0;
int historyCount = 0;
portMUX_TYPE historyMux = portMUX_INITIALIZER_UNLOCKED;
const unsigned long historySampleIntervalMs = 15UL * 60UL * 1000UL;

void copyHistorySnapshot(SensorDataPoint* snapshot, int& count) {
  portENTER_CRITICAL(&historyMux);
  count = historyCount;
  const int start = (count < MAX_HISTORY) ? 0 : historyIndex;
  for (int i = 0; i < count; i++) {
    snapshot[i] = history24h[(start + i) % MAX_HISTORY];
  }
  portEXIT_CRITICAL(&historyMux);
}

void addHistoryData(float temp, float hum) {
  portENTER_CRITICAL(&historyMux);
  history24h[historyIndex].temp = temp;
  history24h[historyIndex].hum = hum;

  historyIndex = (historyIndex + 1) % MAX_HISTORY;
  if (historyCount < MAX_HISTORY) {
    historyCount++;
  }
  const int savedCount = historyCount;
  portEXIT_CRITICAL(&historyMux);

  Serial.printf("[LỊCH SỬ 24H] Đã lưu mẫu %d/%d: %.1f°C - %.1f%%\n", savedCount, MAX_HISTORY, temp, hum);
}

void sendHistoryToWeb() {
  if (ws.count() == 0) return;

  SensorDataPoint snapshot[MAX_HISTORY];
  int count = 0;
  copyHistorySnapshot(snapshot, count);

  JsonDocument doc;
  doc["type"] = "history_24h";
  doc["interval_minutes"] = 15;

  JsonArray temps = doc["temp"].to<JsonArray>();
  JsonArray hums = doc["hum"].to<JsonArray>();
  for (int i = 0; i < count; i++) {
    temps.add(snapshot[i].temp);
    hums.add(snapshot[i].hum);
  }

  String jsonString;
  serializeJson(doc, jsonString);
  ws.textAll(jsonString);
}

void analyze24hData(const String &metric) {
  SensorDataPoint snapshot[MAX_HISTORY];
  int count = 0;
  copyHistorySnapshot(snapshot, count);

  float minT = 99, maxT = -99, sumT = 0;
  float minH = 99, maxH = -99, sumH = 0;

  if (count > 0) {
    for (int i = 0; i < count; i++) {
      float t = snapshot[i].temp;
      float h = snapshot[i].hum;
      if (t < minT) minT = t; if (t > maxT) maxT = t; sumT += t;
      if (h < minH) minH = h; if (h > maxH) maxH = h; sumH += h;
    }
  } else {
    const SensorSnapshot current = getSensorSnapshot();
    if (!current.ready) return;
    minT = maxT = sumT = current.temperature;
    minH = maxH = sumH = current.humidity;
    count = 1;
  }

  float avgT = sumT / count;
  float avgH = sumH / count;

  // Đóng gói Prompt phân tích gửi Groq
  String prompt = String("Đây là dữ liệu vi khí hậu trong phòng (") + String(count) + " mẫu gần nhất):\n" +
                 "- Nhiệt độ: Thấp nhất " + String(minT, 1) + "°C, Cao nhất " + String(maxT, 1) + "°C, Trung bình " + String(avgT, 1) + "°C\n" +
                 "- Độ ẩm: Thấp nhất " + String(minH, 1) + "%," + " Cao nhất " + String(maxH, 1) + "%," + " Trung bình " + String(avgH, 1) + "%\n" +
                 "Hãy đưa ra nhận xét ngắn gọn (2-3 câu) về mức độ thoải mái, nguy cơ ẩm mốc/sức khỏe và khuyến nghị cài đặt máy lạnh phù hợp.";

  const String normalizedMetric = metric == "hum" ? "hum" : "temp";
  processAIChat(prompt, "analysis_24h:" + normalizedMetric);
}

// ==========================================
// HÀM CHUYỂN ĐỔI LỆNH THÀNH XUNG HỒNG NGOẠI CASPER
// ==========================================
bool queueACCommand(const String &action, const String &value) {
    const char *actions[] = {action.c_str()};
    const char *values[] = {value.c_str()};
    return queueACCommandBatch(actions, values, 1);
}

bool queueACCommandBatch(const char *const actions[], const char *const values[],
                         uint8_t count) {
    if (acCommandQueue == NULL || actions == nullptr || values == nullptr ||
        count == 0 || count > 3) {
        return false;
    }

    ACCommand command = {};
    command.count = count;
    for (uint8_t i = 0; i < count; ++i) {
        if (actions[i] == nullptr || values[i] == nullptr ||
            !normalizeACCommand(String(actions[i]), String(values[i]), command.items[i])) {
            return false;
        }
    }
    return xQueueSend(acCommandQueue, &command, 0) == pdTRUE;
}

void executeACCommand(String action, String val) {
    action.toLowerCase();
    val.toLowerCase();
    action.trim();
    val.trim();
    bool validCommand = true;
    ACStateSnapshot nextState = getACStateSnapshot();

    if (action == "power") {
        nextState.power = (val == "on" || val == "1" || val == "true");
        if (nextState.power) currentAcState[9] |= 0x20;
        else currentAcState[9] &= static_cast<uint8_t>(~0x20);
        Serial.printf("[IR Electra] POWER: %s\n", nextState.power ? "ON" : "OFF");
    } else if (action == "temp") {
        int t = val.toInt();
        if (t < 16 || t > 32) return;
        nextState.temp = t;
        currentAcState[1] = static_cast<uint8_t>(0xD8 + t);
        currentAcState[11] = t == 16 ? 0x41 : 0x40;
        Serial.printf("[IR Electra] TEMP: %d C\n", t);
    } else if (action == "mode") {
        if (val == "auto") currentAcState[6] = (currentAcState[6] & 0xF8) | 0x00;
        else if (val == "cool") currentAcState[6] = (currentAcState[6] & 0xF8) | 0x01;
        else if (val == "dry") currentAcState[6] = (currentAcState[6] & 0xF8) | 0x02;
        else if (val == "heat") currentAcState[6] = (currentAcState[6] & 0xF8) | 0x04;
        else if (val == "fan") currentAcState[6] = (currentAcState[6] & 0xF8) | 0x06;
        else validCommand = false;
        if (validCommand) {
            const bool heatMode = val == "heat";
            currentAcState[2] = val == "dry" ? 0x00 : 0xE0;
            const uint8_t powerFlag = currentAcState[9] & 0x20;
            const uint8_t otherFlags =
                currentAcState[9] & static_cast<uint8_t>(~0x30);
            currentAcState[9] = otherFlags | powerFlag |
                                (heatMode ? 0x10 : 0x00);
            currentAcState[11] = 0x46;
            strlcpy(nextState.mode, val.c_str(), sizeof(nextState.mode));
        }
        Serial.printf("[IR Electra] MODE: %s\n", val.c_str());
    } else if (action == "fan") {
        if (val == "1") {
            currentAcState[4] = (currentAcState[4] & 0xF8) | 0x03;
            currentAcState[5] &= 0x3F;
            currentAcState[11] = 0x44;
            nextState.fan = 1;
            nextState.turbo = false;
            nextState.silence = false;
        } else if (val == "2") {
            currentAcState[4] = (currentAcState[4] & 0xF8) | 0x01;
            currentAcState[5] &= 0x3F;
            currentAcState[11] = 0x44;
            nextState.fan = 2;
            nextState.turbo = false;
            nextState.silence = false;
        } else if (val == "3") {
            currentAcState[4] = (currentAcState[4] & 0xF8) | 0x05;
            currentAcState[5] &= 0x3F;
            currentAcState[11] = 0x44;
            nextState.fan = 3;
            nextState.turbo = false;
            nextState.silence = false;
        } else if (val == "auto") {
            currentAcState[4] = (currentAcState[4] & 0xF8) | 0x07;
            currentAcState[5] &= 0x3F;
            currentAcState[11] = 0x44;
            nextState.fan = 0;
            nextState.turbo = false;
            nextState.silence = false;
        } else if (val == "turbo") {
            currentAcState[4] = (currentAcState[4] & 0xF8) | 0x05;
            currentAcState[5] = (currentAcState[5] & 0x3F) | 0x40;
            currentAcState[11] = 0x44;
            nextState.fan = 3;
            nextState.turbo = true;
            nextState.silence = false;
        } else if (val == "silence") {
            currentAcState[4] = (currentAcState[4] & 0xF8) | 0x03;
            currentAcState[5] = (currentAcState[5] & 0x3F) | 0x80;
            currentAcState[11] = 0x44;
            nextState.fan = 1;
            nextState.turbo = false;
            nextState.silence = true;
        } else {
            validCommand = false;
        }
        Serial.printf("[IR Electra] FAN: %s\n", val.c_str());
    } else if (action == "timer") {
        const int timerHalfHours = static_cast<int>(roundf(val.toFloat() * 2.0f));
        const int fullHours = timerHalfHours / 2;
        currentAcState[4] =
            (currentAcState[4] & 0x07) |
            static_cast<uint8_t>(fullHours << 3);
        currentAcState[5] =
            (currentAcState[5] & 0xC0) |
            ((timerHalfHours % 2) != 0 ? 0x1E : 0x00);
        if (timerHalfHours == 0) currentAcState[9] &= 0xBF;
        else currentAcState[9] |= 0x40;
        currentAcState[11] = 0x4D;
        nextState.timerHalfHours = timerHalfHours;
        Serial.printf("[IR Electra] SLEEP TIMER: %.1f hours\n",
                      timerHalfHours / 2.0f);
    } else if (action == "turbo" || action == "silence") {
        const bool enabled = val == "on" || val == "1" || val == "true";
        const uint8_t flag = action == "turbo" ? 0x40 : 0x80;
        const uint8_t oppositeFlag = action == "turbo" ? 0x80 : 0x40;
        if (enabled) {
            currentAcState[5] = (currentAcState[5] & static_cast<uint8_t>(~oppositeFlag)) | flag;
            currentAcState[4] = (currentAcState[4] & 0xF8) |
                                (action == "turbo" ? 0x05 : 0x03);
            nextState.fan = action == "turbo" ? 3 : 1;
        } else {
            currentAcState[5] &= static_cast<uint8_t>(~flag);
            currentAcState[4] = (currentAcState[4] & 0xF8) |
                                (action == "turbo" ? 0x05 : 0x03);
            nextState.fan = action == "turbo" ? 3 : 1;
        }
        currentAcState[11] = 0x44;
        nextState.turbo = (currentAcState[5] & 0x40) != 0;
        nextState.silence = (currentAcState[5] & 0x80) != 0;
        Serial.printf("[IR Electra] %s: %s\n", action.c_str(), enabled ? "ON" : "OFF");
    } else {
        validCommand = false;
    }

    if (!validCommand) {
        Serial.printf("[AC] Lenh khong hop le: %s=%s\n", action.c_str(), val.c_str());
        return;
    }

    currentAcState[12] = IRElectraAc::calcChecksum(currentAcState);
    ac.setRaw(currentAcState);
    ac.send();
    memcpy(currentAcState, ac.getRaw(), sizeof(currentAcState));
    setACOperationalState(nextState);
    Serial.printf("[IR Electra] Sent state on GPIO %u; checksum 0x%02X.\n\n",
                  kIrLedPin, currentAcState[12]);
    sendACStatusToWeb();
}

namespace {
void sendAIWebReply(const String &msgId, const String &reply,
                    const String &action = "", const String &val = "") {
  if (ws.count() == 0) return;

  JsonDocument wsDoc;
  if (msgId.startsWith("analysis_24h")) {
    wsDoc["type"] = "analysis_24h";
    const int sep = msgId.indexOf(':');
    wsDoc["metric"] = sep >= 0 ? msgId.substring(sep + 1) : "temp";
  } else {
    wsDoc["type"] = "ai_reply";
    wsDoc["msgId"] = msgId;
    if (action.length() > 0) {
      wsDoc["action"] = action;
      wsDoc["val"] = val;
    }
  }
  wsDoc["reply"] = reply;

  String wsPayload;
  serializeJson(wsDoc, wsPayload);
  ws.textAll(wsPayload);
}
} // namespace

void processAIChat(String text, String msgId) {
  const bool isAnalysis = msgId.startsWith("analysis_24h");

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[AI] Lỗi: Không có mạng Internet.");
    sendAIWebReply(msgId, "Xin lỗi, mạch chưa kết nối Internet. Vui lòng kiểm tra lại Wi-Fi!");
    return;
  }

  if (kGroqApiKey[0] == '\0') {
    Serial.println("[AI] Chua cau hinh GROQ_API_KEY.");
    sendAIWebReply(msgId, isAnalysis ? "" : "Chức năng AI chưa được cấu hình API key.");
    return;
  }

  Serial.println("\n[AI] Bat dau goi API Groq...");
  Serial.flush(); // Ép xuất log ngay lập tức để chống kẹt

  // TỐI ƯU RAM: Đưa SSL Client lên Heap (new) thay vì Stack
  WiFiClientSecure *client = new WiFiClientSecure();
  
  if (client) {
    client->setInsecure(); 
    client->setHandshakeTimeout(30000);
    HTTPClient https;
    https.setTimeout(15000); // Đợi tối đa 15 giây

    Serial.println("[AI] Dang thiet lap ket noi HTTPS...");
    Serial.flush();

    if (https.begin(*client, "https://api.groq.com/openai/v1/chat/completions")) {
      https.addHeader("Content-Type", "application/json");
      https.addHeader("Authorization", String("Bearer ") + kGroqApiKey);
      https.addHeader("User-Agent", "ESP32-SmartAC/1.0");

      // Đóng gói JSON
      JsonDocument reqDoc;
      reqDoc["model"] = "qwen/qwen3.8-27b";
      reqDoc["response_format"]["type"] = "json_object";
      
      JsonArray messages = reqDoc["messages"].to<JsonArray>();
      JsonObject sysMsg = messages.add<JsonObject>();
      sysMsg["role"] = "system";
      if (isAnalysis) {
        sysMsg["content"] = "Bạn là chuyên gia vi khí hậu Smart AC. Trả về DUY NHẤT 1 JSON: {\"reply\":\"Nhận xét ngắn gọn tiếng Việt (2-3 câu)\"}. Không giải thích thêm ngoài JSON.";
      } else {
        const ACStateSnapshot acState = getACStateSnapshot();
        String systemPrompt =
            "Bạn là Smart AC. Trả về DUY NHẤT 1 JSON: {\"action\":\"temp/power/fan/mode/turbo/silence/timer/none\", \"val\":\"giá trị\", \"reply\":\"Câu trả lời thân thiện\"}. "
            "Quy tắc bắt buộc: "
            "1. Power dùng action power, val on/off. "
            "2. Nhiệt độ dùng action temp, val chỉ gồm chữ số, là số nguyên từ 16 đến 32; không thêm đơn vị hay chữ. "
            "3. Quạt dùng action fan, val 1/2/3/auto/turbo/silence. "
            "4. Chế độ dùng action mode, val cool/dry/auto/heat/fan. "
            "5. Muốn yên tĩnh dùng action silence, val on; muốn gió mạnh dùng action turbo, val on. ";
        systemPrompt += String("6. Nhiệt độ cài đặt hiện tại là ") + String(acState.temp) +
            "°C. User nói nóng thì giảm 1°C, nói \"nóng quá\" thì giảm 2°C; "
            "user nói lạnh thì tăng 1°C, nói \"lạnh quá\" thì tăng 2°C. "
            "Nếu user nêu mức nhiệt cụ thể thì ưu tiên mức đó. Giữ kết quả trong khoảng 16-32°C. ";
        systemPrompt +=
            "7. User kêu 'nồm', 'ẩm ướt', 'rít da' -> action mode, val dry. "
            "8. User muốn tiết kiệm điện -> action mode, val auto. "
            "9. Hẹn giờ ngủ/tắt máy dùng action timer, val là số giờ từ 0 đến 8, bước 0.5; val 0 để tắt timer. "
            "10. Nếu user chỉ trò chuyện/hỏi thông tin khác, không yêu cầu chỉnh máy lạnh -> action none, val \"\". "
            "Lời nhận xét về nóng/lạnh phải áp dụng quy tắc 6. Không giải thích thêm ngoài JSON.";
        sysMsg["content"] = systemPrompt;
      }
      
      JsonObject userMsg = messages.add<JsonObject>();
      userMsg["role"] = "user";
      userMsg["content"] = text;

      String requestBody;
      serializeJson(reqDoc, requestBody);

      Serial.println("[AI] Đang gửi POST Request...");
      Serial.flush();
      
      int httpCode = https.POST(requestBody);
      
      if (httpCode > 0) {
        if (httpCode == HTTP_CODE_OK) {
          String payload = https.getString();
          Serial.println("[AI] Phản hồi gốc: " + payload);
          
          JsonDocument resDoc;
          if (deserializeJson(resDoc, payload)) {
            sendAIWebReply(msgId, "AI trả về dữ liệu không hợp lệ. Vui lòng thử lại.");
          } else {
            String aiContent = resDoc["choices"][0]["message"]["content"] | "";
            JsonDocument intentDoc;
            if (deserializeJson(intentDoc, aiContent)) {
              sendAIWebReply(msgId, aiContent.length() > 0 ? aiContent : "Không đọc được phản hồi từ AI.");
            } else {
              String reply = intentDoc["reply"] | "";
              if (isAnalysis) {
                sendAIWebReply(msgId, reply);
              } else {
                String action = intentDoc["action"] | "";
                String val = intentDoc["val"] | "";
                action.trim();
                val.trim();

                String loweredAction = action;
                loweredAction.toLowerCase();
                if (loweredAction.length() > 0 && loweredAction != "none" && loweredAction != "null") {
                  ACCommand::Item normalizedCommand = {};
                  if (!normalizeACCommand(action, val, normalizedCommand)) {
                    Serial.println("[AI] Model returned an invalid AC command.");
                    reply = loweredAction == "temp"
                                ? "Mức nhiệt AI tạo không hợp lệ. Hãy nêu mức từ 16 đến 32 độ C."
                                : "Lệnh AI tạo không hợp lệ. Vui lòng thử lại với yêu cầu rõ hơn.";
                    action = "";
                    val = "";
                  } else if (!queueACCommand(action, val)) {
                    reply = "Hàng đợi điều khiển đang bận. Vui lòng thử lại sau.";
                    action = "";
                    val = "";
                  }
                } else {
                  action = "";
                  val = "";
                }

                if (reply.length() == 0) {
                  reply = "Đã xử lý yêu cầu của bạn.";
                }
                sendAIWebReply(msgId, reply, action, val);
              }
            }
          }
        } else {
          Serial.printf("[AI LỖI] Máy chủ Groq từ chối (HTTP %d)\n", httpCode);
          Serial.println(https.getString());
          sendAIWebReply(msgId, String("Máy chủ AI trả về lỗi HTTP ") + String(httpCode) + ". Vui lòng kiểm tra API key hoặc model.");
        }
      } else {
        Serial.printf("[AI LỖI] POST thất bại. Chi tiết: %s\n", https.errorToString(httpCode).c_str());
        sendAIWebReply(msgId, "Không nhận được phản hồi từ máy chủ AI. Vui lòng thử lại sau.");
      }
      https.end();
    } else {
      Serial.println("[AI LỖI] Không thể mở kết nối HTTPS (Lỗi DNS hoặc Mạng).");
      sendAIWebReply(msgId, "Không thể kết nối tới máy chủ AI (lỗi DNS hoặc mạng).");
    }
    delete client; // Giải phóng RAM siêu quan trọng
  } else {
    Serial.println("[AI LỖI] Tràn RAM! Không thể tạo WiFiClientSecure.");
    sendAIWebReply(msgId, "Thiết bị đang thiếu bộ nhớ để gọi AI. Vui lòng thử lại.");
  }
}

void sendACStatusToWeb(AsyncWebSocketClient *targetClient) {
  if (targetClient == nullptr && ws.count() == 0) return;

  const ACStateSnapshot acState = getACStateSnapshot();
  JsonDocument doc;
  doc["type"] = "ac_status";
  doc["power"] = acState.power;
  doc["temp"] = acState.temp;
  doc["fan"] = acState.fan == 0 ? "auto" : String(acState.fan);
  doc["mode"] = acState.mode;
  doc["turbo"] = acState.turbo;
  doc["silence"] = acState.silence;
  doc["auto_tinyml"] = acState.autoTinyml;
  doc["timer_half_hours"] = acState.timerHalfHours;

  String jsonString;
  serializeJson(doc, jsonString);
  if (targetClient != nullptr) {
    targetClient->text(jsonString);
  } else {
    ws.textAll(jsonString);
  }
}

// ==============================================================
// 1. HÀM PHÁT DỮ LIỆU CẢM BIẾN LÊN WEB (BROADCAST)
// ==============================================================
void notifySensorData() {
  const SensorSnapshot sensor = getSensorSnapshot();
  if (!sensor.ready) return;

  // Chỉ gửi khi có ít nhất 1 trình duyệt đang mở
  if (ws.count() > 0) {
    JsonDocument doc; 
    doc["type"] = "sensor";
    doc["temp"] = sensor.temperature;
    doc["hum"] = sensor.humidity;
    
    String jsonString;
    serializeJson(doc, jsonString);
    ws.textAll(jsonString); // Bắn dữ liệu đi
  }
}

// ==============================================================
// 2. HÀM XỬ LÝ LỆNH JSON TỪ WEB GỬI XUỐNG
// ==============================================================
void handleWebSocketMessage(AsyncWebSocketClient *client, void *arg, uint8_t *data, size_t len) {
  AwsFrameInfo *info = (AwsFrameInfo*)arg;
  if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, data, len);
    if (error) {
      Serial.println("Loi parse JSON!");
      return;
    }
    
    // Đọc thông tin từ gói JSON
    if (doc["action"].is<const char *>() && doc["val"].is<const char *>()) {
      String act = doc["action"].as<String>();
      act.trim();
      
      if (act.equalsIgnoreCase("chat") || act.equalsIgnoreCase("analyze_24h")) {
        String chatText = doc["val"].as<String>();
        String msgId = act.equalsIgnoreCase("analyze_24h")
                           ? String("analysis_24h")
                           : (doc["msgId"] | String(""));
        
        AiMessage msg;
        memset(&msg, 0, sizeof(AiMessage));
        strlcpy(msg.text, chatText.c_str(), sizeof(msg.text));
        strlcpy(msg.msgId, msgId.c_str(), sizeof(msg.msgId));
        
        BaseType_t res = xQueueSend(aiQueue, &msg, 0);
        if (res == pdTRUE) {
            Serial.println("[WS] Da nem thanh cong lenh AI vao Queue!");
        } else if (!act.equalsIgnoreCase("analyze_24h")) {
            JsonDocument errDoc;
            errDoc["type"] = "ai_reply";
            errDoc["msgId"] = msgId;
            errDoc["reply"] = "Hàng đợi AI đang đầy. Vui lòng thử lại sau.";
            String errPayload;
            serializeJson(errDoc, errPayload);
            client->text(errPayload);
        }
      } else if (!queueACCommand(act, doc["val"].as<String>())) {
        JsonDocument errorDoc;
        errorDoc["type"] = "command_error";
        errorDoc["reply"] = "Lệnh không hợp lệ hoặc hàng đợi điều khiển đang đầy.";
        String errorPayload;
        serializeJson(errorDoc, errorPayload);
        client->text(errorPayload);
        sendACStatusToWeb(client);
      }
    }
  }
}

// Bắt các sự kiện kết nối của WebSocket
void onEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    Serial.printf("Co trinh duyet ket noi! ID: %u\n", client->id());
    sendHistoryToWeb();
    sendACStatusToWeb(client);
  } else if (type == WS_EVT_DISCONNECT) {
    Serial.printf("Trinh duyet dong ket noi! ID: %u\n", client->id());
  } else if (type == WS_EVT_DATA) {
    handleWebSocketMessage(client, arg, data, len);
  }
}

// ========== Quản lý WiFi ==========
void startAP()
{
  WiFi.mode(WIFI_AP);
  const char *apPassword = "21122006";
  if (!WiFi.softAP("AKIRA", apPassword)) {
      Serial.println("Loi: Khong the phat AP"); 
  }
  Serial.print("Dang phat Wi-Fi AP. IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.printf("Mat khau AP mac dinh: %s\n", apPassword);
  isAPMode = true;
  connecting = false;
  isWifiConnected = false;
}

void connectToWiFi()
{
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifi_ssid.c_str(), wifi_password.c_str());
  Serial.print("Dang thu ket noi toi: ");
  Serial.println(wifi_ssid);
}

// ========== Định tuyến Web (Web Routing) ==========
void setupServer()
{
  // 1. Gắn sự kiện WebSocket
  ws.onEvent(onEvent);
  server.addHandler(&ws);

  // 2. API CONNECT: Nhận thông tin Wi-Fi và Ghi vào Flash 
  server.on("/connect", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("ssid")) {
      wifi_ssid = request->getParam("ssid")->value();
      wifi_password = request->hasParam("pass") ? request->getParam("pass")->value() : "";
      
      preferences.begin("wifi-config", false);
      preferences.putString("ssid", wifi_ssid);
      preferences.putString("pass", wifi_password);
      preferences.end(); 

      Serial.println("Da luu Wi-Fi vao Flash!");
      request->send(200, "text/plain", "OK");

      isAPMode = false;
      connecting = true;
      connect_start_ms = millis();
      connectToWiFi(); 
    } else {
      request->send(400, "text/plain", "Thieu thong tin SSID");
    }
  });

  // 1. API cung cấp dữ liệu cảm biến & trạng thái TinyML cho Python Gateway
  server.on("/api/gateway/telemetry", HTTP_GET, [](AsyncWebServerRequest *request) {
    const SensorSnapshot sensor = getSensorSnapshot();
    const ACStateSnapshot acState = getACStateSnapshot();
    JsonDocument doc;

    doc["device_id"] = "YoloUNO_ESP32S3";
    doc["ready"] = sensor.ready;
    if (sensor.ready) {
      doc["temperature"] = sensor.temperature;
      doc["humidity"] = sensor.humidity;
    }
    doc["anomaly_score"] = glob_anomaly_score;
    doc["is_anomaly"] = glob_is_anomaly;
    doc["ac_state"] = acState.power;
    doc["ac_temp"] = acState.temp;
    doc["ac_fan"] = acState.fan == 0 ? "auto" : String(acState.fan);
    doc["ac_turbo"] = acState.turbo;
    doc["ac_silence"] = acState.silence;
    doc["ac_mode"] = acState.mode;
    doc["ac_timer_half_hours"] = acState.timerHalfHours;
    doc["auto_tinyml"] = acState.autoTinyml;
    doc["rssi"] = WiFi.RSSI();
    doc["uptime_s"] = millis() / 1000;
    doc["node_online"] = WiFi.status() == WL_CONNECTED &&
                         (!sensor.ready || millis() - sensor.updatedAtMs <= SENSOR_STALE_TIMEOUT_MS);

    String jsonResponse;
    serializeJson(doc, jsonResponse);
    request->send(200, "application/json", jsonResponse);
  });

  server.on("/api/gateway/control", HTTP_POST, [](AsyncWebServerRequest *request) {
    if (kGatewayApiToken[0] == '\0' || !request->hasHeader("X-Gateway-Token") ||
        request->getHeader("X-Gateway-Token")->value() != kGatewayApiToken) {
      request->send(401, "application/json", "{\"status\":\"error\",\"message\":\"Unauthorized\"}");
      return;
    }

    const bool hasPower = request->hasParam("power");
    const bool hasTemp = request->hasParam("temp");
    const bool hasFan = request->hasParam("fan");
    const bool hasMode = request->hasParam("mode");
    const bool hasTurbo = request->hasParam("turbo");
    const bool hasSilence = request->hasParam("silence");
    const bool hasTimer = request->hasParam("timer");
    const bool hasAuto = request->hasParam("auto_tinyml");
    const uint8_t parameterCount = static_cast<uint8_t>(hasPower) +
                                   static_cast<uint8_t>(hasTemp) +
                                   static_cast<uint8_t>(hasFan) +
                                   static_cast<uint8_t>(hasMode) +
                                   static_cast<uint8_t>(hasTurbo) +
                                   static_cast<uint8_t>(hasSilence) +
                                   static_cast<uint8_t>(hasTimer) +
                                   static_cast<uint8_t>(hasAuto);
    if (parameterCount != 1) {
      request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Missing or invalid control parameters\"}");
      return;
    }

    if (hasAuto) {
      String value = request->getParam("auto_tinyml")->value();
      value.trim();
      value.toLowerCase();
      if (value != "true" && value != "false" && value != "1" && value != "0") {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid auto_tinyml value\"}");
        return;
      }
      setAutoTinymlState(value == "true" || value == "1");
      sendACStatusToWeb();
      request->send(202, "application/json", "{\"status\":\"accepted\"}");
      return;
    }

    const String action = hasPower ? "power" :
                          hasTemp ? "temp" :
                          hasFan ? "fan" :
                          hasMode ? "mode" :
                          hasTurbo ? "turbo" :
                          hasSilence ? "silence" : "timer";
    const String parameter = hasPower ? "power" :
                             hasTemp ? "temp" :
                             hasFan ? "fan" :
                             hasMode ? "mode" :
                             hasTurbo ? "turbo" :
                             hasSilence ? "silence" : "timer";
    const String value = request->getParam(parameter)->value();
    ACCommand::Item normalizedCommand = {};
    if (!normalizeACCommand(action, value, normalizedCommand)) {
      request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid control value\"}");
      return;
    }
    if (!queueACCommand(action, value)) {
      request->send(503, "application/json", "{\"status\":\"error\",\"message\":\"Control queue is full\"}");
      return;
    }
    request->send(202, "application/json", "{\"status\":\"accepted\"}");
  });

  // Khi truy cập IP gốc ("/"), nó sẽ tự động mở "index.html"
  server.serveStatic("/", SPIFFS, "/").setDefaultFile("index.html");

  server.begin();
  Serial.println("Async Web Server & WebSocket da chay!");

  ac.begin();
  ac.setRaw(currentAcState);
  ACStateSnapshot initialState = {};
  initialState.power = (currentAcState[9] & 0x20) != 0;
  initialState.temp = 25;
  initialState.fan = 2;
  initialState.timerHalfHours = 0;
  strlcpy(initialState.mode, "cool", sizeof(initialState.mode));
  setACOperationalState(initialState);
}

// ========== Main Task (Chạy bởi FreeRTOS) ==========
void main_server_task(void *pvParameters)
{
  acCommandQueue = xQueueCreate(8, sizeof(ACCommand));
  if (acCommandQueue == NULL) {
    Serial.println("[AC] Khong the tao hang doi dieu khien.");
    vTaskDelete(NULL);
    return;
  }

  unsigned long lastHistorySampleMs = 0;
  bool hasHistorySample = false;

  pinMode(BOOT_PIN, INPUT_PULLUP);
  pinMode(LED1_PIN, OUTPUT); 

  if (!SPIFFS.begin(true)) {
    Serial.println("Loi: Khong the mount SPIFFS");
  }

  // TỐI ƯU KHỞI ĐỘNG: Đọc Flash xem đã từng lưu mạng Wi-Fi nào chưa?
  preferences.begin("wifi-config", false); // Tham số false = chế độ Read/Write
  wifi_ssid = preferences.getString("ssid", "");
  wifi_password = preferences.getString("pass", "");
  preferences.end();

  if (wifi_ssid == "") {
    // Nếu chưa có mạng nào được lưu -> Mở Captive Portal (AP) để người dùng cài đặt
    Serial.println("Chua co cau hinh Wi-Fi. Khoi đong che đo cai đat...");
    startAP();
  } else {
    // Nếu đã có -> Thử kết nối ngay lập tức
    Serial.println("Tim thay Wi-Fi da luu. Tien hanh ket noi...");
    connecting = true;
    connect_start_ms = millis();
    connectToWiFi();
  }

  setupServer();

  while (1)
  {
    const unsigned long now = millis();
    const SensorSnapshot sensor = getSensorSnapshot();
    if (sensor.ready && millis() - sensor.updatedAtMs <= SENSOR_STALE_TIMEOUT_MS &&
        (!hasHistorySample || now - lastHistorySampleMs >= historySampleIntervalMs)) {
      addHistoryData(sensor.temperature, sensor.humidity);
      lastHistorySampleMs = now;
      hasHistorySample = true;
      sendHistoryToWeb();
    }

    // ==============================================================
    // Chỉ task này phát IR; WebSocket, MQTT và HTTP đều gửi lệnh qua queue.
    // ==============================================================
    ACCommand command;
    while (xQueueReceive(acCommandQueue, &command, 0) == pdTRUE) {
      for (uint8_t i = 0; i < command.count; ++i) {
        executeACCommand(String(command.items[i].action),
                         String(command.items[i].value));
      }
    }
    
    // ==============================================================
    // TÍNH NĂNG FACTORY RESET: Nhấn giữ nút BOOT 3 giây để xóa Wi-Fi
    // ==============================================================
    if (digitalRead(BOOT_PIN) == LOW)
    {
      vTaskDelay(pdMS_TO_TICKS(3000)); // Dùng hàm delay chuẩn của FreeRTOS
      if (digitalRead(BOOT_PIN) == LOW)
      {
        Serial.println("FACTORY RESET: Dang xoa cau hinh Wi-Fi...");
        
        // Xóa sạch bộ nhớ
        preferences.begin("wifi-config", false);
        preferences.clear();
        preferences.end();
        
        // Nháy đèn LED báo hiệu đã xóa xong
        for(int i=0; i<3; i++) {
          digitalWrite(LED1_PIN, HIGH); vTaskDelay(pdMS_TO_TICKS(200));
          digitalWrite(LED1_PIN, LOW); vTaskDelay(pdMS_TO_TICKS(200));
        }

        startAP(); // Bật lại chế độ phát Wi-Fi
        
        // Chống dội phím: Chờ người dùng thả tay ra mới chạy tiếp
        while(digitalRead(BOOT_PIN) == LOW) { vTaskDelay(pdMS_TO_TICKS(50)); }
      }
    }

    // ==============================================================
    // XỬ LÝ TRẠNG THÁI KẾT NỐI MẠNG
    // ==============================================================
    if (connecting)
    {
      if (WiFi.status() == WL_CONNECTED)
      {
        Serial.print("Ket noi thanh cong! IP cuc bo: ");
        Serial.println(WiFi.localIP());
        isWifiConnected = true; 
        isAPMode = false;
        connecting = false;
        
        xSemaphoreGive(xBinarySemaphoreInternet); // Báo cho các Task khác biết có mạng
      }
      // Timeout: Nếu 15 giây không vào được mạng đã lưu -> Mở AP lại
      else if (millis() - connect_start_ms > 15000) 
      { 
        Serial.println("Loi ket noi Wi-Fi. Tro ve che đo cai đat AP.");
        startAP();
        connecting = false;
        isWifiConnected = false;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(50)); // Nhường CPU cho các Task khác
  }
}