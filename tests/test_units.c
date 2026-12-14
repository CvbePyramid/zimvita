/* Unit tests for htmltext and tilemap (no ZIM needed). */
#include "../src/htmltext.h"
#include "../src/tilemap.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_STR(a, b) do { checks++; if (strcmp((a), (b))) { fails++; printf("FAIL %s:%d: got \"%s\" want \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static int m8(const char *s, size_t n, void *c) { (void)c; int w = 0; for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) w += 8; return w; }

static char *line_str(const hdoc_t *d, const hline_t *l) { char *s = (char *)malloc(l->end - l->start + 1); memcpy(s, d->text + l->start, l->end - l->start); s[l->end - l->start] = 0; return s; }

static void parse(hdoc_t *d, const char *h) { CHECK(hdoc_parse(h, strlen(h), d) == 0); }

int main(void) {
    hdoc_t d;

    parse(&d, "<html><head><title>X</title><style>p{}</style></head><body><h1>Title</h1>"
              "<p>Hello &amp; <a href=\"Foo\">world</a>!</p><ul><li>one</li><li>two</li></ul><script>x=1</script></body></html>");
    CHECK_STR(d.text, "Title\n\nHello & world!\n\n\xE2\x80\xA2 one\n\xE2\x80\xA2 two");
    CHECK(d.nlinks == 1 && !strcmp(d.links[0].href, "Foo") && d.links[0].internal);
    CHECK(!strncmp(d.text + d.links[0].start, "world", d.links[0].end - d.links[0].start) && d.links[0].end - d.links[0].start == 5);
    CHECK(d.nheads == 1 && d.heads[0].level == 1 && d.heads[0].start == 0 && d.heads[0].end == 5);
    hdoc_free(&d);

    parse(&d, "<div>  a \n\n  b\t&#65;&#x42;&nbsp;c &eacute;&unknown; &lt;&copy;</div><div style=\"display: none\">HIDDEN<div>inner</div>still</div><div>after</div>");
    CHECK_STR(d.text, "a b AB c \xC3\xA9&unknown; <\xC2\xA9\nafter");
    hdoc_free(&d);

    parse(&d, "<table><tr><th>H1</th><th>H2</th></tr><tr><td>a</td><td>b</td></tr></table><pre>x  y\n  z</pre>line1<br>line2<hr>end");
    CHECK_STR(d.text, "H1  |  H2\na  |  b\n\nx  y\n  z\nline1\nline2\n--------------------\nend");
    hdoc_free(&d);

    parse(&d, "<p>see <a href=\"http://x.org/\">ext</a>, <a href=\"#top\">top</a> and <a href=\"../B%C3%A1\">in</a><a href=\"Empty\"></a> <img alt=\"pic\" src=x> <img src=y></p>");
    CHECK_STR(d.text, "see ext, top and in [pic]");
    CHECK(d.nlinks == 3 && !d.links[0].internal && !d.links[1].internal && d.links[2].internal);
    hdoc_free(&d);

    parse(&d, "<p>unterminated <b>bold <a href=x>link");
    CHECK_STR(d.text, "unterminated bold link");
    CHECK(d.nlinks == 1 && d.links[0].end == d.len);
    hdoc_free(&d);

    parse(&d, "<!-- c --><!DOCTYPE html><p>a < b</p><script>var s='</p>';</script><p>ok</p>");
    CHECK_STR(d.text, "a < b\n\nok");
    hdoc_free(&d);

    parse(&d, "");
    CHECK(d.len == 0 && d.text && d.text[0] == 0);
    hdoc_free(&d);

    /* href resolution */
    char o[256];
    CHECK(hdoc_resolve_href("Foo/Bar", "Baz", o, sizeof o) && !strcmp(o, "Foo/Baz"));
    CHECK(hdoc_resolve_href("A", "../B", o, sizeof o) && !strcmp(o, "B"));
    CHECK(hdoc_resolve_href("x/y/z", "../../w#frag", o, sizeof o) && !strcmp(o, "w"));
    CHECK(hdoc_resolve_href("x", "%C3%A1gua?q=1", o, sizeof o) && !strcmp(o, "\xC3\xA1gua"));
    CHECK(hdoc_resolve_href("x", "/abs/path", o, sizeof o) && !strcmp(o, "abs/path"));
    CHECK(hdoc_resolve_href("x", "a/./b//c", o, sizeof o) && !strcmp(o, "a/b/c"));
    CHECK(!hdoc_resolve_href("x", "http://a", o, sizeof o));
    CHECK(!hdoc_resolve_href("x", "mailto:a@b", o, sizeof o));
    CHECK(!hdoc_resolve_href("x", "#sec", o, sizeof o));
    CHECK(!hdoc_resolve_href("x", "", o, sizeof o));
    CHECK(!hdoc_resolve_href("x", "..", o, sizeof o));

    /* layout: wrapping, long words, headings, link segments */
    parse(&d, "<h2>aaaa bbbb cccc</h2><p>zzzz <a href=L>yyyy xxxx</a> wwww</p><p>abcdefghijklmnopqrstuvwxyz</p>");
    hline_t *ln; int nl;
    CHECK(hdoc_layout(&d, 80, m8, NULL, &ln, &nl) == 0);
    char *s;
    int i = 0;
    s = line_str(&d, &ln[i]); CHECK_STR(s, "aaaa bbbb"); CHECK(ln[i].heading == 2); free(s); i++;
    s = line_str(&d, &ln[i]); CHECK_STR(s, "cccc"); CHECK(ln[i].heading == 2); free(s); i++;
    s = line_str(&d, &ln[i]); CHECK_STR(s, ""); CHECK(ln[i].heading == 0); free(s); i++;
    s = line_str(&d, &ln[i]); CHECK_STR(s, "zzzz yyyy"); free(s);
    hseg_t seg[8]; int ns = hline_segments(&d, &ln[i], seg, 8);
    CHECK(ns == 2 && seg[0].link == -1 && seg[1].link == 0 && seg[1].end == ln[i].end); i++;
    s = line_str(&d, &ln[i]); CHECK_STR(s, "xxxx wwww"); free(s);
    ns = hline_segments(&d, &ln[i], seg, 8);
    CHECK(ns == 2 && seg[0].link == 0 && seg[1].link == -1); i++;
    i++; /* blank */
    s = line_str(&d, &ln[i]); CHECK_STR(s, "abcdefghij"); free(s); i++;
    s = line_str(&d, &ln[i]); CHECK_STR(s, "klmnopqrst"); free(s); i++;
    s = line_str(&d, &ln[i]); CHECK_STR(s, "uvwxyz"); free(s); i++;
    CHECK(i == nl);
    CHECK(hdoc_line_of(ln, nl, d.links[0].start) == 3);
    CHECK(hdoc_line_of(ln, nl, 0) == 0);
    free(ln); hdoc_free(&d);

    /* tilemap */
    mapview_t v; double px, py, lat, lon;
    mv_init(&v, 0, 0, 1, 256, 0, 5);
    mv_world_px(&v, 0, 0, &px, &py); CHECK(fabs(px - 256) < 1e-6 && fabs(py - 256) < 1e-6);
    mv_world_px(&v, 0, -180, &px, &py); CHECK(fabs(px) < 1e-6);
    mv_world_px(&v, 85.05112878, 0, &px, &py); CHECK(fabs(py) < 1e-3);
    mv_world_px(&v, 51.5074, -0.1278, &px, &py); mv_from_world_px(&v, px, py, &lat, &lon);
    CHECK(fabs(lat - 51.5074) < 1e-6 && fabs(lon + 0.1278) < 1e-6);
    mv_init(&v, 0, 0, 3, 256, 0, 5);
    mv_world_px(&v, 51.5074, -0.1278, &px, &py);   /* London tile at z=3 is (3,2) */
    CHECK((int)(px / 256) == 3 && (int)(py / 256) == 2);

    mv_init(&v, 0, 0, 1, 256, 0, 5);
    vtile_t t[64]; int nt = mv_visible(&v, 512, 512, t, 64);
    CHECK(nt == 4 && t[0].x == 0 && t[0].y == 0 && t[0].sx == 0 && t[0].sy == 0 && t[3].x == 1 && t[3].y == 1 && t[3].sx == 256 && t[3].sy == 256);
    mv_init(&v, 0, 0, 0, 256, 0, 5);
    nt = mv_visible(&v, 960, 544, t, 64);   /* world is 256px: x repeats, y is clipped */
    CHECK(nt >= 4 && nt <= 5);
    for (int k = 0; k < nt; k++) CHECK(t[k].x == 0 && t[k].y == 0);
    mv_init(&v, 0, 179.9, 2, 256, 0, 5);
    mv_pan_px(&v, 100, 0); CHECK(v.lon < 0 && v.lon > -180);
    mv_init(&v, 80, 0, 2, 256, 0, 5);
    mv_pan_px(&v, 0, -100000); CHECK(v.lat <= 85.06 && v.lat > 84);
    CHECK(mv_zoom(&v, 1) == 1 && v.zoom == 3);
    CHECK(mv_zoom(&v, 10) == 1 && v.zoom == 5 && mv_zoom(&v, 1) == 0);
    CHECK(mv_zoom(&v, -10) == 1 && v.zoom == 0);
    char path[64]; mv_tile_path(path, sizeof path, "map_tiles/{z}/{x}/{y}.png", 7, 12, 99);
    CHECK_STR(path, "map_tiles/7/12/99.png");
    mv_tile_path(path, 8, "abcdefghij{z}", 1, 2, 3); CHECK(strlen(path) == 7);

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
