#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "zimcore.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ZIM_NO_ZSTD
#include <zstd.h>
#endif
#ifndef ZIM_NO_LZMA
#include <lzma.h>
#endif

#define ZIM_MAGIC 72173914u
#define IN_CHUNK  (32u * 1024u)
#define MAX_REDIRECTS 16

typedef struct {
    uint32_t cluster;      /* cluster number, UINT32_MAX = empty slot */
    uint8_t *data;         /* decompressed: offset table followed by blobs */
    size_t   len;
    int      osz;          /* offset width, 4 or 8 */
    uint64_t tick;
} slot_t;

typedef struct {
    int      state;        /* 0 = not tried, 1 = ready, -1 = unavailable */
    int      in_memory;
    uint64_t file_off;     /* file-backed list: absolute offset of u32 array */
    uint32_t *mem;         /* memory-backed list */
    uint32_t count;
    int      has_ns;       /* old-style list: entries of all namespaces, sorted by (ns,title) */
} titleidx_t;

struct zim {
    FILE    *f;
    uint64_t fsize;
    uint16_t major, minor;
    uint32_t entry_count, cluster_count, main_page;
    uint64_t url_ptr, title_ptr, cluster_ptr, mime_pos, checksum_pos;
    int      new_ns;
    char   **mimes;
    uint32_t nmimes;
    slot_t  *slots;
    int      nslots;
    uint64_t tick;
    size_t   max_cluster;
    titleidx_t tidx;
};

/* ------------------------------------------------------------------ io */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static uint64_t rdn(const uint8_t *p, int n) { return n == 8 ? rd64(p) : rd32(p); }

static int pread_(zim_t *z, uint64_t off, void *buf, size_t n) {
    if (n == 0) return ZIM_OK;
    if (off > z->fsize || n > z->fsize - off) return ZIM_ERR_FORMAT;
    if (fseeko(z->f, (off_t)off, SEEK_SET) != 0) return ZIM_ERR_IO;
    if (fread(buf, 1, n, z->f) != n) return ZIM_ERR_IO;
    return ZIM_OK;
}

static int rdn_at(zim_t *z, uint64_t off, int osz, uint64_t *v) {
    uint8_t b[8];
    int rc = pread_(z, off, b, (size_t)osz);
    if (rc) return rc;
    *v = rdn(b, osz);
    return ZIM_OK;
}

const char *zim_strerror(int err) {
    switch (err) {
    case ZIM_OK: return "ok";
    case ZIM_ERR_IO: return "I/O error";
    case ZIM_ERR_FORMAT: return "invalid or corrupt ZIM data";
    case ZIM_ERR_NOTFOUND: return "not found";
    case ZIM_ERR_NOMEM: return "out of memory";
    case ZIM_ERR_UNSUPPORTED: return "unsupported feature";
    case ZIM_ERR_TOOBIG: return "cluster too large for configured limit";
    default: return "unknown error";
    }
}

/* ---------------------------------------------------------------- open */

