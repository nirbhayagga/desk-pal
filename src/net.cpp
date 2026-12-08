#include "net.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_partition.h>

namespace {

struct Saved {
  char ssid[33];
  char pass[65];
};
Saved nets[net::MAX_NETS];
int nNets = 0;

enum State : uint8_t { ST_WAIT, ST_SCAN, ST_TRY, ST_ONLINE };
State st = ST_WAIT;
uint32_t stateAt = 0, retryAt = 0, lostAt = 0;
int order[net::MAX_NETS], nOrder = 0, next = 0, rounds = 0, tries = 0;
bool fresh = false, held = false, forceTry = false;
char cur[33] = "", trying[33] = "", failed[33] = "";

void save() {
  Preferences p;
  p.begin("wifi", false);
  p.clear();
  p.putUChar("n", nNets);
  for (int i = 0; i < nNets; i++) {
    char k[3] = {'s', (char)('0' + i), 0};
    p.putString(k, nets[i].ssid);
    k[0] = 'p';
    p.putString(k, nets[i].pass);
  }
  p.end();
}

void load() {
  Preferences p;
  p.begin("wifi", true);
  nNets = min((int)p.getUChar("n", 0), net::MAX_NETS);
  for (int i = 0; i < nNets; i++) {
    char k[3] = {'s', (char)('0' + i), 0};
    snprintf(nets[i].ssid, sizeof nets[i].ssid, "%s", p.getString(k, "").c_str());
    k[0] = 'p';
    snprintf(nets[i].pass, sizeof nets[i].pass, "%s", p.getString(k, "").c_str());
  }
  p.end();
}

// The newest goes last; with four saved, the oldest makes room.
void add(const String &ssid, const String &pass) {
  if (!ssid.length()) return;
  for (int i = 0; i < nNets; i++)
    if (ssid == nets[i].ssid) {
      for (int j = i + 1; j < nNets; j++) nets[j - 1] = nets[j];
      nNets--;
      break;
    }
  if (nNets == net::MAX_NETS) {
    for (int j = 1; j < nNets; j++) nets[j - 1] = nets[j];
    nNets--;
  }
  snprintf(nets[nNets].ssid, sizeof nets[nNets].ssid, "%s", ssid.c_str());
  snprintf(nets[nNets].pass, sizeof nets[nNets].pass, "%s", pass.c_str());
  nNets++;
  save();
}

void waitThenRetry(uint32_t now) {
  rounds++;
  st = ST_WAIT;
  retryAt = now + (rounds < 3 ? 30000UL : rounds < 6 ? 120000UL : 300000UL);
}

void scan(uint32_t now) {
  WiFi.disconnect();  // stop the driver's own reconnect attempts while we look around
  WiFi.scanNetworks(true);
  st = ST_SCAN;
  stateAt = now;
}

void tryNext(uint32_t now) {
  if (next >= nOrder) {
    trying[0] = 0;
    waitThenRetry(now);
    return;
  }
  const Saved &n = nets[order[next++]];
  snprintf(trying, sizeof trying, "%s", n.ssid);
  Serial.printf("wifi: trying %s\n", n.ssid);
  WiFi.begin(n.ssid, n.pass);
  st = ST_TRY;
  stateAt = now;
  tries = 1;
}

void nowOnline(uint32_t now) {
  st = ST_ONLINE;
  rounds = 0;
  lostAt = 0;
  fresh = true;
  trying[0] = failed[0] = 0;
  snprintf(cur, sizeof cur, "%s", WiFi.SSID().c_str());
  Serial.printf("online: %s on %s\n", WiFi.localIP().toString().c_str(), cur);
}

}  // namespace

// Deleting a saved setting only marks it deleted: a forgotten network's password stays readable in
// the flash until that page is reused. This writes zeros over everything marked deleted (flash can
// go from 1 to 0 without erasing the page). At startup, before anything else uses the storage.
void net::scrub() {
  const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, nullptr);
  if (!p) return;
  static const uint8_t ZERO[32] = {};
  int n = 0;
  for (uint32_t page = 0; page + 4096 <= p->size; page += 4096) {  // a 32-byte header, 2 bits of state for each entry, 126 entries
    uint32_t state;
    uint8_t bits[32], e[32];
    if (esp_partition_read(p, page, &state, sizeof state) != ESP_OK || esp_partition_read(p, page + 32, bits, sizeof bits) != ESP_OK) return;
    if (state != 0xFFFFFFFE && state != 0xFFFFFFFC) continue;  // in use, or full
    for (int i = 0; i < 126; i++) {
      if (bits[i / 4] >> (i % 4 * 2) & 3) continue;  // 3 never used, 2 in use, 0 deleted
      const uint32_t at = page + 64 + i * 32;
      if (esp_partition_read(p, at, e, sizeof e) != ESP_OK) return;
      if (memcmp(e, ZERO, sizeof e) && esp_partition_write(p, at, ZERO, sizeof ZERO) == ESP_OK) n++;
    }
  }
  if (n) Serial.printf("storage: %d deleted entries cleared\n", n);
}

