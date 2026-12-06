// PC unit tests for the hardware-independent parts (logic + config validation).
// Build: g++ -std=c++17 -I src -I <ArduinoJson>/src test/host/test_main.cpp src/logic.cpp src/hw_map.cpp src/config_json.cpp src/mb_core.cpp
#include <cstdio>
#include <cstring>
#include <cmath>
#include "logic.h"
#include "config.h"
#include "mb_core.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static float outs[N_OUT];
static int changes = 0;
static void onOut(uint8_t o, float d, void*) { outs[o] = d; }
static void onCh(int, void*) { ++changes; }

struct Sim {
  Engine e;
  bool in[N_IN] = {};
  uint32_t t = 1000;
  Sim(const std::vector<DevCfg>& d) {
    e.setCallbacks(onOut, onCh, nullptr);
    memset(outs, 0, sizeof outs);
    e.configure(d);
    e.onInputs(in, t);
  }
  void step(uint32_t ms) {
    for (uint32_t k = 0; k < ms; k += 10) { t += 10; e.onInputs(in, t); e.tick(t); }
  }
  void press(uint8_t x, uint32_t ms) { in[x] = true; step(ms); in[x] = false; step(20); }
};

static uint8_t I(const char* s) { return parseInput(s); }
static uint8_t O(const char* s) { return parseOutput(s); }