zim_t *zim_open(const char *path, int cache_slots, size_t max_cluster_bytes, int *err) {
    int dummy;
    if (!err) err = &dummy;
    *err = ZIM_OK;
    if (cache_slots < 1) cache_slots = 1;

    zim_t *z = (zim_t *)calloc(1, sizeof *z);
    if (!z) { *err = ZIM_ERR_NOMEM; return NULL; }
    z->f = fopen(path, "rb");
    if (!z->f) { *err = ZIM_ERR_IO; free(z); return NULL; }
    if (fseeko(z->f, 0, SEEK_END) != 0) { *err = ZIM_ERR_IO; goto fail; }
    z->fsize = (uint64_t)ftello(z->f);
    z->max_cluster = max_cluster_bytes ? max_cluster_bytes : (64u << 20);

    uint8_t h[80];
    if ((*err = pread_(z, 0, h, sizeof h)) != 0) goto fail;
    if (rd32(h) != ZIM_MAGIC) { *err = ZIM_ERR_FORMAT; goto fail; }
    z->major = rd16(h + 4);
    z->minor = rd16(h + 6);
    if (z->major != 5 && z->major != 6) { *err = ZIM_ERR_UNSUPPORTED; goto fail; }
    z->entry_count   = rd32(h + 24);
    z->cluster_count = rd32(h + 28);
    z->url_ptr       = rd64(h + 32);
    z->title_ptr     = rd64(h + 40);
    z->cluster_ptr   = rd64(h + 48);
    z->mime_pos      = rd64(h + 56);
    z->main_page     = rd32(h + 64);
    z->checksum_pos  = rd64(h + 72);
    z->new_ns        = (z->major == 6 && z->minor >= 1) ? 1 : 0;

    /* written to avoid unsigned wrap-around on hostile header values */
    if (z->url_ptr > z->fsize || 8ull * z->entry_count > z->fsize - z->url_ptr ||
        z->cluster_ptr > z->fsize || 8ull * z->cluster_count > z->fsize - z->cluster_ptr ||
        z->mime_pos >= z->fsize) { *err = ZIM_ERR_FORMAT; goto fail; }

    /* MIME list: NUL-terminated strings ended by an empty string. */
    {
        uint64_t lim = (z->url_ptr > z->mime_pos) ? z->url_ptr - z->mime_pos : 0;
        if (lim == 0 || lim > (1u << 20)) lim = 65536;
        if (lim > z->fsize - z->mime_pos) lim = z->fsize - z->mime_pos;
        uint8_t *buf = (uint8_t *)malloc((size_t)lim + 1);
        if (!buf) { *err = ZIM_ERR_NOMEM; goto fail; }
        if ((*err = pread_(z, z->mime_pos, buf, (size_t)lim)) != 0) { free(buf); goto fail; }
        buf[lim] = 0;
        size_t p = 0; uint32_t cap = 16;
        z->mimes = (char **)calloc(cap, sizeof(char *));
        if (!z->mimes) { free(buf); *err = ZIM_ERR_NOMEM; goto fail; }
        while (p < lim && buf[p]) {
            size_t l = strlen((char *)buf + p);
            if (z->nmimes == cap) {
                cap *= 2;
                char **n = (char **)realloc(z->mimes, cap * sizeof(char *));
                if (!n) { free(buf); *err = ZIM_ERR_NOMEM; goto fail; }
                z->mimes = n;
            }
            z->mimes[z->nmimes] = (char *)malloc(l + 1);
            if (!z->mimes[z->nmimes]) { free(buf); *err = ZIM_ERR_NOMEM; goto fail; }
            memcpy(z->mimes[z->nmimes], buf + p, l + 1);
            z->nmimes++;
            p += l + 1;
        }
        free(buf);
    }

    z->nslots = cache_slots;
    z->slots = (slot_t *)calloc((size_t)cache_slots, sizeof(slot_t));
    if (!z->slots) { *err = ZIM_ERR_NOMEM; goto fail; }
    for (int i = 0; i < cache_slots; i++) z->slots[i].cluster = UINT32_MAX;
    return z;

fail:
    zim_close(z);
    return NULL;
}

void zim_close(zim_t *z) {
    if (!z) return;
    if (z->f) fclose(z->f);
    for (uint32_t i = 0; i < z->nmimes; i++) free(z->mimes[i]);
    free(z->mimes);
    if (z->slots) for (int i = 0; i < z->nslots; i++) free(z->slots[i].data);
    free(z->slots);
    free(z->tidx.mem);
    free(z);
}

uint32_t zim_entry_count(const zim_t *z)   { return z->entry_count; }
uint32_t zim_cluster_count(const zim_t *z) { return z->cluster_count; }
int zim_has_new_namespaces(const zim_t *z) { return z->new_ns; }
int zim_version_major(const zim_t *z)      { return z->major; }
int zim_version_minor(const zim_t *z)      { return z->minor; }

