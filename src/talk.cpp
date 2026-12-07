#include "talk.h"

#include <Arduino.h>
#include "art.h"
#include "defaults.h"
#include "food.h"
#include "pet.h"
#include "settings.h"

namespace {

TalkCtx ctx;
char buf[48];

#define N(a) (sizeof(a) / sizeof((a)[0]))

// Each kind of line in English, Spanish and Hindi (written in English letters). With the
// Bubbles setting on "Mixed", about one line in five is Spanish and one in five is Hindi.
struct Lines {
  const char *const *en, *const *es, *const *hi;
  uint8_t nEn, nEs, nHi;
};
#define LINES(a) {a, a##_ES, a##_HI, (uint8_t)N(a), (uint8_t)N(a##_ES), (uint8_t)N(a##_HI)}

const char *const ANY[] = {"You're doing great!", "Drink some water!", "Proud of you!", "Hi, cutie!", "Thinking of you!", "You've got this!", "Hug time?", "I like it here!", "Snack time yet?", "Is it " SODA " time?", "Viva Las Vegas!", "What a view!", "Feeling lucky today!", "You make me happy!", "Take a little break!", "Time to stretch!", "Best day ever!", "I missed you!", "Headpats, please?", "La la la...", "You're my favorite!", "Don't forget to smile!", "Wanna play?", "Look at the Sphere!", "You look nice today!", "Beep boop. Love you!"};
const char *const ANY_ES[] = {"\xA8" "C\xA2" "mo est\xA0" "s?", "\xAD" "Te quiero mucho!", "\xAD" "Eres la mejor!", "\xAD" "Toma agua!", "\xAD" "T\xA3" " puedes!", "\xAD" "Qu\x82" " bonito d\xA1" "a!", "\xA8" "Jugamos?", "\xAD" "Un abrazo!", "\xAD" "Te extra\xA4" "\x82" "!", "\xAD" "Sonr\xA1" "e!", "\xAD" "\x90" "chale ganas!"};
const char *const ANY_HI[] = {"Kya haal hai?", "Tum bahut pyaari ho!", "Hum tumse pyaar karte hain!", "Paani piyo!", "Thoda aaraam karo!", "Muskurao!", "Chalo khelte hain!", "Tum best ho!", "Bahut badhiya!", "Khana khaya?"};
const Lines L_ANY = LINES(ANY);
// With what the pal calls her.
const char *const NAMED[] = {"Hi, %s!", "Love you, %s!", "You've got this, %s!", "It's %s!", "Missed you, %s!"};
const char *const NAMED_ES[] = {"\xAD" "Hola, %s!", "\xAD" "Te quiero, %s!"};
const char *const NAMED_HI[] = {"Namaste, %s!", "Kya haal hai, %s?"};
const Lines L_NAMED = LINES(NAMED);
const char *const MORNING[] = {"Rise and shine!", "Did you sleep well?", "Breakfast time!", "Coffee first?", "Hello, sunshine!"};
const char *const MORNING_ES[] = {"\xAD" "Buenos d\xA1" "as!", "\xA8" "Dormiste bien?", "\xAD" "A desayunar!", "\xA8" "Un cafecito?"};
const char *const MORNING_HI[] = {"Shubh prabhat!", "Neend achhi aayi?", "Chai pi lo!", "Utho, utho!"};
const Lines L_MORNING = LINES(MORNING);
const char *const NOON[] = {"Lunch time!", "Good afternoon!", "Halfway there!"};
const char *const NOON_ES[] = {"\xAD" "A comer!", "\xAD" "Buenas tardes!"};
const char *const NOON_HI[] = {"Lunch ka time!", "Khana kha lo!"};
const Lines L_NOON = LINES(NOON);
const char *const AFTERNOON[] = {"Afternoon snack?", "Almost done for the day!", "Time for a break?"};
const char *const AFTERNOON_ES[] = {"\xA8" "Un antojito?", "\xAD" "Ya casi acabas!"};
const char *const AFTERNOON_HI[] = {"Chai break?", "Thoda aaraam!"};
const Lines L_AFTERNOON = LINES(AFTERNOON);
const char *const EVENING[] = {"Good evening!", "How was your day?", "Cozy night in?", "Dinner time!", "The Strip is so pretty!"};
const char *const EVENING_ES[] = {"\xA8" "C\xA2" "mo te fue hoy?", "\xAD" "Qu\x82" " bonita noche!", "\xAD" "A cenar!"};
const char *const EVENING_HI[] = {"Shubh sandhya!", "Din kaisa raha?", "Dinner ka time!"};
const Lines L_EVENING = LINES(EVENING);
const char *const LATE[] = {"Getting sleepy...", "Pajama time?", "One more show?"};
const char *const LATE_ES[] = {"Ya tengo sue\xA4" "o...", "\xA8" "Pijama?"};
const char *const LATE_HI[] = {"Neend aa rahi hai...", "Bas ek aur episode?"};
const Lines L_LATE = LINES(LATE);
const char *const RAIN[] = {"Rain? In Vegas?!", "Cozy rain day!", "I love the rain!"};
const char *const RAIN_ES[] = {"\xAD" "Est\xA0" " lloviendo!", "\xAD" "Qu\x82" " rico, lluvia!"};
const char *const RAIN_HI[] = {"Baarish!", "Pakode ka mausam!"};
const Lines L_RAIN = LINES(RAIN);
const char *const SNOW[] = {"Snow in Vegas?!", "Snowball fight?", "So fluffy!"};
const char *const SNOW_ES[] = {"\xAD" "Est\xA0" " nevando!"};
const char *const SNOW_HI[] = {"Barf gir rahi hai!"};
const Lines L_SNOW = LINES(SNOW);
const char *const HOT[] = {"So hot... need shade!", "It's a scorcher!", "Stay cool!"};
const char *const HOT_ES[] = {"\xAD" "Qu\x82" " calor!", "\xAD" "Me derrito!"};
const char *const HOT_HI[] = {"Bahut garmi hai!", "Ice cream chahiye!"};
const Lines L_HOT = LINES(HOT);
const char *const COLD[] = {"Brrr! Chilly!", "Bundle up!", "Hot cocoa weather!"};
const char *const COLD_ES[] = {"\xAD" "Qu\x82" " fr\xA1" "o!", "\xAD" "Abr\xA1" "gate!"};
const char *const COLD_HI[] = {"Bahut thand hai!", "Chai ka time!"};
const Lines L_COLD = LINES(COLD);
const char *const WINDY[] = {"Hold onto your hat!", "So windy!"};
const char *const WINDY_ES[] = {"\xAD" "Qu\x82" " viento!"};
const char *const WINDY_HI[] = {"Kitni hawa hai!"};
const Lines L_WINDY = LINES(WINDY);
const char *const UV[] = {"Sunscreen time!", "Wear your sunglasses!"};
const char *const UV_ES[] = {"\xAD" "Ponte bloqueador!"};
const char *const UV_HI[] = {"Sunscreen lagao!"};
const Lines L_UV = LINES(UV);
const char *const BEDSOON[] = {"Bedtime soon...", "Getting sleepy...", "Almost bedtime!"};
const char *const BEDSOON_ES[] = {"Ya casi a dormir...", "Tengo sue\xA4" "o..."};
const char *const BEDSOON_HI[] = {"Sone ka time!", "Neend aa rahi hai..."};
const Lines L_BEDSOON = LINES(BEDSOON);
const char *const NIGHT[] = {"Good night!", "Sweet dreams!", "Sleep tight!", "Night night!"};
const char *const NIGHT_ES[] = {"\xAD" "Buenas noches!", "\xAD" "Dulces sue\xA4" "os!", "\xAD" "Que descanses!"};
const char *const NIGHT_HI[] = {"Shubh ratri!", "Achhe sapne dekhna!", "So jao!"};
const Lines L_NIGHT = LINES(NIGHT);
const char *const PETTED[] = {"Hehe!", "That tickles!", "More headpats!", "Aww!", "I love you!", "So cozy!"};
const char *const PETTED_ES[] = {"\xAD" "Jeje!", "\xAD" "Me encanta!", "\xAD" "M\xA0" "s, por favor!", "\xAD" "Qu\x82" " bonito!"};
const char *const PETTED_HI[] = {"Hehe!", "Aur karo!", "Bahut achha lagta hai!", "Kitna pyaar!"};
const Lines L_PETTED = LINES(PETTED);
const char *const FED[] = {"Yum!", "So tasty!", "Thank you!", "Nom nom nom!"};
const char *const FED_ES[] = {"\xAD" "Qu\x82" " rico!", "\xAD" "Gracias!", "\xAD" "Delicioso!", "\xAD" "\xA5" "am \xA4" "am!"};
const char *const FED_HI[] = {"Shukriya!", "Bahut tasty!", "Mazaa aa gaya!", "Pet bhar gaya!"};
const Lines L_FED = LINES(FED);
const char *const DRINK[] = {"Ahh, " SODA "!", "So refreshing!", "Cheers!", "Bubbly!"};
const char *const DRINK_ES[] = {"\xAD" "Salud!", "\xAD" "Qu\x82" " refrescante!"};
const char *const DRINK_HI[] = {"Thanda thanda!", "Wah!"};
const Lines L_DRINK = LINES(DRINK);
const char *const LETTER[] = {"A letter for you!", "Special delivery!", "You've got mail!"};
const char *const LETTER_ES[] = {"\xAD" "Una carta para ti!", "\xAD" "Te lleg\xA2" " correo!"};
const char *const LETTER_HI[] = {"Tumhare liye chitthi!", "Ek khat aaya hai!"};
const Lines L_LETTER = LINES(LETTER);
const char *const WIN[] = {"Winner!", "Nice spin!", "Lucky you!"};
const char *const WIN_ES[] = {"\xAD" "Ganamos!", "\xAD" "Qu\x82" " suerte!"};
const char *const WIN_HI[] = {"Jeet gaye!", "Kya kismat!"};
const Lines L_WIN = LINES(WIN);
const char *const JACKPOT[] = {"JACKPOT!", "We're rich!", "Triple seven!"};
const char *const JACKPOT_ES[] = {"\xAD" "Somos ricos!", "\xAD" "Premio mayor!"};
const char *const JACKPOT_HI[] = {"Lottery lag gayi!", "Hum ameer ho gaye!"};
const Lines L_JACKPOT = LINES(JACKPOT);
const char *const FOUNTAIN[] = {"Ooh, the fountains!", "Show time!", "So pretty!"};
const char *const FOUNTAIN_ES[] = {"\xAD" "Mira las fuentes!", "\xAD" "Qu\x82" " bonito!"};
const char *const FOUNTAIN_HI[] = {"Wah, kitna sundar!", "Dekho, fountain!"};
const Lines L_FOUNTAIN = LINES(FOUNTAIN);
const char *const HELLO[] = {"Hi there!", "Hello, friend!", "Hey, you!"};
const char *const HELLO_ES[] = {"\xAD" "Hola!", "\xAD" "Hola, hola!"};
const char *const HELLO_HI[] = {"Namaste!", "Kaise ho?"};
const Lines L_HELLO = LINES(HELLO);
const char *const BYE[] = {"Bye bye!", "See you later!", "Come back soon!"};
const char *const BYE_ES[] = {"\xAD" "Adi\xA2" "s!", "\xAD" "Nos vemos!", "\xAD" "Hasta luego!"};
const char *const BYE_HI[] = {"Phir milenge!", "Bye bye, phir milenge!"};
const Lines L_BYE = LINES(BYE);
const char *const PAIRS[][2] = {{"Want a " SODA "?", "Always!"}, {"Nice outfit!", "Thank you!"}, {"Let's play!", "Yay!"}, {"I missed you!", "Missed you too!"}, {"The Strip looks pretty!", "Love the lights!"}, {"Hug?", "Hug!"}, {"Did you see the Sphere?", "It winked at me!"}, {"Feeling lucky?", "Always!"}, {"Snack time?", "Yes, please!"}, {"You're my best friend!", "You're mine!"}};
const char *const PAIRS_MIX[][2] = {{"\xA8" "Jugamos?", "\xAD" "S\xA1" ", vamos!"}, {"\xA8" "Tienes hambre?", "\xAD" "Siempre!"}, {"\xAD" "Qu\x82" " bonito d\xA1" "a!", "\xAD" "S\xA1" "!"}, {"Chalo khelte hain!", "Haan, chalo!"}, {"Chai piyoge?", "Haan, zaroor!"}, {"Kya haal hai?", "Bahut badhiya!"}};


// The language of the next line: 0 English, 1 Spanish, 2 Hindi. Each one's share follows its
// setting (never, only on its holidays, sometimes, often), and goes up on its own holidays.
int lang() {
  if (cfg.talk != TALK_MIX) return 0;
  const uint8_t today = ctx.theme ? ctx.theme->culture : 0;
  auto share = [&](uint8_t f, uint8_t group) {
    static const uint8_t PCT[] = {0, 0, 10, 20};
    int p = PCT[f & 3];
    if (f && (today & group)) p = max(p, 35);
    return p;
  };
  const int es = share(cfg.es, HOL_MEXICAN), hi = share(cfg.hi, HOL_INDIAN), r = random(100);
  return r < es ? 1 : r < es + hi ? 2 : 0;
}

const char *pick(const Lines &l) {
  switch (lang()) {
    case 1: return l.es[random(l.nEs)];
    case 2: return l.hi[random(l.nHi)];
    default: return l.en[random(l.nEn)];
  }
}

bool between(int m, int a, int b) { return m >= a && m < b; }

const char *holidayLine() {
  const Theme *th = ctx.theme;
  if (!th) return nullptr;
  if (th->fx & FX_FIREWORKS) return "Ooh, fireworks!";
  switch (th->hat) {
    case HAT_SANTA: return random(2) ? "Ho ho ho!" : "Jingle bells!";
    case HAT_WITCH: return random(2) ? "Boo!" : "Trick or treat!";
    case HAT_LEPRECHAUN: return random(2) ? "Feeling lucky!" : "Where's my gold?";
    case HAT_BUNNY: return "Egg hunt time!";
    case HAT_FLOWERS: return "We remember them";
    default: break;
  }
  if (th->fx & FX_COLORS) return "Colors everywhere!";
  if (th->deco & DECO_DIYAS) return "So many lights!";
  if (th->deco & DECO_PAPEL) return "Fiesta time!";
  if (th->deco & DECO_PINATA) return "Pi\xA4" "ata time!";
  if (th->fx & FX_KITES) return "Look at the kites!";
  if (th->fx & FX_HEARTS) return "Love is in the air!";
  if (th->deco & DECO_TREE) return "Is it Christmas yet?";
  if (th->greeting[0] && strncmp(th->greeting, "Happy", 5) == 0) return th->greeting;
  return nullptr;
}

}  // namespace