int main() {
  // ---- hw map
  CHECK(I("DI1") == 0 && I("di12") == 11 && I("X1") == 12 && I("X70") == 81);
  CHECK(I("X71") == IN_NONE && I("DI0") == IN_NONE && I("X1a") == IN_NONE);
  CHECK(O("R1") == 0 && O("R4") == 3 && O("AO1") == 4 && O("AO8") == 11 && O("PW1") == 12 && O("PW8") == 19);
  CHECK(O("R5") == OUT_NONE && O("AO9") == OUT_NONE);
  char b[8];
  CHECK(!strcmp(inputName(81, b, 8), "X70") && !strcmp(outputName(12, b, 8), "PW1"));

  // ---- push switch with 2 locations
  {
    DevCfg d; d.id = "hol"; d.type = DT_SWITCH; d.out = O("R1"); d.inA = {I("X1"), I("DI3")}; d.mode = SW_PUSH;
    Sim s({d});
    CHECK(outs[0] == 0);
    s.press(I("X1"), 100);
    CHECK(outs[0] == 1);
    s.press(I("DI3"), 100);
    CHECK(outs[0] == 0);
  }
  // ---- latch switch: every flip toggles, no toggle at boot if already ON
  {
    DevCfg d; d.id = "sc"; d.type = DT_SWITCH; d.out = O("R2"); d.inA = {I("X2"), I("X3")}; d.mode = SW_LATCH;
    Engine e; e.setCallbacks(onOut, onCh, nullptr); memset(outs, 0, sizeof outs);
    e.configure({d});
    bool in[N_IN] = {}; in[I("X2")] = true;   // switch already ON at boot
    e.onInputs(in, 10);
    CHECK(outs[1] == 0);
    in[I("X2")] = false; e.onInputs(in, 20);
    CHECK(outs[1] == 1);
    in[I("X3")] = true; e.onInputs(in, 30);
    CHECK(outs[1] == 0);
  }
  // ---- follow
  {
    DevCfg d; d.id = "f"; d.type = DT_SWITCH; d.out = O("R3"); d.inA = {I("X5"), I("X6")}; d.mode = SW_FOLLOW;
    Sim s({d});
    s.in[I("X5")] = true; s.step(20); CHECK(outs[2] == 1);
    s.in[I("X6")] = true; s.step(20); CHECK(outs[2] == 1);
    s.in[I("X5")] = false; s.step(20); CHECK(outs[2] == 1);
    s.in[I("X6")] = false; s.step(20); CHECK(outs[2] == 0);
  }
  // ---- 2-button dimmer
  {
    DevCfg d; d.id = "liv"; d.type = DT_DIMMER; d.out = O("AO1"); d.inA = {I("X23")}; d.inB = {I("X24")};
    d.stepPct = 5; d.tickMs = 100; d.longMs = 400;
    Sim s({d});
    int ao = O("AO1");
    s.press(I("X23"), 100);                  // short -> on at 100%
    CHECK(fabs(outs[ao] - 1.0f) < 1e-4);
    s.press(I("X24"), 1400);                 // long down ~1 s of ramp -> about -50%
    CHECK(outs[ao] > 0.4f && outs[ao] < 0.6f);
    CHECK(s.e.state(0).on);
    s.press(I("X24"), 100);                  // short on "down" also toggles -> off
    CHECK(outs[ao] == 0 && !s.e.state(0).on);
    float remembered = s.e.state(0).level;
    s.press(I("X23"), 100);                  // back on at remembered level
    CHECK(fabs(outs[ao] - remembered) < 1e-4);
    s.press(I("X23"), 5000);                 // ramp up saturates at 100%
    CHECK(fabs(outs[ao] - 1.0f) < 1e-4);
    s.press(I("X24"), 10000);                // ramp down never switches off
    CHECK(s.e.state(0).on && outs[ao] > 0.04f && outs[ao] < 0.06f);
  }
  // ---- long press "up" while off: starts from minimum
  {
    DevCfg d; d.id = "a"; d.type = DT_DIMMER; d.out = O("PW1"); d.inA = {I("DI1")}; d.inB = {I("DI2")};
    Sim s({d});
    s.press(I("DI2"), 1000);                 // down while off: nothing
    CHECK(!s.e.state(0).on);
    s.press(I("DI1"), 600);                  // up while off: on, low level
    CHECK(s.e.state(0).on && s.e.state(0).level < 0.2f);
  }
  // ---- single-button dimmer alternates direction
  {
    DevCfg d; d.id = "b"; d.type = DT_DIMMER; d.out = O("AO2"); d.inA = {I("X10")};
    Sim s({d});
    s.press(I("X10"), 100);                  // on 100%
    CHECK(s.e.state(0).level == 1.0f);
    s.press(I("X10"), 900);                  // at 100% -> goes down
    float l1 = s.e.state(0).level;
    CHECK(l1 < 1.0f);
    s.press(I("X10"), 900);                  // next hold -> up
    CHECK(s.e.state(0).level > l1);
    CHECK(s.e.state(0).on);
  }
  // ---- min/max/gamma mapping + HA command
  {
    DevCfg d; d.id = "c"; d.type = DT_DIMMER; d.out = O("AO3"); d.minPct = 20; d.maxPct = 80; d.gamma = 2.0f;
    Sim s({d});
    s.e.command(0, -1, 0.5f);
    CHECK(fabs(outs[O("AO3")] - (0.2f + 0.6f * 0.25f)) < 1e-4);
    s.e.command(0, 0, -1);
    CHECK(outs[O("AO3")] == 0);
    s.e.command(0, -1, 0);                   // brightness 0 = off
    CHECK(!s.e.state(0).on);
  }
  // ---- reconfigure keeps state by id, frees unbound outputs
  {
    DevCfg d; d.id = "k"; d.type = DT_SWITCH; d.out = O("R4"); d.inA = {I("X9")};
    Sim s({d});
    s.press(I("X9"), 50);
    CHECK(outs[3] == 1);
    DevCfg d2 = d; d2.out = O("R1");
    s.e.configure({d2});
    CHECK(outs[3] == 0 && outs[0] == 1);
  }

  // ---- config validation
  {
    Config def, c;
    std::string err;
    JsonDocument j;
    deserializeJson(j, R"({"devices":[
      {"id":"living","name":"Living","type":"dimmer","out":"AO1","in":["X23"],"in2":["X24"]},
      {"id":"hol","name":"Hol","type":"switch","out":"R1","in":["DI9","X3"],"mode":"latch"}],
      "sensors":[{"id":"usa","name":"Usa","in":"X70","cls":"door"}],
      "mqtt":{"enabled":true,"host":"192.168.0.197","pass":"secret"},
      "net":{"mode":"wifi","ssid":"acasa","pass":"p"}})");
    CHECK(configFromJson(j.as<JsonVariantConst>(), def, c, err));
    CHECK(c.devs.size() == 2 && c.devs[1].mode == SW_LATCH && c.sensors.size() == 1 && c.sensors[0].in == I("X70"));
    CHECK(c.mqtt.pass == "secret");

    // redacted round-trip keeps the secrets
    JsonDocument out;
    configToJson(c, out.to<JsonObject>(), true);
    CHECK(out["mqtt"]["pass"] == "" && out["mqtt"]["passSet"] == true);
    {
      JsonDocument t; deserializeJson(t, R"({"sys":{"ghToken":"github_pat_x"}})");
      Config ct; std::string et;
      CHECK(configFromJson(t.as<JsonVariantConst>(), c, ct, et) && ct.sys.ghToken == "github_pat_x");
      JsonDocument ot; configToJson(ct, ot.to<JsonObject>(), true);
      CHECK(ot["sys"]["ghToken"] == "" && ot["sys"]["ghTokenSet"] == true);
    }
    out["mqtt"].remove("pass");
    out["net"].remove("pass");
    Config c2;
    CHECK(configFromJson(out.as<JsonVariantConst>(), c, c2, err));
    CHECK(c2.mqtt.pass == "secret" && c2.net.pass == "p" && c2.devs.size() == 2);

    auto bad = [&](const char* js) {
      JsonDocument x; deserializeJson(x, js); Config r; std::string e;
      bool ok = configFromJson(x.as<JsonVariantConst>(), def, r, e);
      if (!ok) printf("  ok-rejected: %s\n", e.c_str());
      return !ok;
    };
    CHECK(bad(R"({"devices":[{"id":"a","type":"dimmer","out":"R1"}]})"));             // dimmer on relay
    CHECK(bad(R"({"devices":[{"id":"a","out":"R1"},{"id":"b","out":"R1"}]})"));      // output twice
    CHECK(bad(R"({"devices":[{"id":"a","out":"R1"},{"id":"a","out":"R2"}]})"));      // id twice
    CHECK(bad(R"({"devices":[{"id":"a","out":"R1","in":["X99"]}]})"));               // bad input
    CHECK(bad(R"({"devices":[{"id":"A b","out":"R1"}]})"));                          // bad id
    CHECK(bad(R"({"devices":[{"id":"a","type":"dimmer","out":"AO1","in":["X1"],"in2":["X1"]}]})"));
    CHECK(bad(R"({"net":{"mode":"eth","dhcp":false,"ip":"1.2.3.4"}})"));
    CHECK(bad(R"({"devices":[{"id":"a","out":"R1"}],"sensors":[{"id":"a","in":"X1"}]})"));  // id clash
  }

  // ---- Modbus frames
  {
    uint8_t f[64];
    size_t n = mbBuildRead(f, 2, 3, 0x0004, 1);
    // known frame: 02 03 00 04 00 01 C5 F8
    CHECK(n == 8 && f[0] == 2 && f[1] == 3 && f[3] == 4 && f[5] == 1);
    CHECK(f[6] == 0xC5 && f[7] == 0xF8);
    n = mbBuildRead(f, 1, 3, 0, 10);  // 01 03 00 00 00 0A C5 CD
    CHECK(f[6] == 0xC5 && f[7] == 0xCD);
    // response: 02 03 02 00 E1 + crc  (225 -> 22.5)
    uint8_t r[16] = {2, 3, 2, 0x00, 0xE1};
    uint16_t c = mbCrc(r, 5); r[5] = c & 0xFF; r[6] = c >> 8;
    uint16_t v[4]; uint8_t exc = 0;
    CHECK(mbParseRead(r, 7, 2, 3, 1, v, &exc) == MB_OK && v[0] == 225);
    r[4] ^= 1;
    CHECK(mbParseRead(r, 7, 2, 3, 1, v, &exc) == MB_CRC);
    CHECK(mbParseRead(r, 0, 2, 3, 1, v, &exc) == MB_TIMEOUT);
    uint8_t e[8] = {2, 0x83, 2};
    c = mbCrc(e, 3); e[3] = c & 0xFF; e[4] = c >> 8;
    CHECK(mbParseRead(e, 5, 2, 3, 1, v, &exc) == MB_EXCEPTION && exc == 2);
    // coils: 14 01 02 05 00 -> bits 1,0,1,0,0...
    uint8_t cr[16] = {20, 1, 2, 0x05, 0x80};
    c = mbCrc(cr, 5); cr[5] = c & 0xFF; cr[6] = c >> 8;
    uint16_t bits[16];
    CHECK(mbParseRead(cr, 7, 20, 1, 16, bits, &exc) == MB_OK && bits[0] == 1 && bits[1] == 0 && bits[2] == 1 && bits[15] == 1);
    n = mbBuildWriteCoil(f, 20, 3, true);
    CHECK(n == 8 && f[1] == 5 && f[4] == 0xFF);
    CHECK(mbParseWrite(f, 8, 20, 5, &exc) == MB_OK);  // echo
    uint16_t two[2] = {0x4148, 0x0000};
    n = mbBuildWriteRegs(f, 3, 0x10, two, 2);
    CHECK(n == 13 && f[6] == 4);
    CHECK(mbExpectedLen(3, 10) == 25 && mbExpectedLen(1, 16) == 7 && mbExpectedLen(6, 1) == 8);
  }
  // ---- decode / encode
  {
    MbReg r; r.type = MT_U16; r.scale = 0.1f;
    uint16_t raw[2] = {218, 0};
    CHECK(fabs(mbDecode(r, raw, false) - 21.8f) < 1e-4);
    uint16_t out[2];
    CHECK(mbEncode(r, 22.5f, 0, false, out) == 1 && out[0] == 225);
    r.type = MT_S16; raw[0] = 0xFFF6;
    CHECK(fabs(mbDecode(r, raw, false) + 1.0f) < 1e-4);
    r.type = MT_BIT; r.bit = 3; raw[0] = 0x0008;
    CHECK(mbDecode(r, raw, false) == 1.0f);
    CHECK(mbEncode(r, 0, 0x000F, false, out) == 1 && out[0] == 0x0007);
    r.type = MT_F32; r.scale = 1; raw[0] = 0x4148; raw[1] = 0x0000;   // 12.5f
    CHECK(fabs(mbDecode(r, raw, false) - 12.5f) < 1e-5);
    uint16_t sw[2] = {0x0000, 0x4148};
    CHECK(fabs(mbDecode(r, sw, true) - 12.5f) < 1e-5);
    CHECK(mbEncode(r, 12.5f, 0, true, out) == 2 && out[0] == 0 && out[1] == 0x4148);
    r.type = MT_U32; raw[0] = 1; raw[1] = 2;
    CHECK(mbDecode(r, raw, false) == 65538.0f);
    MbReg coil; coil.fc = 1;
    CHECK(mbEncode(coil, 1, 0, false, out) == 1 && out[0] == 1);
  }
  // ---- poll plan
  {
    MbTemplate t;
    auto add = [&](const char* id, uint8_t fc, uint16_t a, MbType ty) { MbReg g; g.id = id; g.fc = fc; g.addr = a; g.type = ty; t.regs.push_back(g); };
    add("onoff", 3, 0, MT_BIT); add("sp", 3, 4, MT_U16); add("temp", 3, 6, MT_U16); add("t2", 3, 5, MT_U16); add("energy", 4, 10, MT_U32); add("c1", 1, 0, MT_BIT); add("c2", 1, 1, MT_BIT);
    std::vector<MbBlock> p = mbPlan(t);
    // fc1: 0-1 ; fc3: 0 ; 4-6 ; fc4: 10-11
    CHECK(p.size() == 4);
    CHECK(p[0].fc == 1 && p[0].start == 0 && p[0].count == 2);
    CHECK(p[1].fc == 3 && p[1].start == 0 && p[1].count == 1);
    CHECK(p[2].fc == 3 && p[2].start == 4 && p[2].count == 3 && p[2].regs.size() == 3);
    CHECK(p[3].fc == 4 && p[3].start == 10 && p[3].count == 2);
    t.group = false;
    CHECK(mbPlan(t).size() == 7);
  }
  // ---- zone logic
  {
    ZoneCfg z; z.mode = ZM_BOARD; z.hyst = 0.3f;
    ZoneInput in; in.online = true; in.hasTemp = in.hasSp = true; in.sp = 22; bool fs;
    in.temp = 21.8f; CHECK(!zoneDecide(z, in, false, 0, fs));      // within hysteresis, not started
    in.temp = 21.6f; CHECK(zoneDecide(z, in, false, 0, fs));       // below -> start
    in.temp = 21.9f; CHECK(zoneDecide(z, in, true, 0, fs));        // keeps heating until setpoint
    in.temp = 22.0f; CHECK(!zoneDecide(z, in, true, 0, fs));       // reached
    in.hasOnOff = true; in.onoff = false; in.temp = 18; CHECK(!zoneDecide(z, in, false, 0, fs));
    in.online = false; z.failPct = 30;
    CHECK(zoneDecide(z, in, false, 100, fs) && fs);                // first 180 s of 600
    CHECK(!zoneDecide(z, in, false, 200, fs) && fs);
    z.failPct = 0; CHECK(!zoneDecide(z, in, true, 100, fs) && !fs);
    ZoneCfg t; t.mode = ZM_THERMOSTAT;
    ZoneInput ti; ti.online = true; ti.hasDemand = true; ti.demand = true;
    CHECK(zoneDecide(t, ti, false, 0, fs));
    ti.demand = false; CHECK(!zoneDecide(t, ti, true, 0, fs));
    ti.hasDemand = false; ti.demand = true; CHECK(!zoneDecide(t, ti, false, 0, fs));
  }
  // ---- Modbus config validation
  {
    const char* good = R"({
      "modbus":{"baud":9600,"fmt":"8N1","timeout":200},
      "templates":[{"id":"termostat","name":"Termostat","climate":true,"regs":[
        {"id":"onoff","fc":3,"addr":0,"type":"bit","bit":0,"rw":true,"role":"onoff"},
        {"id":"sp","fc":3,"addr":"0x0004","type":"u16","scale":0.1,"rw":true,"role":"setpoint","min":15,"max":35},
        {"id":"temp","fc":3,"addr":6,"type":"u16","scale":0.1,"role":"temp"}]},
        {"id":"relee16","name":"Relee","regs":[{"id":"ch1","fc":1,"addr":0,"rw":true},{"id":"ch2","fc":1,"addr":1,"rw":true}]}],
      "mbdevs":[{"id":"living","addr":2,"tpl":"termostat"},{"id":"baie","addr":5,"tpl":"termostat"},{"id":"relee","addr":20,"tpl":"relee16"}],
      "zones":[{"id":"z_living","dev":"living","mode":"board","outDev":"relee","outReg":"ch1"},
               {"id":"z_baie","dev":"baie","mode":"board","out":"R2","fail":30}],
      "heat":{"demand":"R4","pump":"R3"}})";
    Config def, c; std::string err; JsonDocument j; deserializeJson(j, good);
    bool ok = configFromJson(j.as<JsonVariantConst>(), def, c, err);
    if (!ok) printf("  unexpected: %s\n", err.c_str());
    CHECK(ok);
    CHECK(c.tpls.size() == 2 && c.tpls[0].regs[1].addr == 4 && c.mbdevs[2].tplIdx == 1);
    CHECK(c.zones[0].outDevIdx == 2 && c.zones[0].outRegIdx == 0 && c.zones[1].outLocal == parseOutput("R2"));
    CHECK(heatingOutputs(c) == ((1u << 1) | (1u << 2) | (1u << 3)));
    // round-trip
    JsonDocument o; configToJson(c, o.to<JsonObject>(), false);
    Config c2; CHECK(configFromJson(o.as<JsonVariantConst>(), def, c2, err) && c2.zones.size() == 2 && c2.tpls[0].regs[0].type == MT_BIT);
    // a lighting device on a heating output is rejected
    JsonDocument d2; deserializeJson(d2, R"({"devices":[{"id":"l","out":"R4"}]})");
    Config c3; CHECK(!configFromJson(d2.as<JsonVariantConst>(), c, c3, err));
    printf("  ok-rejected: %s\n", err.c_str());
    auto badmb = [&](const char* js) {
      JsonDocument x; deserializeJson(x, js); Config r; std::string e;
      bool k = configFromJson(x.as<JsonVariantConst>(), c, r, e);
      if (!k) printf("  ok-rejected: %s\n", e.c_str());
      return !k;
    };
    CHECK(badmb(R"({"mbdevs":[{"id":"a","addr":2,"tpl":"termostat"},{"id":"b","addr":2,"tpl":"termostat"}]})"));
    CHECK(badmb(R"({"mbdevs":[{"id":"a","addr":2,"tpl":"nu_exista"}],"zones":[]})"));
    CHECK(badmb(R"({"templates":[{"id":"t","climate":true,"regs":[{"id":"x","fc":3,"addr":1}]}]})"));
    CHECK(badmb(R"({"templates":[{"id":"t","regs":[{"id":"x","fc":4,"addr":1,"rw":true}]}]})"));
    CHECK(badmb(R"({"zones":[{"id":"z","dev":"living","mode":"board"}]})"));
    CHECK(badmb(R"({"zones":[{"id":"z","dev":"living","mode":"board","out":"R4"}]})"));
    CHECK(badmb(R"({"modbus":{"baud":1234}})"));
  }

  printf(fails ? "\n%d FAILED\n" : "\nALL TESTS PASSED\n", fails);
  return fails ? 1 : 0;
}