const char *zim_mime_str(const zim_t *z, const zim_entry_t *e) {
    if (e->is_redirect || e->mime_idx >= z->nmimes) return NULL;
    return z->mimes[e->mime_idx];
}

/* ------------------------------------------------------------- entries */

int zim_entry_at(zim_t *z, uint32_t index, zim_entry_t *e) {
    if (index >= z->entry_count) return ZIM_ERR_NOTFOUND;
    uint8_t pb[8];
    int rc = pread_(z, z->url_ptr + 8ull * index, pb, 8);
    if (rc) return rc;
    uint64_t off = rd64(pb);
    if (off >= z->fsize) return ZIM_ERR_FORMAT;

    uint8_t b[1100];
    size_t n = sizeof b;
    if (z->fsize - off < n) n = (size_t)(z->fsize - off);
    if (n < 16) return ZIM_ERR_FORMAT;
    rc = pread_(z, off, b, n);
    if (rc) return rc;

    memset(e, 0, sizeof *e);
    e->index = index;
    uint16_t mime = rd16(b);
    e->ns = (char)b[3];
    size_t p;
    if (mime == 0xFFFF) {
        e->is_redirect = 1;
        e->redirect_index = rd32(b + 8);
        p = 12;
    } else if (mime == 0xFFFE || mime == 0xFFFD) {
        return ZIM_ERR_UNSUPPORTED; /* link target / deleted entries */
    } else {
        e->mime_idx = mime;
        e->cluster = rd32(b + 8);
        e->blob = rd32(b + 12);
        p = 16;
    }
    for (int s = 0; s < 2; s++) {
        size_t q = p;
        while (q < n && b[q]) q++;
        if (q >= n) return ZIM_ERR_FORMAT;
        size_t l = q - p;
        if (l >= ZIM_STR_MAX) l = ZIM_STR_MAX - 1;
        memcpy(s == 0 ? e->path : e->title, b + p, l);
        (s == 0 ? e->path : e->title)[l] = 0;
        p = q + 1;
    }
    if (e->title[0] == 0) memcpy(e->title, e->path, strlen(e->path) + 1);
    return ZIM_OK;
}

int zim_find(zim_t *z, char ns, const char *path, zim_entry_t *e) {
    uint32_t lo = 0, hi = z->entry_count;
    zim_entry_t tmp;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int rc = zim_entry_at(z, mid, &tmp);
        if (rc) return rc;
        int c = ((unsigned char)tmp.ns > (unsigned char)ns) - ((unsigned char)tmp.ns < (unsigned char)ns);
        if (c == 0) c = strcmp(tmp.path, path);
        if (c == 0) { *e = tmp; return ZIM_OK; }
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return ZIM_ERR_NOTFOUND;
}

int zim_find_path(zim_t *z, const char *path, zim_entry_t *e) {
    const char *order = z->new_ns ? "C" : "AI-";
    int rc = ZIM_ERR_NOTFOUND;
    for (const char *n = order; *n; n++) {
        rc = zim_find(z, *n, path, e);
        if (rc != ZIM_ERR_NOTFOUND) return rc;
    }
    return rc;
}

int zim_resolve(zim_t *z, zim_entry_t *e) {
    for (int i = 0; e->is_redirect; i++) {
        if (i >= MAX_REDIRECTS) return ZIM_ERR_FORMAT;
        int rc = zim_entry_at(z, e->redirect_index, e);
        if (rc) return rc;
    }
    return ZIM_OK;
}

int zim_main_entry(zim_t *z, zim_entry_t *e) {
    int rc;
    if (z->main_page != 0xFFFFFFFFu) {
        rc = zim_entry_at(z, z->main_page, e);
        if (rc == ZIM_OK) return zim_resolve(z, e);
    }
    rc = zim_find(z, 'W', "mainPage", e);
    if (rc) return rc;
    return zim_resolve(z, e);
}

