#!/usr/bin/env python3
"""Generate test ZIM files (articles, redirects, map tiles) with python-libzim.

usage: make_test_zim.py OUTDIR
Writes OUTDIR/test_zstd.zim and OUTDIR/test_none.zim plus OUTDIR/expected.json
(the ground truth that the C reader is compared against).
"""
import json, os, struct, sys, zlib, random
from libzim.writer import Creator, Item, StringProvider, Hint, Compression


def png(w, h, rgb, label_seed):
    """Tiny valid RGB PNG, flat colour with a 1px border so tiles are visible."""
    rnd = random.Random(label_seed)
    rows = []
    for y in range(h):
        row = bytearray([0])
        for x in range(w):
            edge = x in (0, w - 1) or y in (0, h - 1)
            c = (0, 0, 0) if edge else rgb
            row += bytes(c)
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


class Entry(Item):
    def __init__(self, path, title, mime, content, front=True):
        super().__init__()
        self.path, self.title, self.mime, self.content, self.front = path, title, mime, content, front

    def get_path(self): return self.path
    def get_title(self): return self.title
    def get_mimetype(self): return self.mime
    def get_contentprovider(self): return StringProvider(self.content)
    def get_hints(self): return {Hint.FRONT_ARTICLE: self.front}


def build(path, compression):
    expected = {"articles": {}, "redirects": {}, "tiles": {}, "titles": []}
    with Creator(path).config_indexing(False, "por").config_compression(compression) \
            .config_clustersize(64 * 1024) as c:
        c.set_mainpath("Primeiros_Socorros")
        c.add_metadata("Title", "Guia de sobrevivência (teste)")
        c.add_metadata("Language", "por")
        c.add_metadata("Creator", "zimvita test")
        c.add_metadata("Description", "Test archive")

        names = ["Primeiros_Socorros", "Hipotermia", "Água_potável", "Fogo", "Abrigo", "Navegação"]
        names += [f"Artigo_{i:03d}" for i in range(250)]
        for n in names:
            title = n.replace("_", " ")
            body = ("<html><head><title>%s</title><style>p{}</style></head><body>"
                    "<h1>%s</h1><p>Conteúdo de %s &amp; mais.</p><ul><li>um</li><li>dois</li></ul>"
                    "<script>x=1</script></body></html>") % (title, title, title)
            if n == "Primeiros_Socorros":
                body += ('<p>See <a href="Hipotermia">Hipotermia</a>, <a href="%C3%81gua_pot%C3%A1vel">water</a>, '
                         '<a href="http://example.org/x">ext</a>, <a href="Missing_page">missing</a> and '
                         '<a href="Fogo#sec">fire</a>.</p>')
            if n == "Hipotermia":
                body += '<p>Back to <a href="../Primeiros_Socorros">first aid</a>.</p>'
            body += "<p>" + ("lorem ipsum " * 40) + "</p>"
            c.add_item(Entry(n, title, "text/html", body))
            expected["articles"][n] = {"title": title, "len": len(body.encode())}
            expected["titles"].append(title)

        # a big article that spans many clusters worth of data
        big = "<html><body><h1>Big</h1>" + "".join(
            f"<p>paragraph {i} " + "x" * 200 + "</p>" for i in range(12000)) + "</body></html>"
        c.add_item(Entry("Big_Article", "Big Article", "text/html", big))
        expected["articles"]["Big_Article"] = {"title": "Big Article", "len": len(big.encode())}
        expected["titles"].append("Big Article")

        # redirects (including a chain-free one and one to a non-ASCII target)
        for src, dst in [("Hipotermia_redir", "Hipotermia"), ("Agua", "Água_potável"), ("Home", "Primeiros_Socorros")]:
            c.add_redirection(src, src.replace("_", " "), dst, {Hint.FRONT_ARTICLE: False})
            expected["redirects"][src] = dst

        # map tiles: layer/z/x/y.png, not front articles
        for z in range(0, 4):
            for x in range(2 ** z):
                for y in range(2 ** z):
                    p = f"map_tiles/{z}/{x}/{y}.png"
                    data = png(32, 32, ((x * 60) % 256, (y * 60) % 256, (z * 80) % 256), z * 1000 + x * 10 + y)
                    c.add_item(Entry(p, "", "image/png", data, front=False))
                    expected["tiles"][p] = len(data)
    return expected


if __name__ == "__main__":
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    exp = build(os.path.join(out, "test_zstd.zim"), Compression.zstd)
    build(os.path.join(out, "test_none.zim"), Compression.none)
    exp["titles"].sort(key=lambda s: s.encode())
    json.dump(exp, open(os.path.join(out, "expected.json"), "w"), ensure_ascii=False, indent=1)
    print("ok", len(exp["articles"]), "articles", len(exp["tiles"]), "tiles")
