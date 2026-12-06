// Shared application state between the I/O task, the network loop and the web server.
#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include "config.h"
#include "logic.h"

#define FW_VERSION "1.2.0"

// Command sent to the I/O task (from MQTT or the web UI)
struct Cmd {
  enum Kind : uint8_t { DEV = 0, RAW_OUT = 1, HEAT_OUT = 2 } kind;
  int16_t dev;    // device index (DEV)
  int8_t on;      // -1 keep, 0 off, 1 on
  float level;    // <0 keep, 0..1
  uint8_t out;    // RAW_OUT: output linear index (only for unbound outputs)
  float duty;     // RAW_OUT
};

namespace app {

extern Config cfg;                 // guarded by mx
extern Engine engine;              // guarded by mx
extern SemaphoreHandle_t mx;
extern QueueHandle_t cmdQ;

// Bits set by the I/O task, consumed by the main loop
extern volatile uint32_t devDirty;   // bit i = device i changed
extern volatile bool inDirty;        // some input changed
extern volatile uint32_t reservedOuts; // outputs driven by the heating logic
extern volatile uint32_t cfgGen;     // incremented on every config apply
extern volatile bool rebootAt;       // reboot requested
extern uint32_t rebootTime;

struct Lock {
  Lock() { xSemaphoreTake(mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mx); }
};

// Validate + store + apply. Returns false with err on validation failure.
// needReboot is set when network settings changed.
bool applyConfigJson(JsonVariantConst j, std::string& err, bool& needReboot);
void sendCmd(const Cmd& c);
float outputDuty(uint8_t out);      // current duty of an output (call under Lock)
void requestReboot(uint32_t delayMs = 800);
std::string uid();                 // "hm_a1b2c3" (from MAC)

// storage.cpp
bool loadConfig(Config& c);
bool saveConfig(const Config& c);
void factoryReset();
void saveStates();                 // device on/level -> NVS (call from main loop, debounced)
void restoreStates();              // NVS -> engine (call once after configure)
bool forceSetupFlag(bool clear);   // one-shot "start in setup AP" flag
void setSetupFlag();

}  // namespace app
