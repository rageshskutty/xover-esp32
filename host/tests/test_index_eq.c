/*
 * V2-07e: the EQ page of web/index.html only sends `eq` keys and values that xoeq_parse accepts.
 * The page takes its style names, presets, step ranges and band ranges from one JSON block
 * (<script type="application/json" id="eqspec">); this test reads that block and checks every
 * edge against the firmware parser, and that one step beyond each edge is rejected.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "xoeq.h"
#include "xouser.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define SPEC_OPEN  "<script type=\"application/json\" id=\"eqspec\">"
#define SPEC_CLOSE "</script>"
#define BODY_MAX   1024U

static char *read_page(size_t *len)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/index.html", WEB_DIR);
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

/* Parses `text` as the value of `eq`. */
static xoeq_err_t parse_text(const char *text)
{
    cJSON *o = cJSON_Parse(text);
    if (o == NULL) {
        return XOEQ_E_SCHEMA;
    }
    xoeq_patch_t p;
    const xoeq_err_t e = xoeq_parse(o, &p);
    cJSON_Delete(o);
    return e;
}

static xoeq_err_t parse_step(const char *key, int v)
{
    char b[64];
    (void)snprintf(b, sizeof(b), "{\"%s\":%d}", key, v);
    return parse_text(b);
}

/* Three bands, all equal: {on:true, f, q, g}. */
static xoeq_err_t parse_bands(double f, double q, double g)
{
    char band[96];
    char b[BODY_MAX];
    (void)snprintf(band, sizeof(band), "{\"on\":true,\"f\":%.6g,\"q\":%.6g,\"g\":%.6g}", f, q, g);
    (void)snprintf(b, sizeof(b), "{\"peq\":[%s,%s,%s]}", band, band, band);
    return parse_text(b);
}

static int range_of(const cJSON *spec, const char *key, double *r, int n)
{
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(spec, key);
    if (!cJSON_IsArray(a) || cJSON_GetArraySize(a) != n) {
        return 1;
    }
    for (int i = 0; i < n; i++) {
        const cJSON *x = cJSON_GetArrayItem(a, i);
        if (!cJSON_IsNumber(x)) {
            return 1;
        }
        r[i] = x->valuedouble;
    }
    return 0;
}

static int check_steps(const cJSON *spec)
{
    const cJSON *steps = cJSON_GetObjectItemCaseSensitive(spec, "steps");
    CHECK(cJSON_IsObject(steps));
    /* Exactly the eight characters and sub. */
    CHECK(cJSON_GetArraySize(steps) == (int)USEREQ_N_CHARS + 1);
    for (int c = 0; c < (int)USEREQ_N_CHARS; c++) {
        CHECK(cJSON_GetObjectItemCaseSensitive(steps, xoeq_char_name((usereq_char_t)c)) != NULL);
    }
    CHECK(cJSON_GetObjectItemCaseSensitive(steps, "sub") != NULL);
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, steps) {
        double r[2];
        CHECK(range_of(steps, it->string, r, 2) == 0);
        const int lo = (int)r[0];
        const int hi = (int)r[1];
        CHECK((double)lo == r[0] && (double)hi == r[1] && lo < 0 && hi > 0);
        for (int v = lo; v <= hi; v++) {
            CHECK(parse_step(it->string, v) == XOEQ_OK);
        }
        CHECK(parse_step(it->string, lo - 1) == XOEQ_E_RANGE);
        CHECK(parse_step(it->string, hi + 1) == XOEQ_E_RANGE);
    }
    return 0;
}

static int check_styles(const cJSON *spec)
{
    const cJSON *styles = cJSON_GetObjectItemCaseSensitive(spec, "styles");
    const cJSON *presets = cJSON_GetObjectItemCaseSensitive(spec, "presets");
    CHECK(cJSON_IsArray(styles) && cJSON_IsObject(presets));
    /* Every preset, in firmware order; "custom" is never sent by the page. */
    CHECK(cJSON_GetArraySize(styles) == (int)XOEQ_CUSTOM);
    for (int s = 0; s < (int)XOEQ_CUSTOM; s++) {
        const cJSON *pair = cJSON_GetArrayItem(styles, s);
        CHECK(cJSON_IsArray(pair) && cJSON_GetArraySize(pair) == 2);
        const char *code = cJSON_GetStringValue(cJSON_GetArrayItem(pair, 0));
        CHECK(code != NULL && cJSON_GetStringValue(cJSON_GetArrayItem(pair, 1)) != NULL);
        CHECK(strcmp(code, xoeq_style_name((xoeq_style_t)s)) == 0);
        char b[64];
        (void)snprintf(b, sizeof(b), "{\"style\":\"%s\"}", code);
        CHECK(parse_text(b) == XOEQ_OK);
        /* The page shows the same steps the device will set. */
        int8_t step[USEREQ_N_CHARS];
        int8_t sub = 0;
        CHECK(xoeq_style_steps((xoeq_style_t)s, step, &sub));
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(presets, code);
        CHECK(cJSON_IsObject(p));
        int given = 0;
        for (int c = 0; c < (int)USEREQ_N_CHARS; c++) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(p, xoeq_char_name((usereq_char_t)c));
            CHECK(v == NULL || cJSON_IsNumber(v));
            CHECK((v == NULL ? 0 : v->valueint) == step[c]);
            given += (v != NULL) ? 1 : 0;
        }
        const cJSON *vs = cJSON_GetObjectItemCaseSensitive(p, "sub");
        CHECK((vs == NULL ? 0 : vs->valueint) == sub);
        given += (vs != NULL) ? 1 : 0;
        CHECK(given == cJSON_GetArraySize(p));   /* no other keys */
    }
    CHECK(cJSON_GetArraySize(presets) == (int)XOEQ_CUSTOM);
    CHECK(parse_text("{\"style\":\"loud\"}") == XOEQ_E_RANGE);
    return 0;
}

