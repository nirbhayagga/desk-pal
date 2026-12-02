// WebServer.h and HTTPClient.h for the desktop build.
#if defined(_WIN32)  // first: the Arduino stand-ins clash with some of Windows' names
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#define CLOSESOCK closesocket
#elif !defined(__EMSCRIPTEN__)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define CLOSESOCK ::close
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "../host.h"
#include "../proc.h"
#include "HTTPClient.h"
#include "WebServer.h"

// ---- HTTPClient: curl, with its settings in a config file so nothing needs shell quoting ----

namespace {
std::string curlQuote(const std::string &s) {
  std::string q = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') q += '\\';
    if (c == '\n') q += "\\n";
    else if (c != '\r') q += c;
  }
  return q + "\"";
}
}  // namespace

int HTTPClient::request(const char *method, const std::string &body) {
  body_.clear();
  if (!proc::available()) return -1;
  const std::string cfg = proc::tempPath(".curl"), data = proc::tempPath(".body");
  FILE *f = fopen(cfg.c_str(), "wb");
  if (!f) return -1;
  fprintf(f, "url = %s\nrequest = %s\nsilent\nlocation\nmax-time = %.1f\nconnect-timeout = %.1f\n", curlQuote(url_).c_str(), method,
          timeoutMs_ / 1000.0, connectMs_ / 1000.0);
  fprintf(f, "write-out = \"\\n%%{http_code}\"\nuser-agent = \"desk-pal\"\n");
  size_t a = 0;
  while (a < headers_.size()) {
    const size_t b = headers_.find('\n', a);
    fprintf(f, "header = %s\n", curlQuote(headers_.substr(a, b - a)).c_str());
    a = b == std::string::npos ? headers_.size() : b + 1;
  }
  if (!strcmp(method, "POST")) {
    FILE *d = fopen(data.c_str(), "wb");
    if (d) {
      fwrite(body.data(), 1, body.size(), d);
      fclose(d);
    }
    fprintf(f, "data-binary = %s\n", curlQuote("@" + data).c_str());
  }
  fclose(f);
  std::string out;
  const int rc = proc::run({"curl", "-K", cfg}, out);
  remove(cfg.c_str());
  remove(data.c_str());
  const size_t nl = out.rfind('\n');
  if (rc != 0 || nl == std::string::npos) return -1;
  const int code = atoi(out.c_str() + nl + 1);
  body_ = out.substr(0, nl);
  return code ? code : -1;
}

// ---- WebServer ----

namespace {
std::string settingsUrl;

std::string urlDecode(const std::string &s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '+') o += ' ';
    else if (s[i] == '%' && i + 2 < s.size()) o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16), i += 2;
    else o += s[i];
  }
  return o;
}

const char *reason(int code) {
  switch (code) {
    case 200: return "OK";
    case 302: return "Found";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    default: return "Error";
  }
}
}  // namespace

const char *deskSettingsUrl() { return settingsUrl.c_str(); }

WebServer::WebServer(int) {}
WebServer::~WebServer() { stop(); }

void WebServer::on(const char *uri, HTTPMethod method, std::function<void()> fn) { routes_.push_back({uri, method, fn}); }

#if defined(__EMSCRIPTEN__)
void WebServer::begin() {}
void WebServer::stop() {}
void WebServer::handleClient() {}
#else
void WebServer::begin() {
#if defined(_WIN32)
  static bool wsa = false;
  if (!wsa) {
    WSADATA d;
    wsa = WSAStartup(MAKEWORD(2, 2), &d) == 0;
  }
#endif
  const intptr_t s = (intptr_t)socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return;
  int one = 1;
  setsockopt((int)s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // this computer only
  bool bound = false;
  for (int port = 8585; port < 8600 && !bound; port++) {
    a.sin_port = htons((uint16_t)port);
    bound = bind((int)s, (sockaddr *)&a, sizeof a) == 0;
  }
  if (!bound || listen((int)s, 8) != 0) {
    CLOSESOCK((int)s);
    return;
  }
  socklen_t len = sizeof a;
  getsockname((int)s, (sockaddr *)&a, &len);
#if defined(_WIN32)
  u_long nb = 1;
  ioctlsocket((SOCKET)s, FIONBIO, &nb);
#else
  fcntl((int)s, F_SETFL, fcntl((int)s, F_GETFL) | O_NONBLOCK);
#endif
  listen_ = s;
  settingsUrl = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port)) + "/";
  host::openUrl(settingsUrl.c_str());
}

