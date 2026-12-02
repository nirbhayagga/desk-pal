// Dishes and drinks to serve from the menu, and cravings: now and then a pet wants one thing in
// particular (a thought bubble shows it, and it gets a heart in the menu). Serving it makes the
// pet extra happy; ignoring it costs nothing, it just passes.
#pragma once
#include <stdint.h>
#include <time.h>
#include "draw.h"

enum FoodKind : uint8_t { FOOD_DISH, FOOD_DRINK };
enum FoodTag : uint8_t { FT_MEX = 1, FT_INDIAN = 2, FT_COLD = 4, FT_HOT = 8, FT_FIZZ = 16 };
struct FoodItem {
  const char *label;  // on the menu
  const char *name;   // in a sentence ("Mmm, butter chicken!")
  PropId icon;
  FoodKind kind;
  uint8_t tags;
};

int foodCount();
const FoodItem &food(int i);
int foodIndex(FoodKind k, int n);  // the n-th dish or drink, or -1
int foodKindCount(FoodKind k);
int foodSoda();  // the drink that soda time pours

// Call once a minute. culture: today's HOL_* holiday groups (more of those dishes).
void cravingsUpdate(uint32_t now, bool awake, bool hot, bool cold, uint8_t culture);
int craving();                    // what the pet wants right now, or -1
bool cravingBubble(uint32_t now);  // time to show the thought bubble
bool cravingServed(int item, uint32_t now);  // that was it (and it's satisfied now)
void cravingSet(int item, uint32_t now);     // serial "crave 3" / "crave -1"
