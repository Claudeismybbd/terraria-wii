// TerraView - minimal AES-128 CBC decryption, for Terraria 1.0.6.1 character files.
// (The game encrypts .plr files with Rijndael, 128-bit key = UTF-16 of "h3y_gUyZ", IV = key.)
#include <string.h>
#include "aes.h"

static uint8_t sbox[256], inv_sbox[256];

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }
static uint8_t mul(uint8_t a, uint8_t b) {
	uint8_t r = 0;
	while (b) { if (b & 1) r ^= a; a = xtime(a); b >>= 1; }
	return r;
}

static void make_tables(void) {
	if (sbox[0]) return;                          // sbox[0] is 0x63 once built
	uint8_t p = 1, q = 1;
	do {
		p = p ^ (uint8_t)(p << 1) ^ ((p & 0x80) ? 0x1B : 0);      // p *= 3
		q ^= q << 1; q ^= q << 2; q ^= q << 4;                     // q /= 3
		if (q & 0x80) q ^= 0x09;
		uint8_t x = q ^ (uint8_t)(q << 1 | q >> 7) ^ (uint8_t)(q << 2 | q >> 6) ^
		            (uint8_t)(q << 3 | q >> 5) ^ (uint8_t)(q << 4 | q >> 4);
		sbox[p] = x ^ 0x63;
	} while (p != 1);
	sbox[0] = 0x63;
	for (int i = 0; i < 256; i++) inv_sbox[sbox[i]] = (uint8_t)i;
}

static void expand_key(const uint8_t key[16], uint8_t rk[176]) {
	memcpy(rk, key, 16);
	uint8_t rcon = 1;
	for (int i = 16; i < 176; i += 4) {
		uint8_t t[4] = { rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1] };
		if (i % 16 == 0) {
			uint8_t u = t[0];
			t[0] = sbox[t[1]] ^ rcon; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[u];
			rcon = xtime(rcon);
		}
		for (int k = 0; k < 4; k++) rk[i + k] = rk[i - 16 + k] ^ t[k];
	}
}

static void decrypt_block(const uint8_t rk[176], uint8_t s[16]) {
	for (int i = 0; i < 16; i++) s[i] ^= rk[160 + i];
	for (int round = 9; round >= 0; round--) {
		uint8_t t[16];
		for (int c = 0; c < 4; c++)                   // inverse shift rows
			for (int r = 0; r < 4; r++)
				t[((c + r) % 4) * 4 + r] = s[c * 4 + r];
		for (int i = 0; i < 16; i++) s[i] = inv_sbox[t[i]] ^ rk[round * 16 + i];
		if (round == 0) break;
		for (int c = 0; c < 4; c++) {                 // inverse mix columns
			uint8_t *col = &s[c * 4];
			uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
			col[0] = mul(a0, 14) ^ mul(a1, 11) ^ mul(a2, 13) ^ mul(a3, 9);
			col[1] = mul(a0, 9) ^ mul(a1, 14) ^ mul(a2, 11) ^ mul(a3, 13);
			col[2] = mul(a0, 13) ^ mul(a1, 9) ^ mul(a2, 14) ^ mul(a3, 11);
			col[3] = mul(a0, 11) ^ mul(a1, 13) ^ mul(a2, 9) ^ mul(a3, 14);
		}
	}
}

static void encrypt_block(const uint8_t rk[176], uint8_t s[16]) {
	for (int i = 0; i < 16; i++) s[i] ^= rk[i];
	for (int round = 1; round <= 10; round++) {
		uint8_t t[16];
		for (int c = 0; c < 4; c++)                   // sub bytes + shift rows
			for (int r = 0; r < 4; r++)
				t[c * 4 + r] = sbox[s[((c + r) % 4) * 4 + r]];
		if (round < 10)
			for (int c = 0; c < 4; c++) {             // mix columns
				uint8_t *col = &t[c * 4];
				uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
				col[0] = xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3;
				col[1] = a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3;
				col[2] = a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3);
				col[3] = (xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3);
			}
		for (int i = 0; i < 16; i++) s[i] = t[i] ^ rk[round * 16 + i];
	}
}

size_t aes128_cbc_encrypt(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len) {
	make_tables();
	uint8_t rk[176], prev[16];
	expand_key(key, rk);
	memcpy(prev, iv, 16);
	size_t pad = 16 - (len % 16);                      // PKCS7, like .NET's RijndaelManaged
	for (size_t i = 0; i < pad; i++) data[len + i] = (uint8_t)pad;
	len += pad;
	for (size_t off = 0; off < len; off += 16) {
		for (int i = 0; i < 16; i++) data[off + i] ^= prev[i];
		encrypt_block(rk, data + off);
		memcpy(prev, data + off, 16);
	}
	return len;
}

size_t aes128_cbc_decrypt(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len) {
	make_tables();
	uint8_t rk[176], prev[16], cur[16];
	expand_key(key, rk);
	memcpy(prev, iv, 16);
	len &= ~(size_t)15;
	for (size_t off = 0; off < len; off += 16) {
		memcpy(cur, data + off, 16);
		decrypt_block(rk, data + off);
		for (int i = 0; i < 16; i++) data[off + i] ^= prev[i];
		memcpy(prev, cur, 16);
	}
	if (len && data[len - 1] >= 1 && data[len - 1] <= 16) len -= data[len - 1];   // PKCS7 padding
	return len;
}
