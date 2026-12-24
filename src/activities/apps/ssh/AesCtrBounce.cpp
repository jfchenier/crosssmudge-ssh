#if CROSSSMUDGE_APP_CAP_SSH

#include <aes/esp_aes.h>
#include <esp_memory_utils.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

// Linked in with -Wl,--wrap=esp_aes_crypt_ctr. Both SSH cipher modes (AES-GCM
// and AES-CTR) go through this function.
//
// SSH packets over 4 KB sit in PSRAM. For those the ESP-IDF driver allocates an
// internal buffer of up to 1600 bytes per packet, and fails when internal RAM
// is too fragmented for it. libssh then ends the session with "Decryption
// error". Going through a small stack buffer needs no such block.
extern "C" int __real_esp_aes_crypt_ctr(esp_aes_context* ctx, size_t length, size_t* ncOff, unsigned char nonce[16],
                                        unsigned char stream[16], const unsigned char* input, unsigned char* output);

extern "C" int __wrap_esp_aes_crypt_ctr(esp_aes_context* ctx, size_t length, size_t* ncOff, unsigned char nonce[16],
                                        unsigned char stream[16], const unsigned char* input, unsigned char* output) {
  if (length == 0 || !input || !output || (esp_ptr_dma_capable(input) && esp_ptr_dma_capable(output))) {
    return __real_esp_aes_crypt_ctr(ctx, length, ncOff, nonce, stream, input, output);
  }

  alignas(16) unsigned char block[256];
  int ret = 0;
  while (length > 0 && ret == 0) {
    const size_t n = std::min(length, sizeof(block));
    memcpy(block, input, n);
    ret = __real_esp_aes_crypt_ctr(ctx, n, ncOff, nonce, stream, block, block);
    if (ret == 0) memcpy(output, block, n);
    input += n;
    output += n;
    length -= n;
  }
  // Clear the plaintext; volatile keeps the compiler from dropping the writes.
  volatile unsigned char* p = block;
  for (size_t i = 0; i < sizeof(block); i++) p[i] = 0;
  return ret;
}

#endif
