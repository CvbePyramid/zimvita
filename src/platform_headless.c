/* Headless platform: replays a script of button presses and prints what the UI draws.
 *   ZIMVITA_DIR     data directory (the *.zim files and config.ini)
 *   ZIMVITA_SCRIPT  script file, one command per line:
 *       press BTN[,BTN..] [count]    tap buttons (count times)
 *       hold BTN [frames]            hold a button
 *       stick LX LY [frames]         left stick, -127..127
 *       touch X Y [frames]           finger down at a point
 *       drag X0 Y0 X1 Y1 [frames]    finger drag
 *       wait [frames]
 *       dump [label]                 print the next rendered frame
 *   Buttons: up down left right cross circle square triangle l r start select
 * Text is measured as 8 px per character, line height 18.                       */
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t pressed, held; int lx, ly, touch, tx, ty; char *dump; } frame_t;
struct plat_tex { int w, h; };

static frame_t *F; static int nf, cap, idx;
static int cur_dump;
static char *cur_label;
typedef struct { int y, x; uint32_t col; char *s; } item_t;
static item_t *items; static int nitems, capitems;
static char xlines[64][80]; static int nx;
static const char *NAMES[] = { "up", "down", "left", "right", "cross", "circle", "square", "triangle", "l", "r", "start", "select" };

static uint32_t btn(const char *n) {
    for (int i = 0; i < 12; i++) if (!strcmp(n, NAMES[i])) return 1u << i;
    fprintf(stderr, "script: unknown button '%s'\n", n); exit(2);
}
static uint32_t btns(char *list) {
    uint32_t m = 0; char *save = NULL;
    for (char *t = strtok_r(list, ",", &save); t; t = strtok_r(NULL, ",", &save)) m |= btn(t);
    return m;
}
static frame_t *addf(void) {
    if (nf == cap) { cap = cap ? cap * 2 : 256; F = (frame_t *)realloc(F, (size_t)cap * sizeof *F); }
    memset(&F[nf], 0, sizeof F[nf]);
    return &F[nf++];
}

static void load_script(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); exit(2); }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char cmd[32] = "", a[64] = "", b[64] = "", c[64] = "", d[64] = "", e[64] = "";
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        if (line[0] == '#' || !line[0]) continue;
        int n = sscanf(line, "%31s %63s %63s %63s %63s %63s", cmd, a, b, c, d, e);
        if (!strcmp(cmd, "press")) {
            uint32_t m = btns(a); int cnt = n > 2 ? atoi(b) : 1;
            for (int i = 0; i < cnt; i++) { frame_t *p = addf(); p->pressed = m; p->held = m; addf(); }
        } else if (!strcmp(cmd, "hold")) {
            uint32_t m = btns(a); int fr = n > 2 ? atoi(b) : 30;
            for (int i = 0; i < fr; i++) { frame_t *p = addf(); p->held = m; if (!i) p->pressed = m; }
            addf();
        } else if (!strcmp(cmd, "stick")) {
            int fr = n > 3 ? atoi(c) : 1;
            for (int i = 0; i < fr; i++) { frame_t *p = addf(); p->lx = atoi(a); p->ly = atoi(b); }
            addf();
        } else if (!strcmp(cmd, "touch")) {
            int fr = n > 3 ? atoi(c) : 1;
            for (int i = 0; i < fr; i++) { frame_t *p = addf(); p->touch = 1; p->tx = atoi(a); p->ty = atoi(b); }
            addf();
        } else if (!strcmp(cmd, "drag")) {
            int x0 = atoi(a), y0 = atoi(b), x1 = atoi(c), y1 = atoi(d), fr = n > 5 ? atoi(e) : 10;
            for (int i = 0; i <= fr; i++) { frame_t *p = addf(); p->touch = 1; p->tx = x0 + (x1 - x0) * i / fr; p->ty = y0 + (y1 - y0) * i / fr; }
            addf();
        } else if (!strcmp(cmd, "wait")) {
            int fr = n > 1 ? atoi(a) : 1; for (int i = 0; i < fr; i++) addf();
        } else if (!strcmp(cmd, "dump")) {
            frame_t *p = addf(); p->dump = strdup(n > 1 ? line + 5 : "");
        } else { fprintf(stderr, "script: bad command '%s'\n", cmd); exit(2); }
    }
    fclose(f);
}

