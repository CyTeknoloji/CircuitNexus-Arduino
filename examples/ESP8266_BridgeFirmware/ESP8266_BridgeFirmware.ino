/*
 * CircuitNexus - ESP8266 Serial Bridge for Arduino Uno
 *
 * Flash this on ESP8266 (NodeMCU / D1 mini).
 * Connect to Arduino Uno via SoftwareSerial (pins 2,3 on Uno).
 *
 * ESP8266 Serial (Serial) = USB debug
 * ESP8266 Serial (SoftwareSerial D7/D8) = Arduino bridge
 */
#include <SoftwareSerial.h>
#include <CircuitNexus.h>

const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* CNX_AUTH_TOKEN = "CNX-YOUR-SERVER-KEY";
const char* CNX_DEVICE_ID = "your-device-uuid-from-app";

SoftwareSerial arduinoLink(D7, D8); // RX, TX toward Arduino
CircuitNexus cnx(CNX_AUTH_TOKEN, CNX_DEVICE_ID);

String linkBuffer;

void forwardToArduino(int pin, const String& value) {
  arduinoLink.println("RX:" + String(pin) + ":" + value);
}

void setup() {
  Serial.begin(115200);
  arduinoLink.begin(115200);

  cnx.setWifiCredentials(WIFI_SSID, WIFI_PASSWORD);
  cnx.onCommand(forwardToArduino);

  if (cnx.begin()) {
    Serial.println("Bridge online");
    arduinoLink.println("OK");
  }
}

void loop() {
  cnx.run();

  while (arduinoLink.available()) {
    char c = arduinoLink.read();
    if (c == '\n') {
      if (linkBuffer.startsWith("TX:")) {
        int c1 = linkBuffer.indexOf(':', 3);
        int c2 = linkBuffer.indexOf(':', c1 + 1);
        if (c1 > 0 && c2 > c1) {
          int pin = linkBuffer.substring(3, c1).toInt();
          String value = linkBuffer.substring(c2 + 1);
          cnx.send(pin, value);
        }
      } else if (linkBuffer == "PING") {
        arduinoLink.println("OK");
      }
      linkBuffer = "";
    } else if (c != '\r') {
      linkBuffer += c;
    }
  }
}
