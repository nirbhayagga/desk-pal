// The Arduino and ESP-IDF pieces the firmware uses, for the desktop build.
#define DESK_SHIM_IMPL
#include <stdarg.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>
#include <zlib.h>
#include <chrono>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../host.h"
#include "Arduino.h"
#include "Preferences.h"
#include "WiFi.h"
#include "XPT2046_Touchscreen.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "miniz.h"

HardwareSerial Serial;
EspClass ESP;
WiFiClass WiFi;

// ---- time ----

uint32_t millis() { return host::nowMs(); }
uint32_t micros() { return host::nowMs() * 1000u; }
void delay(uint32_t ms) { host::skip(ms); }
void delayMicroseconds(uint32_t) {}
void yield() {}

namespace {
std::mt19937 rng(12345);

// The wall clock: set from the computer at start, then moved by settimeofday (the "time" command
// and the phone page), running on the app's clock.
int64_t wallBaseUs = -1;
uint32_t wallBaseMs = 0;

int64_t wallUs() {
  if (wallBaseUs < 0) {
    wallBaseUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    wallBaseMs = host::nowMs();
  }
  return wallBaseUs + (int64_t)(uint32_t)(host::nowMs() - wallBaseMs) * 1000;
}

// POSIX time zones ("PST8PDT,M3.2.0,M11.1.0", "<+0530>-5:30", "CET-1CEST,M3.5.0,M10.5.0/3").
struct Rule {
  char kind = 0;  // 'M', 'J' (1-365, no Feb 29) or 'n' (0-365)
  int m = 0, w = 0, d = 0, n = 0;
  int32_t secs = 7200;  // local time of the change
};
struct Zone {
  int32_t stdEast = 0, dstEast = 0;  // seconds east of UTC
  bool hasDst = false;
  Rule start, end;
} zone;
std::string tzString;

const char *name(const char *p) {
  if (*p == '<') {
    while (*p && *p != '>') p++;
    return *p ? p + 1 : p;
  }
  while (*p && ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))) p++;
  return p;
}

const char *hms(const char *p, int32_t &out) {  // [+-]h[:mm[:ss]]
  int sign = 1;
  if (*p == '+' || *p == '-') sign = *p++ == '-' ? -1 : 1;
  int32_t v = 0;
  for (int part = 0; part < 3; part++) {
    int x = 0;
    if (*p < '0' || *p > '9') break;
    while (*p >= '0' && *p <= '9') x = x * 10 + (*p++ - '0');
    v += x * (part == 0 ? 3600 : part == 1 ? 60 : 1);
    if (*p != ':') break;
    p++;
  }
  out = sign * v;
  return p;
}

const char *rule(const char *p, Rule &r) {
  if (*p == 'M') {
    r.kind = 'M';
    r.m = (int)strtol(p + 1, (char **)&p, 10);
    if (*p == '.') r.w = (int)strtol(p + 1, (char **)&p, 10);
    if (*p == '.') r.d = (int)strtol(p + 1, (char **)&p, 10);
  } else if (*p == 'J') {
    r.kind = 'J';
    r.n = (int)strtol(p + 1, (char **)&p, 10);
  } else {
    r.kind = 'n';
    r.n = (int)strtol(p, (char **)&p, 10);
  }
  r.secs = 7200;
  if (*p == '/') p = hms(p + 1, r.secs);
  return p;
}

void parseZone(const char *s) {
  zone = Zone();
  if (!s || !*s) return;
  const char *p = name(s);
  int32_t off = 0;
  p = hms(p, off);
  zone.stdEast = zone.dstEast = -off;
  if (!*p || *p == ',') return;
  const char *q = name(p);
  if (q == p) return;
  zone.hasDst = true;
  zone.dstEast = zone.stdEast + 3600;
  p = q;
  if (*p && *p != ',') {
    p = hms(p, off);
    zone.dstEast = -off;
  }
  if (*p == ',') {
    p = rule(p + 1, zone.start);
    if (*p == ',') rule(p + 1, zone.end);
  } else {  // no rules given: the US ones
    zone.start = {'M', 3, 2, 0, 0, 7200};
    zone.end = {'M', 11, 1, 0, 0, 7200};
  }
}

