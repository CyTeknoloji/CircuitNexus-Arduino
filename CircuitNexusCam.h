#ifndef CIRCUITNEXUS_CAM_H
#define CIRCUITNEXUS_CAM_H

#include <Arduino.h>

class CircuitNexusCam {
public:
  bool begin();
  void loop();

  bool consumeMotionRising();
  bool consumeMotionFalling();
  bool consumeUrlReady();
  String streamUrl() const;
  bool isStreaming() const { return _serverStarted; }

private:
  bool _ready = false;
  bool _serverStarted = false;
  bool _motion = false;
  bool _motionRising = false;
  bool _motionFalling = false;
  bool _urlReady = false;
  String _streamUrl;
  int _initError = 0;
  unsigned long _lastUrlAt = 0;
  unsigned long _lastUrlSentAt = 0;
  unsigned long _urlResendMs = 30000;
  unsigned long _lastMotionAt = 0;

  int initCamera(int xclkHz, bool lowRes);
  bool startServer();
  void refreshStreamUrl();
  void checkMotion();
};

#endif
