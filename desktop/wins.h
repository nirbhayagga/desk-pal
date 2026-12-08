// Where the other programs' windows are, so the pal can walk along the tops of them (roam.cpp).
// Only their edges are asked for: never a title or what's in them.
#pragma once
#include <SDL3/SDL.h>
#include <stdint.h>
#include <vector>

namespace wins {
struct Win {
  uint64_t id;
  SDL_Rect r;  // in the same coordinates as SDL_SetWindowPosition
  bool mine;   // the clock's own
};
void start();
void stop();
void list(std::vector<Win> &out);     // the visible ones, the frontmost first; empty where the system doesn't tell
}  // namespace wins
