#include "htmltext.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------- growable bits */

typedef struct { char *p; size_t len, cap; int oom; } buf_t;

static void bput(buf_t *b, char c) {
    if (b->len + 2 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        char *n = (char *)realloc(b->p, nc);
        if (!n) { b->oom = 1; return; }
        b->p = n; b->cap = nc;
    }
    b->p[b->len++] = c;
    b->p[b->len] = 0;
}
static void bputs(buf_t *b, const char *s) { while (*s) bput(b, *s++); }

static void put_utf8(buf_t *b, uint32_t cp) {
    if (cp < 0x80) bput(b, (char)cp);
    else if (cp < 0x800) { bput(b, (char)(0xC0 | (cp >> 6))); bput(b, (char)(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) { bput(b, (char)(0xE0 | (cp >> 12))); bput(b, (char)(0x80 | ((cp >> 6) & 0x3F))); bput(b, (char)(0x80 | (cp & 0x3F))); }
    else { bput(b, (char)(0xF0 | (cp >> 18))); bput(b, (char)(0x80 | ((cp >> 12) & 0x3F))); bput(b, (char)(0x80 | ((cp >> 6) & 0x3F))); bput(b, (char)(0x80 | (cp & 0x3F))); }
}

/* ----------------------------------------------------------------- state */

typedef struct {
    buf_t out;
    int pending_space, in_pre, cell_idx;
    int cur_link, cur_head;
    hlink_t *links; int nlinks, caplinks;
    hhead_t *heads; int nheads, capheads;
    char hide_name[16]; int hide_depth;
} P;

static void flush_space(P *p) {
    if (p->pending_space && p->out.len && p->out.p[p->out.len - 1] != '\n' && p->out.p[p->out.len - 1] != ' ')
        bput(&p->out, ' ');
    p->pending_space = 0;
}

static void ensure_nl(P *p, int n) {
    if (!p->out.len) return;
    while (p->out.len && p->out.p[p->out.len - 1] == ' ') p->out.p[--p->out.len] = 0;
    int have = 0;
    for (size_t i = p->out.len; i > 0 && p->out.p[i - 1] == '\n' && have < n; i--) have++;
    while (have++ < n) bput(&p->out, '\n');
    p->pending_space = 0;
}

static void emit_char(P *p, char c) {
    if (p->in_pre) { if (c != '\r') bput(&p->out, c); return; }
    if (c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f') { p->pending_space = 1; return; }
    flush_space(p);
    bput(&p->out, c);
}

static const struct { const char *n; uint32_t cp; } ENT[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '},
    {"ndash", 0x2013}, {"mdash", 0x2014}, {"hellip", 0x2026}, {"copy", 0xA9}, {"laquo", 0xAB},
    {"raquo", 0xBB}, {"middot", 0xB7}, {"deg", 0xB0}, {"times", 0xD7}, {"minus", 0x2212},
    {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bull", 0x2022},
    {"shy", 0}, {"thinsp", ' '}, {"ensp", ' '}, {"emsp", ' '}, {"plusmn", 0xB1}, {"frac12", 0xBD},
    {"eacute", 0xE9}, {"egrave", 0xE8}, {"aacute", 0xE1}, {"agrave", 0xE0}, {"iacute", 0xED},
    {"oacute", 0xF3}, {"uacute", 0xFA}, {"ntilde", 0xF1}, {"ccedil", 0xE7}, {"atilde", 0xE3},
    {"otilde", 0xF5}, {"acirc", 0xE2}, {"ecirc", 0xEA}, {"ocirc", 0xF4}, {"uuml", 0xFC}, {"ouml", 0xF6}, {"auml", 0xE4},
};

/* Decode an entity at s (pointing at '&'); returns chars consumed (0 = not an entity). */
static size_t entity(const char *s, const char *end, uint32_t *cp) {
    size_t max = (size_t)(end - s) < 12 ? (size_t)(end - s) : 12;
    size_t semi = 0;
    for (size_t i = 1; i < max; i++) if (s[i] == ';') { semi = i; break; }
    if (!semi || semi < 2) return 0;
    if (s[1] == '#') {
        unsigned long v; char *e;
        char tmp[12]; memcpy(tmp, s + 2, semi - 2); tmp[semi - 2] = 0;
        v = (tmp[0] == 'x' || tmp[0] == 'X') ? strtoul(tmp + 1, &e, 16) : strtoul(tmp, &e, 10);
        if (*e || v == 0 || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return 0;
        *cp = (uint32_t)v;
        return semi + 1;
    }
    for (size_t k = 0; k < sizeof ENT / sizeof ENT[0]; k++)
        if (strlen(ENT[k].n) == semi - 1 && !strncmp(ENT[k].n, s + 1, semi - 1)) { *cp = ENT[k].cp; return semi + 1; }
    return 0;
}

static int ieq_prefix(const char *s, const char *end, const char *lit) {
    size_t n = strlen(lit);
    if ((size_t)(end - s) < n) return 0;
    for (size_t i = 0; i < n; i++) if (tolower((unsigned char)s[i]) != lit[i]) return 0;
    return 1;
}

static int is_void(const char *n) {
    static const char *v[] = {"br", "hr", "img", "meta", "link", "input", "wbr", "col", "area", "base", "source", "track", NULL};
    for (int i = 0; v[i]; i++) if (!strcmp(n, v[i])) return 1;
    return 0;
}
static int is_skip(const char *n) {
    static const char *v[] = {"script", "style", "head", "svg", "math", "noscript", "template", "select", "button", NULL};
    for (int i = 0; v[i]; i++) if (!strcmp(n, v[i])) return 1;
    return 0;
}
static int has_scheme(const char *h) {
    if (!isalpha((unsigned char)h[0])) return 0;
    for (const char *c = h; *c; c++) {
        if (*c == ':') return 1;
        if (!isalnum((unsigned char)*c) && *c != '+' && *c != '-' && *c != '.') return 0;
    }
    return 0;
}

static void add_link_start(P *p, char *href) {
    if (p->nlinks == p->caplinks) {
        int nc = p->caplinks ? p->caplinks * 2 : 64;
        hlink_t *n = (hlink_t *)realloc(p->links, (size_t)nc * sizeof *n);
        if (!n) { free(href); return; }
        p->links = n; p->caplinks = nc;
    }
    hlink_t *l = &p->links[p->nlinks];
    l->href = href; l->start = p->out.len; l->end = p->out.len;
    l->internal = href[0] && href[0] != '#' && !has_scheme(href);
    p->cur_link = p->nlinks++;
}

static void add_head_start(P *p, int level) {
    if (p->nheads == p->capheads) {
        int nc = p->capheads ? p->capheads * 2 : 16;
        hhead_t *n = (hhead_t *)realloc(p->heads, (size_t)nc * sizeof *n);
        if (!n) return;
        p->heads = n; p->capheads = nc;
    }
    p->heads[p->nheads].start = p->out.len; p->heads[p->nheads].end = p->out.len;
    p->heads[p->nheads].level = level;
    p->cur_head = p->nheads++;
}

/* ----------------------------------------------------------------- parse */

int hdoc_parse(const char *html, size_t len, hdoc_t *d) {
    P p; memset(&p, 0, sizeof p);
    p.cur_link = p.cur_head = -1;
    const char *s = html, *end = html + len;

    while (s < end) {
        if (*s != '<') {
            if (p.hide_depth) { s++; continue; }
            if (*s == '&') {
                uint32_t cp; size_t k = entity(s, end, &cp);
                if (k) {
                    if (cp == ' ') emit_char(&p, ' ');
                    else if (cp) { flush_space(&p); put_utf8(&p.out, cp); }
                    s += k; continue;
                }
            }
            emit_char(&p, *s++);
            continue;
        }
        /* tag, comment, doctype */
        if (ieq_prefix(s, end, "<!--")) {
            const char *e = s + 4;
            while (e + 2 < end && !(e[0] == '-' && e[1] == '-' && e[2] == '>')) e++;
            s = (e + 2 < end) ? e + 3 : end; continue;
        }
        if (s + 1 < end && (s[1] == '!' || s[1] == '?')) {
            while (s < end && *s != '>') s++;
            if (s < end) s++;
            continue;
        }
        const char *t = s + 1;
        int closing = 0;
        if (t < end && *t == '/') { closing = 1; t++; }
        char name[16]; int nl = 0;
        while (t < end && (isalnum((unsigned char)*t) || *t == '-' || *t == ':') && nl < 15) name[nl++] = (char)tolower((unsigned char)*t++);
        name[nl] = 0;
        if (!nl) { /* a stray '<' */ if (!p.hide_depth) emit_char(&p, '<'); s++; continue; }

        char *href = NULL; int hidden = 0; char alt[160]; alt[0] = 0; int selfclose = 0;
        while (t < end && *t != '>') {
            while (t < end && (isspace((unsigned char)*t) || *t == '/')) { if (*t == '/') selfclose = 1; t++; }
            if (t >= end || *t == '>') break;
            selfclose = 0;
            char an[16]; int al = 0;
            while (t < end && !isspace((unsigned char)*t) && *t != '=' && *t != '>' && *t != '/') { if (al < 15) an[al++] = (char)tolower((unsigned char)*t); t++; }
            an[al] = 0;
            const char *vs = NULL, *ve = NULL;
            while (t < end && isspace((unsigned char)*t)) t++;
            if (t < end && *t == '=') {
                t++;
                while (t < end && isspace((unsigned char)*t)) t++;
                if (t < end && (*t == '"' || *t == '\'')) {
                    char q = *t++; vs = t;
                    while (t < end && *t != q) t++;
                    ve = t; if (t < end) t++;
                } else {
                    vs = t;
                    while (t < end && !isspace((unsigned char)*t) && *t != '>') t++;
                    ve = t;
                }
            }
            if (!vs) continue;
            if (!strcmp(an, "href") && !href && !closing) {
                href = (char *)malloc((size_t)(ve - vs) + 1);
                if (href) { memcpy(href, vs, (size_t)(ve - vs)); href[ve - vs] = 0; }
            } else if (!strcmp(an, "style")) {
                char tmp[200]; size_t k = 0;
                for (const char *c = vs; c < ve && k < sizeof tmp - 1; c++) if (!isspace((unsigned char)*c)) tmp[k++] = (char)tolower((unsigned char)*c);
                tmp[k] = 0;
                if (strstr(tmp, "display:none")) hidden = 1;
            } else if (!strcmp(an, "hidden")) {
                hidden = 1;
            } else if (!strcmp(an, "alt")) {
                size_t k = (size_t)(ve - vs); if (k >= sizeof alt) k = sizeof alt - 1;
                memcpy(alt, vs, k); alt[k] = 0;
            }
        }
        if (t < end) t++; /* '>' */
        s = t;

        /* inside a display:none subtree: only track nesting */
        if (p.hide_depth) {
            if (!strcmp(name, p.hide_name) && !is_void(name)) p.hide_depth += closing ? -1 : (selfclose ? 0 : 1);
            free(href);
            continue;
        }
        if (!closing && hidden && !is_void(name) && !selfclose) {
            strcpy(p.hide_name, name); p.hide_depth = 1; free(href); continue;
        }
        if (!closing && is_skip(name) && !selfclose) {
            /* skip to the matching close tag */
            size_t nlen = strlen(name);
            const char *e = s;
            while (e < end) {
                if (e[0] == '<' && e + 1 < end && e[1] == '/' && ieq_prefix(e + 2, end, name) &&
                    (e + 2 + nlen >= end || !isalnum((unsigned char)e[2 + nlen]))) break;
                e++;
            }
            while (e < end && *e != '>') e++;
            s = (e < end) ? e + 1 : end;
            free(href);
            continue;
        }

        /* structural effects */
        if (nl == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') {
            if (!closing) { ensure_nl(&p, 2); flush_space(&p); add_head_start(&p, name[1] - '0'); }
            else { if (p.cur_head >= 0) { p.heads[p.cur_head].end = p.out.len; p.cur_head = -1; } ensure_nl(&p, 2); }
        } else if (!strcmp(name, "p") || !strcmp(name, "table") || !strcmp(name, "blockquote") || !strcmp(name, "figure")) {
            ensure_nl(&p, 2);
            if (!strcmp(name, "table")) p.cell_idx = 0;
        } else if (!strcmp(name, "br")) {
            while (p.out.len && p.out.p[p.out.len - 1] == ' ') p.out.p[--p.out.len] = 0;
            if (p.out.len) bput(&p.out, '\n');
            p.pending_space = 0;
        } else if (!strcmp(name, "hr")) {
            ensure_nl(&p, 1); bputs(&p.out, "--------------------"); ensure_nl(&p, 1);
        } else if (!strcmp(name, "li")) {
            ensure_nl(&p, 1);
            if (!closing) { bputs(&p.out, "\xE2\x80\xA2 "); p.pending_space = 0; }
        } else if (!strcmp(name, "tr")) {
            ensure_nl(&p, 1); p.cell_idx = 0;
        } else if (!strcmp(name, "td") || !strcmp(name, "th")) {
            if (!closing) { if (p.cell_idx++ > 0) { while (p.out.len && p.out.p[p.out.len - 1] == ' ') p.out.p[--p.out.len] = 0; bputs(&p.out, "  |  "); p.pending_space = 0; } }
        } else if (!strcmp(name, "pre")) {
            ensure_nl(&p, 1); p.in_pre += closing ? -1 : 1; if (p.in_pre < 0) p.in_pre = 0;
        } else if (!strcmp(name, "div") || !strcmp(name, "ul") || !strcmp(name, "ol") || !strcmp(name, "dl") ||
                   !strcmp(name, "dd") || !strcmp(name, "dt") || !strcmp(name, "section") || !strcmp(name, "article") ||
                   !strcmp(name, "header") || !strcmp(name, "footer") || !strcmp(name, "figcaption") ||
                   !strcmp(name, "caption") || !strcmp(name, "details") || !strcmp(name, "summary") || !strcmp(name, "center")) {
            ensure_nl(&p, 1);
        } else if (!strcmp(name, "img")) {
            if (alt[0]) { flush_space(&p); bput(&p.out, '['); for (char *c = alt; *c; c++) emit_char(&p, *c); bput(&p.out, ']'); }
        } else if (!strcmp(name, "a")) {
            if (!closing) {
                if (p.cur_link >= 0) p.links[p.cur_link].end = p.out.len; /* unclosed previous anchor */
                if (href) { flush_space(&p); add_link_start(&p, href); href = NULL; } else p.cur_link = -1;
            } else if (p.cur_link >= 0) {
                p.links[p.cur_link].end = p.out.len; p.cur_link = -1;
            }
        }
        free(href);
    }
    if (p.cur_link >= 0) p.links[p.cur_link].end = p.out.len;
    if (p.cur_head >= 0) p.heads[p.cur_head].end = p.out.len;
    ensure_nl(&p, 0);
    while (p.out.len && (p.out.p[p.out.len - 1] == '\n' || p.out.p[p.out.len - 1] == ' ')) p.out.p[--p.out.len] = 0;

    if (p.out.oom) { free(p.out.p); for (int i = 0; i < p.nlinks; i++) free(p.links[i].href); free(p.links); free(p.heads); return -1; }
    if (!p.out.p) { p.out.p = (char *)calloc(1, 1); if (!p.out.p) return -1; }

    /* drop empty links, clamp spans to final text length */
    int w = 0;
    for (int i = 0; i < p.nlinks; i++) {
        if (p.links[i].end > p.out.len) p.links[i].end = p.out.len;
        if (p.links[i].start >= p.links[i].end) { free(p.links[i].href); continue; }
        p.links[w++] = p.links[i];
    }
    d->text = p.out.p; d->len = p.out.len;
    d->links = p.links; d->nlinks = w;
    d->heads = p.heads; d->nheads = p.nheads;
    return 0;
}

void hdoc_free(hdoc_t *d) {
    if (!d) return;
    for (int i = 0; i < d->nlinks; i++) free(d->links[i].href);
    free(d->links); free(d->heads); free(d->text);
    memset(d, 0, sizeof *d);
}

/* ---------------------------------------------------------------- layout */

static size_t utf8_len(unsigned char c) { return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }

int hdoc_layout(const hdoc_t *d, int width, hmeasure_fn measure, void *ctx, hline_t **out, int *nout) {
    int cap = 256, n = 0;
    hline_t *ln = (hline_t *)malloc((size_t)cap * sizeof *ln);
    if (!ln) return -1;
    int hi = 0, spacew = measure(" ", 1, ctx);
    size_t pos = 0;

#define PUSH(S, E) do { \
        if (n == cap) { cap *= 2; hline_t *t_ = (hline_t *)realloc(ln, (size_t)cap * sizeof *ln); if (!t_) { free(ln); return -1; } ln = t_; } \
        while (hi < d->nheads && d->heads[hi].end <= (S) && d->heads[hi].end != d->heads[hi].start) hi++; \
        ln[n].start = (S); ln[n].end = (E); \
        ln[n].heading = (hi < d->nheads && d->heads[hi].start <= (S) && (S) < d->heads[hi].end) ? d->heads[hi].level : 0; \
        n++; } while (0)

    while (pos <= d->len) {
        const char *base = d->text;
        size_t pe = pos;
        while (pe < d->len && base[pe] != '\n') pe++;
        if (pe == pos) { PUSH(pos, pos); }
        else {
            size_t ls = pos, wp = pos; int w = 0;
            while (wp < pe) {
                size_t we = wp;
                while (we < pe && base[we] != ' ') we++;
                int ww = measure(base + wp, we - wp, ctx);
                if (w > 0 && w + spacew + ww > width) { PUSH(ls, wp > ls && base[wp - 1] == ' ' ? wp - 1 : wp); ls = wp; w = 0; }
                if (ww > width) { /* break an over-long word on character boundaries */
                    size_t cs = wp; int cw = 0;
                    while (cs < we) {
                        size_t cl = utf8_len((unsigned char)base[cs]); if (cs + cl > we) cl = we - cs;
                        int chw = measure(base + cs, cl, ctx);
                        if (cw + chw > width && cs > ls) { PUSH(ls, cs); ls = cs; cw = 0; }
                        cw += chw; cs += cl;
                    }
                    w = cw;
                } else w = (w > 0 ? w + spacew : 0) + ww;
                wp = we + 1;
            }
            PUSH(ls, pe);
        }
        pos = pe + 1;
        if (pe >= d->len) break;
    }
#undef PUSH
    *out = ln; *nout = n;
    return 0;
}

int hline_segments(const hdoc_t *d, const hline_t *ln, hseg_t *segs, int max) {
    int lo = 0, hi = d->nlinks;
    while (lo < hi) { int m = (lo + hi) / 2; if (d->links[m].end <= ln->start) lo = m + 1; else hi = m; }
    size_t cur = ln->start; int n = 0;
    for (int i = lo; i < d->nlinks && d->links[i].start < ln->end && n + 2 <= max; i++) {
        size_t ls = d->links[i].start > ln->start ? d->links[i].start : ln->start;
        size_t le = d->links[i].end < ln->end ? d->links[i].end : ln->end;
        if (ls > cur) { segs[n].start = cur; segs[n].end = ls; segs[n].link = -1; n++; }
        if (le > ls) { segs[n].start = ls; segs[n].end = le; segs[n].link = i; n++; }
        cur = le > cur ? le : cur;
    }
    if (cur < ln->end && n < max) { segs[n].start = cur; segs[n].end = ln->end; segs[n].link = -1; n++; }
    return n;
}

int hdoc_line_of(const hline_t *lines, int n, size_t off) {
    int lo = 0, hi = n;
    while (lo < hi) { int m = (lo + hi) / 2; if (lines[m].end < off || (lines[m].end == off && m + 1 < n && lines[m + 1].start <= off)) lo = m + 1; else hi = m; }
    return lo < n ? lo : n - 1;
}

/* ------------------------------------------------------------ href paths */

static int hexv(int c) { return isdigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1; }

int hdoc_resolve_href(const char *cur, const char *href, char *out, size_t cap) {
    if (!href || !href[0] || href[0] == '#' || has_scheme(href) || cap < 2) return 0;
    char tmp[1024]; size_t n = 0;
    /* strip ?query and #fragment, percent-decode */
    for (const char *c = href; *c && *c != '#' && *c != '?' && n < sizeof tmp - 1; c++) {
        if (*c == '%' && hexv((unsigned char)c[1]) >= 0 && hexv((unsigned char)c[2]) >= 0) {
            tmp[n++] = (char)(hexv((unsigned char)c[1]) * 16 + hexv((unsigned char)c[2])); c += 2;
        } else tmp[n++] = *c;
    }
    tmp[n] = 0;
    if (!n) return 0;
    char full[2048]; full[0] = 0;
    if (tmp[0] == '/') snprintf(full, sizeof full, "%s", tmp + 1);
    else {
        const char *slash = strrchr(cur ? cur : "", '/');
        size_t dl = slash ? (size_t)(slash - cur) + 1 : 0;
        if (dl >= sizeof full / 2) dl = 0;
        if (dl) memcpy(full, cur, dl);
        snprintf(full + dl, sizeof full - dl, "%s", tmp);
    }
    /* normalise . and .. */
    char res[2048]; size_t rl = 0; const char *seg = full;
    while (*seg) {
        const char *e = strchr(seg, '/'); size_t sl = e ? (size_t)(e - seg) : strlen(seg);
        if (sl == 0 || (sl == 1 && seg[0] == '.')) { /* skip */ }
        else if (sl == 2 && seg[0] == '.' && seg[1] == '.') { while (rl && res[rl - 1] != '/') rl--; if (rl) rl--; while (rl && res[rl - 1] != '/') rl--; }
        else { if (rl + sl + 2 >= sizeof res) return 0; memcpy(res + rl, seg, sl); rl += sl; res[rl++] = '/'; }
        seg += sl; if (*seg == '/') seg++;
    }
    if (rl && res[rl - 1] == '/') rl--;
    res[rl] = 0;
    if (!rl || rl + 1 > cap) return 0;
    memcpy(out, res, rl + 1);
    return 1;
}
