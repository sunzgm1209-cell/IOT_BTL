// ==========================================
// 1. HIỆU ỨNG HEADER (NAV PILL)
// ==========================================
window.addEventListener('scroll', function() {
  const navPill = document.querySelector('.pill');
  if (window.scrollY > 20) {
    navPill.classList.add('scrolled');
  } else {
    navPill.classList.remove('scrolled');
  }
});

// ==========================================
// 2. KHỞI TẠO CÁC CHỨC NĂNG KHI LOAD TRANG
// ==========================================
document.addEventListener("DOMContentLoaded", function() {
    
    // --- A. Giả lập dữ liệu Cảm biến (Mock Data) ---
    const tempElement = document.getElementById("temp-value");
    const humElement = document.getElementById("hum-value"); 

    function getRandomInt(min, max) {
        return Math.floor(Math.random() * (max - min + 1)) + min;
    }

    setInterval(() => {
        if(tempElement) {
            let fakeTemp = getRandomInt(24, 32); 
            tempElement.innerText = fakeTemp + " °C";
        }
        if(humElement) {
            let fakeHum = getRandomInt(50, 80);
            humElement.innerText = fakeHum + " %";
        }
        
        // TƯƠNG TÁC ESP32: 
        // Khi làm mạch thật, hãy xóa toàn bộ đoạn code trong setInterval này.
        // Thay bằng hàm fetch('/api/sensors') để gọi API từ C++ lấy dữ liệu thật, 
        // hoặc tốt nhất là dùng WebSockets để mạch tự động đẩy (push) dữ liệu lên đây.
        
    }, 3000); 

    // --- B. Logic Nút Nguồn (Power) ---
    const powerBtn = document.getElementById('power-btn');
    const powerText = document.getElementById('power-text');
    const powerIcon = document.getElementById('power-icon');
    let isAcOn = false;

    if(powerBtn) {
        powerBtn.addEventListener('click', () => {
            isAcOn = !isAcOn; 
            
            if(isAcOn) {
                // Đổi UI sang BẬTS
                powerBtn.classList.remove('card-black');
                powerBtn.classList.add('card-cyan'); 
                powerText.innerText = 'SYSTEM ON';
                powerText.style.color = '#0c5140'; 
                powerIcon.style.stroke = '#0c5140'; 
                
                console.log("Mô phỏng: BẬT Máy lạnh");
                // TƯƠNG TÁC ESP32: 
                // Gọi API gửi lệnh bắn xung hồng ngoại BẬT AC
                fetch('/api/ac?action=power&val=on');
                
            } else {
                // Đổi UI sang TẮT
                powerBtn.classList.remove('card-cyan');
                powerBtn.classList.add('card-black'); 
                powerText.innerText = 'SYSTEM OFF';
                powerText.style.color = '#ffffff'; 
                powerIcon.style.stroke = '#ffffff'; 
                
                console.log("Mô phỏng: TẮT Máy lạnh");
                // TƯƠNG TÁC ESP32: 
                // Gọi API gửi lệnh bắn xung hồng ngoại TẮT AC
                fetch('/api/ac?action=power&val=off');
            }
        });
    }
});

// ==========================================
// 3. CÁC HÀM GỌI TỪ SỰ KIỆN ONCLICK (HTML)
// ==========================================

// --- C. Logic Điều chỉnh nhiệt độ mục tiêu (Target Temp) ---
let currentTargetTemp = 25; // Đặt mặc định khi vừa mở web

// Hàm này được gọi khi bấm nút + hoặc - (truyền tham số 1 hoặc -1)
window.changeTemp = function(delta) {
    const targetTempEl = document.getElementById('target-temp');
    if (!targetTempEl) return;

    let newTemp = currentTargetTemp + delta;
    
    // Giới hạn nhiệt độ từ 16 đến 30 độ C
    if (newTemp >= 16 && newTemp <= 30) {
        currentTargetTemp = newTemp;
        targetTempEl.innerHTML = currentTargetTemp + "&deg;";
        
        console.log("Mô phỏng: Chỉnh nhiệt độ thành " + currentTargetTemp + "°C");
        
        // TƯƠNG TÁC ESP32: 
        // Gửi mức nhiệt độ mới vừa chọn xuống vi điều khiển
        fetch(`/api/ac?action=temp&val=${currentTargetTemp}`);
    }
}