void talkSet(const TalkCtx &c) { ctx = c; }

namespace {

char herBuf[sizeof cfg.owner];

// Puts the k-th of her names in herBuf and returns how many there are. With `find`, stops at that one
// instead and returns -1.
int herNames(int k, const char *find = nullptr) {
  int n = 0;
  herBuf[0] = 0;
  for (const char *list : {dates.herName, dates.nicknames})
    for (const char *s = list; *s;) {
      while (*s == ' ' || *s == ',') s++;
      const char *e = s;
      while (*e && *e != ',') e++;
      int len = e - s;
      while (len > 0 && s[len - 1] == ' ') len--;
      len = min(len, (int)sizeof herBuf - 1);
      if (len > 0) {
        if (find ? (int)strlen(find) == len && !strncmp(s, find, len) : n == k) {
          memcpy(herBuf, s, len);
          herBuf[len] = 0;
          if (find) return -1;
        }
        n++;
      }
      s = e;
    }
  return n;
}

}  // namespace

const char *herNameAt(int k) {
  const int n = herNames(-1);
  if (n) herNames(k % n);
  return herBuf;
}

const char *herNameFor(int skin) {
  const char *own = petCallsHer(skin);
  if (own[0] && herNames(-1, own) < 0) return herBuf;  // not if she has taken that name off the list
  static uint32_t turn = random(100);
  return herNameAt(turn++ % 1000000);
}