/* ------------------------------------------------------------ clusters */

typedef struct { uint64_t start; int comp; int osz; } cinfo_t;

static int cluster_info(zim_t *z, uint32_t ci, cinfo_t *c) {
    if (ci >= z->cluster_count) return ZIM_ERR_FORMAT;
    uint64_t start; uint8_t info;
    int rc = rdn_at(z, z->cluster_ptr + 8ull * ci, 8, &start);
    if (rc) return rc;
    if ((rc = pread_(z, start, &info, 1)) != 0) return rc;
    c->start = start;
    c->comp = info & 0x0F;
    c->osz = (info & 0x10) ? 8 : 4;
    return ZIM_OK;
}

/* File position and length of a blob inside an UNCOMPRESSED cluster. */
static int unc_blob_range(zim_t *z, const cinfo_t *c, uint32_t blob, uint64_t *foff, uint64_t *len) {
    uint64_t base = c->start + 1, first, o0, o1;
    int rc = rdn_at(z, base, c->osz, &first);
    if (rc) return rc;
    if (first < (uint64_t)c->osz || first % (uint64_t)c->osz) return ZIM_ERR_FORMAT;
    uint64_t count = first / (uint64_t)c->osz;
    if ((uint64_t)blob + 1 >= count) return ZIM_ERR_FORMAT;
    if ((rc = rdn_at(z, base + (uint64_t)blob * c->osz, c->osz, &o0)) != 0) return rc;
    if ((rc = rdn_at(z, base + ((uint64_t)blob + 1) * c->osz, c->osz, &o1)) != 0) return rc;
    if (o1 < o0 || base > z->fsize || o1 > z->fsize - base) return ZIM_ERR_FORMAT;
    *foff = base + o0;
    *len = o1 - o0;
    return ZIM_OK;
}

static int grow(uint8_t **buf, size_t *cap, size_t max) {
    if (*cap >= max) return ZIM_ERR_TOOBIG;
    size_t ncap = *cap * 2;
    if (ncap > max) ncap = max;
    uint8_t *n = (uint8_t *)realloc(*buf, ncap);
    if (!n) return ZIM_ERR_NOMEM;
    *buf = n; *cap = ncap;
    return ZIM_OK;
}

static int decode_none(zim_t *z, const cinfo_t *c, uint8_t **out, size_t *len) {
    uint64_t base = c->start + 1, first, total;
    int rc = rdn_at(z, base, c->osz, &first);
    if (rc) return rc;
    if (first < (uint64_t)c->osz || first % (uint64_t)c->osz) return ZIM_ERR_FORMAT;
    if (first > z->max_cluster) return ZIM_ERR_TOOBIG;
    if ((rc = rdn_at(z, base + first - c->osz, c->osz, &total)) != 0) return rc;
    if (total < first || total > z->max_cluster) return total < first ? ZIM_ERR_FORMAT : ZIM_ERR_TOOBIG;
    uint8_t *buf = (uint8_t *)malloc((size_t)total ? (size_t)total : 1);
    if (!buf) return ZIM_ERR_NOMEM;
    if ((rc = pread_(z, base, buf, (size_t)total)) != 0) { free(buf); return rc; }
    *out = buf; *len = (size_t)total;
    return ZIM_OK;
}

