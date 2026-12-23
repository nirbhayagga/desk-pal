// The pal out on the computer's desktop, with no window around it: it walks along the taskbar and
// the tops of other windows, hops down, floats up on a balloon, and can be picked up and dropped.
// The ones it lives with can be out with it (mate.h mateSetOut), each in a window of its own.
#pragma once
#include <SDL3/SDL.h>
#include <string>

namespace roam {
constexpr int MAX = 3;                   // the pal and the two it can live with
enum Did { NOTHING, PETTED, OPEN, GO_HOME, SIZED };  // what a click came to
bool start(SDL_Window *from, int size);  // comes out of that window; size: screen pixels for one of its own, 2 to 8 (0: to fit the screen)
void stop();
bool on();
int count();                             // how many are out
extern int clockTop;                     // the see-through part at the top of the clock's window, in screen pixels
int size();
void update(uint64_t now, float dt, bool night, bool letter);
void redraw();                           // its window needs it
Did event(const SDL_Event &e);           // call with every event; NOTHING if it isn't about the pal
void say(const char *s, uint32_t ms, uint32_t delay);  // letters as the screen has them (text.h)
void hearts();
std::string state();                     // for testing
void command(const char *c);             // the same: "drop X Y", "up", "jump"
bool shot(const std::string &path);      // saves its picture with the next frame
}  // namespace roam
