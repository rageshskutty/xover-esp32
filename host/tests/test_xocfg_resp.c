/* V1-26 RESP-API: magnitude response JSON of one output (ADR 0023 D8). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "xocfg_resp.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define RESP_CAP 32768U
#define GRID_N   983

static xocfg_candidate_t g_cand;
static char g_out[RESP_CAP];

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

int main(void)
{
    size_t len = 0U;
    char *raw = read_file("example_2way_sub.json", &len);
    CHECK(raw != NULL);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_OK);
    free(raw);

    const size_t n = xocfg_response_json(&g_cand, "left_woofer", g_out, sizeof g_out);
    CHECK(n > 0U && n < 20480U);
    CHECK(strlen(g_out) == n);

    cJSON *root = cJSON_Parse(g_out);
    CHECK(root != NULL);
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(root, "f_hz");
    const cJSON *db = cJSON_GetObjectItemCaseSensitive(root, "db");
    CHECK(cJSON_IsString(id) && strcmp(id->valuestring, "left_woofer") == 0);
    CHECK(cJSON_IsArray(f) && cJSON_GetArraySize(f) == GRID_N);
    CHECK(cJSON_IsArray(db) && cJSON_GetArraySize(db) == GRID_N);
    CHECK(fabs(cJSON_GetArrayItem(f, 0)->valuedouble - 20.0) < 1e-3);
    CHECK(fabs(cJSON_GetArrayItem(f, GRID_N - 1)->valuedouble - 24000.0) < 1e-1);
    double mx = -1000.0;
    for (int i = 0; i < GRID_N; ++i) {
        const double v = cJSON_GetArrayItem(db, i)->valuedouble;
        if (v > mx) {
            mx = v;
        }
    }
    printf("  max(db) = %.4f\n", mx);
    CHECK(fabs(mx - (-3.5266)) < 0.05);
    cJSON_Delete(root);

    CHECK(xocfg_response_json(&g_cand, "nope", g_out, sizeof g_out) == 0U);
    CHECK(xocfg_response_json(&g_cand, "left_woofer", g_out, 100U) == 0U);
    CHECK(xocfg_response_json(NULL, "left_woofer", g_out, sizeof g_out) == 0U);
    CHECK(xocfg_response_json(&g_cand, NULL, g_out, sizeof g_out) == 0U);
    CHECK(xocfg_response_json(&g_cand, "left_woofer", NULL, 0U) == 0U);

    printf("PASS: test_xocfg_resp\n");
    return 0;
}
