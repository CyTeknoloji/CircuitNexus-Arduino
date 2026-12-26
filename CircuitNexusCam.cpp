#include "CircuitNexusCam.h"

#if defined(ESP32)
#include "CircuitNexus.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "mbedtls/base64.h"
#include "freertos/semphr.h"

// AI Thinker ESP32-CAM pin map
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

static httpd_handle_t s_streamHttpd = nullptr;
static const char* STREAM_BOUNDARY = "123456789000000000000987654321";
static const char* STREAM_CONTENT_TYPE =
  "multipart/x-mixed-replace;boundary=123456789000000000000987654321";

static esp_err_t streamHandler(httpd_req_t* req) {
  camera_fb_t* fb = nullptr;
  esp_err_t res = httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
  if (res != ESP_OK) return res;
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  char partBuf[64];
  while (true) {
    fb = esp_camera_fb_get();
    if (!fb) {
      delay(20);
      continue;
    }
    size_t hlen = snprintf(
      partBuf, sizeof(partBuf),
      "--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
      STREAM_BOUNDARY,
      (unsigned)fb->len
    );
    res = httpd_resp_send_chunk(req, partBuf, hlen);
    if (res == ESP_OK) {
      res = httpd_resp_send_chunk(req, (const char*)fb->buf, fb->len);
    }
    if (res == ESP_OK) {
      res = httpd_resp_send_chunk(req, "\r\n", 2);
    }
    esp_camera_fb_return(fb);
    fb = nullptr;
    if (res != ESP_OK) break;
  }
  return res;
}

static const unsigned long REMOTE_FRAME_INTERVAL_MS = 125;
static const unsigned long REMOTE_RETRY_MS = 5000;
static const unsigned long REMOTE_STOP_COOLDOWN_MS = 15000;

