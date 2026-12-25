#include "selfupdate.h"

#if defined(_WIN32) && __has_include("desk_ota.h")
#include "desk_ota.h"  // DESK_OTA_URL, _TOKEN, _CHANNEL, _PUBKEY and DESK_BUILD, from desktop/stage.py
#endif

#if defined(_WIN32) && defined(DESK_OTA_CHANNEL)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <ArduinoJson.h>
#include "proc.h"

namespace {
// tools/ota_publish.py reads the build number from this text in the exe.
__attribute__((used)) extern const char BUILD_MARK[] = "desk-build " DESK_BUILD_TEXT;
const unsigned long MINE = DESK_BUILD;

std::wstring wide(const std::string &s) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n > 0 ? n - 1 : 0, 0);
  if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
  return w;
}

std::wstring exePath() {
  std::wstring p(32768, 0);
  const DWORD n = GetModuleFileNameW(nullptr, &p[0], (DWORD)p.size());
  p.resize(n < p.size() ? n : 0);
  return p;
}

std::string utf8(const std::wstring &w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, 0);
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
  return s;
}

bool readFile(const std::wstring &path, std::string &out, size_t most) {
  out.clear();
  FILE *f = _wfopen(path.c_str(), L"rb");
  if (!f) return false;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0 && out.size() <= most) out.append(buf, n);
  fclose(f);
  return out.size() <= most;
}

std::string quoted(const std::string &s) {  // a curl config file's string
  std::string o = "\"";
  for (char c : s) {
    if (c == '\\' || c == '"') o += '\\';
    o += c;
  }
  return o + "\"";
}

// GET DESK_OTA_URL/<channel>/<file> into a file. The token goes in a config file, not on the
// command line, where other programs could read it.
int fetch(const std::string &file, const std::wstring &to, int seconds) {
  std::string url = DESK_OTA_URL;
  while (!url.empty() && url.back() == '/') url.pop_back();
  url += std::string("/") + DESK_OTA_CHANNEL + "/" + file;
  const std::string cfg = proc::tempPath(".curl");
  FILE *f = fopen(cfg.c_str(), "wb");
  if (!f) return -1;
  fprintf(f, "url = %s\nsilent\nmax-time = %d\nconnect-timeout = 10\nuser-agent = \"desk-pal\"\n", quoted(url).c_str(), seconds);
  fprintf(f, "header = %s\noutput = %s\nwrite-out = \"%%{http_code}\"\n", quoted(std::string("Authorization: Bearer ") + DESK_OTA_TOKEN).c_str(),
          quoted(utf8(to)).c_str());
  fclose(f);
  std::string out;
  const int rc = proc::run({"curl", "-K", cfg}, out);
  remove(cfg.c_str());
  if (rc != 0) return -1;
  return atoi(out.c_str());
}

bool sha256(const std::string &data, uint8_t out[32]) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
    if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
      ok = BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 && BCryptFinishHash(h, out, 32, 0) == 0;
      BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
  }
  return ok;
}

std::string hex(const uint8_t *b, size_t n) {
  static const char *d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) s += d[b[i] >> 4], s += d[b[i] & 15];
  return s;
}

bool unhex(const std::string &s, std::vector<uint8_t> &out) {
  out.clear();
  int have = -1;
  for (char c : s) {
    int v;
    if (c >= '0' && c <= '9') v = c - '0';
    else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
    else if (c == '\n' || c == '\r' || c == ' ') continue;
    else return false;
    if (have < 0) have = v;
    else out.push_back((uint8_t)(have << 4 | v)), have = -1;
  }
  return have < 0 && !out.empty();
}

// The P-256 point from the PEM public key: the last 65 bytes of its 91 (04, X, Y).
bool pubkeyPoint(uint8_t xy[64]) {
  static const char *b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::vector<uint8_t> der;
  uint32_t acc = 0;
  int bits = 0;
  bool in = false;
  const char *p = DESK_OTA_PUBKEY;
  for (const char *line = p; *line;) {
    const char *end = strchr(line, '\n');
    const size_t n = end ? (size_t)(end - line) : strlen(line);
    if (n >= 5 && !strncmp(line, "-----", 5)) in = !in && strstr(line, "BEGIN") == line + 5;
    else if (in)
      for (size_t i = 0; i < n; i++) {
        const char *at = line[i] == '=' ? nullptr : strchr(b64, line[i]);
        if (!at) continue;
        acc = acc << 6 | (uint32_t)(at - b64), bits += 6;
        if (bits >= 8) bits -= 8, der.push_back((uint8_t)(acc >> bits));
      }
    line = end ? end + 1 : line + n;
  }
  if (der.size() != 91 || der[26] != 0x04) return false;
  memcpy(xy, &der[27], 64);
  return true;
}

// An ECDSA signature in DER (30 len 02 len r 02 len s) as r and s, 32 bytes each.
bool rawSig(const std::vector<uint8_t> &der, uint8_t rs[64]) {
  size_t i = 0;
  if (der.size() < 8 || der[i++] != 0x30) return false;
  if (der[i] & 0x80) return false;  // a P-256 signature is under 128 bytes
  if (der[i++] != der.size() - 2) return false;
  memset(rs, 0, 64);
  for (int part = 0; part < 2; part++) {
    if (i + 2 > der.size() || der[i++] != 0x02) return false;
    size_t n = der[i++];
    if (n == 0 || n > 33 || i + n > der.size()) return false;
    const uint8_t *v = &der[i];
    i += n;
    while (n > 32 && *v == 0) v++, n--;
    if (n > 32) return false;
    memcpy(rs + part * 32 + (32 - n), v, n);
  }
  return i == der.size();
}