// --- D. Logic Chọn Chế độ hoạt động (Mode) ---
window.setMode = function(event, mode) {
    // Tìm tất cả các nút mode và xóa class 'active'
    const buttons = document.querySelectorAll('.mode-btn');
    buttons.forEach(btn => btn.classList.remove('active'));
    
    // Thêm class 'active' cho nút vừa bị bấm
    const clickedBtn = event.currentTarget;
    clickedBtn.classList.add('active');
    
    console.log("Mô phỏng: Đổi chế độ thành " + mode.toUpperCase());
    
    // TƯƠNG TÁC ESP32: 
    // Gửi lệnh chế độ (cool, dry, fan, auto) xuống mạch
    fetch(`/api/ac?action=mode&val=${mode}`);
}

// --- E. Logic Tốc độ quạt (Interactive Fan Card) ---
let currentFanState = 1; // 0: OFF, 1: LOW, 2: MED, 3: HIGH
const fanStates = ['OFF', 'LOW', 'MED', 'HIGH'];
const fanClasses = ['spin-off', 'spin-low', 'spin-med', 'spin-high'];

window.toggleFanSpeed = function() {
    // Tăng state lên 1, nếu vượt quá 3 thì quay lại 0
    currentFanState = (currentFanState + 1) % 4;
    
    const newText = fanStates[currentFanState];
    const newClass = fanClasses[currentFanState];

    // 1. Cập nhật tốc độ xoay của SVG
    const fanIcon = document.getElementById('fan-blade-icon');
    fanIcon.className.baseVal = newClass; // Dùng baseVal vì đây là thẻ SVG

    // 2. Cập nhật chữ và ép chạy lại hiệu ứng Ticker
    const statusText = document.getElementById('fan-status-text');
    statusText.innerText = newText;
    
    // Mẹo JS: Xóa class animation, đọc offsetWidth để trình duyệt vẽ lại (reflow), rồi gắn lại class
    statusText.classList.remove('text-ticker-animate');
    void statusText.offsetWidth; 
    statusText.classList.add('text-ticker-animate');

    console.log("Mô phỏng: Đổi Tốc độ quạt thành " + newText);
    
    // TƯƠNG TÁC ESP32: 
    fetch(`/api/ac?action=fan&val=${newText.toLowerCase()}`);
}

// --- F. Logic Hẹn giờ (Sleep Timer) ---
let currentTimer = 0; // 0 nghĩa là OFF, tăng giảm mỗi bước 0.5 giờ (30 phút)

window.changeTimer = function(delta) {
    const timerEl = document.getElementById('timer-val');
    if (!timerEl) return;

    let newTimer = currentTimer + delta;
    
    // Giới hạn hẹn giờ: Nhỏ nhất là 0 (OFF), lớn nhất là 8 tiếng
    if (newTimer >= 0 && newTimer <= 8) {
        currentTimer = newTimer;
        
        // Cập nhật giao diện
        if (currentTimer === 0) {
            timerEl.innerText = "OFF";
        } else {
            // Giữ nguyên logic tách riêng phần số và chữ H để style bằng CSS
            timerEl.innerHTML = currentTimer + "<span class='timer-unit'>H</span>";
        }
        
        console.log("Mô phỏng: Cài hẹn giờ tắt máy lạnh sau " + currentTimer + " giờ");
        
        // TƯƠNG TÁC ESP32: 
        // Gửi thông số hẹn giờ xuống vi điều khiển.
        // Tại firmware (C++), bạn có thể dùng xTimerCreate (Software Timer của FreeRTOS) 
        // để đếm lùi thời gian cực kỳ chuẩn xác và chuyên nghiệp.
        fetch(`/api/ac?action=timer&val=${currentTimer}`);
    }
}

