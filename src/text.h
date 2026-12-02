// The screen's built-in font is code page 437: plain English letters plus the accented ones
// Spanish uses. Text typed on a phone (names, messages) arrives as UTF-8 and is converted here.
#pragma once
#include <stddef.h>

// UTF-8 -> what the screen can draw. Curly quotes and dashes are straightened, hearts become
// "<3", and anything else it can't draw (emoji) is left out. Always ends the string.
void toScreen(const char *utf8, char *out, size_t n);
// And back, for showing saved names on the phone page.
void toUtf8(const char *screen, char *out, size_t n);
