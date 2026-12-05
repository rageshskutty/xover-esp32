/*
 * V2-10b: cfgdisk, the FAT12 volume of the USB config drive (ADR 0039).
 * Round trip of the files cfgdisk_format writes; files rewritten the way a host does (deleted old
 * entries, a new long name, a scattered chain); another FAT12 geometry; and every malformed image
 * the reader must refuse without reading outside the image.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfgdisk.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define DOC_MAX      32768U
#define DIRENT       32U
#define ATTR_LFN     0x0FU
#define ATTR_DIR     0x10U
#define ATTR_ARCHIVE 0x20U
#define DELETED      0xE5U
#define EOC          0xFFFU

static uint8_t s_img[CFGDISK_BYTES];
static uint8_t s_doc[DOC_MAX + 1U];
static uint8_t s_out[DOC_MAX + 1U];

/* ---- geometry from the boot sector, as the tests need it ---- */
static unsigned u16(const uint8_t *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v & 0xFFU); p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, unsigned long v)
{
    for (unsigned i = 0U; i < 4U; i++) {
        p[i] = (uint8_t)((v >> (8U * i)) & 0xFFU);
    }
}
static unsigned spc(void) { return s_img[13]; }
static unsigned fat_start(void) { return u16(&s_img[14]); }
static unsigned root_start(void) { return fat_start() + (unsigned)s_img[16] * u16(&s_img[22]); }
static unsigned data_start(void) { return root_start() + (u16(&s_img[17]) * DIRENT + CFGDISK_SECTOR - 1U) / CFGDISK_SECTOR; }
static uint8_t *root(unsigned slot) { return &s_img[root_start() * CFGDISK_SECTOR + slot * DIRENT]; }
static uint8_t *cluster(unsigned c) { return &s_img[(data_start() + (c - 2U) * spc()) * CFGDISK_SECTOR]; }

static void fat_set(unsigned c, unsigned v)
{
    for (unsigned f = 0U; f < s_img[16]; f++) {
        uint8_t *fat = &s_img[(fat_start() + f * u16(&s_img[22])) * CFGDISK_SECTOR];
        const unsigned off = c + c / 2U;
        if ((c & 1U) != 0U) {
            fat[off] = (uint8_t)((fat[off] & 0x0FU) | ((v << 4) & 0xF0U));
            fat[off + 1U] = (uint8_t)((v >> 4) & 0xFFU);
        } else {
            fat[off] = (uint8_t)(v & 0xFFU);
            fat[off + 1U] = (uint8_t)((fat[off + 1U] & 0xF0U) | ((v >> 8) & 0x0FU));
        }
    }
}

static uint8_t lfn_sum(const char *s83)
{
    uint8_t sum = 0U;
    for (unsigned i = 0U; i < 11U; i++) {
        sum = (uint8_t)((uint8_t)((sum & 1U) << 7) + (uint8_t)(sum >> 1) + (uint8_t)s83[i]);
    }
    return sum;
}

/* One long-name entry (name up to 13 characters) at slot, then the short entry at slot + 1. */
static void put_file(unsigned slot, const char *lfn, const char *s83, unsigned first, unsigned long size, uint8_t sum)
{
    static const unsigned pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    uint8_t *e = root(slot);
    memset(e, 0, DIRENT);
    e[0] = 0x41U;
    e[11] = ATTR_LFN;
    e[13] = sum;
    const size_t n = strlen(lfn);
    for (unsigned i = 0U; i < 13U; i++) {
        const unsigned v = (i < n) ? (unsigned)(uint8_t)lfn[i] : ((i == n) ? 0U : 0xFFFFU);
        put16(&e[pos[i]], v);
    }
    uint8_t *s = root(slot + 1U);
    memset(s, 0, DIRENT);
    memcpy(s, s83, 11U);
    s[11] = ATTR_ARCHIVE;
    put16(&s[26], first);
    put32(&s[28], size);
}

