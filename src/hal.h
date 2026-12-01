// Hardware access layer for KC868-A4S + IOExtender (fixed, not configurable).
#pragma once
#include <stdint.h>
#include "hw_map.h"

namespace hal {

struct Chip {
  const char* name;
  uint8_t addr;
  bool online;
};

void begin(uint16_t pcaFreq);
void setPcaFrequency(uint16_t hz);
// Read all input chips, debounce. Call every ~10 ms.
void poll(uint32_t now);
const bool* inputs();               // N_IN debounced states, true = active
// Set output duty 0..1 (relays: >= 0.5 = ON). Buffered, written by flush().
void setOutput(uint8_t out, float duty);
void flush();
uint16_t analogRaw(uint8_t i);      // AI1..AI4 -> 0..4095
int chipCount();
const Chip& chip(int i);

}  // namespace hal
