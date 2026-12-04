#include "xosrc.h"

#include <string.h>

static bool aux_available(void)
{
    return true;   /* the PCM1808 AUX ADC is always fitted (ADR 0020) */
}

/* Set once at boot on core 0, before the source is restored and before any reader (V2-10a). */
static bool s_usb_available;

static bool usb_available(void)
{
    return s_usb_available;
}

void xosrc_set_usb_available(bool on)
{
    s_usb_available = on;
}

static const xosrc_entry_t DEFAULT_TABLE[] = {
    { XOSRC_ID_AUX, "aux", aux_available },
    { XOSRC_ID_USB, "usb", usb_available },
};

const xosrc_entry_t *xosrc_default_table(size_t *n)
{
    if (n != NULL) {
        *n = sizeof DEFAULT_TABLE / sizeof DEFAULT_TABLE[0];
    }
    return DEFAULT_TABLE;
}

xosrc_err_t xosrc_init(xosrc_t *s, const xosrc_entry_t *table, size_t n, const xosrc_hooks_t *hooks)
{
    if (s == NULL || table == NULL || n == 0U || hooks == NULL || hooks->load == NULL ||
        hooks->save == NULL || hooks->change == NULL) {
        return XOSRC_E_PARAM;
    }
    s->table = table;
    s->n = n;
    s->hooks = *hooks;
    s->current = 0U;
    s->have_current = false;
    return XOSRC_OK;
}

static const xosrc_entry_t *find_id(const xosrc_t *s, uint8_t id)
{
    for (size_t i = 0U; i < s->n; i++) {
        if (s->table[i].id == id) {
            return &s->table[i];
        }
    }
    return NULL;
}

static bool usable(const xosrc_entry_t *e)
{
    return e != NULL && e->available != NULL && e->available();
}

xosrc_err_t xosrc_restore(xosrc_t *s)
{
    if (s == NULL) {
        return XOSRC_E_PARAM;
    }
    uint8_t id = 0U;
    if (s->hooks.load(s->hooks.ctx, &id) && usable(find_id(s, id))) {
        s->current = id;
        s->have_current = true;
        return XOSRC_OK;
    }
    for (size_t i = 0U; i < s->n; i++) {
        if (usable(&s->table[i])) {
            s->current = s->table[i].id;
            s->have_current = true;
            return XOSRC_OK;
        }
    }
    s->have_current = false;
    return XOSRC_E_RANGE;
}

size_t xosrc_list(const xosrc_t *s, uint8_t *ids, size_t cap)
{
    size_t k = 0U;
    if (s == NULL || ids == NULL) {
        return 0U;
    }
    for (size_t i = 0U; i < s->n && k < cap; i++) {
        if (usable(&s->table[i])) {
            ids[k] = s->table[i].id;
            k++;
        }
    }
    return k;
}

const char *xosrc_name(const xosrc_t *s, uint8_t id)
{
    const xosrc_entry_t *e = (s != NULL) ? find_id(s, id) : NULL;
    return (e != NULL) ? e->name : NULL;
}

bool xosrc_current(const xosrc_t *s, uint8_t *id)
{
    if (s == NULL || id == NULL || !s->have_current) {
        return false;
    }
    *id = s->current;
    return true;
}

xosrc_err_t xosrc_select(xosrc_t *s, uint8_t id)
{
    if (s == NULL) {
        return XOSRC_E_PARAM;
    }
    if (!usable(find_id(s, id))) {
        return XOSRC_E_RANGE;
    }
    if (s->have_current && s->current == id) {
        return XOSRC_OK;
    }
    if (!s->hooks.change(s->hooks.ctx, id)) {
        return XOSRC_E_IO;
    }
    s->current = id;
    s->have_current = true;
    return s->hooks.save(s->hooks.ctx, id) ? XOSRC_OK : XOSRC_E_IO;
}

xosrc_err_t xosrc_apply_name(xosrc_t *s, const char *name)
{
    if (s == NULL || name == NULL) {
        return XOSRC_E_PARAM;
    }
    size_t len = 0U;
    while (len <= XOSRC_NAME_MAX && name[len] != '\0') {   /* bounded; strnlen is not C11 */
        len++;
    }
    if (len > XOSRC_NAME_MAX) {
        return XOSRC_E_RANGE;
    }
    for (size_t i = 0U; i < s->n; i++) {
        if (strcmp(s->table[i].name, name) == 0) {
            return xosrc_select(s, s->table[i].id);
        }
    }
    return XOSRC_E_RANGE;
}
