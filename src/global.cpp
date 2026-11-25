#include "../include/global.h"
 
float glob_temperature = 0;
float glob_humidity = 0;
volatile bool sensorDataReady = false;
 
String ssid = "Akira";  
String password = "21122006";      
 
String wifi_ssid = "";         
String wifi_password = "";
 
bool isWifiConnected = false;
SemaphoreHandle_t xBinarySemaphoreInternet = NULL;