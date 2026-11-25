#include "../include/global.h"
 
namespace
{
  SensorSnapshot sensorSnapshot = {0.0f, 0.0f, 0, false};
  portMUX_TYPE sensorSnapshotMux = portMUX_INITIALIZER_UNLOCKED;
}

SensorSnapshot getSensorSnapshot()
{
  portENTER_CRITICAL(&sensorSnapshotMux);
  const SensorSnapshot snapshot = sensorSnapshot;
  portEXIT_CRITICAL(&sensorSnapshotMux);
  return snapshot;
}

void updateSensorSnapshot(float temperature, float humidity)
{
  portENTER_CRITICAL(&sensorSnapshotMux);
  sensorSnapshot.temperature = temperature;
  sensorSnapshot.humidity = humidity;
  sensorSnapshot.updatedAtMs = millis();
  sensorSnapshot.ready = true;
  portEXIT_CRITICAL(&sensorSnapshotMux);
}
 
String ssid = "Akira";  
String password = "21122006";      
 
String wifi_ssid = "";         
String wifi_password = "";
 
bool isWifiConnected = false;
SemaphoreHandle_t xBinarySemaphoreInternet = NULL;