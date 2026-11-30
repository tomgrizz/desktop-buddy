// What the buddy knows about the PC, as last reported by the bridge.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

enum class SessState : uint8_t { Idle, Working, Waiting, Done };

struct Session {
  char name[22];
  SessState state;
  bool alert;  // done / waiting and not yet acknowledged by the user
};

struct Stats {
  bool gpuValid = false;
  int16_t gpuTemp = 0;   // deg C
  int16_t gpuUtil = 0;   // %
  int16_t gpuPower = 0;  // W
  int32_t vramUsed = 0;  // MiB
  int32_t vramTotal = 0;

  int16_t h5 = -1;       // Claude 5-hour limit used %, -1 = unknown
  int16_t d7 = -1;       // weekly limit used %
  int32_t h5Min = -1;    // minutes until the window resets, -1 = unknown
  int32_t d7Min = -1;
  uint32_t tokens = 0;   // tokens processed today (excluding cache reads)
  uint32_t tokensOut = 0;

  uint32_t idleS = 0;    // seconds since the user touched keyboard/mouse
  char clock[6] = "";
};

struct Thresholds {
  int16_t hotC = 80;      // GPU temperature that makes the buddy sweat
  int16_t busyUtil = 50;  // GPU load that counts as "working"
  int16_t warnPct = 80;   // usage-limit warning level
  uint32_t napS = 600;    // user idle time before the buddy naps
};

constexpr int MAX_SESSIONS = 6;

struct AppState {
  Stats stats;
  Thresholds limits;
  Session sessions[MAX_SESSIONS];
  uint8_t sessionCount = 0;
  bool everLinked = false;

  bool anyAlert(SessState st) const {
    for (int i = 0; i < sessionCount; i++) {
      if (sessions[i].state == st && sessions[i].alert) return true;
    }
    return false;
  }
  bool any(SessState st) const {
    for (int i = 0; i < sessionCount; i++) {
      if (sessions[i].state == st) return true;
    }
    return false;
  }
};

namespace state {

void applyStats(AppState &s, JsonDocument &msg);
void applySessions(AppState &s, JsonDocument &msg);
void applyConfig(AppState &s, JsonDocument &msg);

}  // namespace state
