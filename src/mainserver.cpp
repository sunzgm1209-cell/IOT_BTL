#include "../include/mainserver.h"
#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <SPIFFS.h>
#include <Preferences.h> // Thêm thư viện quản lý bộ nhớ Flash

bool isAPMode = true;
AsyncWebServer server(80); 
Preferences preferences; // Đối tượng truy xuất Flash

unsigned long connect_start_ms = 0;
bool connecting = false;

// THÊM 3 BIẾN NÀY DÙNG ĐỂ GIAO TIẾP TASK
volatile bool hasNewCommand = false;
String webAction = "";
String webValue = "";

// ========== Quản lý WiFi ==========
void startAP()
{
  WiFi.mode(WIFI_AP);
  // Thay đổi tên Wi-Fi phát ra cho chuyên nghiệp
  if (!WiFi.softAP("AKIRA", "21122006")) {
      Serial.println("Lỗi: Không thể phát AP"); 
  }
  Serial.print("Đang phát Wi-Fi AP. IP: ");
  Serial.println(WiFi.softAPIP());
  isAPMode = true;
  connecting = false;
  isWifiConnected = false;
}

void connectToWiFi()
{
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifi_ssid.c_str(), wifi_password.c_str());
  Serial.print("Đang thử kết nối tới: ");
  Serial.println(wifi_ssid);
}

// ========== Định tuyến Web (Web Routing) ==========
void setupServer()
{
  

  // API NHẬN LỆNH ĐIỀU KHIỂN TỪ GIAO DIỆN WEB
  server.on("/api/ac", HTTP_GET, [](AsyncWebServerRequest *request){
    String action = "";
    String value = "";

    // Đọc tham số từ Web gửi xuống
    if (request->hasParam("action")) {
      action = request->getParam("action")->value();
    }
    if (request->hasParam("val")) {
      value = request->getParam("val")->value();
    }

    // Bật cờ báo cho Main Task biết có lệnh mới
    hasNewCommand = true;

    // Xử lý logic dựa trên action
    Serial.println("--- CÓ LỆNH TỪ WEB ---");
    
    if (action == "power") {
      Serial.print("Nút Nguồn: "); Serial.println(value);
      // Tương lai: Gọi hàm phát hồng ngoại bật/tắt máy lạnh ở đây
    } 
    else if (action == "temp") {
      Serial.print("Chỉnh Nhiệt độ thành: "); Serial.println(value);
      // Tương lai: Cập nhật biến nhiệt độ mục tiêu và bắn hồng ngoại
    }
    else if (action == "mode") {
      Serial.print("Đổi Chế độ thành: "); Serial.println(value);
    }
    else if (action == "fan") {
      Serial.print("Đổi Tốc độ quạt thành: "); Serial.println(value);
    }
    else if (action == "timer") {
      Serial.print("Cài Hẹn giờ: "); Serial.println(value);
    }

    // Trả lời cho Web biết ESP32 đã nhận lệnh thành công
    request->send(200, "application/json", "{\"status\":\"success\"}");
  });

  // 2. API CONNECT: Nhận thông tin Wi-Fi và Ghi vào Flash (Giữ nguyên như cũ)
  server.on("/connect", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("ssid")) {
      wifi_ssid = request->getParam("ssid")->value();
      wifi_password = request->hasParam("pass") ? request->getParam("pass")->value() : "";
      
      preferences.begin("wifi-config", false);
      preferences.putString("ssid", wifi_ssid);
      preferences.putString("pass", wifi_password);
      preferences.end(); 

      Serial.println("Đã lưu Wi-Fi vào Flash vĩnh viễn!");
      request->send(200, "text/plain", "OK");

      isAPMode = false;
      connecting = true;
      connect_start_ms = millis();
      connectToWiFi(); 
    } else {
      request->send(400, "text/plain", "Thiếu thông tin SSID");
    }
  });

  // 1. LỆNH THẦN THÁNH: Tự động phục vụ TẤT CẢ các file tĩnh có trong SPIFFS (html, css, js, hình ảnh, font...)
  // Khi truy cập IP gốc ("/"), nó sẽ tự động mở "index.html"
  server.serveStatic("/", SPIFFS, "/").setDefaultFile("index.html");

  server.begin();
  Serial.println("Async Web Server đã chạy!");
}