static void fill_doc(size_t n, unsigned seed)
{
    for (size_t i = 0U; i < n; i++) {
        s_doc[i] = (uint8_t)(' ' + ((i * 7U + seed) % 90U));
    }
}

static cfgdisk_err_t read_cfg(size_t *len) { return cfgdisk_read(s_img, sizeof s_img, "config.json", s_out, DOC_MAX, len); }

static int fresh(size_t cfg_len)
{
    static const uint8_t readme[] = "Copy config.json here, then eject.\r\n";
    static const uint8_t result[] = "Applied.\r\n";
    fill_doc(cfg_len, 3U);
    const cfgdisk_file_t f[3] = {
        { "README.TXT", "README  TXT", readme, sizeof readme - 1U },
        { "config.json", "CONFIG~1JSO", s_doc, cfg_len },
        { "RESULT.TXT", "RESULT  TXT", result, sizeof result - 1U },
    };
    return cfgdisk_format(s_img, sizeof s_img, f, 3U) == CFGDISK_OK ? 0 : 1;
}

static int test_round_trip(void)
{
    static const size_t sizes[] = { 1U, 511U, 512U, 513U, 4097U, DOC_MAX };
    for (size_t k = 0U; k < sizeof sizes / sizeof sizes[0]; k++) {
        CHECK(fresh(sizes[k]) == 0);
        size_t len = 0U;
        CHECK(read_cfg(&len) == CFGDISK_OK);
        CHECK(len == sizes[k] && memcmp(s_out, s_doc, len) == 0);
        /* Case ignored; the 8.3 name works too. */
        CHECK(cfgdisk_read(s_img, sizeof s_img, "CONFIG.JSON", s_out, DOC_MAX, &len) == CFGDISK_OK);
        CHECK(cfgdisk_read(s_img, sizeof s_img, "config~1.jso", s_out, DOC_MAX, &len) == CFGDISK_OK);
        CHECK(cfgdisk_read(s_img, sizeof s_img, "result.txt", s_out, DOC_MAX, &len) == CFGDISK_OK);
        CHECK(len == 10U && memcmp(s_out, "Applied.\r\n", len) == 0);
    }
    /* Boot signature, FAT12 label, media byte in both FATs. */
    CHECK(fresh(100U) == 0);
    CHECK(s_img[510] == 0x55U && s_img[511] == 0xAAU);
    CHECK(memcmp(&s_img[54], "FAT12   ", 8U) == 0);
    CHECK(s_img[fat_start() * CFGDISK_SECTOR] == 0xF8U);
    return 0;
}

static int test_format_rejects(void)
{
    const cfgdisk_file_t longname = { "configuration.json", "CONFIG~1JSO", s_doc, 1U };
    CHECK(cfgdisk_format(s_img, sizeof s_img, &longname, 1U) == CFGDISK_E_PARAM);
    const cfgdisk_file_t badshort = { "a.txt", "A TXT", s_doc, 1U };
    CHECK(cfgdisk_format(s_img, sizeof s_img, &badshort, 1U) == CFGDISK_E_PARAM);
    CHECK(cfgdisk_format(s_img, sizeof s_img - 1U, NULL, 0U) == CFGDISK_E_PARAM);
    CHECK(cfgdisk_format(NULL, sizeof s_img, NULL, 0U) == CFGDISK_E_PARAM);
    static uint8_t big[CFGDISK_BYTES];
    const cfgdisk_file_t huge = { "big.bin", "BIG     BIN", big, sizeof big };
    CHECK(cfgdisk_format(s_img, sizeof s_img, &huge, 1U) == CFGDISK_E_SPACE);
    /* An empty volume is fine; the file is then missing. */
    CHECK(cfgdisk_format(s_img, sizeof s_img, NULL, 0U) == CFGDISK_OK);
    size_t len = 0U;
    CHECK(read_cfg(&len) == CFGDISK_E_MISSING);
    return 0;
}

