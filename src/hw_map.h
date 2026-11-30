// Fixed hardware map of KC868-A4S + IOExtender.
// This file describes what physically exists. The user configuration can only
// reference these channels; it can never add or change them.
#pragma once
#include <stdint.h>
#include <stddef.h>

enum ChKind : uint8_t {
  CK_DI = 0,   // A4S digital input DI1..DI12 (optocoupled)
  CK_X,        // IOExtender input X1..X70 (5x MCP23017, 14 each)
  CK_R,        // A4S relay R1..R4
  CK_AO,       // A4S analog output 0-10V AO1..AO8 (PCA9685 ch 0..7)
  CK_PW,       // A4S PWM output PW1..PW8 (PCA9685 ch 8..15)
  CK_AI,       // A4S analog input AI1..AI4 (ESP32 ADC)
  CK_NONE
};

constexpr uint8_t N_DI = 12, N_X = 70, N_R = 4, N_AO = 8, N_PW = 8, N_AI = 4;

// Linear digital input index: DI1..DI12 -> 0..11, X1..X70 -> 12..81
constexpr uint8_t N_IN = N_DI + N_X;
// Linear output index: R1..R4 -> 0..3, AO1..AO8 -> 4..11, PW1..PW8 -> 12..19
constexpr uint8_t N_OUT = N_R + N_AO + N_PW;
constexpr uint8_t OUT_NONE = 0xFF;
constexpr uint8_t IN_NONE = 0xFF;

// Parse "DI3", "X42", "R1", "AO8", "PW2" (case-insensitive).
// Returns linear index or IN_NONE / OUT_NONE.
uint8_t parseInput(const char* s);
uint8_t parseOutput(const char* s);
// Write the channel name into buf ("X42"). Returns buf.
const char* inputName(uint8_t lin, char* buf, size_t n);
const char* outputName(uint8_t lin, char* buf, size_t n);

inline ChKind outputKind(uint8_t lin) {
  if (lin < N_R) return CK_R;
  if (lin < N_R + N_AO) return CK_AO;
  if (lin < N_OUT) return CK_PW;
  return CK_NONE;
}
inline bool outputDimmable(uint8_t lin) {
  ChKind k = outputKind(lin);
  return k == CK_AO || k == CK_PW;
}
