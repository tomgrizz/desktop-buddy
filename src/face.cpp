#include "face.h"

#include "text.h"
#include "theme.h"

namespace face {

using theme::rgb;

namespace {

const int BX = 136;       // body centre: the tail takes up the room on the left
const int GROUND = 148;   // the seabed
const float BODY_W = 124, BODY_H = 86;
const int BODY_R = 40;    // corner radius of the body
const int FACE_DX = 12;   // the face sits towards the nose (the fish looks right)
const int EYE_GAP = 23;   // half the distance between the eyes
const float FLOAT_H = 10; // how far it hovers above the seabed

const uint16_t EYE = rgb(20, 24, 38);
const uint16_t MOUTH = rgb(64, 26, 44);
const uint16_t TONGUE = rgb(240, 120, 130);
const uint16_t BLUSH = rgb(255, 120, 140);
const uint16_t FLOOR = rgb(206, 221, 231);
const uint16_t WEED = rgb(140, 204, 176);
const uint16_t DROP = rgb(64, 156, 240);
const uint16_t HEART = rgb(240, 84, 124);
const uint16_t BUBBLE_RING = rgb(104, 166, 204);
const uint16_t BUBBLE_FILL = rgb(250, 253, 255);
const uint16_t PURPLE = rgb(150, 96, 230);

// ---- pose ------------------------------------------------------------------

struct Pose {
  float eyeOpen;     // 0 closed .. 1 open
  float eyeSmile;    // > 0.5 draws happy arcs instead of eyes
  float lookX, lookY;
  float lid;         // 0..1 flat upper lid (drowsy)
  float brow;        // -1 worried .. +1 cross
  float mouthCurve;  // -1 frown .. +1 smile
  float mouthOpen;   // 0..1
  float mouthW;      // width scale
  float blush;       // 0..1
  float r, g, b;     // body colour
};
const int POSE_FIELDS = sizeof(Pose) / sizeof(float);
const int COLOUR_FIELDS = 3;  // the last three

#define MINT 70, 200, 176
#define WARM 250, 124, 92
#define DUSK 112, 168, 172
#define GREY 160, 172, 186

const Pose POSES[(int)Mood::COUNT] = {
    /* Idle      */ {1.00f, 0, 0, 0, 0, 0, 0.55f, 0, 1.0f, 0.2f, MINT},
    /* Happy     */ {1.00f, 1, 0, 0, 0, 0, 1.00f, 0.35f, 1.0f, 0.7f, MINT},
    /* Thinking  */ {1.00f, 0, -0.7f, -0.8f, 0, 0, 0.0f, 0, 0.55f, 0.1f, MINT},
    /* Working   */ {0.80f, 0, 0, 0.55f, 0.15f, 0, 0.25f, 0, 0.8f, 0.1f, MINT},
    /* Celebrate */ {1.00f, 1, 0, -0.2f, 0, 0, 1.00f, 0.9f, 1.1f, 0.9f, MINT},
    /* NeedsYou  */ {1.15f, 0, 0, 0, 0, -0.3f, 0.0f, 0.45f, 0.55f, 0.1f, MINT},
    /* Hot       */ {0.85f, 0, 0, 0.1f, 0, -0.9f, -0.3f, 0.6f, 0.8f, 0.9f, WARM},
    /* Asleep    */ {0.00f, 0, 0, 0.3f, 0, 0, 0.3f, 0, 0.6f, 0.3f, DUSK},
    /* Tickled   */ {1.00f, 1, 0, 0, 0, 0, 1.00f, 1.0f, 1.1f, 1.0f, MINT},
    /* Annoyed   */ {0.75f, 0, 0.8f, 0.1f, 0, 1.0f, -0.8f, 0, 0.8f, 0.0f, MINT},
    /* Lonely    */ {0.95f, 0, 0, 0.35f, 0, -0.6f, -0.5f, 0, 0.7f, 0.0f, GREY},
};

const char *const NAMES[(int)Mood::COUNT] = {"idle",     "happy", "thinking", "working", "celebrate", "needsyou",
                                             "hot",      "asleep", "tickled",  "annoyed", "lonely"};

// ---- frame geometry --------------------------------------------------------
// Integer snapshot of one frame. draw() only reads this, so every band of a
// frame agrees, and identical snapshots mean nothing needs redrawing.

struct Geom {
  int16_t bodyX, bodyTop, bodyBottom, bodyW, bodyH;
  int16_t lureX0, lureY0, lureX1, lureY1;  // stalk root, and the glowing ball at its tip
  int16_t eyeLX, eyeRX, eyeY, eyeH;
  int16_t mouthX, mouthY, mouthHalfW, mouthOpenPx;
  int16_t shadowW;
  int8_t tailLen, tailSpread, tailWag;  // the tail fin's two lobes
  int8_t fin;                           // pectoral fin flap, px
  int8_t weed;                          // seaweed sway
  int8_t mouthCurve;                    // -10..10
  int8_t lidPx, browPx;
  uint8_t eyeSmile;
  uint8_t blush;      // 0..15
  uint16_t body, bodyDark, bodyLight, ball;
  uint32_t fxTick;    // advances while a mood overlay is animating
};

// ---- particles -------------------------------------------------------------

enum class Kind : uint8_t { Heart, Confetti, Drop, Bubble };

struct Particle {
  float x, y, vx, vy, gravity;
  float life;  // seconds left; <= 0 means free
  uint16_t colour;
  Kind kind;
  uint8_t size;
};

const int MAX_PARTICLES = 24;
Particle s_particles[MAX_PARTICLES];

// ---- state -----------------------------------------------------------------

Mood s_mood = Mood::Idle;
Status s_status = Status::None;
uint32_t s_moodSince = 0;
uint32_t s_lastUpdate = 0;
bool s_talking = false;
Pose s_pose = POSES[0];
Geom s_geom;
float s_timeS = 0;  // seconds, for overlay drawing
float s_float = FLOAT_H, s_puff = 0, s_tailPhase = 0;

uint32_t s_blinkStart = 0;
Timeout s_blinkWait, s_glanceWait, s_dropWait, s_bubbleWait;
bool s_glancing = false;
float s_glanceX = 0, s_glanceY = 0, s_glanceTX = 0, s_glanceTY = 0;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float frand(float lo, float hi) { return lo + (hi - lo) * (float)random(0, 10001) / 10000.0f; }

void spawn(Kind kind, float x, float y, float vx, float vy, float gravity, float life, uint16_t colour,
           uint8_t size = 0) {
  for (Particle &p : s_particles) {
    if (p.life <= 0) {
      p = {x, y, vx, vy, gravity, life, colour, kind, size};
      return;
    }
  }
}

bool updateParticles(float dt) {
  bool any = false;
  for (Particle &p : s_particles) {
    if (p.life <= 0) continue;
    p.life -= dt;
    p.vy += p.gravity * dt;
    p.x += p.vx * dt;
    p.y += p.vy * dt;
    if (p.y > GROUND + 8 || (p.kind == Kind::Bubble && p.y < 30)) p.life = 0;
    any = true;
  }
  return any;
}

float blinkFactor(uint32_t now) {
  if (!s_blinkWait.active(now)) {
    s_blinkStart = now;
    // Mostly single blinks, now and then a quick double.
    s_blinkWait.set(now, random(0, 6) == 0 ? 320 : (uint32_t)random(2400, 6200));
  }
  const uint32_t t = now - s_blinkStart;
  if (t < 70) return 1.0f - t / 70.0f;
  if (t < 120) return 0.0f;
  if (t < 220) return (t - 120) / 100.0f;
  return 1.0f;
}

void updateGlance(uint32_t now) {
  if (!s_glanceWait.active(now)) {
    if (s_glancing) {
      s_glanceTX = s_glanceTY = 0;
      s_glanceWait.set(now, (uint32_t)random(2500, 7000));
    } else {
      s_glanceTX = frand(-0.9f, 0.9f);
      s_glanceTY = frand(-0.5f, 0.5f);
      s_glanceWait.set(now, (uint32_t)random(600, 1900));
    }
    s_glancing = !s_glancing;
  }
  s_glanceX += (s_glanceTX - s_glanceX) * 0.3f;
  s_glanceY += (s_glanceTY - s_glanceY) * 0.3f;
}

uint16_t ballColour(uint32_t now, uint16_t neutral) {
  uint16_t bright;
  uint32_t period;
  switch (s_status) {
    case Status::Done: bright = theme::GREEN; period = 1600; break;
    case Status::NeedsYou: bright = theme::AMBER; period = 800; break;
    case Status::Hot: bright = theme::RED; period = 1200; break;
    case Status::Busy: bright = theme::BLUE; period = 2400; break;
    default: return neutral;
  }
  const float phase = (float)(now % period) / period;
  const int level = (int)((0.5f - 0.5f * cosf(phase * 2 * PI)) * 15.0f + 0.5f);  // 16 steps
  return gfx::mix(gfx::mix(bright, theme::BG, 150), bright, (uint8_t)(level * 17));
}

bool hasOverlay(Mood m) {
  return m == Mood::Thinking || m == Mood::Asleep || m == Mood::NeedsYou || m == Mood::Lonely;
}

// ---- drawing helpers -------------------------------------------------------

// A fin: circles swept from one end to the other, growing or shrinking on the
// way. Smooth edges without TFT_eSPI's wide-line routines, which ignore the
// strip's viewport offset.
void drawFin(Gfx &g, int xa, int ya, int ra, int xb, int yb, int rb, uint16_t colour, int y0, int y1) {
  const int steps = max(abs(xb - xa), abs(yb - ya)) / 2 + 1;
  for (int i = 0; i <= steps; i++) {
    const int y = ya + (yb - ya) * i / steps;
    const int r = ra + (rb - ra) * i / steps;
    if (!gfx::overlaps(y - r - 1, 2 * r + 3, y0, y1)) continue;
    g.fillSmoothCircle(xa + (xb - xa) * i / steps, y, r, colour);
  }
}

void drawWeed(Gfx &g, int baseX, int height, int sway, int y0, int y1) {
  const int baseY = STAGE_H - 2;
  if (!gfx::overlaps(baseY - height - 4, height + 8, y0, y1)) return;
  for (int i = 0; i <= height; i += 2) {
    const int bend = sway * i * i / (height * height * 2);  // the tip sways most
    const int wiggle = (int)lroundf(sinf(i * 0.42f) * 2.0f);
    g.fillSmoothCircle(baseX + bend + wiggle, baseY - i, i > height * 2 / 3 ? 2 : 3, WEED);
  }
}

void drawEye(Gfx &g, const Geom &G, int cx, bool left) {
  const int cy = G.eyeY;
  if (G.eyeSmile) {  // happy: an upward arc
    g.drawSmoothArc(cx, cy + 5, 11, 7, 98, 262, EYE, G.body, true);
    return;
  }
  const int w = 16, h = G.eyeH;
  if (h < 5) {  // closed: a soft line
    g.fillSmoothRoundRect(cx - 10, cy + 2, 20, 4, 2, EYE, G.body);
    return;
  }
  const int top = cy - h / 2;
  g.fillSmoothRoundRect(cx - w / 2, top, w, h, w / 2, EYE, G.body);
  if (h >= 16) g.fillSmoothCircle(cx + 3, top + 7, 3, TFT_WHITE, EYE);

  // Lids are body-coloured shapes over the top of the eye.
  if (G.lidPx > 0) g.fillRect(cx - w / 2 - 1, top - 1, w + 2, G.lidPx + 1, G.body);
  if (G.browPx != 0) {
    const int inner = left ? cx + w / 2 + 1 : cx - w / 2 - 1;
    const int outer = left ? cx - w / 2 - 1 : cx + w / 2 + 1;
    if (G.browPx > 0) {  // cross: lid drops towards the nose
      g.fillTriangle(outer, top - 1, inner, top - 1, inner, top + G.browPx, G.body);
    } else {  // worried: lid drops towards the outside
      g.fillTriangle(outer, top - 1, inner, top - 1, outer, top - G.browPx, G.body);
    }
  }
}

void drawMouth(Gfx &g, const Geom &G) {
  const int x = G.mouthX, y = G.mouthY, hw = G.mouthHalfW;
  if (G.mouthOpenPx >= 4 && G.mouthCurve >= 6) {
    // Open smile: the lower half of a pill, flat along the top.
    const int h = max(5, G.mouthOpenPx * 3 / 4);
    g.fillSmoothRoundRect(x - hw, y - h - 2, hw * 2, h * 2, h, MOUTH, G.body);
    g.fillRect(x - hw - 1, y - h - 3, hw * 2 + 2, h + 1, G.body);
    if (h >= 9) g.fillSmoothRoundRect(x - hw / 2, y + h - 7, hw, 4, 2, TONGUE, MOUTH);
    return;
  }
  if (G.mouthOpenPx >= 4) {
    const int h = G.mouthOpenPx;
    g.fillSmoothRoundRect(x - hw, y - h / 2, hw * 2, h, min(hw, h / 2), MOUTH, G.body);
    if (h >= 11) g.fillSmoothRoundRect(x - hw / 2, y + h / 2 - 5, hw, 4, 2, TONGUE, MOUTH);
    return;
  }
  const int c = G.mouthCurve;
  if (abs(c) < 2) {
    g.fillSmoothRoundRect(x - hw + 2, y - 1, hw * 2 - 4, 3, 1, EYE, G.body);
    return;
  }
  const int r = hw + 1;
  const int half = 30 + abs(c) * 4;  // degrees either side of the arc's middle
  if (c > 0) {
    g.drawSmoothArc(x, y - r + 4, r, r - 3, 360 - half, half, EYE, G.body, true);  // smile
  } else {
    g.drawSmoothArc(x, y + r - 2, r, r - 3, 180 - half, 180 + half, EYE, G.body, true);  // frown
  }
}

void drawHeart(Gfx &g, int x, int y, uint16_t colour) {
  g.fillCircle(x - 3, y, 3, colour);
  g.fillCircle(x + 3, y, 3, colour);
  g.fillTriangle(x - 6, y + 1, x + 6, y + 1, x, y + 8, colour);
}

void drawOverlay(Gfx &g, const Geom &G) {
  const float t = s_timeS;
  switch (s_mood) {
    case Mood::Thinking:
      for (int i = 0; i < 3; i++) {
        const float bounce = max(0.0f, sinf(t * 6.0f - i * 0.9f)) * 5.0f;
        g.fillSmoothCircle(G.bodyX + 54 + i * 12, G.bodyTop - 2 - (int)bounce, 3, theme::TEXT_DIM, theme::BG);
      }
      break;
    case Mood::Asleep:
      for (int i = 0; i < 3; i++) {
        const float phase = fmodf(t * 0.3f + i / 3.0f, 1.0f);
        const int x = G.bodyX + 54 + (int)(phase * 24 + sinf(phase * 6.0f) * 4);
        const int y = G.bodyTop + 2 - (int)(phase * 40);
        const uint8_t fade = phase > 0.6f ? (uint8_t)((phase - 0.6f) / 0.4f * 255) : 0;
        text::draw(g, text::SMALL, phase > 0.45f ? "Z" : "z", x, y, gfx::mix(theme::TEXT_DIM, theme::BG, fade));
      }
      break;
    case Mood::NeedsYou: {
      const int r = 12 + (int)(1.5f + 1.5f * sinf(t * 7.0f));
      const int x = G.bodyX + 60, y = G.bodyTop + 8;
      g.fillSmoothCircle(x, y, r, theme::AMBER);
      g.fillSmoothRoundRect(x - 2, y - 8, 4, 10, 2, TFT_WHITE, theme::AMBER);
      g.fillSmoothCircle(x, y + 6, 2, TFT_WHITE, theme::AMBER);
      break;
    }
    case Mood::Lonely: {
      const int x = G.bodyX + 60, y = G.bodyTop + 8 + (int)(sinf(t * 1.6f) * 2);
      g.fillSmoothCircle(x, y, 11, theme::TEXT_DIM);
      text::draw(g, text::SMALL, "?", x, y + 1, TFT_WHITE, MC_DATUM);
      break;
    }
    default: break;
  }
}

}  // namespace

// ---- public ----------------------------------------------------------------

void begin() {
  memset(&s_geom, 0, sizeof(s_geom));
  for (Particle &p : s_particles) p.life = 0;
  update(millis());
}

Mood mood() { return s_mood; }

void setMood(Mood m) {
  if (m == s_mood) return;
  s_mood = m;
  s_moodSince = millis();
  if (m == Mood::Celebrate) {
    static const uint16_t palette[] = {theme::GREEN, theme::AMBER, theme::BLUE, theme::RED, PURPLE, HEART};
    for (int i = 0; i < 18; i++) {
      spawn(Kind::Confetti, frand(16, SCREEN_W - 16), frand(-50, 0), frand(-18, 18), frand(30, 80), 70, 3.0f,
            palette[random(0, 6)]);
    }
  }
}

void setStatus(Status s) { s_status = s; }
void setTalking(bool talking) { s_talking = talking; }

void poke(int x, int y) {
  spawn(Kind::Heart, x, min(y, GROUND - 20) - 12, frand(-10, 10), -46, 0, 0.9f, HEART);
}

const char *moodName(Mood m) { return NAMES[(int)m]; }

bool moodFromName(const char *name, Mood &out) {
  for (int i = 0; i < (int)Mood::COUNT; i++) {
    if (!strcmp(name, NAMES[i])) {
      out = (Mood)i;
      return true;
    }
  }
  return false;
}

bool update(uint32_t now) {
  float dt = (now - s_lastUpdate) / 1000.0f;
  if (dt > 0.1f) dt = 0.1f;
  s_lastUpdate = now;
  const float t = now / 1000.0f;
  s_timeS = t;
  const uint32_t age = now - s_moodSince;
  const float fast = 1.0f - expf(-dt * 12.0f), slow = 1.0f - expf(-dt * 4.0f);

  // Ease the pose towards the mood's target; colour drifts more slowly.
  {
    float *cur = (float *)&s_pose;
    const float *target = (const float *)&POSES[(int)s_mood];
    for (int i = 0; i < POSE_FIELDS; i++) {
      cur[i] += (target[i] - cur[i]) * (i >= POSE_FIELDS - COLOUR_FIELDS ? slow : fast);
    }
  }

  Pose p = s_pose;
  float hop = 0, dx = 0, squash = 0;
  float tailSpeed = 3.2f, tailAmp = 1.0f, floatTarget = FLOAT_H, puffTarget = 0;
  bool bubbles = false;
  const bool asleep = s_mood == Mood::Asleep;

  const float breath = sinf(t * (asleep ? 1.2f : 1.9f));
  squash += breath * (asleep ? 0.030f : 0.012f);

  if (p.eyeSmile < 0.5f && !asleep) p.eyeOpen *= blinkFactor(now);

  switch (s_mood) {
    case Mood::Lonely:
      tailSpeed = 1.6f;
      floatTarget = 5;
      // fall through
    case Mood::Idle:
      updateGlance(now);
      p.lookX += s_glanceX;
      p.lookY += s_glanceY;
      bubbles = s_mood == Mood::Idle;
      break;
    case Mood::Happy:
      tailSpeed = 7.5f;
      bubbles = true;
      break;
    case Mood::Working:
      p.lookX += sinf(t * 2.4f) * 0.55f;  // reading back and forth
      tailSpeed = 6.0f;
      bubbles = true;
      break;
    case Mood::Thinking:
      p.lookX += sinf(t * 1.3f) * 0.15f;
      tailSpeed = 2.0f;
      break;
    case Mood::Celebrate:
      if (age < 2600) hop = sinf(fmodf((float)age, 430.0f) / 430.0f * PI) * 16.0f;
      tailSpeed = 13.0f;
      break;
    case Mood::NeedsYou: {
      const uint32_t cycle = age % 2200;
      if (cycle < 560) hop = fabsf(sinf(cycle / 280.0f * PI)) * 8.0f;  // two quick hops, then wait
      tailSpeed = 8.0f;
      break;
    }
    case Mood::Tickled:
      dx = sinf(t * 38.0f) * 4.0f * max(0.0f, 1.0f - age / 1200.0f);
      tailSpeed = 15.0f;
      break;
    case Mood::Hot:
      p.mouthOpen *= 0.75f + 0.25f * sinf(t * 7.0f);  // panting
      tailSpeed = 9.0f;
      if (!s_dropWait.active(now)) {
        s_dropWait.set(now, (uint32_t)random(700, 1300));
        const float side = random(0, 2) ? 1.0f : -1.0f;
        spawn(Kind::Drop, s_geom.bodyX + FACE_DX + side * 44, s_geom.bodyTop + 22, side * 4, 14, 80, 1.0f, DROP);
      }
      break;
    case Mood::Asleep:
      p.mouthOpen = 0.26f + 0.10f * breath;  // a small "o" that breathes
      p.mouthW = 0.45f;
      tailSpeed = 0.9f;
      tailAmp = 0.3f;
      floatTarget = 2;  // settles on the seabed
      break;
    case Mood::Annoyed:
      tailSpeed = 10.0f;
      puffTarget = 0.09f;  // puffs itself up
      break;
    default: break;
  }

  if (hop > 0) squash -= 0.05f * (hop / 16.0f);  // stretch in the air
  if (s_talking) p.mouthOpen = max(p.mouthOpen, 0.25f + 0.45f * fabsf(sinf(t * 13.0f)));

  s_float += (floatTarget - s_float) * slow;
  s_puff += (puffTarget - s_puff) * fast;
  s_tailPhase = fmodf(s_tailPhase + tailSpeed * dt, 2 * PI);
  const float bob = sinf(t * 1.7f) * (asleep ? 0.6f : 2.5f);
  const float lift = max(0.0f, s_float + bob) + hop;
  const float sway = sinf(t * 1.9f + 1.0f) * 0.25f + dx * 0.12f - hop * 0.03f;
  const float swish = sinf(s_tailPhase) * tailAmp;

  Geom G;
  memset(&G, 0, sizeof(G));
  const float w = BODY_W * (1.0f + squash * 0.8f + s_puff), h = BODY_H * (1.0f - squash + s_puff);
  G.bodyW = (int16_t)lroundf(w);
  G.bodyH = (int16_t)lroundf(h);
  G.bodyX = (int16_t)(BX + lroundf(dx));
  G.bodyBottom = (int16_t)(GROUND - lroundf(lift));
  G.bodyTop = G.bodyBottom - G.bodyH;

  G.lureX0 = G.bodyX + 14;
  G.lureY0 = G.bodyTop + 8;
  G.lureX1 = (int16_t)(G.bodyX + 38 + lroundf(sway * 10.0f));
  G.lureY1 = G.bodyTop - 12;

  G.tailLen = (int8_t)lroundf(27.0f + 5.0f * swish);
  G.tailSpread = (int8_t)lroundf(19.0f - 2.0f * swish);
  G.tailWag = (int8_t)lroundf(sinf(s_tailPhase - 0.8f) * tailAmp * 3.0f);
  G.fin = (int8_t)lroundf(sinf(s_tailPhase + 1.3f) * tailAmp * 5.0f);
  G.weed = (int8_t)lroundf(sinf(t * 1.3f) * 12.0f);

  const int faceX = G.bodyX + FACE_DX + (int)lroundf(clampf(p.lookX, -1.2f, 1.2f) * 7.0f);
  G.eyeLX = faceX - EYE_GAP;
  G.eyeRX = faceX + EYE_GAP;
  G.eyeY = (int16_t)(G.bodyTop + lroundf(h * 0.42f + clampf(p.lookY, -1.2f, 1.2f) * 5.0f));
  G.eyeH = (int16_t)lroundf(28.0f * clampf(p.eyeOpen, 0.0f, 1.2f));
  G.eyeSmile = p.eyeSmile > 0.5f;
  G.lidPx = (int8_t)lroundf(clampf(p.lid, 0, 1) * G.eyeH);
  G.browPx = (int8_t)lroundf(clampf(p.brow, -1, 1) * 9.0f);

  G.mouthX = (int16_t)(G.bodyX + FACE_DX + lroundf(p.lookX * 4.0f));
  G.mouthY = (int16_t)(G.bodyTop + lroundf(h * 0.72f + p.lookY * 3.0f));
  G.mouthHalfW = (int16_t)lroundf(11.0f * p.mouthW);
  G.mouthOpenPx = (int16_t)lroundf(clampf(p.mouthOpen, 0, 1) * 16.0f);
  G.mouthCurve = (int8_t)lroundf(clampf(p.mouthCurve, -1, 1) * 10.0f);
  G.blush = (uint8_t)lroundf(clampf(p.blush, 0, 1) * 15.0f);

  G.body = rgb((uint8_t)clampf(p.r, 0, 255), (uint8_t)clampf(p.g, 0, 255), (uint8_t)clampf(p.b, 0, 255));
  G.bodyDark = gfx::mix(G.body, rgb(10, 30, 40), 100);
  G.bodyLight = gfx::mix(G.body, TFT_WHITE, 110);
  G.ball = ballColour(now, G.bodyLight);
  G.shadowW = (int16_t)lroundf(w * 0.66f - lift * 1.5f);
  G.fxTick = hasOverlay(s_mood) ? now / 66 : 0;

  // Now and then a bubble or two leaves the mouth.
  if (bubbles && !s_bubbleWait.active(now)) {
    s_bubbleWait.set(now, (uint32_t)random(2200, 6500));
    const int n = random(1, 3);
    for (int i = 0; i < n; i++) {
      spawn(Kind::Bubble, G.bodyX + G.bodyW / 2 - 4 + i * 6, G.mouthY - 6 - i * 7, frand(3, 9), frand(-30, -22), -14,
            1.6f, BUBBLE_RING, (uint8_t)random(2, 5));
    }
  }

  bool changed = memcmp(&G, &s_geom, sizeof(G)) != 0;
  s_geom = G;
  if (updateParticles(dt)) changed = true;
  return changed;
}

void draw(Gfx &g, int y0, int y1) {
  const Geom &G = s_geom;
  const int left = G.bodyX - G.bodyW / 2;
  const int top = G.bodyTop;
  const int midY = top + G.bodyH / 2;
  const uint16_t finLight = gfx::mix(G.bodyDark, G.body, 120);

  // Seabed: a shadow under the fish and some weed in the corners.
  if (gfx::overlaps(GROUND, 12, y0, y1) && G.shadowW > 8) {
    g.fillSmoothRoundRect(G.bodyX - G.shadowW / 2, GROUND + 2, G.shadowW, 7, 3, FLOOR, theme::BG);
  }
  drawWeed(g, 13, 30, G.weed, y0, y1);
  drawWeed(g, 25, 17, -G.weed, y0, y1);
  drawWeed(g, 228, 24, G.weed, y0, y1);
  drawWeed(g, 217, 13, -G.weed, y0, y1);

  // Fins that sit behind the body: tail, dorsal, ventral.
  const int rootX = left + 8;
  for (int side = -1; side <= 1; side += 2) {
    const int tipX = rootX - G.tailLen, tipY = midY + side * G.tailSpread + G.tailWag;
    drawFin(g, rootX, midY, 6, tipX, tipY, 9, G.bodyDark, y0, y1);
    drawFin(g, rootX - 4, midY, 2, rootX + (tipX - rootX) * 4 / 5, midY + (tipY - midY) * 4 / 5, 3, finLight, y0, y1);
  }
  drawFin(g, G.bodyX - 2, top + 12, 14, G.bodyX - 36, top - 6, 3, G.bodyDark, y0, y1);
  drawFin(g, G.bodyX + 4, G.bodyBottom - 8, 7, G.bodyX - 14, G.bodyBottom + 5, 3, G.bodyDark, y0, y1);

  // The lure's stalk curves forward over the face (a quadratic Bezier, as dots).
  if (gfx::overlaps(top - 24, 36, y0, y1)) {
    const int cx = G.lureX0 + 2, cy = top - 30;
    const int steps = 24;
    for (int i = 0; i <= steps; i++) {
      const int a = (steps - i) * (steps - i), b = 2 * i * (steps - i), c = i * i, d = steps * steps;
      g.fillSmoothCircle((G.lureX0 * a + cx * b + G.lureX1 * c) / d, (G.lureY0 * a + cy * b + G.lureY1 * c) / d, 2,
                         G.bodyDark);
    }
  }

  if (gfx::overlaps(top, G.bodyH + 2, y0, y1)) {
    g.fillSmoothRoundRect(left, top, G.bodyW, G.bodyH, BODY_R, G.body);
    // A soft highlight gives the body some roundness.
    g.fillSmoothRoundRect(G.bodyX + 16, top + 8, 24, 8, 4, G.bodyLight, G.body);

    // A few scales behind the eye.
    static const int8_t SCALES[][2] = {{-44, 25}, {-50, 34}, {-38, 34}, {-44, 43}};
    for (const auto &s : SCALES) {
      g.drawSmoothArc(G.bodyX + s[0], top + s[1], 6, 4, 290, 70, finLight, G.body, true);
    }

    if (G.blush > 0) {
      const uint16_t c = gfx::mix(G.body, BLUSH, (uint8_t)(G.blush * 12));
      g.fillSmoothCircle(G.eyeLX - 14, G.eyeY + 17, 7, c, G.body);
      g.fillSmoothCircle(G.eyeRX + 14, G.eyeY + 17, 7, c, G.body);
    }
    drawEye(g, G, G.eyeLX, true);
    drawEye(g, G, G.eyeRX, false);
    drawMouth(g, G);
  }

  // Pectoral fin, flapping on the flank.
  drawFin(g, G.bodyX - 32, top + G.bodyH * 3 / 4, 3, G.bodyX - 47, top + G.bodyH * 3 / 4 + 7 + G.fin, 7, G.bodyDark, y0,
          y1);

  if (gfx::overlaps(G.lureY1 - 8, 16, y0, y1)) {
    g.fillSmoothCircle(G.lureX1, G.lureY1, 6, G.ball);
    g.fillSmoothCircle(G.lureX1 - 2, G.lureY1 - 2, 1, gfx::mix(G.ball, TFT_WHITE, 140), G.ball);
  }

  drawOverlay(g, G);

  for (const Particle &p : s_particles) {
    if (p.life <= 0) continue;
    int x = (int)p.x;
    const int y = (int)p.y;
    if (y > GROUND + 4 || !gfx::overlaps(y - 10, 20, y0, y1)) continue;
    switch (p.kind) {
      case Kind::Heart: drawHeart(g, x, y, p.colour); break;
      case Kind::Confetti: g.fillRect(x - 2, y - 2, 5, 5, p.colour); break;
      case Kind::Drop:
        g.fillSmoothCircle(x, y, 3, p.colour);
        g.fillTriangle(x - 3, y - 1, x + 3, y - 1, x, y - 7, p.colour);
        break;
      case Kind::Bubble:
        x += (int)lroundf(sinf(p.life * 7.0f) * 2.0f);  // wobble on the way up
        g.fillCircle(x, y, p.size, BUBBLE_FILL);
        g.drawCircle(x, y, p.size, p.colour);
        break;
    }
  }
}

}  // namespace face