#ifndef ZIM_NO_ZSTD
static int decode_zstd(zim_t *z, const cinfo_t *c, uint8_t **out, size_t *len) {
    int rc = ZIM_OK;
    ZSTD_DCtx *d = ZSTD_createDCtx();
    uint8_t *in = (uint8_t *)malloc(IN_CHUNK);
    size_t cap = 256u * 1024u;
    if (cap > z->max_cluster) cap = z->max_cluster;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!d || !in || !buf) { rc = ZIM_ERR_NOMEM; goto done; }
    ZSTD_outBuffer ob = { buf, cap, 0 };
    uint64_t pos = c->start + 1;
    for (;;) {
        size_t n = IN_CHUNK;
        if (pos >= z->fsize) { rc = ZIM_ERR_FORMAT; goto done; }
        if (z->fsize - pos < n) n = (size_t)(z->fsize - pos);
        if ((rc = pread_(z, pos, in, n)) != 0) goto done;
        pos += n;
        ZSTD_inBuffer ib = { in, n, 0 };
        do {
            if (ob.pos == ob.size) {
                if ((rc = grow(&buf, &cap, z->max_cluster)) != 0) goto done;
                ob.dst = buf; ob.size = cap;
            }
            size_t r = ZSTD_decompressStream(d, &ob, &ib);
            if (ZSTD_isError(r)) { rc = ZIM_ERR_FORMAT; goto done; }
            if (r == 0) { *out = buf; *len = ob.pos; buf = NULL; rc = ZIM_OK; goto done; }
        } while (ib.pos < ib.size || ob.pos == ob.size);
    }
done:
    if (d) ZSTD_freeDCtx(d);
    free(in);
    free(buf);
    return rc;
}
#endif

#ifndef ZIM_NO_LZMA
static int decode_xz(zim_t *z, const cinfo_t *c, uint8_t **out, size_t *len) {
    int rc = ZIM_OK;
    lzma_stream s = LZMA_STREAM_INIT;
    uint8_t *in = (uint8_t *)malloc(IN_CHUNK);
    size_t cap = 256u * 1024u;
    if (cap > z->max_cluster) cap = z->max_cluster;
    uint8_t *buf = (uint8_t *)malloc(cap);
    int inited = 0;
    if (!in || !buf) { rc = ZIM_ERR_NOMEM; goto done; }
    if (lzma_stream_decoder(&s, UINT64_MAX, 0) != LZMA_OK) { rc = ZIM_ERR_UNSUPPORTED; goto done; }
    inited = 1;
    uint64_t pos = c->start + 1;
    s.next_out = buf; s.avail_out = cap;
    for (;;) {
        if (s.avail_in == 0) {
            size_t n = IN_CHUNK;
            if (pos >= z->fsize) { rc = ZIM_ERR_FORMAT; goto done; }
            if (z->fsize - pos < n) n = (size_t)(z->fsize - pos);
            if ((rc = pread_(z, pos, in, n)) != 0) goto done;
            pos += n;
            s.next_in = in; s.avail_in = n;
        }
        if (s.avail_out == 0) {
            size_t used = cap;
            if ((rc = grow(&buf, &cap, z->max_cluster)) != 0) goto done;
            s.next_out = buf + used; s.avail_out = cap - used;
        }
        lzma_ret r = lzma_code(&s, LZMA_RUN);
        if (r == LZMA_STREAM_END) { *out = buf; *len = cap - s.avail_out; buf = NULL; rc = ZIM_OK; goto done; }
        if (r != LZMA_OK && r != LZMA_BUF_ERROR) { rc = ZIM_ERR_FORMAT; goto done; }
    }
done:
    if (inited) lzma_end(&s);
    free(in);
    free(buf);
    return rc;
}
#endif

static int load_cluster(zim_t *z, uint32_t ci, slot_t **out) {
    slot_t *victim = NULL;
    for (int i = 0; i < z->nslots; i++) {
        if (z->slots[i].cluster == ci && z->slots[i].data) {
            z->slots[i].tick = ++z->tick;
            *out = &z->slots[i];
            return ZIM_OK;
        }
        if (!victim || z->slots[i].tick < victim->tick) victim = &z->slots[i];
    }
    cinfo_t c;
    int rc = cluster_info(z, ci, &c);
    if (rc) return rc;
    uint8_t *data = NULL; size_t len = 0;
    switch (c.comp) {
    case 0: case 1: rc = decode_none(z, &c, &data, &len); break;
#ifndef ZIM_NO_LZMA
    case 4: rc = decode_xz(z, &c, &data, &len); break;
#endif
#ifndef ZIM_NO_ZSTD
    case 5: rc = decode_zstd(z, &c, &data, &len); break;
#endif
    default: rc = ZIM_ERR_UNSUPPORTED;
    }
    if (rc) return rc;
    free(victim->data);
    victim->data = data; victim->len = len; victim->cluster = ci;
    victim->osz = c.osz; victim->tick = ++z->tick;
    *out = victim;
    return ZIM_OK;
}

