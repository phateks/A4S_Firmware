#include "ghupdate.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Update.h>
#include <mbedtls/sha256.h>
#include <memory>
#include <string>
#include "app.h"
#include "net.h"

// Mozilla root CA bundle that ESP-IDF already links in (CONFIG_MBEDTLS_CERTIFICATE_BUNDLE)
extern const uint8_t crt_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t crt_bundle_end[] asm("_binary_x509_crt_bundle_end");

namespace gh {

static SemaphoreHandle_t mx_ = nullptr;
static volatile State st_ = IDLE;
static std::string latest_, tag_, date_, url_, apiUrl_, sha_, notes_, err_;
static uint32_t size_ = 0;
static volatile uint32_t done_ = 0;

struct G {
  G() { xSemaphoreTake(mx_, portMAX_DELAY); }
  ~G() { xSemaphoreGive(mx_); }
};

static void init() {
  if (!mx_) mx_ = xSemaphoreCreateMutex();
}

static void fail(const std::string& e) {
  Serial.printf("[gh] %s\n", e.c_str());
  G g;
  err_ = e;
  st_ = FAILED;
}

static std::string token() {
  app::Lock l;
  return app::cfg.sys.ghToken;
}

// ------------------------------------------------------------------ versions
static void parse(const char* s, int v[3], bool& suffix) {
  v[0] = v[1] = v[2] = 0;
  suffix = false;
  while (*s && !isdigit((unsigned char)*s)) s++;  // "fw-v1.2.3" -> "1.2.3"
  for (int i = 0; i < 3 && *s; i++) {
    v[i] = atoi(s);
    while (isdigit((unsigned char)*s)) s++;
    if (*s == '.') s++;
    else break;
  }
  suffix = *s == '-' || *s == '+';
}

int cmpVersion(const char* a, const char* b) {
  int va[3], vb[3];
  bool sa, sb;
  parse(a, va, sa);
  parse(b, vb, sb);
  for (int i = 0; i < 3; i++)
    if (va[i] != vb[i]) return va[i] < vb[i] ? -1 : 1;
  if (sa != sb) return sa ? -1 : 1;  // 1.5.0-local < 1.5.0
  return 0;
}

static std::string verOf(const std::string& tag) {
  size_t p = 0;
  while (p < tag.size() && !isdigit((unsigned char)tag[p])) p++;
  return tag.substr(p);
}

static std::string httpErr(HTTPClient& http, int code) {
  return code < 0 ? std::string(http.errorToString(code).c_str()) : "HTTP " + std::to_string(code);
}

// ------------------------------------------------------------------ check
static void doCheck() {
  std::string tok = token();
  NetworkClientSecure cli;
  cli.setCACertBundle(crt_bundle_start, crt_bundle_end - crt_bundle_start);
  cli.setTimeout(15);
  HTTPClient http;
  http.setTimeout(15000);
  bool ok = http.begin(cli, "https://api.github.com/repos/" GH_REPO "/releases/latest");
  if (ok) {
    http.addHeader("Accept", "application/vnd.github+json");
    if (!tok.empty()) http.addHeader("Authorization", ("Bearer " + tok).c_str());
    http.setUserAgent("HouseMaster/" FW_VERSION);
  }
  int code = ok ? http.GET() : -1;
  if (code != 200) {
    std::string e;
    if (code == 404)
      e = tok.empty() ? "Niciun release găsit. Dacă repo-ul e privat, pune un token GitHub în Sistem → General."
                      : "Niciun release publicat (sau tokenul nu are acces la repo)";
    else if (code == 401 || code == 403)
      e = "GitHub refuză accesul (" + httpErr(http, code) + "): verifică tokenul";
    else
      e = "GitHub nu răspunde: " + httpErr(http, code);
    fail(e);
    http.end();
    return;
  }

  JsonDocument filter;
  filter["tag_name"] = true;
  filter["published_at"] = true;
  filter["body"] = true;
  JsonObject fa = filter["assets"].add<JsonObject>();
  fa["name"] = true;
  fa["size"] = true;
  fa["digest"] = true;
  fa["url"] = true;
  fa["browser_download_url"] = true;
  // Read the whole answer first: getString() handles chunked encoding and slow links;
  // parsing straight from the TLS stream stopped early on a weak signal.
  int len = http.getSize();
  if (len > 65536) {
    fail("Răspuns GitHub prea mare");
    http.end();
    return;
  }
  String body = http.getString();
  http.end();
  JsonDocument doc;
  DeserializationError de = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (de) {
    fail(std::string("Răspuns GitHub invalid: ") + de.c_str() + " (" + std::to_string(body.length()) + "/" +
         std::to_string(len) + " B)");
    return;
  }

  std::string tag = doc["tag_name"] | "";
  std::string ver = verOf(tag);
  std::string want = GH_ASSET_PREFIX + ver + ".bin";
  std::string url, api, sha;
  uint32_t size = 0;
  for (JsonObject a : doc["assets"].as<JsonArray>()) {
    std::string n = a["name"] | "";
    bool exact = n == want;
    bool ota = n.size() > 4 && n.compare(n.size() - 4, 4, ".bin") == 0 && n.find("factory") == std::string::npos;
    if (exact || (url.empty() && ota)) {
      url = a["browser_download_url"] | "";
      api = a["url"] | "";
      size = a["size"] | 0;
      std::string d = a["digest"] | "";
      sha = d.rfind("sha256:", 0) == 0 ? d.substr(7) : "";
      if (exact) break;
    }
  }
  if (tag.empty() || url.empty()) {
    fail("Release-ul nu are fișierul de actualizare (.bin)");
    return;
  }

  std::string notes = doc["body"] | "";
  // keep only the change list; the install text is for people downloading by hand
  size_t cut = notes.find("### Instalare");
  if (cut != std::string::npos) notes.resize(cut);
  size_t ch = notes.find("### Modificări");
  if (ch != std::string::npos) notes.erase(0, ch + strlen("### Modificări"));
  while (!notes.empty() && isspace((unsigned char)notes.back())) notes.pop_back();
  while (!notes.empty() && isspace((unsigned char)notes.front())) notes.erase(0, 1);
  if (notes.size() > 1500) notes.resize(1500);

  {
    G g;
    tag_ = tag;
    latest_ = ver;
    date_ = std::string(doc["published_at"] | "").substr(0, 10);
    url_ = url;
    apiUrl_ = api;
    sha_ = sha;
    size_ = size;
    notes_ = notes;
    err_.clear();
    st_ = cmpVersion(ver.c_str(), FW_VERSION) > 0 ? AVAILABLE : UP_TO_DATE;
  }
  Serial.printf("[gh] latest %s (installed %s), %u bytes\n", ver.c_str(), FW_VERSION, (unsigned)size);
}

// ------------------------------------------------------------------ install
static std::string hex(const uint8_t* b, size_t n) {
  static const char* h = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) {
    s += h[b[i] >> 4];
    s += h[b[i] & 15];
  }
  return s;
}

