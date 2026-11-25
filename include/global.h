#ifndef __GLOBAL_H__
#define __GLOBAL_H__
#include <Arduino.h>
#include <cstring>

struct SensorSnapshot {
  float temperature;
  float humidity;
  unsigned long updatedAtMs;
  bool ready;
};

constexpr unsigned long SENSOR_STALE_TIMEOUT_MS = 10000UL;

SensorSnapshot getSensorSnapshot();
void updateSensorSnapshot(float temperature, float humidity);
 
extern String ssid;
extern String password;
 
extern String wifi_ssid;
extern String wifi_password;
 
extern bool isWifiConnected;
extern SemaphoreHandle_t xBinarySemaphoreInternet;
#endif