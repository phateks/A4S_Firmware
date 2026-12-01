#include "logic.h"
#include <math.h>

static inline uint32_t stamp(uint32_t now) { return now ? now : 1; }  // 0 means "released"

int Engine::find(const std::string& id) const {
  for (size_t i = 0; i < cfg_.size(); ++i)
    if (cfg_[i].id == id) return (int)i;
  return -1;
}

void Engine::configure(const std::vector<DevCfg>& devs) {
  std::vector<DevState> ns(devs.size());
  for (size_t i = 0; i < devs.size(); ++i) {
    int old = find(devs[i].id);
    if (old >= 0) ns[i] = st_[old];
  }
  cfg_ = devs;
  st_ = ns;
  rt_.assign(devs.size(), Rt());
  for (size_t i = 0; i < devs.size(); ++i) {
    rt_[i].tA.assign(devs[i].inA.size(), 0);
    rt_[i].tB.assign(devs[i].inB.size(), 0);
  }
  for (int o = 0; o < N_OUT; ++o) outOwner_[o] = -1;
  for (size_t i = 0; i < cfg_.size(); ++i)
    if (cfg_[i].out < N_OUT) outOwner_[cfg_[i].out] = (int)i;
  // Unbound outputs go to 0
  for (int o = 0; o < N_OUT; ++o) {
    if (outOwner_[o] < 0 && !(reserved_ & (1u << o))) {
      duty_[o] = 0;
      if (outFn_) outFn_((uint8_t)o, 0, ctx_);
    }
  }
  // Follow-mode switches take the current input state
  if (init_)
    for (size_t i = 0; i < cfg_.size(); ++i)
      if (cfg_[i].type == DT_SWITCH && cfg_[i].mode == SW_FOLLOW) st_[i].on = anyOn(cfg_[i], prev_);
  for (size_t i = 0; i < cfg_.size(); ++i) apply((int)i);
}

bool Engine::anyOn(const DevCfg& c, const bool* in) const {
  for (uint8_t x : c.inA)
    if (x < N_IN && in[x]) return true;
  return false;
}

void Engine::onInputs(const bool* in, uint32_t now) {
  if (!init_) {
    for (int i = 0; i < N_IN; ++i) prev_[i] = in[i];
    init_ = true;
    for (size_t d = 0; d < cfg_.size(); ++d)
      if (cfg_[d].type == DT_SWITCH && cfg_[d].mode == SW_FOLLOW) {
        st_[d].on = anyOn(cfg_[d], in);
        apply((int)d);
      }
    return;
  }
  for (size_t d = 0; d < cfg_.size(); ++d) {
    const DevCfg& c = cfg_[d];
    if (c.type == DT_SWITCH && c.mode == SW_FOLLOW) {
      bool changed = false;
      for (uint8_t x : c.inA)
        if (x < N_IN && in[x] != prev_[x]) changed = true;
      if (changed) {
        bool v = anyOn(c, in);
        if (v != st_[d].on) { st_[d].on = v; apply((int)d); }
      }
      continue;
    }
    for (size_t k = 0; k < c.inA.size(); ++k) {
      uint8_t x = c.inA[k];
      if (x < N_IN && in[x] != prev_[x]) edge((int)d, 0, (int)k, in[x], now);
    }
    for (size_t k = 0; k < c.inB.size(); ++k) {
      uint8_t x = c.inB[k];
      if (x < N_IN && in[x] != prev_[x]) edge((int)d, 1, (int)k, in[x], now);
    }
  }
  for (int i = 0; i < N_IN; ++i) prev_[i] = in[i];
}

void Engine::edge(int d, int list, int idx, bool pressed, uint32_t now) {
  const DevCfg& c = cfg_[d];
  DevState& s = st_[d];
  Rt& r = rt_[d];

  if (c.type == DT_SWITCH) {
    switch (c.mode) {
      case SW_PUSH:
        if (pressed) { s.on = !s.on; apply(d); }
        break;
      case SW_LATCH:
        s.on = !s.on;
        apply(d);
        break;
      case SW_FOLLOW:
        break;  // handled in onInputs() from the full snapshot
    }
    return;
  }

  // Dimmer
  std::vector<uint32_t>& t = list == 0 ? r.tA : r.tB;
  if (pressed) {
    t[idx] = stamp(now);
    r.consumed = false;
  } else {
    bool wasHeld = t[idx] != 0;
    t[idx] = 0;
    if (r.ramping && r.rampList == list && r.rampIdx == idx) {
      r.ramping = false;
    } else if (wasHeld && !r.consumed) {
      // short press: toggle
      s.on = !s.on;
      if (s.on && s.level < 0.01f) s.level = 1.0f;
      apply(d);
    }
  }
}

