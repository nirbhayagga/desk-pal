// The parts of the Arduino core the firmware uses, for the desktop build.
#pragma once
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <cmath>
#include <string>

using std::abs;
using std::max;
using std::min;
typedef uint8_t byte;

#define PI 3.1415926535897932384626433832795
#define HIGH 1
#define LOW 0
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#define sq(x) ((x) * (x))
#define radians(deg) ((deg) * (PI / 180.0))
#define degrees(rad) ((rad) * (180.0 / PI))
#define PROGMEM
#define pgm_read_byte(a) (*(const uint8_t *)(a))
#define IRAM_ATTR

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void yield();
long random(long howbig);
long random(long howsmall, long howbig);
void randomSeed(unsigned long seed);
long map(long x, long in_min, long in_max, long out_min, long out_max);

void pinMode(int pin, int mode);
void digitalWrite(int pin, int value);
int digitalRead(int pin);
int analogRead(int pin);
bool ledcAttach(int pin, uint32_t freq, uint8_t bits);
bool ledcWrite(int pin, uint32_t duty);

class String {
 public:
  String() {}
  String(const char *s) : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  String(char c) : s_(1, c) {}
  String(int v) : s_(std::to_string(v)) {}
  String(unsigned v) : s_(std::to_string(v)) {}
  String(long v) : s_(std::to_string(v)) {}
  String(unsigned long v) : s_(std::to_string(v)) {}
  String(float v, int places = 2) { fmt(v, places); }
  String(double v, int places = 2) { fmt(v, places); }
  const char *c_str() const { return s_.c_str(); }
  unsigned length() const { return (unsigned)s_.size(); }
  bool isEmpty() const { return s_.empty(); }
  String &operator+=(const String &o) { s_ += o.s_; return *this; }
  String &operator+=(const char *o) { s_ += o ? o : ""; return *this; }
  String &operator+=(char c) { s_ += c; return *this; }
  friend String operator+(const String &a, const String &b) { return String(a.s_ + b.s_); }
  friend String operator+(const String &a, const char *b) { return String(a.s_ + (b ? b : "")); }
  friend String operator+(const char *a, const String &b) { return String((a ? a : "") + b.s_); }
  bool operator==(const String &o) const { return s_ == o.s_; }
  bool operator==(const char *o) const { return s_ == (o ? o : ""); }
  bool operator!=(const String &o) const { return s_ != o.s_; }
  char operator[](unsigned i) const { return i < s_.size() ? s_[i] : 0; }
  int indexOf(char c) const { auto i = s_.find(c); return i == std::string::npos ? -1 : (int)i; }
  String substring(unsigned a, unsigned b = 0xFFFFFFFF) const { return a >= s_.size() ? String() : String(s_.substr(a, b == 0xFFFFFFFF ? std::string::npos : b - a)); }
  int toInt() const { return atoi(s_.c_str()); }
  float toFloat() const { return (float)atof(s_.c_str()); }
  void trim();
  bool startsWith(const char *p) const { return s_.compare(0, strlen(p), p) == 0; }
  bool endsWith(const char *p) const { const size_t n = strlen(p); return s_.size() >= n && s_.compare(s_.size() - n, n, p) == 0; }
  void remove(unsigned i, unsigned n = 0xFFFFFFFF) { if (i < s_.size()) s_.erase(i, n == 0xFFFFFFFF ? std::string::npos : n); }
  void toLowerCase() { for (auto &c : s_) c = (char)tolower((unsigned char)c); }
  void reserve(unsigned n) { s_.reserve(n); }
  using const_iterator = std::string::const_iterator;  // ArduinoJson reads anything with these
  const_iterator begin() const { return s_.begin(); }
  const_iterator end() const { return s_.end(); }
  // ArduinoJson writes into anything with these two.
  void push_back(char c) { s_ += c; }
  String &append(const char *s) { s_ += s; return *this; }
  String &append(const char *s, size_t n) { s_.append(s, n); return *this; }
  void clear() { s_.clear(); }

 private:
  void fmt(double v, int places) {
    char b[48];
    snprintf(b, sizeof b, "%.*f", places, v);
    s_ = b;
  }
  std::string s_;
};

// Serial: written to standard output; read from what the desktop app feeds it (its console,
// or a script).
class HardwareSerial {
 public:
  void begin(unsigned long) {}
  void setRxBufferSize(size_t) {}
  void updateBaudRate(unsigned long) {}
  int available();
  int read();
  void flush() { fflush(stdout); }
  size_t write(uint8_t c);
  size_t write(const uint8_t *b, size_t n);
  size_t print(const char *s);
  size_t print(const String &s) { return print(s.c_str()); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(int v) { return printf("%d", v); }
  size_t print(unsigned v) { return printf("%u", v); }
  size_t print(long v) { return printf("%ld", v); }
  size_t print(unsigned long v) { return printf("%lu", v); }
  size_t print(double v, int places = 2) { return printf("%.*f", places, v); }
  size_t println() { return print("\n"); }
  template <typename T>
  size_t println(const T &v) { return print(v) + print("\n"); }
  size_t printf(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
  operator bool() const { return true; }
};
extern HardwareSerial Serial;

class EspClass {
 public:
  uint32_t getFreeHeap() { return 120000; }
  uint32_t getMaxAllocHeap() { return 100000; }
  uint64_t getEfuseMac() { return 0x24D7EB0000ULL; }
  void restart();
};
extern EspClass ESP;

bool getLocalTime(struct tm *info, uint32_t ms = 5000);
void configTime(long gmtOffset, int dstOffset, const char *s1, const char *s2 = nullptr, const char *s3 = nullptr);
void configTzTime(const char *tz, const char *s1, const char *s2 = nullptr, const char *s3 = nullptr);
