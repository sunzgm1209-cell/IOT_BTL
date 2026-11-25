#ifndef __GLOBAL_H__
#define __GLOBAL_H__
#include <Arduino.h>
#include <cstring>

extern float glob_temperature;
extern float glob_humidity;
extern volatile bool sensorDataReady;
 
extern String ssid;
extern String password;
 
extern String wifi_ssid;
extern String wifi_password;
 
extern bool isWifiConnected;
extern SemaphoreHandle_t xBinarySemaphoreInternet;
#endif