// ========== Main Task (Chạy bởi FreeRTOS) ==========
void main_server_task(void *pvParameters)
{
  pinMode(BOOT_PIN, INPUT_PULLUP);
  pinMode(LED1_PIN, OUTPUT); 

  if (!SPIFFS.begin(true)) {
    Serial.println("Lỗi: Không thể mount SPIFFS");
  }

  // TỐI ƯU KHỞI ĐỘNG: Đọc Flash xem đã từng lưu mạng Wi-Fi nào chưa?
  preferences.begin("wifi-config", false); // Tham số false = chế độ Read/Write
  wifi_ssid = preferences.getString("ssid", "");
  wifi_password = preferences.getString("pass", "");
  preferences.end();

  if (wifi_ssid == "") {
    // Nếu chưa có mạng nào được lưu -> Mở Captive Portal (AP) để người dùng cài đặt
    Serial.println("Chưa có cấu hình Wi-Fi. Khởi động chế độ cài đặt...");
    startAP();
  } else {
    // Nếu đã có -> Thử kết nối ngay lập tức
    Serial.println("Tìm thấy Wi-Fi đã lưu. Tiến hành kết nối...");
    connecting = true;
    connect_start_ms = millis();
    connectToWiFi();
  }

  setupServer();

  while (1)
  {
    // ==============================================================
    // XỬ LÝ LỆNH ĐIỀU KHIỂN TỪ WEB (AN TOÀN TRÊN MAIN TASK)
    // ==============================================================
    if (hasNewCommand) 
    {
      hasNewCommand = false; // Tắt cờ đi để không xử lý trùng
      
      Serial.println("\n===========================");
      Serial.println(">>> CÓ LỆNH TỪ WEB <<<");
      Serial.print("Hành động (Action): "); Serial.println(webAction);
      Serial.print("Giá trị (Value)   : "); Serial.println(webValue);
      Serial.println("===========================\n");

      // Nơi đặt code điều khiển phần cứng tương lai
      if (webAction == "power") {
      Serial.print("Nút Nguồn: "); Serial.println(webValue);
      // Tương lai: Gọi hàm phát hồng ngoại bật/tắt máy lạnh ở đây
    } 
    else if (webAction == "temp") {
      Serial.print("Chỉnh Nhiệt độ thành: "); Serial.println(webValue);
      // Tương lai: Cập nhật biến nhiệt độ mục tiêu và bắn hồng ngoại
    }
    else if (webAction == "mode") {
      Serial.print("Đổi Chế độ thành: "); Serial.println(webValue);
    }
    else if (webAction == "fan") {
      Serial.print("Đổi Tốc độ quạt thành: "); Serial.println(webValue);
    }
    else if (webAction == "timer") {
      Serial.print("Cài Hẹn giờ: "); Serial.println(webValue);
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
        Serial.println("FACTORY RESET: Đang xóa cấu hình Wi-Fi...");
        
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
        Serial.print("Kết nối thành công! IP cục bộ: ");
        Serial.println(WiFi.localIP());
        isWifiConnected = true; 
        isAPMode = false;
        connecting = false;
        
        xSemaphoreGive(xBinarySemaphoreInternet); // Báo cho các Task khác biết có mạng
      }
      // Timeout: Nếu 15 giây không vào được mạng đã lưu -> Mở AP lại
      else if (millis() - connect_start_ms > 15000) 
      { 
        Serial.println("Lỗi kết nối Wi-Fi. Trở về chế độ cài đặt AP.");
        startAP();
        connecting = false;
        isWifiConnected = false;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(50)); // Nhường CPU cho các Task khác
  }
}