static void doInstall() {
  std::string url, sha, tok = token();
  uint32_t size;
  {
    G g;
    // Private repo: the asset is downloaded through the API (needs the token);
    // public repo: the normal download link.
    url = (!tok.empty() && !apiUrl_.empty()) ? apiUrl_ : url_;
    sha = sha_;
    size = size_;
  }
  // Redirects are followed by hand, with a fresh TLS client per hop: HTTPClient's own
  // redirect reuses the client, and Arduino-ESP32 drops the CA bundle on reconnect.
  // The token is sent only to api.github.com, never to the storage host it redirects to.
  std::unique_ptr<NetworkClientSecure> cli;
  HTTPClient http;
  int code = -1;
  for (int hop = 0; hop < 4; hop++) {
    cli.reset(new NetworkClientSecure());
    cli->setCACertBundle(crt_bundle_start, crt_bundle_end - crt_bundle_start);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http.setTimeout(20000);
    http.setUserAgent("HouseMaster/" FW_VERSION);
    if (!http.begin(*cli, url.c_str())) {
      code = -1;
      break;
    }
    if (url.rfind("https://api.github.com/", 0) == 0) {
      http.addHeader("Accept", "application/octet-stream");
      if (!tok.empty()) http.addHeader("Authorization", ("Bearer " + tok).c_str());
    }
    code = http.GET();
    if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
      url = http.getLocation().c_str();
      http.end();
      Serial.printf("[gh] redirect -> %.60s...\n", url.c_str());
      continue;
    }
    break;
  }
  if (code != 200) {
    fail("Descărcare eșuată: " + httpErr(http, code));
    http.end();
    return;
  }
  int len = http.getSize();
  if (len > 0) size = len;
  if (!size || !Update.begin(size, U_FLASH)) {
    fail(std::string("Nu pot începe actualizarea: ") + Update.errorString());
    http.end();
    return;
  }
  {
    G g;
    size_ = size;
  }

  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);
  NetworkClient* s = http.getStreamPtr();
  static uint8_t buf[2048];
  uint32_t got = 0, lastData = millis();
  std::string e;
  while (got < size) {
    size_t avail = s->available();
    if (!avail) {
      if (!s->connected() && !s->available()) { e = "conexiune închisă"; break; }
      if (millis() - lastData > 20000) { e = "timeout la descărcare"; break; }
      delay(5);
      continue;
    }
    int n = s->readBytes(buf, std::min<size_t>(avail, sizeof(buf)));
    if (n <= 0) continue;
    lastData = millis();
    mbedtls_sha256_update(&ctx, buf, n);
    if (Update.write(buf, n) != (size_t)n) { e = std::string("scriere flash: ") + Update.errorString(); break; }
    got += n;
    done_ = got;
  }
  http.end();
  uint8_t dig[32];
  mbedtls_sha256_finish(&ctx, dig);
  mbedtls_sha256_free(&ctx);

  if (e.empty() && !sha.empty() && hex(dig, 32) != sha) e = "SHA-256 diferit de cel publicat pe GitHub";
  if (!e.empty()) {
    Update.abort();
    fail("Actualizare oprită, firmware-ul vechi rămâne: " + e);
    return;
  }
  if (!Update.end(true)) {
    fail(std::string("Imagine respinsă: ") + Update.errorString());
    return;
  }
  Serial.printf("[gh] installed %u bytes, sha256 %s, restarting\n", (unsigned)got, sha.empty() ? "(not published)" : "ok");
  {
    G g;
    st_ = DONE;
  }
  app::requestReboot(3000);
}

