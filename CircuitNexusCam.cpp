#include "CircuitNexusCam.h"

#if defined(ESP32)
#include <WiFi.h>
#include "esp_camera.h"
#include "esp_http_server.h"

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
  sensor_t* sensor = esp_camera_sensor_get();
  if (sensor) {
    sensor->set_framesize(sensor, usePsram ? FRAMESIZE_VGA : FRAMESIZE_QVGA);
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
  if (_ready) checkMotion();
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
bool CircuitNexusCam::consumeMotionRising() { return false; }
bool CircuitNexusCam::consumeMotionFalling() { return false; }
bool CircuitNexusCam::consumeUrlReady() { return false; }
String CircuitNexusCam::streamUrl() const { return ""; }

#endif