const char *talkLine(TalkEvent e) {
  const char *s = nullptr;
  const char *name = "";
  if (e == TK_MORNING || e == TK_NIGHT || e == TK_RANDOM || e == TK_PETTED) name = random(2) ? herNameFor(petSkin()) : "";
  switch (e) {
    case TK_MORNING:
      if (name[0]) {
        const int r = lang();
        snprintf(buf, sizeof buf, r == 1 ? "\xAD" "Buenos d\xA1" "as, %s!" : r == 2 ? "Shubh prabhat, %s!" : "Good morning, %s!", name);
        return buf;
      }
      s = random(3) ? "Good morning!" : pick(L_MORNING);
      break;
    case TK_NIGHT:
      if (name[0]) {
        const int r = lang();
        snprintf(buf, sizeof buf, r == 1 ? "\xAD" "Buenas noches, %s!" : r == 2 ? "Shubh ratri, %s!" : "Good night, %s!", name);
        return buf;
      }
      s = pick(L_NIGHT);
      break;
    case TK_BEDSOON: s = pick(L_BEDSOON); break;
    case TK_PETTED:
      if (name[0] && random(2)) {
        snprintf(buf, sizeof buf, pick(L_NAMED), name);
        return buf;
      }
      s = pick(L_PETTED);
      break;
    case TK_FED: s = pick(L_FED); break;
    case TK_SODA: s = pick(L_DRINK); break;
    case TK_LETTER: s = pick(L_LETTER); break;
    case TK_WIN: s = pick(L_WIN); break;
    case TK_JACKPOT: s = pick(L_JACKPOT); break;
    case TK_FOUNTAIN: s = pick(L_FOUNTAIN); break;
    case TK_HELLO: s = pick(L_HELLO); break;
    case TK_BYE: s = pick(L_BYE); break;
    case TK_RANDOM: {
      const int m = ctx.minute, roll = random(100);
      if (roll < 30 && (s = holidayLine())) break;
      if (roll < 50) {
        if (ctx.snow) s = pick(L_SNOW);
        else if (ctx.rain) s = pick(L_RAIN);
        else if (ctx.windy) s = pick(L_WINDY);
        else if (ctx.hot) s = pick(L_HOT);
        else if (ctx.cold) s = pick(L_COLD);
        else if (ctx.uv && between(m, 600, 960)) s = pick(L_UV);
        if (s) break;
      }
      if (roll < 70) {
        if (between(m, ctx.wake, ctx.wake + 180)) s = pick(L_MORNING);
        else if (between(m, 720, 810)) s = pick(L_NOON);
        else if (between(m, 840, 1020)) s = pick(L_AFTERNOON);
        else if (between(m, 1080, ctx.bed > 1080 ? ctx.bed - 60 : 1320)) s = pick(L_EVENING);
        else if (ctx.bed > 60 && between(m, ctx.bed - 60, ctx.bed)) s = pick(L_LATE);
        if (s) break;
      }
      if (name[0] && roll >= 80) {
        snprintf(buf, sizeof buf, pick(L_NAMED), name);
        return buf;
      }
      s = pick(L_ANY);
      break;
    }
  }
  snprintf(buf, sizeof buf, "%s", s ? s : "Hi!");
  return buf;
}

