#include "web.h"
#include <ESPAsyncWebServer.h>
#include <Update.h>
#include "app.h"
#include "hal.h"
#include "net.h"
#include "mqtt.h"
#include "modbus.h"
#include "web_index.h"
#include "ghupdate.h"

namespace web {

static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");
static volatile bool fullPending_ = false;
static uint32_t lastIn_ = 0, lastSt_ = 0, lastClean_ = 0, lastMb_ = 0;
static const size_t MAX_BODY = 48 * 1024;

// ------------------------------------------------------------------ helpers
static bool auth(AsyncWebServerRequest* r) {
  if (net::setupMode()) return true;
  std::string pw;
  {
    app::Lock l;
    pw = app::cfg.sys.admin;
  }
  if (pw.empty() || r->authenticate("admin", pw.c_str())) return true;
  r->requestAuthentication();
  return false;
}

static void sendJson(AsyncWebServerRequest* r, JsonDocument& doc, int code = 200) {
  String s;
  serializeJson(doc, s);
  r->send(code, "application/json", s);
}

static void sendIndex(AsyncWebServerRequest* r) {
  AsyncWebServerResponse* res = r->beginResponse(200, "text/html", INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
  res->addHeader("Content-Encoding", "gzip");
  res->addHeader("Cache-Control", "no-cache");
  r->send(res);
}

// Collect a request body into a malloc'ed buffer (freed by the library)
static void collectBody(AsyncWebServerRequest* r, uint8_t* data, size_t len, size_t index, size_t total) {
  if (total > MAX_BODY) return;
  if (index == 0) {
    r->_tempObject = malloc(total + 1);
    if (!r->_tempObject) return;
    ((char*)r->_tempObject)[total] = 0;
  }
  if (r->_tempObject) memcpy((char*)r->_tempObject + index, data, len);
}

static void hwInfo(JsonObject o) {
  char b[8];
  JsonArray ins = o["inputs"].to<JsonArray>();
  for (uint8_t i = 0; i < N_IN; ++i) ins.add(inputName(i, b, sizeof b));
  JsonArray outs = o["outputs"].to<JsonArray>();
  for (uint8_t i = 0; i < N_OUT; ++i) {
    JsonObject x = outs.add<JsonObject>();
    x["id"] = outputName(i, b, sizeof b);
    ChKind k = outputKind(i);
    x["kind"] = k == CK_R ? "relay" : k == CK_AO ? "0-10V" : "pwm";
  }
  o["ai"] = N_AI;
}

static void statusInfo(JsonObject o) {
  o["fw"] = FW_VERSION;
  o["uid"] = app::uid();
  o["mode"] = net::modeName();
  o["setup"] = net::setupMode();
  o["online"] = net::connected();
  o["ip"] = net::ip();
  o["ap"] = net::apActive();
  o["apSsid"] = net::apSsid();
  o["rssi"] = net::rssi();
  o["mac"] = net::mac();
  o["mqtt"] = mqtt::stateText();
  o["up"] = millis() / 1000;
  o["heap"] = ESP.getFreeHeap();
  JsonArray ch = o["chips"].to<JsonArray>();
  for (int i = 0; i < hal::chipCount(); ++i) {
    JsonObject c = ch.add<JsonObject>();
    c["name"] = hal::chip(i).name;
    c["addr"] = hal::chip(i).addr;
    c["ok"] = hal::chip(i).online;
  }
  JsonArray ai = o["ai"].to<JsonArray>();
  for (int i = 0; i < N_AI; ++i) ai.add(hal::analogRaw(i));
}

// ------------------------------------------------------------------ websocket
static void handleWsMsg(const char* msg) {
  JsonDocument doc;
  if (deserializeJson(doc, msg)) return;
  const char* c = doc["c"];
  if (!c) return;
  Cmd cmd{};
  if (!strcmp(c, "dev")) {
    cmd.kind = Cmd::DEV;
    cmd.dev = doc["i"] | -1;
    cmd.on = doc["on"].isNull() ? -1 : (doc["on"].as<int>() ? 1 : 0);
    cmd.level = doc["lv"].isNull() ? -1.0f : doc["lv"].as<float>();
    app::sendCmd(cmd);
  } else if (!strcmp(c, "out")) {
    cmd.kind = Cmd::RAW_OUT;
    cmd.out = parseOutput(doc["o"] | "");
    cmd.duty = doc["d"] | 0.0f;
    if (cmd.out != OUT_NONE) app::sendCmd(cmd);
  } else if (!strcmp(c, "mbw")) {
    int d = doc["d"] | -1, r = doc["r"] | -1;
    if (d >= 0 && r >= 0) mb::requestWrite(d, r, doc["v"] | 0.0f);
  } else if (!strcmp(c, "full")) {
    fullPending_ = true;
  }
}

static void onWs(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type, void* arg, uint8_t* data,
                 size_t len) {
  if (type == WS_EVT_CONNECT) {
    fullPending_ = true;
  } else if (type == WS_EVT_DATA) {
    AwsFrameInfo* info = (AwsFrameInfo*)arg;
    if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT && len < 512) {
      char buf[512];
      memcpy(buf, data, len);
      buf[len] = 0;
      handleWsMsg(buf);
    }
  }
}

static void sendInputs() {
  char v[N_IN + 1];
  {
    app::Lock l;
    const bool* in = hal::inputs();
    for (int i = 0; i < N_IN; ++i) v[i] = in[i] ? '1' : '0';
  }
  v[N_IN] = 0;
  String s = String("{\"t\":\"in\",\"v\":\"") + v + "\"}";
  ws.textAll(s);
}

static void sendDevices(uint32_t mask, bool all) {
  JsonDocument doc;
  doc["t"] = "dev";
  JsonArray d = doc["d"].to<JsonArray>();
  JsonArray o = doc["out"].to<JsonArray>();
  {
    app::Lock l;
    for (int i = 0; i < app::engine.count(); ++i) {
      if (!all && !(i < 32 && (mask & (1u << i)))) continue;
      JsonObject x = d.add<JsonObject>();
      x["i"] = i;
      x["id"] = app::engine.cfg(i).id;
      x["on"] = app::engine.state(i).on;
      x["lv"] = app::engine.state(i).level;
    }
    for (uint8_t k = 0; k < N_OUT; ++k) o.add(app::outputDuty(k));
  }
  String s;
  serializeJson(doc, s);
  ws.textAll(s);
}

static void sendModbus() {
  JsonDocument doc;
  doc["t"] = "mb";
  mb::stateJson(doc.as<JsonObject>());
  String s;
  serializeJson(doc, s);
  ws.textAll(s);
}

static void sendStatus() {
  JsonDocument doc;
  doc["t"] = "st";
  statusInfo(doc.as<JsonObject>());
  String s;
  serializeJson(doc, s);
  ws.textAll(s);
}

void loop(uint32_t now, uint32_t changed) {
  if (now - lastClean_ > 1000) {
    lastClean_ = now;
    ws.cleanupClients();
  }
  if (ws.count() == 0) {
    app::inDirty = false;
    return;
  }
  if (fullPending_) {
    fullPending_ = false;
    sendInputs();
    sendDevices(0, true);
    sendStatus();
    app::inDirty = false;
    lastSt_ = now;
    return;
  }
  if (app::inDirty && now - lastIn_ >= 50) {
    app::inDirty = false;
    lastIn_ = now;
    sendInputs();
  }
  if (changed) sendDevices(changed, false);
  if (now - lastSt_ > 2000) {
    lastSt_ = now;
    sendStatus();
  }
  if (now - lastMb_ > 1000) {
    lastMb_ = now;
    sendModbus();
  }
}

// ------------------------------------------------------------------ routes
void begin() {
  std::string pw;
  {
    app::Lock l;
    pw = app::cfg.sys.admin;
  }
  if (!pw.empty() && !net::setupMode()) ws.setAuthentication("admin", pw.c_str());
  ws.onEvent(onWs);
  server.addHandler(&ws);

  server.on("/", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (auth(r)) sendIndex(r);
  });

