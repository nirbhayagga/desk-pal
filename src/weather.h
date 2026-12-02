// The weather, from Open-Meteo (no key needed). Fetched on the network task (netbg.h), handed
// to the main loop whole.
#pragma once

struct Weather {
  bool ok = false;     // current conditions
  float temp = 0, gust = 0;
  int code = 0;
  bool daily = false;  // today [0] and tomorrow [1]
  float hi[2] = {0, 0}, lo[2] = {0, 0};
  int rain[2] = {-1, -1};            // chance of rain in percent, -1 if unknown
  int sunrise = 390, sunset = 1050;  // minutes after midnight, today
  int dayCode = -1;                  // today's worst weather
  float uvMax = 0, gustMax = 0;
};

// Blocks for up to a few seconds. Fills w from scratch; false if the city isn't set or it failed.
bool weatherFetch(Weather &w, const char *lat, const char *lon, bool fahrenheit);
