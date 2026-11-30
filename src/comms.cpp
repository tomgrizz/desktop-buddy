#include "comms.h"

#include "config.h"

namespace comms {

static MessageFn s_onMessage = nullptr;
static char s_line[2048];
static size_t s_len = 0;
static bool s_overflow = false;
static bool s_everReceived = false;
static uint32_t s_lastRxMs = 0;

void begin(MessageFn onMessage) {
  s_onMessage = onMessage;
  Serial.setRxBufferSize(4096);
  Serial.begin(LINK_BAUD);
  Serial.write('\n');  // terminate any boot-ROM noise so our first line parses cleanly
}

static void dispatch() {
  if (s_line[0] != '{') return;  // not ours
  JsonDocument doc;
  if (deserializeJson(doc, s_line, s_len)) return;
  s_everReceived = true;
  s_lastRxMs = millis();
  if (s_onMessage) s_onMessage(doc);
}

void tick() {
  while (Serial.available()) {
    const int c = Serial.read();
    if (c == '\n') {
      if (!s_overflow && s_len) {
        s_line[s_len] = 0;
        dispatch();
      }
      s_len = 0;
      s_overflow = false;
    } else if (c != '\r') {
      if (s_len < sizeof(s_line) - 1) {
        s_line[s_len++] = (char)c;
      } else {
        s_overflow = true;  // drop the oversized line
      }
    }
  }
}

void send(JsonDocument &msg) {
  serializeJson(msg, Serial);
  Serial.write('\n');
}

uint32_t msSinceLastMessage() {
  return s_everReceived ? millis() - s_lastRxMs : UINT32_MAX;
}

}  // namespace comms
