#ifndef CIRCUITNEXUS_DHT22_H
#define CIRCUITNEXUS_DHT22_H

#include <Arduino.h>

class CircuitNexusDht22 {
public:
  explicit CircuitNexusDht22(uint8_t pin);

  void begin();
  bool read();

  float temperatureC() const;
  float humidity() const;

private:
  uint8_t _pin;
  float _temperatureC;
  float _humidity;
  unsigned long _lastReadAt;

  bool awaitLevel(uint8_t level, unsigned long timeoutMicros) const;
  bool decodeDht22(const uint8_t data[5]);
  bool decodeDht11(const uint8_t data[5]);
};

#endif
