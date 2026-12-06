#include "config.h"
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>

static std::string str(JsonVariantConst v, const std::string& def = "") {
  const char* s = v.as<const char*>();
  return s ? std::string(s) : def;
}

static bool validId(const std::string& id) {
  if (id.empty() || id.size() > 32) return false;
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  return true;
}

template <typename T>
static T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

static bool parseInputs(JsonVariantConst arr, std::vector<uint8_t>& out, const std::string& dev,
                        std::string& err) {
  out.clear();
  if (arr.isNull()) return true;
  if (!arr.is<JsonArrayConst>()) { err = dev + ": lista de intrări e invalidă"; return false; }
  for (JsonVariantConst v : arr.as<JsonArrayConst>()) {
    std::string s = str(v);
    uint8_t x = parseInput(s.c_str());
    if (x == IN_NONE) { err = dev + ": intrare necunoscută '" + s + "'"; return false; }
    for (uint8_t e : out)
      if (e == x) { err = dev + ": intrarea " + s + " apare de două ori"; return false; }
    if (out.size() >= 8) { err = dev + ": maxim 8 intrări pe listă"; return false; }
    out.push_back(x);
  }
  return true;
}

static long num(JsonVariantConst v, long def) {
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    char* e;
    long x = strtol(s, &e, 0);  // accepts 0x0004 and 4
    return (e != s && *e == 0) ? x : def;
  }
  if (v.is<long>() || v.is<double>()) return v.as<long>();
  return def;
}

static bool parseTemplates(JsonArrayConst arr, std::vector<MbTemplate>& out, std::string& err) {
  out.clear();
  std::set<std::string> ids;
  for (JsonVariantConst t : arr) {
    MbTemplate tp;
    tp.id = str(t["id"]);
    tp.name = str(t["name"], tp.id);
    if (!validId(tp.id)) { err = "Șablon: ID invalid '" + tp.id + "'"; return false; }
    if (!ids.insert(tp.id).second) { err = "Șablon duplicat: " + tp.id; return false; }
    tp.climate = t["climate"] | false;
    tp.wordSwap = t["wordSwap"] | false;
    tp.group = t["group"] | true;
    tp.fc16 = t["fc16"] | false;
    tp.pollMs = clampv<long>(num(t["poll"], 1000), 200, 60000);
    std::set<std::string> rids;
    int roleCount[MR_COUNT] = {};
    for (JsonVariantConst r : t["regs"].as<JsonArrayConst>()) {
      MbReg g;
      g.id = str(r["id"]);
      g.name = str(r["name"], g.id);
      std::string where = tp.id + "/" + g.id;
      if (!validId(g.id)) { err = tp.id + ": ID registru invalid '" + g.id + "'"; return false; }
      if (!rids.insert(g.id).second) { err = tp.id + ": registru duplicat " + g.id; return false; }
      long fc = num(r["fc"], 3);
      if (fc < 1 || fc > 4) { err = where + ": funcția trebuie să fie 1, 2, 3 sau 4"; return false; }
      g.fc = (uint8_t)fc;
      long a = num(r["addr"], -1);
      if (a < 0 || a > 65535) { err = where + ": adresă invalidă"; return false; }
      g.addr = (uint16_t)a;
      if (!mbTypeFromName(r["type"] | "u16", g.type)) { err = where + ": tip necunoscut"; return false; }
      g.bit = (uint8_t)clampv<long>(num(r["bit"], 0), 0, 15);
      g.scale = r["scale"] | 1.0f;
      if (g.scale == 0) g.scale = 1;
      g.offset = r["offset"] | 0.0f;
      g.unit = str(r["unit"]);
      g.cls = str(r["cls"]);
      g.rw = r["rw"] | false;
      if (g.rw && (g.fc == 2 || g.fc == 4)) { err = where + ": funcțiile 2 și 4 sunt doar citire"; return false; }
      g.role = mbRoleFromName(r["role"] | "entity");
      if (g.role == MR_COUNT) { err = where + ": rol necunoscut"; return false; }
      if (g.role >= MR_ONOFF && ++roleCount[g.role] > 1) { err = tp.id + ": rolul " + mbRoleName(g.role) + " apare de două ori"; return false; }
      g.min = r["min"] | 0.0f;
      g.max = r["max"] | 100.0f;
      if (g.max < g.min) std::swap(g.min, g.max);
      tp.regs.push_back(g);
    }
    if (tp.regs.empty()) { err = tp.id + ": șablonul nu are niciun registru"; return false; }
    if (tp.regs.size() > 64) { err = tp.id + ": maxim 64 de registre"; return false; }
    if (tp.climate) {
      if (tp.roleIndex(MR_TEMP) < 0 || tp.roleIndex(MR_SETPOINT) < 0) {
        err = tp.id + ": un termostat (climate) are nevoie de rolurile temperatură cameră și setpoint";
        return false;
      }
      if (!tp.regs[tp.roleIndex(MR_SETPOINT)].rw) { err = tp.id + ": registrul setpoint trebuie să fie RW"; return false; }
    }
    out.push_back(tp);
  }
  return true;
}

