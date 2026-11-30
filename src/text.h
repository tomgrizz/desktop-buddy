// Anti-aliased text (Noto Sans Bold, 15 px and 36 px) drawn into the render strip.
#pragma once
#include "gfx.h"

namespace text {

enum Font : uint8_t { SMALL = 0, BIG = 1 };

// Draws with transparent background (edges blend with whatever is underneath).
// Skips the work entirely when the text is outside the band being rendered.
void draw(Gfx &g, Font font, const char *s, int x, int y, uint16_t colour, uint8_t datum = TL_DATUM);

int width(Font font, const char *s);
int lineHeight(Font font);

}  // namespace text
