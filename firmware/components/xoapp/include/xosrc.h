#ifndef XOSRC_H
#define XOSRC_H

/*
 * Input source table and selection (ADR 0028 decision 3, V2-05). Pure C, no ESP-IDF: the ramp
 * and the NVS access are injected as hooks, so the logic is host-tested.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOSRC_NAME_MAX 32U   /* X3: strings <= 32 chars */
#define XOSRC_ID_AUX   0U
#define XOSRC_ID_USB   1U   /* V2-10a USB speaker (ADR 0031) */

typedef enum { XOSRC_OK = 0, XOSRC_E_PARAM, XOSRC_E_RANGE, XOSRC_E_IO } xosrc_err_t;

typedef struct {
    uint8_t id;
    const char *name;
    bool (*available)(void);
} xosrc_entry_t;

typedef struct {
    bool (*load)(void *ctx, uint8_t *id);       /* stored id; false if none */
    bool (*save)(void *ctx, uint8_t id);        /* persist the id; false on failure */
    bool (*change)(void *ctx, uint8_t id);      /* ramp down, switch, ramp up (S7); false on failure */
    void *ctx;
} xosrc_hooks_t;

typedef struct {
    const xosrc_entry_t *table;
    size_t n;
    xosrc_hooks_t hooks;
    uint8_t current;
    bool have_current;
} xosrc_t;

/* aux (always available) and usb (available only after xosrc_set_usb_available(true)). */
const xosrc_entry_t *xosrc_default_table(size_t *n);
/* V2-10a: marks the usb entry available (the USB speaker started). Call before xosrc_restore. */
void xosrc_set_usb_available(bool on);

xosrc_err_t xosrc_init(xosrc_t *s, const xosrc_entry_t *table, size_t n, const xosrc_hooks_t *hooks);
/* Boot: the stored id if it is in the table and available, else the first available source.
 * No ramp and no write. XOSRC_E_RANGE if no source is available. */
xosrc_err_t xosrc_restore(xosrc_t *s);
/* Ids of the available entries, in table order; returns the count (at most cap). */
size_t xosrc_list(const xosrc_t *s, uint8_t *ids, size_t cap);
/* Name for an id, NULL if unknown. */
const char *xosrc_name(const xosrc_t *s, uint8_t id);
/* Select by id. Unknown or unavailable: XOSRC_E_RANGE, nothing changes. Same as current: XOSRC_OK,
 * no hook is called. XOSRC_E_IO if the change hook fails (nothing changes) or the save fails. */
xosrc_err_t xosrc_select(xosrc_t *s, uint8_t id);
/* The `src` field of /api/user: name -> id, then xosrc_select. A name longer than XOSRC_NAME_MAX
 * or not in the table is XOSRC_E_RANGE. */
xosrc_err_t xosrc_apply_name(xosrc_t *s, const char *name);
bool xosrc_current(const xosrc_t *s, uint8_t *id);

#endif /* XOSRC_H */
