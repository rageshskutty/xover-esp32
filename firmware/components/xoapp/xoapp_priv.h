#ifndef XOAPP_PRIV_H
#define XOAPP_PRIV_H

/* Private to the xoapp component: the status snapshot shared by xoapp_idf.c and xoapp_status.c. */
#include <stdbool.h>
#include <stdint.h>
#include "appsm.h"
#include "dspchain.h"

typedef struct {
    appsm_state_t app;
    dspengine_state_t engine;
    bool mute_pin;
    bool have_committed;
    uint32_t committed_seq;
    bool dirty;
    uint32_t fault_count;
    uint32_t underrun_blocks;
    uint32_t resync_count;
    uint32_t tx_timeouts;
    bool admin_open;
} xoapp_snap_t;

void xoapp_snapshot(xoapp_snap_t *s);   /* lock free, any task */

#endif /* XOAPP_PRIV_H */
