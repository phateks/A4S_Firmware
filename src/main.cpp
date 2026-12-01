// House Master firmware - KC868-A4S + IOExtender
//
// Tasks:
//   io task (core 1, 10 ms): read inputs, run local logic, write outputs.
//                            Works with no network at all.
//   Arduino loop:            network, MQTT, web live updates, state saving.
//   async_tcp task:          web server / websocket handlers.
#include <Arduino.h>
#include <LittleFS.h>
#include "app.h"
#include "hal.h"
#include "net.h"
#include "mqtt.h"
#include "web.h"
#include "modbus.h"

namespace app {

Config cfg;
Engine engine;
SemaphoreHandle_t mx;
QueueHandle_t cmdQ;
volatile uint32_t devDirty = 0;
volatile bool inDirty = false;
volatile uint32_t reservedOuts = 0;
volatile uint32_t cfgGen = 1;
volatile bool rebootAt = false;
uint32_t rebootTime = 0;
static float rawDuty[N_OUT];  // test values for outputs not used by any device

float outputDuty(uint8_t o) {
  if (o >= N_OUT) return 0;
  return engine.deviceForOutput(o) >= 0 ? engine.outDuty(o) : rawDuty[o];
}

void sendCmd(const Cmd& c) { xQueueSend(cmdQ, &c, 0); }

void requestReboot(uint32_t delayMs) {
  rebootTime = millis() + delayMs;
  rebootAt = true;
}

std::string uid() {
  uint64_t m = ESP.getEfuseMac();
  char b[16];
  snprintf(b, sizeof b, "hm_%02x%02x%02x", (uint8_t)(m >> 24), (uint8_t)(m >> 32), (uint8_t)(m >> 40));
  return b;
}

static bool netEqual(const NetCfg& a, const NetCfg& b) {
  return a.eth == b.eth && a.ssid == b.ssid && a.pass == b.pass && a.dhcp == b.dhcp && a.ip == b.ip &&
         a.gw == b.gw && a.mask == b.mask && a.dns == b.dns;
}

bool applyConfigJson(JsonVariantConst j, std::string& err, bool& needReboot) {
  Config old;
  {
    Lock l;
    old = cfg;
  }
  Config n;
  if (!configFromJson(j, old, n, err)) return false;
  needReboot = !netEqual(old.net, n.net) || old.sys.host != n.sys.host || old.sys.admin != n.sys.admin ||
               (net::setupMode() && n.net.configured());
  if (!saveConfig(n)) {
    err = "Nu pot salva configurația în flash";
    return false;
  }
  {
    Lock l;
    cfg = n;
    uint32_t res = heatingOutputs(n);
    for (int o = 0; o < N_OUT; ++o)
      if (!(res & (1u << o))) rawDuty[o] = 0;
    // outputs no longer used by heating go off
    for (int o = 0; o < N_OUT; ++o)
      if ((reservedOuts & (1u << o)) && !(res & (1u << o))) hal::setOutput(o, 0);
    reservedOuts = res;
    engine.setReserved(res);
    engine.configure(n.devs);
    hal::setPcaFrequency(n.sys.pcaFreq);
    devDirty = 0xFFFFFFFF;
  }
  cfgGen = cfgGen + 1;
  Serial.printf("[cfg] applied: %u devices, %u sensors%s\n", (unsigned)n.devs.size(), (unsigned)n.sensors.size(),
                needReboot ? " (network change -> reboot needed)" : "");
  return true;
}

}  // namespace app

// ---------------------------------------------------------------- I/O task
static void onOut(uint8_t out, float duty, void*) { hal::setOutput(out, duty); }
static void onChange(int d, void*) {
  if (d >= 0 && d < 32) app::devDirty |= (1u << d);
}