bool signedByKey(const std::string &body, const std::string &sigHex) {
  std::vector<uint8_t> der;
  uint8_t rs[64], digest[32];
  struct {
    BCRYPT_ECCKEY_BLOB head;
    uint8_t xy[64];
  } blob;
  blob.head.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
  blob.head.cbKey = 32;
  if (!unhex(sigHex, der) || !rawSig(der, rs) || !pubkeyPoint(blob.xy) || !sha256(body, digest)) return false;
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_KEY_HANDLE key = nullptr;
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, (PUCHAR)&blob, sizeof blob, 0) == 0) {
      ok = BCryptVerifySignature(key, nullptr, digest, 32, rs, 64, 0) == 0;
      BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
  }
  return ok;
}

std::string failed(const char *why) { return std::string("Couldn't update: ") + why; }
}  // namespace

namespace selfup {
bool enabled() { return DESK_OTA_URL[0] && DESK_OTA_TOKEN[0] && DESK_OTA_CHANNEL[0] && DESK_OTA_PUBKEY[0] && MINE && BUILD_MARK[0]; }

int run(std::string &msg, uint32_t installedBefore, uint32_t &installed) {
  installed = 0;
  const std::wstring exe = exePath();
  if (exe.empty()) return msg = failed("the app can't tell where it is."), -1;
  const std::wstring tmpManifest = wide(proc::tempPath(".manifest")), tmpSig = wide(proc::tempPath(".sig"));
  std::string body, sig;
  const int code = fetch("manifest.json", tmpManifest, 30);
  const int code2 = code == 200 ? fetch("manifest.sig", tmpSig, 30) : 0;
  const bool got = code == 200 && code2 == 200 && readFile(tmpManifest, body, 4096) && readFile(tmpSig, sig, 1024);
  DeleteFileW(tmpManifest.c_str());
  DeleteFileW(tmpSig.c_str());
  if (code < 0) return msg = failed("the update server didn't answer."), -1;
  if (code == 404) return msg = "No update is out yet.", 0;
  if (!got) return msg = failed(("the update server answered " + std::to_string(code == 200 ? code2 : code) + ".").c_str()), -1;
  if (!signedByKey(body, sig)) return msg = failed("the update's signature is wrong."), -1;
  JsonDocument d;
  if (deserializeJson(d, body)) return msg = failed("the update's list can't be read."), -1;
  const std::string channel = d["channel"] | "", file = d["exe"]["file"] | "", want = d["exe"]["sha256"] | "";
  const unsigned long build = d["build"] | 0UL, size = d["exe"]["size"] | 0UL;
  if (channel != DESK_OTA_CHANNEL || file.empty() || want.size() != 64 || !size || size > 64UL * 1024 * 1024)
    return msg = failed("the update isn't for this app."), -1;
  for (char c : file)
    if (!isalnum((unsigned char)c) && c != '.' && c != '-' && c != '_') return msg = failed("the update isn't for this app."), -1;
  if (build <= MINE) return msg = "Up to date (build " + std::to_string(MINE) + ").", 0;
  // That build was put in place already, yet this older one is running again: it's being started
  // from somewhere else (inside the zip, say), so don't fetch it at every start.
  if (installedBefore == build) return msg = "A newer build was installed, but this older copy was started. Unzip Desk Pal to a folder and start it from there.", 0;

  const std::wstring fresh = exe + L".new", old = exe + L".old";
  DeleteFileW(fresh.c_str());
  const int codeExe = fetch(file, fresh, 900);
  std::string data;
  uint8_t digest[32];
  if (codeExe != 200 || !readFile(fresh, data, 64UL * 1024 * 1024)) {
    DeleteFileW(fresh.c_str());
    return msg = failed(codeExe == 200 || codeExe == -1 ? "the download didn't finish, or the app's folder can't be written to." : "the download was refused."), -1;
  }
  if (data.size() != size || !sha256(data, digest) || hex(digest, 32) != want) {
    DeleteFileW(fresh.c_str());
    return msg = failed("the download doesn't match the signed update."), -1;
  }
  data.clear();
  // A running .exe can't be overwritten on Windows, but it can be renamed.
  if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    DeleteFileW(fresh.c_str());
    return msg = failed("the app's folder can't be written to."), -1;
  }
  if (!MoveFileExW(fresh.c_str(), exe.c_str(), 0)) {
    MoveFileExW(old.c_str(), exe.c_str(), 0);
    DeleteFileW(fresh.c_str());
    return msg = failed("the new app couldn't be put in place."), -1;
  }
  installed = (uint32_t)build;
  msg = "Updated to build " + std::to_string(build) + ". Restarting...";
  return 1;
}
}  // namespace selfup

#else
namespace selfup {
bool enabled() { return false; }
int run(std::string &msg, uint32_t, uint32_t &installed) { return installed = 0, msg = "The desktop app doesn't update itself.", 0; }
}  // namespace selfup
#endif