void talkPair(const char *&first, const char *&reply) {
  if (const int l = lang()) {  // PAIRS_MIX: three Spanish, then three Hindi
    const int i = (l == 1 ? 0 : 3) + random(3);
    first = PAIRS_MIX[i][0];
    reply = PAIRS_MIX[i][1];
    return;
  }
  const int i = random(N(PAIRS));
  first = PAIRS[i][0];
  reply = PAIRS[i][1];
}

void drawBubble(TFT_eSprite &band, const char *s, int tipX, int tipY) {
  band.setTextSize(2);
  int size = band.textWidth(s) <= 300 ? 2 : 1;
  band.setTextSize(size);
  const int tw = band.textWidth(s), w = tw + 10, h = size == 2 ? 20 : 13;
  const int x = constrain(tipX - w / 2, 1, 319 - w), y = max(0, tipY - h - 4);
  const int tx = constrain(tipX, x + 7, x + w - 8);
  const uint16_t paper = rgb(255, 252, 244);
  band.fillRoundRect(x, y, w, h, 6, paper);
  band.drawRoundRect(x, y, w, h, 6, C_OUTLINE);
  band.fillTriangle(tx - 4, y + h - 1, tx + 4, y + h - 1, tx, y + h + 4, paper);
  band.drawLine(tx - 4, y + h - 1, tx, y + h + 4, C_OUTLINE);
  band.drawLine(tx + 4, y + h - 1, tx, y + h + 4, C_OUTLINE);
  band.setTextColor(C_OUTLINE);
  band.setCursor(x + 5, y + (size == 2 ? 3 : 3));
  band.print(s);
}

