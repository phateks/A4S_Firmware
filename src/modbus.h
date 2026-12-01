// Modbus RTU master on the A4S RS485 port (UART2: TX GPIO32, RX GPIO33).
// Runs in its own task: polls configured devices, runs the heating zones,
// executes manual jobs from the web UI (scan / read / write).
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

namespace mb {

void begin();
// Manual jobs (one at a time). Return false if another job is running.
bool startScan(uint8_t from, uint8_t to, uint32_t baud, const char* fmt, uint16_t timeoutMs);
bool startRead(uint8_t addr, uint8_t fc, uint16_t start, uint16_t count);
bool startWrite(uint8_t addr, uint8_t fc, uint16_t reg, const uint16_t* values, uint8_t n);
void jobJson(JsonObject o);

// Write a value to a register of a configured device (from HA or the UI)
void requestWrite(int dev, int reg, float value);
// Live state for the web UI
void stateJson(JsonObject o);
// For MQTT: device values as {regId: value}, availability, climate action
bool deviceJson(int dev, JsonObject o, bool& online);
bool zoneHeating(int zone, bool& failsafe);
bool heatDemand();
// Bits of devices / zones changed since the last call
uint64_t takeDirtyDevs();
bool takeDirtyZones();

}  // namespace mb
