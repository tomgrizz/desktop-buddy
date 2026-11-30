#include "gfx.h"
#include "theme.h"

namespace gfx {

static TFT_eSPI s_tft;
static TFT_eSprite s_strip(&s_tft);
static uint16_t s_dirty = 0;
static int s_bandY0 = 0;
static uint8_t s_blNow = 0, s_blTarget = 0;
static uint32_t s_blLastMs = 0;

bool begin(uint8_t rotation) {
  // Backlight stays off until the first frame is on the panel.
  ledcSetup(LEDC_CH_BL, LEDC_FREQ, LEDC_BITS);
  ledcAttachPin(PIN_BACKLIGHT, LEDC_CH_BL);
  ledcWrite(LEDC_CH_BL, 0);

  s_tft.init();
  s_tft.setRotation(rotation);
  s_tft.fillScreen(theme::BG);

  s_strip.setColorDepth(16);
  if (s_strip.createSprite(SCREEN_W, BAND_H) == nullptr) return false;
  invalidateAll();
  return true;
}

void setRotation(uint8_t rotation) {
  s_tft.setRotation(rotation);
  invalidateAll();
}

void setBacklight(uint8_t level, bool fade) {
  s_blTarget = level;
  if (!fade) {
    s_blNow = level;
    ledcWrite(LEDC_CH_BL, level);
  }
}

void tick(uint32_t nowMs) {
  if (s_blNow == s_blTarget || nowMs - s_blLastMs < 8) return;
  s_blLastMs = nowMs;
  // Proportional steps look even to the eye (brightness perception is roughly logarithmic).
  const int step = max(1, s_blNow / 24);
  if (s_blNow < s_blTarget) {
    s_blNow = (uint8_t)min((int)s_blTarget, s_blNow + step);
  } else {
    s_blNow = (uint8_t)max((int)s_blTarget, s_blNow - step);
  }
  ledcWrite(LEDC_CH_BL, s_blNow);
}

Gfx &strip() { return s_strip; }
int bandY0() { return s_bandY0; }
int bandY1() { return s_bandY0 + BAND_H; }

uint16_t mix(uint16_t a, uint16_t b, uint8_t t) {
  const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  const int r = ar + ((br - ar) * t + 127) / 255;
  const int g = ag + ((bg - ag) * t + 127) / 255;
  const int bl = ab + ((bb - ab) * t + 127) / 255;
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

void invalidate(int y0, int y1) {
  if (y0 < 0) y0 = 0;
  if (y1 > SCREEN_H) y1 = SCREEN_H;
  if (y1 <= y0) return;
  for (int b = y0 / BAND_H; b <= (y1 - 1) / BAND_H; b++) s_dirty |= (uint16_t)(1u << b);
}

void invalidateAll() { s_dirty = (uint16_t)((1u << BAND_COUNT) - 1); }

bool dirty() { return s_dirty != 0; }

static void renderBand(int band, DrawFn draw) {
  const int y0 = band * BAND_H;
  s_bandY0 = y0;
  // Datum at -y0: drawing at screen (x, y) lands on strip row (y - y0), and
  // anything outside the strip is clipped.
  s_strip.resetViewport();
  s_strip.setViewport(0, -y0, SCREEN_W, SCREEN_H, true);
  s_strip.fillRect(0, y0, SCREEN_W, BAND_H, theme::BG);
  draw(s_strip, y0, y0 + BAND_H);
}

void flush(DrawFn draw) {
  const uint16_t todo = s_dirty;
  s_dirty = 0;
  for (int b = 0; b < BAND_COUNT; b++) {
    if (!(todo & (1u << b))) continue;
    renderBand(b, draw);
    s_strip.pushSprite(0, b * BAND_H);
  }
}

// Streaming base64 encoder with a small output buffer.
class Base64Out {
 public:
  explicit Base64Out(Stream &out) : _out(out) {}

  void put(uint8_t byte) {
    _in[_n++] = byte;
    if (_n == 3) emit();
  }

  void finish() {
    if (_n) emit();
    flushBuf();
  }

 private:
  void emit() {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const uint8_t b0 = _in[0], b1 = _n > 1 ? _in[1] : 0, b2 = _n > 2 ? _in[2] : 0;
    _buf[_len++] = T[b0 >> 2];
    _buf[_len++] = T[((b0 & 0x03) << 4) | (b1 >> 4)];
    _buf[_len++] = _n > 1 ? T[((b1 & 0x0F) << 2) | (b2 >> 6)] : '=';
    _buf[_len++] = _n > 2 ? T[b2 & 0x3F] : '=';
    _n = 0;
    if (_len > sizeof(_buf) - 4) flushBuf();
  }

  void flushBuf() {
    if (_len) _out.write((const uint8_t *)_buf, _len);
    _len = 0;
  }

  Stream &_out;
  uint8_t _in[3];
  uint8_t _n = 0;
  char _buf[512];
  size_t _len = 0;
};

void screenshot(DrawFn draw, Stream &out) {
  const int count = SCREEN_W * BAND_H;
  for (int b = 0; b < BAND_COUNT; b++) {
    renderBand(b, draw);
    out.printf("{\"t\":\"shot\",\"band\":%d,\"of\":%d,\"w\":%d,\"h\":%d,\"data\":\"", b, BAND_COUNT,
               SCREEN_W, BAND_H);
    // Run-length encoding: [run 1..255][colour high byte][colour low byte].
    // The sprite stores RGB565 byte-swapped, so the low stored byte is the high colour byte.
    const uint16_t *px = (const uint16_t *)s_strip.getPointer();
    Base64Out enc(out);
    int i = 0;
    while (i < count) {
      const uint16_t stored = px[i];
      int run = 1;
      while (i + run < count && run < 255 && px[i + run] == stored) run++;
      enc.put((uint8_t)run);
      enc.put((uint8_t)(stored & 0xFF));
      enc.put((uint8_t)(stored >> 8));
      i += run;
    }
    enc.finish();
    out.print("\"}\n");
  }
}

}  // namespace gfx
