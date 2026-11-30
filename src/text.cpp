#include "text.h"

// Noto Sans Bold, pre-rendered for TFT_eSPI (shipped with the library's examples).
// Noto is licensed under the SIL Open Font License 1.1.
#include "fonts/NotoSansBold15.h"
#include "fonts/NotoSansBold36.h"

namespace text {

static int8_t s_loaded = -1;

// The strip holds one font at a time; swap only when needed.
static void use(Font font) {
  if (s_loaded == (int8_t)font) return;
  Gfx &g = gfx::strip();
  if (s_loaded >= 0) g.unloadFont();
  g.loadFont(font == BIG ? NotoSansBold36 : NotoSansBold15);
  s_loaded = (int8_t)font;
}

int lineHeight(Font font) { return font == BIG ? 36 : 19; }

int width(Font font, const char *s) {
  use(font);
  return gfx::strip().textWidth(s);
}

void draw(Gfx &g, Font font, const char *s, int x, int y, uint16_t colour, uint8_t datum) {
  // Vertical extent of the line box for this datum, with a little slack.
  const int h = font == BIG ? 44 : 22;
  int top = y;
  if (datum == ML_DATUM || datum == MC_DATUM || datum == MR_DATUM) top = y - h / 2;
  if (datum == BL_DATUM || datum == BC_DATUM || datum == BR_DATUM) top = y - h;
  if (!gfx::visible(top - 2, h + 4)) return;

  use(font);
  g.setTextDatum(datum);
  g.setTextColor(colour, colour);  // same fg/bg = transparent, blends with the pixels below
  g.drawString(s, x, y);
}

}  // namespace text