// ==========================================
// CHART
// ==========================================
window.openModal = function(event, type) {
    event.preventDefault(); // Ngăn trình duyệt cuộn lên đầu trang
    
    const modalTitle = document.getElementById('modal-title');
    const modalAiText = document.getElementById('modal-ai-text');
    const chartPlaceholder = document.getElementById('modal-chart-placeholder');
    
    // Kiểm tra xem người dùng bấm vào ô nào để đổi Data
    if (type === 'temp') {
        modalTitle.innerText = "Temperature Stats";
        chartPlaceholder.innerText = "[ Biểu đồ dao động Nhiệt độ 24h ]";
        
        // Đoạn text giả lập từ AI
        modalAiText.innerText = "Nhiệt độ hiện tại (25°C) rất lý tưởng. Xu hướng hôm nay ổn định. Mức nhiệt này giúp tiết kiệm 15% điện năng so với mức 22°C hôm qua.";
        
    } else if (type === 'hum') {
        modalTitle.innerText = "Humidity Stats";
        chartPlaceholder.innerText = "[ Biểu đồ dao động Độ ẩm 24h ]";
        
        // Đoạn text giả lập từ AI
        modalAiText.innerText = "Độ ẩm phòng đang ở mức 65%, hơi cao so với mức tiêu chuẩn (40-60%). AI gợi ý bạn nên bật chế độ 'DRY' (Hút ẩm) trên máy lạnh khoảng 30 phút để tránh ẩm mốc và bảo vệ sức khỏe hô hấp.";
    }
    
    // Hiện Modal lên với hiệu ứng kính mờ (Frosted Glass)
    document.getElementById('chart-modal').classList.add('active');
}

window.closeModal = function() {
    // Ẩn Modal đi
    document.getElementById('chart-modal').classList.remove('active');
}

// ==========================================
// CHATBOX
// ==========================================
document.addEventListener("DOMContentLoaded", function() {
  
  // 1. LIÊN KẾT CÁC PHẦN TỬ
  const chatbox = document.getElementById('ai-chatbox');
  const closeBtn = document.getElementById('close-chat');
  
  // Nút mở chatbox (Giả sử bạn có 1 nút 'AI CHAT' trên menu có id là 'open-ai-chat')
  const openChatBtn = document.getElementById('open-ai-chat'); 

  const chatBody = document.getElementById('chatbox-body');
  const chatInput = document.getElementById('chat-input');
  const sendBtn = document.getElementById('send-chat-btn');

  // 2. LOGIC MỞ/TẮT CHATBOX VÀ LƯU STATE
  if (localStorage.getItem('aiChatState') === 'open') {
    chatbox.style.transition = 'none'; 
    chatbox.classList.add('active');
    setTimeout(() => chatbox.style.transition = '', 10);
  }

  if (openChatBtn) {
    openChatBtn.addEventListener('click', function(e) {
      e.preventDefault(); 
      chatbox.classList.toggle('active'); 
      localStorage.setItem('aiChatState', chatbox.classList.contains('active') ? 'open' : 'closed');
    });
  }

  if (closeBtn) {
    closeBtn.addEventListener('click', function() {
      chatbox.classList.remove('active'); 
      localStorage.setItem('aiChatState', 'closed'); 
    });
  }

  // 3. LOGIC GỬI TIN NHẮN (TRUNG TÂM TÍCH HỢP AI & ESP32)
  function handleSendMessage() {
    const text = chatInput.value.trim();
    if (!text) return;

    // A. Hiển thị tin nhắn của user lên giao diện
    appendMessage(text, 'user-msg');
    chatInput.value = '';

    // B. Hiển thị thông báo AI đang gõ...
    const typingId = appendMessage('AI đang suy nghĩ...', 'bot-msg');

    // =================================================================
    // [KHU VỰC 1]: KẾT NỐI API AI (Gemini, Groq, ChatGPT)
    // =================================================================
    // Ở đây bạn sẽ dùng hàm fetch() để gửi biến 'text' lên Cloud AI.
    // Prompt mẫu truyền cho AI: "Dựa vào câu: [text], người dùng muốn tăng hay giảm nhiệt độ? Trả về mã JSON: { action: 'set_temp', value: 24 }"
    
    /* Gợi ý khung code TƯƠNG LAI:
    fetch('https://api.openai.com/v1/chat/completions', { ... })
      .then(res => res.json())
      .then(aiResponse => {
         const intent = JSON.parse(aiResponse.choices[0].message.content);
         
         // Xóa dòng "AI đang suy nghĩ..."
         document.getElementById(typingId).remove();
         
         // =================================================================
         // [KHU VỰC 2]: GỬI LỆNH ĐIỀU KHIỂN XUỐNG MẠCH ESP32
         // =================================================================
         if (intent.action === 'set_temp') {
            fetch(`/api/ac/temp?val=${intent.value}`);
            appendMessage(`Đã rõ! Tôi đã chỉnh máy lạnh thành ${intent.value}°C cho bạn.`, 'bot-msg');
         }
      });
    */

    // Code giả lập tạm thời khi chưa gắn API thật:
    setTimeout(() => {
      document.getElementById(typingId).remove(); // Xóa chữ "đang suy nghĩ"
      
      // Nhận diện từ khóa đơn giản (Mock AI)
      if(text.toLowerCase().includes("nóng") || text.toLowerCase().includes("giảm")) {
        appendMessage("Trời nóng quá nhỉ. Tôi đã gửi lệnh giảm nhiệt độ máy lạnh xuống 24°C rồi nhé!", 'bot-msg');
        // Tương lai: fetch('/api/ac/temp?val=24');
      } else {
        appendMessage("Xin lỗi, tôi chưa được kết nối với bộ não AI chính thức. Hiện tại tôi chỉ đang là giao diện ảo.", 'bot-msg');
      }
    }, 1500);
  }

  // Bắt sự kiện bấm nút Send
  sendBtn.addEventListener('click', handleSendMessage);
  
  // Bắt sự kiện bấm phím Enter trong ô input
  chatInput.addEventListener('keypress', function(e) {
    if (e.key === 'Enter') handleSendMessage();
  });

  // Hàm phụ trợ: Tạo bong bóng chat và tự động cuộn xuống đáy
  function appendMessage(text, className) {
    const msgDiv = document.createElement('div');
    msgDiv.className = `chat-msg ${className}`;
    msgDiv.innerText = text;
    
    // Tạo ID ngẫu nhiên để dễ dàng tìm và xóa (dùng cho việc xóa chữ "đang gõ")
    const id = 'msg-' + Date.now();
    msgDiv.id = id;
    
    chatBody.appendChild(msgDiv);
    chatBody.scrollTop = chatBody.scrollHeight; // Cuộn xuống tin nhắn mới nhất
    return id;
  }

});

