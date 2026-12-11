/* Test tren PC cho mesh_codec.c (AES theo vector chuan + nen/giai nen + ma hoa). */
#include "../client/mesh_codec.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void hex(const char *s, uint8_t *out) { for (int i = 0; i < 16; i++) sscanf(s + 2 * i, "%2hhx", &out[i]); }

int main(void)
{
  uint8_t k[16], in[16], exp[16], out[16];
  /* FIPS-197 Appendix C.1 */
  hex("000102030405060708090a0b0c0d0e0f", k);
  hex("00112233445566778899aabbccddeeff", in);
  hex("69c4e0d86a7b0430d8cdb78070b4c55a", exp);
  aes128_encrypt_block(k, in, out);
  CHECK(memcmp(out, exp, 16) == 0);
  /* NIST SP 800-38A F.5.1 CTR-AES128, khoi keystream dau tien */
  hex("2b7e151628aed2a6abf7158809cf4f3c", k);
  hex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff", in);
  hex("ec8cdf7398607cb0f2d21675ea9ea1e4", exp);
  aes128_encrypt_block(k, in, out);
  CHECK(memcmp(out, exp, 16) == 0);

  mesh_sample_t a = {.seq = 513, .temp_cdeg = -1234, .hum_cpct = 6543, .press_dhpa = 10096, .mock = true}, b;
  uint8_t pkt[MESH_PKT_LEN], plain[MESH_PKT_LEN];
  mesh_pack(&a, pkt);
  memcpy(plain, pkt, sizeof(pkt));
  CHECK(mesh_unpack(pkt, &b) && b.seq == 513 && b.temp_cdeg == -1234 && b.hum_cpct == 6543
        && b.press_dhpa == 10096 && b.mock);
  mesh_crypt(pkt);
  CHECK(pkt[0] == plain[0] && pkt[1] == plain[1]);        /* seq de nguyen */
  CHECK(memcmp(pkt + 2, plain + 2, 6) != 0);              /* du lieu da bi ma hoa */
  mesh_crypt(pkt);
  CHECK(memcmp(pkt, plain, sizeof(pkt)) == 0);            /* giai ma = ban goc */

  a.seq = 514; mesh_pack(&a, pkt); mesh_crypt(pkt);       /* seq khac -> keystream khac */
  uint8_t pkt2[MESH_PKT_LEN]; a.seq = 515; mesh_pack(&a, pkt2); mesh_crypt(pkt2);
  CHECK(memcmp(pkt + 2, pkt2 + 2, 6) != 0);

  a.press_dhpa = 200; mesh_pack(&a, pkt);                 /* ngoai dai -> tu choi */
  CHECK(!mesh_unpack(pkt, &b));
  a.press_dhpa = 10096; a.hum_cpct = 10001; mesh_pack(&a, pkt);
  CHECK(!mesh_unpack(pkt, &b));

  printf(fails ? "%d test FAIL\n" : "OK: tat ca test codec dat\n", fails);
  return fails != 0;
}
