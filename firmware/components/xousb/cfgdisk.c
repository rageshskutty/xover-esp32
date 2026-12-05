/* cfgdisk: FAT12 volume of the USB config drive (V2-10b, ADR 0039). Pure C, host-tested. */
#include "cfgdisk.h"

#include <string.h>

#define DIRENT_BYTES     32U
#define SHORT_LEN        11U
#define LFN_CHARS        13U   /* characters per long-name entry */
#define LFN_ENTRIES_MAX  4U    /* longer names are never a match, so they are skipped */
#define LFN_SEQ_LAST     0x40U
#define LFN_SEQ_MASK     0x1FU
#define ATTR_RO          0x01U
#define ATTR_HIDDEN      0x02U
#define ATTR_SYSTEM      0x04U
#define ATTR_VOLUME      0x08U
#define ATTR_DIR         0x10U
#define ATTR_ARCHIVE     0x20U
#define ATTR_LFN         (ATTR_RO | ATTR_HIDDEN | ATTR_SYSTEM | ATTR_VOLUME)
#define ATTR_LFN_MASK    0x3FU
#define ENTRY_END        0x00U
#define ENTRY_DELETED    0xE5U
#define FAT12_MAX_CLUSTERS 4084U
#define FAT12_EOC        0xFFFU
#define FAT12_MEDIA      0xF8U
#define FIRST_CLUSTER    2U
#define BOOT_SIG_OFF     510U
#define BOOT_SIG_0       0x55U
#define BOOT_SIG_1       0xAAU
#define CHAR_UNMATCHABLE 0x01U  /* stands for a non-ASCII long-name character */

/* Fixed layout written by cfgdisk_format. */
#define FMT_RESERVED     1U
#define FMT_FATS         2U
#define FMT_FAT_SECTORS  2U
#define FMT_ROOT_ENTRIES 64U
#define FMT_SPC          1U
#define FMT_MIN_SECTORS  16U
#define FMT_ROOT_SECTORS ((FMT_ROOT_ENTRIES * DIRENT_BYTES) / CFGDISK_SECTOR)
#define FMT_DATA_START   (FMT_RESERVED + (FMT_FATS * FMT_FAT_SECTORS) + FMT_ROOT_SECTORS)
#define FMT_DATE         (((2026U - 1980U) << 9) | (1U << 5) | 1U)   /* 2026-01-01; the board has no clock here */
#define FMT_VOLUME_ID    0x584F5652UL

/* Boot sector (BPB) field offsets. */
#define BPB_BPS     11U
#define BPB_SPC     13U
#define BPB_RSVD    14U
#define BPB_NFATS   16U
#define BPB_ROOTENT 17U
#define BPB_TOT16   19U
#define BPB_MEDIA   21U
#define BPB_FATSZ   22U
#define BPB_SPT     24U
#define BPB_HEADS   26U
#define BPB_TOT32   32U
#define BPB_DRIVE   36U
#define BPB_SIG     38U
#define BPB_VOLID   39U
#define BPB_LABEL   43U
#define BPB_FSTYPE  54U
#define BPB_EXT_SIG 0x29U
#define BPB_DRIVE_HD 0x80U

/* Directory entry offsets. */
#define DE_ATTR   11U
#define DE_LFNSUM 13U
#define DE_CTIME  14U
#define DE_CDATE  16U
#define DE_ADATE  18U
#define DE_WDATE  24U
#define DE_CLUS   26U
#define DE_SIZE   28U

static const uint8_t k_lfn_pos[LFN_CHARS] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

typedef struct {
    uint32_t spc;          /* sectors per cluster */
    uint32_t fat_off;      /* byte offset of the first FAT */
    uint32_t fat_bytes;
    uint32_t root_off;
    uint32_t root_entries;
    uint32_t data_off;
    uint32_t clusters;     /* data clusters, numbered from FIRST_CLUSTER */
} geom_t;

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (rd16(&p[2]) << 16); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v & 0xFFU); p[1] = (uint8_t)((v >> 8) & 0xFFU); }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, v & 0xFFFFU); wr16(&p[2], v >> 16); }

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

