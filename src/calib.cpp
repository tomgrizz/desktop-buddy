#include "calib.h"

#include "text.h"
#include "theme.h"
#include "touch.h"

namespace calib {

static const int16_t TARGETS[3][2] = {{30, 40}, {210, 160}, {60, 290}};
static const int SETTLE = 4;    // readings ignored after first contact
static const int AVERAGE = 16;  // readings averaged per target

static bool s_active = false;
static bool s_failed = false;
static bool s_waitRelease = false;
static int s_index = 0;
static int16_t s_raw[3][2];
static int32_t s_sumX = 0, s_sumY = 0;
static int s_samples = 0;
static uint32_t s_lastPressMs = 0, s_lastSampleMs = 0;

void start() {
  s_active = true;
  s_index = 0;
  s_samples = 0;
  s_sumX = s_sumY = 0;
  s_waitRelease = true;  // ignore a finger that is already down
  s_lastPressMs = millis();
  gfx::invalidateAll();
}

bool active() { return s_active; }

void tick(uint32_t now) {
  if (!s_active || now - s_lastSampleMs < 5) return;
  s_lastSampleMs = now;

  int16_t rx, ry;
  const bool pressed = touch::readRaw(rx, ry);
  if (pressed) s_lastPressMs = now;

  if (s_waitRelease) {
    if (now - s_lastPressMs > 200) s_waitRelease = false;
    return;
  }
  if (!pressed) {
    s_samples = 0;
    s_sumX = s_sumY = 0;
    return;
  }

  s_samples++;
  if (s_samples > SETTLE) {
    s_sumX += rx;
    s_sumY += ry;
  }
  if (s_samples < SETTLE + AVERAGE) return;

  s_raw[s_index][0] = (int16_t)(s_sumX / AVERAGE);
  s_raw[s_index][1] = (int16_t)(s_sumY / AVERAGE);
  s_samples = 0;
  s_sumX = s_sumY = 0;
  s_waitRelease = true;
  s_index++;

  if (s_index == 3) {
    if (touch::calibrate(s_raw, TARGETS)) {
      s_failed = false;
      s_active = false;
    } else {
      s_failed = true;
      s_index = 0;
    }
  }
  gfx::invalidateAll();
}

void draw(Gfx &g, int y0, int y1) {
  text::draw(g, text::SMALL, "Touch calibration", SCREEN_W / 2, 110, theme::TEXT, TC_DATUM);
  text::draw(g, text::SMALL, "Press the centre of the cross", SCREEN_W / 2, 200, theme::TEXT_DIM, TC_DATUM);
  char buf[16];
  snprintf(buf, sizeof(buf), "%d of 3", min(s_index + 1, 3));
  text::draw(g, text::SMALL, buf, SCREEN_W / 2, 222, theme::TEXT_DIM, TC_DATUM);
  if (s_failed) {
    text::draw(g, text::SMALL, "That did not work - try again", SCREEN_W / 2, 250, theme::AMBER, TC_DATUM);
  }
  if (s_index < 3) {
    const int x = TARGETS[s_index][0], y = TARGETS[s_index][1];
    g.drawFastHLine(x - 14, y, 29, theme::GREEN);
    g.drawFastVLine(x, y - 14, 29, theme::GREEN);
    g.drawCircle(x, y, 8, theme::GREEN);
  }
}

}  // namespace calib
