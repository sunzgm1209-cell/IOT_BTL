#include <Arduino.h>
#include <IRrecv.h>
#include <IRutils.h>

namespace
{
constexpr uint16_t kIrReceiverPin = 5;
constexpr uint16_t kCaptureBufferSize = 1024;
constexpr uint8_t kTimeoutMs = 50;

IRrecv irrecv(kIrReceiverPin, kCaptureBufferSize, kTimeoutMs, true);
decode_results results;
}

void setup()
{
  Serial.begin(115200);
  delay(1000);

  irrecv.enableIRIn();
  Serial.println();
  Serial.println("IR receiver ready. Point the remote at the receiver and press a button.");
  Serial.printf("Receiver GPIO: %u\n", kIrReceiverPin);
}

void loop()
{
  if (!irrecv.decode(&results))
  {
    delay(1);
    return;
  }

  Serial.println();
  Serial.println("========== IR CAPTURE ==========");
  Serial.println(resultToHumanReadableBasic(&results));

  if (results.overflow)
  {
    Serial.println("Capture buffer overflow: move closer or increase kCaptureBufferSize.");
  }
  else
  {
    Serial.println(resultToSourceCode(&results));
  }

  Serial.println("================================");
  irrecv.resume();
}
