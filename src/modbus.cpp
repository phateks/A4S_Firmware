#include "modbus.h"
#include <math.h>
#include "app.h"
#include "mb_core.h"

namespace mb {

static const int RX_PIN = 33, TX_PIN = 32;
static HardwareSerial& U = Serial2;

// ------------------------------------------------------------------ configuration copy
struct Cfg {
  MbBusCfg bus;
  std::vector<MbTemplate> tpls;
  std::vector<std::vector<MbBlock>> plans;
  std::vector<MbDevice> devs;
  std::vector<ZoneCfg> zones;
  HeatCfg heat;
};
static Cfg cfg_;
static uint32_t seenGen_ = 0;

// ------------------------------------------------------------------ runtime (guarded by mx_)
struct DevRt {
  std::vector<float> val;
  std::vector<uint16_t> raw;   // first raw word of each register (for bit read-modify-write)
  std::vector<uint8_t> ok;     // value valid
  bool online = false;
  uint8_t fails = 0;
  uint32_t lastOk = 0, nextPoll = 0;
  uint32_t okCount = 0, errCount = 0;
  bool estHeat = false;        // estimated heating state (no zone / demand register)
};
struct ZoneRt {
  bool heating = false, failsafe = false;
  int8_t written = -1;          // last state written to the output (-1 unknown)
  uint32_t lastWrite = 0;
};
static SemaphoreHandle_t mx_;
static std::vector<DevRt> rt_;
static std::vector<ZoneRt> zrt_;
static bool demand_ = false, pump_ = false;
static uint32_t pumpOffAt_ = 0, lastZones_ = 0;
static uint64_t dirtyDevs_ = 0;
static bool dirtyZones_ = true;

struct Lk {
  Lk() { xSemaphoreTake(mx_, portMAX_DELAY); }
  ~Lk() { xSemaphoreGive(mx_); }
};

// ------------------------------------------------------------------ jobs
enum JobKind : uint8_t { J_NONE, J_SCAN, J_READ, J_WRITE };
struct Hit { uint8_t addr; uint8_t exc; };
struct Job {
  JobKind kind = J_NONE;
  bool running = false, done = false;
  uint8_t from = 1, to = 32, cur = 0;
  uint32_t baud = 9600;
  std::string fmt = "8N1";
  uint16_t timeout = 100;
  uint8_t addr = 1, fc = 3;
  uint16_t start = 0, count = 1;
  uint16_t values[2] = {0, 0};
  uint8_t nval = 1;
  // results
  std::vector<Hit> hits;
  std::vector<uint16_t> regs;
  int8_t result = 0;
  uint8_t exc = 0;
  std::string tx, rx;
  uint32_t ms = 0;
};
static Job job_;

struct WriteReq { int16_t dev, reg; float value; };
static QueueHandle_t writeQ_;

// ------------------------------------------------------------------ UART / transport
static uint32_t curBaud_ = 0;
static std::string curFmt_;

static uint32_t serialCfg(const std::string& f) {
  if (f == "8E1") return SERIAL_8E1;
  if (f == "8O1") return SERIAL_8O1;
  if (f == "8N2") return SERIAL_8N2;
  return SERIAL_8N1;
}

static void openBus(uint32_t baud, const std::string& fmt) {
  if (baud == curBaud_ && fmt == curFmt_) return;
  if (curBaud_) U.end();
  U.begin(baud, serialCfg(fmt), RX_PIN, TX_PIN);
  curBaud_ = baud;
  curFmt_ = fmt;
}

static void hex(std::string& s, const uint8_t* d, size_t n) {
  static const char* H = "0123456789ABCDEF";
  s.clear();
  for (size_t i = 0; i < n; ++i) {
    if (i) s += ' ';
    s += H[d[i] >> 4];
    s += H[d[i] & 15];
  }
}

// Send a request and collect the answer. Returns number of bytes received.
static size_t transact(const uint8_t* req, size_t len, uint8_t* resp, size_t cap, size_t expected,
                       uint16_t timeoutMs, std::string* txLog = nullptr, std::string* rxLog = nullptr) {
  while (U.available()) U.read();
  U.write(req, len);
  U.flush();  // wait until sent
  uint32_t charUs = 11000000UL / (curBaud_ ? curBaud_ : 9600);
  uint32_t gapMs = (uint32_t)(charUs * 4 / 1000) + 2;  // > 3.5 character times
  // Wait for exactly the expected length (known from the request). The UART driver hands
  // bytes over in chunks, so a pause between bytes does NOT mean the frame has ended.
  uint32_t t0 = millis(), last = 0;
  size_t n = 0;
  for (;;) {
    while (U.available() && n < cap) {
      resp[n++] = U.read();
      last = millis();
    }
    if (n >= 5 && (resp[1] & 0x80)) break;  // exception frame (5 bytes)
    if (n >= expected || n >= cap) break;
    uint32_t now = millis();
    if (n == 0 && now - t0 >= timeoutMs) break;                    // no answer
    if (n > 0 && now - t0 >= timeoutMs && now - last > 50) break;  // answer stopped midway
    if (now - t0 >= timeoutMs + 1000u) break;                      // hard limit
    delay(1);
  }
  if (txLog) hex(*txLog, req, len);
  if (rxLog) hex(*rxLog, resp, n);
  delay(gapMs);  // inter-frame silence before the next request
  return n;
}

static MbResult readRegs(uint8_t addr, uint8_t fc, uint16_t start, uint16_t count, uint16_t* out, uint8_t* exc,
                         uint16_t timeout, std::string* tx = nullptr, std::string* rx = nullptr) {
  uint8_t req[8], resp[260];
  size_t l = mbBuildRead(req, addr, fc, start, count);
  size_t n = transact(req, l, resp, sizeof resp, mbExpectedLen(fc, count), timeout, tx, rx);
  return mbParseRead(resp, n, addr, fc, count, out, exc);
}

static MbResult writeFrame(const uint8_t* req, size_t l, uint8_t addr, uint8_t fc, uint8_t* exc, uint16_t timeout,
                           std::string* tx = nullptr, std::string* rx = nullptr) {
  uint8_t resp[32];
  size_t n = transact(req, l, resp, sizeof resp, 8, timeout, tx, rx);
  return mbParseWrite(resp, n, addr, fc, exc);
}

// ------------------------------------------------------------------ config reload
static void reload() {
  Cfg n;
  {
    app::Lock l;
    n.bus = app::cfg.bus;
    n.tpls = app::cfg.tpls;
    n.devs = app::cfg.mbdevs;
    n.zones = app::cfg.zones;
    n.heat = app::cfg.heat;
  }
  for (const MbTemplate& t : n.tpls) n.plans.push_back(mbPlan(t));
  Lk k;
  cfg_ = n;
  rt_.assign(cfg_.devs.size(), DevRt());
  for (size_t i = 0; i < cfg_.devs.size(); ++i) {
    size_t nr = cfg_.tpls[cfg_.devs[i].tplIdx].regs.size();
    rt_[i].val.assign(nr, 0);
    rt_[i].raw.assign(nr, 0);
    rt_[i].ok.assign(nr, 0);
  }
  zrt_.assign(cfg_.zones.size(), ZoneRt());
  dirtyDevs_ = ~0ULL;
  dirtyZones_ = true;
  curBaud_ = 0;  // force re-open with the (maybe) new settings
  Serial.printf("[mb] config: %u templates, %u devices, %u zones, %lu baud %s\n", (unsigned)cfg_.tpls.size(),
                (unsigned)cfg_.devs.size(), (unsigned)cfg_.zones.size(), (unsigned long)cfg_.bus.baud,
                cfg_.bus.fmt.c_str());
}

// ------------------------------------------------------------------ polling
static void pollDevice(int d, uint32_t now) {
  const MbDevice& dev = cfg_.devs[d];
  const MbTemplate& t = cfg_.tpls[dev.tplIdx];
  const std::vector<MbBlock>& plan = cfg_.plans[dev.tplIdx];
  bool answered = false;
  std::vector<std::pair<int, float>> vals;
  std::vector<std::pair<int, uint16_t>> raws;
  std::vector<int> bad;
  uint16_t buf[64];
  for (const MbBlock& b : plan) {
    uint8_t exc = 0;
    MbResult r = readRegs(dev.addr, b.fc, b.start, b.count, buf, &exc, cfg_.bus.timeoutMs);
    if (r == MB_OK) {
      answered = true;
      for (int ri : b.regs) {
        const MbReg& g = t.regs[ri];
        const uint16_t* p = buf + (g.addr - b.start);
        vals.push_back({ri, mbDecode(g, p, t.wordSwap)});
        raws.push_back({ri, p[0]});
      }
    } else {
      if (r == MB_EXCEPTION) answered = true;  // device is there, register isn't
      for (int ri : b.regs) bad.push_back(ri);
    }
  }
  Lk k;
  DevRt& rt = rt_[d];
  bool changed = false;
  for (auto& v : vals) {
    if (!rt.ok[v.first] || fabsf(rt.val[v.first] - v.second) > 1e-6f) changed = true;
    rt.val[v.first] = v.second;
    rt.ok[v.first] = 1;
  }
  for (auto& r : raws) rt.raw[r.first] = r.second;
  for (int ri : bad)
    if (rt.ok[ri]) { rt.ok[ri] = 0; changed = true; }
  if (answered) {
    rt.okCount++;
    rt.lastOk = now;
    rt.fails = 0;
    if (!rt.online) { rt.online = true; changed = true; }
  } else {
    rt.errCount++;
    if (++rt.fails >= 3 && rt.online) {
      rt.online = false;
      changed = true;
      Serial.printf("[mb] %s (#%u) not responding\n", dev.id.c_str(), dev.addr);
    }
  }
  rt.nextPoll = now + t.pollMs;
  if (changed && d < 64) dirtyDevs_ |= 1ULL << d;
}

static void doWrite(const WriteReq& w) {
  if (w.dev < 0 || w.dev >= (int)cfg_.devs.size()) return;
  const MbDevice& dev = cfg_.devs[w.dev];
  const MbTemplate& t = cfg_.tpls[dev.tplIdx];
  if (w.reg < 0 || w.reg >= (int)t.regs.size()) return;
  const MbReg& g = t.regs[w.reg];
  if (!g.rw) return;
  uint16_t cur;
  bool known;
  {
    Lk k;
    cur = rt_[w.dev].raw[w.reg];
    known = rt_[w.dev].ok[w.reg];
  }
  if (g.type == MT_BIT && g.fc == 3 && !known) {
    // bit inside a holding register: never write without knowing the other bits
    uint16_t v1;
    uint8_t e1 = 0;
    if (readRegs(dev.addr, 3, g.addr, 1, &v1, &e1, cfg_.bus.timeoutMs) != MB_OK) {
      Serial.printf("[mb] write %s.%s skipped: cannot read the register first\n", dev.id.c_str(), g.id.c_str());
      return;
    }
    cur = v1;
  }
  uint16_t v[2];
  int n = mbEncode(g, w.value, cur, t.wordSwap, v);
  uint8_t req[16], exc = 0;
  size_t l;
  uint8_t fc;
  if (g.fc == 1) { l = mbBuildWriteCoil(req, dev.addr, g.addr, v[0] != 0); fc = 5; }
  else if (n == 1 && !t.fc16) { l = mbBuildWriteReg(req, dev.addr, g.addr, v[0]); fc = 6; }
  else { l = mbBuildWriteRegs(req, dev.addr, g.addr, v, n); fc = 16; }
  MbResult r = writeFrame(req, l, dev.addr, fc, &exc, cfg_.bus.timeoutMs);
  if (r != MB_OK) {
    // one retry
    r = writeFrame(req, l, dev.addr, fc, &exc, cfg_.bus.timeoutMs);
  }
  Serial.printf("[mb] write %s.%s = %.3f -> %s\n", dev.id.c_str(), g.id.c_str(), w.value,
                r == MB_OK ? "ok" : (r == MB_EXCEPTION ? mbExceptionText(exc) : "fără răspuns"));
  Lk k;
  if (r == MB_OK) {
    rt_[w.dev].val[w.reg] = g.fc == 1 || g.type == MT_BIT ? (w.value >= 0.5f ? 1 : 0) : w.value;
    rt_[w.dev].raw[w.reg] = v[0];
    rt_[w.dev].ok[w.reg] = 1;
    if (w.dev < 64) dirtyDevs_ |= 1ULL << w.dev;
  }
  rt_[w.dev].nextPoll = millis() + 150;  // read back soon
}

// ------------------------------------------------------------------ zones
static void setLocal(uint8_t out, bool on) {
  if (out >= N_OUT) return;
  Cmd c{};
  c.kind = Cmd::HEAT_OUT;
  c.out = out;
  c.duty = on ? 1.0f : 0.0f;
  app::sendCmd(c);
}

static void runZones(uint32_t now) {
  bool any = false;
  uint32_t nowS = now / 1000;
  std::vector<WriteReq> writes;
  {
    Lk k;
    for (size_t i = 0; i < cfg_.zones.size(); ++i) {
      const ZoneCfg& z = cfg_.zones[i];
      ZoneRt& zr = zrt_[i];
      ZoneInput in;
      if (z.devIdx >= 0 && z.devIdx < (int)rt_.size()) {
        const DevRt& r = rt_[z.devIdx];
        const MbTemplate& t = cfg_.tpls[cfg_.devs[z.devIdx].tplIdx];
        in.online = r.online;
        int ti = t.roleIndex(MR_TEMP), si = t.roleIndex(MR_SETPOINT), oi = t.roleIndex(MR_ONOFF), di = t.roleIndex(MR_DEMAND);
        if (ti >= 0 && r.ok[ti]) { in.hasTemp = true; in.temp = r.val[ti]; }
        if (si >= 0 && r.ok[si]) { in.hasSp = true; in.sp = r.val[si]; }
        if (oi >= 0 && r.ok[oi]) { in.hasOnOff = true; in.onoff = r.val[oi] >= 0.5f; }
        if (di >= 0 && r.ok[di]) { in.hasDemand = true; in.demand = r.val[di] >= 0.5f; }
      }
      bool fs;
      bool h = zoneDecide(z, in, zr.heating, nowS, fs);
      if (h != zr.heating || fs != zr.failsafe) dirtyZones_ = true;
      zr.heating = h;
      zr.failsafe = fs;
      any |= h;
      if (z.mode != ZM_BOARD) continue;
      bool refresh = zr.written != (h ? 1 : 0) || now - zr.lastWrite > 60000;
      if (!refresh) continue;
      if (z.outLocal < N_OUT) {
        setLocal(z.outLocal, h);
        zr.written = h ? 1 : 0;
        zr.lastWrite = now;
      } else if (z.outDevIdx >= 0 && z.outDevIdx < (int)rt_.size() && rt_[z.outDevIdx].online) {
        writes.push_back({(int16_t)z.outDevIdx, (int16_t)z.outRegIdx, h ? 1.0f : 0.0f});
        zr.written = h ? 1 : 0;
        zr.lastWrite = now;
      }
    }
    if (any != demand_) dirtyZones_ = true;
    demand_ = any;
    bool p = any || (pumpOffAt_ && (int32_t)(pumpOffAt_ - now) > 0);
    if (any) pumpOffAt_ = now + cfg_.heat.pumpDelayS * 1000UL;
    if (p != pump_) dirtyZones_ = true;
    pump_ = p;
  }
  for (const WriteReq& w : writes) doWrite(w);
  // central demand / pump: re-asserted every cycle (cheap, the I/O task skips unchanged writes)
  setLocal(cfg_.heat.demandOut, demand_);
  setLocal(cfg_.heat.pumpOut, pump_);
}

// ------------------------------------------------------------------ jobs
static void runJob() {
  Job j;
  {
    Lk k;
    if (!job_.running) return;
    j = job_;
  }
  uint32_t t0 = millis();
  if (j.kind == J_SCAN) {
    openBus(j.baud, j.fmt);
    for (int a = j.from; a <= j.to; ++a) {
      uint16_t v;
      uint8_t exc = 0;
      MbResult r = readRegs((uint8_t)a, 3, 0, 1, &v, &exc, j.timeout);
      Lk k;
      job_.cur = (uint8_t)a;
      if (r == MB_OK || r == MB_EXCEPTION) job_.hits.push_back({(uint8_t)a, (uint8_t)(r == MB_OK ? 0 : exc)});
      if (!job_.running) break;  // cancelled
    }
    curBaud_ = 0;  // restore the configured bus settings on the next poll
  } else if (j.kind == J_READ) {
    openBus(cfg_.bus.baud, cfg_.bus.fmt);
    std::vector<uint16_t> out(j.count);
    uint8_t exc = 0;
    std::string tx, rx;
    MbResult r = readRegs(j.addr, j.fc, j.start, j.count, out.data(), &exc, cfg_.bus.timeoutMs, &tx, &rx);
    Lk k;
    job_.result = r;
    job_.exc = exc;
    job_.tx = tx;
    job_.rx = rx;
    if (r == MB_OK) job_.regs = out;
  } else if (j.kind == J_WRITE) {
    openBus(cfg_.bus.baud, cfg_.bus.fmt);
    uint8_t req[16], exc = 0;
    size_t l;
    if (j.fc == 5) l = mbBuildWriteCoil(req, j.addr, j.start, j.values[0] != 0);
    else if (j.fc == 6) l = mbBuildWriteReg(req, j.addr, j.start, j.values[0]);
    else l = mbBuildWriteRegs(req, j.addr, j.start, j.values, j.nval);
    std::string tx, rx;
    MbResult r = writeFrame(req, l, j.addr, j.fc, &exc, cfg_.bus.timeoutMs, &tx, &rx);
    Lk k;
    job_.result = r;
    job_.exc = exc;
    job_.tx = tx;
    job_.rx = rx;
  }
  Lk k;
  job_.ms = millis() - t0;
  job_.running = false;
  job_.done = true;
}

static bool newJob(JobKind k) {
  Lk l;
  if (job_.running) return false;
  job_ = Job();
  job_.kind = k;
  return true;
}

static void armJob() {
  Lk l;
  job_.running = true;
}

bool startScan(uint8_t from, uint8_t to, uint32_t baud, const char* fmt, uint16_t timeoutMs) {
  if (from < 1 || to > 247 || from > to) return false;
  if (!newJob(J_SCAN)) return false;
  {
    Lk l;
    job_.from = from;
    job_.to = to;
    job_.cur = from;
    job_.baud = baud;
    job_.fmt = fmt;
    job_.timeout = timeoutMs < 20 ? 20 : (timeoutMs > 1000 ? 1000 : timeoutMs);
  }
  armJob();
  return true;
}

bool startRead(uint8_t addr, uint8_t fc, uint16_t start, uint16_t count) {
  if (fc < 1 || fc > 4 || count < 1 || count > ((fc <= 2) ? 128 : 64)) return false;
  if (!newJob(J_READ)) return false;
  {
    Lk l;
    job_.addr = addr;
    job_.fc = fc;
    job_.start = start;
    job_.count = count;
  }
  armJob();
  return true;
}

bool startWrite(uint8_t addr, uint8_t fc, uint16_t reg, const uint16_t* values, uint8_t n) {
  if ((fc != 5 && fc != 6 && fc != 16) || n < 1 || n > 2) return false;
  if (!newJob(J_WRITE)) return false;
  {
    Lk l;
    job_.addr = addr;
    job_.fc = fc;
    job_.start = reg;
    job_.values[0] = values[0];
    job_.values[1] = n > 1 ? values[1] : 0;
    job_.nval = fc == 16 ? n : 1;
  }
  armJob();
  return true;
}

static const char* resultText(int8_t r, uint8_t exc) {
  switch (r) {
    case MB_OK: return "ok";
    case MB_TIMEOUT: return "fără răspuns";
    case MB_CRC: return "CRC greșit (zgomot / viteză greșită)";
    case MB_BADFRAME: return "răspuns invalid";
    case MB_EXCEPTION: return mbExceptionText(exc);
    default: return "?";
  }
}

void jobJson(JsonObject o) {
  Lk l;
  static const char* K[] = {"none", "scan", "read", "write"};
  o["kind"] = K[job_.kind];
  o["running"] = job_.running;
  o["done"] = job_.done;
  o["ms"] = job_.ms;
  if (job_.kind == J_SCAN) {
    o["from"] = job_.from;
    o["to"] = job_.to;
    o["cur"] = job_.cur;
    JsonArray h = o["hits"].to<JsonArray>();
    for (const Hit& x : job_.hits) {
      JsonObject e = h.add<JsonObject>();
      e["addr"] = x.addr;
      if (x.exc) e["exc"] = mbExceptionText(x.exc);
      for (const MbDevice& d : cfg_.devs)
        if (d.addr == x.addr) { e["dev"] = d.id; e["tpl"] = d.tpl; }
    }
  } else if (job_.kind == J_READ || job_.kind == J_WRITE) {
    o["addr"] = job_.addr;
    o["fc"] = job_.fc;
    o["start"] = job_.start;
    o["result"] = resultText(job_.result, job_.exc);
    o["ok"] = job_.result == MB_OK;
    o["tx"] = job_.tx;
    o["rx"] = job_.rx;
    if (job_.kind == J_READ) {
      JsonArray r = o["regs"].to<JsonArray>();
      for (uint16_t v : job_.regs) r.add(v);
    }
  }
}

// ------------------------------------------------------------------ public state
void requestWrite(int dev, int reg, float value) {
  WriteReq w{(int16_t)dev, (int16_t)reg, value};
  xQueueSend(writeQ_, &w, 0);
}

static double r3(float v) { return round((double)v * 1000.0) / 1000.0; }

void stateJson(JsonObject o) {
  Lk l;
  JsonArray ds = o["d"].to<JsonArray>();
  for (size_t i = 0; i < cfg_.devs.size(); ++i) {
    JsonObject x = ds.add<JsonObject>();
    x["id"] = cfg_.devs[i].id;
    x["on"] = rt_[i].online;
    x["okc"] = rt_[i].okCount;
    x["err"] = rt_[i].errCount;
    JsonObject v = x["v"].to<JsonObject>();
    const MbTemplate& t = cfg_.tpls[cfg_.devs[i].tplIdx];
    for (size_t r = 0; r < t.regs.size(); ++r)
      if (rt_[i].ok[r]) v[t.regs[r].id] = r3(rt_[i].val[r]);
  }
  JsonArray zs = o["z"].to<JsonArray>();
  for (size_t i = 0; i < cfg_.zones.size(); ++i) {
    JsonObject x = zs.add<JsonObject>();
    x["id"] = cfg_.zones[i].id;
    x["h"] = zrt_[i].heating;
    x["fs"] = zrt_[i].failsafe;
  }
  o["dem"] = demand_;
  o["pump"] = pump_;
}

bool deviceJson(int dev, JsonObject o, bool& online) {
  Lk l;
  if (dev < 0 || dev >= (int)cfg_.devs.size()) return false;
  const MbTemplate& t = cfg_.tpls[cfg_.devs[dev].tplIdx];
  const DevRt& r = rt_[dev];
  online = r.online;
  for (size_t i = 0; i < t.regs.size(); ++i)
    if (r.ok[i]) o[t.regs[i].id] = r3(r.val[i]);
  // climate action: from a zone using this thermostat, else from its demand register
  const char* action = nullptr;
  int oi = t.roleIndex(MR_ONOFF);
  if (oi >= 0 && r.ok[oi] && r.val[oi] < 0.5f) action = "off";
  if (!action)
    for (size_t z = 0; z < cfg_.zones.size(); ++z)
      if (cfg_.zones[z].devIdx == dev) action = zrt_[z].heating ? "heating" : "idle";
  int di = t.roleIndex(MR_DEMAND);
  if (!action && di >= 0 && r.ok[di]) action = r.val[di] >= 0.5f ? "heating" : "idle";
  if (!action) {
    // No zone and no demand register: estimate like the old ESPHome thermostat
    // (starts 0.2 °C below the setpoint, stops 0.1 °C above it)
    int ti = t.roleIndex(MR_TEMP), si = t.roleIndex(MR_SETPOINT);
    if (ti >= 0 && si >= 0 && r.ok[ti] && r.ok[si]) {
      DevRt& w = rt_[dev];
      float tmp = r.val[ti], sp = r.val[si];
      if (w.estHeat) w.estHeat = tmp < sp + 0.1f;
      else w.estHeat = tmp <= sp - 0.2f;
      action = w.estHeat ? "heating" : "idle";
    }
  }
  if (action) o["_action"] = action;
  return true;
}

bool zoneHeating(int z, bool& failsafe) {
  Lk l;
  if (z < 0 || z >= (int)zrt_.size()) return false;
  failsafe = zrt_[z].failsafe;
  return zrt_[z].heating;
}

bool heatDemand() {
  Lk l;
  return demand_;
}

uint64_t takeDirtyDevs() {
  Lk l;
  uint64_t d = dirtyDevs_;
  dirtyDevs_ = 0;
  return d;
}

bool takeDirtyZones() {
  Lk l;
  bool d = dirtyZones_;
  dirtyZones_ = false;
  return d;
}

// ------------------------------------------------------------------ task
static void task(void*) {
  size_t rr = 0;
  for (;;) {
    uint32_t now = millis();
    if (seenGen_ != app::cfgGen) {
      seenGen_ = app::cfgGen;
      reload();
    }
    bool jobPending;
    {
      Lk k;
      jobPending = job_.running;
    }
    if (jobPending) {
      runJob();
      continue;
    }
    if (cfg_.devs.empty() && cfg_.zones.empty()) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    openBus(cfg_.bus.baud, cfg_.bus.fmt);

    WriteReq w;
    while (xQueueReceive(writeQ_, &w, 0) == pdTRUE) doWrite(w);

    if (now - lastZones_ >= 1000) {
      lastZones_ = now;
      runZones(now);
    }

    // poll the next device that is due (round robin)
    bool polled = false;
    for (size_t k = 0; k < cfg_.devs.size() && !polled; ++k) {
      size_t d = (rr + k) % cfg_.devs.size();
      uint32_t due;
      {
        Lk l;
        due = rt_[d].nextPoll;
      }
      if ((int32_t)(now - due) >= 0) {
        pollDevice((int)d, now);
        rr = d + 1;
        polled = true;
      }
    }
    if (!polled) vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void begin() {
  mx_ = xSemaphoreCreateMutex();
  writeQ_ = xQueueCreate(32, sizeof(WriteReq));
  xTaskCreatePinnedToCore(task, "modbus", 8192, nullptr, 3, nullptr, 0);
}

}  // namespace mb
