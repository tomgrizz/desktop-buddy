// The buddy itself: a procedurally drawn fish whose pose is tweened between
// moods, with idle animation (blinking, glancing, swimming) layered on top.
#pragma once
#include "gfx.h"

namespace face {

enum class Mood : uint8_t {
  Idle,
  Happy,
  Thinking,
  Working,
  Celebrate,
  NeedsYou,
  Hot,
  Asleep,
  Tickled,
  Annoyed,
  Lonely,
  COUNT
};

// Shown on the lure above its head (and mirrored on the board's LED by the app).
enum class Status : uint8_t { None, Done, NeedsYou, Hot, Busy };

void begin();
void setMood(Mood mood);
Mood mood();
void setStatus(Status status);
void setTalking(bool talking);  // mouth moves while a speech bubble is typing
void poke(int x, int y);        // a heart floats up from where the buddy was touched

bool update(uint32_t nowMs);    // advance the animation; true if the picture changed
void draw(Gfx &g, int y0, int y1);

const char *moodName(Mood mood);
bool moodFromName(const char *name, Mood &out);

}  // namespace face