void net::begin() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  load();
  if (nNets) scan(millis());
}

void net::loop(uint32_t now) {
  const int32_t been = now - stateAt;  // below 0: started since this loop's clock was read
  switch (st) {
    case ST_WAIT:
      if (nNets && (forceTry || (!held && (int32_t)(now - retryAt) >= 0))) {
        forceTry = false;
        scan(now);
      }
      break;
    case ST_SCAN: {
      const int found = WiFi.scanComplete();
      if (found == WIFI_SCAN_RUNNING && been < 15000) break;
      int rssi[MAX_NETS];
      for (int i = 0; i < nNets; i++) {
        rssi[i] = -1000;  // not seen (maybe a hidden network): tried last
        for (int j = 0; j < found; j++)
          if (WiFi.SSID(j) == nets[i].ssid) rssi[i] = max(rssi[i], (int)WiFi.RSSI(j));
      }
      WiFi.scanDelete();
      nOrder = 0;
      for (int i = 0; i < nNets; i++) {
        int k = nOrder++;
        while (k > 0 && rssi[order[k - 1]] < rssi[i]) {
          order[k] = order[k - 1];
          k--;
        }
        order[k] = i;
      }
      next = 0;
      tryNext(now);
      break;
    }
    case ST_TRY: {
      const wl_status_t s = WiFi.status();
      if (s == WL_CONNECTED) {
        nowOnline(now);
      } else if (been > 15000 ||
                 (been > 4000 && (s == WL_NO_SSID_AVAIL || s == WL_CONNECT_FAILED))) {
        Serial.printf("wifi: try %d: status %d after %ld ms\n", tries, (int)s, (long)been);
        const int at = order[next - 1];
        if (tries++ < (been > 15000 ? 2 : 3) && at < nNets && !strcmp(nets[at].ssid, trying)) {  // the right password can fail too, now and then
          const Saved &n = nets[at];
          WiFi.disconnect();
          WiFi.begin(n.ssid, n.pass);
          stateAt = now;
          break;
        }
        snprintf(failed, sizeof failed, "%s", trying);
        WiFi.disconnect();
        tryNext(now);
      }
      break;
    }
    case ST_ONLINE:
      if (WiFi.isConnected()) {
        lostAt = 0;
      } else if (!lostAt) {
        lostAt = now;
      } else if (now - lostAt > 30000 && !held) {  // the driver couldn't get it back: look for another one
        Serial.println("wifi: lost");
        cur[0] = 0;
        rounds = 0;
        scan(now);
      }
      break;
  }
}

bool net::online() { return st == ST_ONLINE && WiFi.isConnected(); }
const char *net::current() { return online() ? cur : ""; }

bool net::justConnected() {
  const bool f = fresh;
  fresh = false;
  return f;
}

int net::count() { return nNets; }
const char *net::ssid(int i) { return i >= 0 && i < nNets ? nets[i].ssid : ""; }

void net::forget(int i) {
  if (i < 0 || i >= nNets) return;
  const bool wasCurrent = !strcmp(nets[i].ssid, cur);
  for (int j = i + 1; j < nNets; j++) nets[j - 1] = nets[j];
  nNets--;
  save();
  if (wasCurrent && st == ST_ONLINE) {
    WiFi.disconnect();
    cur[0] = 0;
    st = ST_WAIT;
    retryAt = millis();
  }
}

void net::forgetAll() {
  nNets = 0;
  save();
  WiFi.disconnect(true, true);  // and the driver's own saved copy
}

void net::add(const char *ssid, const char *pass) {
  ::add(String(ssid), String(pass));
  failed[0] = 0;
  if (st == ST_ONLINE && !strcmp(ssid, cur)) return;
  if (st == ST_SCAN) WiFi.scanDelete();
  if (st == ST_ONLINE) WiFi.disconnect();
  cur[0] = 0;
  // Just this one, first.
  for (int i = 0; i < nNets; i++)
    if (!strcmp(nets[i].ssid, ssid)) {
      order[0] = i;
      nOrder = 1;
      next = 0;
      rounds = 0;
      tryNext(millis());
    }
}

void net::hold(bool on) {
  held = on;
  if (!on) retryAt = millis();
}

const char *net::status() {
  static char s[48];
  if (online()) snprintf(s, sizeof s, "Connected to %s", cur);
  else if (st == ST_TRY && trying[0]) snprintf(s, sizeof s, "Trying %s...", trying);
  else if (failed[0]) snprintf(s, sizeof s, "Couldn't join %s", failed);
  else snprintf(s, sizeof s, nNets ? "Offline" : "No Wi-Fi saved");
  return s;
}