/* The host deletes the old file and writes a new one in scattered clusters, as editors do. */
static int test_host_rewrite(void)
{
    CHECK(fresh(2000U) == 0);
    for (unsigned slot = 0U; slot < 8U; slot++) {
        uint8_t *e = root(slot);
        if (e[0] != 0U && memcmp(&e[0], "XOVER", 5U) != 0 && (e[11] == ATTR_LFN || memcmp(e, "CONFIG~1JSO", 11U) == 0)) {
            e[0] = DELETED;
        }
    }
    /* A directory the host added, then the new file: 1300 bytes in clusters 200, 150, 151. */
    uint8_t *d = root(7U);
    memset(d, 0, DIRENT);
    memcpy(d, "SYSTEM~1   ", 11U);
    d[11] = ATTR_DIR;
    put16(&d[26], 300U);
    fill_doc(1300U, 9U);
    const unsigned chain[3] = { 200U, 150U, 151U };
    for (unsigned i = 0U; i < 3U; i++) {
        const size_t n = (i < 2U) ? 512U : 1300U - 1024U;
        memcpy(cluster(chain[i]), &s_doc[i * 512U], n);
        fat_set(chain[i], (i < 2U) ? chain[i + 1U] : EOC);
    }
    put_file(8U, "Config.JSON", "CONFIG~2JSO", chain[0], 1300U, lfn_sum("CONFIG~2JSO"));
    size_t len = 0U;
    CHECK(read_cfg(&len) == CFGDISK_OK);
    CHECK(len == 1300U && memcmp(s_out, s_doc, len) == 0);
    /* An orphan long name (wrong checksum) does not name the short entry after it. */
    root(8U)[13] ^= 0x5AU;
    CHECK(read_cfg(&len) == CFGDISK_E_MISSING);
    return 0;
}

/* The host reformatted the drive: 2 sectors per cluster, one FAT, 32 root entries. */
static int test_other_geometry(void)
{
    memset(s_img, 0, sizeof s_img);
    static const uint8_t jmp[3] = { 0xEBU, 0x3CU, 0x90U };
    memcpy(s_img, jmp, 3U);
    put16(&s_img[11], CFGDISK_SECTOR);
    s_img[13] = 2U;
    put16(&s_img[14], 1U);
    s_img[16] = 1U;
    put16(&s_img[17], 32U);
    put16(&s_img[19], CFGDISK_SECTORS);
    s_img[21] = 0xF8U;
    put16(&s_img[22], 1U);
    s_img[510] = 0x55U;
    s_img[511] = 0xAAU;
    fat_set(0U, 0xFF8U);
    fat_set(1U, EOC);
    fill_doc(3000U, 5U);
    const unsigned chain[3] = { 2U, 3U, 4U };   /* 1024-byte clusters */
    for (unsigned i = 0U; i < 3U; i++) {
        const size_t n = (i < 2U) ? 1024U : 3000U - 2048U;
        memcpy(cluster(chain[i]), &s_doc[i * 1024U], n);
        fat_set(chain[i], (i < 2U) ? chain[i + 1U] : EOC);
    }
    put_file(0U, "config.json", "CONFIG~1JSO", 2U, 3000U, lfn_sum("CONFIG~1JSO"));
    size_t len = 0U;
    CHECK(read_cfg(&len) == CFGDISK_OK);
    CHECK(len == 3000U && memcmp(s_out, s_doc, len) == 0);
    return 0;
}

