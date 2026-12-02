// The ESP32's key-value settings store (NVS), for the desktop build: kept in memory and saved
// to one file in the app's settings folder (desk.cpp picks it).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include "Arduino.h"

class Preferences {
 public:
  bool begin(const char *name, bool readOnly = false, const char *partition = nullptr);
  void end();
  bool clear();
  bool remove(const char *key);
  bool isKey(const char *key);
  size_t putBytes(const char *key, const void *value, size_t len);
  size_t getBytes(const char *key, void *buf, size_t maxLen);
  size_t getBytesLength(const char *key);
  size_t putString(const char *key, const char *value);
  size_t putString(const char *key, const String &value) { return putString(key, value.c_str()); }
  String getString(const char *key, const String &def = String());
  size_t getString(const char *key, char *value, size_t maxLen);
#define DESK_PREF_NUM(Name, T)                                         \
  size_t put##Name(const char *key, T v) { return putBytes(key, &v, sizeof v); } \
  T get##Name(const char *key, T def = 0) {                            \
    T v = def;                                                         \
    return getBytesLength(key) == sizeof v && getBytes(key, &v, sizeof v) ? v : def; \
  }
  DESK_PREF_NUM(Char, int8_t)
  DESK_PREF_NUM(UChar, uint8_t)
  DESK_PREF_NUM(Short, int16_t)
  DESK_PREF_NUM(UShort, uint16_t)
  DESK_PREF_NUM(Int, int32_t)
  DESK_PREF_NUM(UInt, uint32_t)
  DESK_PREF_NUM(Long, int32_t)
  DESK_PREF_NUM(ULong, uint32_t)
  DESK_PREF_NUM(Long64, int64_t)
  DESK_PREF_NUM(ULong64, uint64_t)
  DESK_PREF_NUM(Float, float)
  DESK_PREF_NUM(Double, double)
#undef DESK_PREF_NUM
  size_t putBool(const char *key, bool v) { return putUChar(key, v); }
  bool getBool(const char *key, bool def = false) { return getUChar(key, def); }

 private:
  std::string ns_;
  bool open_ = false, readOnly_ = false;
};
