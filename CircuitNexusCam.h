#ifndef CIRCUITNEXUS_CAM_H
#define CIRCUITNEXUS_CAM_H

#include <Arduino.h>

class CircuitNexus;

class CircuitNexusCam {
public:
  bool begin();
  void loop();
  /** Enables remote viewing through the CircuitNexus cloud relay (outside the local Wi-Fi). */
  void attach(CircuitNexus& cnx);

  bool consumeMotionRising();
  bool consumeMotionFalling();
  bool consumeUrlReady();
  String streamUrl() const;
  bool isStreaming() const { return _serverStarted; }
  bool isRemoteStreaming() const { return _remoteConnected; }

private:
  bool _ready = false;
  bool _serverStarted = false;
  bool _motion = false;
  bool _motionRising = false;
  bool _motionFalling = false;
  bool _urlReady = false;
  String _streamUrl;
  int _initError = 0;
  int _baseFramesize = 0;
  unsigned long _lastUrlAt = 0;
  unsigned long _lastUrlSentAt = 0;
  unsigned long _urlResendMs = 30000;
  unsigned long _lastMotionAt = 0;

  CircuitNexus* _cnx = nullptr;
  void* _remoteTask = nullptr;
  void* _remoteLock = nullptr;
  volatile bool _remoteWanted = false;
  volatile bool _remoteConnected = false;
  String _remoteUrl;
  String _remoteDeviceId;
  String _remoteToken;

  int initCamera(int xclkHz, bool lowRes);
  bool startServer();
  void refreshStreamUrl();
  void checkMotion();
  void updateRemote();
  static void remoteTaskEntry(void* arg);
  void remoteTaskLoop();
};

#endif
