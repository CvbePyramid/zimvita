/* tilemap - Web-Mercator slippy-map maths for a tile-based map viewer. */
#ifndef TILEMAP_H
#define TILEMAP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double lat, lon;      /* centre of the view, degrees */
    int zoom;
    int tile_px;          /* pixel size of one tile at its native zoom (256 or 512 usually) */
    int min_zoom, max_zoom;
} mapview_t;

typedef struct { int z, x, y; int sx, sy; } vtile_t;   /* tile id, and screen position of its top-left */

void mv_init(mapview_t *v, double lat, double lon, int zoom, int tile_px, int minz, int maxz);
void mv_world_px(const mapview_t *v, double lat, double lon, double *px, double *py);
void mv_from_world_px(const mapview_t *v, double px, double py, double *lat, double *lon);
void mv_pan_px(mapview_t *v, double dx, double dy);     /* move the view by screen pixels */
int  mv_zoom(mapview_t *v, int delta);                  /* returns 1 if the zoom changed */
/* tiles covering a vw x vh viewport; x wraps around the antimeridian, y is clipped */
int  mv_visible(const mapview_t *v, int vw, int vh, vtile_t *out, int max);
/* Fill a template with {z} {x} {y}. */
void mv_tile_path(char *out, size_t cap, const char *tmpl, int z, int x, int y);

#ifdef __cplusplus
}
#endif
#endif
