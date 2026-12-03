/* V1-13 CFG-BUILD: two arenas, build and release bookkeeping. Core 0 only. */
#include "xocfg_build.h"

#define ARENA_ALIGN 8U

static xo_err_t map_chain(dspchain_err_t e)
{
    switch (e) {
    case DSPCHAIN_OK:         return XO_OK;
    case DSPCHAIN_E_RANGE:    return XO_E_RANGE;
    case DSPCHAIN_E_UNSTABLE: return XO_E_UNSTABLE;
    case DSPCHAIN_E_NOMEM:    return XO_E_NOMEM;
    default:                  return XO_E_PARAM;
    }
}

static xo_err_t map_prot(dspprot_err_t e)
{
    switch (e) {
    case DSPPROT_OK:         return XO_OK;
    case DSPPROT_E_RANGE:    return XO_E_RANGE;
    case DSPPROT_E_UNSTABLE: return XO_E_UNSTABLE;
    case DSPPROT_E_NOMEM:    return XO_E_NOMEM;
    default:                 return XO_E_PARAM;
    }
}

void xocfg_arenas_init(xocfg_arenas_t *a)
{
    if (a == NULL) {
        return;
    }
    for (uint8_t i = 0U; i < XOCFG_ARENAS; ++i) {
        a->chain[i] = NULL;
        a->prot[i] = NULL;
        a->busy[i] = false;
    }
}

static xo_err_t build_into(xocfg_arenas_t *a, uint8_t i, const xocfg_candidate_t *cand)
{
    uint8_t *base = (uint8_t *)a->mem[i];
    dspchain_t *chain = NULL;
    size_t used = 0U;
    xo_err_t rc = map_chain(dspchain_build(&cand->chain, base, XOCFG_ARENA_BYTES, &chain, &used));
    if (rc != XO_OK) {
        return rc;
    }
    const size_t off = (used + (ARENA_ALIGN - 1U)) & ~(size_t)(ARENA_ALIGN - 1U);
    if (off > XOCFG_ARENA_BYTES) {
        return XO_E_NOMEM;
    }
    dspprot_t *prot = NULL;
    size_t pused = 0U;
    rc = map_prot(dspprot_build(&cand->prot, base + off, XOCFG_ARENA_BYTES - off, &prot, &pused));
    if (rc != XO_OK) {
        return rc;
    }
    a->chain[i] = chain;
    a->prot[i] = prot;
    return XO_OK;
}

xo_err_t xocfg_build(xocfg_arenas_t *a, const xocfg_candidate_t *cand, uint8_t *idx)
{
    if (a == NULL || cand == NULL || idx == NULL) {
        return XO_E_PARAM;
    }
    for (uint8_t i = 0U; i < XOCFG_ARENAS; ++i) {
        if (a->busy[i]) {
            continue;
        }
        const xo_err_t rc = build_into(a, i, cand);
        if (rc != XO_OK) {
            a->chain[i] = NULL;
            a->prot[i] = NULL;
            return rc;
        }
        a->busy[i] = true;
        *idx = i;
        return XO_OK;
    }
    return XO_E_BUSY;
}

xo_err_t xocfg_install_protect(xocfg_arenas_t *a, uint8_t idx, dspengine_t *e)
{
    if (a == NULL || e == NULL || idx >= XOCFG_ARENAS || !a->busy[idx]) {
        return XO_E_PARAM;
    }
    float ceil_lin[DSPCHAIN_NUM_SLOTS];
    if (dspprot_ceilings(a->prot[idx], ceil_lin) != DSPPROT_OK) {
        return XO_E_PARAM;
    }
    const dspchain_err_t rc = dspengine_set_protect(e, dspprot_process, a->prot[idx],
                                                    dspprot_slot_mask(a->prot[idx]), ceil_lin);
    if (rc == DSPCHAIN_E_STATE) {
        return XO_E_BUSY;
    }
    return (rc == DSPCHAIN_OK) ? XO_OK : XO_E_PARAM;
}

xo_err_t xocfg_release(xocfg_arenas_t *a, const dspchain_t *r)
{
    if (a == NULL || r == NULL) {
        return XO_E_PARAM;
    }
    for (uint8_t i = 0U; i < XOCFG_ARENAS; ++i) {
        if (a->busy[i] && a->chain[i] == r) {
            a->busy[i] = false;
            a->chain[i] = NULL;
            a->prot[i] = NULL;
            return XO_OK;
        }
    }
    return XO_E_PARAM;
}

xo_err_t xocfg_discard(xocfg_arenas_t *a, uint8_t idx)
{
    if (a == NULL || idx >= XOCFG_ARENAS || !a->busy[idx]) {
        return XO_E_PARAM;
    }
    a->busy[idx] = false;
    a->chain[idx] = NULL;
    a->prot[idx] = NULL;
    return XO_OK;
}
