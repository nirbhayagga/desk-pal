// The ESP32 ROM's inflater (miniz tinfl), for the desktop build: zlib's raw inflate, with the
// bytes already in the output buffer before the output pointer as its dictionary, like tinfl.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int tinfl_status;
enum { TINFL_STATUS_FAILED = -1, TINFL_STATUS_DONE = 0 };
enum { TINFL_FLAG_PARSE_ZLIB_HEADER = 1, TINFL_FLAG_HAS_MORE_INPUT = 2, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF = 4 };
struct tinfl_decompressor {
  int unused;
};
inline void tinfl_init(tinfl_decompressor *) {}
tinfl_status tinfl_decompress(tinfl_decompressor *r, const uint8_t *in, size_t *inLen, uint8_t *outStart, uint8_t *outNext,
                              size_t *outLen, uint32_t flags);
