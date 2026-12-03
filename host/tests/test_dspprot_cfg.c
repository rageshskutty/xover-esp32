/*
 * PROT-DSP host test: device JSON protection block to dspprot_cfg_t
 * (dspprot_cfg_from_json, ADR 0021). Uses the repository fixtures in configs/.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "dspprot.h"
#include "dspprot_cfg.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static uint64_t g_arena[8192];

static char *read_file(const char *name, size_t *len)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/%s", CONFIGS_DIR, name);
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

/* Fixture body without its "_expect" annotation; *expect gets the code. */
static char *load_fixture(const char *name, char *expect, size_t expect_size)
{
    size_t len = 0U;
    char *raw = read_file(name, &len);
    if (raw == NULL) {
        return NULL;
    }
    cJSON *root = cJSON_ParseWithLength(raw, len);
    free(raw);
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

static int test_example_2way_sub(void)
{
    char expect[32];
    dspprot_cfg_t c;
    dspprot_t *p = NULL;
    size_t used = 0U;
    char *body = load_fixture("example_2way_sub.json", expect, sizeof(expect));
    CHECK(body != NULL);
    CHECK(dspprot_cfg_from_json(body, strlen(body), &c) == DSPPROT_CFG_OK);
    free(body);

    /* values as written in configs/example_2way_sub.json */
    CHECK(c.n_outputs == 3U);
    for (uint8_t i = 0U; i < 3U; ++i) {
        CHECK(c.out[i].slot == i); /* left_woofer 0, right_woofer 1, subwoofer 2 */
        CHECK(c.out[i].n_weighting == 0U);
        CHECK(c.out[i].peak_threshold_dbfs == -6.0);
        CHECK(c.out[i].hold_ms == 20.0);
        CHECK(c.out[i].release_ms == 150.0);
        CHECK(c.out[i].ceiling_dbfs == -1.0);
        CHECK(c.out[i].n_thermal == 1U);
        CHECK(c.out[i].thermal[0].rms_threshold_dbfs == -12.0);
        CHECK(c.out[i].thermal[0].rms_tau_ms == 250.0);
    }
    CHECK(c.n_links == 1U);
    CHECK(c.links[0].n == 2U && c.links[0].slots[0] == 0U && c.links[0].slots[1] == 1U);

    CHECK(dspprot_build(&c, g_arena, sizeof(g_arena), &p, &used) == DSPPROT_OK);
    CHECK(dspprot_slot_mask(p) == 0x07U);
    return 0;
}

static int test_weighting_conversion(void)
{
    static const char body[] =
        "{\"v\":1,\"fs\":48000,\"inputs\":[\"L\"],"
        "\"outputs\":[{\"id\":\"t\",\"slot\":4,\"in\":[{\"channel\":\"L\",\"weight\":1}],"
        "\"filters\":[],\"gain_db\":0,\"polarity\":1,\"delay_samples\":0}],"
        "\"protection\":{\"outputs\":[{\"id\":\"t\",\"weighting\":{\"filters\":["
        "{\"type\":\"lp2\",\"f_hz\":1500,\"q\":0.9,\"gain_db\":0},"
        "{\"type\":\"peq\",\"f_hz\":900,\"q\":2,\"gain_db\":-6}]},"
        "\"peak_threshold_dbfs\":-20,\"hold_ms\":5,\"release_ms\":80,\"ceiling_dbfs\":-3,"
        "\"thermal\":[{\"rms_threshold_dbfs\":-18,\"rms_tau_ms\":800},"
        "{\"rms_threshold_dbfs\":-24,\"rms_tau_ms\":30000}]}]}}";
    dspprot_cfg_t c;
    dspprot_t *p = NULL;
    size_t used = 0U;
    CHECK(dspprot_cfg_from_json(body, strlen(body), &c) == DSPPROT_CFG_OK);
    CHECK(c.n_outputs == 1U && c.out[0].slot == 4U && c.n_links == 0U);
    CHECK(c.out[0].n_weighting == 2U);
    CHECK(c.out[0].weighting[0].type == DSPCHAIN_F_LP2 && c.out[0].weighting[0].f_hz == 1500.0 &&
          c.out[0].weighting[0].q == 0.9);
    CHECK(c.out[0].weighting[1].type == DSPCHAIN_F_PEQ && c.out[0].weighting[1].gain_db == -6.0);
    CHECK(c.out[0].n_thermal == 2U && c.out[0].thermal[1].rms_tau_ms == 30000.0);
    CHECK(dspprot_build(&c, g_arena, sizeof(g_arena), &p, &used) == DSPPROT_OK);
    return 0;
}

static int test_unprovisioned_and_params(void)
{
    static const char *const names[] = {
        "example_lr4_lowpass.json", "example_lr_difference.json", "example_weight_boundaries.json"
    };
    char expect[32];
    dspprot_cfg_t c;
    for (size_t i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
        char *body = load_fixture(names[i], expect, sizeof(expect));
        CHECK(body != NULL);
        memset(&c, 0xA5, sizeof(c));
        CHECK(dspprot_cfg_from_json(body, strlen(body), &c) == DSPPROT_CFG_E_UNPROVISIONED);
        CHECK(c.n_outputs == 0U);
        free(body);
    }
    CHECK(dspprot_cfg_from_json(NULL, 4U, &c) == DSPPROT_CFG_E_PARAM);
    CHECK(dspprot_cfg_from_json("{}", 2U, NULL) == DSPPROT_CFG_E_PARAM);
    CHECK(dspprot_cfg_from_json("{", 1U, &c) == DSPPROT_CFG_E_SCHEMA);
    CHECK(strcmp(dspprot_cfg_err_str(DSPPROT_CFG_E_PROTECT), "E_PROTECT") == 0);
    CHECK(strcmp(dspprot_cfg_err_str(DSPPROT_CFG_E_UNPROVISIONED), "E_UNPROVISIONED") == 0);
    CHECK(strcmp(dspprot_cfg_err_str((dspprot_cfg_err_t)99), "E_UNKNOWN") == 0);
    return 0;
}

/* Every invalid fixture gives its _expect code, except the static peak-gain
 * cap (ADR 0017), which is PROT-STATIC's check. */
static int test_invalid_fixtures(void)
{
    static const char *const names[] = {
        "biquad_budget_exceeded.json", "duplicate_declared_inputs.json", "duplicate_in_channel.json",
        "duplicate_output_id.json", "duplicate_output_slot.json", "duplicate_pre_channel.json",
        "filter_boost_above_cap.json", "filter_frequency_below_min.json",
        "filter_frequency_out_of_range.json", "filter_gain_out_of_range.json",
        "filter_q_out_of_range.json", "hold_above_max.json", "hold_missing.json",
        "input_channel_not_declared.json", "invalid_channel_enum.json",
        "legacy_rms_keys_rejected.json", "link_duplicate_member.json", "link_group_size_one.json",
        "link_repeated_id_in_group.json", "link_unknown_id.json", "non_finite_nan_rejected.json",
        "pre_channel_not_declared.json", "protection_duplicate_id.json",
        "protection_record_missing.json", "protection_ts_field_rejected.json",
        "protection_unknown_output_id.json", "raw_biquad_coefficients_rejected.json",
        "release_below_min.json", "rms_tau_below_min.json", "thermal_empty.json",
        "thermal_tau_not_increasing.json", "thermal_three_stages.json", "too_many_filters.json",
    };
    char path[256];
    char expect[32];
    dspprot_cfg_t c;
    size_t n_protect = 0U;
    for (size_t i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
        (void)snprintf(path, sizeof(path), "invalid/%s", names[i]);
        char *body = load_fixture(path, expect, sizeof(expect));
        if (body == NULL) {
            /* not valid JSON at all (e.g. NaN literal): read it raw */
            size_t len = 0U;
            body = read_file(path, &len);
            CHECK(body != NULL);
            (void)snprintf(expect, sizeof(expect), "E_SCHEMA");
        }
        const char *got = dspprot_cfg_err_str(dspprot_cfg_from_json(body, strlen(body), &c));
        if (strcmp(got, expect) != 0) {
            fprintf(stderr, "  %s: got %s, expected %s\n", names[i], got, expect);
        }
        CHECK(strcmp(got, expect) == 0);
        CHECK(c.n_outputs == 0U);
        n_protect += (strcmp(expect, "E_PROTECT") == 0) ? 1U : 0U;
        free(body);
    }
    printf("  %u invalid fixtures, %u of them E_PROTECT; skipped (PROT-STATIC): "
           "peak_gain_limit_above_record, peak_gain_three_stacked_boosts\n",
           (unsigned)(sizeof(names) / sizeof(names[0])), (unsigned)n_protect);
    CHECK(n_protect == 7U);
    return 0;
}

int main(void)
{
    static const struct { const char *name; int (*fn)(void); } tests[] = {
        { "example_2way_sub", test_example_2way_sub },
        { "weighting_conversion", test_weighting_conversion },
        { "unprovisioned_and_params", test_unprovisioned_and_params },
        { "invalid_fixtures", test_invalid_fixtures },
    };
    int fails = 0;
    for (size_t i = 0U; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        const int rc = tests[i].fn();
        printf("%s %s\n", rc == 0 ? "PASS" : "FAIL", tests[i].name);
        fails += (rc != 0) ? 1 : 0;
    }
    printf("%s (%d failed)\n", fails == 0 ? "ALL PASS" : "FAILED", fails);
    return fails == 0 ? 0 : 1;
}
