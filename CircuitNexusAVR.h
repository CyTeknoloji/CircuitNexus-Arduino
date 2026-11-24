#ifndef CIRCUITNEXUS_AVR_H
#define CIRCUITNEXUS_AVR_H

#include <Arduino.h>

typedef void (*CnxCommandCallback)(int virtualPin, const String& value);

/**
 * Arduino Uno / Nano / Mega library.
 * Connect an ESP8266 running the ESP8266_BridgeFirmware example:
 *   ESP RX  <- Arduino pin 3 (AVR TX)
 *   ESP TX  -> Arduino pin 2 (AVR RX)
 *   GND common, ESP powered separately (3.3V logic).
 */
class CircuitNexusAVR {
public:
  explicit CircuitNexusAVR(Stream& bridgeSerial);

  bool begin(unsigned long baud = 115200);
  void run();

  void send(int virtualPin, float value);
  void send(int virtualPin, const String& value);
  void onCommand(CnxCommandCallback callback);

  bool isConnected() const;

private:
  Stream* _serial;
  CnxCommandCallback _commandCallback;
  bool _connected;
  String _rxBuffer;

  void processLine(const String& line);
  void writeLine(const String& line);
};

#endif