void talkDebugMix() {
  int n[3] = {0, 0, 0};
  for (int i = 0; i < 1000; i++) n[lang()]++;
  Serial.printf("1000 lines: %d English, %d Spanish, %d Hindi (talk %d, es %d, hi %d, today %d)\n", n[0], n[1], n[2],
                cfg.talk, cfg.es, cfg.hi, ctx.theme ? ctx.theme->culture : -1);
}

const char *talkServe(int item, bool wanted) {
  const char *name = food(item).name;
  const int l = lang();
  if (wanted) {
    if (l == 1) return "\xAD" "Justo lo que quer\xA1" "a!";
    if (l == 2) return "Bilkul yahi chahiye tha!";
    snprintf(buf, sizeof buf, random(2) ? "%s! You remembered!" : "Just what I wanted!", name);
    buf[0] = toupper((unsigned char)buf[0]);
    return buf;
  }
  if (l == 1) {
    if (random(2)) return "\xAD" "Qu\x82" " rico!";
    snprintf(buf, sizeof buf, "\xAD" "Mmm, %s!", name);
  } else if (l == 2) {
    if (random(2)) return "Bahut tasty!";
    snprintf(buf, sizeof buf, "Wah, %s!", name);
  } else {
    static const char *const T[] = {"Mmm, %s!", "Yay, %s!", "Ooh, %s!", "I love %s!"};
    snprintf(buf, sizeof buf, T[random(4)], name);
  }
  return buf;
}
