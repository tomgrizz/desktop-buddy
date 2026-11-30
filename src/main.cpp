// Desktop Buddy firmware.
// The PC bridge sends stats, Claude session states and things to say over USB
// serial; this decides the buddy's mood, draws it, and reports touches back.

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>

#include "calib.h"
#include "comms.h"
#include "config.h"
#include "face.h"
#include "gfx.h"
#include "led.h"
#include "state.h"
#include "theme.h"
#include "touch.h"
#include "ui.h"

using face::Mood;

static AppState S;
static Preferences s_prefs;
static uint8_t s_rot = 0;
static uint8_t s_backlight = 255;

static bool s_wantShot = false;
static uint16_t s_fps = 0;
static uint32_t s_frameUsMax = 0, s_frameUsReport = 0;

static uint32_t s_lastStatsMs = 0;
static Mood s_transient = Mood::Idle;  // short reaction that overrides the base mood
static Timeout s_transientTimer;
static Mood s_forced = Mood::Idle;     // set over serial for testing
static Timeout s_forcedTimer;
static Timeout s_thinkingTimer;        // waiting for the brain to answer
static Timeout s_awakeTimer;           // touched recently: do not nap
static uint8_t s_pokes = 0;
static uint32_t s_touchCount = 0;      // real (not simulated) gestures seen, for diagnostics
static uint32_t s_pokeWindowStart = 0;

static const uint32_t LINK_TIMEOUT_MS = 10000;
static const uint32_t LONELY_BEFORE_SLEEP_MS = 60000;

// ---------------------------------------------------------------- helpers

static bool linked(uint32_t now) { return S.everLinked && now - s_lastStatsMs < LINK_TIMEOUT_MS; }

static void react(Mood mood, uint32_t ms) {
  s_transient = mood;
  s_transientTimer.set(millis(), ms);
}

static void setRotation(uint8_t rot) {
  s_rot = (rot == 2) ? 2 : 0;
  gfx::setRotation(s_rot);
  touch::setRotation(s_rot);
  s_prefs.putUChar("rot", s_rot);
}

static void setBacklight(int level) {
  s_backlight = (uint8_t)constrain(level, 16, 255);
  s_prefs.putUChar("bl", s_backlight);
}

static void sendStatus(const char *type) {
  JsonDocument doc;
  doc["t"] = type;
  doc["fw"] = FW_VERSION;
  doc["mood"] = face::moodName(face::mood());
  doc["panel"] = (int)ui::panel();
  doc["cal"] = touch::hasCalibration();
  doc["rot"] = s_rot;
  doc["bl"] = s_backlight;
  doc["heap"] = ESP.getFreeHeap();
  doc["block"] = ESP.getMaxAllocHeap();
  doc["fps"] = s_fps;
  doc["frame_us"] = s_frameUsReport;
  doc["touches"] = s_touchCount;
  doc["up"] = millis();
  comms::send(doc);
}

static void ask(const char *kind) {
  const uint32_t now = millis();
  if (!linked(now)) {
    ui::say("I can't reach the PC right now.");
    return;
  }
  JsonDocument doc;
  doc["t"] = "ask";
  doc["kind"] = kind;
  comms::send(doc);
  s_thinkingTimer.set(now, 30000);
}

// ---------------------------------------------------------------- mood

