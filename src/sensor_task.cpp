#include <Arduino.h>
#include <Wire.h>
#include <cmath>

#include "global.h"
#include "mainserver.h"
#include "sensor_task.h"

namespace
{
constexpr uint8_t kDht20Address = 0x38;

void initializeDht20()
{
  Wire.beginTransmission(kDht20Address);
  Wire.write(0x71);
  if (Wire.endTransmission() != 0)
  {
    Serial.println("[I2C] Khong the doc trang thai DHT20.");
    return;
  }

  vTaskDelay(pdMS_TO_TICKS(10));
  if (Wire.requestFrom(static_cast<uint16_t>(kDht20Address), static_cast<uint8_t>(1)) != 1)
  {
    Serial.println("[I2C] DHT20 khong phan hoi khi khoi tao.");
    return;
  }

  const uint8_t status = Wire.read();
  if ((status & 0x18) != 0x18)
  {
    const uint8_t commands[][3] = {
        {0x1B, 0x05, 0x00},
        {0x1C, 0x00, 0x00},
        {0x1E, 0x08, 0x00}};

    for (const auto &command : commands)
    {
      Wire.beginTransmission(kDht20Address);
      Wire.write(command, sizeof(command));
      if (Wire.endTransmission() != 0)
      {
        Serial.println("[I2C] Loi cau hinh DHT20.");
        return;
      }
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

bool readDht20(float &temperature, float &humidity)
{
  Wire.beginTransmission(kDht20Address);
  Wire.write(0xAC);
  Wire.write(0x33);
  Wire.write(0x00);
  if (Wire.endTransmission() != 0)
  {
    Serial.println("[I2C] Khong gui duoc lenh do DHT20.");
    return false;
  }

  vTaskDelay(pdMS_TO_TICKS(100));
  if (Wire.requestFrom(static_cast<uint16_t>(kDht20Address), static_cast<uint8_t>(7)) != 7)
  {
    Serial.println("[I2C] Khong doc du 7 byte tu DHT20.");
    return false;
  }

  uint8_t data[7];
  for (uint8_t &byte : data)
  {
    byte = Wire.read();
  }

  if ((data[0] & 0x80) != 0)
  {
    Serial.println("[I2C] DHT20 van dang do (busy).");
    return false;
  }

  const uint32_t rawHumidity =
      (static_cast<uint32_t>(data[1]) << 12) |
      (static_cast<uint32_t>(data[2]) << 4) |
      (data[3] >> 4);
  const uint32_t rawTemperature =
      (static_cast<uint32_t>(data[3] & 0x0F) << 16) |
      (static_cast<uint32_t>(data[4]) << 8) |
      data[5];

  humidity = (static_cast<float>(rawHumidity) / 1048576.0f) * 100.0f;
  temperature = (static_cast<float>(rawTemperature) / 1048576.0f) * 200.0f - 50.0f;
  if (!std::isfinite(temperature) || !std::isfinite(humidity) ||
      temperature < -40.0f || temperature > 80.0f ||
      humidity < 0.0f || humidity > 100.0f)
  {
    Serial.println("[I2C] Gia tri DHT20 nam ngoai gioi han hop le.");
    return false;
  }

  return true;
}
} // namespace

void sensor_task(void *pvParameters)
{
  (void)pvParameters;
  vTaskDelay(pdMS_TO_TICKS(500));
  initializeDht20();

  while (true)
  {
    float temperature;
    float humidity;
    if (readDht20(temperature, humidity))
    {
      updateSensorSnapshot(temperature, humidity);
      Serial.printf("DATA:%.1f,%.1f\n", temperature, humidity);
      notifySensorData();
    }

    vTaskDelay(pdMS_TO_TICKS(3000));
  }
}
