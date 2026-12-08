// Windows and macOS just say. X11 says too. Wayland doesn't let a program see other windows, but
// KDE's window manager runs small scripts: ours sends the windows' edges to this app over D-Bus. On
// other Wayland desktops only X11 programs show up, and the pal mostly keeps to the taskbar.
#include "wins.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

static BOOL CALLBACK each(HWND h, LPARAM p) {
  auto &out = *(std::vector<wins::Win> *)p;
  DWORD pid = 0, cloaked = 0;
  GetWindowThreadProcessId(h, &pid);
  if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
  if (GetWindowLongPtrW(h, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;
  if (DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked) == S_OK && cloaked) return TRUE;  // another desktop, or a sleeping store app
  if (!GetWindowTextLengthW(h)) return TRUE;
  wchar_t c[32] = L"";
  GetClassNameW(h, c, 32);
  if (!wcscmp(c, L"Progman") || !wcscmp(c, L"WorkerW")) return TRUE;  // the desktop itself
  RECT r;
  if (DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r) != S_OK && !GetWindowRect(h, &r)) return TRUE;
  out.push_back({(uint64_t)(uintptr_t)h, {(int)r.left, (int)r.top, (int)(r.right - r.left), (int)(r.bottom - r.top)}, pid == GetCurrentProcessId()});
  return TRUE;
}

void wins::start() {}
void wins::stop() {}
void wins::list(std::vector<Win> &out) {
  out.clear();
  EnumWindows(each, (LPARAM)&out);  // front to back
}

#elif defined(__APPLE__)

#include <ApplicationServices/ApplicationServices.h>
#include <unistd.h>

void wins::start() {}
void wins::stop() {}
void wins::list(std::vector<Win> &out) {
  out.clear();
  CFArrayRef a = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
  if (!a) return;
  auto num = [](CFDictionaryRef d, CFStringRef k) {
    long long v = 0;
    CFNumberRef n = (CFNumberRef)CFDictionaryGetValue(d, k);
    if (n) CFNumberGetValue(n, kCFNumberLongLongType, &v);
    return v;
  };
  for (CFIndex i = 0; i < CFArrayGetCount(a); i++) {
    CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(a, i);
    if (num(d, kCGWindowLayer) != 0) continue;  // the pal and the menus are above that
    CGRect r;
    CFDictionaryRef b = (CFDictionaryRef)CFDictionaryGetValue(d, kCGWindowBounds);
    if (!b || !CGRectMakeWithDictionaryRepresentation(b, &r)) continue;
    out.push_back({(uint64_t)num(d, kCGWindowNumber), {(int)r.origin.x, (int)r.origin.y, (int)r.size.width, (int)r.size.height}, num(d, kCGWindowOwnerPID) == getpid()});
  }
  CFRelease(a);
}

#elif defined(__linux__)

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