static uint8_t optOutput(JsonVariantConst v, bool& bad) {
  std::string s = str(v);
  if (s.empty()) return OUT_NONE;
  uint8_t o = parseOutput(s.c_str());
  if (o == OUT_NONE) bad = true;
  return o;
}

uint32_t heatingOutputs(const Config& c) {
  uint32_t m = 0;
  if (c.heat.demandOut < N_OUT) m |= 1u << c.heat.demandOut;
  if (c.heat.pumpOut < N_OUT) m |= 1u << c.heat.pumpOut;
  for (const ZoneCfg& z : c.zones)
    if (z.mode == ZM_BOARD && z.outLocal < N_OUT) m |= 1u << z.outLocal;
  return m;
}

bool configFromJson(JsonVariantConst j, const Config& old, Config& c, std::string& err) {
  c = old;

  // ---- network
  JsonVariantConst n = j["net"];
  if (!n.isNull()) {
    std::string mode = str(n["mode"], old.net.eth ? "eth" : "wifi");
    if (mode != "wifi" && mode != "eth") { err = "Mod rețea invalid"; return false; }
    c.net.eth = mode == "eth";
    if (!n["ssid"].isNull()) c.net.ssid = str(n["ssid"]);
    if (n["pass"].is<const char*>()) c.net.pass = str(n["pass"]);
    if (!n["dhcp"].isNull()) c.net.dhcp = n["dhcp"].as<bool>();
    if (!n["ip"].isNull()) c.net.ip = str(n["ip"]);
    if (!n["gw"].isNull()) c.net.gw = str(n["gw"]);
    if (!n["mask"].isNull()) c.net.mask = str(n["mask"]);
    if (!n["dns"].isNull()) c.net.dns = str(n["dns"]);
    // empty SSID in WiFi mode is allowed: the board simply stays in setup (AP) mode
    if (!c.net.dhcp && (c.net.ip.empty() || c.net.gw.empty() || c.net.mask.empty())) {
      err = "Pentru IP fix completează IP, gateway și mască";
      return false;
    }
  }

  // ---- mqtt
  JsonVariantConst m = j["mqtt"];
  if (!m.isNull()) {
    if (!m["enabled"].isNull()) c.mqtt.enabled = m["enabled"].as<bool>();
    if (!m["host"].isNull()) c.mqtt.host = str(m["host"]);
    if (!m["port"].isNull()) c.mqtt.port = clampv<int>(m["port"].as<int>(), 1, 65535);
    if (!m["user"].isNull()) c.mqtt.user = str(m["user"]);
    if (m["pass"].is<const char*>()) c.mqtt.pass = str(m["pass"]);
    if (!m["base"].isNull()) c.mqtt.base = str(m["base"]);
    if (!m["disc"].isNull()) c.mqtt.disc = str(m["disc"]);
    if (c.mqtt.enabled && c.mqtt.host.empty()) { err = "Lipsește adresa broker-ului MQTT"; return false; }
    if (c.mqtt.base.empty()) c.mqtt.base = "housemaster";
    if (c.mqtt.disc.empty()) c.mqtt.disc = "homeassistant";
  }

  // ---- system
  JsonVariantConst s = j["sys"];
  if (!s.isNull()) {
    if (!s["name"].isNull()) c.sys.name = str(s["name"]);
    if (!s["host"].isNull()) c.sys.host = str(s["host"]);
    if (s["admin"].is<const char*>()) c.sys.admin = str(s["admin"]);
    if (s["ghToken"].is<const char*>()) c.sys.ghToken = str(s["ghToken"]);
    if (!s["pcaFreq"].isNull()) c.sys.pcaFreq = clampv<int>(s["pcaFreq"].as<int>(), 24, 1500);
    if (c.sys.host.empty()) c.sys.host = "housemaster";
  }

  // ---- devices
  JsonVariantConst ds = j["devices"];
  if (!ds.isNull()) {
    c.devs.clear();
    std::set<std::string> ids;
    bool used[N_OUT] = {};
    for (JsonVariantConst d : ds.as<JsonArrayConst>()) {
      DevCfg dc;
      dc.id = str(d["id"]);
      dc.name = str(d["name"], dc.id);
      if (!validId(dc.id)) { err = "ID invalid '" + dc.id + "' (doar a-z, 0-9, _)"; return false; }
      if (!ids.insert(dc.id).second) { err = "ID duplicat: " + dc.id; return false; }
      std::string type = str(d["type"], "switch");
      if (type == "switch") dc.type = DT_SWITCH;
      else if (type == "dimmer") dc.type = DT_DIMMER;
      else { err = dc.id + ": tip necunoscut '" + type + "'"; return false; }

      std::string o = str(d["out"]);
      dc.out = parseOutput(o.c_str());
      if (dc.out == OUT_NONE) { err = dc.id + ": ieșire necunoscută '" + o + "'"; return false; }
      if (used[dc.out]) { err = "Ieșirea " + o + " e folosită de două dispozitive"; return false; }
      used[dc.out] = true;
      if (dc.type == DT_DIMMER && !outputDimmable(dc.out)) {
        err = dc.id + ": un dimmer poate folosi doar AO1-8 sau PW1-8, nu " + o;
        return false;
      }

      if (!parseInputs(d["in"], dc.inA, dc.id, err)) return false;
      if (!parseInputs(d["in2"], dc.inB, dc.id, err)) return false;
      if (dc.type == DT_SWITCH && !dc.inB.empty()) { err = dc.id + ": comutatorul nu are butoane 'jos'"; return false; }
      for (uint8_t a : dc.inA)
        for (uint8_t b : dc.inB)
          if (a == b) { err = dc.id + ": aceeași intrare e și sus și jos"; return false; }

      std::string mode = str(d["mode"], "push");
      if (mode == "push") dc.mode = SW_PUSH;
      else if (mode == "latch") dc.mode = SW_LATCH;
      else if (mode == "follow") dc.mode = SW_FOLLOW;
      else { err = dc.id + ": mod necunoscut '" + mode + "'"; return false; }
      dc.haLight = str(d["ha"], "light") != "switch";
      dc.stepPct = clampv<int>(d["step"] | 5, 1, 50);
      dc.tickMs = clampv<int>(d["tick"] | 100, 20, 2000);
      dc.longMs = clampv<int>(d["long"] | 400, 150, 3000);
      dc.minPct = clampv<int>(d["min"] | 0, 0, 99);
      dc.maxPct = clampv<int>(d["max"] | 100, 1, 100);
      if (dc.maxPct <= dc.minPct) { err = dc.id + ": max trebuie să fie mai mare decât min"; return false; }
      dc.gamma = clampv<float>(d["gamma"] | 1.0f, 0.3f, 4.0f);
      dc.restore = d["restore"] | true;
      if (c.devs.size() >= N_OUT) { err = "Prea multe dispozitive"; return false; }
      c.devs.push_back(dc);
    }
  }

  // ---- input sensors exposed to HA
  JsonVariantConst ss = j["sensors"];
  if (!ss.isNull()) {
    c.sensors.clear();
    std::set<std::string> ids;
    for (const DevCfg& d : c.devs) ids.insert(d.id);
    for (JsonVariantConst v : ss.as<JsonArrayConst>()) {
      SensorCfg sc;
      sc.id = str(v["id"]);
      sc.name = str(v["name"], sc.id);
      sc.cls = str(v["cls"]);
      std::string in = str(v["in"]);
      sc.in = parseInput(in.c_str());
      if (!validId(sc.id)) { err = "ID senzor invalid '" + sc.id + "'"; return false; }
      if (!ids.insert(sc.id).second) { err = "ID duplicat: " + sc.id; return false; }
      if (sc.in == IN_NONE) { err = sc.id + ": intrare necunoscută '" + in + "'"; return false; }
      if (c.sensors.size() >= N_IN) { err = "Prea mulți senzori"; return false; }
      c.sensors.push_back(sc);
    }
  }

  // ---- Modbus bus
  JsonVariantConst mb = j["modbus"];
  if (!mb.isNull()) {
    long b = num(mb["baud"], 9600);
    if (b != 1200 && b != 2400 && b != 4800 && b != 9600 && b != 19200 && b != 38400 && b != 57600 && b != 115200) {
      err = "Viteză Modbus nesuportată";
      return false;
    }
    c.bus.baud = (uint32_t)b;
    c.bus.fmt = str(mb["fmt"], "8N1");
    if (c.bus.fmt != "8N1" && c.bus.fmt != "8E1" && c.bus.fmt != "8O1" && c.bus.fmt != "8N2") {
      err = "Format Modbus nesuportat";
      return false;
    }
    c.bus.timeoutMs = clampv<long>(num(mb["timeout"], 200), 30, 2000);
  }
  if (!j["templates"].isNull() && !parseTemplates(j["templates"].as<JsonArrayConst>(), c.tpls, err)) return false;

  if (!j["mbdevs"].isNull()) {
    c.mbdevs.clear();
    std::set<std::string> ids;
    bool addrUsed[248] = {};
    for (JsonVariantConst d : j["mbdevs"].as<JsonArrayConst>()) {
      MbDevice md;
      md.id = str(d["id"]);
      md.name = str(d["name"], md.id);
      md.tpl = str(d["tpl"]);
      if (!validId(md.id)) { err = "Dispozitiv Modbus: ID invalid '" + md.id + "'"; return false; }
      if (!ids.insert(md.id).second) { err = "Dispozitiv Modbus duplicat: " + md.id; return false; }
      long a = num(d["addr"], 0);
      if (a < 1 || a > 247) { err = md.id + ": adresa Modbus trebuie să fie 1-247"; return false; }
      if (addrUsed[a]) { err = "Adresa Modbus " + std::to_string(a) + " e folosită de două ori"; return false; }
      addrUsed[a] = true;
      md.addr = (uint8_t)a;
      if (c.mbdevs.size() >= 64) { err = "Maxim 64 de dispozitive Modbus"; return false; }
      c.mbdevs.push_back(md);
    }
  }

  if (!j["zones"].isNull()) {
    c.zones.clear();
    std::set<std::string> ids;
    for (JsonVariantConst z : j["zones"].as<JsonArrayConst>()) {
      ZoneCfg zc;
      zc.id = str(z["id"]);
      zc.name = str(z["name"], zc.id);
      if (!validId(zc.id)) { err = "Zonă: ID invalid '" + zc.id + "'"; return false; }
      if (!ids.insert(zc.id).second) { err = "Zonă duplicată: " + zc.id; return false; }
      zc.dev = str(z["dev"]);
      std::string mode = str(z["mode"], "thermostat");
      if (mode == "thermostat") zc.mode = ZM_THERMOSTAT;
      else if (mode == "board") zc.mode = ZM_BOARD;
      else { err = zc.id + ": mod necunoscut"; return false; }
      bool bad = false;
      zc.outLocal = optOutput(z["out"], bad);
      if (bad) { err = zc.id + ": ieșire necunoscută"; return false; }
      zc.outDev = str(z["outDev"]);
      zc.outReg = str(z["outReg"]);
      zc.hyst = clampv<float>(z["hyst"] | 0.3f, 0.1f, 5.0f);
      zc.failPct = (uint8_t)clampv<long>(num(z["fail"], 0), 0, 100);
      c.zones.push_back(zc);
    }
  }

  JsonVariantConst h = j["heat"];
  if (!h.isNull()) {
    bool bad = false;
    c.heat.demandOut = optOutput(h["demand"], bad);
    c.heat.pumpOut = optOutput(h["pump"], bad);
    if (bad) { err = "Încălzire: ieșire necunoscută"; return false; }
    c.heat.pumpDelayS = clampv<long>(num(h["pumpDelay"], 60), 0, 3600);
  }

  // ---- cross references (on the merged configuration)
  for (MbDevice& md : c.mbdevs) {
    md.tplIdx = -1;
    for (size_t i = 0; i < c.tpls.size(); ++i)
      if (c.tpls[i].id == md.tpl) md.tplIdx = (int)i;
    if (md.tplIdx < 0) { err = md.id + ": șablonul '" + md.tpl + "' nu există"; return false; }
  }
  uint32_t zoneOuts = 0;
  for (ZoneCfg& z : c.zones) {
    z.devIdx = z.outDevIdx = z.outRegIdx = -1;
    for (size_t i = 0; i < c.mbdevs.size(); ++i) {
      if (c.mbdevs[i].id == z.dev) z.devIdx = (int)i;
      if (c.mbdevs[i].id == z.outDev) z.outDevIdx = (int)i;
    }
    if (z.devIdx < 0) { err = z.id + ": termostatul '" + z.dev + "' nu există"; return false; }
    if (z.mode == ZM_BOARD) {
      if (z.outLocal < N_OUT) {
        if (zoneOuts & (1u << z.outLocal)) { err = z.id + ": ieșirea e folosită de altă zonă"; return false; }
        zoneOuts |= 1u << z.outLocal;
      } else {
        if (z.outDevIdx < 0) { err = z.id + ": alege ieșirea zonei (releu A4S sau releu Modbus)"; return false; }
        const MbTemplate& t = c.tpls[c.mbdevs[z.outDevIdx].tplIdx];
        for (size_t r = 0; r < t.regs.size(); ++r)
          if (t.regs[r].id == z.outReg) z.outRegIdx = (int)r;
        if (z.outRegIdx < 0) { err = z.id + ": registrul '" + z.outReg + "' nu există"; return false; }
        if (!t.regs[z.outRegIdx].rw) { err = z.id + ": registrul de ieșire trebuie să fie RW"; return false; }
        for (const ZoneCfg& o : c.zones)
          if (&o != &z && o.mode == ZM_BOARD && o.outDevIdx == z.outDevIdx && o.outReg == z.outReg && o.outRegIdx >= 0) {
            err = z.id + ": releul e folosit de altă zonă";
            return false;
          }
      }
    }
  }
  if (c.heat.demandOut < N_OUT && c.heat.demandOut == c.heat.pumpOut) {
    err = "Cererea centralei și pompa nu pot folosi aceeași ieșire";
    return false;
  }
  if (c.heat.demandOut < N_OUT && (zoneOuts & (1u << c.heat.demandOut))) { err = "Ieșirea pentru centrală e folosită și de o zonă"; return false; }
  if (c.heat.pumpOut < N_OUT && (zoneOuts & (1u << c.heat.pumpOut))) { err = "Ieșirea pentru pompă e folosită și de o zonă"; return false; }
  uint32_t heatMask = heatingOutputs(c);
  char ob[8];
  for (const DevCfg& d : c.devs)
    if (d.out < N_OUT && (heatMask & (1u << d.out))) {
      err = std::string("Ieșirea ") + outputName(d.out, ob, sizeof ob) + " e folosită de încălzire și de dispozitivul " + d.id;
      return false;
    }
  return true;
}

