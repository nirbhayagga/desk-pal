#include "sound.h"

#include "defaults.h"
#include "settings.h"

#ifdef DESKTOP

#include "../desktop/host.h"

namespace sound {
void begin() {}
void quiet(bool) {}
void stop() {}
void play(Kind k, float, int) {  // letters, messages and hearts have theirs in desk.cpp
  if (k == REMINDER || k == ALARM) host::ring();
}
}  // namespace sound

#else

#include <Arduino.h>
#include <driver/dac_continuous.h>

namespace sound {
namespace {

constexpr int RATE = 22050, CHUNK = 512, VOICES = 4;
constexpr int BUFFERS = 6, BUFFERED = CHUNK * BUFFERS * 1000 / RATE + 1;  // ms
constexpr int AMP_EN = 4;  // the ESP32-32E's amplifier, on while low (the ESP32-2432S028R's is always on)
// The sound comes out of GPIO 26, the DAC's channel 1. Channel 0 is GPIO 25: the touch screen's clock.

struct Note {
  uint16_t at, len;  // ms
  float hz, to;      // slides from hz to `to`
  float vol, decay;  // per second
};
const Note CHIRP_N[] = {{0, 70, 900, 1500, 0.5f, 6}, {90, 90, 1100, 1900, 0.5f, 10}};
const Note SENT_N[] = {{0, 500, 1047, 1047, 0.7f, 7}};
const Note WIN_N[] = {{0, 350, 784, 784, 0.6f, 9}, {90, 350, 988, 988, 0.6f, 9}, {180, 500, 1175, 1175, 0.7f, 7}};
const Note JACKPOT_N[] = {{0, 300, 523, 523, 0.6f, 9},      {90, 300, 659, 659, 0.6f, 9},    {180, 300, 784, 784, 0.6f, 9},
                          {270, 300, 1047, 1047, 0.6f, 9},  {360, 300, 1319, 1319, 0.6f, 9}, {450, 300, 1568, 1568, 0.6f, 9},
                          {560, 900, 2093, 2093, 0.7f, 4}};
const Note HEART_N[] = {{0, 400, 1047, 1047, 0.6f, 7}, {130, 400, 1319, 1319, 0.6f, 7}, {260, 700, 1568, 1568, 0.7f, 5}};
const Note LETTER_N[] = {{0, 600, 784, 784, 0.8f, 7}, {120, 700, 1175, 1175, 0.8f, 6}};  // as on the desktop
const Note REMINDER_N[] = {{0, 450, 1047, 1047, 0.8f, 7}, {220, 450, 784, 784, 0.8f, 7}, {440, 700, 1047, 1047, 0.8f, 5}};
const Note ALARM_N[] = {{0, 260, 1047, 1047, 0.9f, 3},   {170, 260, 1319, 1319, 0.9f, 3}, {340, 420, 1568, 1568, 0.9f, 3},
                        {760, 260, 1047, 1047, 0.9f, 3}, {930, 260, 1319, 1319, 0.9f, 3}, {1100, 600, 1568, 1568, 0.9f, 3}};
struct Tune {
  const Note *n;
  int count;
};
#define TUNE(a) {a, (int)(sizeof(a) / sizeof(a[0]))}
const Tune TUNES[COUNT] = {{nullptr, 0}, TUNE(CHIRP_N), TUNE(SENT_N), TUNE(WIN_N), TUNE(JACKPOT_N), TUNE(HEART_N), TUNE(LETTER_N), TUNE(REMINDER_N), TUNE(ALARM_N)};

portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
bool busy = false, night = false;
volatile bool halt = false;
Kind next = NONE;
float nextPitch = 1;
int nextLevel = 0;

void amp(bool on) {
  if (BOARD_E32) digitalWrite(AMP_EN, on ? LOW : HIGH);
}

float wave(float p) {  // a sine, nearly; p goes 0 to 1
  const float x = 2 * p - 1, y = 4 * x * (1 - fabsf(x));
  return -(0.775f * y + 0.225f * y * fabsf(y));
}

struct Out {
  dac_continuous_handle_t dac;
  uint8_t buf[CHUNK];
  int n = 0;
  bool ok = true;
  float err = 0;  // what rounding to 8 bits left over goes into the next one: less hiss when quiet