static bool same_name(const char *a, const char *b)
{
    size_t i = 0U;
    for (; a[i] != '\0' && b[i] != '\0'; i++) {
        if (lower(a[i]) != lower(b[i])) {
            return false;
        }
    }
    return a[i] == b[i];
}

static bool printable(char c) { return c >= ' ' && c <= '~'; }

static uint8_t short_sum(const uint8_t *s83)
{
    uint8_t sum = 0U;
    for (uint32_t i = 0U; i < SHORT_LEN; i++) {
        sum = (uint8_t)((uint8_t)((sum & 1U) << 7) + (uint8_t)(sum >> 1) + s83[i]);
    }
    return sum;
}

static void fat_put(uint8_t *fat, uint32_t c, uint32_t v)
{
    const uint32_t off = c + (c / 2U);
    if ((c & 1U) != 0U) {
        fat[off] = (uint8_t)((fat[off] & 0x0FU) | ((v << 4) & 0xF0U));
        fat[off + 1U] = (uint8_t)((v >> 4) & 0xFFU);
    } else {
        fat[off] = (uint8_t)(v & 0xFFU);
        fat[off + 1U] = (uint8_t)((fat[off + 1U] & 0xF0U) | ((v >> 8) & 0x0FU));
    }
}

static uint32_t fat_get(const uint8_t *fat, uint32_t c)
{
    const uint32_t off = c + (c / 2U);
    const uint32_t v = rd16(&fat[off]);
    return ((c & 1U) != 0U) ? (v >> 4) : (v & FAT12_EOC);
}

static bool name_ok(const cfgdisk_file_t *f)
{
    if (f->name == NULL || f->short83 == NULL || (f->data == NULL && f->len != 0U)) {
        return false;
    }
    const size_t n = strlen(f->name);
    if (n == 0U || n > CFGDISK_NAME_MAX || strlen(f->short83) != SHORT_LEN || f->short83[0] == ' ') {
        return false;
    }
    for (size_t i = 0U; i < n; i++) {
        if (!printable(f->name[i])) {
            return false;
        }
    }
    for (size_t i = 0U; i < SHORT_LEN; i++) {
        if (!printable(f->short83[i])) {
            return false;
        }
    }
    return true;
}

static void put_lfn(uint8_t *e, const cfgdisk_file_t *f)
{
    const size_t n = strlen(f->name);
    e[0] = (uint8_t)(LFN_SEQ_LAST | 1U);
    e[DE_ATTR] = ATTR_LFN;
    e[DE_LFNSUM] = short_sum((const uint8_t *)f->short83);
    for (size_t i = 0U; i < LFN_CHARS; i++) {
        const uint32_t v = (i < n) ? (uint32_t)(uint8_t)f->name[i] : ((i == n) ? 0U : 0xFFFFU);
        wr16(&e[k_lfn_pos[i]], v);
    }
}

static void put_short(uint8_t *e, const char *s83, uint8_t attr, uint32_t first, uint32_t size)
{
    memcpy(e, s83, SHORT_LEN);
    e[DE_ATTR] = attr;
    wr16(&e[DE_CDATE], FMT_DATE);
    wr16(&e[DE_ADATE], FMT_DATE);
    wr16(&e[DE_WDATE], FMT_DATE);
    wr16(&e[DE_CLUS], first);
    wr32(&e[DE_SIZE], size);
}

