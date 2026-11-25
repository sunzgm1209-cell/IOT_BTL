#ifndef TINYML_H
#define TINYML_H

#include <Arduino.h>
#include <TensorFlowLite_ESP32.h>
#include "tensorflow/lite/micro/all_ops_resolver.h"
#include "tensorflow/lite/micro/micro_error_reporter.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/schema/schema_generated.h"

#include "tinyml_model.h" // Nạp trọng số dht_anomaly_model_tflite từ thư mục include/

// Biến toàn cục lưu kết quả suy luận TinyML để WebServer và CoreIOT dùng chung
extern float glob_anomaly_score;
extern bool glob_is_anomaly;

void setupTinyML();
void tiny_ml_task(void *pvParameters);

#endif // TINYML_H