#include "hal.h"
#include <Arduino.h>
#include <Wire.h>

// ---------------------------------------------------------------------------
// Fixed pin / address map
//   I2C: SDA GPIO4, SCL GPIO16
//   PCF8574 0x22: DI1..DI8 (P0..P7), active low
//   PCF8574 0x24: relays R1..R4 on P0..P3 (active low), DI9..DI12 on P4..P7
//   PCA9685 0x40: ch0..7 = AO1..AO8 (0-10V), ch8..15 = PW1..PW8
//   MCP23017 0x20,0x21,0x23,0x25,0x26 (IOExtender): 14 inputs each, active low,
//     order per chip: GPB6..GPB0 (pins 14..8), then GPA0..GPA6 (pins 0..6).
//     GPA7/GPB7 are not used (they cannot be inputs on recent MCP23017 revisions).
//   Analog in: AI1 GPIO36, AI2 GPIO39, AI3 GPIO34, AI4 GPIO35
// ---------------------------------------------------------------------------

namespace hal {

static const uint8_t SDA_PIN = 4, SCL_PIN = 16;
static const uint8_t PCF_IN = 0x22, PCF_OUT = 0x24, PCA = 0x40;
static const uint8_t MCP_ADDR[5] = {0x20, 0x21, 0x23, 0x25, 0x26};
static const uint8_t MCP_PIN_ORDER[14] = {14, 13, 12, 11, 10, 9, 8, 0, 1, 2, 3, 4, 5, 6};
static const uint8_t AI_PIN[N_AI] = {36, 39, 34, 35};

enum { C_PCF_IN, C_PCF_OUT, C_PCA, C_MCP1, C_MCP5 = C_MCP1 + 4, C_COUNT };
static Chip chips[C_COUNT] = {
    {"PCF8574 intrări DI1-8", PCF_IN, false},
    {"PCF8574 relee + DI9-12", PCF_OUT, false},
    {"PCA9685 AO/PWM", PCA, false},
    {"MCP23017 X1-14", 0x20, false},
    {"MCP23017 X15-28", 0x21, false},
    {"MCP23017 X29-42", 0x23, false},
    {"MCP23017 X43-56", 0x25, false},
    {"MCP23017 X57-70", 0x26, false},
};

static bool raw_[N_IN];
static bool deb_[N_IN];
static uint8_t cnt_[N_IN];
static const uint8_t DEBOUNCE = 3;  // samples (x 10 ms)

static uint8_t relayBits_ = 0;      // bit i = relay i ON
static bool relayDirty_ = true;
static uint16_t pwm_[16];
static uint16_t pwmWritten_[16];
static bool pcaInit_ = false;
static uint16_t pcaFreq_ = 1000;
static uint32_t lastRetry_ = 0;

// ---------------------------------------------------------------- I2C utils
static bool wr8(uint8_t addr, uint8_t reg, uint8_t v) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}

static bool rd(uint8_t addr, uint8_t reg, uint8_t* buf, uint8_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, n) != n) return false;
  for (uint8_t i = 0; i < n; ++i) buf[i] = Wire.read();
  return true;
}

static bool pcfWrite(uint8_t addr, uint8_t v) {
  Wire.beginTransmission(addr);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}

static bool pcfRead(uint8_t addr, uint8_t* v) {
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return false;
  *v = Wire.read();
  return true;
}

// ---------------------------------------------------------------- PCA9685
static bool pcaSetup() {
  float pre = 25000000.0f / (4096.0f * pcaFreq_) - 1.0f;
  uint8_t prescale = (uint8_t)constrain((int)(pre + 0.5f), 3, 255);
  if (!wr8(PCA, 0x00, 0x10)) return false;  // MODE1: sleep
  wr8(PCA, 0xFE, prescale);
  wr8(PCA, 0x00, 0x20);                     // MODE1: auto-increment, wake
  delay(1);
  wr8(PCA, 0x00, 0xA0);                     // restart + AI
  wr8(PCA, 0x01, 0x04);                     // MODE2: totem pole outputs
  for (int i = 0; i < 16; ++i) pwmWritten_[i] = 0xFFFF;  // force rewrite
  return true;
}

static bool pcaWrite(uint8_t ch, uint16_t v) {
  uint8_t onL = 0, onH = 0, offL = 0, offH = 0;
  if (v == 0) offH = 0x10;                   // full OFF
  else if (v >= 4095) onH = 0x10;            // full ON
  else { offL = v & 0xFF; offH = (v >> 8) & 0x0F; }
  Wire.beginTransmission(PCA);
  Wire.write(0x06 + 4 * ch);
  Wire.write(onL);
  Wire.write(onH);
  Wire.write(offL);
  Wire.write(offH);
  return Wire.endTransmission() == 0;
}

// ---------------------------------------------------------------- init
static void initChip(int i) {
  Chip& c = chips[i];
  bool ok = false;
  if (i == C_PCF_IN) ok = pcfWrite(c.addr, 0xFF);
  else if (i == C_PCF_OUT) { ok = pcfWrite(c.addr, 0xF0 | (~relayBits_ & 0x0F)); relayDirty_ = false; }
  else if (i == C_PCA) ok = pcaSetup();
  else {
    // MCP23017: all inputs, pull-ups on the 14 used pins (harmless with external pull-ups)
    ok = wr8(c.addr, 0x00, 0xFF) && wr8(c.addr, 0x01, 0xFF) &&  // IODIRA/B
         wr8(c.addr, 0x0C, 0x7F) && wr8(c.addr, 0x0D, 0x7F);    // GPPUA/B
  }
  c.online = ok;
  if (i == C_PCA) pcaInit_ = ok;
}