  server.on("/api/info", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    statusInfo(doc["status"].to<JsonObject>());
    hwInfo(doc["hw"].to<JsonObject>());
    sendJson(r, doc);
  });

  server.on("/api/config", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    {
      app::Lock l;
      configToJson(app::cfg, doc.to<JsonObject>(), true);
    }
    sendJson(r, doc);
  });

  server.on(
      "/api/config", HTTP_POST,
      [](AsyncWebServerRequest* r) {
        if (!auth(r)) return;
        JsonDocument res;
        if (!r->_tempObject) {
          res["ok"] = false;
          res["err"] = "Corp cerere lipsă sau prea mare";
          sendJson(r, res, 400);
          return;
        }
        JsonDocument doc;
        if (deserializeJson(doc, (const char*)r->_tempObject)) {
          res["ok"] = false;
          res["err"] = "JSON invalid";
          sendJson(r, res, 400);
          return;
        }
        std::string err;
        bool reboot = false;
        bool ok = app::applyConfigJson(doc.as<JsonVariantConst>(), err, reboot);
        res["ok"] = ok;
        if (!ok) res["err"] = err;
        res["reboot"] = reboot;
        sendJson(r, res, ok ? 200 : 422);
      },
      nullptr, collectBody);

  server.on("/api/scan", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    if (r->hasParam("start")) net::startScan();
    int n = net::scanResults(doc["nets"].to<JsonArray>());
    doc["running"] = n < 0;
    sendJson(r, doc);
  });

  server.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    r->send(200, "application/json", "{\"ok\":true}");
    app::requestReboot();
  });

  server.on("/api/setup-ap", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    app::setSetupFlag();
    r->send(200, "application/json", "{\"ok\":true}");
    app::requestReboot();
  });

  server.on("/api/factory", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    app::factoryReset();
    r->send(200, "application/json", "{\"ok\":true}");
    app::requestReboot();
  });

  server.on("/api/backup", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    {
      app::Lock l;
      configToJson(app::cfg, doc.to<JsonObject>(), true);  // without passwords
    }
    String s;
    serializeJsonPretty(doc, s);
    AsyncWebServerResponse* res = r->beginResponse(200, "application/json", s);
    res->addHeader("Content-Disposition", "attachment; filename=\"housemaster-config.json\"");
    r->send(res);
  });

  // Firmware update from the GitHub releases (check -> install latest)
  server.on("/api/fw/status", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    gh::status(doc.to<JsonObject>());
    sendJson(r, doc);
  });
  server.on("/api/fw/check", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    doc["ok"] = gh::check();
    gh::status(doc["st"].to<JsonObject>());
    sendJson(r, doc);
  });
  server.on("/api/fw/install", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    bool ok = gh::install(r->hasParam("force"));
    doc["ok"] = ok;
    if (!ok) doc["err"] = "Nu pot porni actualizarea acum";
    gh::status(doc["st"].to<JsonObject>());
    sendJson(r, doc, ok ? 200 : 409);
  });

  // Firmware update (.bin from PlatformIO: .pio/build/kc868_a4s/firmware.bin)
  server.on(
      "/update", HTTP_POST,
      [](AsyncWebServerRequest* r) {
        if (!auth(r)) return;
        bool ok = !Update.hasError() && Update.isFinished();
        JsonDocument res;
        res["ok"] = ok;
        if (!ok) res["err"] = Update.errorString();
        sendJson(r, res, ok ? 200 : 500);
        if (ok) app::requestReboot(1500);
      },
      [](AsyncWebServerRequest* r, const String&, size_t index, uint8_t* data, size_t len, bool final) {
        if (index == 0) {
          if (!net::setupMode()) {
            std::string pw;
            {
              app::Lock l;
              pw = app::cfg.sys.admin;
            }
            if (!pw.empty() && !r->authenticate("admin", pw.c_str())) return;
          }
          if (gh::busy() || Update.isRunning()) return;  // a GitHub update is running
          Serial.println("[ota] start");
          Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
        }
        if (!Update.isRunning()) return;
        if (len) Update.write(data, len);
        if (final) {
          Update.end(true);
          Serial.printf("[ota] done, %u bytes, %s\n", (unsigned)(index + len), Update.hasError() ? "ERROR" : "ok");
        }
      });

  // ---- Modbus manual tools
  auto mbPost = [](const char* url, std::function<bool(JsonDocument&, String&)> fn) {
    server.on(
        url, HTTP_POST,
        [fn](AsyncWebServerRequest* r) {
          if (!auth(r)) return;
          JsonDocument in, res;
          String err;
          if (!r->_tempObject || deserializeJson(in, (const char*)r->_tempObject)) {
            r->send(400, "application/json", "{\"ok\":false,\"err\":\"JSON invalid\"}");
            return;
          }
          bool ok = fn(in, err);
          res["ok"] = ok;
          if (!ok) res["err"] = err;
          sendJson(r, res, ok ? 200 : 409);
        },
        nullptr, collectBody);
  };
  mbPost("/api/mb/scan", [](JsonDocument& j, String& err) {
    bool ok = mb::startScan(j["from"] | 1, j["to"] | 32, j["baud"] | 9600, j["fmt"] | "8N1", j["timeout"] | 100);
    if (!ok) err = "Altă operație Modbus e în curs sau parametri invalizi";
    return ok;
  });
  mbPost("/api/mb/read", [](JsonDocument& j, String& err) {
    bool ok = mb::startRead(j["addr"] | 1, j["fc"] | 3, j["start"] | 0, j["count"] | 1);
    if (!ok) err = "Altă operație Modbus e în curs sau parametri invalizi";
    return ok;
  });
  mbPost("/api/mb/write", [](JsonDocument& j, String& err) {
    uint16_t v[2] = {(uint16_t)(j["values"][0] | 0), (uint16_t)(j["values"][1] | 0)};
    uint8_t n = j["values"].size() > 1 ? 2 : 1;
    bool ok = mb::startWrite(j["addr"] | 1, j["fc"] | 6, j["reg"] | 0, v, n);
    if (!ok) err = "Altă operație Modbus e în curs sau parametri invalizi";
    return ok;
  });
  server.on("/api/mb/job", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!auth(r)) return;
    JsonDocument doc;
    mb::jobJson(doc.to<JsonObject>());
    sendJson(r, doc);
  });

  // Captive portal: anything unknown while the setup AP is active -> UI
  server.onNotFound([](AsyncWebServerRequest* r) {
    if (net::apActive() && r->client()->localIP() == IPAddress(192, 168, 4, 1) && r->host() != "192.168.4.1") {
      r->redirect("http://192.168.4.1/");
      return;
    }
    if (r->method() == HTTP_GET && !r->url().startsWith("/api/")) {
      if (auth(r)) sendIndex(r);
      return;
    }
    r->send(404, "text/plain", "Not found");
  });

  server.begin();
}

}  // namespace web
