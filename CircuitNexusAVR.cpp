#include "CircuitNexusAVR.h"

CircuitNexusAVR::CircuitNexusAVR(Stream& bridgeSerial)
  : _serial(&bridgeSerial),
    _commandCallback(nullptr),
    _connected(false) {}

bool CircuitNexusAVR::begin(unsigned long baud) {
  (void)baud;
  delay(300);
  writeLine("PING");
  _connected = true;
  return _connected;
}

void CircuitNexusAVR::run() {
  while (_serial->available()) {
    char c = _serial->read();
    if (c == '\n') {
      processLine(_rxBuffer);
      _rxBuffer = "";
    } else if (c != '\r') {
      _rxBuffer += c;
    }
  }
}

void CircuitNexusAVR::send(int virtualPin, float value) {
  send(virtualPin, String(value, 2));
}

void CircuitNexusAVR::send(int virtualPin, const String& value) {
  writeLine("TX:" + String(virtualPin) + ":" + value);
}

void CircuitNexusAVR::onCommand(CnxCommandCallback callback) {
  _commandCallback = callback;
}

bool CircuitNexusAVR::isConnected() const {
  return _connected;
}

void CircuitNexusAVR::processLine(const String& line) {
  if (line.startsWith("OK")) {
    _connected = true;
    return;
  }
  if (line.startsWith("RX:")) {
    int c1 = line.indexOf(':', 3);
    int c2 = line.indexOf(':', c1 + 1);
    if (c1 < 0 || c2 < 0) return;
    int pin = line.substring(3, c1).toInt();
    String value = line.substring(c2 + 1);
    if (_commandCallback) _commandCallback(pin, value);
  }
}

void CircuitNexusAVR::writeLine(const String& line) {
  _serial->println(line);
}