void begin(uint16_t pcaFreq) {
  pcaFreq_ = pcaFreq;
  Wire.begin(SDA_PIN, SCL_PIN, 400000);
  Wire.setTimeOut(20);
  for (int i = 0; i < C_COUNT; ++i) initChip(i);
  for (int i = 0; i < N_AI; ++i) pinMode(AI_PIN[i], INPUT);
  analogReadResolution(12);
  // Prime the debouncer with the real state, so latching wall switches that are
  // already ON at power-up don't generate a fake edge.
  poll(millis());
  for (int i = 0; i < N_IN; ++i) { deb_[i] = raw_[i]; cnt_[i] = 0; }
}

void setPcaFrequency(uint16_t hz) {
  if (hz == pcaFreq_) return;
  pcaFreq_ = hz;
  if (chips[C_PCA].online) chips[C_PCA].online = pcaInit_ = pcaSetup();
}

// ---------------------------------------------------------------- inputs
static void setRaw(uint8_t lin, bool v) { raw_[lin] = v; }

void poll(uint32_t now) {
  // retry offline chips every 5 s
  if (now - lastRetry_ > 5000) {
    lastRetry_ = now;
    for (int i = 0; i < C_COUNT; ++i)
      if (!chips[i].online) initChip(i);
  }

  uint8_t v;
  if (chips[C_PCF_IN].online) {
    if (pcfRead(PCF_IN, &v)) {
      for (int b = 0; b < 8; ++b) setRaw(b, !(v & (1 << b)));
    } else chips[C_PCF_IN].online = false;
  }
  if (chips[C_PCF_OUT].online) {
    if (pcfRead(PCF_OUT, &v)) {
      for (int b = 0; b < 4; ++b) setRaw(8 + b, !(v & (1 << (4 + b))));
    } else chips[C_PCF_OUT].online = false;
  }
  for (int m = 0; m < 5; ++m) {
    Chip& c = chips[C_MCP1 + m];
    if (!c.online) continue;
    uint8_t ab[2];
    if (!rd(c.addr, 0x12, ab, 2)) { c.online = false; continue; }  // GPIOA, GPIOB
    uint16_t pins = ab[0] | (ab[1] << 8);
    for (int k = 0; k < 14; ++k) setRaw(N_DI + m * 14 + k, !(pins & (1 << MCP_PIN_ORDER[k])));
  }
  // offline chip -> inputs read as inactive
  if (!chips[C_PCF_IN].online) for (int b = 0; b < 8; ++b) raw_[b] = false;
  if (!chips[C_PCF_OUT].online) for (int b = 0; b < 4; ++b) raw_[8 + b] = false;
  for (int m = 0; m < 5; ++m)
    if (!chips[C_MCP1 + m].online)
      for (int k = 0; k < 14; ++k) raw_[N_DI + m * 14 + k] = false;

  // debounce: state changes after DEBOUNCE equal consecutive samples
  for (int i = 0; i < N_IN; ++i) {
    if (raw_[i] == deb_[i]) cnt_[i] = 0;
    else if (++cnt_[i] >= DEBOUNCE) { deb_[i] = raw_[i]; cnt_[i] = 0; }
  }
}

const bool* inputs() { return deb_; }

// ---------------------------------------------------------------- outputs
void setOutput(uint8_t out, float duty) {
  if (duty < 0) duty = 0;
  if (duty > 1) duty = 1;
  ChKind k = outputKind(out);
  if (k == CK_R) {
    uint8_t bit = 1 << out;
    uint8_t nb = duty >= 0.5f ? (relayBits_ | bit) : (relayBits_ & ~bit);
    if (nb != relayBits_) { relayBits_ = nb; relayDirty_ = true; }
  } else if (k == CK_AO || k == CK_PW) {
    pwm_[out - N_R] = (uint16_t)(duty * 4095.0f + 0.5f);
  }
}

void flush() {
  if (relayDirty_ && chips[C_PCF_OUT].online) {
    if (pcfWrite(PCF_OUT, 0xF0 | (~relayBits_ & 0x0F))) relayDirty_ = false;
    else chips[C_PCF_OUT].online = false;
  }
  if (pcaInit_ && chips[C_PCA].online) {
    for (int ch = 0; ch < 16; ++ch) {
      if (pwm_[ch] == pwmWritten_[ch]) continue;
      if (pcaWrite(ch, pwm_[ch])) pwmWritten_[ch] = pwm_[ch];
      else { chips[C_PCA].online = pcaInit_ = false; break; }
    }
  }
}

uint16_t analogRaw(uint8_t i) { return i < N_AI ? analogRead(AI_PIN[i]) : 0; }
int chipCount() { return C_COUNT; }
const Chip& chip(int i) { return chips[i]; }

}  // namespace hal