void WebServer::stop() {
  if (listen_ >= 0) CLOSESOCK((int)listen_);
  listen_ = -1;
}

void WebServer::handleClient() {
  if (listen_ < 0) return;
  const intptr_t c = (intptr_t)accept((int)listen_, nullptr, nullptr);
  if (c < 0) return;
#if defined(_WIN32)
  u_long nb = 0;
  ioctlsocket((SOCKET)c, FIONBIO, &nb);
  DWORD tv = 3000;
#else
  fcntl((int)c, F_SETFL, fcntl((int)c, F_GETFL) & ~O_NONBLOCK);
  timeval tv{3, 0};
#endif
  setsockopt((int)c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof tv);
  // Headers, then as much body as Content-Length says.
  std::string req;
  char buf[4096];
  size_t end = std::string::npos, want = 0;
  while (true) {
    const int n = (int)recv((int)c, buf, sizeof buf, 0);
    if (n <= 0) break;
    req.append(buf, n);
    if (end == std::string::npos && (end = req.find("\r\n\r\n")) != std::string::npos) {
      std::string h = req.substr(0, end);
      for (auto &ch : h) ch = (char)tolower((unsigned char)ch);
      const size_t cl = h.find("content-length:");
      want = cl == std::string::npos ? 0 : (size_t)atol(h.c_str() + cl + 15);
    }
    if (end != std::string::npos && req.size() >= end + 4 + want) break;
    if (req.size() > (1 << 20)) break;
  }
  if (end == std::string::npos) {
    CLOSESOCK((int)c);
    return;
  }
  const size_t sp1 = req.find(' '), sp2 = req.find(' ', sp1 + 1);
  const std::string m = req.substr(0, sp1), target = req.substr(sp1 + 1, sp2 - sp1 - 1);
  method_ = m == "POST" ? HTTP_POST : HTTP_GET;
  const size_t q = target.find('?');
  path_ = target.substr(0, q);
  args_.clear();
  if (q != std::string::npos) {
    std::string qs = target.substr(q + 1);
    size_t a = 0;
    while (a <= qs.size()) {
      size_t b = qs.find('&', a);
      if (b == std::string::npos) b = qs.size();
      const std::string kv = qs.substr(a, b - a);
      const size_t eq = kv.find('=');
      if (!kv.empty()) args_[urlDecode(kv.substr(0, eq))] = eq == std::string::npos ? "" : urlDecode(kv.substr(eq + 1));
      a = b + 1;
    }
  }
  body_ = req.substr(end + 4, want);
  args_["plain"] = body_;
  headers_.clear();
  sent_ = false;
  conn_ = c;
  bool done = false;
  for (auto &r : routes_)
    if (r.uri == path_ && (r.method == HTTP_ANY || r.method == method_)) {
      r.fn();
      done = true;
      break;
    }
  if (!done && notFound_) notFound_();
  if (!sent_) send(404, "text/plain", "");
  CLOSESOCK((int)c);
  conn_ = -1;
}
#endif

String WebServer::arg(const char *name) const {
  auto i = args_.find(name);
  return i == args_.end() ? String() : String(i->second);
}
bool WebServer::hasArg(const char *name) const { return args_.count(name) > 0; }

void WebServer::sendHeader(const String &name, const String &value, bool) {
  headers_ += std::string(name.c_str()) + ": " + value.c_str() + "\r\n";
}

void WebServer::send(int code, const char *type, const String &body) { send_P(code, type, body.c_str(), body.length()); }

void WebServer::send_P(int code, const char *type, const char *data, size_t len) {
#if !defined(__EMSCRIPTEN__)
  if (conn_ < 0 || sent_) return;
  sent_ = true;
  char head[256];
  snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n", code, reason(code),
           type, len);
  const std::string all = std::string(head) + headers_ + "\r\n" + std::string(data, len);
  size_t off = 0;
  while (off < all.size()) {
    const int n = (int)::send((int)conn_, all.data() + off, (int)(all.size() - off), 0);
    if (n <= 0) break;
    off += (size_t)n;
  }
#endif
}