static bool wsReadExact(WiFiClientSecure& c, uint8_t* buf, size_t len) {
  size_t got = 0;
  unsigned long start = millis();
  while (got < len) {
    if (c.available() > 0) {
      int n = c.read(buf + got, len - got);
      if (n > 0) got += n;
    } else {
      if (!c.connected() || millis() - start > 3000) return false;
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }
  return true;
}

// Client frames must be masked (RFC 6455 5.3), so the payload is XORed in chunks.
static bool wsSend(WiFiClientSecure& c, uint8_t opcode, const uint8_t* data, size_t len) {
  uint8_t header[14];
  size_t h = 0;
  header[h++] = 0x80 | opcode;
  if (len < 126) {
    header[h++] = 0x80 | (uint8_t)len;
  } else if (len < 65536) {
    header[h++] = 0x80 | 126;
    header[h++] = (len >> 8) & 0xFF;
    header[h++] = len & 0xFF;
  } else {
    header[h++] = 0x80 | 127;
    for (int i = 7; i >= 0; i--) {
      header[h++] = i >= 4 ? 0 : (uint8_t)((len >> (8 * i)) & 0xFF);
    }
  }
  uint8_t mask[4];
  esp_fill_random(mask, sizeof(mask));
  memcpy(header + h, mask, 4);
  h += 4;
  if (c.write(header, h) != h) return false;

  static uint8_t chunk[2048];
  size_t offset = 0;
  while (offset < len) {
    size_t n = len - offset;
    if (n > sizeof(chunk)) n = sizeof(chunk);
    for (size_t i = 0; i < n; i++) chunk[i] = data[offset + i] ^ mask[(offset + i) & 3];
    if (c.write(chunk, n) != n) return false;
    offset += n;
  }
  return true;
}

/** Returns 0 to keep streaming, 1 when the relay asked to stop, -1 on a broken connection. */
static int wsPollIncoming(WiFiClientSecure& c) {
  while (c.available() >= 2) {
    uint8_t head[2];
    if (!wsReadExact(c, head, 2)) return -1;
    uint8_t opcode = head[0] & 0x0F;
    bool masked = head[1] & 0x80;
    uint64_t len = head[1] & 0x7F;
    if (len == 126) {
      uint8_t ext[2];
      if (!wsReadExact(c, ext, 2)) return -1;
      len = ((uint64_t)ext[0] << 8) | ext[1];
    } else if (len == 127) {
      uint8_t ext[8];
      if (!wsReadExact(c, ext, 8)) return -1;
      len = 0;
      for (int i = 0; i < 8; i++) len = (len << 8) | ext[i];
    }
    uint8_t mask[4] = {0, 0, 0, 0};
    if (masked && !wsReadExact(c, mask, 4)) return -1;

    uint8_t payload[125];
    size_t kept = 0;
    uint64_t remaining = len;
    while (remaining > 0) {
      uint8_t tmp[64];
      size_t n = remaining > sizeof(tmp) ? sizeof(tmp) : (size_t)remaining;
      if (!wsReadExact(c, tmp, n)) return -1;
      for (size_t i = 0; i < n; i++) {
        if (kept < sizeof(payload)) {
          payload[kept] = tmp[i] ^ mask[kept & 3];
          kept++;
        }
      }
      remaining -= n;
    }

    if (opcode == 0x8) return -1;
    if (opcode == 0x9) {
      if (!wsSend(c, 0xA, payload, kept)) return -1;
      continue;
    }
    if (opcode == 0x1 && kept == 4 && memcmp(payload, "stop", 4) == 0) return 1;
  }
  return 0;
}

static bool wsConnect(WiFiClientSecure& c, const String& url, const String& deviceId, const String& token) {
  if (!url.startsWith("wss://")) return false;
  String rest = url.substring(6);
  int slash = rest.indexOf('/');
  String hostPort = slash < 0 ? rest : rest.substring(0, slash);
  String path = slash < 0 ? String("/") : rest.substring(slash);
  int colon = hostPort.indexOf(':');
  String host = colon < 0 ? hostPort : hostPort.substring(0, colon);
  uint16_t port = colon < 0 ? 443 : (uint16_t)hostPort.substring(colon + 1).toInt();
  path += path.indexOf('?') < 0 ? "?deviceId=" : "&deviceId=";
  path += deviceId;

  c.setInsecure();
  if (!c.connect(host.c_str(), port)) return false;

  uint8_t rawKey[16];
  esp_fill_random(rawKey, sizeof(rawKey));
  unsigned char key[32];
  size_t keyLen = 0;
  mbedtls_base64_encode(key, sizeof(key) - 1, &keyLen, rawKey, sizeof(rawKey));
  key[keyLen] = 0;

  String request = "GET " + path + " HTTP/1.1\r\n";
  request += "Host: " + host + "\r\n";
  request += "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n";
  request += "Sec-WebSocket-Key: " + String((const char*)key) + "\r\n";
  request += "Authorization: Bearer " + token + "\r\n";
  request += "X-Device-Id: " + deviceId + "\r\n";
  request += "User-Agent: CircuitNexusCam/1.0\r\n\r\n";
  c.print(request);

  unsigned long start = millis();
  while (!c.available()) {
    if (!c.connected() || millis() - start > 10000) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  String status = c.readStringUntil('\n');
  if (status.indexOf(" 101") < 0) {
    status.trim();
    Serial.printf("CircuitNexusCam: relay refused (%s)\n", status.c_str());
    return false;
  }
  while (true) {
    String line = c.readStringUntil('\n');
    if (line.length() <= 1) break;
  }
  return true;
}

static esp_err_t captureHandler(httpd_req_t* req) {
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  esp_err_t res = httpd_resp_send(req, (const char*)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return res;
}

int CircuitNexusCam::initCamera(int xclkHz, bool lowRes) {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = xclkHz;
  config.pixel_format = PIXFORMAT_JPEG;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  bool usePsram = psramFound() && !lowRes;
  if (usePsram) {
    config.frame_size = FRAMESIZE_VGA;
    config.jpeg_quality = 12;
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;
  } else {
    config.frame_size = FRAMESIZE_QVGA;
    config.jpeg_quality = 14;
    config.fb_count = 1;
    config.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("CircuitNexusCam: camera init failed 0x%x (xclk=%d, psram=%d)\n",
                  (int)err, xclkHz, psramFound() ? 1 : 0);
    esp_camera_deinit();
    return (int)err;
  }
  _baseFramesize = usePsram ? FRAMESIZE_VGA : FRAMESIZE_QVGA;
  sensor_t* sensor = esp_camera_sensor_get();
  if (sensor) {
    sensor->set_framesize(sensor, (framesize_t)_baseFramesize);
    sensor->set_brightness(sensor, 0);
    sensor->set_saturation(sensor, 0);
  }
  return 0;
}

bool CircuitNexusCam::begin() {
  // AI Thinker modules on weak USB power or with a loose ribbon often fail at 20 MHz XCLK.
  _initError = initCamera(20000000, false);
  if (_initError != 0) {
    delay(300);
    _initError = initCamera(10000000, true);
  }
  _ready = (_initError == 0);
  if (_ready) {
    Serial.println("CircuitNexusCam: camera ready");
  } else {
    Serial.println("CircuitNexusCam: check camera ribbon, 5V/2A power and Tools > PSRAM: Enabled");
  }
  return _ready;
}

bool CircuitNexusCam::startServer() {
  if (_serverStarted) return true;
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 81;
  config.ctrl_port = 82;
  config.max_uri_handlers = 4;
  if (httpd_start(&s_streamHttpd, &config) != ESP_OK) {
    Serial.println("CircuitNexusCam: httpd start failed");
    return false;
  }
  httpd_uri_t streamUri = {};
  streamUri.uri = "/stream";
  streamUri.method = HTTP_GET;
  streamUri.handler = streamHandler;
  httpd_uri_t captureUri = {};
  captureUri.uri = "/capture";
  captureUri.method = HTTP_GET;
  captureUri.handler = captureHandler;
  httpd_register_uri_handler(s_streamHttpd, &streamUri);
  httpd_register_uri_handler(s_streamHttpd, &captureUri);
  _serverStarted = true;
  refreshStreamUrl();
  Serial.printf("CircuitNexusCam: stream %s\n", _streamUrl.c_str());
  return true;
}

void CircuitNexusCam::refreshStreamUrl() {
  if (WiFi.status() != WL_CONNECTED) return;
  String next = "http://" + WiFi.localIP().toString() + ":81/stream";
  if (next != _streamUrl) {
    _streamUrl = next;
    _urlReady = true;
    _urlResendMs = 30000;
  }
}

void CircuitNexusCam::checkMotion() {
  if (!_ready) return;
  unsigned long now = millis();
  if (now - _lastMotionAt < 400) return;
  _lastMotionAt = now;

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) return;

  static uint8_t lastSample[64];
  static bool hasPrev = false;
  uint8_t sample[64];
  size_t step = fb->len / 64;
  if (step < 1) step = 1;
  for (int i = 0; i < 64; i++) {
    size_t idx = (size_t)i * step;
    sample[i] = (idx < fb->len) ? fb->buf[idx] : 0;
  }
  esp_camera_fb_return(fb);

  bool moving = false;
  if (hasPrev) {
    uint32_t diff = 0;
    for (int i = 0; i < 64; i++) {
      diff += (uint32_t)abs((int)sample[i] - (int)lastSample[i]);
    }
    moving = diff > 1800;
  }
  memcpy(lastSample, sample, sizeof(sample));
  hasPrev = true;

  if (moving != _motion) {
    _motion = moving;
    if (moving) _motionRising = true;
    else _motionFalling = true;
  }
}

void CircuitNexusCam::loop() {
  if (WiFi.status() != WL_CONNECTED) return;
  unsigned long now = millis();
  if (!_ready) {
    if (_streamUrl.length() == 0) {
      char buf[40];
      snprintf(buf, sizeof(buf), "error:camera_init 0x%x", _initError);
      _streamUrl = buf;
      _urlReady = true;
    }
  } else {
    if (!_serverStarted) {
      startServer();
    }
    if (now - _lastUrlAt > 15000) {
      _lastUrlAt = now;
      refreshStreamUrl();
    }
  }
  // A single lost POST (cloud not registered yet, TLS hiccup) must not hide the stream forever.
  if (!_urlReady && _streamUrl.length() > 0 && now - _lastUrlSentAt >= _urlResendMs) {
    _urlReady = true;
    _urlResendMs = min(_urlResendMs * 2, 600000UL);
  }
  if (_ready) {
    checkMotion();
    updateRemote();
  }
}

void CircuitNexusCam::attach(CircuitNexus& cnx) {
  _cnx = &cnx;
}

void CircuitNexusCam::updateRemote() {
  if (!_cnx) return;
  bool wanted = _cnx->camLiveRequested();
  if (wanted) {
    if (!_remoteLock) _remoteLock = xSemaphoreCreateMutex();
    if (!_remoteLock) return;
    if (_remoteUrl != _cnx->camRelayUrl() || _remoteDeviceId != _cnx->deviceId() ||
        _remoteToken != _cnx->authToken()) {
      xSemaphoreTake((SemaphoreHandle_t)_remoteLock, portMAX_DELAY);
      _remoteUrl = _cnx->camRelayUrl();
      _remoteDeviceId = _cnx->deviceId();
      _remoteToken = _cnx->authToken();
      xSemaphoreGive((SemaphoreHandle_t)_remoteLock);
    }
    if (!_remoteTask) {
      TaskHandle_t handle = nullptr;
      // Separate task: cloud polling in loop() blocks ~1 s per TLS request and would stall frames.
      if (xTaskCreatePinnedToCore(remoteTaskEntry, "cnxCamRelay", 12288, this, 1, &handle, 0) == pdPASS) {
        _remoteTask = handle;
      }
    }
  }
  _remoteWanted = wanted;
}

void CircuitNexusCam::remoteTaskEntry(void* arg) {
  static_cast<CircuitNexusCam*>(arg)->remoteTaskLoop();
}

void CircuitNexusCam::remoteTaskLoop() {
  WiFiClientSecure client;
  unsigned long lastAttempt = 0;
  unsigned long lastFrame = 0;
  unsigned long pausedUntil = 0;

  auto disconnect = [&](const char* reason) {
    if (client.connected()) wsSend(client, 0x8, nullptr, 0);
    client.stop();
    if (_remoteConnected) {
      _remoteConnected = false;
      sensor_t* sensor = esp_camera_sensor_get();
      if (sensor) sensor->set_framesize(sensor, (framesize_t)_baseFramesize);
      Serial.printf("CircuitNexusCam: remote stream stopped (%s)\n", reason);
    }
  };

  for (;;) {
    bool wanted = _remoteWanted && WiFi.status() == WL_CONNECTED && (long)(millis() - pausedUntil) >= 0;
    if (!wanted) {
      if (_remoteConnected) disconnect("idle");
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }

    if (!_remoteConnected) {
      if (lastAttempt != 0 && millis() - lastAttempt < REMOTE_RETRY_MS) {
        vTaskDelay(pdMS_TO_TICKS(250));
        continue;
      }
      lastAttempt = millis();
      xSemaphoreTake((SemaphoreHandle_t)_remoteLock, portMAX_DELAY);
      String url = _remoteUrl;
      String deviceId = _remoteDeviceId;
      String token = _remoteToken;
      xSemaphoreGive((SemaphoreHandle_t)_remoteLock);
      if (wsConnect(client, url, deviceId, token)) {
        _remoteConnected = true;
        sensor_t* sensor = esp_camera_sensor_get();
        if (sensor) sensor->set_framesize(sensor, FRAMESIZE_QVGA);
        Serial.println("CircuitNexusCam: remote stream started");
      } else {
        client.stop();
        Serial.println("CircuitNexusCam: relay connect failed, retrying");
      }
      continue;
    }

    int incoming = wsPollIncoming(client);
    if (incoming != 0 || !client.connected()) {
      disconnect(incoming == 1 ? "relay stop" : "connection lost");
      if (incoming == 1) pausedUntil = millis() + REMOTE_STOP_COOLDOWN_MS;
      continue;
    }

    unsigned long now = millis();
    if (now - lastFrame >= REMOTE_FRAME_INTERVAL_MS) {
      lastFrame = now;
      camera_fb_t* fb = esp_camera_fb_get();
      if (fb) {
        bool sent = wsSend(client, 0x2, fb->buf, fb->len);
        esp_camera_fb_return(fb);
        if (!sent) {
          disconnect("send failed");
          continue;
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

bool CircuitNexusCam::consumeMotionRising() {
  bool value = _motionRising;
  _motionRising = false;
  return value;
}

bool CircuitNexusCam::consumeMotionFalling() {
  bool value = _motionFalling;
  _motionFalling = false;
  return value;
}

bool CircuitNexusCam::consumeUrlReady() {
  bool value = _urlReady;
  _urlReady = false;
  if (value) _lastUrlSentAt = millis();
  return value;
}

String CircuitNexusCam::streamUrl() const {
  return _streamUrl;
}

#else

bool CircuitNexusCam::begin() { return false; }
void CircuitNexusCam::loop() {}
void CircuitNexusCam::attach(CircuitNexus&) {}
bool CircuitNexusCam::consumeMotionRising() { return false; }
bool CircuitNexusCam::consumeMotionFalling() { return false; }
bool CircuitNexusCam::consumeUrlReady() { return false; }
String CircuitNexusCam::streamUrl() const { return ""; }

#endif
