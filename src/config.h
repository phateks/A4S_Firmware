// User configuration (stored as /config.json on LittleFS).
#pragma once
#include <string>
#include <vector>
#include <ArduinoJson.h>
#include "logic.h"
#include "mb_core.h"

struct NetCfg {
  bool eth = false;  // false = WiFi, true = Ethernet (LAN8720)
  std::string ssid, pass;
  bool dhcp = true;
  std::string ip, gw, mask, dns;
  bool configured() const { return eth || !ssid.empty(); }
};

struct MqttCfg {
  bool enabled = false;
  std::string host;
  uint16_t port = 1883;
  std::string user, pass;
  std::string base = "housemaster";      // topic prefix
  std::string disc = "homeassistant";    // HA discovery prefix
};

struct SysCfg {
  std::string name = "House Master";
  std::string host = "housemaster";      // mDNS host name -> housemaster.local
  std::string admin;                     // web UI password (user "admin"), empty = none
  uint16_t pcaFreq = 1000;               // PCA9685 PWM frequency (Hz)
  std::string ghToken;                   // GitHub token (read-only), only for a private repository
};

struct SensorCfg {
  std::string id, name, cls;  // cls = HA device_class (door, window, motion, ...) or empty
  uint8_t in = IN_NONE;
};

struct Config {
  NetCfg net;
  MqttCfg mqtt;
  SysCfg sys;
  std::vector<DevCfg> devs;
  std::vector<SensorCfg> sensors;
  // Modbus RTU (RS485)
  MbBusCfg bus;
  std::vector<MbTemplate> tpls;
  std::vector<MbDevice> mbdevs;
  std::vector<ZoneCfg> zones;
  HeatCfg heat;
};

// Bitmask of local outputs driven by the heating logic (not available to devices)
uint32_t heatingOutputs(const Config& c);

// Parse + validate. Secrets missing from the JSON are taken from `old`.
// Returns false and fills err (Romanian, user-facing) on validation failure.
bool configFromJson(JsonVariantConst j, const Config& old, Config& out, std::string& err);
// redact = true replaces passwords with "" and adds "...Set": true flags.
void configToJson(const Config& c, JsonObject j, bool redact);
