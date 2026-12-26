#include "CircuitNexus.h"

#if defined(ESP32)
  #include <WiFi.h>
  #include <HTTPClient.h>
  #include <WiFiClientSecure.h>
  #include <HTTPUpdate.h>
#elif defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESP8266HTTPClient.h>
  #include <ESP8266httpUpdate.h>
  #include <WiFiClientSecureBearSSL.h>
#elif defined(ARDUINO_UNOR4_WIFI)
  #include <WiFiS3.h>
  #include <WiFiSSLClient.h>
#endif

namespace {
void ensureSerialReady() {
  static bool ready = false;
  if (ready) return;
  Serial.begin(115200);
  delay(50);
  ready = true;
}
}
CircuitNexus::CircuitNexus(const char* authToken, const char* deviceId)
  : _authToken(authToken ? authToken : ""),
    _deviceId(deviceId ? deviceId : ""),
    _apiBase(CNX_DEFAULT_API_BASE),
    _rtdbBase(CNX_DEFAULT_RTD_BASE),
    _commandCallback(nullptr),
    _variableCallback(nullptr),
    _loopCallback(nullptr),
    _bleEnabled(false),
    _btEnabled(false),
    _registered(false),
    _cloudConnected(false),
    _camLive(false),
    _lastHeartbeat(0),
    _lastPoll(0),
    _lastCommandTs(0),
    _lastOtaCheck(0),
    _lastWifiAttemptMs(0),
    _lastRegisterAttemptMs(0),
    _wifiConnectInProgress(false),
    _wifiStackPrepared(false),
    _wifiBootstrapped(false),
    _heartbeatIntervalMs(15000),
    _pollIntervalMs(2500),
    _otaCheckIntervalMs(300000) {}

void CircuitNexus::setWifiCredentials(const char* ssid, const char* password) {
  _ssid = ssid ? ssid : "";
  _password = password ? password : "";
}

void CircuitNexus::setApiBaseUrl(const char* apiBaseUrl) {
  if (apiBaseUrl && strlen(apiBaseUrl) > 0) _apiBase = apiBaseUrl;
}

void CircuitNexus::setRtdbBaseUrl(const char* rtdbBaseUrl) {
  if (rtdbBaseUrl && strlen(rtdbBaseUrl) > 0) _rtdbBase = rtdbBaseUrl;
}

bool CircuitNexus::begin() {
  ensureSerialReady();
  Serial.println();
  Serial.println("CircuitNexus boot");

  if (_deviceId.length() == 0) {
#if defined(ESP32)
    _deviceId = String((uint32_t)ESP.getEfuseMac(), HEX);
#elif defined(ESP8266)
    _deviceId = String(ESP.getChipId(), HEX);
#else
    _deviceId = "unknown";
#endif
  }

#if !defined(CNX_CLOUD_WIFI)
  Serial.println("CircuitNexus cloud features require ESP32, ESP8266, or Uno R4 WiFi");
  _registered = false;
  _cloudConnected = false;
  return false;
#endif

  if (_ssid.length() == 0 || _ssid == "YOUR_WIFI_SSID") {
    Serial.println("!!! Edit WIFI_SSID in this sketch, then upload again !!!");
  }

  if (!connectWifi()) {
    Serial.println("CircuitNexus WiFi pending — retrying in loop");
    return false;
  }

  _registered = registerDevice();
  _cloudConnected = _registered;
  if (_registered) {
    sendHeartbeat();
    Serial.println("CircuitNexus online");
  } else {
    Serial.println("CircuitNexus WiFi OK — cloud register retrying in loop");
  }
  return true;
}

bool CircuitNexus::begin(const char* ssid, const char* password) {
  setWifiCredentials(ssid, password);
  return begin();
}

void CircuitNexus::run() {
#if !defined(CNX_CLOUD_WIFI)
  if (_loopCallback) _loopCallback();
  return;
#endif
  maintainWifi();
  if (!isWifiConnected()) {
    if (_loopCallback) _loopCallback();
    return;
  }

  if (!_registered) {
    unsigned long now = millis();
    if (now - _lastRegisterAttemptMs >= 10000) {
      _lastRegisterAttemptMs = now;
      _registered = registerDevice();
      _cloudConnected = _registered;
      if (_registered) {
        sendHeartbeat();
        Serial.println("CircuitNexus online");
      }
    }
  }

  unsigned long now = millis();
  if (_registered && (now - _lastHeartbeat >= _heartbeatIntervalMs)) {
    _lastHeartbeat = now;
    if (!sendHeartbeat()) {
      _cloudConnected = false;
    } else {
      _cloudConnected = true;
    }
  }

  if (_registered && (now - _lastPoll >= _pollIntervalMs)) {
    _lastPoll = now;
    pollCommands();
  }

  if (_registered && (now - _lastOtaCheck >= _otaCheckIntervalMs)) {
    _lastOtaCheck = now;
    checkOtaUpdate();
  }

  if (_loopCallback) _loopCallback();
}