int plat_init(void) {
    const char *s = getenv("ZIMVITA_SCRIPT");
    if (!s) { fprintf(stderr, "set ZIMVITA_SCRIPT\n"); return -1; }
    load_script(s);
    return 0;
}
void plat_quit(void) {
    for (int i = 0; i < nf; i++) free(F[i].dump);
    free(F); free(items); fflush(stdout);
}
int plat_running(void) { return idx < nf; }

void plat_poll(input_t *in) {
    frame_t *p = &F[idx++];
    memset(in, 0, sizeof *in);
    in->pressed = p->pressed; in->held = p->held; in->lx = p->lx; in->ly = p->ly;
    in->touch = p->touch; in->tx = p->tx; in->ty = p->ty;
    cur_dump = p->dump != NULL; cur_label = p->dump;
}

void plat_begin(void) { nitems = 0; nx = 0; }

static int cmp_item(const void *a, const void *b) {
    const item_t *x = (const item_t *)a, *y = (const item_t *)b;
    return x->y != y->y ? x->y - y->y : x->x - y->x;
}

void plat_end(void) {
    if (cur_dump) {
        printf("=== frame %d %s\n", idx - 1, cur_label ? cur_label : "");
        qsort(items, (size_t)nitems, sizeof *items, cmp_item);
        for (int i = 0; i < nitems; i++) printf("T %3d %3d #%06x %s\n", items[i].y, items[i].x, items[i].col >> 8, items[i].s);
        for (int i = 0; i < nx; i++) printf("%s\n", xlines[i]);
    }
    for (int i = 0; i < nitems; i++) free(items[i].s);
    nitems = 0;
}

void plat_rect(int x, int y, int w, int h, uint32_t rgba) { (void)x; (void)y; (void)w; (void)h; (void)rgba; }

void plat_text(int x, int y, uint32_t rgba, const char *s, size_t n) {
    if (y < -18 || y > PLAT_H || x > PLAT_W) return;
    if (nitems == capitems) { capitems = capitems ? capitems * 2 : 128; items = (item_t *)realloc(items, (size_t)capitems * sizeof *items); }
    items[nitems].x = x; items[nitems].y = y; items[nitems].col = rgba;
    items[nitems].s = (char *)malloc(n + 1); memcpy(items[nitems].s, s, n); items[nitems].s[n] = 0;
    nitems++;
}

int plat_text_width(const char *s, size_t n) {
    int w = 0;
    for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) w += 8;
    return w;
}
int plat_line_height(void) { return 18; }

tex_t plat_tex_load(const uint8_t *d, size_t len, int *w, int *h) {
    if (len < 24 || memcmp(d, "\x89PNG\r\n\x1a\n", 8)) return NULL;
    tex_t t = (tex_t)malloc(sizeof *t);
    t->w = (int)((d[16] << 24) | (d[17] << 16) | (d[18] << 8) | d[19]);
    t->h = (int)((d[20] << 24) | (d[21] << 16) | (d[22] << 8) | d[23]);
    *w = t->w; *h = t->h;
    return t;
}
void plat_tex_free(tex_t t) { free(t); }
void plat_tex_draw(tex_t t, int x, int y, int w, int h) {
    if (cur_dump && nx < 64) snprintf(xlines[nx++], sizeof xlines[0], "X %4d %4d %dx%d (src %dx%d)", x, y, w, h, t->w, t->h);
}
void plat_set_cpu_mhz(int mhz) { fprintf(stderr, "[cpu %d]\n", mhz); }
const char *plat_data_dir(void) { const char *d = getenv("ZIMVITA_DIR"); return d ? d : "."; }