static int test_size_limits(void)
{
    CHECK(fresh(DOC_MAX) == 0);
    size_t len = 0U;
    CHECK(cfgdisk_read(s_img, sizeof s_img, "config.json", s_out, DOC_MAX - 1U, &len) == CFGDISK_E_TOO_LARGE);
    /* An empty file is missing. */
    CHECK(fresh(10U) == 0);
    for (unsigned slot = 0U; slot < 8U; slot++) {
        if (memcmp(root(slot), "CONFIG~1JSO", 11U) == 0) {
            put32(&root(slot)[28], 0UL);
            put16(&root(slot)[26], 0U);
        }
    }
    CHECK(read_cfg(&len) == CFGDISK_E_MISSING);
    CHECK(cfgdisk_read(s_img, sizeof s_img, "nothere.txt", s_out, DOC_MAX, &len) == CFGDISK_E_MISSING);
    CHECK(cfgdisk_read(NULL, sizeof s_img, "config.json", s_out, DOC_MAX, &len) == CFGDISK_E_PARAM);
    CHECK(cfgdisk_read(s_img, sizeof s_img, "config.json", NULL, DOC_MAX, &len) == CFGDISK_E_PARAM);
    return 0;
}

static unsigned cfg_slot(void)
{
    for (unsigned slot = 0U; slot < 64U; slot++) {
        if (memcmp(root(slot), "CONFIG~1JSO", 11U) == 0) {
            return slot;
        }
    }
    return 0U;
}

static int test_corrupt(void)
{
    size_t len = 0U;
    /* Chain shorter than the size says. */
    CHECK(fresh(2000U) == 0);
    unsigned first = u16(&root(cfg_slot())[26]);
    fat_set(first + 1U, EOC);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    /* Chain pointing outside the volume, to a reserved value, or to a free cluster. */
    CHECK(fresh(2000U) == 0);
    fat_set(first, 0xFF0U);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    CHECK(fresh(2000U) == 0);
    fat_set(first, 1U);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    CHECK(fresh(2000U) == 0);
    fat_set(first, 0U);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    /* A chain that loops back on itself (a cluster used twice). */
    CHECK(fresh(DOC_MAX) == 0);
    first = u16(&root(cfg_slot())[26]);
    fat_set(first + 1U, first);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    /* First cluster out of range. */
    CHECK(fresh(2000U) == 0);
    put16(&root(cfg_slot())[26], 4000U);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    /* Boot sector damage: signature, sector size, cluster size, no FAT, FAT past the volume,
     * total sectors larger than the image, too many clusters for FAT12. */
    static const struct { unsigned off; unsigned bytes; unsigned val; } bad[] = {
        { 510U, 1U, 0U }, { 11U, 2U, 1024U }, { 13U, 1U, 3U }, { 13U, 1U, 0U }, { 16U, 1U, 0U },
        { 22U, 2U, 0U }, { 22U, 2U, 500U }, { 19U, 2U, CFGDISK_SECTORS + 1U }, { 17U, 2U, 0U },
        { 14U, 2U, 0U },
    };
    for (size_t k = 0U; k < sizeof bad / sizeof bad[0]; k++) {
        CHECK(fresh(2000U) == 0);
        if (bad[k].bytes == 1U) {
            s_img[bad[k].off] = (uint8_t)bad[k].val;
        } else {
            put16(&s_img[bad[k].off], bad[k].val);
        }
        CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    }
    /* A volume larger than the image (total sectors in the 32-bit field). */
    CHECK(fresh(2000U) == 0);
    put16(&s_img[19], 0U);
    put32(&s_img[32], 100000UL);
    CHECK(read_cfg(&len) == CFGDISK_E_CORRUPT);
    /* The reader never needs more than the image it was given. */
    CHECK(fresh(2000U) == 0);
    CHECK(cfgdisk_read(s_img, 9U * CFGDISK_SECTOR, "config.json", s_out, DOC_MAX, &len) == CFGDISK_E_CORRUPT);
    return 0;
}

int main(void)
{
    CHECK(test_round_trip() == 0);
    CHECK(test_format_rejects() == 0);
    CHECK(test_host_rewrite() == 0);
    CHECK(test_other_geometry() == 0);
    CHECK(test_size_limits() == 0);
    CHECK(test_corrupt() == 0);
    CHECK(strcmp(cfgdisk_err_str(CFGDISK_E_CORRUPT), "corrupt") == 0);
    printf("test_cfgdisk: all passed\n");
    return 0;
}