void CircuitNexus::send(int virtualPin, float value) {
  send(virtualPin, String(value, 2));
}

void CircuitNexus::send(int virtualPin, const String& value) {
  sendVariable("v" + String(virtualPin), value, "number");
}

void CircuitNexus::sendVariable(const String& variableKey, float value) {
  sendVariable(variableKey, String(value, 2), "number");
}

void CircuitNexus::sendVariable(const String& variableKey, const String& value, const String& type) {
  if (!isWifiConnected()) return;

  String body = "{\"thingId\":\"" + _deviceId +
                "\",\"variableKey\":\"" + variableKey +
                "\",\"value\":\"" + value +
                "\",\"type\":\"" + type + "\"}";
  String response;
  httpPostJson("/deviceVariable", body, response);
}

void CircuitNexus::onCommand(CnxCommandCallback callback) {
  _commandCallback = callback;
}

void CircuitNexus::onVariableCommand(CnxVariableCallback callback) {
  _variableCallback = callback;
}

void CircuitNexus::onLoop(CnxLoopCallback callback) {
  _loopCallback = callback;
}

void CircuitNexus::enableBLE(bool enable) { _bleEnabled = enable; }
void CircuitNexus::enableBluetooth(bool enable) { _btEnabled = enable; }

bool CircuitNexus::isConnected() const { return _cloudConnected; }
bool CircuitNexus::isWifiConnected() const {
#if defined(CNX_CLOUD_WIFI)
  return WiFi.status() == WL_CONNECTED;
#else
  return false;
#endif
}

unsigned long CircuitNexus::lastHeartbeatMs() const { return _lastHeartbeat; }

bool CircuitNexus::checkOtaUpdate() {
#if defined(ESP32) || defined(ESP8266)
  if (!isWifiConnected()) return false;

  String response;
  if (!httpGet("/otaManifest?deviceId=" + _deviceId, response)) return false;
  if (response.indexOf("\"url\"") < 0) return false;

  int urlStart = response.indexOf("\"url\":\"") + 7;
  int urlEnd = response.indexOf("\"", urlStart);
  if (urlStart < 7 || urlEnd < 0) return false;

  String firmwareUrl = response.substring(urlStart, urlEnd);
  firmwareUrl.replace("\\/", "/");

  WiFiClientSecure client;
  client.setInsecure();

#if defined(ESP32)
  t_httpUpdate_return ret = httpUpdate.update(client, firmwareUrl);
  return ret == HTTP_UPDATE_OK;
#else
  t_httpUpdate_return ret = ESPhttpUpdate.update(client, firmwareUrl);
  return ret == HTTP_UPDATE_OK;
#endif
#else
  return false;
#endif
}

