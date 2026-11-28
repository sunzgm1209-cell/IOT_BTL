#include <Arduino.h>
#include <IRac.h>
#include <IRrecv.h>
#include <IRutils.h>
#include <ir_Electra.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <cstdlib>
#include <esp_gap_ble_api.h>
#include <vector>

namespace
{
constexpr uint16_t kIrLedPin = 4;
constexpr uint16_t kIrReceiverPin = 5;
constexpr uint16_t kCaptureBufferSize = 1024;
constexpr uint8_t kReceiverTimeoutMs = 50;
constexpr uint32_t kToggleIntervalMs = 10000;
constexpr uint8_t kElectraStateLength = 13;
constexpr char kBleServiceUuid[] = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr char kBleRxUuid[] = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr char kBleTxUuid[] = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr size_t kBlePacketSize = 20;

enum class Candidate : uint8_t
{
  None,
  Gree,
  Electra,
  CapturedElectra
};

IRac ac(kIrLedPin);
IRElectraAc capturedElectra(kIrLedPin);
IRrecv irrecv(kIrReceiverPin, kCaptureBufferSize, kReceiverTimeoutMs, true);
decode_results receivedResults;
BLEServer *bleServer = nullptr;
BLECharacteristic *bleTxCharacteristic = nullptr;
BLE2902 *bleTxConfiguration = nullptr;
QueueHandle_t bleCommandQueue = nullptr;
volatile bool bleConnected = false;
bool previousBleConnectionState = false;
const uint8_t kCapturedPowerOff[kElectraStateLength] = {
    0xCA, 0xF1, 0xE0, 0x00, 0x01, 0x00, 0x01,
    0x00, 0x80, 0x00, 0x00, 0x45, 0x62};
const uint8_t kCapturedPowerOn[kElectraStateLength] = {
    0xCA, 0xF1, 0xE0, 0x00, 0x01, 0x00, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x45, 0x82};
const uint8_t kCapturedFan1[kElectraStateLength] = {
    0xCA, 0xF3, 0xE0, 0x00, 0x03, 0x00, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x44, 0x85};
const uint8_t kCapturedFan2[kElectraStateLength] = {
    0xCA, 0xF3, 0xE0, 0x00, 0x01, 0x00, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x44, 0x83};
const uint8_t kCapturedFan3[kElectraStateLength] = {
    0xCA, 0xF3, 0xE0, 0x00, 0x05, 0x00, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x44, 0x87};
const uint8_t kCapturedTurbo[kElectraStateLength] = {
    0xCA, 0xF3, 0xE0, 0x00, 0x05, 0x40, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x44, 0xC7};
const uint8_t kCapturedFanAuto[kElectraStateLength] = {
    0xCA, 0xF3, 0xE0, 0x00, 0x07, 0x00, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x44, 0x89};
const uint8_t kCapturedSilence[kElectraStateLength] = {
    0xCA, 0xF3, 0xE0, 0x00, 0x03, 0x80, 0x01,
    0x00, 0x80, 0x20, 0x00, 0x44, 0x05};
Candidate candidate = Candidate::None;
bool nextPowerOn = true;
uint32_t nextSendAt = 0;
char commandLine[24];
size_t commandLineLength = 0;

class BleServerCallbacks : public BLEServerCallbacks
{
  void onConnect(BLEServer *) override
  {
    bleConnected = true;
  }

