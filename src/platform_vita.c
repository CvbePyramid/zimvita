/* PS Vita platform layer: vita2d for drawing, sceCtrl/sceTouch for input.
 *
 * NOT COMPILED OR RUN by the author (no VitaSDK in the authoring sandbox). Every vita2d / SDK call
 * is isolated in this one file so any signature mismatch is a quick fix. Things to double-check
 * against your installed headers are marked with CHECK.                                           */
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <vita2d.h>

#define DATA_DIR "ux0:data/zimvita"
#define BASELINE_PCT 80          /* CHECK: PGF text is drawn from the baseline; tune if text sits too high/low */

struct plat_tex { vita2d_texture *t; };

static vita2d_pgf *g_font;
static int g_lh = 20;
static uint32_t g_prev_buttons;

static unsigned int col(uint32_t c) {
    return RGBA8((c >> 24) & 0xFF, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

int plat_init(void) {
    sceIoMkdir(DATA_DIR, 0777);
    vita2d_init();
    vita2d_set_clear_color(RGBA8(18, 20, 26, 255));
    g_font = vita2d_load_default_pgf();
    if (!g_font) return -1;
    g_lh = vita2d_pgf_text_height(g_font, 1.0f, "Ag") + 4;          /* CHECK: returns int */
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    return 0;
}

void plat_quit(void) {
    vita2d_wait_rendering_done();
    if (g_font) vita2d_free_pgf(g_font);
    vita2d_fini();
}

int plat_running(void) { return 1; }   /* the app decides when to quit */

static int stick(int v) {               /* 0..255, centre ~127 -> -127..127 with dead zone */
    int d = v - 127;
    if (d > -24 && d < 24) return 0;
    return d;
}

void plat_poll(input_t *in) {
    static const struct { uint32_t sce, mine; } MAP[] = {
        { SCE_CTRL_UP, B_UP }, { SCE_CTRL_DOWN, B_DOWN }, { SCE_CTRL_LEFT, B_LEFT }, { SCE_CTRL_RIGHT, B_RIGHT },
        { SCE_CTRL_CROSS, B_CROSS }, { SCE_CTRL_CIRCLE, B_CIRCLE }, { SCE_CTRL_SQUARE, B_SQUARE },
        { SCE_CTRL_TRIANGLE, B_TRIANGLE }, { SCE_CTRL_LTRIGGER, B_L }, { SCE_CTRL_RTRIGGER, B_R },
        { SCE_CTRL_START, B_START }, { SCE_CTRL_SELECT, B_SELECT } };
    SceCtrlData pad; memset(&pad, 0, sizeof pad);
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t held = 0;
    for (unsigned i = 0; i < sizeof MAP / sizeof MAP[0]; i++) if (pad.buttons & MAP[i].sce) held |= MAP[i].mine;
    in->held = held;
    in->pressed = held & ~g_prev_buttons;
    g_prev_buttons = held;
    in->lx = stick(pad.lx); in->ly = stick(pad.ly);

    SceTouchData td; memset(&td, 0, sizeof td);
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
    in->touch = td.reportNum > 0;
    if (in->touch) { in->tx = td.report[0].x / 2; in->ty = td.report[0].y / 2; }   /* panel is 1920x1088 */
    else in->tx = in->ty = 0;
}

void plat_begin(void) { vita2d_start_drawing(); vita2d_clear_screen(); }
void plat_end(void)   { vita2d_end_drawing(); vita2d_swap_buffers(); }

void plat_rect(int x, int y, int w, int h, uint32_t rgba) {
    vita2d_draw_rectangle((float)x, (float)y, (float)w, (float)h, col(rgba));
}

void plat_text(int x, int y, uint32_t rgba, const char *s, size_t n) {
    char buf[1024];
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s, n); buf[n] = 0;
    vita2d_pgf_draw_text(g_font, x, y + g_lh * BASELINE_PCT / 100, col(rgba), 1.0f, buf);
}

int plat_text_width(const char *s, size_t n) {
    char buf[1024];
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s, n); buf[n] = 0;
    return vita2d_pgf_text_width(g_font, 1.0f, buf);                 /* CHECK: returns int */
}

int plat_line_height(void) { return g_lh; }

tex_t plat_tex_load(const uint8_t *d, size_t len, int *w, int *h) {
    vita2d_texture *t = NULL;
    if (len > 8 && !memcmp(d, "\x89" "PNG", 4)) t = vita2d_load_PNG_buffer(d);                    /* CHECK signature */
    else if (len > 3 && d[0] == 0xFF && d[1] == 0xD8) t = vita2d_load_JPEG_buffer(d, len);   /* CHECK signature */
    if (!t) return NULL;
    vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    tex_t r = (tex_t)malloc(sizeof *r);
    if (!r) { vita2d_free_texture(t); return NULL; }
    r->t = t;
    *w = vita2d_texture_get_width(t); *h = vita2d_texture_get_height(t);
    return r;
}

void plat_tex_free(tex_t t) {
    if (!t) return;
    vita2d_wait_rendering_done();           /* the GPU may still be reading it */
    vita2d_free_texture(t->t);
    free(t);
}

void plat_tex_draw(tex_t t, int x, int y, int w, int h) {
    if (!t || !t->t || w <= 0 || h <= 0) return;
    unsigned int tex_w = vita2d_texture_get_width(t->t);
    unsigned int tex_h = vita2d_texture_get_height(t->t);
    if (tex_w == 0 || tex_h == 0) return;
    float sx = (float)w / (float)tex_w;
    float sy = (float)h / (float)tex_h;
    vita2d_draw_texture_scale(t->t, (float)x, (float)y, sx, sy);
}

void plat_set_cpu_mhz(int mhz) {
    if (mhz < 41 || mhz > 444) return;
    scePowerSetArmClockFrequency(mhz);   /* CHECK: needs to be allowed for your app */
}

const char *plat_data_dir(void) { return DATA_DIR; }
