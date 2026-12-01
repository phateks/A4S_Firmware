#include "hw_map.h"
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>

static bool prefix(const char* s, const char* p, const char** rest) {
  while (*p) {
    if (toupper((unsigned char)*s) != *p) return false;
    ++s; ++p;
  }
  *rest = s;
  return true;
}

static int num(const char* s) {
  if (!*s) return -1;
  for (const char* p = s; *p; ++p) if (!isdigit((unsigned char)*p)) return -1;
  return atoi(s);
}

uint8_t parseInput(const char* s) {
  if (!s) return IN_NONE;
  const char* r;
  int n;
  if (prefix(s, "DI", &r) && (n = num(r)) >= 1 && n <= N_DI) return n - 1;
  if (prefix(s, "X", &r) && (n = num(r)) >= 1 && n <= N_X) return N_DI + n - 1;
  return IN_NONE;
}

uint8_t parseOutput(const char* s) {
  if (!s) return OUT_NONE;
  const char* r;
  int n;
  if (prefix(s, "AO", &r) && (n = num(r)) >= 1 && n <= N_AO) return N_R + n - 1;
  if (prefix(s, "PW", &r) && (n = num(r)) >= 1 && n <= N_PW) return N_R + N_AO + n - 1;
  if (prefix(s, "R", &r) && (n = num(r)) >= 1 && n <= N_R) return n - 1;
  return OUT_NONE;
}

const char* inputName(uint8_t lin, char* buf, size_t n) {
  if (lin < N_DI) snprintf(buf, n, "DI%u", lin + 1);
  else if (lin < N_IN) snprintf(buf, n, "X%u", lin - N_DI + 1);
  else snprintf(buf, n, "?");
  return buf;
}

const char* outputName(uint8_t lin, char* buf, size_t n) {
  if (lin < N_R) snprintf(buf, n, "R%u", lin + 1);
  else if (lin < N_R + N_AO) snprintf(buf, n, "AO%u", lin - N_R + 1);
  else if (lin < N_OUT) snprintf(buf, n, "PW%u", lin - N_R - N_AO + 1);
  else snprintf(buf, n, "?");
  return buf;
}