static void resolveMood(uint32_t now) {
  const bool link = linked(now);
  ui::setLinked(link);

  const Stats &st = S.stats;
  const bool waiting = link && S.anyAlert(SessState::Waiting);
  const bool done = link && S.anyAlert(SessState::Done);
  const bool hot = link && st.gpuValid && st.gpuTemp >= S.limits.hotC;
  const bool busy = link && (S.any(SessState::Working) || (st.gpuValid && st.gpuUtil >= S.limits.busyUtil));
  const bool awake = s_awakeTimer.active(now);
  const bool napping = link && st.idleS >= S.limits.napS && !awake;

  Mood mood;
  if (s_forcedTimer.active(now)) {
    mood = s_forced;
  } else if (s_transientTimer.active(now)) {
    mood = s_transient;
  } else if (waiting) {
    mood = Mood::NeedsYou;
  } else if (!link) {
    const uint32_t alone = S.everLinked ? now - s_lastStatsMs : now;
    if (!S.everLinked && now < 8000) {
      mood = Mood::Idle;  // just booted; give the bridge a moment
    } else {
      mood = (alone > LONELY_BEFORE_SLEEP_MS && !awake) ? Mood::Asleep : Mood::Lonely;
    }
  } else if (s_thinkingTimer.active(now)) {
    mood = Mood::Thinking;
  } else if (hot) {
    mood = Mood::Hot;
  } else if (napping) {
    mood = Mood::Asleep;
  } else if (busy) {
    mood = Mood::Working;
  } else if (done) {
    mood = Mood::Happy;
  } else {
    mood = Mood::Idle;
  }
  face::setMood(mood);

  // The fish's lure and the board LED carry the same status.
  face::Status status = face::Status::None;
  if (waiting) {
    status = face::Status::NeedsYou;
  } else if (done) {
    status = face::Status::Done;
  } else if (hot) {
    status = face::Status::Hot;
  } else if (busy) {
    status = face::Status::Busy;
  }
  static face::Status shownStatus = face::Status::None;
  if (status != shownStatus) {
    shownStatus = status;
    face::setStatus(status);
    switch (status) {
      case face::Status::NeedsYou: led::pulse(255, 150, 0, 900); break;
      case face::Status::Done: led::pulse(0, 255, 70, 1800); break;
      case face::Status::Hot: led::pulse(255, 0, 0, 1200); break;
      default: led::off(); break;
    }
  }

  static int shownBacklight = -1;
  const int target = mood == Mood::Asleep ? max(10, s_backlight / 5) : s_backlight;
  if (target != shownBacklight) {
    shownBacklight = target;
    gfx::setBacklight((uint8_t)target);
  }
}

// ---------------------------------------------------------------- input

static void handleAction(ui::Action action, const touch::Event &ev) {
  const uint32_t now = millis();
  switch (action) {
    case ui::Action::Pet:
      if (S.anyAlert(SessState::Waiting) || S.anyAlert(SessState::Done)) {
        JsonDocument doc;
        doc["t"] = "ack";
        comms::send(doc);
        react(Mood::Happy, 1800);
        face::poke(ev.x, ev.y);
        break;
      }
      if (now - s_pokeWindowStart > 4000) {
        s_pokeWindowStart = now;
        s_pokes = 0;
      }
      if (++s_pokes >= 6) {
        s_pokes = 0;
        react(Mood::Annoyed, 3500);
      } else {
        react(Mood::Tickled, 1300);
        face::poke(ev.x, ev.y);
      }
      break;
    case ui::Action::AskJoke: ask("joke"); break;
    case ui::Action::AskFact: ask("fact"); break;
    case ui::Action::AskStatus: ask("status"); break;
    case ui::Action::AskRoast: ask("roast"); break;
    case ui::Action::Dimmer: setBacklight(s_backlight - 40); break;
    case ui::Action::Brighter: setBacklight(s_backlight + 40); break;
    case ui::Action::Flip: setRotation(s_rot == 0 ? 2 : 0); break;
    case ui::Action::Recalibrate: calib::start(); break;
    default: break;
  }
}

static void onMessage(JsonDocument &msg) {
  const char *t = msg["t"] | "";
  const uint32_t now = millis();

  if (!strcmp(t, "stats")) {
    state::applyStats(S, msg);
    s_lastStatsMs = now;
    ui::statsChanged();
  } else if (!strcmp(t, "sessions")) {
    state::applySessions(S, msg);
    ui::sessionsChanged();
  } else if (!strcmp(t, "event")) {
    const char *kind = msg["kind"] | "";
    const char *name = msg["name"] | "Claude";
    const char *detail = msg["text"] | "";
    char buf[200];
    s_awakeTimer.set(now, 20000);
    if (!strcmp(kind, "done")) {
      snprintf(buf, sizeof(buf), "%s is ready for you.", name);
      react(Mood::Celebrate, 3200);
      ui::say(buf, 5000);
    } else if (!strcmp(kind, "needs_input")) {
      if (detail[0]) {
        snprintf(buf, sizeof(buf), "%s: %s", name, detail);
      } else {
        snprintf(buf, sizeof(buf), "%s needs you.", name);
      }
      ui::say(buf, 8000);
    }
  } else if (!strcmp(t, "say")) {
    s_thinkingTimer.clear();
    Mood mood;
    if (face::moodFromName(msg["mood"] | "", mood)) react(mood, 5000);
    ui::say(msg["text"] | "", (msg["ttl"] | 0u) * 1000u);
  } else if (!strcmp(t, "cfg")) {
    state::applyConfig(S, msg);
    if (msg["bl"].is<int>()) setBacklight(msg["bl"].as<int>());
    if (msg["rot"].is<int>()) setRotation((uint8_t)msg["rot"].as<int>());
  } else if (!strcmp(t, "hello")) {
    sendStatus("hello");
  } else if (!strcmp(t, "ping")) {
    sendStatus("pong");
  } else if (!strcmp(t, "shot")) {
    s_wantShot = true;
  } else if (!strcmp(t, "recal")) {
    calib::start();
  }
  // ---- testing aids ----
  else if (!strcmp(t, "tap")) {
    touch::inject(touch::Gesture::Tap, msg["x"] | 0, msg["y"] | 0);
  } else if (!strcmp(t, "long")) {
    touch::inject(touch::Gesture::LongPress, msg["x"] | 0, msg["y"] | 0);
  } else if (!strcmp(t, "mood")) {
    Mood mood;
    if (face::moodFromName(msg["m"] | "", mood)) {
      s_forced = mood;
      s_forcedTimer.set(now, msg["ms"] | 5000u);
    } else {
      s_forcedTimer.clear();
    }
  } else if (!strcmp(t, "panel")) {
    ui::show((ui::Panel)constrain(msg["p"] | 0, 0, 4));
  }
}

