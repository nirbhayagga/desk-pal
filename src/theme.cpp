#include "theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"

Dates dates = {"", "", "", "", "", ""};  // pointed at the settings by settingsLoad()

// Howard Hinnant's days_from_civil.
static long daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

bool parseDate(const char *s, long &days) {
  int y, m, d;
  if (!s || sscanf(s, "%d-%d-%d", &y, &m, &d) != 3) return false;
  days = daysFromCivil(y, m, d);
  return true;
}

long dayNumber(const tm &t) { return daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday); }

// Day of the month of the nth given weekday (0 = Sunday).
static int nthWeekday(int year, int month, int wday, int n) {
  const int first = (int)((daysFromCivil(year, month, 1) + 4) % 7);  // 1970-01-01 was a Thursday
  return 1 + (wday - first + 7) % 7 + (n - 1) * 7;
}

// Easter Sunday (the anonymous Gregorian computus): month * 100 + day.
static int easter(int y) {
  const int a = y % 19, b = y / 100, c = y % 100, d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
  const int h = (19 * a + b - d - g + 15) % 30, i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
  const int m = (a + 11 * h + 22 * l) / 451;
  return ((h + l - 7 * m + 114) / 31) * 100 + (h + l - 7 * m + 114) % 31 + 1;
}

// Lunar New Year follows the moon, so it comes from a table (month * 100 + day).
static int lunarNewYear(int y) {
  static const int LNY[] = {217, 206, 126, 213, 203, 123, 211, 131, 219, 208};  // 2026-2035
  return y >= 2026 && y < 2026 + (int)(sizeof LNY / sizeof LNY[0]) ? LNY[y - 2026] : 0;
}

// Hindu festivals follow the lunar calendar, so they come from a table: month * 100 + day,
// as observed in India. 0 = not checked.
struct HinduYear {
  uint16_t sankranti, holi, rakhi, janmashtami, ganesh, navratri, dussehra, diwali;
};
// Hindu festivals follow the moon (and Sankranti the sun), counted from local sunrise, so a
// date can differ by a day between India and the Americas. Two tables, checked 2026-11-28:
// India from Drik Panchang (New Delhi), hindupad and AstroSage; the US from Drik Panchang
// (Las Vegas) through 2031 and every Diwali, Ganesh Chaturthi and Janmashtami, the rest from a
// Swiss Ephemeris calculation with Drik's rules. Janmashtami is the Vaishnava (ISKCON) day.
// India's 2027 Holi: Drik says Mar 22, the government's holiday list Mar 23.
// Sankranti, Holi, Raksha Bandhan, Janmashtami, Ganesh Chaturthi, Navratri starts, Dussehra, Diwali
static const HinduYear HINDU_IN[] = {
    {114, 304, 828, 904, 914, 1011, 1020, 1108},  // 2026
    {115, 322, 817, 825, 904, 930, 1009, 1029},  // 2027
    {115, 311, 805, 813, 823, 919, 927, 1017},  // 2028
    {114, 301, 823, 901, 911, 1008, 1016, 1105},  // 2029
    {114, 320, 813, 821, 901, 928, 1006, 1026},  // 2030
    {115, 309, 802, 810, 920, 1017, 1025, 1114},  // 2031
    {115, 327, 820, 828, 908, 1005, 1014, 1102},  // 2032
    {114, 316, 810, 817, 828, 924, 1003, 1022},  // 2033
    {114, 305, 829, 906, 916, 1013, 1022, 1110},  // 2034
    {115, 324, 818, 826, 905, 1002, 1011, 1030},  // 2035
};
static const HinduYear HINDU_US[] = {
    {114, 303, 827, 904, 914, 1011, 1020, 1108},  // 2026
    {114, 322, 816, 825, 903, 930, 1009, 1028},  // 2027
    {114, 310, 804, 813, 823, 919, 927, 1017},  // 2028
    {114, 228, 823, 901, 911, 1008, 1016, 1105},  // 2029
    {114, 319, 812, 821, 831, 927, 1005, 1025},  // 2030
    {114, 309, 802, 809, 919, 1016, 1024, 1113},  // 2031
    {114, 327, 820, 827, 908, 1004, 1013, 1102},  // 2032
    {114, 316, 810, 817, 828, 924, 1003, 1022},  // 2033
    {114, 305, 829, 905, 916, 1012, 1022, 1110},  // 2034
    {114, 323, 818, 826, 905, 1001, 1011, 1030},  // 2035
};

