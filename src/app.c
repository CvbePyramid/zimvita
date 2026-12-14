/* app - ZIM reader UI: archive list, article reader, title search, tile map.
 * All device access goes through platform.h so this file builds and runs on the host. */
#include "app.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "htmltext.h"
#include "platform.h"
#include "tilemap.h"
#include "zimcore.h"

#define HDR_H 30
#define FTR_H 26
#define MARGIN 14
#define MAX_HIST 32
#define MAX_RES 12
#define NTILES 48
#define MAX_ZIMS 24

#define RGBA(r, g, b, a) (((uint32_t)(r) << 24) | ((uint32_t)(g) << 16) | ((uint32_t)(b) << 8) | (a))
#define C_BG    RGBA(18, 20, 26, 255)
#define C_BAR   RGBA(34, 38, 50, 255)
#define C_TEXT  RGBA(225, 225, 225, 255)
#define C_DIM   RGBA(130, 135, 150, 255)
#define C_HEAD  RGBA(255, 205, 90, 255)
#define C_LINK  RGBA(110, 175, 255, 255)
#define C_SEL   RGBA(255, 255, 255, 255)
#define C_SELBG RGBA(50, 110, 200, 255)
#define C_ERR   RGBA(255, 120, 110, 255)

enum { M_HOME, M_ARTICLE, M_SEARCH, M_MAP };

typedef struct { char path[ZIM_STR_MAX]; int scroll, sel; } hist_t;
typedef struct { int z, x, y, layer; tex_t tex; int missing; unsigned long tick; } tile_t;

static struct {
    input_t in;
    int mode, quit, frame, cpu_i, cpu_cfg;
    char dir[256];
    char zims[MAX_ZIMS][256]; int nzims, zsel;
    zim_t *z; char zname[256];
    hdoc_t doc; hline_t *lines; int nlines; int have_doc;
    char cur_path[ZIM_STR_MAX], cur_title[ZIM_STR_MAX];
    int scroll, sel, lh;
    hist_t hist[MAX_HIST]; int nhist;
    char msg[200]; int msg_left, msg_err;
    int hold_up, hold_down;
    /* search */
    char q[96]; int qlen, gx, gy, page, focus, nres, rsel, search_ok;
    zim_entry_t res[MAX_RES];
    /* map */
    mapview_t mv; char tmpl[2][160]; int nlayers, layer, has_map, tile_known;
    int cfg_zoom_min, cfg_zoom_max, cfg_zoom; double cfg_lat, cfg_lon;
    tile_t tiles[NTILES]; unsigned long tick;
    int was_touch, last_tx, last_ty;
} A;

static const int CPUS[] = { 111, 166, 222, 333, 444 };

/* ----------------------------------------------------------------- utils */

static void say(int err, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void say(int err, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(A.msg, sizeof A.msg, fmt, ap);
    va_end(ap);
    A.msg_left = 150; A.msg_err = err;
}

static int meas(const char *s, size_t n, void *c) { (void)c; return plat_text_width(s, n); }

static int ends_with_ci(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    if (a < b) return 0;
    for (size_t i = 0; i < b; i++) if (tolower((unsigned char)s[a - b + i]) != suf[i]) return 0;
    return 1;
}

static void utf8_backspace(char *s, int *len) {
    if (*len <= 0) return;
    int i = *len - 1;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    s[i] = 0; *len = i;
}

/* ---------------------------------------------------------------- config */

static void load_config(void) {
    A.nlayers = 0;
    snprintf(A.tmpl[0], sizeof A.tmpl[0], "map_tiles/{z}/{x}/{y}.png");
    A.nlayers = 1;
    A.cfg_zoom_min = 0; A.cfg_zoom_max = 12; A.cfg_zoom = 3; A.cfg_lat = 0; A.cfg_lon = 0; A.cpu_cfg = 0;
    char p[300]; snprintf(p, sizeof p, "%s/config.ini", A.dir);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[300];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='); if (!eq || line[0] == '#') continue;
        *eq = 0; char *k = line, *v = eq + 1;
        size_t l = strlen(v); while (l && (v[l - 1] == '\n' || v[l - 1] == '\r' || v[l - 1] == ' ')) v[--l] = 0;
        if (!strcmp(k, "tiles")) snprintf(A.tmpl[0], sizeof A.tmpl[0], "%s", v);
        else if (!strcmp(k, "tiles2")) { snprintf(A.tmpl[1], sizeof A.tmpl[1], "%s", v); A.nlayers = 2; }
        else if (!strcmp(k, "zoom_min")) A.cfg_zoom_min = atoi(v);
        else if (!strcmp(k, "zoom_max")) A.cfg_zoom_max = atoi(v);
        else if (!strcmp(k, "zoom")) A.cfg_zoom = atoi(v);
        else if (!strcmp(k, "lat")) A.cfg_lat = atof(v);
        else if (!strcmp(k, "lon")) A.cfg_lon = atof(v);
        else if (!strcmp(k, "cpu_mhz")) A.cpu_cfg = atoi(v);
    }
    fclose(f);
}

