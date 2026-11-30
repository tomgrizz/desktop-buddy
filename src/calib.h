// Three-point touch calibration screen.
#pragma once
#include "gfx.h"

namespace calib {

void start();
bool active();
void tick(uint32_t nowMs);
void draw(Gfx &g, int y0, int y1);

}  // namespace calib