  void onDisconnect(BLEServer *) override
  {
    bleConnected = false;
  }
};

class BleRxCallbacks : public BLECharacteristicCallbacks
{
  void onWrite(BLECharacteristic *characteristic) override
  {
    const std::string value = characteristic->getValue();
    for (size_t i = 0; i < value.length(); i++)
    {
      const char input = value[i];
      if (bleCommandQueue != nullptr &&
          xQueueSend(bleCommandQueue, &input, 0) != pdTRUE)
      {
        break;
      }
    }
  }
};

void logWrite(const char *text, const size_t length)
{
  Serial.write(reinterpret_cast<const uint8_t *>(text), length);
  if (!bleConnected || bleTxCharacteristic == nullptr ||
      bleTxConfiguration == nullptr || !bleTxConfiguration->getNotifications())
  {
    return;
  }

  size_t offset = 0;
  while (offset < length && bleConnected)
  {
    const size_t chunkLength = min(kBlePacketSize, length - offset);
    bleTxCharacteristic->setValue(
        reinterpret_cast<uint8_t *>(const_cast<char *>(text + offset)),
        chunkLength);
    bleTxCharacteristic->notify();
    offset += chunkLength;
    delay(2);
  }
}

void logPrint(const char *text)
{
  logWrite(text, strlen(text));
}

void logPrint(const String &text)
{
  logWrite(text.c_str(), text.length());
}

void logPrintln(const char *text = "")
{
  logPrint(text);
  logPrint("\r\n");
}

void logPrintf(const char *format, ...)
{
  char buffer[192];
  va_list args;
  va_start(args, format);
  const int length = vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  if (length > 0)
  {
    logWrite(buffer, min(static_cast<size_t>(length), sizeof(buffer) - 1));
  }
}

void setupBleUart()
{
  bleCommandQueue = xQueueCreate(128, sizeof(char));
  if (bleCommandQueue == nullptr)
  {
    Serial.println("ERROR: Could not create BLE command queue.");
    return;
  }

  BLEDevice::init("AC-IR-Test");
  const int bondCount = esp_ble_get_bond_device_num();
  if (bondCount < 0)
  {
    Serial.println("ERROR: Could not read stored BLE bonds.");
  }
  else if (bondCount > 0)
  {
    std::vector<esp_ble_bond_dev_t> bonds(static_cast<size_t>(bondCount));
    int listedBonds = bondCount;
    const esp_err_t listResult =
        esp_ble_get_bond_device_list(&listedBonds, bonds.data());
    if (listResult != ESP_OK)
    {
      Serial.printf("ERROR: Could not list BLE bonds: %s\n",
                    esp_err_to_name(listResult));
    }
    else
    {
      for (int i = 0; i < listedBonds; i++)
      {
        const esp_err_t removeResult =
            esp_ble_remove_bond_device(bonds[i].bd_addr);
        if (removeResult != ESP_OK)
        {
          Serial.printf("ERROR: Could not remove BLE bond %d: %s\n",
                        i, esp_err_to_name(removeResult));
        }
      }
      Serial.printf("[BLE] Cleared %d stored bond(s).\n", listedBonds);
    }
  }

  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new BleServerCallbacks());

  BLEService *service = bleServer->createService(kBleServiceUuid);
  bleTxCharacteristic = service->createCharacteristic(
      kBleTxUuid, BLECharacteristic::PROPERTY_NOTIFY);
  bleTxConfiguration = new BLE2902();
  bleTxCharacteristic->addDescriptor(bleTxConfiguration);

  BLECharacteristic *rxCharacteristic = service->createCharacteristic(
      kBleRxUuid,
      BLECharacteristic::PROPERTY_WRITE |
          BLECharacteristic::PROPERTY_WRITE_NR);
  rxCharacteristic->setCallbacks(new BleRxCallbacks());

  service->start();
  BLEAdvertising *advertising = bleServer->getAdvertising();
  advertising->addServiceUUID(kBleServiceUuid);
  advertising->setScanResponse(true);
  advertising->start();
}

void selectCandidate(const Candidate selected)
{
  candidate = selected;
  nextPowerOn = true;
  nextSendAt = millis();

  if (selected == Candidate::CapturedElectra)
  {
    logPrintf("Selected captured ELECTRA_AC ON/OFF states. Sending every %lu seconds.\r\n",
              kToggleIntervalMs / 1000);
    return;
  }

  ac.next.protocol = selected == Candidate::Gree
                         ? decode_type_t::GREE
                         : decode_type_t::ELECTRA_AC;
  ac.next.model = 1;
  ac.next.degrees = 25;
  ac.next.celsius = true;
  ac.next.mode = stdAc::opmode_t::kCool;
  ac.next.fanspeed = stdAc::fanspeed_t::kAuto;

  const char *name = selected == Candidate::Gree ? "GREE candidate"
                                                  : "ELECTRA_AC generated state";
  logPrintf("Selected %s. Sending ON/OFF alternately every %lu seconds.\r\n",
            name, kToggleIntervalMs / 1000);
}

