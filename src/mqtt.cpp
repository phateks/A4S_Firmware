#include "mqtt.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include "app.h"
#include "hal.h"
#include "net.h"
#include "modbus.h"

namespace mqtt {

static WiFiClient tcp_;   // Arduino-ESP32 3.x: works over WiFi and Ethernet
static PubSubClient cli_(tcp_);
static MqttCfg mc_;
static std::string sig_;          // connection settings signature
static uint32_t seenGen_ = 0xFFFFFFFF;
static uint32_t lastTry_ = 0;
static bool needDiscovery_ = true;
static bool sensPub_[N_IN];       // last published sensor state
static bool sensValid_ = false;
static const char* state_ = "oprit";

static std::string availT() { return mc_.base + "/status"; }
static std::string stateT(const std::string& id) { return mc_.base + "/" + id + "/state"; }
static std::string setT(const std::string& id) { return mc_.base + "/" + id + "/set"; }

static bool pub(const std::string& topic, const String& payload, bool retain) {
  return cli_.publish(topic.c_str(), (const uint8_t*)payload.c_str(), payload.length(), retain);
}

// --------------------------------------------------------------- discovery
static void addDeviceBlock(JsonObject o, const Config& c) {
  JsonObject d = o["dev"].to<JsonObject>();
  d["ids"].to<JsonArray>().add(app::uid());
  d["name"] = c.sys.name;
  d["mf"] = "DIY-Vlad";
  d["mdl"] = "KC868-A4S + IOExtender";
  d["sw"] = FW_VERSION;
  String ip = net::ip();
  if (ip.length()) d["cu"] = String("http://") + ip + "/";
  o["avty_t"] = availT();
}

static void publishDiscovery() {
  Config c;
  {
    app::Lock l;
    c = app::cfg;
  }
  std::string uid = app::uid();
  std::string newList;
  char buf[8];

  auto emit = [&](const char* comp, const std::string& id, JsonDocument& doc) {
    std::string topic = mc_.disc + "/" + comp + "/" + uid + "/" + id + "/config";
    String s;
    serializeJson(doc, s);
    pub(topic, s, true);
    newList += std::string(comp) + "/" + id + ",";
  };

  for (const DevCfg& d : c.devs) {
    JsonDocument doc;
    doc["name"] = d.name;
    doc["uniq_id"] = uid + "_" + d.id;
    doc["stat_t"] = stateT(d.id);
    doc["cmd_t"] = setT(d.id);
    addDeviceBlock(doc.as<JsonObject>(), c);
    JsonObject ex = doc.as<JsonObject>();
    ex["json_attr_t"] = mc_.base + "/" + d.id + "/attr";
    if (d.type == DT_DIMMER || d.haLight) {
      doc["schema"] = "json";
      doc["sup_clrm"].to<JsonArray>().add(d.type == DT_DIMMER ? "brightness" : "onoff");
      if (d.type == DT_DIMMER) doc["bri_scl"] = 255;
      emit("light", d.id, doc);
    } else {
      doc["pl_on"] = "ON";
      doc["pl_off"] = "OFF";
      emit("switch", d.id, doc);
    }
    // static attributes: which hardware channel this is wired to
    JsonDocument at;
    at["output"] = outputName(d.out, buf, sizeof buf);
    JsonArray ins = at["inputs"].to<JsonArray>();
    for (uint8_t x : d.inA) ins.add(inputName(x, buf, sizeof buf));
    for (uint8_t x : d.inB) ins.add(inputName(x, buf, sizeof buf));
    String as;
    serializeJson(at, as);
    pub(mc_.base + "/" + d.id + "/attr", as, true);
  }
  for (const SensorCfg& s : c.sensors) {
    JsonDocument doc;
    doc["name"] = s.name;
    doc["uniq_id"] = uid + "_" + s.id;
    doc["stat_t"] = stateT(s.id);
    doc["pl_on"] = "ON";
    doc["pl_off"] = "OFF";
    if (!s.cls.empty()) doc["dev_cla"] = s.cls;
    addDeviceBlock(doc.as<JsonObject>(), c);
    emit("binary_sensor", s.id, doc);
  }

  // ---- Modbus devices: one HA device each, linked to the board (via_device)
  for (const MbDevice& md : c.mbdevs) {
    if (md.tplIdx < 0) continue;
    const MbTemplate& t = c.tpls[md.tplIdx];
    std::string st = mc_.base + "/mb/" + md.id + "/state";
    auto devBlock = [&](JsonObject o) {
      JsonObject d = o["dev"].to<JsonObject>();
      d["ids"].to<JsonArray>().add(uid + "_mb_" + md.id);
      d["name"] = md.name;
      d["mdl"] = t.name + " (Modbus #" + std::to_string(md.addr) + ")";
      d["mf"] = "Modbus RTU";
      d["via_device"] = uid;
      JsonArray av = o["availability"].to<JsonArray>();
      av.add<JsonObject>()["topic"] = availT();
      av.add<JsonObject>()["topic"] = mc_.base + "/mb/" + md.id + "/avail";
      o["availability_mode"] = "all";
    };
    if (t.climate) {
      const MbReg& sp = t.regs[t.roleIndex(MR_SETPOINT)];
      const MbReg& tmp = t.regs[t.roleIndex(MR_TEMP)];
      JsonDocument doc;
      doc["name"] = nullptr;  // entity takes the device name
      doc["uniq_id"] = uid + "_mb_" + md.id;
      doc["current_temperature_topic"] = st;
      doc["current_temperature_template"] = "{{ value_json." + tmp.id + " }}";
      doc["temperature_state_topic"] = st;
      doc["temperature_state_template"] = "{{ value_json." + sp.id + " }}";
      doc["temperature_command_topic"] = mc_.base + "/mb/" + md.id + "/" + sp.id + "/set";
      doc["min_temp"] = sp.min;
      doc["max_temp"] = sp.max;
      float stepv = (sp.type == MT_BIT || sp.scale <= 0) ? 1.0f : sp.scale;
      if (stepv < 0.1f) stepv = 0.1f;
      doc["temp_step"] = stepv;        // follows the register resolution (0.1 °C for x0.1)
      doc["precision"] = stepv < 1.0f ? 0.1 : 1.0;
      int oi = t.roleIndex(MR_ONOFF);
      JsonArray modes = doc["modes"].to<JsonArray>();
      if (oi >= 0) {
        modes.add("off");
        modes.add("heat");
        doc["mode_state_topic"] = st;
        doc["mode_state_template"] = "{{ 'heat' if value_json." + t.regs[oi].id + " == 1 else 'off' }}";
        doc["mode_command_topic"] = mc_.base + "/mb/" + md.id + "/mode/set";
      } else {
        modes.add("heat");
      }
      doc["action_topic"] = st;
      doc["action_template"] = "{{ value_json._action if '_action' in value_json else 'idle' }}";
      int hi = t.roleIndex(MR_HUMIDITY);
      if (hi >= 0) {
        doc["current_humidity_topic"] = st;
        doc["current_humidity_template"] = "{{ value_json." + t.regs[hi].id + " }}";
      }
      devBlock(doc.as<JsonObject>());
      emit("climate", "mb_" + md.id, doc);
    }
    for (const MbReg& g : t.regs) {
      if (g.role != MR_ENTITY) continue;
      bool isBit = g.fc == 1 || g.fc == 2 || g.type == MT_BIT;
      const char* comp = isBit ? (g.rw ? "switch" : "binary_sensor") : (g.rw ? "number" : "sensor");
      JsonDocument doc;
      doc["name"] = g.name;
      doc["uniq_id"] = uid + "_mb_" + md.id + "_" + g.id;
      doc["stat_t"] = st;
      if (isBit) {
        doc["val_tpl"] = "{{ 'ON' if value_json." + g.id + " == 1 else 'OFF' }}";
        if (g.rw) { doc["pl_on"] = "ON"; doc["pl_off"] = "OFF"; }
        else { doc["pl_on"] = "ON"; doc["pl_off"] = "OFF"; }
      } else {
        doc["val_tpl"] = "{{ value_json." + g.id + " }}";
        if (!g.unit.empty()) doc["unit_of_meas"] = g.unit;
        if (g.rw) {
          doc["min"] = g.min;
          doc["max"] = g.max;
          doc["step"] = g.scale > 0 ? g.scale : 1;
          doc["mode"] = "box";
        } else if (!g.unit.empty()) {
          doc["stat_cla"] = "measurement";
        }
      }
      if (!g.cls.empty()) doc["dev_cla"] = g.cls;
      if (g.rw) doc["cmd_t"] = mc_.base + "/mb/" + md.id + "/" + g.id + "/set";
      devBlock(doc.as<JsonObject>());
      emit(comp, "mb_" + md.id + "_" + g.id, doc);
    }
  }
  // ---- heating zones (on the board device)
  for (const ZoneCfg& z : c.zones) {
    JsonDocument doc;
    doc["name"] = "Încălzire " + z.name;
    doc["uniq_id"] = uid + "_zone_" + z.id;
    doc["stat_t"] = mc_.base + "/zone/" + z.id + "/state";
    doc["dev_cla"] = "heat";
    doc["json_attr_t"] = mc_.base + "/zone/" + z.id + "/attr";
    addDeviceBlock(doc.as<JsonObject>(), c);
    emit("binary_sensor", "zone_" + z.id, doc);
  }
  if (!c.zones.empty()) {
    const char* ids[2] = {"demand", "pump"};
    const char* names[2] = {"Cerere centrală", "Pompă circulație"};
    for (int k = 0; k < 2; ++k) {
      if (k == 0 && c.heat.demandOut >= N_OUT && c.zones.empty()) continue;
      JsonDocument doc;
      doc["name"] = names[k];
      doc["uniq_id"] = uid + "_heat_" + ids[k];
      doc["stat_t"] = mc_.base + "/heat/" + ids[k];
      doc["dev_cla"] = k == 0 ? "heat" : "running";
      addDeviceBlock(doc.as<JsonObject>(), c);
      emit("binary_sensor", std::string("heat_") + ids[k], doc);
    }
  }

  // Diagnostic entities: always present, so the device shows up in HA even with no devices configured
  {
    std::string diagT = mc_.base + "/diag";
    struct D { const char* id; const char* name; const char* tpl; const char* unit; const char* cls; const char* icon; };
    const D diags[] = {
        {"ip", "IP", "{{ value_json.ip }}", nullptr, nullptr, "mdi:ip-network"},
        {"uptime", "Uptime", "{{ value_json.up }}", "s", "duration", nullptr},
        {"rssi", "Semnal WiFi", "{{ value_json.rssi }}", "dBm", "signal_strength", nullptr},
        {"chips", "Cipuri I2C OK", "{{ value_json.chips }}", nullptr, nullptr, "mdi:chip"},
    };
    for (const D& g : diags) {
      if (!strcmp(g.id, "rssi") && c.net.eth) continue;
      JsonDocument doc;
      doc["name"] = g.name;
      doc["uniq_id"] = uid + "_diag_" + g.id;
      doc["stat_t"] = diagT;
      doc["val_tpl"] = g.tpl;
      doc["ent_cat"] = "diagnostic";
      if (g.unit) doc["unit_of_meas"] = g.unit;
      if (g.cls) doc["dev_cla"] = g.cls;
      if (g.icon) doc["ic"] = g.icon;
      addDeviceBlock(doc.as<JsonObject>(), c);
      emit("sensor", std::string("diag_") + g.id, doc);
    }
    JsonDocument b;
    b["name"] = "Restart";
    b["uniq_id"] = uid + "_restart";
    b["cmd_t"] = mc_.base + "/cmd";
    b["pl_prs"] = "restart";
    b["dev_cla"] = "restart";
    b["ent_cat"] = "config";
    addDeviceBlock(b.as<JsonObject>(), c);
    emit("button", "restart", b);
  }

  // Remove entities published earlier that no longer exist
  Preferences p;
  p.begin("hm", false);
  String old = p.getString("disc", "");
  p.putString("disc", newList.c_str());
  p.end();
  std::string o(old.c_str());
  size_t pos = 0;
  while (pos < o.size()) {
    size_t e = o.find(',', pos);
    if (e == std::string::npos) e = o.size();
    std::string item = o.substr(pos, e - pos);
    pos = e + 1;
    if (item.empty() || newList.find(item + ",") != std::string::npos) continue;
    size_t sl = item.find('/');
    std::string topic = mc_.disc + "/" + item.substr(0, sl) + "/" + uid + "/" + item.substr(sl + 1) + "/config";
    cli_.publish(topic.c_str(), (const uint8_t*)"", 0, true);
  }
  Serial.printf("[mqtt] discovery: %u devices, %u sensors\n", (unsigned)c.devs.size(), (unsigned)c.sensors.size());
}

// --------------------------------------------------------------- state
void publishDevice(int i) {
  if (!cli_.connected()) return;
  std::string id;
  bool dim, light, on;
  float lv;
  {
    app::Lock l;
    if (i < 0 || i >= app::engine.count()) return;
    const DevCfg& c = app::engine.cfg(i);
    id = c.id;
    dim = c.type == DT_DIMMER;
    light = dim || c.haLight;
    on = app::engine.state(i).on;
    lv = app::engine.state(i).level;
  }
  if (light) {
    JsonDocument doc;
    doc["state"] = on ? "ON" : "OFF";
    doc["color_mode"] = dim ? "brightness" : "onoff";
    if (dim) doc["brightness"] = (int)(lv * 255.0f + 0.5f);
    String s;
    serializeJson(doc, s);
    pub(stateT(id), s, true);
  } else {
    pub(stateT(id), on ? "ON" : "OFF", true);
  }
}

void publishSensors(bool force) {
  if (!cli_.connected()) return;
  std::vector<std::pair<std::string, bool>> out;
  {
    app::Lock l;
    const bool* in = hal::inputs();
    for (const SensorCfg& s : app::cfg.sensors) {
      bool v = in[s.in];
      if (force || !sensValid_ || v != sensPub_[s.in]) out.push_back({s.id, v});
      sensPub_[s.in] = v;
    }
    sensValid_ = true;
  }
  for (auto& p : out) pub(stateT(p.first), p.second ? "ON" : "OFF", true);
}

void publishMbDevice(int dev) {
  if (!cli_.connected()) return;
  std::string id;
  {
    app::Lock l;
    if (dev < 0 || dev >= (int)app::cfg.mbdevs.size()) return;
    id = app::cfg.mbdevs[dev].id;
  }
  JsonDocument doc;
  bool online = false;
  if (!mb::deviceJson(dev, doc.to<JsonObject>(), online)) return;
  String s;
  serializeJson(doc, s);
  pub(mc_.base + "/mb/" + id + "/avail", online ? "online" : "offline", true);
  pub(mc_.base + "/mb/" + id + "/state", s, true);
}

void publishZones() {
  if (!cli_.connected()) return;
  std::vector<std::string> ids;
  bool hasZones;
  {
    app::Lock l;
    for (const ZoneCfg& z : app::cfg.zones) ids.push_back(z.id);
    hasZones = !ids.empty();
  }
  for (size_t i = 0; i < ids.size(); ++i) {
    bool fs = false;
    bool h = mb::zoneHeating((int)i, fs);
    pub(mc_.base + "/zone/" + ids[i] + "/state", h ? "ON" : "OFF", true);
    pub(mc_.base + "/zone/" + ids[i] + "/attr", fs ? "{\"regim\":\"avarie (termostat fără răspuns)\"}" : "{\"regim\":\"normal\"}", true);
  }
  if (hasZones) {
    JsonDocument st;
    mb::stateJson(st.to<JsonObject>());
    pub(mc_.base + "/heat/demand", st["dem"].as<bool>() ? "ON" : "OFF", true);
    pub(mc_.base + "/heat/pump", st["pump"].as<bool>() ? "ON" : "OFF", true);
  }
}

static uint32_t lastDiag_ = 0;
static void publishDiag() {
  JsonDocument doc;
  doc["ip"] = net::ip();
  doc["up"] = millis() / 1000;
  doc["rssi"] = net::rssi();
  int ok = 0;
  for (int i = 0; i < hal::chipCount(); ++i) ok += hal::chip(i).online ? 1 : 0;
  doc["chips"] = String(ok) + "/" + String(hal::chipCount());
  doc["heap"] = ESP.getFreeHeap();
  String s;
  serializeJson(doc, s);
  pub(mc_.base + "/diag", s, true);
}

static void publishAll() {
  int n;
  {
    app::Lock l;
    n = app::engine.count();
  }
  for (int i = 0; i < n; ++i) publishDevice(i);
  publishSensors(true);
  publishDiag();
  size_t nmb;
  {
    app::Lock l;
    nmb = app::cfg.mbdevs.size();
  }
  for (size_t i = 0; i < nmb; ++i) publishMbDevice((int)i);
  publishZones();
}

// --------------------------------------------------------------- commands
static void onMessage(char* topic, uint8_t* payload, unsigned int len) {
  std::string tp(topic);
  std::string msg((const char*)payload, len);
  if (tp == mc_.disc + "/status") {
    if (msg == "online") { needDiscovery_ = true; }
    return;
  }
  if (tp == mc_.base + "/cmd") {
    if (msg == "restart") app::requestReboot();
    return;
  }
  std::string mbp = mc_.base + "/mb/";
  if (tp.compare(0, mbp.size(), mbp) == 0 && tp.size() > mbp.size() + 4 && tp.compare(tp.size() - 4, 4, "/set") == 0) {
    std::string rest = tp.substr(mbp.size(), tp.size() - mbp.size() - 4);  // <dev>/<reg|mode>
    size_t sl = rest.find('/');
    if (sl == std::string::npos) return;
    std::string devId = rest.substr(0, sl), what = rest.substr(sl + 1);
    int dev = -1, reg = -1;
    float value = 0;
    {
      app::Lock l;
      for (size_t i = 0; i < app::cfg.mbdevs.size(); ++i)
        if (app::cfg.mbdevs[i].id == devId) dev = (int)i;
      if (dev < 0 || app::cfg.mbdevs[dev].tplIdx < 0) return;
      const MbTemplate& t = app::cfg.tpls[app::cfg.mbdevs[dev].tplIdx];
      if (what == "mode") {
        reg = t.roleIndex(MR_ONOFF);
        value = msg == "off" ? 0 : 1;
      } else {
        for (size_t r = 0; r < t.regs.size(); ++r)
          if (t.regs[r].id == what) reg = (int)r;
        if (msg == "ON") value = 1;
        else if (msg == "OFF") value = 0;
        else value = atof(msg.c_str());
      }
    }
    if (reg >= 0) mb::requestWrite(dev, reg, value);
    return;
  }
  std::string pre = mc_.base + "/";
  if (tp.compare(0, pre.size(), pre) != 0 || tp.size() < pre.size() + 5 ||
      tp.compare(tp.size() - 4, 4, "/set") != 0)
    return;
  std::string id = tp.substr(pre.size(), tp.size() - pre.size() - 4);

  int dev;
  bool dim;
  {
    app::Lock l;
    dev = app::engine.find(id);
    if (dev < 0) return;
    dim = app::engine.cfg(dev).type == DT_DIMMER;
  }
  Cmd c{};
  c.kind = Cmd::DEV;
  c.dev = dev;
  c.on = -1;
  c.level = -1;
  if (!msg.empty() && msg[0] == '{') {
    JsonDocument doc;
    if (deserializeJson(doc, msg)) return;
    const char* st = doc["state"];
    if (st) c.on = strcmp(st, "ON") == 0 ? 1 : 0;
    if (dim && !doc["brightness"].isNull()) c.level = doc["brightness"].as<int>() / 255.0f;
    if (c.on == 0) c.level = -1;
  } else if (msg == "ON") c.on = 1;
  else if (msg == "OFF") c.on = 0;
  else if (msg == "TOGGLE") {
    app::Lock l;
    c.on = app::engine.state(dev).on ? 0 : 1;
  } else return;
  app::sendCmd(c);
}

// --------------------------------------------------------------- connection
void begin() {
  cli_.setBufferSize(2048);
  cli_.setKeepAlive(30);
  cli_.setSocketTimeout(3);
  cli_.setCallback(onMessage);
}

bool connected() { return cli_.connected(); }
const char* stateText() { return state_; }

void loop(uint32_t now) {
  if (seenGen_ != app::cfgGen) {
    seenGen_ = app::cfgGen;
    MqttCfg n;
    {
      app::Lock l;
      n = app::cfg.mqtt;
    }
    std::string sig = std::to_string(n.enabled) + n.host + ":" + std::to_string(n.port) + n.user + n.pass +
                      n.base + n.disc;
    if (sig != sig_) {
      if (cli_.connected()) {
        pub(availT(), "offline", true);
        cli_.disconnect();
      }
      sig_ = sig;
      mc_ = n;
      lastTry_ = 0;
    }
    needDiscovery_ = true;
  }

  if (!mc_.enabled) { state_ = "dezactivat"; return; }
  if (!net::connected()) { state_ = "fără rețea"; return; }

  if (!cli_.connected()) {
    state_ = "deconectat";
    if (lastTry_ && now - lastTry_ < 5000) return;
    lastTry_ = now;
    cli_.setServer(mc_.host.c_str(), mc_.port);
    std::string cid = app::uid();
    const char* user = mc_.user.empty() ? nullptr : mc_.user.c_str();
    const char* pass = mc_.pass.empty() ? nullptr : mc_.pass.c_str();
    std::string at = availT();
    if (!cli_.connect(cid.c_str(), user, pass, at.c_str(), 1, true, "offline")) {
      Serial.printf("[mqtt] connect to %s failed, rc=%d\n", mc_.host.c_str(), cli_.state());
      return;
    }
    Serial.printf("[mqtt] connected to %s\n", mc_.host.c_str());
    pub(at, "online", true);
    cli_.subscribe((mc_.base + "/+/set").c_str());
    cli_.subscribe((mc_.disc + "/status").c_str());
    cli_.subscribe((mc_.base + "/cmd").c_str());
    cli_.subscribe((mc_.base + "/mb/+/+/set").c_str());
    needDiscovery_ = true;
  }
  state_ = "conectat";
  if (needDiscovery_) {
    needDiscovery_ = false;
    publishDiscovery();
    publishAll();
    lastDiag_ = now;
  }
  if (now - lastDiag_ > 60000) {
    lastDiag_ = now;
    publishDiag();
  }
  cli_.loop();
}

}  // namespace mqtt
