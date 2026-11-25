#include "../include/mainserver.h"


bool isAPMode = true;
AsyncWebServer server(80); 
AsyncWebSocket ws("/ws");
Preferences preferences; // Đối tượng truy xuất Flash
#ifndef GROQ_API_KEY
#define GROQ_API_KEY ""
#endif

namespace
{
const char kGroqApiKey[] = GROQ_API_KEY;
}

unsigned long connect_start_ms = 0;
bool connecting = false;

// THÊM 3 BIẾN NÀY DÙNG ĐỂ GIAO TIẾP TASK
volatile bool hasNewCommand = false;
String webAction = "";
String webValue = "";

const uint16_t kIrLedPin = 4; 
IRac ac(kIrLedPin);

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

void analyze24hData() {
  SensorDataPoint snapshot[MAX_HISTORY];
  int count = 0;
  copyHistorySnapshot(snapshot, count);
  if (count == 0) return;

  float minT = 99, maxT = -99, sumT = 0;
  float minH = 99, maxH = -99, sumH = 0;

  for (int i = 0; i < count; i++) {
    float t = snapshot[i].temp;
    float h = snapshot[i].hum;
    if (t < minT) minT = t; if (t > maxT) maxT = t; sumT += t;
    if (h < minH) minH = h; if (h > maxH) maxH = h; sumH += h;
  }

  float avgT = sumT / count;
  float avgH = sumH / count;

  // Đóng gói Prompt phân tích gửi Groq
  String prompt = String("Đây là dữ liệu thời tiết trong phòng 24h qua:\n") +
                 "- Nhiệt độ: Thấp nhất " + String(minT, 1) + "°C, Cao nhất " + String(maxT, 1) + "°C, Trung bình " + String(avgT, 1) + "°C\n" +
                 "- Độ ẩm: Thấp nhất " + String(minH, 1) + "%," + " Cao nhất " + String(maxH, 1) + "%," + " Trung bình " + String(avgH, 1) + "%\n" +
                 "Hãy đưa ra nhận xét ngắn gọn (3 câu) về mức độ thoải mái, nguy cơ ẩm mốc/sức khỏe và khuyến nghị cài đặt nhiệt độ phòng phù hợp.";

  // Gọi hàm gửi sang Groq API đã viết sẵn
  processAIChat(prompt, "analysis_24h");
}

// ==========================================
// HÀM CHUYỂN ĐỔI LỆNH THÀNH XUNG HỒNG NGOẠI CASPER
// ==========================================
void executeACCommand(String action, String val) {
    action.toLowerCase();
    val.toLowerCase();
    
    // 1. NGUỒN (POWER)
    if (action == "power") {
        ac.next.power = (val == "on");
        Serial.printf("[IR Casper] POWER: %s\n", ac.next.power ? "ON" : "OFF");
    } 
    // 2. NHIỆT ĐỘ (TEMP)
    else if (action == "temp") {
        int t = val.toInt();
        if (t >= 16 && t <= 30) {
            ac.next.degrees = t;
            Serial.printf("[IR Casper] TEMP: %d°C\n", t);
        }
    } 
    // 3. CHẾ ĐỘ (MODE)
    else if (action == "mode") {
        if (val == "cool") ac.next.mode = stdAc::opmode_t::kCool;
        else if (val == "dry") ac.next.mode = stdAc::opmode_t::kDry;
        else if (val == "auto") ac.next.mode = stdAc::opmode_t::kAuto;
        else if (val == "heat") ac.next.mode = stdAc::opmode_t::kHeat;
        Serial.printf("[IR Casper] MODE: %s\n", val.c_str());
    } 
    // 4. TỐC ĐỘ QUẠT (FAN)
    else if (action == "fan") {
        if (val == "low" || val == "min") ac.next.fanspeed = stdAc::fanspeed_t::kMin;
        else if (val == "med" || val == "medium") ac.next.fanspeed = stdAc::fanspeed_t::kMedium;
        else if (val == "high" || val == "max") ac.next.fanspeed = stdAc::fanspeed_t::kMax;
        else if (val == "auto") ac.next.fanspeed = stdAc::fanspeed_t::kAuto;
        Serial.printf("[IR Casper] FAN: %s\n", val.c_str());
    } 
    // 5. HẸN GIỜ TẮT (TIMER)
    else if (action == "timer") {
        float hours = val.toFloat();
        if (hours > 0) {
            ac.next.sleep = (int16_t)(hours * 60); // Đổi giờ sang phút
            Serial.printf("[IR Casper] TIMER: %.1f gio (%d phut)\n", hours, ac.next.sleep);
        } else {
            ac.next.sleep = -1; // -1 là tắt hẹn giờ
            Serial.println("[IR Casper] TIMER: OFF");
        }
    }
    Serial.println("[IR DEBUG] Đang kích hoạt chân GPIO 4 bắn xung IR...");
    
    ac.sendAc(); // Hàm phát hồng ngoại
    
    Serial.println("[IR DEBUG] === ĐÃ BẮN XONG TÍN HIỆU IR MÁY LẠNH ===\n");
}

