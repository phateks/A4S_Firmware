#pragma once
#include <Arduino.h>

namespace web {

void begin();
// Push live updates to connected browsers (inputs, device states, status).
void loop(uint32_t now, uint32_t changedDevs);

}  // namespace web
