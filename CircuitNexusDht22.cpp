#include "CircuitNexusDht22.h"

namespace {
const unsigned long DHT_MIN_READ_INTERVAL_MS = 2000;
const unsigned long DHT_TIMEOUT_US = 120;
}

CircuitNexusDht22::CircuitNexusDht22(uint8_t pin)
  : _pin(pin),
    _temperatureC(0.0f),
    _humidity(0.0f),
    _lastReadAt(0) {}

void CircuitNexusDht22::begin() {
  pinMode(_pin, INPUT_PULLUP);
}

bool CircuitNexusDht22::read() {
  unsigned long now = millis();
  if (_lastReadAt != 0 && now - _lastReadAt < DHT_MIN_READ_INTERVAL_MS) {
    return false;
  }
  _lastReadAt = now;

  uint8_t data[5] = {0, 0, 0, 0, 0};

  pinMode(_pin, OUTPUT);
  digitalWrite(_pin, LOW);
  delay(20);
  digitalWrite(_pin, HIGH);
  delayMicroseconds(30);
  pinMode(_pin, INPUT_PULLUP);

  if (!awaitLevel(LOW, DHT_TIMEOUT_US)) return false;
  if (!awaitLevel(HIGH, DHT_TIMEOUT_US)) return false;
  if (!awaitLevel(LOW, DHT_TIMEOUT_US)) return false;

  noInterrupts();
  for (int i = 0; i < 40; i++) {
    if (!awaitLevel(HIGH, DHT_TIMEOUT_US)) {
      interrupts();
      return false;
    }
    unsigned long start = micros();
    if (!awaitLevel(LOW, DHT_TIMEOUT_US)) {
      interrupts();
      return false;
    }
    unsigned long pulseWidth = micros() - start;
    data[i / 8] <<= 1;
    if (pulseWidth > 40) data[i / 8] |= 1;
  }
  interrupts();

  uint8_t checksum = data[0] + data[1] + data[2] + data[3];
  if (data[4] != checksum) return false;
  return decodeDht22(data) || decodeDht11(data);
}

float CircuitNexusDht22::temperatureC() const {
  return _temperatureC;
}

float CircuitNexusDht22::humidity() const {
  return _humidity;
}

bool CircuitNexusDht22::awaitLevel(uint8_t level, unsigned long timeoutMicros) const {
  unsigned long start = micros();
  while (digitalRead(_pin) != level) {
    if (micros() - start > timeoutMicros) return false;
  }
  return true;
}

bool CircuitNexusDht22::decodeDht22(const uint8_t data[5]) {
  uint16_t humidityRaw = (static_cast<uint16_t>(data[0]) << 8) | data[1];
  uint16_t temperatureRaw = (static_cast<uint16_t>(data[2]) << 8) | data[3];

  float humidity = humidityRaw * 0.1f;
  float temperature = (temperatureRaw & 0x7FFF) * 0.1f;
  if (temperatureRaw & 0x8000) temperature *= -1.0f;

  if (humidity < 0.0f || humidity > 100.0f) return false;
  if (temperature < -40.0f || temperature > 125.0f) return false;

  _humidity = humidity;
  _temperatureC = temperature;
  return true;
}

bool CircuitNexusDht22::decodeDht11(const uint8_t data[5]) {
  if (data[1] > 9 || data[3] > 9) return false;

  float humidity = static_cast<float>(data[0]) + (static_cast<float>(data[1]) * 0.1f);
  float temperature = static_cast<float>(data[2]) + (static_cast<float>(data[3]) * 0.1f);

  if (humidity < 0.0f || humidity > 100.0f) return false;
  if (temperature < 0.0f || temperature > 60.0f) return false;

  _humidity = humidity;
  _temperatureC = temperature;
  return true;
}
