#include <Preferences.h>

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLEAdvertising.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>
// Include necessary ESP-IDF headers
#include "esp_gatt_defs.h"
#include "esp_bt_defs.h"
#include "esp_bt_main.h"

// --- Constants ---
const char *DEVICE_NAME = "Prusa-Timelapse-Trigger";
const uint16_t APPEARANCE_CONSUMER_CONTROL = 384;

// Consumer Control Usage codes (Array-style report)
const uint16_t VOLUME_UP_USAGE = 0x00E9; // Volume Increment

// --- GPIO Trigger Pin Configuration ---
const int TRIGGER_PIN = 5; // Use GPIO5 (Pin D5 on XIAO ESP32-C3)
int lastPinState = HIGH;   // Assume pin starts HIGH due to INPUT_PULLUP
int currentPinState = HIGH;
unsigned long lastDebounceTime = 0;     // Timer for debouncing
const unsigned long debounceDelay = 50; // Debounce time in milliseconds

// Cooldown variables (restored)
unsigned long lastTriggerTime = 0;
const unsigned long triggerCooldown = 500; // Minimum ms between triggers

// --- BLE Variables ---
BLEHIDDevice *pHid;
BLECharacteristic *pInputConsumer;
bool deviceConnected = false;

// --- HID Report Map ---
// (Same as before)
// Standard Consumer Control as Array: send 16-bit usage codes
static const uint8_t hidReportMap[] = {
    0x05, 0x0C,       // Usage Page (Consumer)
    0x09, 0x01,       // Usage (Consumer Control)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x03, //   Logical Maximum (1023)
    0x19, 0x00,       //   Usage Minimum (0)
    0x2A, 0xFF, 0x03, //   Usage Maximum (1023)
    0x75, 0x10,       //   Report Size (16)
    0x95, 0x01,       //   Report Count (1)
    0x81, 0x00,       //   Input (Data, Array, Absolute)
    0xC0              // End Collection
};

// --- Connection Callback Class ---
// (Remains the same)
class MyServerCallbacks : public BLEServerCallbacks
{
  void onConnect(BLEServer *pServer)
  {
    deviceConnected = true;
    Serial.println("----> Device Connected <----");
  }
  void onDisconnect(BLEServer *pServer)
  {
    deviceConnected = false;
    Serial.println("----> Device Disconnected <----");
    BLEDevice::startAdvertising();
    Serial.println("Advertising Restarted (HID)");
  }
};

// --- Security Callback Class ---
// (Remains the same - simplified version)
class MySecurityCallbacks : public BLESecurityCallbacks
{
  uint32_t onPassKeyRequest()
  {
    Serial.println("PassKeyRequest");
    return 123456;
  }
  void onPassKeyNotify(uint32_t pass_key)
  {
    Serial.print("OnPassKeyNotify: ");
    Serial.println(pass_key);
  }
  bool onConfirmPIN(uint32_t pass_key)
  {
    Serial.print("OnConfirmPIN: ");
    Serial.println(pass_key);
    return true;
  }
  bool onSecurityRequest()
  {
    Serial.println("OnSecurityRequest");
    return true;
  }
  void onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) { Serial.println("OnAuthenticationComplete event received."); }
};