static int slot_blob(const slot_t *s, uint32_t blob, size_t *off, size_t *len) {
    int osz = s->osz;
    if (s->len < (size_t)osz) return ZIM_ERR_FORMAT;
    uint64_t first = rdn(s->data, osz);
    if (first < (uint64_t)osz || first % (uint64_t)osz || first > s->len) return ZIM_ERR_FORMAT;
    uint64_t count = first / (uint64_t)osz;
    if ((uint64_t)blob + 1 >= count) return ZIM_ERR_FORMAT;
    uint64_t o0 = rdn(s->data + (size_t)blob * osz, osz);
    uint64_t o1 = rdn(s->data + ((size_t)blob + 1) * osz, osz);
    if (o1 < o0 || o1 > s->len || o0 < first) return ZIM_ERR_FORMAT;
    *off = (size_t)o0; *len = (size_t)(o1 - o0);
    return ZIM_OK;
}

int zim_read(zim_t *z, const zim_entry_t *e_in, uint8_t **out, size_t *len) {
    zim_entry_t e = *e_in;
    int rc = zim_resolve(z, &e);
    if (rc) return rc;
    cinfo_t c;
    if ((rc = cluster_info(z, e.cluster, &c)) != 0) return rc;

    uint8_t *res; size_t rl;
    if (c.comp <= 1) {
        /* uncompressed: read the blob straight from the file, skip the cache */
        uint64_t foff, l;
        if ((rc = unc_blob_range(z, &c, e.blob, &foff, &l)) != 0) return rc;
        if (l > z->max_cluster) return ZIM_ERR_TOOBIG;
        res = (uint8_t *)malloc((size_t)l + 1);
        if (!res) return ZIM_ERR_NOMEM;
        if ((rc = pread_(z, foff, res, (size_t)l)) != 0) { free(res); return rc; }
        rl = (size_t)l;
    } else {
        slot_t *s;
        if ((rc = load_cluster(z, e.cluster, &s)) != 0) return rc;
        size_t off;
        if ((rc = slot_blob(s, e.blob, &off, &rl)) != 0) return rc;
        res = (uint8_t *)malloc(rl + 1);
        if (!res) return ZIM_ERR_NOMEM;
        memcpy(res, s->data + off, rl);
    }
    res[rl] = 0;
    *out = res; *len = rl;
    return ZIM_OK;
}

int zim_metadata(zim_t *z, const char *name, char *buf, size_t cap) {
    zim_entry_t e;
    int rc = zim_find(z, 'M', name, &e);
    if (rc) return rc;
    uint8_t *d; size_t l;
    if ((rc = zim_read(z, &e, &d, &l)) != 0) return rc;
    if (cap) {
        size_t n = l < cap - 1 ? l : cap - 1;
        memcpy(buf, d, n);
        buf[n] = 0;
    }
    free(d);
    return ZIM_OK;
}

/* --------------------------------------------------------- title index */