void sendCapturedState(const uint8_t state[kElectraStateLength],
                       const char *label)
{
  candidate = Candidate::None;
  if (!IRElectraAc::validChecksum(state))
  {
    logPrintf("ERROR: %s captured state checksum is invalid.\r\n", label);
    return;
  }

  capturedElectra.setRaw(state);
  capturedElectra.send();
  logPrintf("[%s] Sent captured ELECTRA_AC state on GPIO %u.\r\n",
            label, kIrLedPin);
}

void sendCapturedTemperature(const uint8_t degrees)
{
  if (degrees < 16 || degrees > 32)
  {
    logPrintf("Invalid temperature %u. Valid range is 16-32 C.\r\n", degrees);
    return;
  }

  uint8_t state[kElectraStateLength] = {
      0xCA, static_cast<uint8_t>(0xD8 + degrees), 0xE0, 0x00, 0x01,
      0x00, 0x01, 0x00, 0x80, 0x20, 0x00,
      static_cast<uint8_t>(degrees == 16 ? 0x41 : 0x40), 0x00};
  state[kElectraStateLength - 1] = IRElectraAc::calcChecksum(state);

  char label[16];
  snprintf(label, sizeof(label), "TEMP %u C", degrees);
  sendCapturedState(state, label);
}

void processCommand(const char command)
{
  if (command == 'g' || command == 'G')
  {
    selectCandidate(Candidate::Gree);
  }
  else if (command == 'e' || command == 'E')
  {
    selectCandidate(Candidate::Electra);
  }
  else if (command == 'r' || command == 'R')
  {
    selectCandidate(Candidate::CapturedElectra);
  }
  else if (command == 's' || command == 'S')
  {
    candidate = Candidate::None;
    logPrintln("Stopped sending IR.");
  }
  else
  {
    switch (command)
    {
      case 'o':
      case 'O':
        sendCapturedState(kCapturedPowerOff, "POWER OFF");
        break;
      case 'p':
      case 'P':
        sendCapturedState(kCapturedPowerOn, "POWER ON");
        break;
      case '1':
        sendCapturedState(kCapturedFan1, "FAN 1");
        break;
      case '2':
        sendCapturedState(kCapturedFan2, "FAN 2");
        break;
      case '3':
        sendCapturedState(kCapturedFan3, "FAN 3");
        break;
      case 't':
      case 'T':
        sendCapturedState(kCapturedTurbo, "FAN TURBO");
        break;
      case 'a':
      case 'A':
        sendCapturedState(kCapturedFanAuto, "FAN AUTO");
        break;
      case 'q':
      case 'Q':
        sendCapturedState(kCapturedSilence, "FAN SILENCE");
        break;
      default:
        break;
    }
  }
}

void processCommandLine(const char *line)
{
  if (line[0] == '\0')
  {
    return;
  }

  if (line[1] == '\0')
  {
    processCommand(line[0]);
    return;
  }

  char *end = nullptr;
  const long temperature = strtol(line, &end, 10);
  if (end != line && *end == '\0' && temperature >= 16 && temperature <= 32)
  {
    sendCapturedTemperature(static_cast<uint8_t>(temperature));
    return;
  }

  logPrintf("Unknown command: %s\r\n", line);
}

void processInputCharacter(const char input)
{
  if (input == '\r' || input == '\n')
  {
    if (commandLineLength > 0)
    {
      commandLine[commandLineLength] = '\0';
      processCommandLine(commandLine);
      commandLineLength = 0;
    }
    return;
  }

  if (commandLineLength >= sizeof(commandLine) - 1)
  {
    commandLineLength = 0;
    logPrintln("ERROR: command is too long.");
    return;
  }

  commandLine[commandLineLength++] = input;
}

