// The ESP-IDF QR code component, for the desktop build: no QR code (there's no phone setup to
// join; Settings opens the setup page in the browser instead).
#pragma once
typedef void *esp_qrcode_handle_t;
enum { ESP_QRCODE_ECC_LOW = 0, ESP_QRCODE_ECC_MED, ESP_QRCODE_ECC_QUART, ESP_QRCODE_ECC_HIGH };
struct esp_qrcode_config_t {
  void (*display_func)(esp_qrcode_handle_t);
  int max_qrcode_version;
  int qrcode_ecc_level;
};
#define ESP_QRCODE_CONFIG_DEFAULT() {nullptr, 7, ESP_QRCODE_ECC_LOW}
inline int esp_qrcode_generate(esp_qrcode_config_t *, const char *) { return -1; }
inline int esp_qrcode_get_size(esp_qrcode_handle_t) { return 0; }
inline bool esp_qrcode_get_module(esp_qrcode_handle_t, int, int) { return false; }