static void put_boot(uint8_t *img, uint32_t sectors)
{
    static const uint8_t k_jump[3] = { 0xEBU, 0x3CU, 0x90U };
    memcpy(img, k_jump, sizeof k_jump);
    memcpy(&img[3], "MSDOS5.0", 8U);
    wr16(&img[BPB_BPS], CFGDISK_SECTOR);
    img[BPB_SPC] = (uint8_t)FMT_SPC;
    wr16(&img[BPB_RSVD], FMT_RESERVED);
    img[BPB_NFATS] = (uint8_t)FMT_FATS;
    wr16(&img[BPB_ROOTENT], FMT_ROOT_ENTRIES);
    wr16(&img[BPB_TOT16], sectors);
    img[BPB_MEDIA] = FAT12_MEDIA;
    wr16(&img[BPB_FATSZ], FMT_FAT_SECTORS);
    wr16(&img[BPB_SPT], 1U);
    wr16(&img[BPB_HEADS], 1U);
    img[BPB_DRIVE] = BPB_DRIVE_HD;
    img[BPB_SIG] = BPB_EXT_SIG;
    wr32(&img[BPB_VOLID], FMT_VOLUME_ID);
    memcpy(&img[BPB_LABEL], "XOVER      ", SHORT_LEN);
    memcpy(&img[BPB_FSTYPE], "FAT12   ", 8U);
    img[BOOT_SIG_OFF] = BOOT_SIG_0;
    img[BOOT_SIG_OFF + 1U] = BOOT_SIG_1;
}

cfgdisk_err_t cfgdisk_format(uint8_t *img, size_t img_len, const cfgdisk_file_t *files, size_t n)
{
    if (img == NULL || (files == NULL && n != 0U) || n > CFGDISK_FILES_MAX || img_len > CFGDISK_BYTES ||
        (img_len % CFGDISK_SECTOR) != 0U || img_len < (size_t)FMT_MIN_SECTORS * CFGDISK_SECTOR) {
        return CFGDISK_E_PARAM;
    }
    for (size_t i = 0U; i < n; i++) {
        if (!name_ok(&files[i])) {
            return CFGDISK_E_PARAM;
        }
    }
    const uint32_t sectors = (uint32_t)(img_len / CFGDISK_SECTOR);
    const uint32_t clusters = sectors - FMT_DATA_START;
    uint32_t need = 0U;
    for (size_t i = 0U; i < n; i++) {
        need += (uint32_t)((files[i].len + CFGDISK_SECTOR - 1U) / CFGDISK_SECTOR);
    }
    if (need > clusters) {
        return CFGDISK_E_SPACE;
    }
    memset(img, 0, img_len);
    put_boot(img, sectors);
    uint8_t *fat = &img[FMT_RESERVED * CFGDISK_SECTOR];
    fat_put(fat, 0U, 0xF00U | FAT12_MEDIA);
    fat_put(fat, 1U, FAT12_EOC);
    uint8_t *root = &img[(FMT_RESERVED + (FMT_FATS * FMT_FAT_SECTORS)) * CFGDISK_SECTOR];
    put_short(root, "XOVER      ", ATTR_VOLUME, 0U, 0U);
    uint32_t slot = 1U;
    uint32_t next = FIRST_CLUSTER;
    for (size_t i = 0U; i < n; i++) {
        const cfgdisk_file_t *f = &files[i];
        const uint32_t k = (uint32_t)((f->len + CFGDISK_SECTOR - 1U) / CFGDISK_SECTOR);
        put_lfn(&root[slot * DIRENT_BYTES], f);
        put_short(&root[(slot + 1U) * DIRENT_BYTES], f->short83, ATTR_ARCHIVE, (k == 0U) ? 0U : next, (uint32_t)f->len);
        slot += 2U;
        for (uint32_t c = 0U; c < k; c++) {
            fat_put(fat, next + c, (c + 1U < k) ? (next + c + 1U) : FAT12_EOC);
        }
        if (f->len != 0U) {
            memcpy(&img[(FMT_DATA_START + (next - FIRST_CLUSTER)) * CFGDISK_SECTOR], f->data, f->len);
        }
        next += k;
    }
    memcpy(&fat[FMT_FAT_SECTORS * CFGDISK_SECTOR], fat, FMT_FAT_SECTORS * CFGDISK_SECTOR);
    return CFGDISK_OK;
}

