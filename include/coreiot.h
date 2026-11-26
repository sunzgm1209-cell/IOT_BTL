#ifndef COREIOT_H
#define COREIOT_H

#include <Arduino.h>

// Tham chiếu dữ liệu suy luận từ TinyML
extern float glob_anomaly_score;
extern bool glob_is_anomaly;

// Trạng thái điều khiển đồng bộ giữa CoreIOT, Web Local và IR AC
extern bool glob_ac_state;
extern int glob_ac_temp;
extern bool glob_auto_tinyml;

void coreiot_task(void *pvParameters);

#endif // COREIOT_H