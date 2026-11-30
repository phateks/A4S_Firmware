#include "mb_core.h"
#include <string.h>
#include <math.h>
#include <algorithm>

// ------------------------------------------------------------------ CRC / frames
uint16_t mbCrc(const uint8_t* d, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; ++i) {
    crc ^= d[i];
    for (int b = 0; b < 8; ++b) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

static size_t finish(uint8_t* out, size_t n) {
  uint16_t c = mbCrc(out, n);
  out[n] = c & 0xFF;
  out[n + 1] = c >> 8;
  return n + 2;
}

size_t mbBuildRead(uint8_t* o, uint8_t addr, uint8_t fc, uint16_t start, uint16_t count) {
  o[0] = addr; o[1] = fc;
  o[2] = start >> 8; o[3] = start & 0xFF;
  o[4] = count >> 8; o[5] = count & 0xFF;
  return finish(o, 6);
}

size_t mbBuildWriteCoil(uint8_t* o, uint8_t addr, uint16_t reg, bool on) {
  o[0] = addr; o[1] = 5;
  o[2] = reg >> 8; o[3] = reg & 0xFF;
  o[4] = on ? 0xFF : 0x00; o[5] = 0;
  return finish(o, 6);
}

size_t mbBuildWriteReg(uint8_t* o, uint8_t addr, uint16_t reg, uint16_t v) {
  o[0] = addr; o[1] = 6;
  o[2] = reg >> 8; o[3] = reg & 0xFF;
  o[4] = v >> 8; o[5] = v & 0xFF;
  return finish(o, 6);
}

size_t mbBuildWriteRegs(uint8_t* o, uint8_t addr, uint16_t reg, const uint16_t* v, uint8_t n) {
  o[0] = addr; o[1] = 16;
  o[2] = reg >> 8; o[3] = reg & 0xFF;
  o[4] = 0; o[5] = n;
  o[6] = n * 2;
  for (uint8_t i = 0; i < n; ++i) { o[7 + 2 * i] = v[i] >> 8; o[8 + 2 * i] = v[i] & 0xFF; }
  return finish(o, 7 + 2 * n);
}

size_t mbExpectedLen(uint8_t fc, uint16_t count) {
  switch (fc) {
    case 1: case 2: return 5 + (count + 7) / 8;
    case 3: case 4: return 5 + 2 * count;
    default: return 8;  // 5, 6, 16 echo
  }
}

static bool crcOk(const uint8_t* r, size_t len) {
  if (len < 4) return false;
  uint16_t c = mbCrc(r, len - 2);
  return r[len - 2] == (c & 0xFF) && r[len - 1] == (c >> 8);
}

static bool isException(const uint8_t* r, size_t n, uint8_t addr, uint8_t fc, uint8_t* exc, MbResult& res) {
  if (n >= 5 && r[0] == addr && r[1] == (fc | 0x80)) {
    if (!crcOk(r, 5)) { res = MB_CRC; return true; }
    if (exc) *exc = r[2];
    res = MB_EXCEPTION;
    return true;
  }
  return false;
}

MbResult mbParseRead(const uint8_t* r, size_t n, uint8_t addr, uint8_t fc, uint16_t count, uint16_t* out,
                     uint8_t* exc) {
  if (n == 0) return MB_TIMEOUT;
  MbResult res;
  if (isException(r, n, addr, fc, exc, res)) return res;
  if (n < 5 || r[0] != addr || r[1] != fc) return MB_BADFRAME;
  size_t bc = r[2];
  size_t want = (fc == 1 || fc == 2) ? (count + 7) / 8 : 2u * count;
  if (bc != want || n < 5 + bc) return MB_BADFRAME;
  if (!crcOk(r, 5 + bc)) return MB_CRC;
  if (fc == 1 || fc == 2) {
    for (uint16_t i = 0; i < count; ++i) out[i] = (r[3 + i / 8] >> (i % 8)) & 1;
  } else {
    for (uint16_t i = 0; i < count; ++i) out[i] = (uint16_t)(r[3 + 2 * i] << 8) | r[4 + 2 * i];
  }
  return MB_OK;
}

MbResult mbParseWrite(const uint8_t* r, size_t n, uint8_t addr, uint8_t fc, uint8_t* exc) {
  if (n == 0) return MB_TIMEOUT;
  MbResult res;
  if (isException(r, n, addr, fc, exc, res)) return res;
  if (n < 8 || r[0] != addr || r[1] != fc) return MB_BADFRAME;
  return crcOk(r, 8) ? MB_OK : MB_CRC;
}

const char* mbExceptionText(uint8_t c) {
  switch (c) {
    case 1: return "funcție nesuportată";
    case 2: return "adresă de registru inexistentă";
    case 3: return "valoare invalidă";
    case 4: return "eroare în dispozitiv";
    case 6: return "dispozitiv ocupat";
    default: return "excepție necunoscută";
  }
}

// ------------------------------------------------------------------ values
uint8_t mbRegWidth(const MbReg& r) {
  if (r.fc == 1 || r.fc == 2) return 1;
  return (r.type == MT_U32 || r.type == MT_S32 || r.type == MT_F32) ? 2 : 1;
}

float mbDecode(const MbReg& r, const uint16_t* raw, bool ws) {
  if (r.fc == 1 || r.fc == 2) return raw[0] ? 1.0f : 0.0f;
  if (r.type == MT_BIT) return (raw[0] >> (r.bit & 15)) & 1 ? 1.0f : 0.0f;
  double v;
  uint32_t u32 = ws ? ((uint32_t)raw[1] << 16 | raw[0]) : ((uint32_t)raw[0] << 16 | raw[1]);
  switch (r.type) {
    case MT_U16: v = raw[0]; break;
    case MT_S16: v = (int16_t)raw[0]; break;
    case MT_U32: v = u32; break;
    case MT_S32: v = (int32_t)u32; break;
    case MT_F32: { float f; memcpy(&f, &u32, 4); v = f; break; }
    default: v = raw[0];
  }
  return (float)(v * r.scale + r.offset);
}

int mbEncode(const MbReg& r, float value, uint16_t cur, bool ws, uint16_t* out) {
  if (r.fc == 1) { out[0] = value >= 0.5f ? 1 : 0; return 1; }
  if (r.type == MT_BIT) {
    uint16_t m = 1u << (r.bit & 15);
    out[0] = value >= 0.5f ? (cur | m) : (cur & ~m);
    return 1;
  }
  double raw = r.scale != 0 ? (value - r.offset) / r.scale : value;
  uint32_t u32;
  switch (r.type) {
    case MT_U16: out[0] = (uint16_t)std::max(0.0, std::min(65535.0, round(raw))); return 1;
    case MT_S16: out[0] = (uint16_t)(int16_t)std::max(-32768.0, std::min(32767.0, round(raw))); return 1;
    case MT_U32: u32 = (uint32_t)std::max(0.0, round(raw)); break;
    case MT_S32: u32 = (uint32_t)(int32_t)round(raw); break;
    case MT_F32: { float f = (float)raw; memcpy(&u32, &f, 4); break; }
    default: out[0] = (uint16_t)round(raw); return 1;
  }
  if (ws) { out[0] = u32 & 0xFFFF; out[1] = u32 >> 16; }
  else { out[0] = u32 >> 16; out[1] = u32 & 0xFFFF; }
  return 2;
}

std::vector<MbBlock> mbPlan(const MbTemplate& t) {
  std::vector<MbBlock> out;
  const uint16_t MAXREG = 32, MAXBIT = 64;
  for (uint8_t fc = 1; fc <= 4; ++fc) {
    std::vector<int> idx;
    for (size_t i = 0; i < t.regs.size(); ++i)
      if (t.regs[i].fc == fc) idx.push_back((int)i);
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return t.regs[a].addr < t.regs[b].addr; });
    for (int i : idx) {
      const MbReg& r = t.regs[i];
      uint32_t end = (uint32_t)r.addr + mbRegWidth(r);
      if (t.group && !out.empty() && out.back().fc == fc) {
        MbBlock& b = out.back();
        uint32_t bend = (uint32_t)b.start + b.count;
        uint32_t lim = (fc <= 2) ? MAXBIT : MAXREG;
        if (r.addr <= bend && end - b.start <= lim) {  // contiguous or overlapping only
          if (end > bend) b.count = (uint16_t)(end - b.start);
          b.regs.push_back(i);
          continue;
        }
      }
      MbBlock b;
      b.fc = fc;
      b.start = r.addr;
      b.count = (uint16_t)(end - r.addr);
      b.regs.push_back(i);
      out.push_back(b);
    }
  }
  return out;
}

