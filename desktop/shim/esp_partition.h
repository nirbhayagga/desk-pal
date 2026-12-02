// The flash partitions, for the desktop build: only the art pack ("assets"), built into the app.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
typedef int esp_partition_subtype_t;
typedef uint32_t esp_partition_mmap_handle_t;
enum { ESP_PARTITION_TYPE_DATA = 1, ESP_PARTITION_MMAP_DATA = 0 };
struct esp_partition_t {
  uint32_t address, size;
  const char *label;
};
const esp_partition_t *esp_partition_find_first(int type, esp_partition_subtype_t subtype, const char *label);
esp_err_t esp_partition_mmap(const esp_partition_t *p, size_t offset, size_t size, int memory, const void **out,
                             esp_partition_mmap_handle_t *handle);
inline void esp_partition_munmap(esp_partition_mmap_handle_t) {}
inline const char *esp_err_to_name(esp_err_t e) { return e == ESP_OK ? "ESP_OK" : "ESP_FAIL"; }
