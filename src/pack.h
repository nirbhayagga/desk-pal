// The asset pack: the pets (and, later, other art) in their own flash partition ("assets",
// partitions.csv), so the app stays small and a pack can be swapped without touching the app.
// tools/make_pixel_pets.py writes it; the PlatformIO build flashes the right one with the app
// (public, or private with your own pets). A board with no valid pack uses the one pet built in.
//
// Format (little-endian, offsets from the start of the pack):
//   header (64 bytes): "CYDP", u16 version (2), u16 pets, u32 total size, u32 CRC-32 of bytes
//     16..total, u32 pet records, u32 prop overrides, u16 overrides, u16 cities (0 for now),
//     u32 cities, u32 CRC-32 of the app's prop names (overrides apply only when it matches),
//     char label[24] (at 36), u32 art (0: none)
//   pet record (112 + 24 * 22 bytes): name[24], nick[12], group[16], u16 palette[16] (RGB565),
//     u8 flags (1: no scarf, 2: a person), u8 talks, u8 catchphrases, u8 animations, u16 frames, u16 0,
//     u32 anchors (int8 x 11 per frame), u32 frame table (u32 x frames+1: each frame is raw
//     deflate of 32x38 4-bit pixels), u32 catchphrases (NUL-separated, code page 437; then three
//     strings per talk with a certain other pal: that one's id in hex, the first line, its answer),
//     u32 references (u16 per frame: the frame it was compressed against, 0xFFFF for none;
//     always an earlier frame), u32 id (CRC-32 of the generator's key for it: names and outfits
//     are saved under it, so they survive a pack with pets added or in a different order),
//     then per animation: u16 first frame, u8 count, u8 0, u16 ms[9]
//   prop override (12 bytes): u16 prop id, u8 w, u8 h, s8 anchor x, s8 anchor y, u16 0, u32 pixels
//   city (176 bytes): name[24], u32 id (CRC-32 of its key), s16 latitude and longitude (x100),
//     u16 flags (CF_*), u8 beam x and row (0: none), u8 colors, 3 bytes 0, u32 skyline (160x97
//     4-bit skyline classes, raw, as in skyline.h), then up to 16 class colors: u8 class, u8 r, g, b,
//     u8 day and night mix (0-255), u16 0
//   art (8 + 4 * rooms bytes): u32 the Las Vegas skyline (as a city's), u8 rooms, u8 flags (1: each room
//     has its RoomArt), u8 extras (then a u32 after the rooms' points at that many 64-byte Extra
//     records: dishes, drinks and hats the pack adds), u8 0, then u32 per room (160x120 4-bit room classes, raw, in rooms.h's
//     order; with flag 1, followed by its 106-byte RoomArt as in rooms.h: where its window, lamp and
//     game screen are, and its 16 day and night colors, so a redrawn room brings its own). A built-in
//     pack has none: the sky goes without buildings and the pal stays outside.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace assets {

struct Anim {
  uint16_t first;
  uint8_t count, pad;
  uint16_t ms[9];
} __attribute__((packed));

struct Pet {
  char name[24], nick[12], group[16];
  uint16_t pal[16];
  uint8_t flags, talks, lines, acts;
  uint16_t frames, pad2;
  uint32_t anch, table, text, refs, id;
  Anim anims[24];
} __attribute__((packed));

enum CityFlag : uint16_t { CF_PETALS = 1, CF_SPARKLE = 2 };
struct CityColor {
  uint8_t cls, r, g, b, day, night;
  uint16_t pad;
} __attribute__((packed));
struct City {
  char name[24];
  uint32_t id;
  int16_t lat, lon;
  uint16_t flags;
  uint8_t beamX, beamY, colors, pad[3];
  uint32_t sky;
  CityColor color[16];
  uint8_t tail[4];
} __attribute__((packed));
static_assert(sizeof(City) == 176, "pack.h city records are 176 bytes");

// Something the pack adds to the app's own: a dish or a drink for the menu, or a hat to dress up in.
enum ExtraKind : uint8_t { EX_DISH, EX_DRINK, EX_HAT };
struct Extra {
  uint8_t kind, tags;  // tags: food.h FT_*
  uint8_t w, h;
  int8_t ax, ay;
  uint8_t pad[2];
  uint32_t px;         // w x h prop palette indices
  char label[20];      // on the menu
  char name[32];       // in a sentence
} __attribute__((packed));
static_assert(sizeof(Extra) == 64, "pack.h extras are 64 bytes");
constexpr int EXTRA_MAX = 24;

void begin();          // the partition's pack if it checks out, else the built-in one
bool fromPartition();  // false: running on the built-in pet
void debug();          // serial "pack": what the partition holds and why it is or isn't used
const char *label();   // "public", "private", "built-in"
int pets();
const Pet &pet(int i);
const uint8_t *frame(int pet, int index, size_t &len);  // compressed
int frameRef(int pet, int index);                       // the frame it's compressed against, or -1
const int8_t *anchors(int pet, int index);              // 11 values
const char *line(int pet, int k);                       // catchphrase k (code page 437)
bool talk(int pet, int k, uint32_t &with, const char *&first, const char *&reply);  // what it says to a certain other one
bool propOverride(int id, uint8_t &w, uint8_t &h, int8_t &ax, int8_t &ay, const uint8_t *&px);
int cities();
const City &city(int i);
const uint8_t *citySky(int i);  // 160x97 skyline classes, 4 bits each
const uint8_t *vegasSky();      // the same for Las Vegas, or nullptr
const uint8_t *roomPx(int i);   // 160x120 room classes, 4 bits each, or nullptr
int extras();
const Extra &extra(int i);
const uint8_t *extraPx(int i);
int extraNth(uint8_t kind, int n);  // the n-th extra of that kind, or -1
int extraCount(uint8_t kind);
const uint8_t *roomArt(int i);  // the pack's own RoomArt for it (rooms.h: its colors, window and lamp), or nullptr: the app's

}  // namespace assets
