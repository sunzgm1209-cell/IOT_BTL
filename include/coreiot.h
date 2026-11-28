#ifndef COREIOT_H
#define COREIOT_H

#include <Arduino.h>

struct ACStateSnapshot {
  bool power;
  int temp;
  int fan;
  bool turbo;
  bool silence;
  char mode[12];
  bool autoTinyml;
  int timerHalfHours;
};

// Tham chiếu dữ liệu suy luận từ TinyML
extern float glob_anomaly_score;
extern bool glob_is_anomaly;

ACStateSnapshot getACStateSnapshot();
void setACOperationalState(const ACStateSnapshot &snapshot);
void setAutoTinymlState(bool enabled);

void coreiot_task(void *pvParameters);

#endif // COREIOT_H