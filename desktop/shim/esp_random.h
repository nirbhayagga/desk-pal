#pragma once
#include <stdint.h>
#include <stddef.h>
uint32_t esp_random();                    // the same every run, so a scripted run repeats
void esp_fill_random(void *buf, size_t n);  // really random (keys, nonces)