static void scan_zims(void) {
    A.nzims = 0;
    DIR *d = opendir(A.dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && A.nzims < MAX_ZIMS)
        if (ends_with_ci(e->d_name, ".zim") && strlen(e->d_name) < sizeof A.zims[0])
            strcpy(A.zims[A.nzims++], e->d_name);
    closedir(d);
    for (int i = 1; i < A.nzims; i++)   /* tiny insertion sort */
        for (int j = i; j > 0 && strcmp(A.zims[j - 1], A.zims[j]) > 0; j--) {
            char t[256]; strcpy(t, A.zims[j]); strcpy(A.zims[j], A.zims[j - 1]); strcpy(A.zims[j - 1], t);
        }
}

/* --------------------------------------------------------------- article */

static void free_doc(void) {
    if (A.have_doc) hdoc_free(&A.doc);
    free(A.lines); A.lines = NULL; A.nlines = 0; A.have_doc = 0;
}

static int view_h(void) { return PLAT_H - HDR_H - FTR_H; }
static int max_scroll(void) { int t = A.nlines * A.lh + 12 - view_h(); return t > 0 ? t : 0; }
static void clamp_scroll(void) { if (A.scroll > max_scroll()) A.scroll = max_scroll(); if (A.scroll < 0) A.scroll = 0; }

/* Load an entry into the reader. Returns 0 on success; on failure the previous article is untouched. */
static int load_entry(zim_entry_t *e) {
    int rc = zim_resolve(A.z, e);
    if (rc) { say(1, "Redirect error: %s", zim_strerror(rc)); return -1; }
    const char *mime = zim_mime_str(A.z, e);
    if (!mime || (strncmp(mime, "text/html", 9) && strncmp(mime, "application/xhtml", 17))) {
        say(1, "Cannot show %s (%s)", e->path, mime ? mime : "?"); return -1;
    }
    uint8_t *data; size_t len;
    if ((rc = zim_read(A.z, e, &data, &len)) != 0) { say(1, "Read error: %s", zim_strerror(rc)); return -1; }
    hdoc_t nd;
    rc = hdoc_parse((const char *)data, len, &nd);
    free(data);
    if (rc) { say(1, "Parse error"); return -1; }
    hline_t *nl; int nn;
    if (hdoc_layout(&nd, PLAT_W - 2 * MARGIN, meas, NULL, &nl, &nn)) { hdoc_free(&nd); say(1, "Layout error"); return -1; }
    free_doc();
    A.doc = nd; A.lines = nl; A.nlines = nn; A.have_doc = 1;
    snprintf(A.cur_path, sizeof A.cur_path, "%s", e->path);
    snprintf(A.cur_title, sizeof A.cur_title, "%s", e->title);
    A.scroll = 0; A.sel = -1;
    return 0;
}

static void push_hist(void) {
    if (!A.have_doc) return;
    if (A.nhist == MAX_HIST) { memmove(&A.hist[0], &A.hist[1], sizeof(hist_t) * (MAX_HIST - 1)); A.nhist--; }
    snprintf(A.hist[A.nhist].path, ZIM_STR_MAX, "%s", A.cur_path);
    A.hist[A.nhist].scroll = A.scroll; A.hist[A.nhist].sel = A.sel; A.nhist++;
}

static int navigate(const char *path) {
    zim_entry_t e;
    int rc = zim_find_path(A.z, path, &e);
    if (rc) { say(1, "Not in this archive: %s", path); return -1; }
    hist_t h; int had = A.have_doc;
    snprintf(h.path, ZIM_STR_MAX, "%s", A.cur_path); h.scroll = A.scroll; h.sel = A.sel;
    if (load_entry(&e)) return -1;
    if (had) {
        if (A.nhist == MAX_HIST) { memmove(&A.hist[0], &A.hist[1], sizeof(hist_t) * (MAX_HIST - 1)); A.nhist--; }
        A.hist[A.nhist++] = h;
    }
    A.mode = M_ARTICLE;
    return 0;
}

