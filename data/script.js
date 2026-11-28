// ==========================================
// KHỞI TẠO WEBSOCKET (REAL-TIME COMMUNICATION)
// ==========================================
let gateway = `${window.location.protocol === 'https:' ? 'wss' : 'ws'}://${window.location.host}/ws`;
let websocket;
let chart24h = null;
let selectedChartMetric = 'temp';
let latestTemp = null;
let latestHum = null;
let isAcOn = false;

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
                latestTemp = temperature;
                tempElement.innerText = temperature.toFixed(1) + ' °C';
            }
            if (humElement && Number.isFinite(humidity)) {
                latestHum = humidity;
                humElement.innerText = humidity.toFixed(1) + ' %';
            }
        } else if (data.type === 'history_24h') {
            updateHistoryChart(data);
        } else if (data.type === 'ac_status') {
            applyACStatus(data);
        } else if (data.type === 'analysis_24h') {
            const modalAiText = document.getElementById('modal-ai-text');
            if (modalAiText && typeof data.reply === 'string' && data.reply.trim() &&
                (!data.metric || data.metric === selectedChartMetric)) {
                modalAiText.innerText = data.reply;
            }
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
        } else if (data.type === 'command_error') {
            if (typeof data.reply === 'string') appendMessage(data.reply, 'bot-msg');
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

function updateFanCardUI(fanIndex, animate = true) {
    currentFanState = fanIndex;
    const fanIcon = document.getElementById('fan-blade-icon');
    const statusText = document.getElementById('fan-status-text');
    if (fanIcon) fanIcon.className.baseVal = fanClasses[currentFanState];
    if (statusText) {
        const labelChanged = statusText.innerText !== fanStates[currentFanState];
        statusText.innerText = fanStates[currentFanState];
        if (animate && labelChanged) {
            statusText.classList.remove('text-ticker-animate');
            void statusText.offsetWidth;
            statusText.classList.add('text-ticker-animate');
        }
    }
}

function applyACStatus(data) {
    const powerBtn = document.getElementById('power-btn');
    const powerText = document.getElementById('power-text');
    const powerIcon = document.getElementById('power-icon');
    if (typeof data.power === 'boolean') {
        isAcOn = data.power;
        if (powerBtn && powerText && powerIcon) {
            powerBtn.classList.toggle('card-cyan', isAcOn);
            powerBtn.classList.toggle('card-black', !isAcOn);
            powerText.innerText = isAcOn ? 'SYSTEM ON' : 'SYSTEM OFF';
            powerText.style.color = isAcOn ? '#0c5140' : '#ffffff';
            powerIcon.style.stroke = isAcOn ? '#0c5140' : '#ffffff';
        }
    }

    const targetTemp = document.getElementById('target-temp');
    const tempVal = Number(data.temp);
    if (Number.isFinite(tempVal) && tempVal >= 16 && tempVal <= 32) {
        currentTargetTemp = Math.round(tempVal);
        if (targetTemp) targetTemp.innerHTML = `${currentTargetTemp}&deg;`;
    }

    if (typeof data.mode === 'string') {
        const modeLower = data.mode.toLowerCase();
        const modeButtons = document.querySelectorAll('.mode-container .mode-btn');
        modeButtons.forEach((btn) => {
            const onClickAttr = btn.getAttribute('onclick') || '';
            btn.classList.toggle('active', onClickAttr.includes(`'${modeLower}'`));
        });
    }

    const turboOn = Boolean(data.turbo);
    const silenceOn = Boolean(data.silence);
    if (turboOn) {
        updateFanCardUI(3, false);
    } else if (silenceOn) {
        updateFanCardUI(5, false);
    } else if (data.fan !== undefined) {
        const fanStr = String(data.fan).toLowerCase();
        const fanIndex = fanCommands.indexOf(fanStr);
        if (fanIndex >= 0) updateFanCardUI(fanIndex, false);
    }

    const timerHalfHours = Number(data.timer_half_hours);
    if (Number.isInteger(timerHalfHours) && timerHalfHours >= 0 && timerHalfHours <= 16) {
        currentTimer = timerHalfHours / 2;
        renderTimerValue();
    }
}

// ==========================================
// 3. CÁC HÀM GỌI TỪ SỰ KIỆN ONCLICK (HTML)
// ==========================================

// --- C. Logic Điều chỉnh nhiệt độ mục tiêu (Target Temp) ---
let currentTargetTemp = 25;

window.changeTemp = function(delta) {
    const targetTempEl = document.getElementById('target-temp');
    if (!targetTempEl) return;

    let newTemp = currentTargetTemp + delta;
    
    // Điều hòa hỗ trợ nhiệt độ từ 16 đến 32 độ C.
    if (newTemp >= 16 && newTemp <= 32) {
        currentTargetTemp = newTemp;
        targetTempEl.innerHTML = currentTargetTemp + "&deg;";
        
        console.log("Mô phỏng: Chỉnh nhiệt độ thành " + currentTargetTemp + "°C");
        sendCommand('temp', currentTargetTemp);
    }
}

// --- E. Logic Tốc độ quạt & Chế độ Turbo/Silence ---
window.setMode = function(event, mode) {
    const buttons = document.querySelectorAll('.mode-container .mode-btn');
    buttons.forEach(btn => btn.classList.remove('active'));
    
    const clickedBtn = event.currentTarget;
    clickedBtn.classList.add('active');
    
    console.log("Mô phỏng: Đổi chế độ thành " + mode.toUpperCase());
    sendCommand('mode', mode);
}

let currentFanState = 1;
const fanStates = ['LOW', 'MEDIUM', 'HIGH', 'TURBO', 'AUTO', 'SILENCE'];
const fanCommands = ['1', '2', '3', 'turbo', 'auto', 'silence'];
const fanClasses = ['spin-low', 'spin-med', 'spin-high', 'spin-high', 'spin-high', 'spin-low'];

window.toggleFanSpeed = function() {
    const nextState = (currentFanState + 1) % fanStates.length;
    updateFanCardUI(nextState);

    const fanCmd = fanCommands[currentFanState];

    console.log("Mô phỏng: Đổi Tốc độ quạt thành " + fanStates[currentFanState]);
    sendCommand('fan', fanCmd);
}

// --- F. Logic Hẹn giờ (Sleep Timer) ---
let currentTimer = 0; // 0 nghĩa là OFF, tăng giảm mỗi bước 0.5 giờ (30 phút)

function renderTimerValue() {
    const timerEl = document.getElementById('timer-val');
    if (!timerEl) return;
    if (currentTimer === 0) {
        timerEl.innerText = 'OFF';
    } else {
        const displayValue = Number.isInteger(currentTimer)
            ? String(currentTimer)
            : currentTimer.toFixed(1);
        timerEl.innerHTML = displayValue + "<span class='timer-unit'>H</span>";
    }
}

window.changeTimer = function(delta) {
    const newTimer = Math.round((currentTimer + delta) * 2) / 2;
    if (newTimer >= 0 && newTimer <= 8) {
        currentTimer = newTimer;
        renderTimerValue();
        console.log("Cài sleep timer sau " + currentTimer + " giờ");
        sendCommand('timer', currentTimer);
    }
}

// ==========================================
// CHART
// ==========================================
function buildLocalInsightText(type) {
    if (type === 'temp') {
        if (!Number.isFinite(latestTemp)) {
            return 'Đang chờ dữ liệu nhiệt độ từ cảm biến DHT20...';
        }
        if (latestTemp >= 30) {
            return `Nhiệt độ phòng hiện tại là ${latestTemp.toFixed(1)}°C (khá nóng). Khuyến nghị bật điều hòa chế độ COOL 25-26°C để ổn định nhiệt độ.`;
        }
        if (latestTemp <= 22) {
            return `Nhiệt độ phòng hiện tại là ${latestTemp.toFixed(1)}°C (mát/lạnh). Bạn có thể tăng nhiệt độ cài đặt hoặc chuyển sang chế độ AUTO để tiết kiệm điện.`;
        }
        return `Nhiệt độ phòng hiện tại là ${latestTemp.toFixed(1)}°C, đang ở mức dễ chịu và ổn định.`;
    }

    if (!Number.isFinite(latestHum)) {
        return 'Đang chờ dữ liệu độ ẩm từ cảm biến DHT20...';
    }
    if (latestHum > 75) {
        return `Độ ẩm phòng đang ở mức ${latestHum.toFixed(1)}% (cao). Gợi ý bật chế độ DRY (hút ẩm) để hạn chế ẩm mốc và bảo vệ hô hấp.`;
    }
    if (latestHum < 40) {
        return `Độ ẩm phòng đang ở mức ${latestHum.toFixed(1)}% (khô). Nên giữ nhiệt độ điều hòa ở mức vừa phải (26-27°C) để tránh khô da.`;
    }
    return `Độ ẩm phòng đang ở mức ${latestHum.toFixed(1)}%, nằm trong khoảng thoải mái (40-70%).`;
}

window.openModal = function(event, type) {
    event.preventDefault(); 
    
    const modalTitle = document.getElementById('modal-title');
    const modalAiText = document.getElementById('modal-ai-text');
    
    if (type === 'temp') {
        modalTitle.innerText = "Temperature Stats";
        selectedChartMetric = 'temp';
    } else if (type === 'hum') {
        modalTitle.innerText = "Humidity Stats";
        selectedChartMetric = 'hum';
    }

    modalAiText.innerText = buildLocalInsightText(type);
    if (websocket && websocket.readyState === WebSocket.OPEN) {
        sendCommand('analyze_24h', selectedChartMetric);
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