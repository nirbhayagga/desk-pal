// Arduino's HTTPClient, for the desktop build: runs the computer's curl (Linux, macOS, and
// Windows 10 and later all have it), so HTTPS works without a TLS library in the app.
#pragma once
#include <string>
#include "Arduino.h"

class HTTPClient {
 public:
  void setTimeout(uint16_t ms) { timeoutMs_ = ms; }
  void setConnectTimeout(int32_t ms) { connectMs_ = ms; }
  void useHTTP10(bool = true) {}
  void setReuse(bool) {}
  bool begin(const String &url) { url_ = url.c_str(); headers_.clear(); return true; }
  void addHeader(const String &name, const String &value) { headers_ += std::string(name.c_str()) + ": " + value.c_str() + "\n"; }
  int GET() { return request("GET", ""); }
  int POST(const String &body) { return request("POST", body.c_str()); }
  const std::string &getStream() const { return body_; }  // ArduinoJson reads a std::string
  String getString() const { return String(body_); }
  int getSize() const { return (int)body_.size(); }
  void end() {}

 private:
  int request(const char *method, const std::string &body);
  std::string url_, headers_, body_;
  uint16_t timeoutMs_ = 5000;
  int32_t connectMs_ = 5000;
};