static void go_back(void) {
    while (A.nhist > 0) {
        hist_t h = A.hist[--A.nhist];
        zim_entry_t e;
        if (zim_find_path(A.z, h.path, &e) == 0 && load_entry(&e) == 0) { A.scroll = h.scroll; A.sel = h.sel; clamp_scroll(); return; }
    }
    /* nothing left: close the archive and return to the list */
    free_doc(); zim_close(A.z); A.z = NULL; A.mode = M_HOME;
    for (int i = 0; i < NTILES; i++) { if (A.tiles[i].tex) plat_tex_free(A.tiles[i].tex); }
    memset(A.tiles, 0, sizeof A.tiles);
}

static int open_zim(const char *name) {
    char p[600]; snprintf(p, sizeof p, "%s/%s", A.dir, name);
    int err; zim_t *z = zim_open(p, 2, 24u << 20, &err);
    if (!z) { say(1, "Cannot open %s: %s", name, zim_strerror(err)); return -1; }
    if (A.z) zim_close(A.z);
    A.z = z; snprintf(A.zname, sizeof A.zname, "%s", name);
    free_doc(); A.nhist = 0; A.cur_path[0] = 0;
    zim_entry_t e;
    if (zim_main_entry(z, &e) != 0 || load_entry(&e) != 0) {
        /* no main page: fall back to the first title */
        if (zim_title_at(z, 0, &e) != 0 || load_entry(&e) != 0) { say(1, "%s has no readable start page", name); zim_close(z); A.z = NULL; return -1; }
    }
    A.mode = M_ARTICLE;
    /* map support: is there a z=0 tile? */
    char tp[200]; zim_entry_t te;
    mv_tile_path(tp, sizeof tp, A.tmpl[0], 0, 0, 0);
    A.has_map = zim_find_path(z, tp, &te) == 0;
    A.layer = 0; A.tile_known = 0;
    mv_init(&A.mv, A.cfg_lat, A.cfg_lon, A.cfg_zoom, 256, A.cfg_zoom_min, A.cfg_zoom_max);
    A.qlen = 0; A.q[0] = 0; A.nres = 0;
    return 0;
}

static void scroll_to_line(int line) {
    int y = line * A.lh;
    if (y < A.scroll) A.scroll = y - A.lh;
    else if (y + A.lh > A.scroll + view_h() - 12) A.scroll = y + A.lh - view_h() + 12 + A.lh;
    clamp_scroll();
}

static void step_link(int dir) {
    int n = A.doc.nlinks; if (!n) return;
    int i = A.sel;
    if (i < 0) {
        size_t off = A.lines[A.scroll / A.lh < A.nlines ? A.scroll / A.lh : A.nlines - 1].start;
        int base = 0; while (base < n && A.doc.links[base].start < off) base++;
        i = dir > 0 ? base - 1 : base;
    }
    for (;;) {
        i += dir;
        if (i < 0 || i >= n) return;
        if (A.doc.links[i].internal) break;
    }
    A.sel = i;
    scroll_to_line(hdoc_line_of(A.lines, A.nlines, A.doc.links[i].start));
}

static void follow_link(void) {
    if (A.sel < 0 || A.sel >= A.doc.nlinks) return;
    char path[ZIM_STR_MAX];
    if (!hdoc_resolve_href(A.cur_path, A.doc.links[A.sel].href, path, sizeof path)) { say(1, "External link: %s", A.doc.links[A.sel].href); return; }
    navigate(path);
}

/* ---------------------------------------------------------------- search */

static const char *CELLS_ACC[40] = {
    "\xC3\xA1", "\xC3\xA0", "\xC3\xA2", "\xC3\xA3", "\xC3\xA4", "\xC3\xA9", "\xC3\xA8", "\xC3\xAA", "\xC3\xAB", "\xC3\xAD",
    "\xC3\xAC", "\xC3\xAE", "\xC3\xAF", "\xC3\xB3", "\xC3\xB2", "\xC3\xB4", "\xC3\xB5", "\xC3\xB6", "\xC3\xBA", "\xC3\xB9",
    "\xC3\xBB", "\xC3\xBC", "\xC3\xA7", "\xC3\xB1", "\xC3\x81", "\xC3\x89", "\xC3\x8D", "\xC3\x93", "\xC3\x9A", "\xC3\x87",
    "\xC3\x80", "\xC3\x83", "\xC3\x95", "\xC3\x91", "'", "(", ")", "/", ",", "&" };