// The US table west of UTC (the Americas), India's everywhere else. The POSIX zone gives the
// offset after its name: "PST8PDT" is 8 hours west, "IST-5:30" is east.
static bool westOfUtc() {
  const char *z = cfg.tz;
  if (*z == '<') {
    while (*z && *z != '>') z++;
    if (*z) z++;
  } else {
    while ((*z >= 'A' && *z <= 'Z') || (*z >= 'a' && *z <= 'z')) z++;
  }
  return *z != '-' && *z && atoi(z) > 0;
}

static const HinduYear *hinduYear(int y) {
  const int n = sizeof HINDU_IN / sizeof HINDU_IN[0];
  if (y < 2026 || y >= 2026 + n) return nullptr;
  return westOfUtc() ? &HINDU_US[y - 2026] : &HINDU_IN[y - 2026];
}

// Up to two greetings take turns; the first holiday to claim a slot keeps it.
static void greet(Theme &th, const char *s) {
  char *slot = !th.greeting[0] ? th.greeting : !th.greeting2[0] ? th.greeting2 : nullptr;
  if (slot) snprintf(slot, sizeof th.greeting, "%s", s);
}

static void until(Theme &th, int days, const char *what) {
  char s[40];
  snprintf(s, sizeof s, "%d day%s until %s", days, days == 1 ? "" : "s", what);
  greet(th, s);
}