// ---------------------------------------------------------------- main

static void drawApp(Gfx &g, int y0, int y1) {
  if (y0 < STAGE_H) face::draw(g, y0, y1);
  ui::draw(g, y0, y1);
}

static DrawFn currentDraw() { return calib::active() ? calib::draw : drawApp; }

void setup() {
  pinMode(PIN_AMP_EN, OUTPUT);
  digitalWrite(PIN_AMP_EN, HIGH);  // amplifier off
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);

  comms::begin(onMessage);
  led::begin();

  s_prefs.begin("buddy", false);
  s_rot = s_prefs.getUChar("rot", 0) == 2 ? 2 : 0;
  s_backlight = s_prefs.getUChar("bl", 255);

  if (!gfx::begin(s_rot)) {
    JsonDocument doc;
    doc["t"] = "error";
    doc["msg"] = "could not allocate render strip";
    comms::send(doc);
    led::set(255, 0, 0);
    while (true) delay(1000);
  }
  touch::begin(s_rot);
  ui::begin(&S);
  face::begin();

  // First boot, or BOOT held during power-up: calibrate the touch panel.
  if (!touch::hasCalibration() || digitalRead(PIN_BOOT_BTN) == LOW) calib::start();

  gfx::flush(currentDraw());
  gfx::setBacklight(s_backlight, false);
  sendStatus("hello");
}

void loop() {
  static uint32_t fpsWindowStart = 0, lastFrame = 0, bootHeldSince = 0;
  static uint16_t frames = 0;
  static bool wasCalibrating = false;

  comms::tick();
  const uint32_t now = millis();
  gfx::tick(now);

  // Holding BOOT for 1.5 s starts calibration, in case touch is too far off to use.
  if (digitalRead(PIN_BOOT_BTN) == LOW) {
    if (!bootHeldSince) bootHeldSince = now;
    if (now - bootHeldSince > 1500 && !calib::active()) calib::start();
  } else {
    bootHeldSince = 0;
  }

  if (calib::active()) {
    calib::tick(now);
    wasCalibrating = true;
  } else {
    if (wasCalibrating) {
      wasCalibrating = false;
      gfx::invalidateAll();
    }
    const touch::Event ev = touch::poll();
    if (ev.g != touch::Gesture::None) {
      if (!ev.simulated) s_touchCount++;
      s_awakeTimer.set(now, 60000);
      handleAction(ui::handleTouch(ev), ev);
    }
    ui::tick(now);
    resolveMood(now);
    face::setTalking(ui::talking());
    if (now - lastFrame >= 33) {
      lastFrame = now;
      if (face::update(now)) gfx::invalidate(0, STAGE_H);
    }
  }

  if (s_wantShot) {
    s_wantShot = false;
    gfx::screenshot(currentDraw(), Serial);
  }

  if (gfx::dirty()) {
    const uint32_t start = micros();
    gfx::flush(currentDraw());
    const uint32_t took = micros() - start;
    if (took > s_frameUsMax) s_frameUsMax = took;
    frames++;
  }
  if (now - fpsWindowStart >= 1000) {
    s_fps = frames;
    s_frameUsReport = s_frameUsMax;
    frames = 0;
    s_frameUsMax = 0;
    fpsWindowStart = now;
  }

  led::tick();
}
