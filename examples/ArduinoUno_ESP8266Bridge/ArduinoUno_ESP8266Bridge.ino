/*
 * CircuitNexus - Arduino Uno + ESP8266 Bridge Example
 *
 * Wiring (3.3V logic — use level shifter if needed):
 *   Arduino D2 (RX) <- ESP8266 TX
 *   Arduino D3 (TX) -> ESP8266 RX
 *   GND common
 *
 * First flash ESP8266_BridgeFirmware on the ESP8266 module,
 * then upload this sketch to Arduino Uno.
 */
#include <SoftwareSerial.h>
#include <CircuitNexusAVR.h>

SoftwareSerial bridge(2, 3); // RX, TX
CircuitNexusAVR cnx(bridge);

void onVirtualPin(int pin, const String& value) {
  Serial.print("Command V");
  Serial.print(pin);
  Serial.print(" = ");
  Serial.println(value);
  if (pin == 0) digitalWrite(LED_BUILTIN, value.toInt() > 0 ? HIGH : LOW);
}

void setup() {
  Serial.begin(115200);
  bridge.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);

  cnx.onCommand(onVirtualPin);
  cnx.begin(115200);
  Serial.println("Arduino Uno bridge ready");
}

void loop() {
  cnx.run();
  cnx.send(1, analogRead(A0));
  delay(100);
}
