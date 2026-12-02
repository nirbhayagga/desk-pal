#include "ota.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>

#include "build_info.h"
#include "defaults.h"
#include "settings.h"

// The core marks a new app good as soon as it boots unless this says to wait; ota::loop does it
// after the trial instead, so an app that crashes early goes back to the old one.
extern "C" bool verifyRollbackLater() { return true; }

namespace {

constexpr uint32_t TRIAL_MS = 120000;
constexpr size_t CHUNK = 4096;
bool trial = false;
char last[72] = "";
uint32_t finished = 0;  // checks done

struct Sha256 {
  mbedtls_sha256_context c;
  Sha256() {
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
  }
  ~Sha256() { mbedtls_sha256_free(&c); }
  void add(const uint8_t *p, size_t n) { mbedtls_sha256_update(&c, p, n); }
  void done(uint8_t out[32]) { mbedtls_sha256_finish(&c, out); }
};

bool fromHex(const char *s, uint8_t *out, size_t n) {
  if (!s || strlen(s) != 2 * n) return false;
  for (size_t i = 0; i < 2 * n; i++)
    if (!isxdigit((unsigned char)s[i])) return false;
  for (size_t i = 0; i < n; i++) {
    unsigned v;
    sscanf(s + 2 * i, "%2x", &v);
    out[i] = v;
  }
  return true;
}

uint32_t pref(const char *key) {
  Preferences p;
  p.begin("ota", false);
  const uint32_t v = p.getUInt(key, 0);
  p.end();
  return v;
}

void setPref(const char *key, uint32_t v) {
  Preferences p;
  p.begin("ota", false);
  if (v) p.putUInt(key, v);
  else p.remove(key);
  p.end();
}

// The channel's folder on the server: OTA_URL (or the phone page's) plus OTA_CHANNEL.
String folder() {
  String u = cfg.otaUrl;
  while (u.endsWith("/")) u.remove(u.length() - 1);
  return u + "/" + OTA_CHANNEL + "/";
}

// A file name from the manifest goes into a URL as it is, so only plain names.
bool plainName(const char *s) {
  if (!s || !*s || strlen(s) > 64) return false;
  for (; *s; s++)
    if (!isalnum((unsigned char)*s) && !strchr("._-", *s)) return false;
  return true;
}

struct Get {
  HTTPClient http;
  NetworkClientSecure tls;
  // raw: the body is read straight off the socket, so ask for no chunked encoding.
  int open(const String &url, bool raw) {
    http.setConnectTimeout(8000);
    http.setTimeout(15000);
    if (raw) http.useHTTP10(true);
    bool ok;
    if (url.startsWith("https://")) {
      tls.useBuiltinCACertBundle();
      ok = http.begin(tls, url);
    } else {
      ok = http.begin(url);  // plain http: a test server on the LAN
    }
    if (!ok) return -1;
    if (cfg.otaToken[0]) http.addHeader("Authorization", String("Bearer ") + cfg.otaToken);
    return http.GET();
  }
  ~Get() { http.end(); }
};

bool small(const String &url, String &out, char *msg, size_t n) {
  Get g;
  const int code = g.open(url, false);
  if (code != 200) {
    if (code < 0) snprintf(msg, n, "Couldn't reach the update server.");
    else if (code == 401 || code == 403) snprintf(msg, n, "The server didn't take this board's token.");
    else if (code == 404) snprintf(msg, n, "Up to date (nothing published yet).");
    else snprintf(msg, n, "The update server answered %d.", code);
    return false;
  }
  if (g.http.getSize() > 4096) {
    snprintf(msg, n, "The manifest is too big.");
    return false;
  }
  out = g.http.getString();
  return true;
}

bool signedOk(const String &body, const String &sigHex) {
  static const char KEY[] = OTA_PUBKEY;
  uint8_t sig[80];
  const size_t len = sigHex.length() / 2;
  if (len < 8 || len > sizeof sig || !fromHex(sigHex.c_str(), sig, len)) return false;
  uint8_t h[32];
  mbedtls_sha256((const uint8_t *)body.c_str(), body.length(), h, 0);
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  const bool ok = mbedtls_pk_parse_public_key(&pk, (const uint8_t *)KEY, sizeof KEY) == 0 &&
                  mbedtls_pk_can_do(&pk, MBEDTLS_PK_ECKEY) && mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, sizeof h, sig, len) == 0;
  mbedtls_pk_free(&pk);
  return ok;
}

struct Part {
  const char *file;
  size_t size = 0;
  uint8_t sha[32];
};