void processAIChat(String text, String msgId) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[AI] Lỗi: Không có mạng Internet.");
    
    // Gửi lỗi lên chatbox
    JsonDocument errDoc;
    errDoc["type"] = "ai_reply";
    errDoc["msgId"] = msgId;
    errDoc["reply"] = "Xin lỗi, mạch chưa kết nối Internet. Vui lòng kiểm tra lại Wi-Fi!";
    String errPayload;
    serializeJson(errDoc, errPayload);
    ws.textAll(errPayload);
    return;
  }

  if (kGroqApiKey[0] == '\0') {
    Serial.println("[AI] Chua cau hinh GROQ_API_KEY.");
    JsonDocument errDoc;
    errDoc["type"] = "ai_reply";
    errDoc["msgId"] = msgId;
    errDoc["reply"] = "Chức năng AI chưa được cấu hình API key.";
    String errPayload;
    serializeJson(errDoc, errPayload);
    ws.textAll(errPayload);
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
      sysMsg["content"] = "Bạn là Smart AC. Trả về DUY NHẤT 1 JSON: {\"action\":\"temp/power/fan/mode/timer\", \"val\":\"giá trị\", \"reply\":\"Câu trả lời thân thiện\"}. "
                        "Quy tắc bắt buộc: "
                        "1. User kêu nóng -> action: mode, val: cool (hoặc action: temp, val: số thấp). "
                        "2. User kêu lạnh -> action: mode, val: heat. "
                        "3. User kêu 'nồm', 'ẩm ướt', 'rít da' -> action: mode, val: dry. "
                        "4. User kêu ồn, gió mạnh -> action: fan, val: low. "
                        "5. User muốn tiết kiệm điện -> action: mode, val: auto. "
                        "Không giải thích thêm ngoài JSON.";
      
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
          deserializeJson(resDoc, payload);
          String aiContent = resDoc["choices"][0]["message"]["content"].as<String>();
          
          JsonDocument intentDoc;
          deserializeJson(intentDoc, aiContent);
          
          String action = intentDoc["action"].as<String>();
          String val = intentDoc["val"].as<String>();
          String reply = intentDoc["reply"].as<String>();

          // Gọi hàm bắn hồng ngoại từ AI
          executeACCommand(action, val);

          // Bắn lệnh ngược lên Web
          JsonDocument wsDoc;
          wsDoc["type"] = "ai_reply";
          wsDoc["msgId"] = msgId;
          wsDoc["action"] = action;
          wsDoc["val"] = val;
          wsDoc["reply"] = reply;
          
          String wsPayload;
          serializeJson(wsDoc, wsPayload);
          ws.textAll(wsPayload);
          
        } else {
          Serial.printf("[AI LỖI] Máy chủ Groq từ chối (HTTP %d)\n", httpCode);
          Serial.println(https.getString());
        }
      } else {
        Serial.printf("[AI LỖI] POST thất bại. Chi tiết: %s\n", https.errorToString(httpCode).c_str());
      }
      https.end();
    } else {
      Serial.println("[AI LỖI] Không thể mở kết nối HTTPS (Lỗi DNS hoặc Mạng).");
    }
    delete client; // Giải phóng RAM siêu quan trọng
  } else {
    Serial.println("[AI LỖI] Tràn RAM! Không thể tạo WiFiClientSecure.");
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
      
      if (act.equalsIgnoreCase("chat")) {
        String chatText = doc["val"].as<String>();
        String msgId = doc["msgId"].as<String>();
        
        AiMessage msg;
        memset(&msg, 0, sizeof(AiMessage));
        strlcpy(msg.text, chatText.c_str(), sizeof(msg.text));
        strlcpy(msg.msgId, msgId.c_str(), sizeof(msg.msgId));
        
        BaseType_t res = xQueueSend(aiQueue, &msg, 0);
        if (res == pdTRUE) {
            Serial.println("[WS] Da nem thanh cong lenh AI vao Queue!");
        } else {
            JsonDocument errDoc;
            errDoc["type"] = "ai_reply";
            errDoc["msgId"] = msgId;
            errDoc["reply"] = "Hàng đợi AI đang đầy. Vui lòng thử lại sau.";
            String errPayload;
            serializeJson(errDoc, errPayload);
            client->text(errPayload);
        }
      } else {
        webAction = act;
        webValue = doc["val"].as<String>();
        hasNewCommand = true;
      }
    }
  }
}

// Bắt các sự kiện kết nối của WebSocket
void onEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    Serial.printf("Co trinh duyet ket noi! ID: %u\n", client->id());
    sendHistoryToWeb();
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
  if (!WiFi.softAP("AKIRA", "21122006")) {
      Serial.println("Loi: Khong the phat AP"); 
  }
  Serial.print("Dang phat Wi-Fi AP. IP: ");
  Serial.println(WiFi.softAPIP());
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

  // Khi truy cập IP gốc ("/"), nó sẽ tự động mở "index.html"
  server.serveStatic("/", SPIFFS, "/").setDefaultFile("index.html");

  server.begin();
  Serial.println("Async Web Server & WebSocket da chay!");

  ac.next.protocol = decode_type_t::GREE; // ĐỔI SANG HÃNG NHÀ BẠN: DAIKIN, LG, GREE, MITSUBISHI_AC, TOSHIBA_AC, SAMSUNG_AC...
  ac.next.model = 1;
  ac.next.power = false; // Mặc định tắt
  ac.next.degrees = 25;  // Mặc định 25 độ
  ac.next.mode = stdAc::opmode_t::kCool; // Mặc định Cool
  ac.next.fanspeed = stdAc::fanspeed_t::kAuto; // Mặc định Auto
}

// ========== Main Task (Chạy bởi FreeRTOS) ==========
void main_server_task(void *pvParameters)
{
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
    // XỬ LÝ LỆNH ĐIỀU KHIỂN TỪ WEB (AN TOÀN TRÊN MAIN TASK)
    // ==============================================================
    if (hasNewCommand) 
    {
      hasNewCommand = false; // Tắt cờ đi để không xử lý trùng
      
      Serial.println("\n===========================");
      Serial.println(">>> CO LENH TU WEB <<<");
      Serial.print("Hanh đong (Action): "); Serial.println(webAction);
      Serial.print("Gia tri (Value)   : "); Serial.println(webValue);
      Serial.println("===========================\n");

      executeACCommand(webAction, webValue);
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