#include "state.h"

namespace state {

void applyStats(AppState &s, JsonDocument &msg) {
  Stats &st = s.stats;

  JsonObject gpu = msg["gpu"];
  st.gpuValid = !gpu.isNull() && gpu["temp"].is<int>();
  if (st.gpuValid) {
    st.gpuTemp = gpu["temp"] | 0;
    st.gpuUtil = gpu["util"] | 0;
    st.gpuPower = gpu["power"] | 0;
    st.vramUsed = gpu["vram_used"] | 0;
    st.vramTotal = gpu["vram_total"] | 0;
  }

  JsonObject cl = msg["cl"];
  st.h5 = cl["h5"] | -1;
  st.d7 = cl["d7"] | -1;
  st.h5Min = cl["h5_min"] | -1;
  st.d7Min = cl["d7_min"] | -1;
  st.tokens = cl["tok"] | 0u;
  st.tokensOut = cl["out"] | 0u;

  st.idleS = msg["idle"] | 0u;
  strlcpy(st.clock, msg["clk"] | "", sizeof(st.clock));
  s.everLinked = true;
}

void applySessions(AppState &s, JsonDocument &msg) {
  s.sessionCount = 0;
  for (JsonObject item : msg["list"].as<JsonArray>()) {
    if (s.sessionCount >= MAX_SESSIONS) break;
    Session &dst = s.sessions[s.sessionCount++];
    strlcpy(dst.name, item["name"] | "claude", sizeof(dst.name));
    const char *st = item["state"] | "idle";
    dst.state = !strcmp(st, "working")   ? SessState::Working
                : !strcmp(st, "waiting") ? SessState::Waiting
                : !strcmp(st, "done")    ? SessState::Done
                                         : SessState::Idle;
    dst.alert = item["alert"] | false;
  }
}

void applyConfig(AppState &s, JsonDocument &msg) {
  Thresholds &t = s.limits;
  if (msg["hot"].is<int>()) t.hotC = msg["hot"];
  if (msg["busy"].is<int>()) t.busyUtil = msg["busy"];
  if (msg["warn"].is<int>()) t.warnPct = msg["warn"];
  if (msg["nap"].is<int>()) t.napS = msg["nap"].as<uint32_t>();
}

}  // namespace state