bool readPart(JsonVariantConst v, Part &p) {
  p.file = v["file"] | "";
  p.size = v["size"] | 0;
  return plainName(p.file) && p.size > 0 && fromHex(v["sha256"] | "", p.sha, 32);
}

// Reads the file into write(data, len, offset), exactly p.size bytes, and checks its SHA-256.
template <typename W>
bool download(const Part &p, const char *what, W write, void (*progress)(const char *, int), char *msg, size_t n) {
  Get g;
  const int code = g.open(folder() + p.file, true);
  if (code != 200) {
    snprintf(msg, n, "The %s download failed (%d).", what, code);
    return false;
  }
  const int len = g.http.getSize();
  if (len >= 0 && (size_t)len != p.size) {
    snprintf(msg, n, "The %s on the server isn't the size the manifest says.", what);
    return false;
  }
  uint8_t *buf = (uint8_t *)malloc(CHUNK);
  if (!buf) {
    snprintf(msg, n, "Out of memory.");
    return false;
  }
  NetworkClient *s = g.http.getStreamPtr();
  Sha256 sha;
  size_t got = 0;
  uint32_t lastData = millis();
  int shown = -1;
  bool ok = true;
  while (got < p.size) {
    const int avail = s->available();
    if (avail <= 0) {
      if (!s->connected() || millis() - lastData > 20000) break;
      delay(2);
      continue;
    }
    const int r = s->read(buf, min((size_t)avail, min(CHUNK, p.size - got)));
    if (r <= 0) continue;
    sha.add(buf, r);
    if (!write(buf, (size_t)r, got)) {
      ok = false;
      snprintf(msg, n, "Writing the %s to flash failed.", what);
      break;
    }
    got += r;
    lastData = millis();
    const int pct = got * 100 / p.size;
    if (progress && pct / 5 != shown) progress(what, pct), shown = pct / 5;
  }
  free(buf);
  if (!ok) return false;
  if (got != p.size) {
    snprintf(msg, n, "The %s download stopped at %u of %u bytes.", what, (unsigned)got, (unsigned)p.size);
    return false;
  }
  uint8_t h[32];
  sha.done(h);
  if (memcmp(h, p.sha, 32)) {
    snprintf(msg, n, "The %s came through damaged (checksum).", what);
    return false;
  }
  return true;
}

const esp_partition_t *assetsPart() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "assets");
}

bool packIsAlready(const Part &p) {
  const esp_partition_t *part = assetsPart();
  if (!part || p.size > part->size) return false;
  uint8_t *buf = (uint8_t *)malloc(CHUNK);
  if (!buf) return false;
  Sha256 sha;
  for (size_t at = 0; at < p.size; at += CHUNK) {
    const size_t k = min(CHUNK, p.size - at);
    esp_partition_read(part, at, buf, k);
    sha.add(buf, k);
  }
  free(buf);
  uint8_t h[32];
  sha.done(h);
  return !memcmp(h, p.sha, 32);
}

// The pack's first 4 KB (its header) go in last, so a write that stops halfway leaves a pack the
// app sees is invalid, and it draws with its built-in art until the next check fixes it.
bool writePack(const Part &p, void (*progress)(const char *, int), char *msg, size_t n) {
  const esp_partition_t *part = assetsPart();
  if (!part || p.size > part->size || p.size < CHUNK) {
    snprintf(msg, n, "The art pack doesn't fit.");
    return false;
  }
  uint8_t *head = (uint8_t *)malloc(CHUNK);
  if (!head) {
    snprintf(msg, n, "Out of memory.");
    return false;
  }
  bool ok = esp_partition_erase_range(part, 0, (p.size + 4095) & ~4095u) == ESP_OK;
  ok = ok && download(
                 p, "art",
                 [&](const uint8_t *d, size_t k, size_t at) {
                   size_t i = 0;
                   if (at < CHUNK) {
                     i = min(k, CHUNK - at);
                     memcpy(head + at, d, i);
                   }
                   return i == k || esp_partition_write(part, at + i, d + i, k - i) == ESP_OK;
                 },
                 progress, msg, n);
  ok = ok && esp_partition_write(part, 0, head, CHUNK) == ESP_OK;
  free(head);
  return ok;
}

}  // namespace

