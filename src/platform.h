/* platform - the only things the UI needs from the device.
 * Implemented by platform_vita.c (vita2d) and platform_headless.c (scripted, for tests). */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#define PLAT_W 960
#define PLAT_H 544

enum {
    B_UP = 1 << 0, B_DOWN = 1 << 1, B_LEFT = 1 << 2, B_RIGHT = 1 << 3,
    B_CROSS = 1 << 4, B_CIRCLE = 1 << 5, B_SQUARE = 1 << 6, B_TRIANGLE = 1 << 7,
    B_L = 1 << 8, B_R = 1 << 9, B_START = 1 << 10, B_SELECT = 1 << 11
};

typedef struct {
    uint32_t pressed;      /* buttons that went down this frame */
    uint32_t held;         /* buttons currently down */
    int lx, ly;            /* left stick, -127..127 (already dead-zoned by the platform) */
    int touch, tx, ty;     /* front touch: down flag and position in screen pixels */
} input_t;

typedef struct plat_tex *tex_t;

/* colours are 0xRRGGBBAA */
int   plat_init(void);
void  plat_quit(void);
int   plat_running(void);
void  plat_poll(input_t *in);
void  plat_begin(void);
void  plat_end(void);
void  plat_rect(int x, int y, int w, int h, uint32_t rgba);
void  plat_text(int x, int y, uint32_t rgba, const char *s, size_t n);   /* y = top of the line */
int   plat_text_width(const char *s, size_t n);
int   plat_line_height(void);
tex_t plat_tex_load(const uint8_t *data, size_t len, int *w, int *h);    /* PNG or JPEG; NULL on failure */
void  plat_tex_free(tex_t t);
void  plat_tex_draw(tex_t t, int x, int y, int w, int h);                /* scaled to w x h */
void  plat_set_cpu_mhz(int mhz);
const char *plat_data_dir(void);

#endif