static const char *ASCII_PAGES[2] = { "abcdefghijklmnopqrstuvwxyz0123456789 -_.", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_." };

static const char *cell(int page, int idx, char *buf) {
    if (page == 2) return CELLS_ACC[idx];
    buf[0] = ASCII_PAGES[page][idx]; buf[1] = 0;
    return buf;
}

static void search_update(void) {
    A.nres = 0; A.rsel = 0;
    uint32_t cnt;
    if (zim_title_count(A.z, &cnt) != 0) { A.search_ok = 0; return; }
    A.search_ok = 1;
    int n = zim_title_prefix(A.z, A.q, A.res, MAX_RES);
    if (n < 0) n = 0;
    A.nres = n;
    /* titles are case-sensitive: also try the capitalised first letter */
    if (A.nres < MAX_RES && A.qlen > 0 && islower((unsigned char)A.q[0])) {
        char q2[sizeof A.q]; memcpy(q2, A.q, (size_t)A.qlen + 1); q2[0] = (char)toupper((unsigned char)q2[0]);
        zim_entry_t *tmp = (zim_entry_t *)malloc(sizeof(zim_entry_t) * MAX_RES);
        if (tmp) {
            int m = zim_title_prefix(A.z, q2, tmp, MAX_RES);
            for (int i = 0; i < m && A.nres < MAX_RES; i++) {
                int dup = 0;
                for (int j = 0; j < A.nres; j++) if (A.res[j].index == tmp[i].index) dup = 1;
                if (!dup) A.res[A.nres++] = tmp[i];
            }
            free(tmp);
        }
    }
}

static void update_search(void) {
    input_t *in = &A.in;
    uint32_t p = in->pressed;
    if (p & B_CIRCLE) { A.mode = M_ARTICLE; return; }
    if (p & B_TRIANGLE) A.focus = !A.focus;
    if (p & B_L) A.page = (A.page + 2) % 3;
    if (p & B_R) A.page = (A.page + 1) % 3;
    if (p & B_SQUARE) { utf8_backspace(A.q, &A.qlen); search_update(); }
    if (p & B_START) { A.q[0] = 0; A.qlen = 0; search_update(); }
    if (A.focus == 0) {
        if (p & B_LEFT) A.gx = (A.gx + 9) % 10;
        if (p & B_RIGHT) A.gx = (A.gx + 1) % 10;
        if (p & B_UP) A.gy = (A.gy + 3) % 4;
        if (p & B_DOWN) A.gy = (A.gy + 1) % 4;
        if (p & B_CROSS) {
            char b[2]; const char *c = cell(A.page, A.gy * 10 + A.gx, b);
            size_t cl = strlen(c);
            if (A.qlen + (int)cl < (int)sizeof A.q - 1) { memcpy(A.q + A.qlen, c, cl + 1); A.qlen += (int)cl; search_update(); }
        }
    } else {
        if ((p & B_UP) && A.rsel > 0) A.rsel--;
        if ((p & B_DOWN) && A.rsel + 1 < A.nres) A.rsel++;
        if ((p & B_CROSS) && A.nres) { char path[ZIM_STR_MAX]; snprintf(path, sizeof path, "%s", A.res[A.rsel].path); navigate(path); }
    }
}

static void draw_search(void) {
    plat_rect(0, HDR_H, PLAT_W, PLAT_H - HDR_H - FTR_H, C_BG);
    int lh = A.lh;
    char line[160]; snprintf(line, sizeof line, "Search titles: %s_", A.q);
    plat_text(MARGIN, HDR_H + 8, C_HEAD, line, strlen(line));
    const char *pn[3] = { "abc", "ABC", "\xC3\xA1\xC3\xA9\xC3\xA7" };
    for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++) {
        int x = MARGIN + c * 38, y = HDR_H + 44 + r * 38;
        int sel = (A.focus == 0 && A.gx == c && A.gy == r);
        plat_rect(x, y, 34, 34, sel ? C_SELBG : C_BAR);
        char b[2]; const char *s = cell(A.page, r * 10 + c, b);
        int w = plat_text_width(s, strlen(s));
        plat_text(x + (34 - w) / 2, y + (34 - lh) / 2, sel ? C_SEL : C_TEXT, s, strlen(s));
    }
    snprintf(line, sizeof line, "page: %s  (L/R)", pn[A.page]);
    plat_text(MARGIN, HDR_H + 44 + 4 * 38 + 6, C_DIM, line, strlen(line));
    int rx = 420;
    if (!A.search_ok) plat_text(rx, HDR_H + 44, C_ERR, "No title index in this file", 27);
    for (int i = 0; i < A.nres; i++) {
        int y = HDR_H + 44 + i * (lh + 6);
        int sel = A.focus == 1 && i == A.rsel;
        if (sel) plat_rect(rx - 4, y - 2, PLAT_W - rx - 10, lh + 4, C_SELBG);
        plat_text(rx, y, sel ? C_SEL : C_TEXT, A.res[i].title, strlen(A.res[i].title));
    }
}

