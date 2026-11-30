#include "touch.h"

#include <Preferences.h>
#include <SPI.h>
#include <XPT2046_Touchscreen.h>

#include "config.h"

namespace touch {

// panel_x = a*rx + b*ry + c,  panel_y = d*rx + e*ry + f  (panel = rotation 0)
struct Cal {
  float a, b, c, d, e, f;
};

static SPIClass s_spi(VSPI);
static XPT2046_Touchscreen s_ts(PIN_TOUCH_CS);  // polled; the IRQ line is not needed
static Preferences s_prefs;

// Rough guess used until the user calibrates.
static Cal s_cal = {240.0f / 3500.0f, 0, -20.0f, 0, 320.0f / 3500.0f, -27.0f};
static bool s_hasCal = false;
static uint8_t s_rot = 0;

// Gesture state
static bool s_down = false;
static uint8_t s_downCount = 0;
static bool s_longFired = false;
static int16_t s_startX, s_startY, s_curX, s_curY;
static uint32_t s_startMs = 0, s_lastSeenMs = 0;
static Event s_injected = {Gesture::None, 0, 0, true};

static const uint32_t LONG_PRESS_MS = 650;
static const uint32_t RELEASE_MS = 60;
static const int SWIPE_PX = 50;
static const int LONG_PRESS_SLOP_PX = 20;

void begin(uint8_t rotation) {
  s_rot = rotation;
  s_spi.begin(PIN_TOUCH_CLK, PIN_TOUCH_MISO, PIN_TOUCH_MOSI, PIN_TOUCH_CS);
  s_ts.begin(s_spi);
  s_ts.setRotation(0);  // fixed: the affine calibration handles orientation

  s_prefs.begin("touch", true);
  if (s_prefs.getBytesLength("cal") == sizeof(Cal)) {
    s_prefs.getBytes("cal", &s_cal, sizeof(Cal));
    s_hasCal = true;
  }
  s_prefs.end();
}

void setRotation(uint8_t rotation) { s_rot = rotation; }

bool hasCalibration() { return s_hasCal; }

static void flipIfRotated(int16_t &x, int16_t &y) {
  if (s_rot == 2) {
    x = SCREEN_W - 1 - x;
    y = SCREEN_H - 1 - y;
  }
}

bool calibrate(const int16_t raw[3][2], const int16_t screen[3][2]) {
  // Convert targets to panel coordinates so the result works in either rotation.
  float X[3], Y[3];
  for (int i = 0; i < 3; i++) {
    int16_t x = screen[i][0], y = screen[i][1];
    flipIfRotated(x, y);
    X[i] = x;
    Y[i] = y;
  }
  const float x0 = raw[0][0], y0 = raw[0][1];
  const float x1 = raw[1][0], y1 = raw[1][1];
  const float x2 = raw[2][0], y2 = raw[2][1];
  const float det = (x0 - x2) * (y1 - y2) - (x1 - x2) * (y0 - y2);
  if (fabsf(det) < 1000.0f) return false;  // points (nearly) collinear: bad readings

  Cal c;
  c.a = ((X[0] - X[2]) * (y1 - y2) - (X[1] - X[2]) * (y0 - y2)) / det;
  c.b = ((x0 - x2) * (X[1] - X[2]) - (X[0] - X[2]) * (x1 - x2)) / det;
  c.c = X[0] - c.a * x0 - c.b * y0;
  c.d = ((Y[0] - Y[2]) * (y1 - y2) - (Y[1] - Y[2]) * (y0 - y2)) / det;
  c.e = ((x0 - x2) * (Y[1] - Y[2]) - (Y[0] - Y[2]) * (x1 - x2)) / det;
  c.f = Y[0] - c.d * x0 - c.e * y0;

  s_cal = c;
  s_hasCal = true;
  s_prefs.begin("touch", false);
  s_prefs.putBytes("cal", &s_cal, sizeof(Cal));
  s_prefs.end();
  return true;
}

void clearCalibration() {
  s_hasCal = false;
  s_prefs.begin("touch", false);
  s_prefs.remove("cal");
  s_prefs.end();
}

bool readRaw(int16_t &rx, int16_t &ry) {
  if (!s_ts.touched()) return false;
  const TS_Point p = s_ts.getPoint();
  rx = p.x;
  ry = p.y;
  return true;
}

bool read(int16_t &x, int16_t &y) {
  int16_t rx, ry;
  if (!readRaw(rx, ry)) return false;
  float px = s_cal.a * rx + s_cal.b * ry + s_cal.c;
  float py = s_cal.d * rx + s_cal.e * ry + s_cal.f;
  x = (int16_t)constrain(lroundf(px), 0L, (long)SCREEN_W - 1);
  y = (int16_t)constrain(lroundf(py), 0L, (long)SCREEN_H - 1);
  flipIfRotated(x, y);
  return true;
}

bool isDown() { return s_down; }

void position(int16_t &x, int16_t &y) {
  x = s_curX;
  y = s_curY;
}

void inject(Gesture g, int16_t x, int16_t y) { s_injected = {g, x, y, true}; }

Event poll() {
  Event ev = {Gesture::None, 0, 0, false};
  if (s_injected.g != Gesture::None) {
    ev = s_injected;
    s_injected.g = Gesture::None;
    return ev;
  }

  const uint32_t now = millis();
  int16_t x, y;
  if (read(x, y)) {
    s_lastSeenMs = now;
    if (!s_down) {
      // Two consecutive readings before we believe a press (rejects spikes).
      if (++s_downCount >= 2) {
        s_down = true;
        s_longFired = false;
        s_startX = s_curX = x;
        s_startY = s_curY = y;
        s_startMs = now;
      }
    } else {
      s_curX = x;
      s_curY = y;
      const int moved = abs(s_curX - s_startX) + abs(s_curY - s_startY);
      if (!s_longFired && now - s_startMs > LONG_PRESS_MS && moved < LONG_PRESS_SLOP_PX) {
        s_longFired = true;
        ev = {Gesture::LongPress, s_startX, s_startY, false};
      }
    }
  } else {
    s_downCount = 0;
    if (s_down && now - s_lastSeenMs > RELEASE_MS) {
      s_down = false;
      const int dx = s_curX - s_startX, dy = s_curY - s_startY;
      if (abs(dx) > SWIPE_PX || abs(dy) > SWIPE_PX) {
        if (abs(dx) > abs(dy)) {
          ev = {dx > 0 ? Gesture::SwipeRight : Gesture::SwipeLeft, s_startX, s_startY, false};
        } else {
          ev = {dy > 0 ? Gesture::SwipeDown : Gesture::SwipeUp, s_startX, s_startY, false};
        }
      } else if (!s_longFired) {
        ev = {Gesture::Tap, s_startX, s_startY, false};
      }
    }
  }
  return ev;
}

}  // namespace touch
