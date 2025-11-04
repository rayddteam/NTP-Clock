
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <Wire.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include <esp_sntp.h>

#include <U8g2lib.h>

#define STRINGIFY(x) #x
constexpr char WIFI_SSID[] = STRINGIFY(ENVS_WIFI_SSID);
constexpr char WIFI_PASS[] = STRINGIFY(ENVS_WIFI_PASSWORD);

constexpr char TZ_STRING[] = "EET-2EEST,M3.5.0/3,M10.5.0/4";

constexpr char NTP1[] = "pool.ntp.org";
constexpr char NTP2[] = "time.google.com";
constexpr char NTP3[] = "time.windows.com";

constexpr int OLED_I2C_SDA = 5;
constexpr int OLED_I2C_SCL = 6;

constexpr int SCREEN_W = 72;
constexpr int SCREEN_H = 40;

U8G2_SSD1306_72X40_ER_F_HW_I2C u8g2(U8G2_R2, U8X8_PIN_NONE);
constexpr char DEFAULT_CONTRAST = 1;

RTC_DATA_ATTR uint32_t lastSyncEpoch = 0;
RTC_DATA_ATTR uint8_t  lastNtpOkFlag = 0;

constexpr uint32_t SYNC_PERIOD_MINS = 30;
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 10000;
constexpr uint32_t TIME_SYNC_TIMEOUT_MS    = 15000;

char prevBuf[6];

static const uint8_t* FONTS[] = {
  u8g2_font_logisoso32_tf,
  u8g2_font_logisoso28_tf,
  u8g2_font_logisoso24_tf,
  u8g2_font_logisoso22_tf,
  u8g2_font_logisoso20_tf,
  u8g2_font_helvB18_tf,
  u8g2_font_helvB14_tf
};

void drawCenteredTop(const String& s, int y) {
  int w = u8g2.getUTF8Width(s.c_str());
  int x = (SCREEN_W - w) / 2;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  u8g2.drawUTF8(x, y, s.c_str());
}

const uint8_t* selectMaxFontFor(const char* sample) {
  u8g2.setFontMode(1);
  for (auto f : FONTS) {
    u8g2.setFont(f);
    int w = u8g2.getUTF8Width(sample);
    int h = u8g2.getMaxCharHeight();
    if (w <= SCREEN_W && h <= SCREEN_H) return f;
  }
  return u8g2_font_6x12_tf;
}

bool wifiConnect() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - t0) < WIFI_CONNECT_TIMEOUT_MS) {
    delay(100);
  }
  return WiFi.status() == WL_CONNECTED;
}

void wifiOff() {
  WiFi.disconnect(true, true);
  WiFi.mode(WIFI_OFF);
  esp_wifi_stop();
}

bool doNtpSync() {
  struct tm tmNow;
  time_t now;
  uint32_t t0;
  
  t0 = millis();
  configTzTime(TZ_STRING, NTP1, NTP2, NTP3);
  while ((millis() - t0) < TIME_SYNC_TIMEOUT_MS) {
    if (getLocalTime(&tmNow, 1000)) {
      if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
        lastNtpOkFlag = 1;
        lastSyncEpoch = (uint32_t)time(nullptr);
        return true;
      }
    }
  }
  lastNtpOkFlag = 0;
  return false;
}

uint32_t secondsToNextMinute(const struct tm& tmNow) {
  int sec;

  sec = tmNow.tm_sec;
  return (sec == 0) ? 60 : (60 - sec);
}

void drawPage(const struct tm& tmNow, bool date) {
  char sep, timeBuf[6];
  int y;

  if (date) {
    sep = lastNtpOkFlag ? ':' : '.';
    snprintf(timeBuf, sizeof(timeBuf), "%02d%c%02d", tmNow.tm_hour, sep, tmNow.tm_min);
  } else {
    strcpy(timeBuf, "--:--");
  }

  // Any update?
  if (strncmp(timeBuf, prevBuf, 5) == 0)
    return;

  strcpy(prevBuf, timeBuf);
 
  Wire.begin(OLED_I2C_SDA, OLED_I2C_SCL);
  u8g2.begin();
  u8g2.setContrast(DEFAULT_CONTRAST);

  u8g2.setFontPosTop();
  u8g2.setFont(selectMaxFontFor("88:88"));
  
  u8g2.clearBuffer();

  y = (SCREEN_H - u8g2.getMaxCharHeight()) / 2;
  if (y < 0) y = 0;

  drawCenteredTop(String(timeBuf), y);

  u8g2.sendBuffer();
  u8g2.setPowerSave(0); // Leave the screen to be on.
}

void setup() {
  uint32_t secToNext = 60;
  bool needNtp = false;
  struct tm tmNow;
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, 0);

  setenv("TZ", TZ_STRING, 1);
  tzset();

  bool haveRTC = getLocalTime(&tmNow, 250);
  // Update screen for the case NTP will take longer.
  drawPage(tmNow, haveRTC);

  time_t nowEpoch = time(nullptr);
  if (!haveRTC || nowEpoch <= 1000) needNtp = true;
  else if (lastSyncEpoch == 0) needNtp = true;
  else if (((uint32_t)nowEpoch - lastSyncEpoch) >= (SYNC_PERIOD_MINS * 60U)) needNtp = true;

  if (needNtp) {
    if (wifiConnect()) {
      doNtpSync();
      wifiOff();
    } else {
      lastNtpOkFlag = 0;
    }
  }

  if (getLocalTime(&tmNow, 250)) {
    drawPage(tmNow, true);
    secToNext = secondsToNextMinute(tmNow);
    if (secToNext < 5) secToNext += 60;
  } else {
    drawPage(tmNow, false);
  }
  
  esp_sleep_enable_timer_wakeup((uint64_t)secToNext * 1000000ULL);
  digitalWrite(LED_BUILTIN, 1);
  esp_deep_sleep_start();
}

void loop() { }