/* ------------------------------------------------------------------- map */

static tile_t *tile_get(int z, int x, int y, int layer, int *budget) {
    tile_t *free_slot = NULL, *lru = NULL;
    for (int i = 0; i < NTILES; i++) {
        tile_t *t = &A.tiles[i];
        if (t->tick && t->z == z && t->x == x && t->y == y && t->layer == layer) { t->tick = ++A.tick; return t; }
        if (!t->tick) free_slot = t; else if (!lru || t->tick < lru->tick) lru = t;
    }
    if (*budget <= 0) return NULL;
    (*budget)--;
    tile_t *t = free_slot ? free_slot : lru;
    if (t->tex) plat_tex_free(t->tex);
    memset(t, 0, sizeof *t);
    t->z = z; t->x = x; t->y = y; t->layer = layer; t->tick = ++A.tick; t->missing = 1;
    char path[200]; mv_tile_path(path, sizeof path, A.tmpl[layer], z, x, y);
    zim_entry_t e;
    if (zim_find_path(A.z, path, &e) == 0) {
        uint8_t *d; size_t l;
        if (zim_read(A.z, &e, &d, &l) == 0) {
            int w, h; t->tex = plat_tex_load(d, l, &w, &h);
            free(d);
            if (t->tex) {
                t->missing = 0;
                if (!A.tile_known && w == h && w >= 64 && w <= 1024) { A.tile_known = 1; A.mv.tile_px = w; }
            }
        }
    }
    return t;
}

static void update_map(void) {
    input_t *in = &A.in;
    if (in->pressed & B_CIRCLE) { A.mode = M_ARTICLE; return; }
    if ((in->pressed & B_CROSS) && A.nlayers > 1) A.layer = !A.layer;
    if (in->pressed & B_R) mv_zoom(&A.mv, 1);
    if (in->pressed & B_L) mv_zoom(&A.mv, -1);
    double dx = 0, dy = 0;
    if (in->held & B_LEFT)  dx -= 10;
    if (in->held & B_RIGHT) dx += 10;
    if (in->held & B_UP)    dy -= 10;
    if (in->held & B_DOWN)  dy += 10;
    dx += in->lx / 10.0; dy += in->ly / 10.0;
    if (in->touch) {
        if (A.was_touch) { dx += A.last_tx - in->tx; dy += A.last_ty - in->ty; }
        A.last_tx = in->tx; A.last_ty = in->ty;
    }
    A.was_touch = in->touch;
    if (dx || dy) mv_pan_px(&A.mv, dx, dy);
}

static void draw_map(void) {
    plat_rect(0, HDR_H, PLAT_W, PLAT_H - HDR_H - FTR_H, RGBA(40, 48, 60, 255));
    vtile_t vt[64];
    int vh = PLAT_H - HDR_H - FTR_H;
    int n = mv_visible(&A.mv, PLAT_W, vh, vt, 64);
    int budget = 2;
    for (int i = 0; i < n; i++) {
        tile_t *t = tile_get(vt[i].z, vt[i].x, vt[i].y, A.layer, &budget);
        if (t && t->tex) plat_tex_draw(t->tex, vt[i].sx, HDR_H + vt[i].sy, A.mv.tile_px, A.mv.tile_px);
    }
    int cx = PLAT_W / 2, cy = HDR_H + vh / 2;
    plat_rect(cx - 8, cy - 1, 17, 3, RGBA(255, 60, 60, 255));
    plat_rect(cx - 1, cy - 8, 3, 17, RGBA(255, 60, 60, 255));
    char s[120];
    snprintf(s, sizeof s, "z%d  %.4f, %.4f  layer %d/%d", A.mv.zoom, A.mv.lat, A.mv.lon, A.layer + 1, A.nlayers);
    plat_text(MARGIN, HDR_H + 6, C_HEAD, s, strlen(s));
}