void processSerialInput()
{
  while (Serial.available() > 0)
  {
    processInputCharacter(static_cast<char>(Serial.read()));
  }

  char command;
  while (bleCommandQueue != nullptr &&
         xQueueReceive(bleCommandQueue, &command, 0) == pdTRUE)
  {
    processInputCharacter(command);
  }
}

void sendNextPowerState()
{
  bool sent = false;
  if (candidate == Candidate::CapturedElectra)
  {
    const uint8_t *state = nextPowerOn ? kCapturedPowerOn : kCapturedPowerOff;
    if (!IRElectraAc::validChecksum(state))
    {
      logPrintln("ERROR: captured ELECTRA_AC state checksum is invalid.");
    }
    else
    {
      capturedElectra.setRaw(state);
      capturedElectra.send();
      sent = true;
    }
  }
  else
  {
    ac.next.power = nextPowerOn;
    sent = ac.sendAc();
  }

  if (!sent)
  {
    logPrintln("ERROR: selected protocol could not send this AC state.");
  }
  else
  {
    const char *name = candidate == Candidate::Gree
                           ? "GREE"
                           : candidate == Candidate::CapturedElectra
                                 ? "ELECTRA_AC captured"
                                 : "ELECTRA_AC generated";
    logPrintf("[%s] Sent power %s on GPIO %u.\r\n",
              name,
              nextPowerOn ? "ON" : "OFF",
              kIrLedPin);
  }

  nextPowerOn = !nextPowerOn;
  nextSendAt = millis() + kToggleIntervalMs;
}

void processReceivedSignal()
{
  if (!irrecv.decode(&receivedResults))
  {
    return;
  }

  logPrintln("[RX] Signal received:");
  logPrintln(resultToHumanReadableBasic(&receivedResults).c_str());

  if (receivedResults.overflow)
  {
    logPrintln("[RX] Capture overflow; increase buffer or move the modules apart.");
  }
  else
  {
    logPrintln(resultToSourceCode(&receivedResults).c_str());
    if (receivedResults.decode_type == decode_type_t::ELECTRA_AC)
    {
      logPrint("[RX] ELECTRA_AC state:");
      for (uint8_t i = 0; i < kElectraStateLength; i++)
      {
        logPrintf(" %02X", receivedResults.state[i]);
      }
      logPrintln();
    }
  }

  irrecv.resume();
}

void updateBleConnection()
{
  if (bleConnected == previousBleConnectionState)
  {
    return;
  }

  previousBleConnectionState = bleConnected;
  if (bleConnected)
  {
    Serial.println("[BLE] Laptop connected.");
  }
  else
  {
    if (bleServer != nullptr)
    {
      bleServer->startAdvertising();
    }
    Serial.println("[BLE] Client disconnected; advertising restarted.");
  }
}
}

void setup()
{
  Serial.begin(115200);
  delay(1000);
  capturedElectra.begin();
  setupBleUart();
  irrecv.enableIRIn();

  logPrintln();
  logPrintln("AC IR power test");
  logPrintln("One-shot captured states: O=off P=on 1/2/3=fan T=turbo A=auto Q=silence");
  logPrintln("Send a temperature number 16-32 followed by Enter (example: 26).");
  logPrintln("Send GREE candidate: type G");
  logPrintln("Send generated ELECTRA_AC state: type E");
  logPrintln("Replay captured ELECTRA_AC ON/OFF states: type R");
  logPrintln("Stop transmission: type S");
  logPrintln("Each selected protocol sends ON, then OFF, every 10 seconds.");
  logPrintf("Receiver on GPIO %u; point it at the transmitter to verify TX.\r\n",
            kIrReceiverPin);
  logPrintln("[BLE] Advertised as AC-IR-Test (Nordic UART service).");
}

void loop()
{
  updateBleConnection();
  processSerialInput();

  if (candidate != Candidate::None &&
      static_cast<int32_t>(millis() - nextSendAt) >= 0)
  {
    sendNextPowerState();
  }

  processReceivedSignal();
  delay(1);
}