// Both libraries are found while running, like SDL does it, so building needs neither's headers.
namespace {

// ---- X11 ----

typedef unsigned long XID, Atom;
typedef struct _XDisplay Display;
struct X {
  void *lib = nullptr;
  Display *d = nullptr;
  Atom stacking = 0, extents = 0, pid = 0, desktop = 0, current = 0, state = 0, hidden = 0, type = 0, normal = 0, dialog = 0;
  Atom (*InternAtom)(Display *, const char *, int);
  int (*GetWindowProperty)(Display *, XID, Atom, long, long, int, Atom, Atom *, int *, unsigned long *, unsigned long *, unsigned char **);
  int (*GetGeometry)(Display *, XID, XID *, int *, int *, unsigned *, unsigned *, unsigned *, unsigned *);
  int (*TranslateCoordinates)(Display *, XID, XID, int, int, int *, int *, XID *);
  XID (*DefaultRootWindow)(Display *);
  int (*Free)(void *);
  int (*Sync)(Display *, int);
  void *(*SetErrorHandler)(int (*)(Display *, void *));
  Display *(*OpenDisplay)(const char *);
  int (*CloseDisplay)(Display *);
} x;

template <class F>
bool sym(void *lib, F &f, const char *name) {
  f = (F)dlsym(lib, name);
  return f != nullptr;
}

bool xOpen() {
  if (x.d) return true;
  if (!x.lib) x.lib = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
  if (!x.lib || !sym(x.lib, x.InternAtom, "XInternAtom") || !sym(x.lib, x.GetWindowProperty, "XGetWindowProperty") ||
      !sym(x.lib, x.GetGeometry, "XGetGeometry") || !sym(x.lib, x.TranslateCoordinates, "XTranslateCoordinates") ||
      !sym(x.lib, x.DefaultRootWindow, "XDefaultRootWindow") || !sym(x.lib, x.Free, "XFree") || !sym(x.lib, x.Sync, "XSync") ||
      !sym(x.lib, x.SetErrorHandler, "XSetErrorHandler") || !sym(x.lib, x.OpenDisplay, "XOpenDisplay") || !sym(x.lib, x.CloseDisplay, "XCloseDisplay"))
    return false;
  x.d = x.OpenDisplay(nullptr);  // a connection of our own
  if (!x.d) return false;
  x.stacking = x.InternAtom(x.d, "_NET_CLIENT_LIST_STACKING", 0);
  x.extents = x.InternAtom(x.d, "_NET_FRAME_EXTENTS", 0);
  x.pid = x.InternAtom(x.d, "_NET_WM_PID", 0);
  x.desktop = x.InternAtom(x.d, "_NET_WM_DESKTOP", 0);
  x.current = x.InternAtom(x.d, "_NET_CURRENT_DESKTOP", 0);
  x.state = x.InternAtom(x.d, "_NET_WM_STATE", 0);
  x.hidden = x.InternAtom(x.d, "_NET_WM_STATE_HIDDEN", 0);
  x.type = x.InternAtom(x.d, "_NET_WM_WINDOW_TYPE", 0);
  x.normal = x.InternAtom(x.d, "_NET_WM_WINDOW_TYPE_NORMAL", 0);
  x.dialog = x.InternAtom(x.d, "_NET_WM_WINDOW_TYPE_DIALOG", 0);
  return true;
}

std::vector<unsigned long> xProp(XID w, Atom a) {
  std::vector<unsigned long> v;
  Atom type = 0;
  int format = 0;
  unsigned long n = 0, more = 0;
  unsigned char *data = nullptr;
  if (x.GetWindowProperty(x.d, w, a, 0, 4096, 0, 0, &type, &format, &n, &more, &data) == 0 && data && format == 32)
    v.assign((unsigned long *)data, (unsigned long *)data + n);
  if (data) x.Free(data);
  return v;
}

int ignoreError(Display *, void *) { return 0; }  // a window that closed while we asked about it

void xList(std::vector<wins::Win> &out) {
  static std::vector<wins::Win> kept;
  static uint64_t next = 0;
  if (SDL_GetTicks() < next) {  // it takes a lot of asking
    out = kept;
    return;
  }
  next = SDL_GetTicks() + 150;
  if (!xOpen()) return;
  void *old = x.SetErrorHandler(ignoreError);
  const XID root = x.DefaultRootWindow(x.d);
  const auto all = xProp(root, x.stacking);
  const auto cur = xProp(root, x.current);
  for (auto it = all.rbegin(); it != all.rend(); ++it) {  // it lists them back to front
    const XID w = *it;
    const auto pid = xProp(w, x.pid), desk = xProp(w, x.desktop), state = xProp(w, x.state), type = xProp(w, x.type);
    if (!desk.empty() && !cur.empty() && (desk[0] & 0xFFFFFFFF) != 0xFFFFFFFF && desk[0] != cur[0]) continue;
    bool hidden = false;
    for (unsigned long s : state) hidden |= s == x.hidden;
    if (hidden || (!type.empty() && type[0] != x.normal && type[0] != x.dialog)) continue;
    XID r, child;
    int gx, gy, rx = 0, ry = 0;
    unsigned gw = 0, gh = 0, bw, depth;
    if (!x.GetGeometry(x.d, w, &r, &gx, &gy, &gw, &gh, &bw, &depth) || !x.TranslateCoordinates(x.d, w, root, 0, 0, &rx, &ry, &child)) continue;
    SDL_Rect q{rx, ry, (int)gw, (int)gh};
    const auto e = xProp(w, x.extents);  // the title bar: left, right, top, bottom
    if (e.size() == 4) q.x -= (int)e[0], q.y -= (int)e[2], q.w += (int)(e[0] + e[1]), q.h += (int)(e[2] + e[3]);
    out.push_back({(uint64_t)w, q, !pid.empty() && pid[0] == (unsigned long)getpid()});
  }
  kept = out;
  x.Sync(x.d, 0);
  x.SetErrorHandler((int (*)(Display *, void *))old);
}

// ---- KDE on Wayland ----

const char NAME[] = "desk.pal.Windows";

// Sends "width,height;id,mine,x,y,w,h;..." when anything moved. It stops by itself if nobody answers (the
// app crashed), and the app takes it out again when it's done.
const char SCRIPT[] = R"JS(var last = "", missed = 0, pid = @PID@;
var timer = new QTimer();
function send() {
  var v = workspace.virtualScreenSize, s = v.width + "," + v.height, l = workspace.stackingOrder;
  for (var i = l.length - 1; i >= 0; i--) {
    var w = l[i], g = w.frameGeometry;
    if (!(w.normalWindow || w.dialog) || w.minimized) continue;
    if (w.desktops.length && w.desktops.indexOf(workspace.currentDesktop) < 0) continue;
    s += ";" + w.internalId + "," + (w.pid === pid ? 1 : 0) + "," + Math.round(g.x) + "," + Math.round(g.y) + "," + Math.round(g.width) + "," + Math.round(g.height);
  }
  if (s === last) return;
  last = s;
  if (++missed > 50) { timer.stop(); return; }
  callDBus("desk.pal.Windows", "/", "desk.pal.Windows", "set", s, function () { missed = 0; });
}
function watch(w) { w.frameGeometryChanged.connect(send); }
workspace.stackingOrder.forEach(watch);
workspace.windowAdded.connect(watch);
timer.interval = 200;
timer.timeout.connect(send);
timer.start();
send();
)JS";