int64_t daysFromCivil(int64_t y, int m, int d) {  // days since 1970-01-01
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void civil(int64_t z, int64_t &y, int &m, int &d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y = yoe + era * 400 + (m <= 2);
}

bool leap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int64_t ruleLocal(const Rule &r, int64_t year) {  // the change, in local seconds since the epoch
  int64_t day;
  if (r.kind == 'M') {
    const int64_t first = daysFromCivil(year, r.m, 1);
    const int wdFirst = (int)(((first % 7) + 7 + 4) % 7);  // 1970-01-01 was a Thursday
    int64_t dd = first + ((r.d - wdFirst) % 7 + 7) % 7 + (int64_t)(r.w - 1) * 7;
    const int64_t next = r.m == 12 ? daysFromCivil(year + 1, 1, 1) : daysFromCivil(year, r.m + 1, 1);
    while (dd >= next) dd -= 7;  // week 5: the last one
    day = dd;
  } else if (r.kind == 'J') {
    day = daysFromCivil(year, 1, 1) + r.n - 1 + (leap(year) && r.n >= 60 ? 1 : 0);
  } else {
    day = daysFromCivil(year, 1, 1) + r.n;
  }
  return day * 86400 + r.secs;
}

bool isDst(int64_t t) {
  if (!zone.hasDst) return false;
  int64_t y;
  int m, d;
  civil((t + zone.stdEast) / 86400 - ((t + zone.stdEast) % 86400 < 0), y, m, d);
  const int64_t start = ruleLocal(zone.start, y) - zone.stdEast;  // given in standard time
  const int64_t end = ruleLocal(zone.end, y) - zone.dstEast;      // given in daylight time
  return start < end ? (t >= start && t < end) : !(t >= end && t < start);
}

void toTm(int64_t local, struct tm *out) {
  int64_t days = local / 86400, secs = local % 86400;
  if (secs < 0) secs += 86400, days--;
  int64_t y;
  int m, d;
  civil(days, y, m, d);
  memset(out, 0, sizeof *out);
  out->tm_year = (int)(y - 1900);
  out->tm_mon = m - 1;
  out->tm_mday = d;
  out->tm_hour = (int)(secs / 3600);
  out->tm_min = (int)(secs / 60 % 60);
  out->tm_sec = (int)(secs % 60);
  out->tm_wday = (int)(((days % 7) + 7 + 4) % 7);
  out->tm_yday = (int)(days - daysFromCivil(y, 1, 1));
}
}  // namespace

// Headless runs start on a fixed date, so a script does the same thing whenever it's run.
void deskClockStart(int64_t sec) {
  wallBaseUs = sec * 1000000;
  wallBaseMs = host::nowMs();
}

extern "C" {
time_t desk_time(time_t *t) {
  const time_t v = (time_t)(wallUs() / 1000000);
  if (t) *t = v;
  return v;
}

int desk_gettimeofday(struct timeval *tv, void *) {
  const int64_t us = wallUs();
  tv->tv_sec = (time_t)(us / 1000000);
  tv->tv_usec = (long)(us % 1000000);
  return 0;
}

int desk_settimeofday(const struct timeval *tv, const void *) {
  wallBaseUs = (int64_t)tv->tv_sec * 1000000 + tv->tv_usec;
  wallBaseMs = host::nowMs();
  return 0;
}

struct tm *desk_localtime_r(const time_t *t, struct tm *out) {
  const bool dst = isDst(*t);
  toTm((int64_t)*t + (dst ? zone.dstEast : zone.stdEast), out);
  out->tm_isdst = dst;
  return out;
}

time_t desk_mktime(struct tm *t) {
  int64_t y = t->tm_year + 1900, mon = t->tm_mon;
  y += mon / 12;
  mon %= 12;
  if (mon < 0) mon += 12, y--;
  const int64_t local = (daysFromCivil(y, (int)mon + 1, 1) + t->tm_mday - 1) * 86400 + (int64_t)t->tm_hour * 3600 +
                        (int64_t)t->tm_min * 60 + t->tm_sec;
  int64_t utc = local - zone.stdEast;
  if (t->tm_isdst > 0 || (t->tm_isdst < 0 && isDst(local - zone.dstEast))) utc = local - zone.dstEast;
  const time_t r = (time_t)utc;
  desk_localtime_r(&r, t);
  return r;
}

int desk_setenv(const char *name, const char *value, int) {
  if (name && !strcmp(name, "TZ")) tzString = value ? value : "";
  return 0;
}

void desk_tzset(void) { parseZone(tzString.c_str()); }
}