static void ioTask(void*) {
  static bool last[N_IN];
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    uint32_t now = millis();
    {
      app::Lock l;
      hal::poll(now);
      Cmd c;
      while (xQueueReceive(app::cmdQ, &c, 0) == pdTRUE) {
        if (c.kind == Cmd::DEV) {
          app::engine.command(c.dev, c.on, c.level);
        } else if (c.kind == Cmd::HEAT_OUT) {
          if (c.out < N_OUT && (app::reservedOuts & (1u << c.out)) && app::rawDuty[c.out] != c.duty) {
            app::rawDuty[c.out] = c.duty;
            hal::setOutput(c.out, c.duty);
            app::devDirty |= 0x80000000u;
          }
        } else if (c.out < N_OUT && app::engine.deviceForOutput(c.out) < 0 && !(app::reservedOuts & (1u << c.out))) {
          app::rawDuty[c.out] = constrain(c.duty, 0.0f, 1.0f);
          hal::setOutput(c.out, app::rawDuty[c.out]);
          app::inDirty = true;  // nudge web refresh
          app::devDirty |= 0x80000000u;
        }
      }
      const bool* in = hal::inputs();
      app::engine.onInputs(in, now);
      app::engine.tick(now);
      hal::flush();
      if (memcmp(last, in, sizeof last) != 0) {
        memcpy(last, in, sizeof last);
        app::inDirty = true;
      }
    }
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(10));
  }
}

// ---------------------------------------------------------------- setup button
// Hold the BOOT/IO0 button for 10 s while running -> restart into the setup AP.
static const int SETUP_BTN = 0;
static uint32_t btnSince = 0;

static void checkSetupButton(uint32_t now) {
  if (digitalRead(SETUP_BTN) == LOW) {
    if (!btnSince) btnSince = now ? now : 1;
    else if (now - btnSince > 10000) {
      Serial.println("[sys] setup button held -> setup AP after reboot");
      app::setSetupFlag();
      btnSince = 0;
      app::requestReboot(200);
    }
  } else {
    btnSince = 0;
  }
}

// ---------------------------------------------------------------- Arduino
void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.printf("\n[sys] House Master %s\n", FW_VERSION);
  pinMode(SETUP_BTN, INPUT_PULLUP);

  app::mx = xSemaphoreCreateMutex();
  app::cmdQ = xQueueCreate(32, sizeof(Cmd));

  if (!LittleFS.begin(true)) Serial.println("[sys] LittleFS mount failed");
  if (!app::loadConfig(app::cfg)) Serial.println("[cfg] no config, using defaults");

  hal::begin(app::cfg.sys.pcaFreq);
  app::engine.setCallbacks(onOut, onChange, nullptr);
  app::reservedOuts = heatingOutputs(app::cfg);
  app::engine.setReserved(app::reservedOuts);
  app::engine.configure(app::cfg.devs);
  app::restoreStates();
  hal::flush();
  for (int i = 0; i < hal::chipCount(); ++i)
    Serial.printf("[hw] 0x%02X %-28s %s\n", hal::chip(i).addr, hal::chip(i).name,
                  hal::chip(i).online ? "OK" : "LIPSĂ");

  xTaskCreatePinnedToCore(ioTask, "io", 6144, nullptr, 5, nullptr, 1);

  bool forceSetup = app::forceSetupFlag(true);
  net::begin(app::cfg.net, app::cfg.sys, forceSetup);
  mb::begin();
  mqtt::begin();
  web::begin();
}

void loop() {
  static uint32_t statesDirtyAt = 0;
  uint32_t now = millis();

  net::loop(now);
  mqtt::loop(now);

  uint32_t changed;
  {
    app::Lock l;
    changed = app::devDirty;
    app::devDirty = 0;
  }
  uint32_t devMask = changed & 0x7FFFFFFFu;
  if (devMask) {
    for (int i = 0; i < 31; ++i)
      if (devMask & (1u << i)) mqtt::publishDevice(i);
    statesDirtyAt = now ? now : 1;
  }
  if (app::inDirty) mqtt::publishSensors(false);
  uint64_t mbDirty = mb::takeDirtyDevs();
  for (int i = 0; i < 64 && mbDirty; ++i)
    if (mbDirty & (1ULL << i)) {
      mqtt::publishMbDevice(i);
      mbDirty &= ~(1ULL << i);
    }
  if (mb::takeDirtyZones()) mqtt::publishZones();
  web::loop(now, changed);

  if (statesDirtyAt && now - statesDirtyAt > 3000) {
    statesDirtyAt = 0;
    app::saveStates();
  }

  checkSetupButton(now);

  if (app::rebootAt && (int32_t)(now - app::rebootTime) >= 0) {
    app::saveStates();
    Serial.println("[sys] reboot");
    delay(100);
    ESP.restart();
  }
  delay(2);
}
