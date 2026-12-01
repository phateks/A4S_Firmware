// Local control logic: wall inputs -> outputs. No Arduino dependencies,
// so it can be unit-tested on a PC (see test/host).
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include "hw_map.h"

enum DevType : uint8_t { DT_SWITCH = 0, DT_DIMMER = 1 };

// Switch input modes:
//  PUSH   - momentary push button: each press toggles
//  LATCH  - normal (latching) wall switch: every flip toggles (staircase style)
//  FOLLOW - output follows the input (ON while any input is ON)
enum SwMode : uint8_t { SW_PUSH = 0, SW_LATCH = 1, SW_FOLLOW = 2 };

struct DevCfg {
  std::string id;      // stable id, used for MQTT topics / HA unique_id
  std::string name;    // friendly name
  DevType type = DT_SWITCH;
  uint8_t out = OUT_NONE;
  // switch: inA = all control inputs
  // dimmer: inA = "up" buttons; inB = "down" buttons.
  //         inB empty -> single-button dimmer (long press alternates direction)
  std::vector<uint8_t> inA, inB;
  SwMode mode = SW_PUSH;
  bool haLight = true;      // switch shown in HA as light (true) or switch (false)
  uint8_t stepPct = 5;      // dim step per tick
  uint16_t tickMs = 100;    // time between dim steps
  uint16_t longMs = 400;    // press longer than this = long press (dimming)
  uint8_t minPct = 0;       // output duty at 1% brightness (0-10V drivers often need an offset)
  uint8_t maxPct = 100;     // output duty at 100% brightness
  float gamma = 1.0f;       // brightness curve
  bool restore = true;      // restore last state after power loss
};

struct DevState {
  bool on = false;
  float level = 1.0f;  // brightness 0..1 (remembered while off)
};

class Engine {
 public:
  Engine() { for (int i = 0; i < N_OUT; ++i) outOwner_[i] = -1; }
  using OutFn = void (*)(uint8_t out, float duty, void* ctx);
  using ChangeFn = void (*)(int dev, void* ctx);

  void setCallbacks(OutFn o, ChangeFn c, void* ctx) { outFn_ = o; chFn_ = c; ctx_ = ctx; }

  // Replace the device list. States of devices whose id still exists are kept.
  // Outputs owned by something else (heating): never reset by configure()
  void setReserved(uint32_t mask) { reserved_ = mask; }
  void configure(const std::vector<DevCfg>& devs);
  // Feed debounced input snapshot (N_IN booleans, true = active).
  void onInputs(const bool* in, uint32_t now);
  // Periodic processing (long presses, dimming ramps).
  void tick(uint32_t now);

  // External command (HA / web). on: -1 keep, 0 off, 1 on. level: <0 keep, else 0..1
  void command(int dev, int on, float level);
  void setState(int dev, const DevState& s);  // restore without side effects on inputs

  int count() const { return (int)cfg_.size(); }
  const DevCfg& cfg(int i) const { return cfg_[i]; }
  const DevState& state(int i) const { return st_[i]; }
  float outDuty(uint8_t out) const { return out < N_OUT ? duty_[out] : 0; }
  int find(const std::string& id) const;
  int deviceForOutput(uint8_t out) const { return out < N_OUT ? outOwner_[out] : -1; }

 private:
  struct Rt {
    std::vector<uint32_t> tA, tB;  // press start time (0 = released)
    bool consumed = false;         // a long press happened during this hold
    bool ramping = false;
    int8_t rampDir = 0, lastDir = -1;
    int rampList = 0, rampIdx = -1;  // which button drives the ramp
    uint32_t lastStep = 0;
  };

  void edge(int d, int list, int idx, bool pressed, uint32_t now);
  void startRamp(int d, int list, int idx, uint32_t now);
  void apply(int d, bool notify = true);
  bool anyOn(const DevCfg& c, const bool* in) const;

  std::vector<DevCfg> cfg_;
  std::vector<DevState> st_;
  std::vector<Rt> rt_;
  bool prev_[N_IN] = {};
  bool init_ = false;
  float duty_[N_OUT] = {};
  int outOwner_[N_OUT];
  uint32_t reserved_ = 0;
  OutFn outFn_ = nullptr;
  ChangeFn chFn_ = nullptr;
  void* ctx_ = nullptr;
};
