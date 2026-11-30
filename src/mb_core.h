// Modbus RTU core: frames, CRC, value decoding, poll planning and zone logic.
// No Arduino dependencies -> unit-tested on a PC (test/host).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>
#include "hw_map.h"

// ------------------------------------------------------------------ config types
enum MbType : uint8_t { MT_U16 = 0, MT_S16, MT_U32, MT_S32, MT_F32, MT_BIT };

// What a register means inside its device
enum MbRole : uint8_t {
  MR_ENTITY = 0,   // exposed to HA as its own entity (sensor/number/switch/binary_sensor)
  MR_HIDDEN,       // read, shown in the UI, not sent to HA
  MR_ONOFF,        // thermostat on/off (climate mode heat/off)
  MR_SETPOINT,     // thermostat target temperature
  MR_TEMP,         // room temperature
  MR_HUMIDITY,     // room humidity (climate attribute)
  MR_DEMAND,       // "heating requested" / internal relay state
  MR_COUNT
};

struct MbReg {
  std::string id, name, unit, cls;  // cls = HA device_class (optional)
  uint8_t fc = 3;                   // 1 coil, 2 discrete input, 3 holding, 4 input register
  uint16_t addr = 0;
  MbType type = MT_U16;
  uint8_t bit = 0;                  // MT_BIT on fc 3/4: bit number 0..15
  float scale = 1.0f, offset = 0.0f;  // value = raw * scale + offset
  bool rw = false;
  MbRole role = MR_ENTITY;
  float min = 0, max = 100;         // for writable numbers / setpoint limits
};

struct MbTemplate {
  std::string id, name;
  bool climate = false;             // build a HA climate entity from the role registers
  bool wordSwap = false;            // 32-bit values: CDAB instead of ABCD
  bool group = true;                // read neighbouring registers in one request
  bool fc16 = false;                // write single registers with FC16 instead of FC06
  uint16_t pollMs = 1000;
  std::vector<MbReg> regs;
  int roleIndex(MbRole r) const {
    for (size_t i = 0; i < regs.size(); ++i)
      if (regs[i].role == r) return (int)i;
    return -1;
  }
};

struct MbDevice {
  std::string id, name, tpl;
  uint8_t addr = 1;
  int tplIdx = -1;  // resolved index into templates
};

enum ZoneMode : uint8_t { ZM_THERMOSTAT = 0, ZM_BOARD = 1 };

struct ZoneCfg {
  std::string id, name;
  std::string dev;          // thermostat device id
  int devIdx = -1;
  ZoneMode mode = ZM_THERMOSTAT;
  // Output (board mode only): a local A4S output, or a writable register on a Modbus device
  uint8_t outLocal = OUT_NONE;
  std::string outDev, outReg;
  int outDevIdx = -1, outRegIdx = -1;
  float hyst = 0.3f;
  uint8_t failPct = 0;      // thermostat unreachable: heat this % of each 10 min (0 = off)
};

struct HeatCfg {
  uint8_t demandOut = OUT_NONE;  // local relay closed while any zone heats (boiler TA contact)
  uint8_t pumpOut = OUT_NONE;    // local relay for the circulation pump
  uint16_t pumpDelayS = 60;      // pump keeps running after the last zone stops
};

struct MbBusCfg {
  uint32_t baud = 9600;
  std::string fmt = "8N1";       // 8N1, 8E1, 8O1, 8N2
  uint16_t timeoutMs = 200;
};

// ------------------------------------------------------------------ frames
uint16_t mbCrc(const uint8_t* d, size_t n);
// Build a request, CRC included. Returns length.
size_t mbBuildRead(uint8_t* out, uint8_t addr, uint8_t fc, uint16_t start, uint16_t count);
size_t mbBuildWriteCoil(uint8_t* out, uint8_t addr, uint16_t reg, bool on);           // FC05
size_t mbBuildWriteReg(uint8_t* out, uint8_t addr, uint16_t reg, uint16_t value);     // FC06
size_t mbBuildWriteRegs(uint8_t* out, uint8_t addr, uint16_t reg, const uint16_t* v, uint8_t n);  // FC16
// Expected response length for a normal (non-exception) answer
size_t mbExpectedLen(uint8_t fc, uint16_t count);

enum MbResult : int8_t { MB_OK = 0, MB_TIMEOUT = -1, MB_CRC = -2, MB_BADFRAME = -3, MB_EXCEPTION = -4 };
// Validate a response to a read. On success fills regs (fc3/4) or bits (fc1/2, one per uint16).
// On MB_EXCEPTION, *exc gets the exception code.
MbResult mbParseRead(const uint8_t* r, size_t n, uint8_t addr, uint8_t fc, uint16_t count, uint16_t* out, uint8_t* exc);
MbResult mbParseWrite(const uint8_t* r, size_t n, uint8_t addr, uint8_t fc, uint8_t* exc);
const char* mbExceptionText(uint8_t code);

// ------------------------------------------------------------------ values
uint8_t mbRegWidth(const MbReg& r);  // registers (fc3/4) or bits (fc1/2) occupied
// raw points to the first register (or bit) of this value
float mbDecode(const MbReg& r, const uint16_t* raw, bool wordSwap);
// Encode a value for writing. cur = current raw register (needed for MT_BIT read-modify-write).
// Returns number of registers in out (1 or 2).
int mbEncode(const MbReg& r, float value, uint16_t cur, bool wordSwap, uint16_t* out);

// Poll plan: blocks of contiguous registers read in one request
struct MbBlock {
  uint8_t fc;
  uint16_t start, count;
  std::vector<int> regs;  // register indexes in this block
};
std::vector<MbBlock> mbPlan(const MbTemplate& t);

// ------------------------------------------------------------------ zone logic
struct ZoneInput {
  bool online = false;
  bool hasTemp = false, hasSp = false, hasOnOff = false, hasDemand = false;
  float temp = 0, sp = 0;
  bool onoff = true, demand = false;
};
// Returns true if the zone should heat now. failsafe is set when the fallback cycle is used.
bool zoneDecide(const ZoneCfg& z, const ZoneInput& in, bool wasHeating, uint32_t nowS, bool& failsafe);

const char* mbRoleName(MbRole r);
MbRole mbRoleFromName(const char* s);
const char* mbTypeName(MbType t);
bool mbTypeFromName(const char* s, MbType& t);
