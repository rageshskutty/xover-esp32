/* V2-02 BLE-PROV: pure provisioning-mode logic and the "PoP is never logged" source check (ADR 0027). */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "xoprov_logic.h"

static int g_fail;
#define CHECK(cond) do { if (!(cond)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_flag_one_shot(void)
{
    bool clear = false;
    CHECK(xoprov_boot_decide(true, 1U, &clear) == XOPROV_BOOT_PROVISION);
    CHECK(clear);
    clear = false;
    CHECK(xoprov_boot_decide(false, 0U, &clear) == XOPROV_BOOT_NORMAL);
    CHECK(!clear);
    clear = false;
    CHECK(xoprov_boot_decide(true, 0U, &clear) == XOPROV_BOOT_NORMAL);
    CHECK(clear);
    clear = false;
    CHECK(xoprov_boot_decide(true, 2U, &clear) == XOPROV_BOOT_NORMAL);
    CHECK(clear);
    clear = false;
    CHECK(xoprov_boot_decide(true, 0xFFU, &clear) == XOPROV_BOOT_NORMAL);
    CHECK(clear);
    /* After the flag is cleared the next boot is normal. */
    CHECK(xoprov_boot_decide(false, 1U, &clear) == XOPROV_BOOT_NORMAL);
    CHECK(xoprov_boot_decide(true, 1U, NULL) == XOPROV_BOOT_NORMAL);
}

static void test_timeout(void)
{
    CHECK(XOPROV_TIMEOUT_MS == 180000U);
    CHECK(!xoprov_timed_out(1000U, 1000U, XOPROV_TIMEOUT_MS));
    CHECK(!xoprov_timed_out(1000U, 1000U + XOPROV_TIMEOUT_MS - 1U, XOPROV_TIMEOUT_MS));
    CHECK(xoprov_timed_out(1000U, 1000U + XOPROV_TIMEOUT_MS, XOPROV_TIMEOUT_MS));
    CHECK(xoprov_timed_out(1000U, 1000U + XOPROV_TIMEOUT_MS + 5000U, XOPROV_TIMEOUT_MS));
    /* uint32 wrap: start 100 ms before the wrap, so elapsed = now + 100. */
    CHECK(!xoprov_timed_out(0xFFFFFF9CU, 50U, XOPROV_TIMEOUT_MS));
    CHECK(!xoprov_timed_out(0xFFFFFF9CU, XOPROV_TIMEOUT_MS - 101U, XOPROV_TIMEOUT_MS));
    CHECK(xoprov_timed_out(0xFFFFFF9CU, XOPROV_TIMEOUT_MS - 100U, XOPROV_TIMEOUT_MS));
}

static void test_pop_format(void)
{
    uint8_t rnd[XOPROV_POP_LEN];
    char pop[XOPROV_POP_CAP];
    memset(rnd, 0, sizeof rnd);
    xoprov_pop_from_random(rnd, pop);
    CHECK(strcmp(pop, "0000000000") == 0);
    CHECK(xoprov_pop_valid(pop));
    for (size_t i = 0U; i < sizeof rnd; i++) {
        rnd[i] = (uint8_t)(i * 29U + 7U);
    }
    xoprov_pop_from_random(rnd, pop);
    CHECK(strlen(pop) == XOPROV_POP_LEN);
    CHECK(xoprov_pop_valid(pop));
    /* Every byte value maps into the alphabet: 32 distinct symbols, none of I L O U. */
    int seen[256] = {0};
    for (unsigned v = 0U; v < 256U; v++) {
        memset(rnd, (int)v, sizeof rnd);
        xoprov_pop_from_random(rnd, pop);
        CHECK(xoprov_pop_valid(pop));
        CHECK(pop[0] != 'I' && pop[0] != 'L' && pop[0] != 'O' && pop[0] != 'U');
        seen[(unsigned char)pop[0]] = 1;
    }
    int distinct = 0;
    for (int i = 0; i < 256; i++) {
        distinct += seen[i];
    }
    CHECK(distinct == 32);
}

static void test_pop_valid(void)
{
    CHECK(xoprov_pop_valid("0123456789"));
    CHECK(xoprov_pop_valid("ABCDEFGHJK"));
    CHECK(!xoprov_pop_valid(NULL));
    CHECK(!xoprov_pop_valid(""));
    CHECK(!xoprov_pop_valid("012345678"));      /* 9 */
    CHECK(!xoprov_pop_valid("01234567890"));    /* 11 */
    CHECK(!xoprov_pop_valid("abcdefghjk"));     /* lower case */
    CHECK(!xoprov_pop_valid("0123456I89"));     /* excluded symbol */
    CHECK(!xoprov_pop_valid("0123456 89"));
}

