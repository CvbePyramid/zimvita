/* htmltext - tiny HTML -> wrapped plain text converter with link extraction.
 * Zero dependencies; meant for article HTML found in ZIM files. */
#ifndef HTMLTEXT_H
#define HTMLTEXT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { char *href; size_t start, end; int internal; } hlink_t;
typedef struct { size_t start, end; int level; } hhead_t;

typedef struct {
    char    *text;  size_t len;     /* UTF-8, NUL-terminated, '\n' = paragraph/line break */
    hlink_t *links; int nlinks;     /* sorted by start, non-overlapping */
    hhead_t *heads; int nheads;
} hdoc_t;

typedef struct { size_t start, end; int heading; } hline_t;   /* heading: 0 = body, 1..6 */
typedef struct { size_t start, end; int link; } hseg_t;       /* link: index or -1 */

int  hdoc_parse(const char *html, size_t len, hdoc_t *d);   /* 0 on success */
void hdoc_free(hdoc_t *d);

/* measure(s, n, ctx) returns pixel width of the UTF-8 string. */
typedef int (*hmeasure_fn)(const char *s, size_t n, void *ctx);
int  hdoc_layout(const hdoc_t *d, int width_px, hmeasure_fn measure, void *ctx,
                 hline_t **lines, int *nlines);
int  hline_segments(const hdoc_t *d, const hline_t *ln, hseg_t *segs, int max);
/* index of the line containing byte offset `off` */
int  hdoc_line_of(const hline_t *lines, int nlines, size_t off);

/* Resolve an href found in the article at cur_path to a ZIM path.
 * Returns 1 and fills out if it is an internal link, 0 otherwise. */
int  hdoc_resolve_href(const char *cur_path, const char *href, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
