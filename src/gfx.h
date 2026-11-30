// Banded renderer. The screen is composed in 240x40 strips so a full-colour,
// flicker-free frame fits in 19 KB of RAM. Draw functions use normal screen
// coordinates; the strip's viewport shifts them into place.
#pragma once
#include <TFT_eSPI.h>
#include "config.h"

typedef TFT_eSprite Gfx;

// Draw everything that intersects rows [y0, y1). Coordinates are screen space.
typedef void (*DrawFn)(Gfx &g, int y0, int y1);

namespace gfx {

constexpr int BAND_H = 40;
constexpr int BAND_COUNT = SCREEN_H / BAND_H;

bool begin(uint8_t rotation);        // false if the strip could not be allocated
void setRotation(uint8_t rotation);  // 0 or 2 (portrait, either way up)

void setBacklight(uint8_t level, bool fade = true);  // 0..255
void tick(uint32_t nowMs);                           // advances the backlight fade

void invalidate(int y0, int y1);     // mark rows [y0, y1) as needing a redraw
void invalidateAll();
bool dirty();
void flush(DrawFn draw);             // re-render and push dirty bands

// Render every band and write it to `out` as JSON lines (RLE + base64) instead
// of to the panel. Lets the PC capture exactly what the firmware drew.
void screenshot(DrawFn draw, Stream &out);

Gfx &strip();                        // the strip sprite (for measuring text outside a draw)
int bandY0();                        // rows of the band being drawn right now
int bandY1();

inline bool overlaps(int y, int h, int y0, int y1) { return y < y1 && y + h > y0; }
inline bool visible(int y, int h) { return overlaps(y, h, bandY0(), bandY1()); }

// Blend two RGB565 colours: t = 0 gives a, t = 255 gives b.
uint16_t mix(uint16_t a, uint16_t b, uint8_t t);

}  // namespace gfx