struct DBusError {
  const char *name, *message;
  unsigned bits;
  void *pad;
};
struct Bus {
  void *lib = nullptr;
  void (*error_init)(DBusError *);
  void (*error_free)(DBusError *);
  void *(*bus_get_private)(int, DBusError *);
  void (*set_exit)(void *, unsigned);
  int (*request_name)(void *, const char *, unsigned, DBusError *);
  unsigned (*read_write)(void *, int);
  void *(*pop)(void *);
  unsigned (*is_call)(void *, const char *, const char *);
  unsigned (*get_args)(void *, DBusError *, int, ...);
  void *(*new_return)(void *);
  void *(*new_call)(const char *, const char *, const char *, const char *);
  unsigned (*append_args)(void *, int, ...);
  void *(*send_block)(void *, void *, int, DBusError *);
  unsigned (*send)(void *, void *, uint32_t *);
  void (*flush)(void *);
  void (*unref)(void *);
  void (*close)(void *);
  void (*conn_unref)(void *);
  bool load() {
    if (!lib) lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    return lib && sym(lib, error_init, "dbus_error_init") && sym(lib, error_free, "dbus_error_free") && sym(lib, bus_get_private, "dbus_bus_get_private") &&
           sym(lib, set_exit, "dbus_connection_set_exit_on_disconnect") && sym(lib, request_name, "dbus_bus_request_name") &&
           sym(lib, read_write, "dbus_connection_read_write") && sym(lib, pop, "dbus_connection_pop_message") &&
           sym(lib, is_call, "dbus_message_is_method_call") && sym(lib, get_args, "dbus_message_get_args") &&
           sym(lib, new_return, "dbus_message_new_method_return") && sym(lib, new_call, "dbus_message_new_method_call") &&
           sym(lib, append_args, "dbus_message_append_args") && sym(lib, send_block, "dbus_connection_send_with_reply_and_block") &&
           sym(lib, send, "dbus_connection_send") && sym(lib, flush, "dbus_connection_flush") && sym(lib, unref, "dbus_message_unref") &&
           sym(lib, close, "dbus_connection_close") && sym(lib, conn_unref, "dbus_connection_unref");
  }
} bus;
constexpr int STR = 's', INT = 'i', BOOL = 'b', END = 0;

std::thread listener;
std::atomic<bool> listening{false}, kde{false};
std::mutex mu;
std::string told;  // the script's last message

// A call to KWin; with INT or BOOL in `want`, its answer.
bool kwin(void *c, const char *path, const char *iface, const char *method, const char *a, const char *b, int want, int *answer) {
  void *m = bus.new_call("org.kde.KWin", path, iface, method);
  if (!m) return false;
  if (a && b) bus.append_args(m, STR, &a, STR, &b, END);
  else if (a) bus.append_args(m, STR, &a, END);
  DBusError e;
  bus.error_init(&e);
  void *r = bus.send_block(c, m, 3000, &e);
  bus.unref(m);
  if (!r) {
    bus.error_free(&e);
    return false;
  }
  bool ok = true;
  if (want) {
    ok = bus.get_args(r, &e, want, answer, END);
    if (!ok) bus.error_free(&e);
  }
  bus.unref(r);
  return ok;
}

