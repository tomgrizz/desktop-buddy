#include "ui.h"

#include "text.h"
#include "theme.h"

namespace ui {

using theme::rgb;

namespace {

const int PANEL_Y = STAGE_H;
const int TOP_H = 24;  // clock + session dots strip

const uint16_t BUBBLE = rgb(255, 255, 255);
const uint16_t BUBBLE_TEXT = rgb(20, 24, 38);

const AppState *s_state = nullptr;
Panel s_panel = Panel::Home;
uint32_t s_panelSince = 0;
bool s_linked = false;
uint32_t s_now = 0;

// ---- formatting ------------------------------------------------------------

void fmtCount(char *buf, size_t n, uint32_t v) {
  if (v >= 10000000u) {
    snprintf(buf, n, "%luM", (unsigned long)(v / 1000000u));
  } else if (v >= 1000000u) {
    snprintf(buf, n, "%lu.%luM", (unsigned long)(v / 1000000u), (unsigned long)((v % 1000000u) / 100000u));
  } else if (v >= 1000u) {
    snprintf(buf, n, "%luk", (unsigned long)(v / 1000u));
  } else {
    snprintf(buf, n, "%lu", (unsigned long)v);
  }
}

void fmtMinutes(char *buf, size_t n, int32_t m) {
  if (m < 0) {
    buf[0] = 0;
  } else if (m < 100) {
    snprintf(buf, n, "%ldm", (long)m);
  } else if (m < 600) {
    snprintf(buf, n, "%ldh%02ld", (long)(m / 60), (long)(m % 60));
  } else if (m < 48 * 60) {
    snprintf(buf, n, "%ldh", (long)(m / 60));
  } else {
    snprintf(buf, n, "%ldd", (long)(m / 1440));
  }
}

uint16_t levelColour(int pct) {
  if (pct >= 85) return theme::RED;
  if (pct >= 60) return theme::AMBER;
  return theme::GREEN;
}

void drawBar(Gfx &g, int x, int y, int w, int h, int pct, uint16_t colour) {
  g.fillSmoothRoundRect(x, y, w, h, h / 2, theme::PANEL_HI, theme::BG);
  if (pct <= 0) return;
  const int fill = max(h, (int)((long)w * min(pct, 100) / 100));
  g.fillSmoothRoundRect(x, y, fill, h, h / 2, colour, theme::PANEL_HI);
}

// ---- top strip: clock and session dots --------------------------------------

void drawTop(Gfx &g) {
  if (!gfx::visible(0, TOP_H)) return;
  const AppState &S = *s_state;
  if (s_linked && S.stats.clock[0]) text::draw(g, text::SMALL, S.stats.clock, 10, 5, theme::TEXT_DIM);

  for (int i = 0; i < S.sessionCount; i++) {
    const Session &se = S.sessions[i];
    const int x = SCREEN_W - 14 - i * 15, y = 13;
    switch (se.state) {
      case SessState::Working: {
        const float phase = (float)((s_now + i * 300) % 1600) / 1600.0f;
        const uint8_t dim = (uint8_t)((0.5f + 0.5f * cosf(phase * 2 * PI)) * 150);
        g.fillSmoothCircle(x, y, 4, gfx::mix(theme::BLUE, theme::BG, dim), theme::BG);
        break;
      }
      case SessState::Waiting:
        // Blinks between bright and dim (never fully off, so the dot count stays readable).
        g.fillSmoothCircle(x, y, 5,
                           (!se.alert || (s_now / 400) % 2 == 0) ? theme::AMBER : gfx::mix(theme::AMBER, theme::BG, 150),
                           theme::BG);
        break;
      case SessState::Done:
        if (se.alert) g.fillSmoothCircle(x, y, 6, gfx::mix(theme::GREEN, theme::BG, 170), theme::BG);
        g.fillSmoothCircle(x, y, 4, se.alert ? theme::GREEN : gfx::mix(theme::GREEN, theme::BG, 120), theme::BG);
        break;
      default:
        g.drawSmoothCircle(x, y, 4, theme::TEXT_DIM, theme::BG);
        break;
    }
  }
}

bool topAnimating() {
  const AppState &S = *s_state;
  for (int i = 0; i < S.sessionCount; i++) {
    if (S.sessions[i].state == SessState::Working) return true;
    if (S.sessions[i].state == SessState::Waiting && S.sessions[i].alert) return true;
  }
  return false;
}

// ---- home panel ------------------------------------------------------------

void drawLimitRow(Gfx &g, int y, const char *label, int pct, int32_t minutes) {
  if (!gfx::visible(y - 2, 24)) return;
  text::draw(g, text::SMALL, label, 14, y, theme::TEXT_DIM);
  char buf[16];
  if (pct < 0) {
    drawBar(g, 44, y + 5, 100, 8, 0, theme::GREEN);
    text::draw(g, text::SMALL, "--", 186, y, theme::TEXT_DIM, TR_DATUM);
    return;
  }
  drawBar(g, 44, y + 5, 100, 8, pct, levelColour(pct));
  snprintf(buf, sizeof(buf), "%d%%", pct);
  text::draw(g, text::SMALL, buf, 186, y, theme::TEXT, TR_DATUM);
  fmtMinutes(buf, sizeof(buf), minutes);
  text::draw(g, text::SMALL, buf, 228, y, theme::TEXT_DIM, TR_DATUM);
}

void drawHome(Gfx &g) {
  const AppState &S = *s_state;
  const Stats &st = S.stats;
  const bool live = s_linked && st.gpuValid;
  char buf[24];

  // GPU: big temperature on the left, load and memory on the right.
  if (gfx::visible(PANEL_Y, 72)) {
    text::draw(g, text::SMALL, "GPU", 14, PANEL_Y + 6, theme::TEXT_DIM);
    if (live) {
      const uint16_t tc = st.gpuTemp >= S.limits.hotC ? theme::RED
                          : st.gpuTemp >= S.limits.hotC - 12 ? theme::AMBER : theme::TEXT;
      snprintf(buf, sizeof(buf), "%d", st.gpuTemp);
      text::draw(g, text::BIG, buf, 13, PANEL_Y + 26, tc);
      const int dx = 13 + text::width(text::BIG, buf) + 7;
      g.fillSmoothCircle(dx, PANEL_Y + 35, 4, tc, theme::BG);  // degree sign: a small ring
      g.fillSmoothCircle(dx, PANEL_Y + 35, 2, theme::BG, tc);
    } else {
      text::draw(g, text::BIG, "--", 13, PANEL_Y + 26, theme::TEXT_DIM);
    }

    text::draw(g, text::SMALL, "load", 112, PANEL_Y + 6, theme::TEXT_DIM);
    text::draw(g, text::SMALL, "vram", 112, PANEL_Y + 38, theme::TEXT_DIM);
    if (live) {
      snprintf(buf, sizeof(buf), "%d%%", st.gpuUtil);
      text::draw(g, text::SMALL, buf, 228, PANEL_Y + 6, theme::TEXT, TR_DATUM);
      drawBar(g, 112, PANEL_Y + 26, 116, 6, st.gpuUtil, theme::BLUE);

      const int vramPct = st.vramTotal > 0 ? (int)((long)st.vramUsed * 100 / st.vramTotal) : 0;
      snprintf(buf, sizeof(buf), "%ld.%ld/%ldG", (long)(st.vramUsed / 1024), (long)((st.vramUsed % 1024) * 10 / 1024),
               (long)((st.vramTotal + 512) / 1024));
      text::draw(g, text::SMALL, buf, 228, PANEL_Y + 38, theme::TEXT, TR_DATUM);
      drawBar(g, 112, PANEL_Y + 58, 116, 6, vramPct, vramPct >= 90 ? theme::AMBER : theme::BLUE);
    } else {
      drawBar(g, 112, PANEL_Y + 26, 116, 6, 0, theme::BLUE);
      drawBar(g, 112, PANEL_Y + 58, 116, 6, 0, theme::BLUE);
    }
  }

  if (gfx::visible(PANEL_Y + 74, 2)) g.drawFastHLine(14, PANEL_Y + 75, SCREEN_W - 28, theme::PANEL);

  // Claude: usage limits and today's tokens.
  drawLimitRow(g, PANEL_Y + 84, "5h", s_linked ? st.h5 : -1, st.h5Min);
  drawLimitRow(g, PANEL_Y + 108, "7d", s_linked ? st.d7 : -1, st.d7Min);

  if (gfx::visible(PANEL_Y + 132, 24)) {
    // A session that wants attention takes over the last row until it is acknowledged.
    const Session *alert = nullptr;
    for (int i = 0; i < S.sessionCount && !alert; i++) {
      if (S.sessions[i].alert && S.sessions[i].state == SessState::Waiting) alert = &S.sessions[i];
    }
    for (int i = 0; i < S.sessionCount && !alert; i++) {
      if (S.sessions[i].alert && S.sessions[i].state == SessState::Done) alert = &S.sessions[i];
    }
    if (!s_linked) {
      text::draw(g, text::SMALL, "Waiting for the PC bridge", 14, PANEL_Y + 134, theme::AMBER);
    } else if (alert) {
      const bool waiting = alert->state == SessState::Waiting;
      const char *what = waiting ? "needs you" : "ready";
      const uint16_t colour = waiting ? theme::AMBER : theme::GREEN;
      char name[sizeof(alert->name)];
      strlcpy(name, alert->name, sizeof(name));
      const int room = SCREEN_W - 28 - text::width(text::SMALL, what) - 10;
      for (int n = strlen(name); n > 3 && text::width(text::SMALL, name) > room; n--) {
        name[n - 1] = 0;
        name[n - 2] = '.';
        name[n - 3] = '.';
      }
      text::draw(g, text::SMALL, name, 14, PANEL_Y + 134, theme::TEXT);
      text::draw(g, text::SMALL, what, 228, PANEL_Y + 134, colour, TR_DATUM);
    } else {
      text::draw(g, text::SMALL, "Claude today", 14, PANEL_Y + 134, theme::TEXT_DIM);
      char count[12];
      fmtCount(count, sizeof(count), st.tokens);
      snprintf(buf, sizeof(buf), "%s tok", count);
      text::draw(g, text::SMALL, buf, 228, PANEL_Y + 134, theme::TEXT, TR_DATUM);
    }
  }
}

// ---- speech bubble ---------------------------------------------------------

const int BUBBLE_X = 8, BUBBLE_Y = PANEL_Y + 10, BUBBLE_W = SCREEN_W - 16;
const int TEXT_X = 22, TEXT_Y = BUBBLE_Y + 12, TEXT_W = SCREEN_W - 44;
const int LINE_H = 20, LINES_PER_PAGE = 6, MAX_LINES = 36;
const float CHARS_PER_S = 48.0f;

char s_text[480];
uint16_t s_lineStart[MAX_LINES];
uint8_t s_lineLen[MAX_LINES];
int s_lineCount = 0, s_page = 0;
float s_revealed = 0;  // characters shown on the current page
int s_pageChars = 0;
uint32_t s_holdMs = 0, s_typedAt = 0, s_lastTypeMs = 0;
int s_lastShown = -1;

int pageCount() { return (s_lineCount + LINES_PER_PAGE - 1) / LINES_PER_PAGE; }

// The bubble is only as tall as the page of text it holds.
int bubbleHeight() {
  const int lines = constrain(s_lineCount - s_page * LINES_PER_PAGE, 1, LINES_PER_PAGE);
  return 24 + lines * LINE_H + (pageCount() > 1 ? 8 : 0);
}

void startPage(int page) {
  s_page = page;
  s_revealed = 0;
  s_typedAt = 0;
  s_lastShown = -1;
  s_pageChars = 0;
  for (int i = page * LINES_PER_PAGE; i < min(s_lineCount, (page + 1) * LINES_PER_PAGE); i++) s_pageChars += s_lineLen[i];
  s_lastTypeMs = millis();
}

// Greedy word wrap into s_lineStart / s_lineLen.
void wrapText() {
  s_lineCount = 0;
  const int len = strlen(s_text);
  char buf[64];
  int pos = 0;
  while (pos < len && s_lineCount < MAX_LINES) {
    while (pos < len && s_text[pos] == ' ') pos++;
    if (pos >= len) break;
    int best = 0;  // length of the longest fitting prefix that ends on a word boundary
    int i = pos;
    while (i < len) {
      int wordEnd = i;
      while (wordEnd < len && s_text[wordEnd] != ' ' && s_text[wordEnd] != '\n') wordEnd++;
      const int candidate = wordEnd - pos;
      if (candidate >= (int)sizeof(buf)) break;
      memcpy(buf, s_text + pos, candidate);
      buf[candidate] = 0;
      if (text::width(text::SMALL, buf) > TEXT_W) break;
      best = candidate;
      if (wordEnd >= len || s_text[wordEnd] == '\n') break;
      i = wordEnd + 1;
    }
    if (best == 0) {  // one word wider than the bubble: cut it
      best = 1;
      while (pos + best < len && best < (int)sizeof(buf) - 1) {
        memcpy(buf, s_text + pos, best + 1);
        buf[best + 1] = 0;
        if (text::width(text::SMALL, buf) > TEXT_W) break;
        best++;
      }
    }
    s_lineStart[s_lineCount] = (uint16_t)pos;
    s_lineLen[s_lineCount] = (uint8_t)best;
    s_lineCount++;
    pos += best;
    if (pos < len && s_text[pos] == '\n') pos++;
  }
}

void drawBubble(Gfx &g) {
  // White with an outline, so it stands out from the pale background.
  const int mid = SCREEN_W / 2;
  const bool pointer = gfx::visible(PANEL_Y, 16);
  if (pointer) g.fillTriangle(mid - 11, BUBBLE_Y + 2, mid + 11, BUBBLE_Y + 2, mid, PANEL_Y, theme::PANEL_HI);
  const int BUBBLE_H = bubbleHeight();
  g.fillSmoothRoundRect(BUBBLE_X, BUBBLE_Y, BUBBLE_W, BUBBLE_H, 14, theme::PANEL_HI, theme::BG);
  g.fillSmoothRoundRect(BUBBLE_X + 2, BUBBLE_Y + 2, BUBBLE_W - 4, BUBBLE_H - 4, 12, BUBBLE, theme::PANEL_HI);
  if (pointer) g.fillTriangle(mid - 7, BUBBLE_Y + 3, mid + 7, BUBBLE_Y + 3, mid, PANEL_Y + 4, BUBBLE);

  int budget = (int)s_revealed;
  char buf[64];
  for (int row = 0; row < LINES_PER_PAGE && budget > 0; row++) {
    const int line = s_page * LINES_PER_PAGE + row;
    if (line >= s_lineCount) break;
    const int n = min((int)s_lineLen[line], budget);
    budget -= n;
    memcpy(buf, s_text + s_lineStart[line], n);
    buf[n] = 0;
    text::draw(g, text::SMALL, buf, TEXT_X, TEXT_Y + row * LINE_H, BUBBLE_TEXT);
  }

  // More to read: a small arrow in the corner.
  if (s_page + 1 < pageCount() && (int)s_revealed >= s_pageChars && gfx::visible(BUBBLE_Y + BUBBLE_H - 16, 12)) {
    const int ax = BUBBLE_X + BUBBLE_W - 20, ay = BUBBLE_Y + BUBBLE_H - 13;
    g.fillTriangle(ax - 5, ay, ax + 5, ay, ax, ay + 6, theme::TEXT_DIM);
  }
}

// Messages that arrive while a bubble is up wait their turn.
const int QUEUE_MAX = 3;
struct Queued {
  char text[220];
  uint32_t holdMs;
};
Queued s_queue[QUEUE_MAX];
int s_queued = 0;

void present(const char *msg, uint32_t holdMs) {
  size_t n = 0;
  for (const char *c = msg; *c && n < sizeof(s_text) - 1; c++) {
    // The font is plain ASCII; anything else becomes a space.
    s_text[n++] = (*c == '\n' || (*c >= 32 && *c < 127)) ? *c : ' ';
  }
  s_text[n] = 0;
  wrapText();
  if (s_lineCount == 0) return;
  s_holdMs = holdMs;
  startPage(0);
  show(Panel::Bubble);
}

void advanceBubble() {
  if ((int)s_revealed < s_pageChars) {
    s_revealed = (float)s_pageChars;  // finish typing first
  } else if (s_page + 1 < pageCount()) {
    startPage(s_page + 1);
  } else if (s_queued > 0) {
    const Queued next = s_queue[0];
    s_queued--;
    for (int i = 0; i < s_queued; i++) s_queue[i] = s_queue[i + 1];
    present(next.text, next.holdMs);
    return;
  } else {
    show(Panel::Home);
    return;
  }
  gfx::invalidate(PANEL_Y, SCREEN_H);
}

// ---- button grids (menu, settings) -----------------------------------------

struct GridButton {
  const char *label;
  Action action;
  Panel go;  // panel to switch to when action is None
};

const GridButton MENU[6] = {
    {"Joke", Action::AskJoke, Panel::Home},     {"Fact", Action::AskFact, Panel::Home},
    {"Status", Action::AskStatus, Panel::Home}, {"Roast", Action::AskRoast, Panel::Home},
    {"Sessions", Action::None, Panel::Sessions}, {"Settings", Action::None, Panel::Settings},
};

const GridButton SETTINGS[6] = {
    {"Dimmer", Action::Dimmer, Panel::Settings},   {"Brighter", Action::Brighter, Panel::Settings},
    {"Flip", Action::Flip, Panel::Settings},       {"Recalibrate", Action::Recalibrate, Panel::Home},
    {"v" FW_VERSION, Action::None, Panel::Settings}, {"Back", Action::None, Panel::Home},
};

void gridRect(int i, int &x, int &y, int &w, int &h) {
  w = 70;
  h = 68;
  x = 8 + (i % 3) * 77;
  y = PANEL_Y + 8 + (i / 3) * 76;
}

void drawGrid(Gfx &g, const GridButton *buttons) {
  for (int i = 0; i < 6; i++) {
    int x, y, w, h;
    gridRect(i, x, y, w, h);
    if (!gfx::visible(y, h)) continue;
    const bool inert = buttons[i].action == Action::None && buttons[i].go == s_panel;
    if (!inert) g.fillSmoothRoundRect(x, y, w, h, 12, theme::PANEL, theme::BG);
    const char *label = buttons[i].label;
    // "Recalibrate" is too long for one button line at this size.
    if (!strcmp(label, "Recalibrate")) label = "Recal";
    text::draw(g, text::SMALL, label, x + w / 2, y + h / 2, inert ? theme::TEXT_DIM : theme::TEXT, MC_DATUM);
  }
}

int gridHit(int tx, int ty) {
  for (int i = 0; i < 6; i++) {
    int x, y, w, h;
    gridRect(i, x, y, w, h);
    if (tx >= x - 3 && tx < x + w + 3 && ty >= y - 3 && ty < y + h + 3) return i;
  }
  return -1;
}

// ---- session list ----------------------------------------------------------

void drawSessions(Gfx &g) {
  const AppState &S = *s_state;
  text::draw(g, text::SMALL, "Claude sessions", 14, PANEL_Y + 6, theme::TEXT_DIM);
  if (S.sessionCount == 0) {
    text::draw(g, text::SMALL, s_linked ? "None open right now" : "Waiting for the PC bridge", 14, PANEL_Y + 34,
               theme::TEXT);
    return;
  }
  for (int i = 0; i < S.sessionCount; i++) {
    const Session &se = S.sessions[i];
    const int y = PANEL_Y + 30 + i * 21;
    if (!gfx::visible(y - 2, 24)) continue;
    const char *label = "idle";
    uint16_t colour = theme::TEXT_DIM;
    if (se.state == SessState::Working) {
      label = "working";
      colour = theme::BLUE;
    } else if (se.state == SessState::Waiting) {
      label = "needs you";
      colour = theme::AMBER;
    } else if (se.state == SessState::Done) {
      label = "ready";
      colour = theme::GREEN;
    }
    g.fillSmoothCircle(20, y + 8, 4, colour, theme::BG);

    // Trim the name so it never runs into the state label.
    char name[sizeof(se.name)];
    strlcpy(name, se.name, sizeof(name));
    const int room = 228 - text::width(text::SMALL, label) - 10 - 34;
    for (int n = strlen(name); n > 3 && text::width(text::SMALL, name) > room; n--) {
      name[n - 1] = 0;
      name[n - 2] = '.';
      name[n - 3] = '.';
    }
    text::draw(g, text::SMALL, name, 34, y, theme::TEXT);
    text::draw(g, text::SMALL, label, 228, y, colour, TR_DATUM);
  }
}

}  // namespace

// ---- public ----------------------------------------------------------------

void begin(const AppState *state) { s_state = state; }

Panel panel() { return s_panel; }

void show(Panel p) {
  if (p != Panel::Bubble) s_queued = 0;  // leaving the bubble drops anything still waiting
  s_panel = p;
  s_panelSince = millis();
  gfx::invalidate(PANEL_Y, SCREEN_H);
}

void say(const char *msg, uint32_t holdMs) {
  if (s_panel == Panel::Bubble) {
    if (s_queued < QUEUE_MAX) {
      strlcpy(s_queue[s_queued].text, msg, sizeof(s_queue[0].text));
      s_queue[s_queued].holdMs = holdMs;
      s_queued++;
    }
    return;
  }
  present(msg, holdMs);
}

bool talking() { return s_panel == Panel::Bubble && (int)s_revealed < s_pageChars; }

void setLinked(bool linked) {
  if (linked == s_linked) return;
  s_linked = linked;
  gfx::invalidateAll();
}

void statsChanged() {
  // Redraw only when something visible actually changed.
  static Stats shown;
  static char shownClock[6] = "";
  const Stats &st = s_state->stats;
  if (strcmp(shownClock, st.clock)) {
    strlcpy(shownClock, st.clock, sizeof(shownClock));
    gfx::invalidate(0, TOP_H);
  }
  const bool same = shown.gpuValid == st.gpuValid && shown.gpuTemp == st.gpuTemp && shown.gpuUtil == st.gpuUtil &&
                    shown.vramUsed / 103 == st.vramUsed / 103 && shown.h5 == st.h5 && shown.d7 == st.d7 &&
                    shown.h5Min == st.h5Min && shown.d7Min == st.d7Min && shown.tokens / 1000 == st.tokens / 1000;
  if (!same) {
    shown = st;
    if (s_panel == Panel::Home) gfx::invalidate(PANEL_Y, SCREEN_H);
  }
}

void sessionsChanged() {
  gfx::invalidate(0, TOP_H);
  if (s_panel == Panel::Sessions || s_panel == Panel::Home) gfx::invalidate(PANEL_Y, SCREEN_H);
}

Action handleTouch(const touch::Event &ev) {
  using touch::Gesture;
  if (ev.g == Gesture::None) return Action::None;

  if (ev.y < STAGE_H) {
    if (ev.g == Gesture::Tap) return Action::Pet;
    if (ev.g == Gesture::LongPress) show(Panel::Menu);
    return Action::None;
  }

  switch (s_panel) {
    case Panel::Home:
      if (ev.g == Gesture::Tap) show(Panel::Menu);
      if (ev.g == Gesture::SwipeLeft || ev.g == Gesture::SwipeRight) show(Panel::Sessions);
      break;
    case Panel::Bubble:
      if (ev.g == Gesture::Tap) advanceBubble();
      break;
    case Panel::Sessions:
      show(Panel::Home);
      break;
    case Panel::Menu:
    case Panel::Settings: {
      if (ev.g != Gesture::Tap) {
        show(Panel::Home);
        break;
      }
      const GridButton *buttons = s_panel == Panel::Menu ? MENU : SETTINGS;
      const int hit = gridHit(ev.x, ev.y);
      if (hit < 0) {
        show(Panel::Home);
        break;
      }
      const GridButton &b = buttons[hit];
      if (b.action == Action::None && b.go == s_panel) break;  // a label, not a button
      show(b.go);
      return b.action;
    }
  }
  return Action::None;
}

void tick(uint32_t now) {
  s_now = now;

  static uint32_t lastTop = 0;
  if (topAnimating() && now - lastTop >= 100) {
    lastTop = now;
    gfx::invalidate(0, TOP_H);
  }

  if (s_panel == Panel::Bubble) {
    if ((int)s_revealed < s_pageChars) {
      s_revealed += (now - s_lastTypeMs) / 1000.0f * CHARS_PER_S;
      if (s_revealed > s_pageChars) s_revealed = (float)s_pageChars;
      if ((int)s_revealed != s_lastShown) {
        s_lastShown = (int)s_revealed;
        gfx::invalidate(PANEL_Y, SCREEN_H);
      }
    } else {
      if (s_typedAt == 0) s_typedAt = now;
      const uint32_t hold = s_holdMs ? s_holdMs : 2500u + 55u * (uint32_t)s_pageChars;
      if (now - s_typedAt > hold) advanceBubble();
    }
    s_lastTypeMs = now;
  } else if ((s_panel == Panel::Menu || s_panel == Panel::Settings || s_panel == Panel::Sessions) &&
             now - s_panelSince > 12000) {
    show(Panel::Home);  // forgotten menus close themselves
  }
}

void draw(Gfx &g, int y0, int y1) {
  drawTop(g);
  if (y1 <= PANEL_Y) return;
  switch (s_panel) {
    case Panel::Home: drawHome(g); break;
    case Panel::Bubble: drawBubble(g); break;
    case Panel::Menu: drawGrid(g, MENU); break;
    case Panel::Settings: drawGrid(g, SETTINGS); break;
    case Panel::Sessions: drawSessions(g); break;
  }
}

}  // namespace ui