static bool geometry(const uint8_t *img, size_t img_len, geom_t *g)
{
    if (img_len < CFGDISK_SECTOR || img[BOOT_SIG_OFF] != BOOT_SIG_0 || img[BOOT_SIG_OFF + 1U] != BOOT_SIG_1 ||
        rd16(&img[BPB_BPS]) != CFGDISK_SECTOR) {
        return false;
    }
    const uint32_t spc = img[BPB_SPC];
    const uint32_t rsvd = rd16(&img[BPB_RSVD]);
    const uint32_t nfats = img[BPB_NFATS];
    const uint32_t rootent = rd16(&img[BPB_ROOTENT]);
    const uint32_t fatsz = rd16(&img[BPB_FATSZ]);
    const uint32_t tot = (rd16(&img[BPB_TOT16]) != 0U) ? rd16(&img[BPB_TOT16]) : rd32(&img[BPB_TOT32]);
    if (spc == 0U || (spc & (spc - 1U)) != 0U || rsvd == 0U || nfats == 0U || nfats > FMT_FATS || rootent == 0U ||
        fatsz == 0U || tot == 0U || tot > (uint32_t)(img_len / CFGDISK_SECTOR)) {
        return false;
    }
    const uint32_t root_secs = ((rootent * DIRENT_BYTES) + CFGDISK_SECTOR - 1U) / CFGDISK_SECTOR;
    const uint32_t data = rsvd + (nfats * fatsz) + root_secs;   /* all terms are 16-bit: no overflow */
    if (data >= tot) {
        return false;
    }
    const uint32_t clusters = (tot - data) / spc;
    const uint32_t fat_need = (((clusters + FIRST_CLUSTER) * 3U) + 1U) / 2U + 1U;   /* fat_get reads 2 bytes */
    if (clusters == 0U || clusters > FAT12_MAX_CLUSTERS || fat_need > fatsz * CFGDISK_SECTOR) {
        return false;
    }
    g->spc = spc;
    g->fat_off = rsvd * CFGDISK_SECTOR;
    g->fat_bytes = fatsz * CFGDISK_SECTOR;
    g->root_off = (rsvd + (nfats * fatsz)) * CFGDISK_SECTOR;
    g->root_entries = rootent;
    g->data_off = data * CFGDISK_SECTOR;
    g->clusters = clusters;
    return true;
}

static cfgdisk_err_t copy_chain(const uint8_t *img, const geom_t *g, const uint8_t *e, uint8_t *out, size_t cap,
                                size_t *len)
{
    const uint32_t size = rd32(&e[DE_SIZE]);
    uint32_t c = rd16(&e[DE_CLUS]);
    if (size == 0U) {
        return CFGDISK_E_MISSING;
    }
    if (size > cap) {
        return CFGDISK_E_TOO_LARGE;
    }
    const uint32_t cbytes = g->spc * CFGDISK_SECTOR;
    const uint32_t need = (size + cbytes - 1U) / cbytes;
    uint8_t seen[(FAT12_MAX_CLUSTERS + FIRST_CLUSTER + 7U) / 8U];
    memset(seen, 0, sizeof seen);
    const uint8_t *fat = &img[g->fat_off];
    uint32_t done = 0U;
    for (uint32_t i = 0U; i < need; i++) {
        if (c < FIRST_CLUSTER || c >= g->clusters + FIRST_CLUSTER || (seen[c / 8U] & (1U << (c % 8U))) != 0U) {
            return CFGDISK_E_CORRUPT;
        }
        seen[c / 8U] = (uint8_t)(seen[c / 8U] | (1U << (c % 8U)));
        const uint32_t n = (size - done < cbytes) ? (size - done) : cbytes;
        memcpy(&out[done], &img[g->data_off + ((c - FIRST_CLUSTER) * cbytes)], n);
        done += n;
        c = fat_get(fat, c);
    }
    *len = size;
    return CFGDISK_OK;
}

