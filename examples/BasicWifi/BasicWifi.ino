/*
 * CircuitNexus - ESP32 / ESP8266 WiFi Example
 * Board: ESP32 Dev Module or NodeMCU (ESP8266)
 *
 * Library Manager: search "CircuitNexus"
 */
#include <CircuitNexus.h>

const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* CNX_AUTH_TOKEN = "CNX-YOUR-SERVER-KEY";
const char* CNX_DEVICE_ID = "your-device-uuid-from-app";

CircuitNexus cnx(CNX_AUTH_TOKEN, CNX_DEVICE_ID);

void onVirtualPin(int pin, const String& value) {
  Serial.printf("V%d = %s\n", pin, value.c_str());
  if (pin == 0) digitalWrite(LED_BUILTIN, value.toInt() > 0 ? HIGH : LOW);
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);

  cnx.setWifiCredentials(WIFI_SSID, WIFI_PASSWORD);
  cnx.onCommand(onVirtualPin);
  cnx.enableBLE(true);

  if (cnx.begin()) {
    Serial.println("CircuitNexus connected");
    cnx.checkOtaUpdate();
  } else {
    Serial.println("Connection failed");
  }
}

void loop() {
  cnx.run();
  cnx.send(1, analogRead(A0));
  delay(20);
}