namespace {
const unsigned long CNX_WIFI_TIMEOUT_MS = 20000;
const unsigned long CNX_WIFI_RETRY_MS = 8000;
const unsigned long CNX_DHCP_TIMEOUT_MS = 10000;
const unsigned long CNX_RADIO_STABILIZE_MS = 200;

#if defined(CNX_CLOUD_WIFI)
bool hasValidIp() {
  return (uint32_t)WiFi.localIP() != 0;
}

void logNearbyNetworks(const String& targetSsid) {
  Serial.println("Scanning nearby WiFi networks...");
  int count = WiFi.scanNetworks();
  if (count <= 0) {
    Serial.println("WiFi scan found no networks yet");
    return;
  }

  bool targetFound = false;
  for (int i = 0; i < count; i++) {
    String found = WiFi.SSID(i);
    Serial.print("  ");
    Serial.print(found);
    Serial.print(" (");
    Serial.print(WiFi.RSSI(i));
    Serial.println(" dBm)");
    if (found == targetSsid) targetFound = true;
  }

  if (!targetFound) {
    Serial.print("Target SSID not visible in scan: ");
    Serial.println(targetSsid);
    Serial.println("Check exact 2.4GHz name and router range.");
  }
}

bool waitForDhcp() {
  if (WiFi.status() != WL_CONNECTED) return false;

  unsigned long start = millis();
  while (!hasValidIp() && millis() - start < CNX_DHCP_TIMEOUT_MS) {
    delay(100);
#if defined(ESP8266) || defined(ESP32) || defined(ARDUINO_UNOR4_WIFI)
    yield();
#endif
  }
  if (!hasValidIp()) {
    Serial.println("WiFi DHCP timeout");
    return false;
  }

#if defined(ESP32)
  WiFi.setSleep(false);
  WiFi.setDNS(IPAddress(8, 8, 8, 8), IPAddress(8, 8, 4, 4));
#elif defined(ESP8266)
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
#endif
  Serial.print("WiFi connected, IP: ");
  Serial.println(WiFi.localIP());
  return true;
}

void logWifiStatus(uint8_t status) {
  Serial.print("WiFi status ");
  Serial.print(status);
  Serial.print(" = ");
  switch (status) {
    case WL_IDLE_STATUS: Serial.println("idle"); break;
    case WL_NO_SSID_AVAIL: Serial.println("SSID not found (use 2.4GHz)"); break;
    case WL_SCAN_COMPLETED: Serial.println("scan done"); break;
    case WL_CONNECTED: Serial.println("connected"); break;
    case WL_CONNECT_FAILED: Serial.println("auth failed (wrong password?)"); break;
    case WL_CONNECTION_LOST: Serial.println("connection lost"); break;
    case WL_DISCONNECTED: Serial.println("disconnected"); break;
    default: Serial.println("unknown"); break;
  }
}
#endif

#if defined(ESP32)
void configureEspTls(WiFiClientSecure& tlsClient) {
  tlsClient.setInsecure();
  tlsClient.setHandshakeTimeout(15);
}

bool beginHttp(HTTPClient& http, const String& url, WiFiClientSecure& tlsClient) {
  int proto = url.indexOf("://");
  if (proto < 0) return false;
  String rest = url.substring(proto + 3);
  int slash = rest.indexOf('/');
  String host = slash >= 0 ? rest.substring(0, slash) : rest;
  String path = slash >= 0 ? rest.substring(slash) : "/";

  tlsClient.stop();
  configureEspTls(tlsClient);

  http.setConnectTimeout(10000);
  http.setTimeout(15000);
  http.setReuse(false);
  // Match ESP8266 path: let HTTPClient resolve DNS during connect (hard fail before begin was flaky on ESP32).
  return http.begin(tlsClient, host, 443, path);
}
#elif defined(ESP8266)
bool beginHttp(HTTPClient& http, const String& url, BearSSL::WiFiClientSecure& tlsClient) {
  int proto = url.indexOf("://");
  if (proto < 0) return false;
  String rest = url.substring(proto + 3);
  int slash = rest.indexOf('/');
  String host = slash >= 0 ? rest.substring(0, slash) : rest;
  String path = slash >= 0 ? rest.substring(slash) : "/";

  tlsClient.stop();
  tlsClient.setInsecure();
  tlsClient.setBufferSizes(4096, 512);
  return http.begin(tlsClient, host, 443, path);
}
#endif
}

bool CircuitNexus::wifiConnectionInFlight() const {
#if defined(CNX_CLOUD_WIFI)
  if (!_wifiConnectInProgress) return false;
  uint8_t status = WiFi.status();
  if (status == WL_CONNECTED) return false;
  if (status == WL_CONNECT_FAILED) return false;
  return true;
#else
  return false;
#endif
}

void CircuitNexus::prepareWifiStack() {
#if defined(ESP32) || defined(ESP8266)
  if (_wifiStackPrepared) return;

#if defined(ESP8266)
  WiFi.forceSleepWake();
#endif
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
#if defined(ESP32)
  WiFi.enableIPv6(false);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
#elif defined(ESP8266)
  WiFi.setAutoReconnect(true);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
#endif
  _wifiStackPrepared = true;
#elif defined(ARDUINO_UNOR4_WIFI)
  if (_wifiStackPrepared) return;
  _wifiStackPrepared = true;
#endif
}

