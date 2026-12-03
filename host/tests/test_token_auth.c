#include "xosec.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define TOKEN_HEX_LOWER "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
#define TOKEN_HEX_UPPER "000102030405060708090A0B0C0D0E0F101112131415161718191A1B1C1D1E1F"
#define TOKEN_HEX_BAD   "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1g"
#define BEARER_LEN      71U /* "Bearer " (7) + 64 hex */
#define HEADER_CAP      80U

static void make_header(char out[HEADER_CAP], const char *hex)
{
    memset(out, 0, HEADER_CAP);
    memcpy(out, XOSEC_BEARER_PREFIX, 7U);
    memcpy(&out[7], hex, XOSEC_TOKEN_HEX);
}

static int test_hex_to_token(void)
{
    uint8_t tok[XOSEC_TOKEN_BYTES];
    uint8_t expect[XOSEC_TOKEN_BYTES];
    for (size_t i = 0U; i < XOSEC_TOKEN_BYTES; i++) {
        expect[i] = (uint8_t)i;
    }
    CHECK(xosec_hex_to_token(TOKEN_HEX_LOWER, XOSEC_TOKEN_HEX, tok) == XOSEC_OK);
    CHECK(memcmp(tok, expect, XOSEC_TOKEN_BYTES) == 0);
    CHECK(xosec_hex_to_token(TOKEN_HEX_UPPER, XOSEC_TOKEN_HEX, tok) == XOSEC_OK);
    CHECK(memcmp(tok, expect, XOSEC_TOKEN_BYTES) == 0);
    CHECK(xosec_hex_to_token(TOKEN_HEX_LOWER, 63U, tok) == XOSEC_E_FORMAT);
    CHECK(xosec_hex_to_token(TOKEN_HEX_LOWER, 65U, tok) == XOSEC_E_FORMAT);
    CHECK(xosec_hex_to_token(TOKEN_HEX_BAD, XOSEC_TOKEN_HEX, tok) == XOSEC_E_FORMAT);
    for (size_t i = 0U; i < XOSEC_TOKEN_BYTES; i++) {
        CHECK(tok[i] == 0U);
    }
    return 0;
}

static int test_token_to_hex_round_trip(void)
{
    uint8_t tok[XOSEC_TOKEN_BYTES];
    char hex[XOSEC_TOKEN_HEX + 1U];
    for (size_t i = 0U; i < XOSEC_TOKEN_BYTES; i++) {
        tok[i] = (uint8_t)i;
    }
    xosec_token_to_hex(tok, hex);
    CHECK(strlen(hex) == XOSEC_TOKEN_HEX);
    CHECK(strcmp(hex, TOKEN_HEX_LOWER) == 0);
    CHECK(xosec_hex_to_token(hex, XOSEC_TOKEN_HEX, tok) == XOSEC_OK);
    for (size_t i = 0U; i < XOSEC_TOKEN_BYTES; i++) {
        CHECK(tok[i] == (uint8_t)i);
    }
    return 0;
}

static int test_bearer(void)
{
    uint8_t stored[XOSEC_TOKEN_BYTES];
    char header[HEADER_CAP];
    char bad[HEADER_CAP];
    CHECK(xosec_hex_to_token(TOKEN_HEX_LOWER, XOSEC_TOKEN_HEX, stored) == XOSEC_OK);

    make_header(header, TOKEN_HEX_LOWER);
    CHECK(xosec_check_bearer(stored, true, header, BEARER_LEN) == XOSEC_OK);

    make_header(bad, "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1e");
    CHECK(xosec_check_bearer(stored, true, bad, BEARER_LEN) == XOSEC_E_AUTH);

    make_header(bad, TOKEN_HEX_LOWER);
    bad[0] = 'b';
    CHECK(xosec_check_bearer(stored, true, bad, BEARER_LEN) == XOSEC_E_AUTH);

    make_header(bad, TOKEN_HEX_LOWER);
    bad[BEARER_LEN] = ' ';
    CHECK(xosec_check_bearer(stored, true, bad, BEARER_LEN + 1U) == XOSEC_E_AUTH);

    CHECK(xosec_check_bearer(stored, false, header, BEARER_LEN) == XOSEC_E_NOTOKEN);
    CHECK(xosec_check_bearer(stored, true, NULL, BEARER_LEN) == XOSEC_E_AUTH);
    return 0;
}

int main(void)
{
    if (test_hex_to_token() != 0) {
        return 1;
    }
    if (test_token_to_hex_round_trip() != 0) {
        return 1;
    }
    if (test_bearer() != 0) {
        return 1;
    }
    puts("PASS: test_token_auth");
    return 0;
}
