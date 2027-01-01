// The network task: weather and messages (ntfy) are fetched on the other core, so the clock and
// the pet never wait on the network. The main loop asks for things and collects the results.
//
// An HTTPS request needs about 70 KB at its peak (mbedtls's two 16 KB record buffers, and checking
// the certificate chain), more than is free while the screen's 60 KB band buffer exists. So for
// those, the task asks to borrow it: the main loop frees the buffer, waits (the screen holds its
// last frame, a second or two), and makes it again. Plain-HTTP servers don't need it.
#pragma once
#include <stdint.h>
#include "weather.h"

namespace netbg {

struct Incoming {    // a message from the ntfy topic
  uint32_t time;
  char title[48];    // UTF-8, as sent
  char text[420];
};

void begin();
void pause(bool on);              // while an update downloads (both would want the memory)
bool idle();                      // nothing on the network right now (after pause, wait for this)
void quiet(bool night);           // at night it looks for messages less often, and soon after
bool wantsMemory();               // waiting to borrow the screen buffer for an HTTPS request
void lendMemory(uint32_t maxMs);  // call with the buffer freed: returns when the request is done
void askWeather();                // fetch it soon; the answer comes through weather()
bool weather(Weather &out, bool &ok);  // true once per answer; ok: it worked
bool message(Incoming &out);      // the next new message, if one came
void sendHeart(const char *from); // to the reply topic
void sendNote(const char *from, const char *text);  // a short note, to the reply topic
bool heartSent(bool &ok);         // true once per heart or note, when it went out (or didn't)
bool messagesOn();                // a server and a topic are set

}  // namespace netbg
