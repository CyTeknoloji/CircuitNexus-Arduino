#ifndef CIRCUITNEXUS_H
#define CIRCUITNEXUS_H

#include <Arduino.h>

#if defined(ESP32)
  #include <WiFiClientSecure.h>
#elif defined(ESP8266)
  #include <WiFiClientSecureBearSSL.h>
#elif defined(ARDUINO_UNOR4_WIFI)
  #include <WiFiS3.h>
  #include <WiFiSSLClient.h>
#endif

#if defined(ESP32) || defined(ESP8266) || defined(ARDUINO_UNOR4_WIFI)
  #define CNX_CLOUD_WIFI 1
#endif

#define CNX_DEFAULT_RTD_BASE "https://arduino-projeler-ve-dersler-default-rtdb.firebaseio.com"
#define CNX_DEFAULT_API_BASE "https://us-central1-arduino-projeler-ve-dersler.cloudfunctions.net/circuitnexusApi"

typedef void (*CnxCommandCallback)(int virtualPin, const String& value);
typedef void (*CnxVariableCallback)(const String& variableKey, const String& value);
typedef void (*CnxLoopCallback)();

class CircuitNexus {
public:
  CircuitNexus(const char* authToken, const char* deviceId = "");

  void setWifiCredentials(const char* ssid, const char* password);
  void setApiBaseUrl(const char* apiBaseUrl);
  void setRtdbBaseUrl(const char* rtdbBaseUrl);

  /** Legacy: call setWifiCredentials() first, then begin(). */
  bool begin();
  /** Preferred: configures Wi-Fi and starts the cloud stack (Serial is handled inside). */
  bool begin(const char* ssid, const char* password);
  void run();

  void send(int virtualPin, float value);
  void send(int virtualPin, const String& value);
  void sendVariable(const String& variableKey, float value);
  void sendVariable(const String& variableKey, const String& value, const String& type = "number");
  void onCommand(CnxCommandCallback callback);
  void onVariableCommand(CnxVariableCallback callback);
  /** Optional sketch work (sensors, etc.) invoked from run() each loop. */
  void onLoop(CnxLoopCallback callback);

  void enableBLE(bool enable);
  void enableBluetooth(bool enable);

  bool isConnected() const;
  bool isWifiConnected() const;
  unsigned long lastHeartbeatMs() const;

  bool checkOtaUpdate();

  const String& deviceId() const { return _deviceId; }
  const String& authToken() const { return _authToken; }
  /** True while the app is watching this device's camera through the cloud relay. */
  bool camLiveRequested() const { return _camLive; }
  const String& camRelayUrl() const { return _camRelay; }

private:
  String _authToken;
  String _deviceId;
  String _ssid;
  String _password;
  String _apiBase;
  String _rtdbBase;

  CnxCommandCallback _commandCallback;
  CnxVariableCallback _variableCallback;
  CnxLoopCallback _loopCallback;
  bool _bleEnabled;
  bool _btEnabled;
  bool _registered;
  bool _cloudConnected;
  bool _camLive;
  String _camRelay;

  unsigned long _lastHeartbeat;
  unsigned long _lastPoll;
  uint64_t _lastCommandTs;
  unsigned long _lastOtaCheck;
  unsigned long _lastWifiAttemptMs;
  unsigned long _lastRegisterAttemptMs;
  bool _wifiConnectInProgress;
  bool _wifiStackPrepared;
  bool _wifiBootstrapped;
  unsigned long _heartbeatIntervalMs;
  unsigned long _pollIntervalMs;
  unsigned long _otaCheckIntervalMs;

#if defined(ESP32)
  WiFiClientSecure _tlsClient;
#elif defined(ESP8266)
  BearSSL::WiFiClientSecure _tlsClient;
#elif defined(ARDUINO_UNOR4_WIFI)
  WiFiSSLClient _tlsClient;
#endif

  void maintainWifi();
  void prepareWifiStack();
  void startWifiConnect();
  bool wifiConnectionInFlight() const;
  bool connectWifi();
  bool registerDevice();
  bool sendHeartbeat();
  bool pollCommands();
  bool httpPostJson(const String& path, const String& jsonBody, String& response);
  bool httpGet(const String& path, String& response);
  String authHeaders() const;
#if defined(ARDUINO_UNOR4_WIFI)
  bool httpRequest(const char* method, const String& path, const String& body, String& response);
  bool parseApiUrl(String& host, String& basePath) const;
#endif
};

#endif
