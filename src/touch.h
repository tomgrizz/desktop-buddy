// XPT2046 resistive touch: calibrated coordinates plus tap / long-press / swipe detection.
#pragma once
#include <Arduino.h>

namespace touch {

enum class Gesture : uint8_t { None, Tap, LongPress, SwipeLeft, SwipeRight, SwipeUp, SwipeDown };

struct Event {
  Gesture g;
  int16_t x;  // where the touch started, screen coordinates
  int16_t y;
  bool simulated;  // injected over serial rather than a real touch
};

void begin(uint8_t rotation);
void setRotation(uint8_t rotation);  // 0 or 2, must match the display

bool hasCalibration();
// Solve and store the raw->panel mapping from three raw readings taken at three
// known points given in *screen* coordinates (current rotation).
bool calibrate(const int16_t raw[3][2], const int16_t screen[3][2]);
void clearCalibration();

bool readRaw(int16_t &rx, int16_t &ry);  // true while pressed
bool read(int16_t &x, int16_t &y);       // true while pressed; screen coordinates

bool isDown();                           // debounced state from the last poll()
void position(int16_t &x, int16_t &y);   // last position seen while down

Event poll();                            // call once per loop
void inject(Gesture g, int16_t x, int16_t y);  // simulated gesture (testing over serial)

}  // namespace touch
