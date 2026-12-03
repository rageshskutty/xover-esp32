#ifndef DSPTASK_H
#define DSPTASK_H

#include <stdint.h>
#include "esp_err.h"
#include "dspchain.h"

#define DSPTASK_CORE        1
#define DSPTASK_PRIO        20
#define DSPTASK_STACK       6144
#define DSPTASK_PREFILL     128U    /* frames, ADR 0023 D2 */
#define DSPTASK_PREFILL_MS  50U
#define DSPTASK_BACKLOG_MAX 1024U
#define DSPTASK_WRITE_TIMEOUT_MS 20U

typedef struct {
    uint32_t underrun_blocks, resync_count, tx_timeouts, blocks;
} dsptask_stats_t;

/* Creates the task. The engine must be initialised (dspengine_init) and outlive the task.
 * tdmout_init and audiosrc_init must have succeeded. ESP_ERR_INVALID_STATE if already running. */
esp_err_t dsptask_start(dspengine_t *e);

void dsptask_get_stats(dsptask_stats_t *out);  /* any task; reads atomics */

#endif /* DSPTASK_H */
