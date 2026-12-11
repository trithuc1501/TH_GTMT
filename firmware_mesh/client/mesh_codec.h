/* mesh_codec.h - Cau 3 NHOM7: nen + ma hoa goi cam bien BLE Mesh.
 * File nay GIONG HET nhau o client/ va server/ (tests/Makefile kiem tra bang cmp).
 *
 * Goi tin opcode 0x01 (8 byte = vua 1 segment Mesh: 11 byte access - 3 byte opcode vendor):
 *   [0..1] seq      uint16 LE   (de nguyen, dung lam nonce + dem mat goi)
 *   [2..3] temp     int16  LE   0.01 degC   \
 *   [4..5] hum      uint16 LE   0.01 %RH     > ma hoa AES-128-CTR dau-cuoi
 *          bit15 cua hum = co MOCK          /  (Client -> Server, Relay khong doc duoc)
 *   [6..7] press    uint16 LE   0.1 hPa    /
 */
#ifndef MESH_CODEC_H
#define MESH_CODEC_H

#include <stdbool.h>
#include <stdint.h>

#define MESH_PKT_LEN        8u
#define MESH_HUM_MOCK_BIT   0x8000u

typedef struct {
  uint16_t seq;
  int16_t  temp_cdeg;   /* 0.01 degC */
  uint16_t hum_cpct;    /* 0.01 %RH, 0..10000 */
  uint16_t press_dhpa;  /* 0.1 hPa (= 10 Pa), 3000..11000 */
  bool     mock;        /* firmware dang dung gia tri gia lap */
} mesh_sample_t;

void mesh_pack(const mesh_sample_t *s, uint8_t out[MESH_PKT_LEN]);
/* false neu gia tri nam ngoai dai vat ly hop le (goi hong / sai khoa). */
bool mesh_unpack(const uint8_t in[MESH_PKT_LEN], mesh_sample_t *s);
/* Ma hoa/giai ma tai cho byte 2..7 (CTR doi xung: goi 2 lan = ban goc). */
void mesh_crypt(uint8_t pkt[MESH_PKT_LEN]);
void aes128_encrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

#endif /* MESH_CODEC_H */
