/* BLE-PROV (ADR 0027): pure provisioning-mode decisions. No allocation, no logging. */
#include "xoprov_logic.h"

#include <string.h>

#define POP_ALPHABET_MASK 0x1FU   /* 32 symbols, so a byte maps without bias */
#define NAME_PREFIX       "xover-prov-"
#define NIBBLE_BITS       4U
#define NIBBLE_MASK       0x0FU
#define MAC_LAST          5U
#define MAC_PREV          4U

static const char k_pop_alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
static const char k_hex[] = "0123456789ABCDEF";

xoprov_boot_t xoprov_boot_decide(bool have, uint8_t value, bool *clear)
{
    if (clear == NULL) {
        return XOPROV_BOOT_NORMAL;
    }
    *clear = have;
    if (have && (value == XOPROV_FLAG_SET)) {
        return XOPROV_BOOT_PROVISION;
    }
    return XOPROV_BOOT_NORMAL;
}

bool xoprov_timed_out(uint32_t start_ms, uint32_t now_ms, uint32_t timeout_ms)
{
    return (uint32_t)(now_ms - start_ms) >= timeout_ms;
}

void xoprov_pop_from_random(const uint8_t rnd[XOPROV_POP_LEN], char out[XOPROV_POP_CAP])
{
    for (size_t i = 0U; i < XOPROV_POP_LEN; i++) {
        out[i] = k_pop_alphabet[rnd[i] & POP_ALPHABET_MASK];
    }
    out[XOPROV_POP_LEN] = '\0';
}

bool xoprov_pop_valid(const char *s)
{
    if (s == NULL) {
        return false;
    }
    for (size_t i = 0U; i < XOPROV_POP_LEN; i++) {
        if ((s[i] == '\0') || (memchr(k_pop_alphabet, s[i], sizeof(k_pop_alphabet) - 1U) == NULL)) {
            return false;
        }
    }
    return s[XOPROV_POP_LEN] == '\0';
}

void xoprov_pop_resolve(const char *stored, const uint8_t rnd[XOPROV_POP_LEN],
                        char out[XOPROV_POP_CAP], bool *generated)
{
    const bool keep = xoprov_pop_valid(stored);
    if (keep) {
        memcpy(out, stored, XOPROV_POP_CAP);
    } else {
        xoprov_pop_from_random(rnd, out);
    }
    if (generated != NULL) {
        *generated = !keep;
    }
}

void xoprov_name(const uint8_t mac[6], char out[XOPROV_NAME_CAP])
{
    const size_t n = sizeof(NAME_PREFIX) - 1U;
    memcpy(out, NAME_PREFIX, n);
    out[n] = k_hex[(mac[MAC_PREV] >> NIBBLE_BITS) & NIBBLE_MASK];
    out[n + 1U] = k_hex[mac[MAC_PREV] & NIBBLE_MASK];
    out[n + 2U] = k_hex[(mac[MAC_LAST] >> NIBBLE_BITS) & NIBBLE_MASK];
    out[n + 3U] = k_hex[mac[MAC_LAST] & NIBBLE_MASK];
    out[n + 4U] = '\0';
}

bool xoprov_creds_valid(const uint8_t *ssid, size_t ssid_len, const uint8_t *pass, size_t pass_len)
{
    if ((ssid == NULL) || (ssid_len < 1U) || (ssid_len > XOPROV_SSID_MAX)) {
        return false;
    }
    if (memchr(ssid, 0, ssid_len) != NULL) {
        return false;
    }
    if (pass_len == 0U) {
        return true;
    }
    if ((pass == NULL) || (pass_len < XOPROV_PASS_MIN_SET) || (pass_len > XOPROV_PASS_MAX)) {
        return false;
    }
    return memchr(pass, 0, pass_len) == NULL;
}
