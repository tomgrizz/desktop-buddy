// Onboard RGB status LED (common anode, PWM, brightness-limited).
#pragma once
#include <Arduino.h>

namespace led {

void begin();
void set(uint8_t r, uint8_t g, uint8_t b);                       // steady colour
void pulse(uint8_t r, uint8_t g, uint8_t b, uint16_t periodMs);  // slow breathing
void off();
void tick();  // call once per loop

}  // namespace led