/* ------------------------------------------------------------------ home */

static void update_home(void) {
    input_t *in = &A.in;
    if ((in->pressed & B_UP) && A.zsel > 0) A.zsel--;
    if ((in->pressed & B_DOWN) && A.zsel + 1 < A.nzims) A.zsel++;
    if ((in->pressed & B_CROSS) && A.nzims) open_zim(A.zims[A.zsel]);
    if (in->pressed & B_SQUARE) scan_zims();
    if (in->pressed & B_CIRCLE) A.quit = 1;
}

static void draw_home(void) {
    plat_rect(0, HDR_H, PLAT_W, PLAT_H - HDR_H - FTR_H, C_BG);
    char s[400];
    if (!A.nzims) {
        plat_text(MARGIN, HDR_H + 20, C_ERR, "No .zim files found.", 20);
        snprintf(s, sizeof s, "Copy ZIM files to: %s", A.dir);
        plat_text(MARGIN, HDR_H + 20 + 2 * A.lh, C_TEXT, s, strlen(s));
        return;
    }
    for (int i = 0; i < A.nzims; i++) {
        int y = HDR_H + 12 + i * (A.lh + 6);
        if (y > PLAT_H - FTR_H - A.lh) break;
        if (i == A.zsel) plat_rect(MARGIN - 4, y - 2, PLAT_W - 2 * MARGIN + 8, A.lh + 4, C_SELBG);
        plat_text(MARGIN, y, i == A.zsel ? C_SEL : C_TEXT, A.zims[i], strlen(A.zims[i]));
    }
}

/* --------------------------------------------------------------- article */

static void update_article(void) {
    input_t *in = &A.in; uint32_t p = in->pressed;
    int step = A.lh * 3;
    if (p & B_UP) { A.scroll -= step; A.hold_up = 0; }
    if (p & B_DOWN) { A.scroll += step; A.hold_down = 0; }
    if (in->held & B_UP) { if (++A.hold_up > 15) A.scroll -= 14; } else A.hold_up = 0;
    if (in->held & B_DOWN) { if (++A.hold_down > 15) A.scroll += 14; } else A.hold_down = 0;
    if (in->ly > 20 || in->ly < -20) A.scroll += in->ly / 8;
    if (in->touch && A.was_touch) A.scroll += A.last_ty - in->ty;
    if (in->touch) { A.last_tx = in->tx; A.last_ty = in->ty; }
    A.was_touch = in->touch;
    if (p & B_L) A.scroll -= view_h() - A.lh;
    if (p & B_R) A.scroll += view_h() - A.lh;
    clamp_scroll();
    if (p & B_RIGHT) step_link(1);
    if (p & B_LEFT) step_link(-1);
    if (p & B_CROSS) follow_link();
    if (p & B_CIRCLE) go_back();
    if (p & B_TRIANGLE) { A.mode = M_SEARCH; A.focus = 0; search_update(); }
    if (p & B_SQUARE) { zim_entry_t e; if (zim_main_entry(A.z, &e) == 0) { push_hist(); if (load_entry(&e)) { A.nhist--; } } }
    if (p & B_SELECT) { if (A.has_map) A.mode = M_MAP; else say(1, "No map tiles in this archive (see config.ini)"); }
}

static void draw_article(void) {
    plat_rect(0, HDR_H, PLAT_W, view_h(), C_BG);
    if (!A.have_doc) return;
    int first = A.scroll / A.lh; if (first < 0) first = 0;
    for (int i = first; i < A.nlines; i++) {
        int y = HDR_H + 6 + i * A.lh - A.scroll;
        if (y > PLAT_H - FTR_H) break;
        const hline_t *ln = &A.lines[i];
        if (ln->end == ln->start) continue;
        hseg_t seg[64]; int ns = hline_segments(&A.doc, ln, seg, 64);
        int x = MARGIN;
        for (int k = 0; k < ns; k++) {
            const char *t = A.doc.text + seg[k].start; size_t l = seg[k].end - seg[k].start;
            int w = plat_text_width(t, l);
            uint32_t col = ln->heading ? C_HEAD : C_TEXT;
            if (seg[k].link >= 0) {
                if (seg[k].link == A.sel) { plat_rect(x - 1, y, w + 2, A.lh, C_SELBG); col = C_SEL; }
                else if (A.doc.links[seg[k].link].internal) col = C_LINK;
                else col = C_DIM;
            }
            plat_text(x, y, col, t, l);
            x += w;
        }
        if (ln->heading && ln->heading <= 2) plat_rect(MARGIN, y + A.lh - 2, 120, 1, C_HEAD);
    }
}