bool getLocalTime(struct tm *info, uint32_t) {
  const time_t now = desk_time(nullptr);
  if (now < 1600000000) return false;
  desk_localtime_r(&now, info);
  return true;
}
void configTime(long, int, const char *, const char *, const char *) {}
void configTzTime(const char *tz, const char *, const char *, const char *) {
  desk_setenv("TZ", tz, 1);
  desk_tzset();
}

// ---- the rest of the Arduino core ----

long random(long howbig) { return howbig <= 0 ? 0 : (long)(rng() % (uint32_t)howbig); }
long random(long a, long b) { return b <= a ? a : a + random(b - a); }
void randomSeed(unsigned long s) { rng.seed((uint32_t)s); }
uint32_t esp_random() { return rng(); }
void esp_fill_random(void *buf, size_t n) {
  static std::random_device real;
  for (size_t i = 0; i < n; i++) ((uint8_t *)buf)[i] = (uint8_t)real();
}
long map(long x, long in_min, long in_max, long out_min, long out_max) {
  return in_max == in_min ? out_min : (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}
void pinMode(int, int) {}
void digitalWrite(int pin, int value) { host::pinWrite(pin, value); }
int digitalRead(int pin) { return pin == 0 && host::bootButton() ? LOW : HIGH; }
int analogRead(int) { return host::light(); }
bool ledcAttach(int, uint32_t, uint8_t) { return true; }
bool ledcWrite(int pin, uint32_t duty) {
  if (pin == 21) host::backlight((int)duty);
  return true;
}
void EspClass::restart() { host::restart(); }

void String::trim() {
  size_t a = s_.find_first_not_of(" \t\r\n"), b = s_.find_last_not_of(" \t\r\n");
  s_ = a == std::string::npos ? "" : s_.substr(a, b - a + 1);
}

int HardwareSerial::available() { return host::serialAvailable(); }
int HardwareSerial::read() { return host::serialRead(); }
size_t HardwareSerial::write(uint8_t c) {
  host::serialWrite((const char *)&c, 1);
  return 1;
}
size_t HardwareSerial::write(const uint8_t *b, size_t n) {
  host::serialWrite((const char *)b, n);
  return n;
}
size_t HardwareSerial::print(const char *s) {
  const size_t n = strlen(s);
  host::serialWrite(s, n);
  return n;
}
size_t HardwareSerial::printf(const char *fmt, ...) {
  char buf[1024];
  va_list a;
  va_start(a, fmt);
  const int n = vsnprintf(buf, sizeof buf, fmt, a);
  va_end(a);
  if (n <= 0) return 0;
  host::serialWrite(buf, std::min((size_t)n, sizeof buf - 1));
  return (size_t)n;
}

// ---- touch ----

// Raw readings are the pixel times 10; desk.cpp saves the matching touch calibration.
bool XPT2046_Touchscreen::touched() {
  int x, y;
  return host::touch(x, y);
}
TS_Point XPT2046_Touchscreen::getPoint() {
  int x, y;
  if (!host::touch(x, y)) return TS_Point(0, 0, 0);
  return TS_Point((int16_t)(x * 10 + 5), (int16_t)(y * 10 + 5), 1000);
}

// ---- flash: the art pack, and the ROM's CRC and inflater ----

const esp_partition_t *esp_partition_find_first(int, esp_partition_subtype_t, const char *label) {
  static esp_partition_t part = {0x350000, 0xA0000, "assets"};
  return label && !strcmp(label, "assets") ? &part : nullptr;
}

esp_err_t esp_partition_mmap(const esp_partition_t *, size_t offset, size_t, int, const void **out, esp_partition_mmap_handle_t *h) {
  // The partition is 640 KB of flash; the pack sits at its start and the rest reads as erased.
  static std::vector<uint8_t> flash;
  if (flash.empty()) {
    size_t len = 0;
    const uint8_t *p = host::pack(len);
    flash.assign(0xA0000, 0xFF);
    if (p) memcpy(flash.data(), p, std::min(len, flash.size()));
  }
  *out = flash.data() + offset;
  if (h) *h = 1;
  return ESP_OK;
}

uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len) { return (uint32_t)crc32(crc, buf, len); }

