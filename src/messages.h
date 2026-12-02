// Messages sent to the board over ntfy (netbg.h), kept so they can be read again under Letters.
// The newest eight; text is in the screen's encoding (text.h). Only a short header per message
// stays in memory; the text is read from flash when it's opened.
#pragma once
#include <stdint.h>

namespace messages {

constexpr int MAX = 8;
struct Msg {  // as stored, one per key
  uint32_t time;   // when it was sent, Unix time
  char title[26];  // the message's title, or ""
  char text[300];
  uint8_t opened;
};
struct Head {      // what the inbox shows
  uint32_t time;
  char lead[26];   // the title, or how the text starts
  uint8_t opened;
  bool titled;     // lead is the title
};

void begin();
int count();               // 0 is the newest
const Head &head(int i);
const char *text(int i);   // read from flash; good until the next call
void add(uint32_t time, const char *title, const char *text);
void markOpened(int i);
int unread();
int waiting();             // the oldest unopened one, or -1
void clear();              // serial "reset letters"

}  // namespace messages