void CircuitNexus::startWifiConnect() {
#if defined(CNX_CLOUD_WIFI)
  if (_ssid.length() == 0) {
    Serial.println("WiFi SSID is empty");
    return;
  }
  if (WiFi.status() == WL_CONNECTED && hasValidIp()) {
    _wifiConnectInProgress = false;
    return;
  }
  if (wifiConnectionInFlight()) return;

  _lastWifiAttemptMs = millis();
  _wifiConnectInProgress = true;

  Serial.print("WiFi connecting to: ");
  Serial.println(_ssid);

  prepareWifiStack();

  if (!_wifiBootstrapped) {
    // ESP32 scan-before-connect is slow and often destabilizes the STA stack; keep scan on ESP8266 only.
#if defined(ESP8266)
    logNearbyNetworks(_ssid);
#endif
#if defined(ESP32) || defined(ESP8266)
    WiFi.disconnect(true);
#else
    WiFi.disconnect();
#endif
    delay(CNX_RADIO_STABILIZE_MS);
    _wifiBootstrapped = true;
  } else {
    WiFi.disconnect();
    delay(100);
  }

  WiFi.begin(_ssid.c_str(), _password.c_str());
#endif
}

void CircuitNexus::maintainWifi() {
#if defined(CNX_CLOUD_WIFI)
  if (WiFi.status() == WL_CONNECTED) {
    if (hasValidIp()) {
      _wifiConnectInProgress = false;
#if defined(ESP32)
      WiFi.setSleep(false);
#elif defined(ESP8266)
      WiFi.setSleepMode(WIFI_NONE_SLEEP);
#endif
      return;
    }
    if (!_wifiConnectInProgress) {
      _wifiConnectInProgress = true;
      _lastWifiAttemptMs = millis();
    }
    if (millis() - _lastWifiAttemptMs < CNX_DHCP_TIMEOUT_MS) return;
    Serial.println("WiFi DHCP timeout — reconnecting");
    _wifiConnectInProgress = false;
    WiFi.disconnect();
    _lastWifiAttemptMs = millis();
    return;
  }

  unsigned long now = millis();

  if (_wifiConnectInProgress) {
    uint8_t status = WiFi.status();
    if (status == WL_CONNECTED && waitForDhcp()) {
      _wifiConnectInProgress = false;
      return;
    }
    if (status == WL_CONNECT_FAILED) {
      _wifiConnectInProgress = false;
      Serial.println("WiFi auth failed — check password");
      logWifiStatus(status);
      return;
    }
    if (now - _lastWifiAttemptMs < CNX_WIFI_TIMEOUT_MS) return;
    _wifiConnectInProgress = false;
    Serial.println("WiFi connect attempt timed out");
    logWifiStatus(WiFi.status());
    return;
  }

  if (_lastWifiAttemptMs != 0 && now - _lastWifiAttemptMs < CNX_WIFI_RETRY_MS) return;
  startWifiConnect();
#endif
}

bool CircuitNexus::connectWifi() {
#if defined(CNX_CLOUD_WIFI)
  if (_ssid.length() == 0) {
    Serial.println("WiFi SSID is empty");
    return false;
  }
  if (_ssid == "YOUR_WIFI_SSID") {
    Serial.println("WiFi not configured — edit WIFI_SSID in your .ino sketch");
    return false;
  }
  if (WiFi.status() == WL_CONNECTED) return true;

  startWifiConnect();

  unsigned long start = millis();
  uint8_t lastStatus = WL_IDLE_STATUS;
  while (millis() - start < CNX_WIFI_TIMEOUT_MS) {
    uint8_t status = WiFi.status();
    if (status != lastStatus) {
      logWifiStatus(status);
      lastStatus = status;
    }
    if (status == WL_CONNECTED) {
      _wifiConnectInProgress = false;
      return waitForDhcp();
    }
    if (status == WL_CONNECT_FAILED) {
      _wifiConnectInProgress = false;
      Serial.println("WiFi auth failed — check password");
      return false;
    }
    delay(250);
    yield();
  }

  _wifiConnectInProgress = false;
  if (WiFi.status() == WL_CONNECTED && hasValidIp()) return true;

  if (WiFi.status() == WL_NO_SSID_AVAIL) {
    logNearbyNetworks(_ssid);
    Serial.println("WiFi SSID not found after timeout — verify 2.4GHz SSID spelling");
  }

  Serial.println("WiFi timeout");
  logWifiStatus(WiFi.status());
  return false;
#else
  return false;
#endif
}

bool CircuitNexus::registerDevice() {
  String body = "{\"deviceId\":\"" + _deviceId + "\",\"thingId\":\"" + _deviceId + "\"}";
  String response;
  return httpPostJson("/deviceRegister", body, response);
}

bool CircuitNexus::sendHeartbeat() {
  String body = "{\"deviceId\":\"" + _deviceId + "\",\"online\":true}";
  String response;
  return httpPostJson("/deviceHeartbeat", body, response);
}