tinfl_status tinfl_decompress(tinfl_decompressor *, const uint8_t *in, size_t *inLen, uint8_t *outStart, uint8_t *outNext,
                              size_t *outLen, uint32_t) {
  z_stream z{};
  if (inflateInit2(&z, -15) != Z_OK) return TINFL_STATUS_FAILED;
  if (outNext > outStart) inflateSetDictionary(&z, outStart, (uInt)(outNext - outStart));
  z.next_in = (Bytef *)in;
  z.avail_in = (uInt)*inLen;
  z.next_out = outNext;
  z.avail_out = (uInt)*outLen;
  const int rc = inflate(&z, Z_FINISH);
  *inLen = z.total_in;
  *outLen = z.total_out;
  inflateEnd(&z);
  return rc == Z_STREAM_END ? TINFL_STATUS_DONE : TINFL_STATUS_FAILED;
}

// ---- settings (NVS) ----

namespace {
using Space = std::map<std::string, std::vector<uint8_t>>;
std::map<std::string, Space> store;
bool loaded = false, dirty = false;

void load() {
  if (loaded) return;
  loaded = true;
  const std::string path = host::prefsPath();
  FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
  if (!f) return;
  char magic[8];
  auto str = [&](std::string &s) {
    uint16_t n;
    if (fread(&n, 2, 1, f) != 1) return false;
    s.resize(n);
    return n == 0 || fread(&s[0], 1, n, f) == n;
  };
  if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, "DESKNVS1", 8)) {
    std::string ns, key;
    uint32_t len;
    while (str(ns) && str(key) && fread(&len, 4, 1, f) == 1 && len < (1u << 20)) {
      std::vector<uint8_t> v(len);
      if (len && fread(v.data(), 1, len, f) != len) break;
      store[ns][key] = v;
    }
  }
  fclose(f);
}
}  // namespace

void prefs::save() {
  if (!dirty) return;
  dirty = false;
  const std::string path = host::prefsPath();
  if (path.empty()) return;
  const std::string tmp = path + ".new";
  FILE *f = fopen(tmp.c_str(), "wb");
  if (!f) return;
  fwrite("DESKNVS1", 1, 8, f);
  auto str = [&](const std::string &s) {
    const uint16_t n = (uint16_t)s.size();
    fwrite(&n, 2, 1, f);
    fwrite(s.data(), 1, n, f);
  };
  for (auto &ns : store)
    for (auto &kv : ns.second) {
      str(ns.first);
      str(kv.first);
      const uint32_t len = (uint32_t)kv.second.size();
      fwrite(&len, 4, 1, f);
      fwrite(kv.second.data(), 1, len, f);
    }
  fclose(f);
  remove(path.c_str());  // Windows won't rename over a file
  rename(tmp.c_str(), path.c_str());
}

bool Preferences::begin(const char *name, bool readOnly, const char *) {
  load();
  ns_ = name ? name : "";
  open_ = true;
  readOnly_ = readOnly;
  return true;
}
void Preferences::end() {
  open_ = false;
  prefs::save();
}
bool Preferences::clear() {
  if (!open_ || readOnly_) return false;
  store.erase(ns_);
  dirty = true;
  return true;
}
bool Preferences::remove(const char *key) {
  if (!open_ || readOnly_) return false;
  dirty |= store[ns_].erase(key) > 0;
  return true;
}
bool Preferences::isKey(const char *key) {
  auto ns = store.find(ns_);
  return open_ && ns != store.end() && ns->second.count(key);
}
size_t Preferences::putBytes(const char *key, const void *value, size_t len) {
  if (!open_ || readOnly_) return 0;
  std::vector<uint8_t> v((const uint8_t *)value, (const uint8_t *)value + len);
  auto &slot = store[ns_][key];
  if (slot != v) slot = v, dirty = true;
  return len;
}
size_t Preferences::getBytesLength(const char *key) { return isKey(key) ? store[ns_][key].size() : 0; }
size_t Preferences::getBytes(const char *key, void *buf, size_t maxLen) {
  if (!isKey(key)) return 0;
  const auto &v = store[ns_][key];
  if (v.size() > maxLen) return 0;
  memcpy(buf, v.data(), v.size());
  return v.size();
}
size_t Preferences::putString(const char *key, const char *value) {
  return putBytes(key, value, strlen(value) + 1) ? strlen(value) : 0;
}
String Preferences::getString(const char *key, const String &def) {
  if (!isKey(key)) return def;
  const auto &v = store[ns_][key];
  return String(std::string(v.begin(), std::find(v.begin(), v.end(), 0)));
}
size_t Preferences::getString(const char *key, char *value, size_t maxLen) {
  if (!isKey(key) || !maxLen) return 0;
  const String s = getString(key);
  snprintf(value, maxLen, "%s", s.c_str());
  return s.length() + 1;
}