void setup()
{
  Serial.begin(115200);
  delay(1000);
  Serial.println("Starting Single Pin Trigger Test (D5)...");

  // *** Configure ONLY the trigger GPIO pin (D5/GPIO5) ***
  pinMode(TRIGGER_PIN, INPUT_PULLUP);
  lastPinState = digitalRead(TRIGGER_PIN); // Read initial state
  currentPinState = lastPinState;          // Assume initial state is stable
  Serial.print("Monitoring Trigger Pin D");
  Serial.print(TRIGGER_PIN); // Prints 5 now
  Serial.print("(GPIO");
  Serial.print(TRIGGER_PIN);
  Serial.println(") configured as INPUT_PULLUP.");

  // --- Restore Full BLE Setup ---
  BLEDevice::init(DEVICE_NAME);
  BLEDevice::setSecurityCallbacks(new MySecurityCallbacks());
  Serial.println("BLE Initialized & Security Callbacks Set");
  BLEServer *pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  Serial.println("BLE Server Created with Connection Callbacks");
  pHid = new BLEHIDDevice(pServer);
  Serial.println("BLE HID Device Created");
  pInputConsumer = pHid->inputReport(1);
  if (pInputConsumer == nullptr)
  {
    Serial.println("ERROR: Failed to create InputConsumer characteristic!");
    while (1)
      delay(1000);
  }
  Serial.println("Consumer Control Input Characteristic Ready");
  pHid->reportMap((uint8_t *)hidReportMap, sizeof(hidReportMap));
  pHid->hidInfo(0x00, 0x01);
  pHid->pnp(0x02, 0x1234, 0x5678, 0x0110);
  Serial.println("HID Metadata Set");
  BLESecurity *pSecurity = new BLESecurity();
  pSecurity->setCapability(ESP_IO_CAP_NONE);
  pSecurity->setAuthenticationMode(ESP_LE_AUTH_REQ_SC_BOND);
  pSecurity->setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  pSecurity->setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  Serial.println("BLE Security Configured for Bonding");
  pHid->startServices();
  Serial.println("HID Services Started");
  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->setAppearance(APPEARANCE_CONSUMER_CONTROL);
  pAdvertising->addServiceUUID(pHid->hidService()->getUUID());
  pAdvertising->setScanResponse(true);
  pAdvertising->setMinPreferred(0x06);
  pAdvertising->setMaxPreferred(0x12);
  BLEDevice::startAdvertising();
  Serial.println("HID Advertising Started - Ready for GPIO trigger on D5");
  Serial.println("------------------------------------");
}

// --- Send Consumer Control Report ---
// (Function remains the same)
void send_consumer_report(uint16_t usage)
{
  if (!deviceConnected)
  {
    Serial.println("Trigger received but not connected to phone.");
    return;
  }
  if (pInputConsumer == nullptr)
  {
    Serial.println("ERROR: InputConsumer characteristic is NULL!");
    return;
  }
  uint8_t report[2];
  // Send the 16-bit Consumer Control usage code (array-style)
  report[0] = usage & 0xFF;
  report[1] = (usage >> 8) & 0xFF;
  pInputConsumer->setValue(report, sizeof(report));
  pInputConsumer->notify();
  Serial.print("Sent Report: 0x");
  Serial.print(usage, HEX);
  delay(20);
  report[0] = 0;
  report[1] = 0;
  pInputConsumer->setValue(report, sizeof(report));
  pInputConsumer->notify();
  Serial.println(" -> Released");
}

void loop()
{
  // *** Read ONLY the defined trigger pin state (D5/GPIO5) ***
  int reading = digitalRead(TRIGGER_PIN);

  // Check if the pin state has changed
  if (reading != lastPinState)
  {
    lastDebounceTime = millis(); // Reset the debounce timer
  }

  // Check if debounce delay has passed
  if ((millis() - lastDebounceTime) > debounceDelay)
  {
    // If the pin state is stable and different from the last confirmed state
    if (reading != currentPinState)
    {
      currentPinState = reading; // Update the current confirmed state

      // We trigger specifically when the pin goes LOW
      if (currentPinState == LOW)
      {
        // Check trigger cooldown
        if (millis() - lastTriggerTime > triggerCooldown)
        {
          Serial.print(">>> Triggering Action for Pin D");
          Serial.print(TRIGGER_PIN); // Should print 5
          Serial.println(" (LOW state confirmed)");
          send_consumer_report(VOLUME_UP_USAGE); // Send Volume Up command
          lastTriggerTime = millis();          // Reset cooldown timer
        }
        else
        {
          Serial.print("Trigger Pin D");
          Serial.print(TRIGGER_PIN);
          Serial.println(" went LOW, but in cooldown.");
        }
      }
      else
      {
        // Optional: Log when pin goes back HIGH
        Serial.print("Trigger Pin D");
        Serial.print(TRIGGER_PIN);
        Serial.println(" went HIGH (Idle)");
      }
    }
  }
  // Update lastPinState for the next loop iteration
  lastPinState = reading;

  delay(5);
}