void Engine::startRamp(int d, int list, int idx, uint32_t now) {
  const DevCfg& c = cfg_[d];
  DevState& s = st_[d];
  Rt& r = rt_[d];
  r.consumed = true;
  int8_t dir;
  if (list == 1) dir = -1;
  else if (!c.inB.empty()) dir = +1;
  else {
    // single-button dimmer
    if (!s.on) dir = +1;
    else if (s.level >= 0.999f) dir = -1;
    else if (s.level <= c.stepPct / 100.0f + 0.001f) dir = +1;
    else dir = (int8_t)-r.lastDir;
  }
  if (!s.on) {
    if (dir < 0) return;  // "down" while off: nothing to do
    s.on = true;
    s.level = c.stepPct / 100.0f;
    apply(d);
  }
  r.lastDir = dir;
  r.rampDir = dir;
  r.ramping = true;
  r.rampList = list;
  r.rampIdx = idx;
  r.lastStep = now;
}

void Engine::tick(uint32_t now) {
  for (size_t d = 0; d < cfg_.size(); ++d) {
    const DevCfg& c = cfg_[d];
    if (c.type != DT_DIMMER) continue;
    Rt& r = rt_[d];
    DevState& s = st_[d];
    if (!r.ramping && !r.consumed) {
      for (int list = 0; list < 2 && !r.ramping && !r.consumed; ++list) {
        std::vector<uint32_t>& t = list == 0 ? r.tA : r.tB;
        for (size_t k = 0; k < t.size(); ++k) {
          if (t[k] && (uint32_t)(now - t[k]) >= c.longMs) {
            startRamp((int)d, list, (int)k, now);
            break;
          }
        }
      }
    }
    if (r.ramping && s.on && (uint32_t)(now - r.lastStep) >= c.tickMs) {
      r.lastStep = now;
      float step = c.stepPct / 100.0f;
      float nl = s.level + r.rampDir * step;
      if (nl > 1.0f) nl = 1.0f;
      if (nl < step) nl = step;  // dimming down never switches off
      if (fabsf(nl - s.level) > 0.0001f) {
        s.level = nl;
        apply((int)d);
      }
    }
  }
}

void Engine::command(int d, int on, float level) {
  if (d < 0 || d >= (int)cfg_.size()) return;
  DevState& s = st_[d];
  if (level >= 0) {
    if (level > 1) level = 1;
    if (level <= 0.0001f) {
      s.on = false;
    } else {
      s.level = level;
      if (on < 0) s.on = true;
    }
  }
  if (on == 0) s.on = false;
  if (on == 1) {
    s.on = true;
    if (s.level < 0.01f) s.level = 1.0f;
  }
  rt_[d].ramping = false;
  apply(d);
}

void Engine::setState(int d, const DevState& s) {
  if (d < 0 || d >= (int)cfg_.size()) return;
  st_[d] = s;
  if (st_[d].level <= 0 || st_[d].level > 1) st_[d].level = 1.0f;
  apply(d);
}

void Engine::apply(int d, bool notify) {
  const DevCfg& c = cfg_[d];
  const DevState& s = st_[d];
  float duty = 0;
  if (s.on) {
    if (c.type == DT_SWITCH) duty = 1.0f;
    else {
      float g = c.gamma > 0.1f ? c.gamma : 1.0f;
      duty = c.minPct / 100.0f + (c.maxPct - c.minPct) / 100.0f * powf(s.level, g);
    }
  }
  if (c.out < N_OUT) {
    duty_[c.out] = duty;
    if (outFn_) outFn_(c.out, duty, ctx_);
  }
  if (notify && chFn_) chFn_(d, ctx_);
}
