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
/* Worst case chain: 6 outputs x 16 filters (96 sections), 8-byte rounded, and the worst case
 * protection instance (dspprot_size_max()). Both are fixed by test_xocfg_build (ADR 0025). */
#define XOCFG_ARENA_BYTES  (27536U)
#define XOCFG_PROT_BYTES   (25584U)

/* Two chain arenas plus ONE dedicated protection instance. The protection never lives in a
 * chain arena: chain swaps and releases cannot touch it (ADR 0025, S4). */
typedef struct {
    uint64_t mem[XOCFG_ARENAS][XOCFG_ARENA_BYTES / 8U]; /* internal SRAM on target (static) */
    uint64_t prot_mem[XOCFG_PROT_BYTES / 8U];
    const dspchain_t *chain[XOCFG_ARENAS];
    dspprot_t *prot;              /* NULL until xocfg_build_protect succeeded */
    bool busy[XOCFG_ARENAS];      /* true while the engine may reference it */
} xocfg_arenas_t;

void xocfg_arenas_init(xocfg_arenas_t *a);

/* Builds the chain of cand into a free arena (offset 0), marks it busy and returns its index.
 * The protection part of cand is ignored. No free arena -> XO_E_BUSY. dspchain errors map:
 * E_RANGE->XO_E_RANGE, E_UNSTABLE->XO_E_UNSTABLE, E_NOMEM->XO_E_NOMEM, others->XO_E_PARAM.
 * On failure the arena stays free. */
xo_err_t xocfg_build(xocfg_arenas_t *a, const xocfg_candidate_t *cand, uint8_t *idx);

/* (Re)builds the dedicated protection instance from cand->prot at its fixed address. The caller
 * guarantees the engine is MUTED (the hook cannot run). On failure the previous instance is
 * untouched (dspprot_build is all-or-nothing). Same error mapping as above for dspprot. */
xo_err_t xocfg_build_protect(xocfg_arenas_t *a, const xocfg_candidate_t *cand);

/* Installs the dedicated protection hook on the engine (engine must be MUTED). XO_E_PARAM if no
 * instance was built. Called only at boot and after an admin commit while MUTED. */
xo_err_t xocfg_install_protect(const xocfg_arenas_t *a, dspengine_t *e);

/* Call after dspengine_take_retired returned r (non-NULL): frees the arena whose chain == r. */
xo_err_t xocfg_release(xocfg_arenas_t *a, const dspchain_t *r);

/* Frees an arena whose build was never activated (activation refused). */
xo_err_t xocfg_discard(xocfg_arenas_t *a, uint8_t idx);

#endif /* XOCFG_BUILD_H */
