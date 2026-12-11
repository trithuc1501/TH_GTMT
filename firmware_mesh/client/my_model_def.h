/* my_model_def.h - Cau 3 NHOM7 (phat trien tu Lab 6). GIONG HET o client/ va server/;
 * provisioner/app.c dung cung cac gia tri ID/dia chi nhom (sua thi sua ca 2 noi). */
#ifndef MY_MODEL_DEF_H_
#define MY_MODEL_DEF_H_

#include <stdint.h>

#define PRIMARY_ELEMENT        0
#define VENDOR_ID              0x1221
#define MY_VENDOR_SERVER_ID    0x1111
#define MY_VENDOR_CLIENT_ID    0x2222
#define MY_VENDOR_RELAY_ID     0x3333   /* model Relay nam tren board Provisioner */

/* Dia chi nhom (Provisioner cau hinh pub/sub theo cac dia chi nay) */
#define GRP_ACK_TO_CLIENT      0xC001   /* Server gui ACK  -> Client subscribe     */
#define GRP_TO_SERVER          0xC002   /* Relay chuyen tiep -> Server subscribe   */
#define GRP_TO_RELAY           0xC003   /* Client publish   -> Relay subscribe     */

#define sensor_status          0x01     /* 8 byte: seq + du lieu nen + ma hoa (mesh_codec.h) */
#define sensor_ack             0x05     /* 2 byte: seq Server da nhan (do RTT, mat goi)      */
#define NUMBER_OF_OPCODES      2

#define SAMPLE_PERIOD_MS       2000u    /* chu ky do cua Client, Server bao len PC trong $DATA */

typedef struct {
  uint16_t elem_index;
  uint16_t vendor_id;
  uint16_t model_id;
  uint8_t publish; // publish - 1, not - 0
  uint8_t opcodes_len;
  uint8_t opcodes_data[NUMBER_OF_OPCODES];
} my_model_t;

#endif /* MY_MODEL_DEF_H_ */