bool CircuitNexus::pollCommands() {
  String response;
  String path = "/devicePoll?deviceId=" + _deviceId + "&thingId=" + _deviceId + "&since=" + String((unsigned long)_lastCommandTs);
  if (!httpGet(path, response)) return false;

  _camLive = false;
  if (response.indexOf("\"camLive\":true") >= 0) {
    int relayIdx = response.indexOf("\"camRelay\":\"");
    if (relayIdx >= 0) {
      int relayStart = relayIdx + 12;
      int relayEnd = response.indexOf("\"", relayStart);
      if (relayEnd > relayStart) _camRelay = response.substring(relayStart, relayEnd);
    }
    _camLive = _camRelay.startsWith("wss://");
  }

  if (response.indexOf("\"variableKey\"") < 0 && response.indexOf("\"pin\"") < 0) return true;

  String variableKey = "";
  int keyIdx = response.indexOf("\"variableKey\":\"");
  if (keyIdx >= 0) {
    int keyStart = keyIdx + 15;
    int keyEnd = response.indexOf("\"", keyStart);
    if (keyEnd > keyStart) variableKey = response.substring(keyStart, keyEnd);
  }
  int pin = -1;
  if (variableKey.startsWith("v")) {
    pin = variableKey.substring(1).toInt();
  } else {
    int pinIdx = response.indexOf("\"pin\":");
    if (pinIdx >= 0) pin = response.substring(pinIdx + 6).toInt();
  }

  int valIdx = response.indexOf("\"value\":\"");
  String value = "0";
  if (valIdx >= 0) {
    int valStart = valIdx + 9;
    int valEnd = response.indexOf("\"", valStart);
    if (valEnd > valStart) value = response.substring(valStart, valEnd);
  }

  int tsIdx = response.indexOf("\"ts\":");
  if (tsIdx >= 0) {
#if defined(ESP32) || defined(ESP8266)
    uint64_t ts = strtoull(response.substring(tsIdx + 5).c_str(), nullptr, 10);
#else
    uint64_t ts = strtoul(response.substring(tsIdx + 5).c_str(), nullptr, 10);
#endif
    if (ts <= _lastCommandTs) return true;
    _lastCommandTs = ts;
  }

  if (_variableCallback && variableKey.length() > 0) {
    Serial.print("Poll cmd ");
    Serial.print(variableKey);
    Serial.print(" = ");
    Serial.println(value);
    _variableCallback(variableKey, value);
  }
  if (_commandCallback) _commandCallback(pin, value);
  return true;
}

String CircuitNexus::authHeaders() const {
  return _authToken;
}

#if defined(ARDUINO_UNOR4_WIFI)
bool CircuitNexus::parseApiUrl(String& host, String& basePath) const {
  int proto = _apiBase.indexOf("://");
  if (proto < 0) return false;
  String rest = _apiBase.substring(proto + 3);
  int slash = rest.indexOf('/');
  host = slash >= 0 ? rest.substring(0, slash) : rest;
  basePath = slash >= 0 ? rest.substring(slash) : "";
  if (basePath.endsWith("/")) basePath.remove(basePath.length() - 1);
  return host.length() > 0;
}

