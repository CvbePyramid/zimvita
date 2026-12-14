/* zimtool - host-side CLI around zimcore, used for testing.
 *   zimtool FILE info
 *   zimtool FILE get PATH [OUTFILE]      (OUTFILE "-" or omitted = stdout)
 *   zimtool FILE title PREFIX [N]
 *   zimtool FILE ls [START [N]]
 *   zimtool FILE meta NAME
 *   zimtool FILE main
 */
#include "../src/zimcore.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static zim_t *g_z;
static void cleanup(void) { zim_close(g_z); g_z = NULL; }

static int fail(const char *what, int rc) {
    fprintf(stderr, "%s: %s\n", what, zim_strerror(rc));
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s FILE info|get|title|ls|meta|main ...\n", argv[0]); return 2; }
    int rc;
    zim_t *z = zim_open(argv[1], getenv("ZIM_SLOTS") ? atoi(getenv("ZIM_SLOTS")) : 4, 64u << 20, &rc);
    if (!z) return fail("open", rc);
    g_z = z;
    atexit(cleanup);
    const char *cmd = argv[2];

    if (!strcmp(cmd, "info")) {
        uint32_t tc = 0;
        int trc = zim_title_count(z, &tc);
        printf("version=%d.%d new_ns=%d entries=%u clusters=%u titles=%u%s\n",
               zim_version_major(z), zim_version_minor(z), zim_has_new_namespaces(z),
               zim_entry_count(z), zim_cluster_count(z), tc, trc ? " (no title index)" : "");
    } else if (!strcmp(cmd, "get") && argc >= 4) {
        zim_entry_t e;
        if ((rc = zim_find_path(z, argv[3], &e)) != 0) return fail("find", rc);
        uint8_t *d; size_t l;
        if ((rc = zim_read(z, &e, &d, &l)) != 0) return fail("read", rc);
        FILE *o = (argc >= 5 && strcmp(argv[4], "-")) ? fopen(argv[4], "wb") : stdout;
        if (!o) { free(d); return fail("open out", ZIM_ERR_IO); }
        fwrite(d, 1, l, o);
        if (o != stdout) fclose(o);
        free(d);
    } else if (!strcmp(cmd, "title") && argc >= 4) {
        int max = argc >= 5 ? atoi(argv[4]) : 20;
        zim_entry_t *out = (zim_entry_t *)malloc(sizeof(zim_entry_t) * (size_t)max);
        int n = zim_title_prefix(z, argv[3], out, max);
        if (n < 0) { free(out); return fail("title", n); }
        for (int i = 0; i < n; i++) printf("%s\t%s\n", out[i].title, out[i].path);
        free(out);
    } else if (!strcmp(cmd, "ls")) {
        uint32_t s = argc >= 4 ? (uint32_t)atoi(argv[3]) : 0;
        uint32_t n = argc >= 5 ? (uint32_t)atoi(argv[4]) : 20;
        for (uint32_t i = s; i < s + n && i < zim_entry_count(z); i++) {
            zim_entry_t e;
            if ((rc = zim_entry_at(z, i, &e)) != 0) return fail("entry", rc);
            if (e.is_redirect) printf("%u\t%c\t%s\t-> %u\n", i, e.ns, e.path, e.redirect_index);
            else printf("%u\t%c\t%s\t%s\tc%u/b%u\n", i, e.ns, e.path, zim_mime_str(z, &e), e.cluster, e.blob);
        }
    } else if (!strcmp(cmd, "meta") && argc >= 4) {
        char buf[4096];
        if ((rc = zim_metadata(z, argv[3], buf, sizeof buf)) != 0) return fail("meta", rc);
        puts(buf);
    } else if (!strcmp(cmd, "dump")) {
        /* idx ns path title -> redirect_index | mime len fnv1a64 (of resolved-free content) */
        for (uint32_t i = 0; i < zim_entry_count(z); i++) {
            zim_entry_t e;
            if ((rc = zim_entry_at(z, i, &e)) != 0) return fail("entry", rc);
            if (e.is_redirect) { printf("%u\t%c\t%s\t%s\tR\t%u\n", i, e.ns, e.path, e.title, e.redirect_index); continue; }
            uint8_t *d; size_t l;
            if ((rc = zim_read(z, &e, &d, &l)) != 0) return fail(e.path, rc);
            uint64_t h = 1469598103934665603ull;
            for (size_t k = 0; k < l; k++) { h ^= d[k]; h *= 1099511628211ull; }
            printf("%u\t%c\t%s\t%s\tC\t%s\t%zu\t%llu\n", i, e.ns, e.path, e.title, zim_mime_str(z, &e), l, (unsigned long long)h);
            free(d);
        }
    } else if (!strcmp(cmd, "main")) {
        zim_entry_t e;
        if ((rc = zim_main_entry(z, &e)) != 0) return fail("main", rc);
        printf("%s\t%s\n", e.path, e.title);
    } else {
        fprintf(stderr, "bad command\n");
        return 2;
    }
    return 0; /* cleanup() closes the archive */
}
