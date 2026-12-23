#include "pack.h"

#include <Arduino.h>
#include <esp_partition.h>
#include <esp_rom_crc.h>
#include <string.h>
#include "fallback_pack.h"
#include "pixel_props.h"

namespace {

const uint8_t *base = FALLBACK_PACK;
size_t size = sizeof FALLBACK_PACK;
bool external = false;
uint16_t nOverrides = 0;
uint32_t overridesAt = 0;

uint32_t u32(size_t off) {
  uint32_t v;
  memcpy(&v, base + off, 4);
  return v;
}
uint16_t u16(size_t off) {
  uint16_t v;
  memcpy(&v, base + off, 2);
  return v;
}

// The app's prop names, as the pack builder hashed them, so overrides line up with PropId.
uint32_t propsHash();

// A pack is usable if its header, size, CRC and every offset in it make sense.
bool valid(const uint8_t *p, size_t avail) {
  if (avail < 64 || memcmp(p, "CYDP", 4)) return false;
  uint32_t total, crc, recs;
  uint16_t ver, n;
  memcpy(&ver, p + 4, 2);
  memcpy(&n, p + 6, 2);
  memcpy(&total, p + 8, 4);
  memcpy(&crc, p + 12, 4);
  memcpy(&recs, p + 16, 4);
  if (ver != 2 || n == 0 || n > 64 || total > avail || total < 64) return false;
  if (esp_rom_crc32_le(0, p + 16, total - 16) != crc) return false;
  if (recs + (size_t)n * sizeof(assets::Pet) > total) return false;
  for (int i = 0; i < n; i++) {
    assets::Pet pt;
    memcpy(&pt, p + recs + i * sizeof(assets::Pet), sizeof pt);
    if (pt.frames == 0 || pt.acts > 24 || pt.anch + pt.frames * 11u > total || pt.table + (pt.frames + 1u) * 4 > total ||
        pt.refs + pt.frames * 2u > total)
      return false;
    for (int f = 0; f < pt.frames; f++) {  // a reference is always an earlier frame, so decoding can't loop
      uint16_t r;
      memcpy(&r, p + pt.refs + f * 2, 2);
      if (r != 0xFFFF && r >= f) return false;
    }
    for (int a = 0; a < pt.acts; a++)
      if (pt.anims[a].count == 0 || pt.anims[a].count > 9 || pt.anims[a].first + pt.anims[a].count > pt.frames) return false;
  }
  uint16_t nc;
  uint32_t co;
  memcpy(&nc, p + 26, 2);
  memcpy(&co, p + 28, 4);
  if (nc > 64 || co + (size_t)nc * sizeof(assets::City) > total) return false;
  for (int i = 0; i < nc; i++) {
    assets::City c;
    memcpy(&c, p + co + i * sizeof(assets::City), sizeof c);
    if (c.sky + 160u * 97 / 2 > total || c.colors > 16) return false;
  }
  uint32_t art;
  memcpy(&art, p + 60, 4);
  if (art) {
    uint32_t sky, room;
    if (art + 8 > total || p[art + 4] > 8 || art + 8 + p[art + 4] * 4u > total) return false;
    memcpy(&sky, p + art, 4);
    if (sky && sky + 160u * 97 / 2 > total) return false;
    for (int i = 0; i < p[art + 4]; i++) {
      memcpy(&room, p + art + 8 + i * 4, 4);
      if (room + 160u * 120 / 2 + (p[art + 5] & 1 ? 106u : 0u) > total) return false;
    }
    if (p[art + 6]) {  // extras
      uint32_t ex;
      const size_t at = art + 8 + p[art + 4] * 4u;
      if (p[art + 6] > assets::EXTRA_MAX || at + 4 > total) return false;
      memcpy(&ex, p + at, 4);
      if (ex + p[art + 6] * sizeof(assets::Extra) > total) return false;
      for (int i = 0; i < p[art + 6]; i++) {
        assets::Extra e;
        memcpy(&e, p + ex + i * sizeof e, sizeof e);
        if (e.kind > assets::EX_HAT || !e.w || !e.h || e.px + (size_t)e.w * e.h > total || e.label[19] || e.name[31]) return false;
      }
    }
  }
  return true;
}

}  // namespace

void assets::begin() {
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "assets");
  const void *map = nullptr;
  esp_partition_mmap_handle_t handle;
  if (part && esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &map, &handle) == ESP_OK) {
    if (valid((const uint8_t *)map, part->size)) {
      base = (const uint8_t *)map;
      size = part->size;
      external = true;
    } else {
      esp_partition_munmap(handle);
    }
  }
  if (!external && !valid(FALLBACK_PACK, sizeof FALLBACK_PACK)) Serial.println("pack: the built-in pet is broken");
  overridesAt = u32(20);
  nOverrides = u32(32) == propsHash() ? u16(24) : 0;
  Serial.printf("pack: %s, %d pets%s\n", label(), pets(), external ? "" : " (built in: no pack in the partition)");
}

bool assets::fromPartition() { return external; }

