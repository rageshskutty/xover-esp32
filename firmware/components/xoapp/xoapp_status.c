/* D11 status object (ADR 0023). No protection values, no secrets. */
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "xoapp.h"
#include "xoapp_priv.h"

#define FW_COPY_MAX 48U
#define SEQ_TEXT_MAX 16U

static const char *const ENGINE_NAMES[] = { "MUTED", "RAMP_UP", "RUN", "RAMP_DOWN", "FAULT" };
#define ENGINE_COUNT (sizeof(ENGINE_NAMES) / sizeof(ENGINE_NAMES[0]))

/* Copies the version keeping only characters that need no JSON escaping. */
static void fw_copy(char *dst, size_t cap, const char *src)
{
    size_t n = 0U;
    for (size_t i = 0U; src[i] != '\0' && n + 1U < cap; ++i) {
        const char c = src[i];
        if (c >= ' ' && c <= '~' && c != '"' && c != '\\') {
            dst[n++] = c;
        }
    }
    dst[n] = '\0';
}

size_t xoapp_status_json(char *out, size_t cap)
{
    if (out == NULL || cap == 0U) {
        return 0U;
    }
    xoapp_snap_t s;
    xoapp_snapshot(&s);
    const esp_app_desc_t *desc = esp_app_get_description();
    char fw[FW_COPY_MAX];
    fw_copy(fw, sizeof fw, (desc != NULL) ? desc->version : "");
    const char *engine = ((unsigned)s.engine < ENGINE_COUNT) ? ENGINE_NAMES[s.engine] : "FAULT";
    char seq[SEQ_TEXT_MAX];
    if (s.have_committed) {
        (void)snprintf(seq, sizeof seq, "%lu", (unsigned long)s.committed_seq);
    } else {
        (void)snprintf(seq, sizeof seq, "null");
    }
    const int n = snprintf(out, cap,
        "{\"app\":\"%s\",\"engine\":\"%s\",\"mute_pin\":%d,\"committed_seq\":%s,\"dirty\":%s,"
        "\"fault_count\":%lu,\"underrun_blocks\":%lu,\"resync_count\":%lu,\"tx_timeouts\":%lu,"
        "\"admin_open\":%s,\"fw\":\"%s\"}",
        appsm_state_str(s.app), engine, s.mute_pin ? 1 : 0, seq, s.dirty ? "true" : "false",
        (unsigned long)s.fault_count, (unsigned long)s.underrun_blocks,
        (unsigned long)s.resync_count, (unsigned long)s.tx_timeouts,
        s.admin_open ? "true" : "false", fw);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return 0U;
    }
    return (size_t)n;
}
