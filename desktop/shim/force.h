// Included ahead of every file of the desktop build (-include). The board's clock and time zone
// come from the ESP32's C library; here they go through desk_*() in shim.cpp instead, so the
// desktop app can set the time without touching the computer's, fast-forward it in scripts, and
// read the board's POSIX time zone strings the same way on Windows, macOS and Linux.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#ifdef __cplusplus
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <random>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#endif
time_t desk_time(time_t *t);
int desk_settimeofday(const struct timeval *tv, const void *tz);
int desk_gettimeofday(struct timeval *tv, void *tz);
struct tm *desk_localtime_r(const time_t *t, struct tm *out);
time_t desk_mktime(struct tm *t);
int desk_setenv(const char *name, const char *value, int overwrite);
void desk_tzset(void);
#ifdef __cplusplus
}
#endif

#ifndef DESK_SHIM_IMPL
#define time(t) desk_time(t)
#define settimeofday desk_settimeofday
#define gettimeofday desk_gettimeofday
#define localtime_r desk_localtime_r
#define mktime desk_mktime
#define setenv desk_setenv
#define tzset desk_tzset
#endif
