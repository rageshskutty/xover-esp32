/* V1-12 CFG-VALIDATE: xocfg_validate order, S6 over every invalid fixture. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "cfg_fixtures.h"
#include "xocfg.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static xocfg_candidate_t g_cand;
static xocfg_candidate_t g_ref;

static char *read_path(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    char *buf = NULL;
    if (fseek(f, 0L, SEEK_END) == 0) {
        const long n = ftell(f);
        if (n > 0L && fseek(f, 0L, SEEK_SET) == 0) {
            buf = malloc((size_t)n + 1U);
            if (buf != NULL) {
                *len = fread(buf, 1U, (size_t)n, f);
                buf[*len] = '\0';
            }
        }
    }
    (void)fclose(f);
    return buf;
}

static char *read_file(const char *name, size_t *len)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/%s", CONFIGS_DIR, name);
    return read_path(path, len);
}

/* Body without "_expect"; *expect gets the code. NULL if not parseable JSON. */
static char *strip_expect(const char *raw, size_t len, char *expect, size_t expect_size)
{
    cJSON *root = cJSON_ParseWithLength(raw, len);
    if (root == NULL) {
        return NULL;
    }
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(root, "_expect");
    (void)snprintf(expect, expect_size, "%s", cJSON_IsString(e) ? e->valuestring : "");
    cJSON_DeleteItemFromObjectCaseSensitive(root, "_expect");
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return body;
}

static xo_err_t run(const char *body, const prot_block_t *committed, xocfg_mode_t mode)
{
    return xocfg_validate(body, strlen(body), committed, mode, &g_cand);
}

static int test_example_2way_sub(void)
{
    size_t len = 0U;
    char *raw = read_file("example_2way_sub.json", &len);
    CHECK(raw != NULL);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_ref) == XO_OK);
    CHECK(g_ref.slot_mask == 0x7U);
    CHECK(strcmp(g_ref.id[0], "left_woofer") == 0);
    CHECK(strcmp(g_ref.id[1], "right_woofer") == 0);
    CHECK(strcmp(g_ref.id[2], "subwoofer") == 0);
    CHECK(g_ref.id[3][0] == '\0');
    CHECK(g_ref.chain.n_outputs == 3U);
    const prot_block_t committed = g_ref.block;

    CHECK(xocfg_validate(raw, len, &committed, XOCFG_MODE_NETWORK, &g_cand) == XO_OK);
    CHECK(xocfg_validate(raw, len, &committed, XOCFG_MODE_BOOT, &g_cand) == XO_OK);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_NETWORK, &g_cand) == XO_E_PROTECT_LOCKED);
    CHECK(g_cand.slot_mask == 0U && g_cand.block.n_outputs == 0U);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_BOOT, &g_cand) == XO_E_PROTECT_LOCKED);

    prot_block_t changed = committed;
    changed.out[0].peak_threshold_dbfs += 0.001;
    CHECK(xocfg_validate(raw, len, &changed, XOCFG_MODE_NETWORK, &g_cand) == XO_E_PROTECT_LOCKED);
    CHECK(xocfg_validate(raw, len, &changed, XOCFG_MODE_BOOT, &g_cand) == XO_E_PROTECT_LOCKED);
    CHECK(xocfg_validate(raw, len, &changed, XOCFG_MODE_ADMIN, &g_cand) == XO_OK);
    CHECK(xocfg_validate(NULL, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_E_PARAM);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, NULL) == XO_E_PARAM);
    free(raw);
    printf("  example_2way_sub: mask 0x%X\n", (unsigned)g_ref.slot_mask);
    return 0;
}

/* V2-11: the admin-page template (comments removed) is accepted by the firmware validator, and its
 * protection block is locked like any other once committed (S4). */
static int test_example_template(void)
{
    size_t len = 0U;
    char *raw = read_file("example_template.json", &len);
    CHECK(raw != NULL);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_ref) == XO_OK);
    CHECK(g_ref.slot_mask == 0x1FU);
    CHECK(g_ref.chain.n_outputs == 5U);
    CHECK(g_ref.block.n_outputs == 5U);
    const prot_block_t committed = g_ref.block;
    CHECK(xocfg_validate(raw, len, &committed, XOCFG_MODE_NETWORK, &g_cand) == XO_OK);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_NETWORK, &g_cand) == XO_E_PROTECT_LOCKED);
    free(raw);
    printf("  example_template: mask 0x%X\n", (unsigned)g_ref.slot_mask);
    return 0;
}

