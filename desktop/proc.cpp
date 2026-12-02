#include "proc.h"

#include <stdio.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <random>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <sys/wait.h>
#endif

namespace proc {

std::string tempPath(const char *suffix) {
  static std::atomic<unsigned> n{0};
  static const unsigned salt = std::random_device{}();
  char name[64];
  snprintf(name, sizeof name, "desk-pal-%08x-%u%s", salt, n++, suffix);
  std::error_code ec;
  return (std::filesystem::temp_directory_path(ec) / name).string();
}

#if defined(__EMSCRIPTEN__)
bool available() { return false; }
int run(const std::vector<std::string> &, std::string &) { return -1; }

#elif defined(_WIN32)
bool available() { return true; }

static std::wstring wide(const std::string &s) {
  std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], (int)w.size());
  w.resize(w.size() - 1);
  return w;
}

static std::wstring quote(const std::wstring &a) {  // CommandLineToArgvW's rules
  if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
  std::wstring q = L"\"";
  size_t slashes = 0;
  for (wchar_t c : a) {
    if (c == L'\\') {
      slashes++;
      continue;
    }
    q.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
    slashes = 0;
    q += c;
  }
  q.append(slashes * 2, L'\\');
  return q + L"\"";
}

int run(const std::vector<std::string> &args, std::string &out) {
  out.clear();
  std::wstring cmd;
  for (const auto &a : args) cmd += (cmd.empty() ? L"" : L" ") + quote(wide(a));
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  HANDLE rd, wr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = wr;
  si.hStdError = wr;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    CloseHandle(rd);
    CloseHandle(wr);
    return -1;
  }
  CloseHandle(wr);
  char buf[4096];
  DWORD n;
  while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) out.append(buf, n);
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return (int)code;
}

#else
bool available() { return true; }

int run(const std::vector<std::string> &args, std::string &out) {
  out.clear();
  std::string cmd;
  for (const auto &a : args) {  // single quotes: the shell leaves everything inside alone
    std::string q = "'";
    for (char c : a) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
    cmd += (cmd.empty() ? "" : " ") + q + "'";
  }
  cmd += " 2>/dev/null";
  FILE *p = popen(cmd.c_str(), "r");
  if (!p) return -1;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
  const int st = pclose(p);
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
#endif

}  // namespace proc