// ------------------------------------------------------------------ zones
bool zoneDecide(const ZoneCfg& z, const ZoneInput& in, bool was, uint32_t nowS, bool& failsafe) {
  failsafe = false;
  bool usable = in.online && (z.mode == ZM_THERMOSTAT ? in.hasDemand : (in.hasTemp && in.hasSp));
  if (!usable) {
    if (!in.online && z.failPct > 0) {
      failsafe = true;
      return (nowS % 600) < (uint32_t)z.failPct * 6;
    }
    return false;
  }
  if (in.hasOnOff && !in.onoff) return false;
  if (z.mode == ZM_THERMOSTAT) return in.demand;
  // board mode: hysteresis below the setpoint, stop when the setpoint is reached
  if (was) return in.temp < in.sp;
  return in.temp <= in.sp - z.hyst;
}

// ------------------------------------------------------------------ names
static const char* ROLE_NAMES[MR_COUNT] = {"entity", "hidden", "onoff", "setpoint", "temp", "humidity", "demand"};
const char* mbRoleName(MbRole r) { return r < MR_COUNT ? ROLE_NAMES[r] : "entity"; }
MbRole mbRoleFromName(const char* s) {
  if (s)
    for (int i = 0; i < MR_COUNT; ++i)
      if (!strcmp(s, ROLE_NAMES[i])) return (MbRole)i;
  return MR_COUNT;
}
static const char* TYPE_NAMES[] = {"u16", "s16", "u32", "s32", "f32", "bit"};
const char* mbTypeName(MbType t) { return t <= MT_BIT ? TYPE_NAMES[t] : "u16"; }
bool mbTypeFromName(const char* s, MbType& t) {
  if (s)
    for (int i = 0; i <= MT_BIT; ++i)
      if (!strcmp(s, TYPE_NAMES[i])) { t = (MbType)i; return true; }
  return false;
}