static int test_unprovisioned(void)
{
    static const char *const names[] = { "example_lr4_lowpass.json", "example_lr_difference.json",
                                         "example_weight_boundaries.json" };
    for (size_t i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
        size_t len = 0U;
        char *raw = read_file(names[i], &len);
        CHECK(raw != NULL);
        CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_E_UNPROVISIONED);
        CHECK(xocfg_validate(raw, len, &g_ref.block, XOCFG_MODE_NETWORK, &g_cand) == XO_E_UNPROVISIONED);
        CHECK(xocfg_validate(raw, len, &g_ref.block, XOCFG_MODE_BOOT, &g_cand) == XO_E_UNPROVISIONED);
        free(raw);
    }
    return 0;
}

static int test_s6_invalid_fixtures(void)
{
    const size_t n = sizeof(CFG_INVALID) / sizeof(CFG_INVALID[0]);
    char expect[32];
    CHECK(n >= 36U);
    for (size_t i = 0U; i < n; ++i) {
        size_t len = 0U;
        char *raw = read_path(CFG_INVALID[i], &len);
        CHECK(raw != NULL);
        char *body = strip_expect(raw, len, expect, sizeof(expect));
        if (body == NULL) {
            /* not JSON at all (NaN literal): schema rejection */
            body = raw;
            raw = NULL;
            (void)snprintf(expect, sizeof(expect), "E_SCHEMA");
        }
        free(raw);
        const xo_err_t rc = run(body, NULL, XOCFG_MODE_ADMIN);
        if (rc == XO_OK || strcmp(xo_err_str(rc), expect) != 0) {
            fprintf(stderr, "  %s: got %s, expected %s\n", CFG_INVALID[i], xo_err_str(rc), expect);
        }
        CHECK(rc != XO_OK);
        CHECK(strcmp(xo_err_str(rc), expect) == 0);
        CHECK(g_cand.slot_mask == 0U && g_cand.block.n_outputs == 0U);
        CHECK(run(body, &g_ref.block, XOCFG_MODE_NETWORK) != XO_OK);
        free(body);
    }
    printf("invalid fixtures: %u, all rejected with their _expect code\n", (unsigned)n);
    return 0;
}

static int test_stacked_boosts(void)
{
    size_t len = 0U;
    char *raw = read_file("example_2way_sub.json", &len);
    CHECK(raw != NULL);
    cJSON *root = cJSON_ParseWithLength(raw, len);
    free(raw);
    CHECK(root != NULL);
    const cJSON *outs = cJSON_GetObjectItemCaseSensitive(root, "outputs");
    cJSON *o0 = cJSON_GetArrayItem(outs, 0);
    cJSON *filters = cJSON_CreateArray();
    CHECK(filters != NULL);
    /* the example's own hp2/lp2 would attenuate 1 kHz: replace the chain by the three boosts */
    cJSON_ReplaceItemInObjectCaseSensitive(o0, "filters", filters);
    for (int k = 0; k < 3; ++k) {
        cJSON *f = cJSON_CreateObject();
        CHECK(f != NULL);
        (void)cJSON_AddStringToObject(f, "type", "peq");
        (void)cJSON_AddNumberToObject(f, "f_hz", 1000.0);
        (void)cJSON_AddNumberToObject(f, "q", 1.0);
        (void)cJSON_AddNumberToObject(f, "gain_db", 12.0);
        cJSON_AddItemToArray(filters, f);
    }
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    CHECK(body != NULL);
    CHECK(run(body, NULL, XOCFG_MODE_ADMIN) == XO_E_PROTECT);
    CHECK(run(body, &g_ref.block, XOCFG_MODE_NETWORK) == XO_E_PROTECT);
    free(body);
    return 0;
}

/* ADR 0017 (amended 2026-12-04): output 0 of the example with n +12 dB boosts at 1 kHz and its
 * protection record cap set to cap_db (cap_db < 0 leaves the default +18 dB). */
