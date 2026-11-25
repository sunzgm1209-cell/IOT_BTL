// ==========================================
// KHỞI TẠO WEBSOCKET (REAL-TIME COMMUNICATION)
// ==========================================
let gateway = `${window.location.protocol === 'https:' ? 'wss' : 'ws'}://${window.location.host}/ws`;
let websocket;
let chart24h = null;
let selectedChartMetric = 'temp';

function createHistoryLabels(count) {
    return Array.from({ length: count }, (_, index) => {
        const minutesAgo = (count - index - 1) * 15;
        if (minutesAgo === 0) return 'Now';

        const hours = Math.floor(minutesAgo / 60);
        const minutes = minutesAgo % 60;
        return `-${hours}h${String(minutes).padStart(2, '0')}`;
    });
}

function initializeHistoryChart() {
    const canvas = document.getElementById('chart24h');
    const status = document.getElementById('modal-chart-status');
    if (!canvas || !status) return;

    if (typeof window.Chart !== 'function') {
        status.innerText = 'Không tải được thư viện biểu đồ. Hãy kiểm tra kết nối Internet.';
        console.error('Chart.js is unavailable; the history chart was not initialized.');
        return;
    }

    chart24h = new Chart(canvas, {
        type: 'line',
        data: {
            labels: [],
            datasets: [
                {
                    label: 'Nhiệt độ (°C)',
                    borderColor: '#ff4757',
                    backgroundColor: 'rgba(255, 71, 87, 0.1)',
                    data: [],
                    fill: false,
                    pointRadius: 0,
                    borderWidth: 2,
                    yAxisID: 'yTemp'
                },
                {
                    label: 'Độ ẩm (%)',
                    borderColor: '#1e90ff',
                    backgroundColor: 'rgba(30, 144, 255, 0.1)',
                    data: [],
                    fill: false,
                    pointRadius: 0,
                    borderWidth: 2,
                    yAxisID: 'yHum'
                }
            ]
        },
        options: {
            responsive: true,
            maintainAspectRatio: false,
            animation: false,
            interaction: { intersect: false, mode: 'index' },
            scales: {
                yTemp: {
                    type: 'linear',
                    position: 'left',
                    title: { display: true, text: 'Nhiệt độ (°C)' }
                },
                yHum: {
                    type: 'linear',
                    position: 'right',
                    title: { display: true, text: 'Độ ẩm (%)' },
                    min: 0,
                    max: 100,
                    grid: { drawOnChartArea: false }
                }
            }
        }
    });

    updateChartMetricVisibility();
}

function updateChartMetricVisibility() {
    if (!chart24h) return;
    chart24h.data.datasets[0].hidden = selectedChartMetric !== 'temp';
    chart24h.data.datasets[1].hidden = selectedChartMetric !== 'hum';
    chart24h.update('none');
}

function updateHistoryChart(data) {
    const status = document.getElementById('modal-chart-status');
    if (!Array.isArray(data.temp) || !Array.isArray(data.hum) || data.temp.length !== data.hum.length) {
        console.error('Invalid history_24h message: expected equally sized temp and hum arrays.');
        return;
    }

    if (data.temp.length > 96 ||
        !data.temp.every(Number.isFinite) ||
        !data.hum.every(Number.isFinite)) {
        console.error('Invalid history_24h message: values must be finite numbers and contain at most 96 samples.');
        return;
    }

    if (status && chart24h) {
        status.innerText = data.temp.length ? '' : 'Chưa có dữ liệu lịch sử.';
        status.hidden = data.temp.length > 0;
    }
    if (!chart24h) return;

    chart24h.data.labels = createHistoryLabels(data.temp.length);
    chart24h.data.datasets[0].data = data.temp;
    chart24h.data.datasets[1].data = data.hum;
    chart24h.update('none');
}

document.addEventListener('DOMContentLoaded', initializeHistoryChart);

