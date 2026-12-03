#ifndef XOCFG_BUILD_H
#define XOCFG_BUILD_H

/*
 * V1-13 CFG-BUILD (ADR 0023 D5, HLD 3.4): two static arenas, build of a
 * validated candidate (chain + protection) into the free one, and release
 * bookkeeping. Core 0 only, pure (no ESP-IDF).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "xocfg.h"

#define XOCFG_ARENAS 2U
/* Worst case: 6 outputs x 16 filters (96 sections) chain + dspprot_size_max(), 8-byte rounded.
 * The value is fixed by test_xocfg_build and asserted at build time. */
#define XOCFG_ARENA_BYTES  (53120U)

typedef struct {
    uint64_t mem[XOCFG_ARENAS][XOCFG_ARENA_BYTES / 8U]; /* internal SRAM on target (static) */
    const dspchain_t *chain[XOCFG_ARENAS];
    dspprot_t *prot[XOCFG_ARENAS];
    bool busy[XOCFG_ARENAS];      /* true while the engine may reference it */
} xocfg_arenas_t;

void xocfg_arenas_init(xocfg_arenas_t *a);

/* Builds cand into a free arena: chain at offset 0, protection at the next 8-byte boundary.
 * Marks it busy and returns its index. No free arena -> XO_E_BUSY. dspchain/dspprot errors map:
 * E_RANGE->XO_E_RANGE, E_UNSTABLE->XO_E_UNSTABLE, E_NOMEM->XO_E_NOMEM, others->XO_E_PARAM.
 * On failure the arena stays free. */
xo_err_t xocfg_build(xocfg_arenas_t *a, const xocfg_candidate_t *cand, uint8_t *idx);

/* Installs arena idx's protection hook on the engine (engine must be MUTED).
 * A swap changes the chain but the engine has one protection hook; v1 apply keeps the same
 * protection (P1 makes it identical), so this is called only at boot and after an admin
 * commit while MUTED. */
xo_err_t xocfg_install_protect(xocfg_arenas_t *a, uint8_t idx, dspengine_t *e);

/* Call after dspengine_take_retired returned r (non-NULL): frees the arena whose chain == r. */
xo_err_t xocfg_release(xocfg_arenas_t *a, const dspchain_t *r);

/* Frees an arena whose build was never activated (activation refused). */
xo_err_t xocfg_discard(xocfg_arenas_t *a, uint8_t idx);

#endif /* XOCFG_BUILD_H */
