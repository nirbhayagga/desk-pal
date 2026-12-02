// Arduino's WebServer, for the desktop build: the setup page on this computer only
// (127.0.0.1), on a port of its own; starting it opens the page in the browser.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "WiFi.h"

enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };

class WebServer {
 public:
  struct Client {
    IPAddress localIP() const { return IPAddress(); }
    IPAddress remoteIP() const { return IPAddress(); }
  };
  explicit WebServer(int port = 80);
  ~WebServer();
  void on(const char *uri, HTTPMethod method, std::function<void()> fn);
  void on(const char *uri, std::function<void()> fn) { on(uri, HTTP_ANY, fn); }
  void onNotFound(std::function<void()> fn) { notFound_ = fn; }
  void begin();
  void stop();
  void close() { stop(); }
  void handleClient();
  String arg(const char *name) const;
  String arg(const String &name) const { return arg(name.c_str()); }
  bool hasArg(const char *name) const;
  String uri() const { return String(path_); }
  HTTPMethod method() const { return method_; }
  Client client() const { return Client(); }
  void sendHeader(const String &name, const String &value, bool first = false);
  void send(int code, const char *type = "text/plain", const String &body = String());
  void send(int code, const char *type, const char *body) { send(code, type, String(body)); }
  void send_P(int code, const char *type, const char *data, size_t len);

 private:
  struct Route {
    std::string uri;
    HTTPMethod method;
    std::function<void()> fn;
  };
  std::vector<Route> routes_;
  std::function<void()> notFound_;
  intptr_t listen_ = -1, conn_ = -1;
  std::string path_, body_, headers_;
  std::map<std::string, std::string> args_;
  HTTPMethod method_ = HTTP_GET;
  bool sent_ = false;
};

const char *deskSettingsUrl();  // where the setup page is, once it's started