function initWebSocket() {
    websocket = new WebSocket(gateway);
    
    websocket.onopen = () => console.log('WebSocket: Đã kết nối thành công với ESP32');
    
    websocket.onclose = () => {
        console.log('WebSocket: Mất kết nối, đang thử kết nối lại...');
        setTimeout(initWebSocket, 2000);
    };
    
    // LẮNG NGHE DỮ LIỆU TỪ MẠCH ĐẨY LÊN
    websocket.onmessage = (event) => {
        let data;
        try {
            data = JSON.parse(event.data);
        } catch (error) {
            console.error('Received invalid WebSocket JSON:', error);
            return;
        }
        if (!data || typeof data !== 'object') {
            console.error('Received an invalid WebSocket message payload.');
            return;
        }

        if (data.type === 'sensor') {
            const tempElement = document.getElementById('temp-value');
            const humElement = document.getElementById('hum-value');
            const temperature = Number(data.temp);
            const humidity = Number(data.hum);

            if (tempElement && Number.isFinite(temperature)) {
                tempElement.innerText = temperature.toFixed(1) + ' °C';
            }
            if (humElement && Number.isFinite(humidity)) {
                humElement.innerText = humidity.toFixed(1) + ' %';
            }
        } else if (data.type === 'history_24h') {
            updateHistoryChart(data);
        } else if (data.type === 'tinyml_status') {
            const status = document.getElementById('tinyml-status');
            const score = document.getElementById('tinyml-score');
            const probability = Number(data.score);

            if (typeof data.anomaly !== 'boolean' || !Number.isFinite(probability)) {
                console.error('Invalid tinyml_status message.');
                return;
            }

            if (status) {
                status.innerText = data.anomaly
                    ? 'CẢNH BÁO: phát hiện điều kiện bất thường'
                    : 'Bình thường';
            }
            if (score) score.innerText = `Điểm bất thường: ${(probability * 100).toFixed(1)}%`;

            const panel = document.querySelector('.tinyml-panel');
            if (panel) {
                panel.classList.toggle('is-anomaly', data.anomaly);
                panel.classList.add('has-result');
            }
        } else if (data.type === 'ai_reply') {
            const typingMsg = document.getElementById(data.msgId);
            if (typingMsg) typingMsg.remove();

            if (typeof data.reply === 'string') appendMessage(data.reply, 'bot-msg');

            if (data.action === 'temp') {
                const targetTemp = document.getElementById('target-temp');
                if (targetTemp) targetTemp.innerHTML = data.val + "&deg;";
                currentTargetTemp = parseInt(data.val, 10);
            }
        }
    };
}

// Bật WebSocket ngay khi trang web tải xong
window.addEventListener('load', initWebSocket);

// HÀM GÓI GỌN LỆNH GỬI XUỐNG ESP32 QUA JSON
function sendCommand(action, value) {
    if (websocket && websocket.readyState === WebSocket.OPEN) {
        let payload = {
            action: action,
            val: value.toString()
        };
        websocket.send(JSON.stringify(payload));
    } else {
        console.log("Lỗi: WebSocket chưa sẵn sàng!");
    }
}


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
    
    // --- Logic Nút Nguồn (Power) ---
    const powerBtn = document.getElementById('power-btn');
    const powerText = document.getElementById('power-text');
    const powerIcon = document.getElementById('power-icon');
    let isAcOn = false;

    if(powerBtn) {
        powerBtn.addEventListener('click', () => {
            isAcOn = !isAcOn; 
            
            if(isAcOn) {
                // Đổi UI sang BẬT
                powerBtn.classList.remove('card-black');
                powerBtn.classList.add('card-cyan'); 
                powerText.innerText = 'SYSTEM ON';
                powerText.style.color = '#0c5140'; 
                powerIcon.style.stroke = '#0c5140'; 
                
                console.log("Mô phỏng: BẬT Máy lạnh");
                sendCommand('power', 'on');
                
            } else {
                // Đổi UI sang TẮT
                powerBtn.classList.remove('card-cyan');
                powerBtn.classList.add('card-black'); 
                powerText.innerText = 'SYSTEM OFF';
                powerText.style.color = '#ffffff'; 
                powerIcon.style.stroke = '#ffffff'; 
                
                console.log("Mô phỏng: TẮT Máy lạnh");
                sendCommand('power', 'off');
            }
        });
    }
});

// ==========================================
// 3. CÁC HÀM GỌI TỪ SỰ KIỆN ONCLICK (HTML)
// ==========================================

// --- C. Logic Điều chỉnh nhiệt độ mục tiêu (Target Temp) ---
let currentTargetTemp = 25; 

window.changeTemp = function(delta) {
    const targetTempEl = document.getElementById('target-temp');
    if (!targetTempEl) return;

    let newTemp = currentTargetTemp + delta;
    
    // Giới hạn nhiệt độ từ 16 đến 30 độ C
    if (newTemp >= 16 && newTemp <= 30) {
        currentTargetTemp = newTemp;
        targetTempEl.innerHTML = currentTargetTemp + "&deg;";
        
        console.log("Mô phỏng: Chỉnh nhiệt độ thành " + currentTargetTemp + "°C");
        sendCommand('temp', currentTargetTemp);
    }
}

// --- D. Logic Chọn Chế độ hoạt động (Mode) ---
window.setMode = function(event, mode) {
    const buttons = document.querySelectorAll('.mode-btn');
    buttons.forEach(btn => btn.classList.remove('active'));
    
    const clickedBtn = event.currentTarget;
    clickedBtn.classList.add('active');
    
    console.log("Mô phỏng: Đổi chế độ thành " + mode.toUpperCase());
    sendCommand('mode', mode);
}

// --- E. Logic Tốc độ quạt (Interactive Fan Card) ---
let currentFanState = 1; // 0: OFF, 1: LOW, 2: MED, 3: HIGH
const fanStates = ['OFF', 'LOW', 'MED', 'HIGH'];
const fanClasses = ['spin-off', 'spin-low', 'spin-med', 'spin-high'];