static int check_bands(const cJSON *spec)
{
    const cJSON *band = cJSON_GetObjectItemCaseSensitive(spec, "band");
    CHECK(cJSON_IsObject(band));
    double f[3];
    double q[3];
    double g[3];
    CHECK(range_of(band, "f", f, 3) == 0);
    CHECK(range_of(band, "q", q, 3) == 0);
    CHECK(range_of(band, "g", g, 3) == 0);
    /* Every edge, one page step inside it, and one firmware step beyond it. */
    CHECK(parse_bands(f[0], q[0], g[0]) == XOEQ_OK);
    CHECK(parse_bands(f[1], q[1], g[1]) == XOEQ_OK);
    CHECK(parse_bands(f[0] + f[2], q[0] + q[2], g[0] + g[2]) == XOEQ_OK);
    CHECK(parse_bands(f[1] - f[2], q[1] - q[2], g[1] - g[2]) == XOEQ_OK);
    CHECK(parse_bands(f[0] - 1.0, q[0], g[0]) == XOEQ_E_RANGE);
    CHECK(parse_bands(f[1] + 1.0, q[0], g[0]) == XOEQ_E_RANGE);
    CHECK(parse_bands(f[0], q[0] - 0.01, g[0]) == XOEQ_E_RANGE);
    CHECK(parse_bands(f[0], q[1] + 0.01, g[0]) == XOEQ_E_RANGE);
    CHECK(parse_bands(f[0], q[0], g[0] - 0.5) == XOEQ_E_RANGE);
    CHECK(parse_bands(f[0], q[0], g[1] + 0.5) == XOEQ_E_RANGE);
    /* Every Q the page can produce (its step, rounded to hundredths as the page sends it). */
    const int qn = (int)((q[1] - q[0]) / q[2] + 0.5);
    for (int i = 0; i <= qn; i++) {
        const double v = (double)(int)((q[0] + q[2] * (double)i) * 100.0 + 0.5) / 100.0;
        CHECK(parse_bands(1000.0, v, 0.0) == XOEQ_OK);
    }
    return 0;
}

/* The largest body the page can send in one PUT fits the route limit (X3). */
static int check_largest_body(const cJSON *spec)
{
    char b[BODY_MAX];
    int n = snprintf(b, sizeof(b), "{\"vol_db\":-60,\"eq\":{\"on\":false,\"style\":\"bright\"");
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(spec, "steps")) {
        n += snprintf(b + n, sizeof(b) - (size_t)n, ",\"%s\":-2", it->string);
    }
    n += snprintf(b + n, sizeof(b) - (size_t)n, ",\"peq\":[");
    for (int i = 0; i < 3; i++) {
        n += snprintf(b + n, sizeof(b) - (size_t)n, "%s{\"on\":false,\"f\":20000,\"q\":3.95,\"g\":-5.5}",
                      i == 0 ? "" : ",");
    }
    n += snprintf(b + n, sizeof(b) - (size_t)n, "]}}");
    CHECK(n > 0 && (size_t)n <= XOUSER_BODY_MAX);
    return 0;
}

int main(void)
{
    size_t len = 0U;
    char *page = read_page(&len);
    CHECK(page != NULL && len > 0U);
    char *a = strstr(page, SPEC_OPEN);
    CHECK(a != NULL);
    a += strlen(SPEC_OPEN);
    char *z = strstr(a, SPEC_CLOSE);
    CHECK(z != NULL);
    *z = '\0';
    cJSON *spec = cJSON_Parse(a);
    CHECK(spec != NULL);
    CHECK(check_steps(spec) == 0);
    CHECK(check_styles(spec) == 0);
    CHECK(check_bands(spec) == 0);
    CHECK(check_largest_body(spec) == 0);
    /* No external resources (X5). */
    CHECK(strstr(z + 1, "src=\"http") == NULL && strstr(z + 1, "href=\"http") == NULL);
    cJSON_Delete(spec);
    free(page);
    printf("test_index_eq: all passed\n");
    return 0;
}
