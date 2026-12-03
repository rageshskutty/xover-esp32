#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define ADMIN_HTML_MAX_BYTES 12288U

/* Reads web/admin.html (embedded by xoweb, ADR 0023 D8). Returns NULL on failure. */
static char *read_page(size_t *len)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/admin.html", WEB_DIR);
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
    char *page = read_page(&len);
    CHECK(page != NULL);
    /* At most 12 KB (V1-25 card). */
    CHECK(len > 0U && len <= ADMIN_HTML_MAX_BYTES);
    /* Warning and the checkbox that enables the upload control. */
    CHECK(strstr(page, "Warning") != NULL);
    CHECK(strstr(page, "I understand that changing protection can damage speakers and amplifiers") != NULL);
    CHECK(strstr(page, "type=\"checkbox\"") != NULL);
    CHECK(strstr(page, "disabled") != NULL);
    /* Token field, upload to PUT /admin/config with a bearer header. */
    CHECK(strstr(page, "type=\"password\"") != NULL);
    CHECK(strstr(page, "\"PUT\"") != NULL);
    CHECK(strstr(page, "/admin/config") != NULL);
    CHECK(strstr(page, "Authorization") != NULL);
    CHECK(strstr(page, "Bearer ") != NULL);
    /* The window closes after one successful commit. */
    CHECK(strstr(page, "closes after one successful commit") != NULL);
    /* Result line shows the server error code from {"err":"E_..."}. */
    CHECK(strstr(page, ".err") != NULL);
    /* Token is never persisted (X2, V1-25): no storage, no cookies. */
    CHECK(strstr(page, "localStorage") == NULL);
    CHECK(strstr(page, "sessionStorage") == NULL);
    CHECK(strstr(page, "document.cookie") == NULL);
    CHECK(strstr(page, "indexedDB") == NULL);
    /* No external resources (X5): no URLs, no CDN, no remote src or href. */
    CHECK(strstr(page, "http") == NULL);
    CHECK(strstr(page, "<link") == NULL);
    CHECK(strstr(page, "<script src") == NULL);
    free(page);
    printf("PASS: test_admin_html\n");
    return 0;
}