// The work runs in a plain function so every HTTPClient / TLS / String destructor runs
// before the task deletes itself (vTaskDelete does not unwind the stack: objects left on
// it leak ~40 kB per attempt, and the next try fails with "not enough memory").
static void checkTask(void*) {
  doCheck();
  vTaskDelete(nullptr);
}
static void installTask(void*) {
  doInstall();
  vTaskDelete(nullptr);
}

// ------------------------------------------------------------------ API
bool busy() { return st_ == CHECKING || st_ == DOWNLOADING || st_ == DONE; }

bool check() {
  init();
  if (busy() || Update.isRunning()) return false;
  if (!net::connected()) {
    fail("Placa nu e conectată la rețea");
    return false;
  }
  {
    G g;
    st_ = CHECKING;
    err_.clear();
  }
  if (xTaskCreate(checkTask, "ghchk", 10240, nullptr, 2, nullptr) != pdPASS) {
    fail("Memorie insuficientă");
    return false;
  }
  return true;
}

bool install(bool force) {
  init();
  if (busy() || Update.isRunning()) return false;
  {
    G g;
    if (url_.empty()) return false;
    if (st_ != AVAILABLE && !(force && (st_ == UP_TO_DATE || st_ == FAILED))) return false;
    st_ = DOWNLOADING;
    done_ = 0;
    err_.clear();
  }
  if (xTaskCreate(installTask, "ghota", 10240, nullptr, 2, nullptr) != pdPASS) {
    fail("Memorie insuficientă");
    return false;
  }
  return true;
}

void status(JsonObject o) {
  init();
  static const char* names[] = {"idle", "checking", "available", "uptodate", "downloading", "done", "failed"};
  bool hasTok = !token().empty();
  G g;
  o["state"] = names[st_];
  o["cur"] = FW_VERSION;
  o["repo"] = GH_REPO;
  o["token"] = hasTok;
  if (!latest_.empty()) {
    o["latest"] = latest_;
    o["tag"] = tag_;
    o["date"] = date_;
    o["size"] = size_;
    o["notes"] = notes_;
    o["verified"] = !sha_.empty();
    o["newer"] = cmpVersion(latest_.c_str(), FW_VERSION) > 0;
    o["ahead"] = cmpVersion(FW_VERSION, latest_.c_str()) > 0;
  }
  if (st_ == DOWNLOADING || st_ == DONE) o["done"] = done_;
  if (!err_.empty()) o["err"] = err_;
}

}  // namespace gh
