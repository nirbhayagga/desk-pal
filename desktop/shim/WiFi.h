// Wi-Fi, for the desktop build: the computer's own connection, always up. The setup hotspot
// calls do nothing; the setup page is served on this computer only (WebServer.h).
#pragma once
#include "Arduino.h"

enum { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 };
enum { WIFI_AUTH_OPEN = 0, WIFI_AUTH_WPA2_PSK = 3 };
enum { WIFI_SCAN_RUNNING = -1, WIFI_SCAN_FAILED = -2 };
enum { WL_IDLE_STATUS = 0, WL_CONNECTED = 3, WL_DISCONNECTED = 6 };

class IPAddress {
 public:
  IPAddress(uint8_t a = 127, uint8_t b = 0, uint8_t c = 0, uint8_t d = 1) : v_{a, b, c, d} {}
  String toString() const {
    char s[16];
    snprintf(s, sizeof s, "%u.%u.%u.%u", v_[0], v_[1], v_[2], v_[3]);
    return String(s);
  }
  bool operator==(const IPAddress &o) const { return !memcmp(v_, o.v_, 4); }
  bool operator!=(const IPAddress &o) const { return !(*this == o); }

 private:
  uint8_t v_[4];
};

class WiFiClass {
 public:
  bool isConnected() { return true; }
  int status() { return WL_CONNECTED; }
  IPAddress localIP() { return IPAddress(); }
  IPAddress softAPIP() { return IPAddress(); }
  int RSSI() { return -50; }
  bool mode(int) { return true; }
  bool softAP(const char *, const char * = nullptr) { return true; }
  bool softAPdisconnect(bool = false) { return true; }
  int softAPgetStationNum() { return 0; }
  int scanComplete() { return 0; }
  int scanNetworks(bool = false) { return 0; }
  void scanDelete() {}
  String SSID(int = 0) { return String(); }
  int RSSI(int) { return 0; }
  int encryptionType(int) { return WIFI_AUTH_OPEN; }
};
extern WiFiClass WiFi;
