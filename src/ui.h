// Everything on screen that is not the buddy: the clock and session dots above
// it, and the lower panel (stats, speech bubble, menu, session list, settings).
#pragma once
#include "gfx.h"
#include "state.h"
#include "touch.h"

namespace ui {

enum class Panel : uint8_t { Home, Bubble, Menu, Sessions, Settings };

// Things a touch can ask the app to do.
enum class Action : uint8_t {
  None,
  Pet,          // the buddy itself was tapped
  AskJoke,
  AskFact,
  AskStatus,
  AskRoast,
  Dimmer,
  Brighter,
  Flip,
  Recalibrate,
};

void begin(const AppState *state);

Panel panel();
void show(Panel p);

// Speech bubble. holdMs = how long it stays after the text has appeared (0 = by length).
void say(const char *text, uint32_t holdMs = 0);
bool talking();  // true while the bubble is still typing

void setLinked(bool linked);
void statsChanged();
void sessionsChanged();

Action handleTouch(const touch::Event &ev);
void tick(uint32_t nowMs);
void draw(Gfx &g, int y0, int y1);

}  // namespace ui
