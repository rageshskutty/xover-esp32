/* V2-05 SRC-SELECT host test: source table, selection, restore, `src` apply (ADR 0028 decision 3). */
#include <stdio.h>
#include <string.h>
#include "xosrc.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static bool s_avail1;
static bool a0(void) { return true; }
static bool a1(void) { return s_avail1; }
static bool a2(void) { return true; }
static const xosrc_entry_t TBL[] = { { 0U, "aux", a0 }, { 1U, "wifi", a1 }, { 2U, "usb", a2 } };
#define NTBL 3U

typedef struct { bool have; uint8_t stored; unsigned changes, saves; uint8_t last_change; bool fail_change, fail_save; } fake_t;
static bool f_load(void *c, uint8_t *id) { fake_t *f = c; if (f->have) { *id = f->stored; } return f->have; }
static bool f_save(void *c, uint8_t id) { fake_t *f = c; f->saves++; if (f->fail_save) { return false; } f->stored = id; f->have = true; return true; }
static bool f_change(void *c, uint8_t id) { fake_t *f = c; f->changes++; f->last_change = id; return !f->fail_change; }

static void setup(xosrc_t *s, fake_t *f)
{
    const xosrc_hooks_t h = { f_load, f_save, f_change, f };
    (void)memset(f, 0, sizeof *f);
    s_avail1 = false;
    (void)xosrc_init(s, TBL, NTBL, &h);
}

static int test_table_skips_unavailable(void)
{
    xosrc_t s; fake_t f; uint8_t ids[4]; setup(&s, &f);
    CHECK(xosrc_list(&s, ids, 4U) == 2U && ids[0] == 0U && ids[1] == 2U);
    s_avail1 = true;
    CHECK(xosrc_list(&s, ids, 4U) == 3U && ids[1] == 1U);
    CHECK(xosrc_list(&s, ids, 1U) == 1U);
    size_t n = 0U;
    const xosrc_entry_t *d = xosrc_default_table(&n);
    CHECK(n == 2U && d[0].id == XOSRC_ID_AUX && strcmp(d[0].name, "aux") == 0 && d[0].available());
    /* V2-10a: usb is listed only once the USB speaker started */
    CHECK(d[1].id == XOSRC_ID_USB && strcmp(d[1].name, "usb") == 0 && !d[1].available());
    xosrc_set_usb_available(true);
    CHECK(d[1].available());
    xosrc_set_usb_available(false);
    CHECK(!d[1].available());
    return 0;
}

static int test_unknown_or_unavailable(void)
{
    xosrc_t s; fake_t f; uint8_t id; setup(&s, &f);
    CHECK(xosrc_restore(&s) == XOSRC_OK);
    CHECK(xosrc_select(&s, 1U) == XOSRC_E_RANGE);      /* wifi unavailable */
    CHECK(xosrc_select(&s, 9U) == XOSRC_E_RANGE);      /* unknown id */
    CHECK(xosrc_apply_name(&s, "wifi") == XOSRC_E_RANGE);
    CHECK(xosrc_apply_name(&s, "nope") == XOSRC_E_RANGE);
    CHECK(xosrc_apply_name(&s, "") == XOSRC_E_RANGE);
    CHECK(xosrc_apply_name(&s, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == XOSRC_E_RANGE);
    CHECK(xosrc_apply_name(&s, NULL) == XOSRC_E_PARAM);
    CHECK(f.changes == 0U && f.saves == 0U);
    CHECK(xosrc_current(&s, &id) && id == 0U);
    return 0;
}

static int test_restore(void)
{
    xosrc_t s; fake_t f; uint8_t id; setup(&s, &f);
    f.have = true; f.stored = 2U;
    CHECK(xosrc_restore(&s) == XOSRC_OK && xosrc_current(&s, &id) && id == 2U);
    CHECK(f.changes == 0U && f.saves == 0U);
    setup(&s, &f);                                      /* missing */
    CHECK(xosrc_restore(&s) == XOSRC_OK && xosrc_current(&s, &id) && id == 0U);
    f.have = true; f.stored = 77U;                      /* unknown */
    CHECK(xosrc_restore(&s) == XOSRC_OK && xosrc_current(&s, &id) && id == 0U);
    f.stored = 1U;                                      /* known but unavailable */
    CHECK(xosrc_restore(&s) == XOSRC_OK && xosrc_current(&s, &id) && id == 0U);
    CHECK(f.saves == 0U);
    return 0;
}

static int test_noop_and_change(void)
{
    xosrc_t s; fake_t f; uint8_t id; setup(&s, &f);
    CHECK(xosrc_restore(&s) == XOSRC_OK);
    CHECK(xosrc_select(&s, 0U) == XOSRC_OK);            /* current: no ramp, no write */
    CHECK(xosrc_apply_name(&s, "aux") == XOSRC_OK);
    CHECK(f.changes == 0U && f.saves == 0U);
    CHECK(xosrc_apply_name(&s, "usb") == XOSRC_OK);
    CHECK(f.changes == 1U && f.last_change == 2U && f.saves == 1U && f.stored == 2U);
    CHECK(xosrc_current(&s, &id) && id == 2U);
    f.fail_change = true;
    CHECK(xosrc_select(&s, 0U) == XOSRC_E_IO);          /* ramp failed: unchanged, not saved */
    CHECK(xosrc_current(&s, &id) && id == 2U && f.saves == 1U && f.stored == 2U);
    return 0;
}

int main(void)
{
    if (test_table_skips_unavailable() != 0) { return 1; }
    if (test_unknown_or_unavailable() != 0) { return 1; }
    if (test_restore() != 0) { return 1; }
    if (test_noop_and_change() != 0) { return 1; }
    printf("test_xosrc OK\n");
    return 0;
}