  void put(float v) {  // 0 to 255
    const float want = v + err;
    const int s = constrain((int)lroundf(want), 0, 255);
    err = constrain(want - s, -1.0f, 1.0f);
    buf[n++] = s;
    if (n == CHUNK) flush();
  }
  void flush() {
    size_t done;
    if (ok && dac_continuous_write(dac, buf, n, &done, 500) != ESP_OK) ok = false;
    n = 0;
  }
  // The output rests at 0 V and sounds swing around the middle: getting there slowly doesn't click.
  // Nothing here ever pauses: when its buffers run empty the driver can get stuck. Writing BUFFERED ms
  // more means everything before that has been played.
  void ramp(float from, float to, int ms) {
    const int len = RATE / 1000 * ms;
    for (int i = 0; i < len; i++) put(from + (to - from) * i / len);
  }
};

void tune(Out &o, const Tune &t, float pitch, int vol) {
  static const float LEVEL[] = {0, 14, 42, 110};
  const float level = LEVEL[vol & 3];
  struct Voice {
    const Note *n = nullptr;
    int i = 0, len = 0;
    float p = 0, f = 0, slide = 0, env = 0, fall = 0;
  } v[VOICES];
  int k = 0, at = 0, out = RATE / 25;
  for (bool on = true; on && o.ok && out > 0; at++) {
    if (halt) out--;  // stopped: away in 40 ms
    while (k < t.count && at >= t.n[k].at * (RATE / 1000.0f)) {  // the next note takes the oldest voice
      Voice &w = v[k % VOICES];
      w = Voice();
      w.n = &t.n[k++];
      w.len = w.n->len * RATE / 1000;
      w.f = w.n->hz * pitch / RATE;
      w.slide = (w.n->to - w.n->hz) * pitch / RATE / w.len;
      w.env = w.n->vol;
      w.fall = expf(-w.n->decay / RATE);
    }
    on = k < t.count;
    float s = 0;
    for (Voice &w : v) {
      if (!w.n) continue;
      on = true;
      const int left = w.len - w.i;
      const float edge = min(1.0f, min(w.i, left) / 60.0f);  // in and out over 3 ms
      s += w.env * edge * (wave(w.p) + 0.25f * wave(w.p * 2 - (w.p >= 0.5f)));
      w.p += w.f;
      if (w.p >= 1) w.p -= 1;
      w.f += w.slide;
      w.env *= w.fall;
      if (++w.i >= w.len) w.n = nullptr;
    }
    o.put(128 + constrain(s * level * out / (RATE / 25), -127.0f, 127.0f));
  }
}

void task(void *) {
  dac_continuous_config_t c = {};
  c.chan_mask = DAC_CHANNEL_MASK_CH1;
  c.desc_num = BUFFERS;
  c.buf_size = CHUNK * 2;  // each sample takes two bytes there
  c.freq_hz = RATE;
  c.clk_src = DAC_DIGI_CLK_SRC_DEFAULT;
  c.chan_mode = DAC_CHANNEL_MODE_SIMUL;
  Out o;
  const bool up = dac_continuous_new_channels(&c, &o.dac) == ESP_OK;  // not enough memory right now: no sound
  if (up) o.ok = dac_continuous_enable(o.dac) == ESP_OK;
  const uint32_t from = millis();
  if (up && o.ok) {
    o.ramp(0, 128, 40);
    o.ramp(128, 128, BUFFERED);
    amp(true);  // to silence
  }
  for (;;) {
    portENTER_CRITICAL(&mux);
    const Kind k = next;
    const float pitch = nextPitch;
    const int vol = nextLevel;
    next = NONE;
    halt = false;
    portEXIT_CRITICAL(&mux);
    if (k == NONE) break;
    if (up && o.ok) tune(o, TUNES[k], pitch, vol);
  }
  if (up) {
    if (o.ok) {
      o.ramp(128, 128, BUFFERED + CHUNK * 1000 / RATE + 1);  // and the piece still in o.buf
      amp(false);
      o.ramp(128, 0, 40);
      o.ramp(0, 0, BUFFERED + CHUNK * 1000 / RATE + 1);
    }
    dac_continuous_disable(o.dac);
    dac_continuous_del_channels(o.dac);
  }
  amp(false);
  Serial.printf("sound: %s, %lu ms, stack left %u\n", up && o.ok ? "played" : "no luck", (unsigned long)(millis() - from), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  portENTER_CRITICAL(&mux);
  const Kind late = next;  // one that came while it was finishing
  if (late == NONE) busy = false;
  portEXIT_CRITICAL(&mux);
  if (late != NONE && xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 2, nullptr, 1) != pdPASS) busy = false;
  vTaskDelete(nullptr);
}

}  // namespace

void begin() {
  if (BOARD_E32) pinMode(AMP_EN, OUTPUT);
  amp(false);
}

void quiet(bool n) { night = n; }

void stop() {
  portENTER_CRITICAL(&mux);
  next = NONE;
  halt = busy;
  portEXIT_CRITICAL(&mux);
}

void play(Kind k, float pitch, int level) {
  if (level < 0) level = cfg.sound;
  if (!cfg.speaker || k == NONE || k >= COUNT || level == SND_OFF || (night && k < REMINDER)) return;
  portENTER_CRITICAL(&mux);
  const bool start = !busy;
  if (start || (k != CHIRP && k >= next)) {
    next = k;
    nextPitch = pitch;
    nextLevel = level;
  }
  busy = true;
  portEXIT_CRITICAL(&mux);
  if (start && xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 2, nullptr, 1) != pdPASS) busy = false;
}

}  // namespace sound

#endif