/* ------------------------------------------------------------- main loop */

static void draw_bars(void) {
    plat_rect(0, 0, PLAT_W, HDR_H, C_BAR);
    plat_rect(0, PLAT_H - FTR_H, PLAT_W, FTR_H, C_BAR);
    char s[1100];
    if (A.mode == M_HOME) snprintf(s, sizeof s, "ZIM Vita - choose an archive");
    else if (A.mode == M_SEARCH) snprintf(s, sizeof s, "%s - search", A.zname);
    else if (A.mode == M_MAP) snprintf(s, sizeof s, "%s - map", A.zname);
    else {
        int pct = max_scroll() ? A.scroll * 100 / max_scroll() : 100;
        snprintf(s, sizeof s, "%s  |  %s  |  %d%%", A.zname, A.cur_title, pct);
    }
    plat_text(MARGIN, (HDR_H - A.lh) / 2, C_TEXT, s, strlen(s));
    const char *h = "";
    switch (A.mode) {
    case M_HOME:    h = "Cross: open   Square: rescan   Circle: quit   Start: CPU"; break;
    case M_ARTICLE: h = "Left/Right: links  Cross: follow  Circle: back  Triangle: search  Square: home page  Select: map"; break;
    case M_SEARCH:  h = "Cross: type/open  Square: delete  Triangle: grid/results  L/R: keyboard page  Start: clear  Circle: cancel"; break;
    case M_MAP:     h = "Stick/touch: pan   L/R: zoom   Cross: layer   Circle: back"; break;
    }
    plat_text(MARGIN, PLAT_H - FTR_H + (FTR_H - A.lh) / 2, C_DIM, h, strlen(h));
    if (A.msg_left > 0) {
        A.msg_left--;
        int w = plat_text_width(A.msg, strlen(A.msg)) + 24;
        plat_rect((PLAT_W - w) / 2, PLAT_H - FTR_H - A.lh - 14, w, A.lh + 8, A.msg_err ? RGBA(120, 30, 30, 255) : C_SELBG);
        plat_text((PLAT_W - w) / 2 + 12, PLAT_H - FTR_H - A.lh - 10, C_SEL, A.msg, strlen(A.msg));
    }
}

int app_run(void) {
    memset(&A, 0, sizeof A);
    if (plat_init() != 0) return 1;
    snprintf(A.dir, sizeof A.dir, "%s", plat_data_dir());
    A.lh = plat_line_height();
    load_config();
    if (A.cpu_cfg) { plat_set_cpu_mhz(A.cpu_cfg); for (int i = 0; i < 5; i++) if (CPUS[i] == A.cpu_cfg) A.cpu_i = i; }
    scan_zims();
    A.mode = M_HOME;

    while (plat_running() && !A.quit) {
        plat_poll(&A.in);
        A.frame++;
        if (A.in.pressed & B_START && A.mode != M_SEARCH) {
            A.cpu_i = (A.cpu_i + 1) % 5; plat_set_cpu_mhz(CPUS[A.cpu_i]); say(0, "CPU %d MHz", CPUS[A.cpu_i]);
        }
        switch (A.mode) {
        case M_HOME: update_home(); break;
        case M_ARTICLE: update_article(); break;
        case M_SEARCH: update_search(); break;
        case M_MAP: update_map(); break;
        }
        plat_begin();
        plat_rect(0, 0, PLAT_W, PLAT_H, C_BG);
        switch (A.mode) {
        case M_HOME: draw_home(); break;
        case M_ARTICLE: draw_article(); break;
        case M_SEARCH: draw_search(); break;
        case M_MAP: draw_map(); break;
        }
        draw_bars();
        plat_end();
    }
    free_doc();
    if (A.z) zim_close(A.z);
    for (int i = 0; i < NTILES; i++) if (A.tiles[i].tex) plat_tex_free(A.tiles[i].tex);
    plat_quit();
    return 0;
}
