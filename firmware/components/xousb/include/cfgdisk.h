#ifndef CFGDISK_H
#define CFGDISK_H

/*
 * cfgdisk: the small FAT12 volume of the USB config drive (V2-10b, ADR 0039). Pure C, no ESP-IDF:
 * host-tested. cfgdisk_format writes a fresh volume holding a few files; cfgdisk_read finds a file by
 * its long (or 8.3) name and copies it out, whatever the host did to the volume in between (it may
 * rewrite files anywhere, add directories, or even reformat it with other FAT12 geometry). Every
 * value read from the image is untrusted (X1): all offsets, cluster numbers and chain lengths are
 * bounded, and nothing loops more than the image size allows.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CFGDISK_SECTOR    512U
#define CFGDISK_SECTORS   384U                                 /* 192 KB: two 32 KB files and room to spare */
#define CFGDISK_BYTES     (CFGDISK_SECTOR * CFGDISK_SECTORS)
#define CFGDISK_NAME_MAX  13U                                  /* one long-name entry */
#define CFGDISK_FILES_MAX 4U

typedef enum {
    CFGDISK_OK = 0,
    CFGDISK_E_PARAM,     /* bad arguments, or a name longer than CFGDISK_NAME_MAX */
    CFGDISK_E_SPACE,     /* the files do not fit the volume */
    CFGDISK_E_MISSING,   /* no such file, or it is empty */
    CFGDISK_E_TOO_LARGE, /* the file is larger than the caller's buffer */
    CFGDISK_E_CORRUPT    /* not a FAT12 volume this reader accepts, or a broken directory entry or chain */
} cfgdisk_err_t;

typedef struct {
    const char *name;      /* long name, ASCII, 1..CFGDISK_NAME_MAX characters, for example "config.json" */
    const char *short83;   /* 8.3 name, exactly 11 characters, space padded, for example "CONFIG~1JSO" */
    const uint8_t *data;
    size_t len;
} cfgdisk_file_t;

/* Writes a fresh volume (label XOVER) of img_len bytes (a multiple of CFGDISK_SECTOR, at most
 * CFGDISK_BYTES and large enough for the fixed layout) holding the files in order, each contiguous. */
cfgdisk_err_t cfgdisk_format(uint8_t *img, size_t img_len, const cfgdisk_file_t *files, size_t n);

/* Copies the root-directory file whose long name, or 8.3 name written as NAME.EXT, equals name
 * (ASCII case ignored) into out. *len is set only on CFGDISK_OK. */
cfgdisk_err_t cfgdisk_read(const uint8_t *img, size_t img_len, const char *name, uint8_t *out, size_t cap,
                           size_t *len);

const char *cfgdisk_err_str(cfgdisk_err_t e);

#endif /* CFGDISK_H */
