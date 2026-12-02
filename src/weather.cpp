#include "weather.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>

namespace {
int minutesOf(const char *iso) {  // "2026-11-27T06:31" -> 391
  int h, m;
  return iso && sscanf(iso, "%*d-%*d-%*dT%d:%d", &h, &m) == 2 ? h * 60 + m : -1;
}
}  // namespace

bool weatherFetch(Weather &w, const char *lat, const char *lon, bool fahrenheit) {
  if (!lat[0] || !lon[0]) return false;  // no city set yet
  HTTPClient http;
  http.setTimeout(5000);
  http.useHTTP10(true);  // no chunked encoding: the JSON is read straight off the connection
  http.begin(String("http://api.open-meteo.com/v1/forecast?latitude=") + lat + "&longitude=" + lon +
             "&current=temperature_2m,weather_code,wind_gusts_10m"
             "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max,sunrise,sunset,"
             "weather_code,uv_index_max,wind_gusts_10m_max"
             "&timezone=auto&forecast_days=2" +
             (fahrenheit ? "&temperature_unit=fahrenheit&wind_speed_unit=mph" : ""));
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("weather: HTTP %d\n", status);
    http.end();
    return false;
  }
  JsonDocument filter;  // only what's used, so the rest isn't kept
  filter["current"] = true;
  filter["daily"] = true;
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (err) return false;
  JsonObject cur = doc["current"];
  if (cur.isNull()) return false;
  w = Weather();
  w.temp = cur["temperature_2m"] | 0.0f;
  w.code = cur["weather_code"] | 0;
  w.gust = cur["wind_gusts_10m"] | 0.0f;
  w.ok = true;
  JsonObject daily = doc["daily"];
  if (!daily.isNull()) {
    for (int d = 0; d < 2; d++) {
      w.hi[d] = daily["temperature_2m_max"][d] | 0.0f;
      w.lo[d] = daily["temperature_2m_min"][d] | 0.0f;
      w.rain[d] = daily["precipitation_probability_max"][d] | -1;
    }
    w.dayCode = daily["weather_code"][0] | -1;
    w.uvMax = daily["uv_index_max"][0] | 0.0f;
    w.gustMax = daily["wind_gusts_10m_max"][0] | 0.0f;
    const int sr = minutesOf(daily["sunrise"][0]), ss = minutesOf(daily["sunset"][0]);
    if (sr > 0) w.sunrise = sr;
    if (ss > 0) w.sunset = ss;
    w.daily = true;
  }
  Serial.printf("weather: %.1f, code %d, today %.0f/%.0f rain %d%%, gusts %.0f, uv %.1f, sun %d-%d\n", w.temp, w.code, w.hi[0],
                w.lo[0], w.rain[0], w.gustMax, w.uvMax, w.sunrise, w.sunset);
  return true;
}