// Month * 100 + day of the day `days` after month * 100 + day `md` in year y (days may be negative).
static int shiftDay(int y, int md, int days) {
  long n = daysFromCivil(y, md / 100, md % 100) + days + 719468;
  const long era = n / 146097;
  const unsigned doe = (unsigned)(n - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
  return (int)(m * 100 + d);
}

// The week before a day that's about her: "Birthday in 3 days!", then "Birthday tomorrow!". Short,
// so it stays in the big letters (they fit 25 characters).
static void soon(Theme &th, long left, const char *what) {
  if (left < 1 || left > 7) return;
  char s[40];
  if (left == 1) snprintf(s, sizeof s, "%s tomorrow!", what);
  else snprintf(s, sizeof s, "%s in %ld days!", what, left);
  greet(th, s);
}

// Days until month/day next comes around (0 on the day itself).
static long daysUntil(int y, int m, int d, long today) {
  long n = daysFromCivil(y, m, d);
  if (n < today) n = daysFromCivil(y + 1, m, d);
  return n - today;
}

Theme themeFor(const tm &t) {
  Theme th;
  const int y = t.tm_year + 1900, m = t.tm_mon + 1, d = t.tm_mday, h = t.tm_hour, md = m * 100 + d;
  int said = 0;
  auto say = [&](const char *s) {
    greet(th, s);
    said++;
  };
  const int ea = easter(y);
  auto fromEaster = [&](int days) { return shiftDay(y, ea, days); };

  // Seasons dress the grass.
  th.season = md >= 320 && md < 621 ? SEASON_SPRING : md >= 621 && md < 922 ? SEASON_SUMMER
            : md >= 922 && md < 1221 ? SEASON_FALL : SEASON_WINTER;

  if (m == 10) {
    th.deco |= DECO_PUMPKIN;
    th.sphere |= 1 << SPH_PUMPKIN;
    th.rim = RIM_HALLOWEEN;
    if (h >= 18 || h < 6) th.fx |= FX_BATS;
    if (d >= 24) th.hat = HAT_WITCH;
    if (d == 31) {
      say("Happy Halloween!");
      th.holiday = true;
    } else if (d >= 24) {
      until(th, 31 - d, "Halloween");
    }
  }
  if (m == 11 && d == nthWeekday(y, 11, 4, 4)) {
    say("Happy Thanksgiving!");
    th.holiday = true;
  }
  if (m == 12) {
    th.deco |= DECO_TREE;
    th.sphere |= 1 << SPH_ORNAMENT | 1 << SPH_GLOBE;
    th.rim = RIM_XMAS;
    if (d <= 25) th.hat = HAT_SANTA;
    if (d < 24) until(th, 25 - d, "Christmas");
    if (d == 24 || d == 25) {
      th.deco |= DECO_GIFTS;
      th.snowGround = true;
      th.holiday = true;
      if (d == 25 || h >= 17) th.fx |= FX_SNOW;
      say(d == 24 ? "Merry Christmas Eve!" : "Merry Christmas!");
    }
    if (d == 31) {
      say("Happy New Year's Eve!");
      th.holiday = true;
      if (h >= 18) {
        th.hat = HAT_PARTY;
        th.party = true;
      }
      if (h >= 20) {
        th.fx |= FX_FIREWORKS | FX_DRONES;  // they take turns
        th.drones = DS_NEWYEAR;
        th.droneNum = y + 1;
        th.rim = RIM_NEWYEAR;
      }
      th.sphere = 1 << SPH_DISCO;
    }
  }
  if (m == 1 && d == 1) {
    say("Happy New Year!");
    th.hat = HAT_PARTY;
    th.party = th.holiday = true;
    th.rim = RIM_NEWYEAR;
    if (h < 2) {
      th.fx |= FX_FIREWORKS | FX_DRONES;
      th.drones = DS_NEWYEAR;
      th.droneNum = y;
    }
    th.sphere |= 1 << SPH_DISCO;
  }
  if (md == lunarNewYear(y)) {
    static const char *const ANIMALS[] = {"Rat", "Ox", "Tiger", "Rabbit", "Dragon", "Snake",
                                          "Horse", "Goat", "Monkey", "Rooster", "Dog", "Pig"};
    say("Happy Lunar New Year!");
    snprintf(th.greeting2, sizeof th.greeting2, "Year of the %s!", ANIMALS[(y - 4) % 12]);
    th.deco |= DECO_LANTERNS;
    th.sphere |= 1 << SPH_LANTERN;
    th.rim = RIM_LUNAR;
    th.holiday = true;
    if (h >= 19) th.fx |= FX_FIREWORKS;
  }
  if (md == 214) {
    say("Happy Valentine's Day!");
    th.hat = HAT_HEARTS;
    th.fx |= FX_HEARTS;
    if (h >= 19) {
      th.fx |= FX_DRONES;
      th.drones = DS_LOVE;
    }
    th.sphere |= 1 << SPH_HEART;
    th.rim = RIM_LOVE;
    th.holiday = true;
  }
  if (md >= 207 && md < 214) {  // the week before: a heart in the sky and a countdown
    soon(th, 214 - md, "Valentine's");
    th.sphere |= 1 << SPH_HEART;
  }
  if (md == 317) {
    say("Happy St. Patrick's Day!");
    th.hat = HAT_LEPRECHAUN;
    th.deco |= DECO_CLOVER | DECO_POT;
    th.fx |= FX_RAINBOW;
    th.sphere |= 1 << SPH_CLOVER;
    th.rim = RIM_IRISH;
    th.holiday = true;
  }
  if (md == ea) {
    say("Happy Easter!");
    th.hat = HAT_BUNNY;
    th.deco |= DECO_EGGS;
    th.sphere |= 1 << SPH_EGG;
    th.rim = RIM_EASTER;
    th.holiday = true;
  }
  if (md == 704) {
    say("Happy 4th of July!");
    th.rim = RIM_USA;
    th.holiday = true;
    if (h >= 20) {
      th.fx |= FX_FIREWORKS | FX_DRONES;
      th.drones = DS_STARS;
    }
    th.sphere |= 1 << SPH_FLAG_US;
    th.sphere |= 1 << SPH_DISCO;
  }

  if (cfg.holidays & HOL_CATHOLIC) {
  if (md == 106) say("Happy Epiphany!");
  if (md == fromEaster(-47)) {
    say("Happy Mardi Gras!");
    th.rim = RIM_MARDI;
    th.party = th.holiday = true;
  }
  if (md == fromEaster(-46)) say("Ash Wednesday");
  if (md == fromEaster(-7)) say("Happy Palm Sunday");
  if (md == fromEaster(-3)) say("Holy Thursday");
  if (md == fromEaster(-2)) say("Good Friday");
  if (md == fromEaster(39)) say("Ascension Day");
  if (md == fromEaster(49)) say("Happy Pentecost!");
  if (md == 815) say("Feast of the Assumption");
  if (md == 1101) say("Happy All Saints' Day");
  if (md == 1102) say("All Souls' Day");
  if (md >= 1127 && md <= 1203 && t.tm_wday == 0) say("Advent begins");
  if (md == 1208) say("Immaculate Conception");
  }
  if (cfg.holidays & HOL_MEXICAN) {
  const int saidBefore = said;
  if (md == 106) say("Feliz D\xA1" "a de Reyes!");
  if (md == 202) say("Feliz D\xA1" "a de la Candelaria!");
  if (md == 510) {
    say("Feliz D\xA1" "a de las Madres!");
    th.fx |= FX_HEARTS;
  }
  if (md == 505) {
    say("Happy Cinco de Mayo!");
    th.deco |= DECO_PAPEL;
    th.rim = RIM_MEXICO;
    th.holiday = true;
  }
  if ((md == 915 && h >= 18) || md == 916) {  // El Grito on the night of the 15th, then the holiday
    say("\xAD" "Viva M\x82" "xico!");
    th.deco |= DECO_PAPEL;
    th.rim = RIM_MEXICO;
    th.holiday = th.party = true;
    if ((md == 915 && h >= 23) || (md == 916 && h >= 20)) th.fx |= FX_FIREWORKS;
    th.sphere |= 1 << SPH_FLAG_MX;
  }
  if (md == 1101 || md == 1102) {
    say("Feliz D\xA1" "a de Muertos!");
    th.hat = HAT_FLOWERS;
    th.deco |= DECO_MARIGOLDS | DECO_PAPEL;
    th.sphere |= 1 << SPH_SKULL;
    th.rim = RIM_MUERTOS;
    th.holiday = true;
  }
  if (md == 1212) say("D\xA1" "a de la Virgen de Guadalupe");
  if (md >= 1216 && md <= 1224) {
    say("Felices Posadas!");
    th.deco |= DECO_PINATA;
  }
  if (said > saidBefore) th.culture |= HOL_MEXICAN;
  }
  if (cfg.holidays & HOL_INDIAN) {
  const int saidBefore = said;
  if (md == 126) {
    say("Happy Republic Day!");
    th.rim = RIM_INDIA;
    th.sphere |= 1 << SPH_FLAG_IN;
  }
  if (md == 815) {
    say("Happy Independence Day!");
    th.rim = RIM_INDIA;
    th.fx |= FX_KITES;
    th.sphere |= 1 << SPH_FLAG_IN;
  }
  if (const HinduYear *hy = hinduYear(y)) {
    if (md == hy->sankranti) {
      say("Happy Makar Sankranti!");
      th.fx |= FX_KITES;
      th.holiday = true;
    }
    if (md == hy->holi) {
      say("Happy Holi!");
      th.fx |= FX_COLORS;
      th.sphere |= 1 << SPH_HOLI;
      th.party = th.holiday = true;
    }
    if (md == hy->rakhi) say("Happy Raksha Bandhan!");
    if (md == hy->janmashtami) say("Happy Janmashtami!");
    if (md == hy->ganesh) say("Happy Ganesh Chaturthi!");
    if (md == hy->navratri) say("Happy Navratri!");
    if (md == hy->dussehra) {
      say("Happy Dussehra!");
      th.holiday = true;
      if (h >= 19) th.fx |= FX_FIREWORKS;
    }
    if (hy->diwali && (md == shiftDay(y, hy->diwali, -1) || md == hy->diwali || md == shiftDay(y, hy->diwali, 1))) {
      th.deco |= DECO_DIYAS;  // lamps for three days
      th.rim = RIM_DIWALI;
      if (md == hy->diwali) {
        say("Happy Diwali!");
        th.sphere |= 1 << SPH_RANGOLI;
        th.party = th.holiday = true;
        if (h >= 19) th.fx |= FX_FIREWORKS;
      }
    }
  }
  if (said > saidBefore || (th.deco & DECO_DIYAS)) th.culture |= HOL_INDIAN;
  }

  // Your days win over the holidays; a holiday on the same day keeps its decorations and
  // its greeting takes turns with yours.
  auto yours = [&](const char *s) {
    if (th.greeting[0] && !th.greeting2[0]) snprintf(th.greeting2, sizeof th.greeting2, "%s", th.greeting);
    snprintf(th.greeting, sizeof th.greeting, "%s", s);
  };
  const long today = dayNumber(t);
  long since, cd;
  int sy, sm, sd;
  if (parseDate(dates.since, since) && today > since && sscanf(dates.since, "%d-%d-%d", &sy, &sm, &sd) == 3) {
    if (sm == m && sd == d) {
      yours("Happy anniversary!");
      if (th.hat == HAT_NONE) th.hat = HAT_PARTY;
      th.party = th.holiday = true;
      th.fx |= FX_HEARTS;
      th.sphere |= 1 << SPH_HEART | 1 << SPH_DISCO;
      if (th.rim == RIM_RAINBOW) th.rim = RIM_LOVE;
      th.special = SP_ANNIVERSARY;
      th.years = y - sy;
      if (h >= 19) {
        th.fx |= FX_DRONES;
        th.drones = DS_LOVE;
        th.droneNum = th.years;
      }
    } else if ((today - since) % 100 == 0) {
      if (th.hat == HAT_NONE) th.hat = HAT_PARTY;
      th.party = th.holiday = true;
      th.sphere |= 1 << SPH_HEART;
    }
    soon(th, daysUntil(y, sm, sd, today), "Anniversary");
  }
  if (dates.countdown[0] && parseDate(dates.countdown, cd) && cd == today) {
    th.party = th.holiday = true;
    th.sphere |= 1 << SPH_DISCO;
  }
  int bm, bd;
  const bool hasBday = sscanf(dates.birthday, "%d-%d", &bm, &bd) == 2;
  if (hasBday) soon(th, daysUntil(y, bm, bd, today), "Birthday");
  if (hasBday && bm == m && bd == d) {
    char s[40];
    if (dates.herName[0]) snprintf(s, sizeof s, "Happy birthday, %s!", dates.herName);
    else snprintf(s, sizeof s, "Happy birthday!");
    yours(s);
    th.hat = HAT_PARTY;
    th.party = th.holiday = true;
    th.deco |= DECO_CAKE;
    th.sphere |= 1 << SPH_HEART | 1 << SPH_DISCO;
    th.special = SP_BIRTHDAY;  // wins over the anniversary's card if they ever share a day
    if (h >= 19) {
      th.fx |= FX_DRONES;
      th.drones = DS_BIRTHDAY;
      th.droneNum = 0;
    }
  }
  return th;
}