static void putSecret(JsonObject o, const char* key, const std::string& v, bool redact) {
  if (redact) {
    o[key] = "";
    o[std::string(key) + "Set"] = !v.empty();
  } else {
    o[key] = v;
  }
}

void configToJson(const Config& c, JsonObject j, bool redact) {
  JsonObject n = j["net"].to<JsonObject>();
  n["mode"] = c.net.eth ? "eth" : "wifi";
  n["ssid"] = c.net.ssid;
  putSecret(n, "pass", c.net.pass, redact);
  n["dhcp"] = c.net.dhcp;
  n["ip"] = c.net.ip;
  n["gw"] = c.net.gw;
  n["mask"] = c.net.mask;
  n["dns"] = c.net.dns;

  JsonObject m = j["mqtt"].to<JsonObject>();
  m["enabled"] = c.mqtt.enabled;
  m["host"] = c.mqtt.host;
  m["port"] = c.mqtt.port;
  m["user"] = c.mqtt.user;
  putSecret(m, "pass", c.mqtt.pass, redact);
  m["base"] = c.mqtt.base;
  m["disc"] = c.mqtt.disc;

  JsonObject s = j["sys"].to<JsonObject>();
  s["name"] = c.sys.name;
  s["host"] = c.sys.host;
  putSecret(s, "admin", c.sys.admin, redact);
  putSecret(s, "ghToken", c.sys.ghToken, redact);
  s["pcaFreq"] = c.sys.pcaFreq;

  char buf[8];
  JsonArray ds = j["devices"].to<JsonArray>();
  for (const DevCfg& d : c.devs) {
    JsonObject o = ds.add<JsonObject>();
    o["id"] = d.id;
    o["name"] = d.name;
    o["type"] = d.type == DT_DIMMER ? "dimmer" : "switch";
    o["out"] = outputName(d.out, buf, sizeof buf);
    JsonArray a = o["in"].to<JsonArray>();
    for (uint8_t x : d.inA) a.add(inputName(x, buf, sizeof buf));
    if (d.type == DT_DIMMER) {
      JsonArray b = o["in2"].to<JsonArray>();
      for (uint8_t x : d.inB) b.add(inputName(x, buf, sizeof buf));
      o["step"] = d.stepPct;
      o["tick"] = d.tickMs;
      o["long"] = d.longMs;
      o["min"] = d.minPct;
      o["max"] = d.maxPct;
      o["gamma"] = d.gamma;
    } else {
      o["mode"] = d.mode == SW_LATCH ? "latch" : d.mode == SW_FOLLOW ? "follow" : "push";
      o["ha"] = d.haLight ? "light" : "switch";
    }
    o["restore"] = d.restore;
  }

  JsonArray ss = j["sensors"].to<JsonArray>();
  for (const SensorCfg& sc : c.sensors) {
    JsonObject o = ss.add<JsonObject>();
    o["id"] = sc.id;
    o["name"] = sc.name;
    o["in"] = inputName(sc.in, buf, sizeof buf);
    o["cls"] = sc.cls;
  }

  JsonObject mb = j["modbus"].to<JsonObject>();
  mb["baud"] = c.bus.baud;
  mb["fmt"] = c.bus.fmt;
  mb["timeout"] = c.bus.timeoutMs;

  JsonArray ts = j["templates"].to<JsonArray>();
  for (const MbTemplate& t : c.tpls) {
    JsonObject o = ts.add<JsonObject>();
    o["id"] = t.id;
    o["name"] = t.name;
    o["climate"] = t.climate;
    o["wordSwap"] = t.wordSwap;
    o["group"] = t.group;
    o["fc16"] = t.fc16;
    o["poll"] = t.pollMs;
    JsonArray rs = o["regs"].to<JsonArray>();
    for (const MbReg& g : t.regs) {
      JsonObject r = rs.add<JsonObject>();
      r["id"] = g.id;
      r["name"] = g.name;
      r["fc"] = g.fc;
      r["addr"] = g.addr;
      r["type"] = mbTypeName(g.type);
      if (g.type == MT_BIT) r["bit"] = g.bit;
      r["scale"] = g.scale;
      if (g.offset != 0) r["offset"] = g.offset;
      r["unit"] = g.unit;
      r["cls"] = g.cls;
      r["rw"] = g.rw;
      r["role"] = mbRoleName(g.role);
      r["min"] = g.min;
      r["max"] = g.max;
    }
  }
  JsonArray md = j["mbdevs"].to<JsonArray>();
  for (const MbDevice& d : c.mbdevs) {
    JsonObject o = md.add<JsonObject>();
    o["id"] = d.id;
    o["name"] = d.name;
    o["addr"] = d.addr;
    o["tpl"] = d.tpl;
  }
  JsonArray zs = j["zones"].to<JsonArray>();
  for (const ZoneCfg& z : c.zones) {
    JsonObject o = zs.add<JsonObject>();
    o["id"] = z.id;
    o["name"] = z.name;
    o["dev"] = z.dev;
    o["mode"] = z.mode == ZM_BOARD ? "board" : "thermostat";
    o["out"] = z.outLocal < N_OUT ? outputName(z.outLocal, buf, sizeof buf) : "";
    o["outDev"] = z.outDev;
    o["outReg"] = z.outReg;
    o["hyst"] = z.hyst;
    o["fail"] = z.failPct;
  }
  JsonObject h = j["heat"].to<JsonObject>();
  h["demand"] = c.heat.demandOut < N_OUT ? outputName(c.heat.demandOut, buf, sizeof buf) : "";
  h["pump"] = c.heat.pumpOut < N_OUT ? outputName(c.heat.pumpOut, buf, sizeof buf) : "";
  h["pumpDelay"] = c.heat.pumpDelayS;
}