window.toggleFanSpeed = function() {
    currentFanState = (currentFanState + 1) % 4;
    
    const newText = fanStates[currentFanState];
    const newClass = fanClasses[currentFanState];

    // Cập nhật tốc độ xoay của SVG
    const fanIcon = document.getElementById('fan-blade-icon');
    fanIcon.className.baseVal = newClass; 

    // Cập nhật chữ và ép chạy lại hiệu ứng Ticker
    const statusText = document.getElementById('fan-status-text');
    statusText.innerText = newText;
    
    statusText.classList.remove('text-ticker-animate');
    void statusText.offsetWidth; 
    statusText.classList.add('text-ticker-animate');

    console.log("Mô phỏng: Đổi Tốc độ quạt thành " + newText);
    sendCommand('fan', newText.toLowerCase());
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
        
        if (currentTimer === 0) {
            timerEl.innerText = "OFF";
        } else {
            timerEl.innerHTML = currentTimer + "<span class='timer-unit'>H</span>";
        }
        
        console.log("Mô phỏng: Cài hẹn giờ tắt máy lạnh sau " + currentTimer + " giờ");
        sendCommand('timer', currentTimer);
    }
}

// ==========================================
// CHART
// ==========================================
window.openModal = function(event, type) {
    event.preventDefault(); 
    
    const modalTitle = document.getElementById('modal-title');
    const modalAiText = document.getElementById('modal-ai-text');
    
    if (type === 'temp') {
        modalTitle.innerText = "Temperature Stats";
        selectedChartMetric = 'temp';
        modalAiText.innerText = "Nhiệt độ hiện tại (25°C) rất lý tưởng. Xu hướng hôm nay ổn định. Mức nhiệt này giúp tiết kiệm 15% điện năng so với mức 22°C hôm qua.";
        
    } else if (type === 'hum') {
        modalTitle.innerText = "Humidity Stats";
        selectedChartMetric = 'hum';
        modalAiText.innerText = "Độ ẩm phòng đang ở mức 65%, hơi cao so với mức tiêu chuẩn (40-60%). AI gợi ý bạn nên bật chế độ 'DRY' (Hút ẩm) trên máy lạnh khoảng 30 phút để tránh ẩm mốc và bảo vệ sức khỏe hô hấp.";
    }
    
    document.getElementById('chart-modal').classList.add('active');
    updateChartMetricVisibility();
    requestAnimationFrame(() => {
        if (chart24h) chart24h.resize();
    });
}

window.closeModal = function() {
    document.getElementById('chart-modal').classList.remove('active');
}

// ==========================================
// CHATBOX
// ==========================================
document.addEventListener("DOMContentLoaded", function() {
  const chatbox = document.getElementById('ai-chatbox');
  const closeBtn = document.getElementById('close-chat');
  const openChatBtn = document.getElementById('open-ai-chat'); 

  const chatBody = document.getElementById('chatbox-body');
  const chatInput = document.getElementById('chat-input');
  const sendBtn = document.getElementById('send-chat-btn');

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

  function handleSendMessage() {
    const text = chatInput.value.trim();
    if (!text) return;

    appendMessage(text, 'user-msg');
    chatInput.value = '';

    const typingId = appendMessage('AI đang suy nghĩ...', 'bot-msg');

    // Gửi nguyên câu tiếng Việt của user xuống ESP32 qua WebSocket
    if (websocket && websocket.readyState === WebSocket.OPEN) {
        let payload = {
            action: "chat",
            val: text,
            msgId: typingId // Gửi kèm ID để lát ESP32 trả về biết đường xóa chữ "đang phân tích"
        };
        websocket.send(JSON.stringify(payload));
    } else {
        document.getElementById(typingId).remove();
        appendMessage("Lỗi: Mất kết nối tới máy lạnh!", 'bot-msg');
    }
  }

  sendBtn.addEventListener('click', handleSendMessage);
  
  chatInput.addEventListener('keypress', function(e) {
    if (e.key === 'Enter') handleSendMessage();
  });

});

function appendMessage(text, className) {
    const chatBody = document.getElementById('chatbox-body');
    if (!chatBody) return null;
    
    const msgDiv = document.createElement('div');
    msgDiv.className = `chat-msg ${className}`;
    msgDiv.innerText = text;
    
    const id = 'msg-' + Date.now() + '-' + Math.floor(Math.random() * 10000);
    msgDiv.id = id;
    
    chatBody.appendChild(msgDiv);
    chatBody.scrollTop = chatBody.scrollHeight; 
    return id;
  }

// ==========================================
// WIFI (Vẫn dùng HTTP GET vì nó là luồng riêng biệt)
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

    btn.innerText = "CONNECTING...";
    btn.style.opacity = "0.7";
    btn.disabled = true;
    statusMsg.style.display = 'none';

    fetch(`/connect?ssid=${encodeURIComponent(ssid)}&pass=${encodeURIComponent(pass)}`)
        .then(response => {
            statusMsg.style.display = 'block';
            statusMsg.style.color = '#37534a';
            statusMsg.innerText = "Đã gửi cấu hình! Mạch đang khởi động lại...";
            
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