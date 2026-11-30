#pragma once
#include <Arduino.h>

namespace mqtt {

void begin();
void loop(uint32_t now);         // connect / reconnect, publish discovery after config changes
bool connected();
const char* stateText();         // human readable connection state
void publishDevice(int dev);     // state of one device
void publishSensors(bool force); // changed input sensors
void publishMbDevice(int dev);   // Modbus device values + availability
void publishZones();             // heating zones, boiler demand, pump

}  // namespace mqtt
