#include "userap_plan.h"

#include <string.h>

#define ALPHABET_MASK 0x1FU   /* 32 symbols */
#define PRINTABLE_MIN 0x20
#define PRINTABLE_MAX 0x7E
#define SSID_PREFIX   "xover-"
#define MAC_HI        4U
#define MAC_LO        5U
#define NIBBLE        4U
#define NIBBLE_MASK   0x0FU

void userap_hand_init(userap_hand_t *h, bool enabled)
{
    h->enabled = enabled;
    h->window = false;
    h->user_up = false;
    h->portal = false;
    h->portal_up = false;
}

void userap_hand_event(userap_hand_t *h, userap_ev_t ev)
{
    switch (ev) {
    case USERAP_EV_WINDOW_OPEN:
        h->window = true;
        h->portal = false; /* the window outranks the setup network and ends it */
        break;
    case USERAP_EV_WINDOW_CLOSED:
        h->window = false;
        break;
    case USERAP_EV_ENABLE:
        h->enabled = true;
        break;
    case USERAP_EV_DISABLE:
        h->enabled = false;
        break;
    case USERAP_EV_PORTAL_OPEN:
        h->portal = !h->window;
        break;
    case USERAP_EV_PORTAL_CLOSE:
        h->portal = false;
        break;
    default:
        break;
    }
}

userap_act_t userap_hand_next(const userap_hand_t *h)
{
    if (h->user_up && (h->window || !h->enabled || h->portal)) {
        return USERAP_ACT_STOP_USER;
    }
    if (h->portal_up && (h->window || !h->portal)) {
        return USERAP_ACT_STOP_PORTAL;
    }
    if (h->user_up || h->portal_up || h->window) {
        return USERAP_ACT_NONE;
    }
    if (h->portal) {
        return USERAP_ACT_START_PORTAL;
    }
    return h->enabled ? USERAP_ACT_START_USER : USERAP_ACT_NONE;
}

void userap_hand_done(userap_hand_t *h, userap_act_t act, bool ok)
{
    if (act == USERAP_ACT_STOP_USER) {
        h->user_up = false;
    } else if (act == USERAP_ACT_START_USER) {
        h->user_up = ok && !h->window;
    } else if (act == USERAP_ACT_STOP_PORTAL) {
        h->portal_up = false;
    } else if (act == USERAP_ACT_START_PORTAL) {
        h->portal_up = ok && !h->window;
        h->portal = h->portal && ok;
    }
}

bool userap_hand_admin_ap_allowed(const userap_hand_t *h)
{
    return !h->user_up && !h->portal_up;
}

bool userap_pass_valid(const char *pass)
{
    if (pass == NULL) {
        return false;
    }
    size_t n = 0U;
    while (pass[n] != '\0') {
        if (pass[n] < PRINTABLE_MIN || pass[n] > PRINTABLE_MAX || n >= USERAP_PASS_MAX) {
            return false;
        }
        n++;
    }
    return n >= USERAP_PASS_MIN;
}

void userap_pass_generate(const uint8_t rnd[USERAP_PASS_GEN_LEN], char out[USERAP_PASS_GEN_LEN + 1U])
{
    static const char alphabet[] = "23456789abcdefghijkmnpqrstuvwxyz";   /* no 0 1 l o */
    for (size_t i = 0U; i < USERAP_PASS_GEN_LEN; i++) {
        out[i] = alphabet[rnd[i] & ALPHABET_MASK];
    }
    out[USERAP_PASS_GEN_LEN] = '\0';
}

size_t userap_ssid(const uint8_t mac[6], char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    const size_t prefix = sizeof(SSID_PREFIX) - 1U;
    if (mac == NULL || out == NULL || cap < USERAP_SSID_BUF) {
        return 0U;
    }
    (void)memcpy(out, SSID_PREFIX, prefix);
    out[prefix + 0U] = hex[(mac[MAC_HI] >> NIBBLE) & NIBBLE_MASK];
    out[prefix + 1U] = hex[mac[MAC_HI] & NIBBLE_MASK];
    out[prefix + 2U] = hex[(mac[MAC_LO] >> NIBBLE) & NIBBLE_MASK];
    out[prefix + 3U] = hex[mac[MAC_LO] & NIBBLE_MASK];
    out[prefix + 4U] = '\0';
    return prefix + 4U;
}