bool CircuitNexus::httpRequest(const char* method, const String& path, const String& body, String& response) {
  String host;
  String basePath;
  if (!parseApiUrl(host, basePath)) {
    Serial.println("Invalid API base URL");
    return false;
  }

  String fullPath = basePath + path;
  _tlsClient.stop();
  if (!_tlsClient.connect(host.c_str(), 443)) {
    Serial.print("TLS connect failed: ");
    Serial.println(host);
    return false;
  }

  _tlsClient.print(method);
  _tlsClient.print(" ");
  _tlsClient.print(fullPath);
  _tlsClient.println(" HTTP/1.1");
  _tlsClient.print("Host: ");
  _tlsClient.println(host);
  _tlsClient.println("Connection: close");
  _tlsClient.print("Authorization: Bearer ");
  _tlsClient.println(_authToken);
  _tlsClient.print("X-Device-Id: ");
  _tlsClient.println(_deviceId);
  _tlsClient.println("User-Agent: CircuitNexus-UnoR4/1.0");
  if (body.length() > 0) {
    _tlsClient.println("Content-Type: application/json");
    _tlsClient.print("Content-Length: ");
    _tlsClient.println(body.length());
  }
  _tlsClient.println();
  if (body.length() > 0) {
    _tlsClient.print(body);
  }

  unsigned long start = millis();
  while (_tlsClient.connected() && !_tlsClient.available() && millis() - start < 20000) {
    delay(10);
  }

  String statusLine = _tlsClient.readStringUntil('\n');
  statusLine.trim();
  int code = 0;
  int sp1 = statusLine.indexOf(' ');
  if (sp1 >= 0) {
    int sp2 = statusLine.indexOf(' ', sp1 + 1);
    String codeStr = sp2 > sp1 ? statusLine.substring(sp1 + 1, sp2) : statusLine.substring(sp1 + 1);
    code = codeStr.toInt();
  }

  // Skip headers
  while (_tlsClient.connected() || _tlsClient.available()) {
    String line = _tlsClient.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) break;
  }

  response = "";
  while (_tlsClient.available() || _tlsClient.connected()) {
    if (_tlsClient.available()) {
      response += (char)_tlsClient.read();
    } else {
      delay(1);
    }
  }
  _tlsClient.stop();

  if (code >= 200 && code < 300) {
    Serial.print("HTTP OK ");
    Serial.println(path.startsWith("/devicePoll") ? "/devicePoll" : path);
    return true;
  }

  Serial.print("HTTP ");
  Serial.print(method);
  Serial.print(" ");
  Serial.print(path.startsWith("/devicePoll") ? "/devicePoll" : path);
  Serial.print(" failed, code=");
  Serial.print(code);
  Serial.print(" body=");
  Serial.println(response);
  if (path == "/deviceRegister" && code == 403) {
    Serial.println("Hint: sign in to the app, create this device there, then reflash firmware");
  }
  return false;
}
#endif

bool CircuitNexus::httpPostJson(const String& path, const String& jsonBody, String& response) {
#if defined(ESP32) || defined(ESP8266)
  HTTPClient http;
  String url = _apiBase + path;
  if (!beginHttp(http, url, _tlsClient)) {
    Serial.print("HTTP begin failed for ");
    Serial.println(url);
    return false;
  }
  if (path == "/deviceRegister") {
    Serial.print("HTTP -> ");
    Serial.println(url);
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", "Bearer " + _authToken);
  http.addHeader("X-Device-Id", _deviceId);
  http.addHeader("User-Agent", "CircuitNexus/1.0");
  http.setTimeout(15000);

  int code = http.POST(jsonBody);
  response = http.getString();
  http.end();
  _tlsClient.stop();
  if (code >= 200 && code < 300) {
    Serial.print("HTTP OK ");
    Serial.println(path);
    return true;
  }
  if (code < 200 || code >= 300) {
    Serial.print("HTTP POST ");
    Serial.print(path);
    Serial.print(" failed, code=");
    Serial.print(code);
    if (code < 0) {
      Serial.print(" (");
      Serial.print(http.errorToString(code));
      Serial.print(")");
    }
    Serial.print(" body=");
    Serial.println(response);
    if (path == "/deviceRegister" && code == 403) {
      Serial.println("Hint: sign in to the app, create this device there, then reflash firmware");
    }
  }
  return false;
#elif defined(ARDUINO_UNOR4_WIFI)
  return httpRequest("POST", path, jsonBody, response);
#else
  return false;
#endif
}

bool CircuitNexus::httpGet(const String& path, String& response) {
#if defined(ESP32) || defined(ESP8266)
  HTTPClient http;
  String url = _apiBase + path;
  if (!beginHttp(http, url, _tlsClient)) {
    Serial.print("HTTP begin failed for ");
    Serial.println(url);
    return false;
  }
  http.addHeader("Authorization", "Bearer " + _authToken);
  http.addHeader("X-Device-Id", _deviceId);
  http.addHeader("User-Agent", "CircuitNexus/1.0");
  http.setTimeout(15000);

  int code = http.GET();
  response = http.getString();
  http.end();
  _tlsClient.stop();
  if (code >= 200 && code < 300) return true;
  if (code < 200 || code >= 300) {
    Serial.print("HTTP GET ");
    Serial.print(path.startsWith("/devicePoll") ? "/devicePoll" : path);
    Serial.print(" failed, code=");
    Serial.print(code);
    if (code < 0) {
      Serial.print(" (");
      Serial.print(http.errorToString(code));
      Serial.print(")");
    }
    Serial.print(" body=");
    Serial.println(response);
  }
  return code >= 200 && code < 300;
#elif defined(ARDUINO_UNOR4_WIFI)
  return httpRequest("GET", path, "", response);
#else
  return false;
#endif
}
