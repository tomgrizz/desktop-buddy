#include "led.h"

#include "config.h"

namespace led {

// The bare LED is harsh at full power; cap it so it reads as a glow.
static const uint16_t MAX_LEVEL = 110;  // out of 255

static uint8_t s_r = 0, s_g = 0, s_b = 0;
static uint16_t s_period = 0;
static uint32_t s_lastTick = 0;

static void writeChannel(int ch, uint8_t value, uint16_t scale /*0..255*/) {
  // Gamma ~2, brightness cap, then invert because LOW = on.
  uint32_t v = (uint32_t)value * value / 255;
  v = v * scale / 255;
  v = v * MAX_LEVEL / 255;
  ledcWrite(ch, 255 - v);
}

static void apply(uint16_t scale) {
  writeChannel(LEDC_CH_R, s_r, scale);
  writeChannel(LEDC_CH_G, s_g, scale);
  writeChannel(LEDC_CH_B, s_b, scale);
}

void begin() {
  const int pins[3] = {PIN_LED_R, PIN_LED_G, PIN_LED_B};
  const int chans[3] = {LEDC_CH_R, LEDC_CH_G, LEDC_CH_B};
  for (int i = 0; i < 3; i++) {
    pinMode(pins[i], OUTPUT);
    digitalWrite(pins[i], HIGH);  // off before PWM takes over
    ledcSetup(chans[i], LEDC_FREQ, LEDC_BITS);
    ledcWrite(chans[i], 255);
    ledcAttachPin(pins[i], chans[i]);
  }
}

void set(uint8_t r, uint8_t g, uint8_t b) {
  s_r = r;
  s_g = g;
  s_b = b;
  s_period = 0;
  apply(255);
}

void pulse(uint8_t r, uint8_t g, uint8_t b, uint16_t periodMs) {
  s_r = r;
  s_g = g;
  s_b = b;
  s_period = periodMs;
}

void off() { set(0, 0, 0); }

void tick() {
  if (!s_period) return;
  const uint32_t now = millis();
  if (now - s_lastTick < 20) return;
  s_lastTick = now;
  // Raised cosine between 15% and 100%.
  const float phase = (float)(now % s_period) / s_period;
  const float level = 0.15f + 0.85f * (0.5f - 0.5f * cosf(phase * 2.0f * PI));
  apply((uint16_t)(level * 255.0f));
}

}  // namespace led