// ==========================================
// WIFI
// ==========================================
window.openWifiModal = function(event) {
    if(event) event.preventDefault();
    document.getElementById('wifi-modal').classList.add('active');
}

window.closeWifiModal = function() {
    document.getElementById('wifi-modal').classList.remove('active');
    document.getElementById('wifi-status-msg').style.display = 'none';
}

window.submitWiFi = function() {
    const ssid = document.getElementById('ssid-input').value.trim();
    const pass = document.getElementById('pass-input').value.trim();
    const statusMsg = document.getElementById('wifi-status-msg');
    const btn = document.getElementById('connect-wifi-btn');

    if (!ssid) {
        statusMsg.style.display = 'block';
        statusMsg.innerText = "Vui lòng nhập tên Wi-Fi!";
        return;
    }

    // Đổi giao diện nút thành Loading
    btn.innerText = "CONNECTING...";
    btn.style.opacity = "0.7";
    btn.disabled = true;
    statusMsg.style.display = 'none';

    // Gửi lệnh xuống ESP32
    fetch(`/connect?ssid=${encodeURIComponent(ssid)}&pass=${encodeURIComponent(pass)}`)
        .then(response => {
            statusMsg.style.display = 'block';
            statusMsg.style.color = '#37534a';
            statusMsg.innerText = "Đã gửi cấu hình! Mạch đang khởi động lại...";
            
            // Đóng modal sau 3 giây
            setTimeout(() => {
                closeWifiModal();
                btn.innerText = "CONNECT";
                btn.style.opacity = "1";
                btn.disabled = false;
            }, 3000);
        })
        .catch(error => {
            statusMsg.style.display = 'block';
            statusMsg.style.color = '#d9534f';
            statusMsg.innerText = "Lỗi kết nối đến mạch ESP32.";
            btn.innerText = "CONNECT";
            btn.style.opacity = "1";
            btn.disabled = false;
        });
}