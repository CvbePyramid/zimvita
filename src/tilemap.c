#include "tilemap.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAX_LAT 85.05112878
#define PI 3.14159265358979323846

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static double world_size(const mapview_t *v) { return (double)v->tile_px * (double)(1 << v->zoom); }

void mv_init(mapview_t *v, double lat, double lon, int zoom, int tile_px, int minz, int maxz) {
    v->tile_px = tile_px > 0 ? tile_px : 256;
    v->min_zoom = minz; v->max_zoom = maxz;
    v->zoom = zoom < minz ? minz : zoom > maxz ? maxz : zoom;
    v->lat = clampd(lat, -MAX_LAT, MAX_LAT);
    v->lon = lon;
}

void mv_world_px(const mapview_t *v, double lat, double lon, double *px, double *py) {
    double ws = world_size(v);
    lat = clampd(lat, -MAX_LAT, MAX_LAT);
    double s = sin(lat * PI / 180.0);
    *px = (lon + 180.0) / 360.0 * ws;
    *py = (0.5 - log((1.0 + s) / (1.0 - s)) / (4.0 * PI)) * ws;
}

void mv_from_world_px(const mapview_t *v, double px, double py, double *lat, double *lon) {
    double ws = world_size(v);
    *lon = px / ws * 360.0 - 180.0;
    double n = PI - 2.0 * PI * py / ws;
    *lat = 180.0 / PI * atan(0.5 * (exp(n) - exp(-n)));
}

void mv_pan_px(mapview_t *v, double dx, double dy) {
    double px, py, ws = world_size(v);
    mv_world_px(v, v->lat, v->lon, &px, &py);
    px += dx; py = clampd(py + dy, 0.0, ws);
    mv_from_world_px(v, px, py, &v->lat, &v->lon);
    v->lat = clampd(v->lat, -MAX_LAT, MAX_LAT);
    while (v->lon > 180.0) v->lon -= 360.0;
    while (v->lon < -180.0) v->lon += 360.0;
}

int mv_zoom(mapview_t *v, int delta) {
    int z = v->zoom + delta;
    if (z < v->min_zoom) z = v->min_zoom;
    if (z > v->max_zoom) z = v->max_zoom;
    int changed = z != v->zoom;
    v->zoom = z;
    return changed;
}

int mv_visible(const mapview_t *v, int vw, int vh, vtile_t *out, int max) {
    double cx, cy;
    mv_world_px(v, v->lat, v->lon, &cx, &cy);
    double left = cx - vw / 2.0, top = cy - vh / 2.0;
    int tp = v->tile_px, n = 1 << v->zoom, cnt = 0;
    int x0 = (int)floor(left / tp), x1 = (int)floor((left + vw - 1) / tp);
    int y0 = (int)floor(top / tp),  y1 = (int)floor((top + vh - 1) / tp);
    for (int ty = y0; ty <= y1; ty++) {
        if (ty < 0 || ty >= n) continue;
        for (int tx = x0; tx <= x1; tx++) {
            if (cnt >= max) return cnt;
            int wx = ((tx % n) + n) % n;
            out[cnt].z = v->zoom; out[cnt].x = wx; out[cnt].y = ty;
            out[cnt].sx = (int)floor(tx * (double)tp - left);
            out[cnt].sy = (int)floor(ty * (double)tp - top);
            cnt++;
        }
    }
    return cnt;
}

void mv_tile_path(char *out, size_t cap, const char *tmpl, int z, int x, int y) {
    size_t o = 0;
    for (const char *c = tmpl; *c && o + 1 < cap; ) {
        if (c[0] == '{' && c[1] && c[2] == '}' && (c[1] == 'z' || c[1] == 'x' || c[1] == 'y')) {
            char t[16]; int len = snprintf(t, sizeof t, "%d", c[1] == 'z' ? z : c[1] == 'x' ? x : y);
            for (int i = 0; i < len && o + 1 < cap; i++) out[o++] = t[i];
            c += 3;
        } else out[o++] = *c++;
    }
    out[o] = 0;
}
