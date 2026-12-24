#include "food.h"

#include <Arduino.h>
#include "defaults.h"
#include "pack.h"
#include "settings.h"

namespace {

const FoodItem ITEMS[] = {
    {"Sushi", "sushi", PROP_D_SUSHI, FOOD_DISH, 0},
    {"Tacos", "tacos", PROP_D_TACOS, FOOD_DISH, FT_MEX},
    {"Mole", "mole", PROP_D_MOLE, FOOD_DISH, FT_MEX},
    {"Butter chicken", "butter chicken", PROP_D_BUTTER_CHICKEN, FOOD_DISH, FT_INDIAN},
    {"Tandoori chicken", "tandoori chicken", PROP_D_TANDOORI, FOOD_DISH, FT_INDIAN},
    {"Garlic naan", "garlic naan", PROP_D_NAAN, FOOD_DISH, FT_INDIAN},
    {"Ramen", "ramen", PROP_D_RAMEN, FOOD_DISH, FT_HOT},
    {"Pizza", "pizza", PROP_D_PIZZA, FOOD_DISH, 0},
    {"Concha", "a concha", PROP_D_CONCHA, FOOD_DISH, FT_MEX},
    {"Samosas", "samosas", PROP_D_SAMOSA, FOOD_DISH, FT_INDIAN},
    {"Calamari", "calamari", PROP_D_CALAMARI, FOOD_DISH, 0},
    {SODA_CAP, SODA, PROP_CAN, FOOD_DRINK, FT_COLD | FT_FIZZ},
    {COLA_CAP, COLA, PROP_K_COLA, FOOD_DRINK, FT_COLD | FT_FIZZ},
    {"Boba", "boba", PROP_K_BOBA, FOOD_DRINK, FT_COLD},
    {"Horchata", "horchata", PROP_K_HORCHATA, FOOD_DRINK, FT_MEX | FT_COLD},
    {"Mango lassi", "mango lassi", PROP_K_LASSI, FOOD_DRINK, FT_INDIAN | FT_COLD},
    {"Chai", "chai", PROP_K_CHAI, FOOD_DRINK, FT_INDIAN | FT_HOT},
    {"Jamaica", "agua de jamaica", PROP_K_JAMAICA, FOOD_DRINK, FT_MEX | FT_COLD},
    {"Hot cocoa", "hot cocoa", PROP_K_COCOA, FOOD_DRINK, FT_HOT},
};
constexpr int OWN = sizeof ITEMS / sizeof ITEMS[0], PER_KIND = 24;  // the menu pages through them, eleven at a time
FoodItem all[OWN + assets::EXTRA_MAX];
int N = 0;

// The app's own, then the dishes and drinks the pack adds (pack.h extras), as long as the menu has room.
void gather() {
  if (N) return;
  int kinds[2] = {};
  for (const FoodItem &f : ITEMS) all[N++] = f, kinds[f.kind]++;
  for (int i = 0; i < assets::extras(); i++) {
    const assets::Extra &e = assets::extra(i);
    if (e.kind > assets::EX_DRINK || kinds[e.kind] >= PER_KIND) continue;
    kinds[e.kind]++;
    all[N++] = {e.label, e.name[0] ? e.name : e.label, propExtra(i), e.kind == assets::EX_DISH ? FOOD_DISH : FOOD_DRINK, e.tags};
  }
}

int want = -1;
uint32_t wantFrom = 0, wantUntil = 0, nextWant = 0;
bool started = false;
constexpr uint32_t MIN = 60000UL, HOUR = 60 * MIN;

int pickCraving(bool hot, bool cold, uint8_t culture) {
  int w[OWN + assets::EXTRA_MAX], total = 0;
  for (int i = 0; i < N; i++) {
    const uint8_t t = all[i].tags;
    int k = 2;
    if (((culture & HOL_MEXICAN) && (t & FT_MEX)) || ((culture & HOL_INDIAN) && (t & FT_INDIAN))) k += 8;
    if (hot && (t & FT_COLD)) k += 3;
    if (cold && (t & FT_HOT)) k += 4;
    if (hot && (t & FT_HOT)) k = 1;
    w[i] = k;
    total += k;
  }
  int r = random(total);
  for (int i = 0; i < N; i++)
    if ((r -= w[i]) < 0) return i;
  return 0;
}

}  // namespace

int foodCount() {
  gather();
  return N;
}
const FoodItem &food(int i) {
  gather();
  return all[constrain(i, 0, N - 1)];
}

int foodIndex(FoodKind k, int n) {
  gather();
  for (int i = 0; i < N; i++)
    if (all[i].kind == k && n-- == 0) return i;
  return -1;
}

int foodKindCount(FoodKind k) {
  gather();
  int c = 0;
  for (int i = 0; i < N; i++) c += all[i].kind == k;
  return c;
}

int foodSoda() { return foodIndex(FOOD_DRINK, 0); }

void cravingsUpdate(uint32_t now, bool awake, bool hot, bool cold, uint8_t culture) {
  if (!started) {
    started = true;
    nextWant = now + random(20, 60) * MIN;  // the first one comes a while after starting up
  }
  if (!cfg.cravings || !awake) {  // nothing at night; a new one waits for the morning
    if (want >= 0) want = -1;
    if ((int32_t)(nextWant - now) < 30 * (int32_t)MIN) nextWant = now + random(30, 120) * MIN;
    return;
  }
  if (want >= 0 && (int32_t)(now - wantUntil) >= 0) {  // it passes, no harm done
    want = -1;
    nextWant = now + random(3 * 60, 6 * 60) * MIN;
  }
  if (want < 0 && (int32_t)(now - nextWant) >= 0) {
    gather();
    want = pickCraving(hot, cold, culture);
    wantFrom = now;
    wantUntil = now + 90 * MIN;
  }
}

int craving() { return want; }

bool cravingBubble(uint32_t now) {
  return want >= 0 && (now - wantFrom) % (150 * 1000UL) < 5000;  // 5 seconds every two and a half minutes
}

bool cravingServed(int item, uint32_t now) {
  if (want < 0 || item != want) return false;
  want = -1;
  nextWant = now + random(3 * 60, 6 * 60) * MIN;
  return true;
}

void cravingSet(int item, uint32_t now) {
  started = true;
  gather();
  want = item >= 0 && item < N ? item : -1;
  wantFrom = now;
  wantUntil = now + 90 * MIN;
  if (want < 0) nextWant = now + 3 * HOUR;
}
