/* firmware/components/mp3dec/mp3dec_huff_types.h */
#ifndef MP3DEC_HUFF_TYPES_H
#define MP3DEC_HUFF_TYPES_H
#include <stdint.h>
typedef struct {
    uint8_t  hlen;     /* code length in bits, 1..24 */
    uint8_t  pad;
    uint32_t hcod;     /* code, MSB-aligned to bit 31 */
    uint8_t  x, y;
} hcode_t;
#endif