void listen() {
  DBusError e;
  bus.error_init(&e);
  void *c = bus.bus_get_private(0 /* the session's */, &e);
  if (!c) {
    bus.error_free(&e);
    return;
  }
  bus.set_exit(c, 0);
  bus.request_name(c, NAME, 4 /* don't wait for it */, &e);
  const char *dir = getenv("XDG_RUNTIME_DIR");  // only this user can write there: KWin runs what's in the file
  const std::string file = std::string(dir ? dir : "") + "/desk-pal-" + std::to_string((int)getpid()) + ".js";
  int id = -1, was = 0;
  if (FILE *f = dir ? fopen(file.c_str(), "w") : nullptr) {
    std::string s = SCRIPT;
    const size_t at = s.find("@PID@");
    s.replace(at, 5, std::to_string((int)getpid()));
    fputs(s.c_str(), f);
    fclose(f);
    kwin(c, "/Scripting", "org.kde.kwin.Scripting", "unloadScript", "desk-pal", nullptr, BOOL, &was);  // one left by a crash
    if (kwin(c, "/Scripting", "org.kde.kwin.Scripting", "loadScript", file.c_str(), "desk-pal", INT, &id) && id >= 0)
      kde = kwin(c, ("/Scripting/Script" + std::to_string(id)).c_str(), "org.kde.kwin.Script", "run", nullptr, nullptr, 0, nullptr);
  }
  while (listening && kde && bus.read_write(c, 100)) {
    while (void *m = bus.pop(c)) {
      const char *s = nullptr;
      if (bus.is_call(m, NAME, "set") && bus.get_args(m, &e, STR, &s, END) && s) {
        std::lock_guard<std::mutex> l(mu);
        told = s;
      }
      if (void *r = bus.is_call(m, NAME, "set") ? bus.new_return(m) : nullptr) {
        bus.send(c, r, nullptr);
        bus.unref(r);
      }
      bus.unref(m);
    }
  }
  if (id >= 0) kwin(c, "/Scripting", "org.kde.kwin.Scripting", "unloadScript", "desk-pal", nullptr, BOOL, &was);
  remove(file.c_str());
  kde = false;
  bus.flush(c);
  bus.close(c);
  bus.conn_unref(c);
}

bool kdeList(std::vector<wins::Win> &out) {
  std::string s;
  {
    std::lock_guard<std::mutex> l(mu);
    s = told;
  }
  int vw = 0, vh = 0;
  if (!kde || sscanf(s.c_str(), "%d,%d", &vw, &vh) != 2 || vw <= 0) return false;
  // With a scaled screen, KWin counts in scaled units and X11 programs (us) may not: compare the widths.
  SDL_Rect all{};
  int n = 0;
  SDL_DisplayID *d = SDL_GetDisplays(&n);
  for (int i = 0; i < n; i++) {
    SDL_Rect r;
    if (SDL_GetDisplayBounds(d[i], &r)) i ? (void)SDL_GetRectUnion(&all, &r, &all) : (void)(all = r);
  }
  SDL_free(d);
  const double k = all.w > 0 ? (double)all.w / vw : 1;
  for (size_t p = s.find(';'); p != std::string::npos; p = s.find(';', p + 1)) {
    char id[64];
    int m, a, b, c, e;
    if (sscanf(s.c_str() + p + 1, "%63[^,],%d,%d,%d,%d,%d", id, &m, &a, &b, &c, &e) != 6) continue;
    out.push_back({std::hash<std::string>()(id), {(int)(a * k), (int)(b * k), (int)(c * k), (int)(e * k)}, m != 0});
  }
  return true;
}

}  // namespace

void wins::start() {
  const char *de = getenv("XDG_CURRENT_DESKTOP"), *way = getenv("WAYLAND_DISPLAY");
  if (listening || !way || !de || !strstr(de, "KDE") || !bus.load()) return;
  listening = true;
  listener = std::thread(listen);
}

void wins::stop() {
  listening = false;
  if (listener.joinable()) listener.join();
  if (x.d) x.CloseDisplay(x.d);
  x.d = nullptr;
}

void wins::list(std::vector<Win> &out) {
  out.clear();
  if (!kdeList(out)) xList(out);
}

#else

void wins::start() {}
void wins::stop() {}
void wins::list(std::vector<Win> &out) { out.clear(); }

#endif
