/*
 * zimcore - minimal read-only ZIM archive reader in portable C.
 *
 * No libzim, no Xapian, no ICU, no mmap. Only stdio (fseeko/fread) plus
 * libzstd and liblzma for cluster decompression. Designed for small-memory
 * devices (PS Vita): never loads more than a few clusters at a time and reads
 * the title index straight from the file when it is stored uncompressed.
 *
 * Supports ZIM major version 5 and 6, old (A/I/-) and new (C/M/W/X) namespace
 * schemes, extended (64-bit offset) clusters, zstd/xz/uncompressed clusters.
 * Does not support: full-text search, split (.zimaa) archives, checksum check.
 */
#ifndef ZIMCORE_H
#define ZIMCORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZIM_OK            0
#define ZIM_ERR_IO       -1
#define ZIM_ERR_FORMAT   -2
#define ZIM_ERR_NOTFOUND -3
#define ZIM_ERR_NOMEM    -4
#define ZIM_ERR_UNSUPPORTED -5
#define ZIM_ERR_TOOBIG   -6

/* Longest path/title kept per entry; longer ones are truncated. */
#define ZIM_STR_MAX 512

typedef struct zim zim_t;

typedef struct {
    uint32_t index;          /* position in the URL-ordered entry list */
    uint16_t mime_idx;       /* index into the MIME list (not valid for redirects) */
    char     ns;             /* namespace byte, e.g. 'C' */
    int      is_redirect;
    uint32_t cluster, blob;  /* content entries */
    uint32_t redirect_index; /* redirect entries */
    char     path[ZIM_STR_MAX];
    char     title[ZIM_STR_MAX]; /* equals path when the file stores no title */
} zim_entry_t;

/* cache_slots: decompressed clusters kept in RAM (>=1).
 * max_cluster_bytes: refuse clusters whose decompressed size exceeds this. */
zim_t *zim_open(const char *path, int cache_slots, size_t max_cluster_bytes, int *err);
void   zim_close(zim_t *z);

uint32_t zim_entry_count(const zim_t *z);
uint32_t zim_cluster_count(const zim_t *z);
int      zim_has_new_namespaces(const zim_t *z);
int      zim_version_major(const zim_t *z);
int      zim_version_minor(const zim_t *z);
const char *zim_mime_str(const zim_t *z, const zim_entry_t *e); /* NULL for redirects */

/* Entry lookup. */
int zim_entry_at(zim_t *z, uint32_t index, zim_entry_t *e);
int zim_find(zim_t *z, char ns, const char *path, zim_entry_t *e);
/* User content by path (namespace-less on new files; tries A, I, - on old ones). */
int zim_find_path(zim_t *z, const char *path, zim_entry_t *e);
/* Follow redirects (max 16 hops) in place. */
int zim_resolve(zim_t *z, zim_entry_t *e);
/* Main page (header mainPage, or W/mainPage). Result is resolved. */
int zim_main_entry(zim_t *z, zim_entry_t *e);

/* Content. *out is malloc'd (len + 1 bytes, NUL-terminated); caller frees. */
int zim_read(zim_t *z, const zim_entry_t *e, uint8_t **out, size_t *len);
/* Metadata value from M/<name> into buf (NUL-terminated, truncated to cap). */
int zim_metadata(zim_t *z, const char *name, char *buf, size_t cap);

/* Title-ordered index (needs X/listing/titleOrdered/v1 or a header title list). */
int zim_title_count(zim_t *z, uint32_t *count);
int zim_title_at(zim_t *z, uint32_t pos, zim_entry_t *e);
/* First position whose title >= prefix (byte order, case-sensitive). */
int zim_title_lower_bound(zim_t *z, const char *prefix, uint32_t *pos);
/* Up to `max` entries whose title starts with prefix. Returns count or <0. */
int zim_title_prefix(zim_t *z, const char *prefix, zim_entry_t *out, int max);

const char *zim_strerror(int err);

#ifdef __cplusplus
}
#endif
#endif
