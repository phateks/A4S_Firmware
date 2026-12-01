#include "app.h"
#include <LittleFS.h>
#include <Preferences.h>

namespace app {

static const char* CFG_FILE = "/config.json";
static const char* CFG_TMP = "/config.tmp";

bool loadConfig(Config& c) {
  File f = LittleFS.open(CFG_FILE, "r");
  if (!f) return false;
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, f);
  f.close();
  if (e) {
    Serial.printf("[cfg] parse error: %s\n", e.c_str());
    return false;
  }
  std::string err;
  Config def;
  if (!configFromJson(doc.as<JsonVariantConst>(), def, c, err)) {
    Serial.printf("[cfg] invalid: %s\n", err.c_str());
    return false;
  }
  return true;
}

bool saveConfig(const Config& c) {
  JsonDocument doc;
  configToJson(c, doc.to<JsonObject>(), false);
  File f = LittleFS.open(CFG_TMP, "w");
  if (!f) return false;
  size_t n = serializeJson(doc, f);
  f.close();
  if (n == 0) return false;
  LittleFS.remove(CFG_FILE);
  return LittleFS.rename(CFG_TMP, CFG_FILE);
}

void factoryReset() {
  LittleFS.remove(CFG_FILE);
  Preferences p;
  p.begin("hm", false);
  p.clear();
  p.end();
}

// States are stored as one JSON string: {"id":[on,level*1000],...}
void saveStates() {
  JsonDocument doc;
  {
    Lock l;
    for (int i = 0; i < engine.count(); ++i) {
      const DevCfg& c = engine.cfg(i);
      if (!c.restore) continue;
      JsonArray a = doc[c.id].to<JsonArray>();
      a.add(engine.state(i).on ? 1 : 0);
      a.add((int)(engine.state(i).level * 1000));
    }
  }
  String s;
  serializeJson(doc, s);
  Preferences p;
  p.begin("hm", false);
  if (p.getString("st", "") != s) p.putString("st", s);
  p.end();
}

void restoreStates() {
  Preferences p;
  p.begin("hm", true);
  String s = p.getString("st", "{}");
  p.end();
  JsonDocument doc;
  if (deserializeJson(doc, s)) return;
  Lock l;
  for (int i = 0; i < engine.count(); ++i) {
    const DevCfg& c = engine.cfg(i);
    if (!c.restore || (c.type == DT_SWITCH && c.mode == SW_FOLLOW)) continue;
    JsonArrayConst a = doc[c.id].as<JsonArrayConst>();
    if (a.isNull()) continue;
    DevState st;
    st.on = a[0].as<int>() != 0;
    st.level = a[1].as<int>() / 1000.0f;
    engine.setState(i, st);
  }
}

void setSetupFlag() {
  Preferences p;
  p.begin("hm", false);
  p.putBool("setup", true);
  p.end();
}

bool forceSetupFlag(bool clear) {
  Preferences p;
  p.begin("hm", false);
  bool v = p.getBool("setup", false);
  if (clear && v) p.remove("setup");
  p.end();
  return v;
}

}  // namespace app