static int title_init(zim_t *z) {
    titleidx_t *t = &z->tidx;
    if (t->state) return t->state > 0 ? ZIM_OK : ZIM_ERR_NOTFOUND;
    t->state = -1;

    zim_entry_t e;
    if (zim_find(z, 'X', "listing/titleOrdered/v1", &e) == ZIM_OK) {
        if (zim_resolve(z, &e) == ZIM_OK) {
            cinfo_t c;
            if (cluster_info(z, e.cluster, &c) == ZIM_OK) {
                uint64_t foff, l;
                if (c.comp <= 1 && unc_blob_range(z, &c, e.blob, &foff, &l) == ZIM_OK) {
                    t->file_off = foff; t->count = (uint32_t)(l / 4);
                    t->in_memory = 0; t->has_ns = 0; t->state = 1;
                    return ZIM_OK;
                }
                if (c.comp > 1) {
                    uint8_t *d; size_t l2;
                    if (zim_read(z, &e, &d, &l2) == ZIM_OK) {
                        uint32_t n = (uint32_t)(l2 / 4);
                        uint32_t *m = (uint32_t *)malloc((size_t)n * 4 + 4);
                        if (m) {
                            for (uint32_t i = 0; i < n; i++) m[i] = rd32(d + 4 * (size_t)i);
                            t->mem = m; t->count = n; t->in_memory = 1; t->has_ns = 0; t->state = 1;
                        }
                        free(d);
                        if (t->state > 0) return ZIM_OK;
                    }
                }
            }
        }
    }
    /* Older files: header title pointer list, all namespaces, sorted by (ns,title). */
    if (z->title_ptr != UINT64_MAX && z->title_ptr != 0 && z->title_ptr <= z->fsize &&
        4ull * z->entry_count <= z->fsize - z->title_ptr) {
        t->file_off = z->title_ptr; t->count = z->entry_count;
        t->in_memory = 0; t->has_ns = 1; t->state = 1;
        return ZIM_OK;
    }
    return ZIM_ERR_NOTFOUND;
}

static int title_idx(zim_t *z, uint32_t pos, uint32_t *idx) {
    titleidx_t *t = &z->tidx;
    if (pos >= t->count) return ZIM_ERR_NOTFOUND;
    if (t->in_memory) { *idx = t->mem[pos]; return ZIM_OK; }
    uint8_t b[4];
    int rc = pread_(z, t->file_off + 4ull * pos, b, 4);
    if (rc) return rc;
    *idx = rd32(b);
    return ZIM_OK;
}

int zim_title_count(zim_t *z, uint32_t *count) {
    int rc = title_init(z);
    if (rc) return rc;
    *count = z->tidx.count;
    return ZIM_OK;
}

int zim_title_at(zim_t *z, uint32_t pos, zim_entry_t *e) {
    int rc = title_init(z);
    if (rc) return rc;
    uint32_t idx;
    if ((rc = title_idx(z, pos, &idx)) != 0) return rc;
    return zim_entry_at(z, idx, e);
}

int zim_title_lower_bound(zim_t *z, const char *prefix, uint32_t *pos) {
    int rc = title_init(z);
    if (rc) return rc;
    uint32_t lo = 0, hi = z->tidx.count;
    zim_entry_t e;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if ((rc = zim_title_at(z, mid, &e)) != 0) return rc;
        int c;
        if (z->tidx.has_ns && e.ns != 'A') c = ((unsigned char)e.ns > 'A') ? 1 : -1;
        else c = strcmp(e.title, prefix);
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    *pos = lo;
    return ZIM_OK;
}

int zim_title_prefix(zim_t *z, const char *prefix, zim_entry_t *out, int max) {
    uint32_t pos;
    int rc = zim_title_lower_bound(z, prefix, &pos);
    if (rc) return rc;
    size_t pl = strlen(prefix);
    int n = 0;
    while (n < max) {
        zim_entry_t e;
        rc = zim_title_at(z, pos++, &e);
        if (rc == ZIM_ERR_NOTFOUND) break;
        if (rc) return rc;
        if (z->tidx.has_ns && e.ns != 'A') break;
        if (strncmp(e.title, prefix, pl) != 0) break;
        out[n++] = e;
    }
    return n;
}
