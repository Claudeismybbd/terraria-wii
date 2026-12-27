// TerraView - minimal AES-128 CBC (for .plr character files)
#ifndef TERRAVIEW_AES_H
#define TERRAVIEW_AES_H
#include <stddef.h>
#include <stdint.h>

// Decrypts in place; returns the length without padding.
size_t aes128_cbc_decrypt(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len);

// Encrypts in place, adding PKCS7 padding: data needs room for len + 16 bytes. Returns the new length.
size_t aes128_cbc_encrypt(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len);

#endif