static void test_pop_stable(void)
{
    uint8_t rnd1[XOPROV_POP_LEN];
    uint8_t rnd2[XOPROV_POP_LEN];
    char first[XOPROV_POP_CAP];
    char second[XOPROV_POP_CAP];
    char third[XOPROV_POP_CAP];
    bool gen = false;
    for (size_t i = 0U; i < sizeof rnd1; i++) {
        rnd1[i] = (uint8_t)(i + 3U);
        rnd2[i] = (uint8_t)(200U - i);
    }
    /* First boot: nothing stored, generated. */
    xoprov_pop_resolve(NULL, rnd1, first, &gen);
    CHECK(gen);
    CHECK(xoprov_pop_valid(first));
    /* Later boots: the stored value is kept whatever the new random bytes are. */
    xoprov_pop_resolve(first, rnd2, second, &gen);
    CHECK(!gen);
    CHECK(strcmp(first, second) == 0);
    xoprov_pop_resolve(second, rnd1, third, &gen);
    CHECK(!gen);
    CHECK(strcmp(first, third) == 0);
    /* A corrupt stored value is replaced. */
    xoprov_pop_resolve("junk", rnd2, third, &gen);
    CHECK(gen);
    CHECK(xoprov_pop_valid(third));
    xoprov_pop_resolve("", rnd2, third, &gen);
    CHECK(gen);
}

static void test_name(void)
{
    const uint8_t mac[6] = {0x01U, 0x02U, 0x03U, 0x04U, 0xABU, 0x0FU};
    char name[XOPROV_NAME_CAP];
    xoprov_name(mac, name);
    CHECK(strcmp(name, "xover-prov-AB0F") == 0);
    CHECK(strlen(name) + 1U <= XOPROV_NAME_CAP);
}

static void test_creds(void)
{
    const uint8_t ssid[] = "Home";
    const uint8_t pass[] = "password1";
    uint8_t long_ssid[33];
    uint8_t long_pass[65];
    memset(long_ssid, 'a', sizeof long_ssid);
    memset(long_pass, 'b', sizeof long_pass);
    CHECK(xoprov_creds_valid(ssid, 4U, pass, 9U));
    CHECK(xoprov_creds_valid(ssid, 4U, pass, 0U));             /* open network */
    CHECK(!xoprov_creds_valid(ssid, 0U, pass, 9U));            /* empty ssid */
    CHECK(xoprov_creds_valid(long_ssid, 32U, pass, 9U));
    CHECK(!xoprov_creds_valid(long_ssid, 33U, pass, 9U));
    CHECK(!xoprov_creds_valid(ssid, 4U, pass, 7U));            /* too short for WPA */
    CHECK(xoprov_creds_valid(ssid, 4U, pass, 8U));
    CHECK(xoprov_creds_valid(ssid, 4U, long_pass, 64U));
    CHECK(!xoprov_creds_valid(ssid, 4U, long_pass, 65U));
    CHECK(!xoprov_creds_valid(NULL, 4U, pass, 9U));
    CHECK(!xoprov_creds_valid(ssid, 4U, NULL, 9U));
    CHECK(xoprov_creds_valid(ssid, 4U, NULL, 0U));
    const uint8_t nul_ssid[] = {'a', 0, 'b'};
    CHECK(!xoprov_creds_valid(nul_ssid, 3U, pass, 9U));
    const uint8_t nul_pass[] = {'p', 'a', 's', 's', 'w', 'o', 'r', 0, 'd'};
    CHECK(!xoprov_creds_valid(ssid, 4U, nul_pass, 9U));
}

/* Reads one source file and checks that no ESP_LOG statement (from "ESP_LOG" to the next ';')
 * mentions the proof of possession by name. */
static int scan_no_pop_in_log(const char *path)
{
    static char buf[65536];
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        printf("FAIL cannot open %s\n", path);
        return 1;
    }
    const size_t n = fread(buf, 1U, sizeof buf - 1U, f);
    (void)fclose(f);
    buf[n] = '\0';
    int bad = 0;
    int stmts = 0;
    for (char *p = strstr(buf, "ESP_LOG"); p != NULL; p = strstr(p + 1, "ESP_LOG")) {
        char *end = strchr(p, ';');
        if (end == NULL) {
            end = buf + n;
        }
        stmts++;
        for (char *q = p; q + 2 < end; q++) {
            if (tolower((unsigned char)q[0]) == 'p' && tolower((unsigned char)q[1]) == 'o' &&
                tolower((unsigned char)q[2]) == 'p') {
                printf("FAIL %s: ESP_LOG statement mentions pop\n", path);
                bad = 1;
                break;
            }
        }
    }
    printf("%s: %d ESP_LOG statements scanned\n", path, stmts);
    return bad;
}

static void test_pop_not_logged(void)
{
    g_fail += scan_no_pop_in_log(XOPROV_IDF_SRC);
    g_fail += scan_no_pop_in_log(XOCONS_IDF_SRC);
}

int main(void)
{
    test_flag_one_shot();
    test_timeout();
    test_pop_format();
    test_pop_valid();
    test_pop_stable();
    test_name();
    test_creds();
    test_pop_not_logged();
    if (g_fail != 0) {
        printf("test_xoprov: %d failure(s)\n", g_fail);
        return 1;
    }
    printf("test_xoprov: PASS\n");
    return 0;
}