static char *boosted_example(int n, double cap_db)
{
    size_t len = 0U;
    char *raw = read_file("example_2way_sub.json", &len);
    if (raw == NULL) {
        return NULL;
    }
    cJSON *root = cJSON_ParseWithLength(raw, len);
    free(raw);
    if (root == NULL) {
        return NULL;
    }
    cJSON *o0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, "outputs"), 0);
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(o0, "id");
    cJSON *filters = cJSON_CreateArray();
    cJSON_ReplaceItemInObjectCaseSensitive(o0, "filters", filters);
    for (int k = 0; k < n; ++k) {
        cJSON *f = cJSON_CreateObject();
        (void)cJSON_AddStringToObject(f, "type", "peq");
        (void)cJSON_AddNumberToObject(f, "f_hz", 1000.0);
        (void)cJSON_AddNumberToObject(f, "q", 1.0);
        (void)cJSON_AddNumberToObject(f, "gain_db", 12.0);
        cJSON_AddItemToArray(filters, f);
    }
    const cJSON *recs = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(root, "protection"), "outputs");
    const cJSON *r = NULL;
    cJSON_ArrayForEach(r, recs) {
        const cJSON *rid = cJSON_GetObjectItemCaseSensitive(r, "id");
        if (cap_db >= 0.0 && cJSON_IsString(rid) && cJSON_IsString(id) &&
            strcmp(rid->valuestring, id->valuestring) == 0) {
            (void)cJSON_AddNumberToObject((cJSON *)r, "peak_gain_cap_db", cap_db);
        }
    }
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return body;
}

static int test_cap24_warn(void)
{
    char *b = boosted_example(2, -1.0); /* about +21 dB (output gain -3) against the default +18 dB cap */
    CHECK(b != NULL);
    CHECK(run(b, NULL, XOCFG_MODE_ADMIN) == XO_E_PROTECT);
    free(b);
    b = boosted_example(2, 24.0);
    CHECK(b != NULL);
    CHECK(run(b, NULL, XOCFG_MODE_ADMIN) == XO_OK);
    CHECK(xocfg_peak_warn(&g_cand));
    printf("two +12 dB boosts, cap 24: accepted, peak %.4f dB, W_PEAK_GAIN_HIGH\n", g_cand.max_db[0]);
    free(b);
    b = boosted_example(3, 24.0); /* S6: +36 dB still rejected under the highest cap */
    CHECK(b != NULL);
    CHECK(run(b, NULL, XOCFG_MODE_ADMIN) == XO_E_PROTECT);
    CHECK(!xocfg_peak_warn(&g_cand)); /* zeroed on failure */
    free(b);
    b = boosted_example(2, 24.5);
    CHECK(b != NULL);
    CHECK(run(b, NULL, XOCFG_MODE_ADMIN) == XO_E_SCHEMA); /* schema maximum 24 */
    free(b);
    b = boosted_example(1, 24.0);
    CHECK(b != NULL);
    CHECK(run(b, NULL, XOCFG_MODE_ADMIN) == XO_OK);
    CHECK(!xocfg_peak_warn(&g_cand));
    free(b);
    CHECK(!xocfg_peak_warn(NULL));
    return 0;
}

static int test_err_str(void)
{
    static const char *const names[] = { "OK", "E_PARAM", "E_SCHEMA", "E_RESOURCE", "E_RANGE",
        "E_UNSTABLE", "E_PROTECT", "E_PROTECT_LOCKED", "E_UNPROVISIONED", "E_NOMEM", "E_BUSY",
        "E_AUTH", "E_FAULT", "E_IO", "E_NONE" };
    for (int e = 0; e < 15; ++e) {
        CHECK(strcmp(xo_err_str((xo_err_t)e), names[e]) == 0);
    }
    CHECK(strcmp(xo_err_str((xo_err_t)99), "E_UNKNOWN") == 0);
    return 0;
}

int main(void)
{
    if (test_example_2way_sub() != 0 || test_example_template() != 0 || test_unprovisioned() != 0 ||
        test_s6_invalid_fixtures() != 0 || test_stacked_boosts() != 0 || test_cap24_warn() != 0 ||
        test_err_str() != 0) {
        return 1;
    }
    printf("PASS: test_xocfg_validate\n");
    return 0;
}
