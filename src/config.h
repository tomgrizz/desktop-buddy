// Board wiring and shared constants for the LCDWIKI / ELEGOO E32R28T.
#pragma once
#include <Arduino.h>

#define FW_VERSION "0.2.0"

// Serial link to the PC bridge. Keep in sync with monitor_speed in platformio.ini
// and DEFAULT_BAUD in bridge/serial_link.py.
constexpr uint32_t LINK_BAUD = 460800;

// Display (ILI9341 on HSPI; SPI pins are set in platformio.ini build flags)
constexpr int SCREEN_W = 240;
constexpr int SCREEN_H = 320;
constexpr int STAGE_H = 160;       // top: the buddy. Below: stats / speech bubble / menus
constexpr int PIN_BACKLIGHT = 21;  // active HIGH

// Resistive touch (XPT2046 on its own VSPI bus)
constexpr int PIN_TOUCH_CLK = 25;
constexpr int PIN_TOUCH_MISO = 39;
constexpr int PIN_TOUCH_MOSI = 32;
constexpr int PIN_TOUCH_CS = 33;

// RGB LED, common anode (LOW = on)
constexpr int PIN_LED_R = 22;
constexpr int PIN_LED_G = 16;
constexpr int PIN_LED_B = 17;

// Audio amplifier enable (LOW = enabled). No speaker fitted, so it stays off.
constexpr int PIN_AMP_EN = 4;

constexpr int PIN_BOOT_BTN = 0;  // LOW when pressed

// LEDC PWM channels (all 5 kHz, 8 bit)
constexpr int LEDC_CH_BL = 0;
constexpr int LEDC_CH_R = 2;
constexpr int LEDC_CH_G = 3;
constexpr int LEDC_CH_B = 4;
constexpr int LEDC_FREQ = 5000;
constexpr int LEDC_BITS = 8;

// A countdown that stays correct when millis() wraps (every 49.7 days).
struct Timeout {
  uint32_t start = 0, len = 0;
  void set(uint32_t now, uint32_t ms) {
    start = now;
    len = ms;
  }
  void clear() { len = 0; }
  bool active(uint32_t now) {
    if (len && now - start >= len) len = 0;
    return len != 0;
  }
};