void assets::debug() {
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "assets");
  if (!part) {
    Serial.println("pack: no assets partition");
    return;
  }
  const void *map = nullptr;
  esp_partition_mmap_handle_t handle;
  const esp_err_t e = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &map, &handle);
  Serial.printf("pack: partition at 0x%lx, %lu bytes, mmap %s\n", (unsigned long)part->address, (unsigned long)part->size, esp_err_to_name(e));
  if (e != ESP_OK) return;
  const uint8_t *p = (const uint8_t *)map;
  uint32_t total, crc;
  memcpy(&total, p + 8, 4);
  memcpy(&crc, p + 12, 4);
  Serial.printf("pack: magic %.4s, total %lu, crc stored %08lx, rom crc %08lx, rom crc ~ %08lx, valid %d, in use: %s\n", p,
                (unsigned long)total, (unsigned long)crc,
                total <= part->size ? (unsigned long)esp_rom_crc32_le(0, p + 16, total - 16) : 0UL,
                total <= part->size ? (unsigned long)~esp_rom_crc32_le(~0u, p + 16, total - 16) : 0UL,
                valid(p, part->size), label());
  esp_partition_munmap(handle);
}
const char *assets::label() { return (const char *)base + 36; }
int assets::pets() { return u16(6); }

const assets::Pet &assets::pet(int i) {
  i = constrain(i, 0, pets() - 1);
  return *(const Pet *)(base + u32(16) + i * sizeof(Pet));
}

const uint8_t *assets::frame(int p, int index, size_t &len) {
  const Pet &pt = pet(p);
  index = constrain(index, 0, pt.frames - 1);
  const uint32_t a = u32(pt.table + index * 4), b = u32(pt.table + index * 4 + 4);
  len = b > a && b <= size ? b - a : 0;
  return base + a;
}

int assets::frameRef(int p, int index) {
  const Pet &pt = pet(p);
  if (index < 0 || index >= pt.frames) return -1;
  const uint16_t r = u16(pt.refs + index * 2);
  return r == 0xFFFF ? -1 : r;
}

const int8_t *assets::anchors(int p, int index) {
  const Pet &pt = pet(p);
  return (const int8_t *)(base + pt.anch + constrain(index, 0, pt.frames - 1) * 11);
}

static const char *skipTo(const char *s, int k) {
  while (k--) s += strlen(s) + 1;
  return s;
}

const char *assets::line(int p, int k) {
  const Pet &pt = pet(p);
  return k < 0 || k >= pt.lines ? "" : skipTo((const char *)base + pt.text, k);
}

bool assets::talk(int p, int k, uint32_t &with, const char *&first, const char *&reply) {
  const Pet &pt = pet(p);
  if (k < 0 || k >= pt.talks) return false;
  const char *s = skipTo((const char *)base + pt.text, pt.lines + 3 * k);
  with = strtoul(s, nullptr, 16);
  first = skipTo(s, 1);
  reply = skipTo(s, 2);
  return true;
}

int assets::cities() { return u16(26); }
const assets::City &assets::city(int i) { return *(const City *)(base + u32(28) + constrain(i, 0, cities() - 1) * sizeof(City)); }
const uint8_t *assets::citySky(int i) { return base + city(i).sky; }
const uint8_t *assets::vegasSky() { return u32(60) && u32(u32(60)) ? base + u32(u32(60)) : nullptr; }
int assets::extras() {
  const uint32_t art = u32(60);
  return art ? base[art + 6] : 0;
}
const assets::Extra &assets::extra(int i) {
  const uint32_t art = u32(60);
  return *(const Extra *)(base + u32(art + 8 + base[art + 4] * 4) + i * sizeof(Extra));
}
const uint8_t *assets::extraPx(int i) { return base + extra(i).px; }
int assets::extraNth(uint8_t kind, int n) {
  for (int i = 0, c = extras(); i < c; i++)
    if (extra(i).kind == kind && n-- == 0) return i;
  return -1;
}
int assets::extraCount(uint8_t kind) {
  int k = 0;
  for (int i = 0, c = extras(); i < c; i++) k += extra(i).kind == kind;
  return k;
}

const uint8_t *assets::roomArt(int i) {
  const uint32_t art = u32(60);
  return art && (base[art + 5] & 1) && i >= 0 && i < base[art + 4] ? base + u32(art + 8 + i * 4) + 160 * 120 / 2 : nullptr;
}

const uint8_t *assets::roomPx(int i) {
  const uint32_t art = u32(60);
  return art && i >= 0 && i < base[art + 4] ? base + u32(art + 8 + i * 4) : nullptr;
}

bool assets::propOverride(int id, uint8_t &w, uint8_t &h, int8_t &ax, int8_t &ay, const uint8_t *&px) {
  for (int i = 0; i < nOverrides; i++) {
    const uint8_t *r = base + overridesAt + i * 12;
    if (r[0] + (r[1] << 8) != id) continue;
    w = r[2], h = r[3], ax = (int8_t)r[4], ay = (int8_t)r[5];
    uint32_t off;
    memcpy(&off, r + 8, 4);
    if (off + (size_t)w * h > size) return false;
    px = base + off;
    return true;
  }
  return false;
}

namespace {
uint32_t propsHash() { return PROPS_HASH; }
}  // namespace
