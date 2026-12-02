/*
 * T42: PCM1808 I2S slot -> signed 32-bit sample.
 *
 * The PCM1808 sends 24-bit signed PCM, left-aligned in a 32-bit I2S slot:
 *
 *     bit 31                     bit 8   bit 7   bit 0
 *     +--------------------------+-------+---------+
 *     | signed 24-bit PCM value  | pad   |  pad    |
 *     +--------------------------+-------+---------+
 *
 * Valid PCM data lives in bits 31:8. Bits 7:0 are padding and are discarded.
 * The result is the 24-bit signed value sign-extended into int32_t, range
 * -8388608 .. +8388607.
 *
 * No ESP-IDF headers. Safe to include from host tests.
 */
#pragma once

#include <stdint.h>
#include <string.h>

static inline int32_t pcm1808_slot_to_s32(int32_t raw_slot)
{
    /* Logical right shift on an unsigned type is well defined. */
    uint32_t u = (uint32_t)raw_slot >> 8;

    /* Sign-extend from bit 23 to bit 31. */
    if ((u & 0x00800000u) != 0u) {
        u |= 0xFF000000u;
    }

    /* Bitwise reinterpret uint32_t -> int32_t without an implementation-defined cast. */
    int32_t out;
    memcpy(&out, &u, sizeof(out));
    return out;
}
