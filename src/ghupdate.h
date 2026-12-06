// Firmware update straight from the GitHub releases of the project (ported from LedController_V2).
// check(): asks the GitHub API for the latest release (fw-v* tag) and finds the OTA .bin.
// install(): downloads that .bin over HTTPS, writes it with Update, checks its SHA-256
// against the digest GitHub publishes for the asset, then the board restarts.
// Both run in their own task; lights, inputs and Modbus keep working meanwhile.
// Private repository: set a read-only GitHub token in System (sys.ghToken).
#pragma once
#include <ArduinoJson.h>

#define GH_REPO "phateks/A4S_Firmware"
#define GH_ASSET_PREFIX "house_master-"

namespace gh {

enum State : uint8_t { IDLE, CHECKING, AVAILABLE, UP_TO_DATE, DOWNLOADING, DONE, FAILED };

bool check();                 // false if busy
bool install(bool force);     // force = reinstall / downgrade the latest release
void status(JsonObject o);    // for the web UI
bool busy();

// cmpVersion("1.4.1", "1.5.0-local") < 0 ; a "-suffix" build is older than the plain release.
int cmpVersion(const char* a, const char* b);

}  // namespace gh