void ota::begin() {
  esp_ota_img_states_t st;
  trial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  const uint32_t tried = pref("try");
  if (tried > FW_BUILD) {  // it didn't make it through the trial: the bootloader went back to this one
    setPref("bad", tried);
    snprintf(last, sizeof last, "Build %lu didn't start right, so this one stayed.", (unsigned long)tried);
    Serial.printf("ota: %s\n", last);
  }
  if (tried && !(tried == FW_BUILD && trial)) setPref("try", 0);
  if (trial) Serial.printf("ota: build %lu on trial\n", (unsigned long)FW_BUILD);
}

bool ota::loop(uint32_t now) {
  if (!trial || now < TRIAL_MS) return false;
  trial = false;
  esp_ota_mark_app_valid_cancel_rollback();
  setPref("try", 0);
  snprintf(last, sizeof last, "Updated to %s.", FW_VERSION);
  Serial.printf("ota: build %lu kept\n", (unsigned long)FW_BUILD);
  return true;
}

uint32_t ota::checks() { return finished; }
const char *ota::newVersion() { return ""; }
const char *ota::releaseUrl() { return ""; }

bool ota::enabled() { return cfg.otaUrl[0] && sizeof(OTA_PUBKEY) > 1; }

const char *ota::lastMessage() { return last; }

namespace {
bool done(bool ok, const char *msg) {
  snprintf(last, sizeof last, "%s", msg);
  finished++;
  Serial.printf("ota: %s\n", msg);
  return ok;
}

// What to do with a manifest: nothing, say there's an update, or install it.
bool decide(const String &body, const String &sig, bool install, char *msg, size_t n, void (*progress)(const char *, int)) {
  auto done = [&](bool ok) { return ::done(ok, msg); };
  if (!signedOk(body, sig)) {
    snprintf(msg, n, "The update isn't signed with this board's key. Skipped.");
    return done(false);
  }
  JsonDocument d;
  if (deserializeJson(d, body) || strcmp(d["channel"] | "", OTA_CHANNEL)) {
    snprintf(msg, n, "The update is for another board. Skipped.");
    return done(false);
  }
  const uint32_t build = d["build"] | 0UL, bad = pref("bad");
  Part app, pack;
  const bool hasPack = !d["pack"].isNull();
  if (!readPart(d["app"], app) || (hasPack && !readPart(d["pack"], pack))) {
    snprintf(msg, n, "The manifest is missing something.");
    return done(false);
  }
  const char *version = d["version"] | "?";
  if (build < FW_BUILD) {
    snprintf(msg, n, "Up to date (the server has an older build).");
    return done(true);
  }
  if (build == bad) {
    snprintf(msg, n, "Build %lu didn't start right before; waiting for a newer one.", (unsigned long)build);
    return done(true);
  }
  const bool newApp = build > FW_BUILD;
  const bool newPack = hasPack && !packIsAlready(pack);
  if (!newApp && !newPack) {
    snprintf(msg, n, "Up to date (%s).", FW_VERSION);
    return done(true);
  }
  if (!install) {
    snprintf(msg, n, newApp ? "Update available: %s." : "New art available.", version);
    return done(true);
  }
  if (newApp) {
    if (!Update.begin(app.size, U_FLASH)) {
      snprintf(msg, n, "The app doesn't fit in the update slot.");
      return done(false);
    }
    const bool ok = download(app, "app", [](const uint8_t *p, size_t k, size_t) { return Update.write((uint8_t *)p, k) == k; },
                             progress, msg, n);
    if (!ok || !Update.end()) {
      if (ok) snprintf(msg, n, "The new app didn't check out (%s).", Update.errorString());
      Update.abort();
      return done(false);
    }
    setPref("try", build);
  }
  if (newPack && !writePack(pack, progress, msg, n)) {
    // The old art is gone by now: restart either way, onto the built-in art until the next check.
    done(false);
    delay(500);
    ESP.restart();
  }
  snprintf(msg, n, "Updated to %s. Restarting.", newApp ? version : FW_VERSION);
  done(true);
  delay(500);
  ESP.restart();
  return true;
}
}  // namespace

bool ota::check(bool install, char *msg, size_t n, void (*progress)(const char *, int)) {
  if (!ota::enabled()) {
    snprintf(msg, n, sizeof(OTA_PUBKEY) > 1 ? "No update server is set." : "This build doesn't take updates.");
    return done(false, msg);
  }
  if (WiFi.status() != WL_CONNECTED) {
    snprintf(msg, n, "Not on Wi-Fi.");
    return done(false, msg);
  }
  String body, sig;
  if (!small(folder() + "manifest.json", body, msg, n) || !small(folder() + "manifest.sig", sig, msg, n)) return done(false, msg);
  sig.trim();
  return decide(body, sig, install, msg, n, progress);
}
