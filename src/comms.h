// Serial link to the PC bridge: one JSON object per line, both directions.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

namespace comms {

typedef void (*MessageFn)(JsonDocument &msg);

void begin(MessageFn onMessage);
void tick();                    // read and dispatch complete lines
void send(JsonDocument &msg);   // serialise + newline
uint32_t msSinceLastMessage();  // UINT32_MAX if nothing has been received yet

}  // namespace comms