/* "NAME.EXT" from an 11-byte short name, trailing spaces dropped. */
static void short_text(const uint8_t *e, char out[SHORT_LEN + 2U])
{
    size_t n = 0U;
    size_t base = 8U;
    while (base > 0U && e[base - 1U] == ' ') {
        base--;
    }
    for (size_t i = 0U; i < base; i++) {
        out[n++] = (char)e[i];
    }
    size_t ext = 3U;
    while (ext > 0U && e[8U + ext - 1U] == ' ') {
        ext--;
    }
    if (ext > 0U) {
        out[n++] = '.';
        for (size_t i = 0U; i < ext; i++) {
            out[n++] = (char)e[8U + i];
        }
    }
    out[n] = '\0';
}

cfgdisk_err_t cfgdisk_read(const uint8_t *img, size_t img_len, const char *name, uint8_t *out, size_t cap,
                           size_t *len)
{
    if (img == NULL || name == NULL || out == NULL || len == NULL) {
        return CFGDISK_E_PARAM;
    }
    geom_t g;
    if (!geometry(img, img_len, &g)) {
        return CFGDISK_E_CORRUPT;
    }
    char lfn[(LFN_ENTRIES_MAX * LFN_CHARS) + 1U];
    bool lfn_ok = false;
    uint32_t expect = 0U;
    uint8_t lfn_sum = 0U;
    for (uint32_t i = 0U; i < g.root_entries; i++) {
        const uint8_t *e = &img[g.root_off + (i * DIRENT_BYTES)];
        if (e[0] == ENTRY_END) {
            break;
        }
        if (e[0] == ENTRY_DELETED) {
            lfn_ok = false;
            continue;
        }
        if ((e[DE_ATTR] & ATTR_LFN_MASK) == ATTR_LFN) {
            const uint32_t idx = e[0] & LFN_SEQ_MASK;
            if ((e[0] & LFN_SEQ_LAST) != 0U) {
                lfn_ok = (idx >= 1U && idx <= LFN_ENTRIES_MAX);
                expect = idx;
                lfn_sum = e[DE_LFNSUM];
                memset(lfn, 0, sizeof lfn);
            } else if (!lfn_ok || idx != expect || e[DE_LFNSUM] != lfn_sum) {
                lfn_ok = false;
            }
            if (lfn_ok) {
                for (uint32_t k = 0U; k < LFN_CHARS; k++) {
                    const uint32_t ch = rd16(&e[k_lfn_pos[k]]);
                    const char c = (ch == 0U || ch == 0xFFFFU) ? '\0' : ((ch < 0x80U) ? (char)ch : (char)CHAR_UNMATCHABLE);
                    lfn[((idx - 1U) * LFN_CHARS) + k] = c;
                }
                expect = idx - 1U;
            }
            continue;
        }
        const bool long_name = lfn_ok && expect == 0U && short_sum(e) == lfn_sum;
        lfn_ok = false;
        if ((e[DE_ATTR] & (ATTR_VOLUME | ATTR_DIR)) != 0U) {
            continue;
        }
        char st[SHORT_LEN + 2U];
        short_text(e, st);
        if ((long_name && same_name(lfn, name)) || same_name(st, name)) {
            return copy_chain(img, &g, e, out, cap, len);
        }
    }
    return CFGDISK_E_MISSING;
}

const char *cfgdisk_err_str(cfgdisk_err_t e)
{
    switch (e) {
    case CFGDISK_OK:
        return "ok";
    case CFGDISK_E_PARAM:
        return "param";
    case CFGDISK_E_SPACE:
        return "space";
    case CFGDISK_E_MISSING:
        return "missing";
    case CFGDISK_E_TOO_LARGE:
        return "too large";
    case CFGDISK_E_CORRUPT:
        return "corrupt";
    default:
        return "unknown";
    }
}
