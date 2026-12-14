#!/usr/bin/env python3
"""Compare zimtool output against libzim (python-libzim) for every entry."""
import json, os, subprocess, sys
from libzim.reader import Archive

tool, zim, expected = sys.argv[1], sys.argv[2], sys.argv[3]
slots = os.environ.get("ZIM_SLOTS", "4")
OLD = os.environ.get("OLD") == "1"
a = Archive(zim)
exp = json.load(open(expected))

def fnv(b):
    h = 1469598103934665603
    for x in b:
        h ^= x
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h

out = subprocess.run([tool, zim, "dump"], capture_output=True, check=True, env={**os.environ, "ZIM_SLOTS": slots}).stdout.decode()
rows = [l.split("\t") for l in out.splitlines()]
bad = 0; content = redirects = 0
by_idx = {int(r[0]): r for r in rows}
for r in rows:
    idx, ns, path, title, kind = int(r[0]), r[1], r[2], r[3], r[4]
    if ns not in ("AI-" if OLD else "C"):
        continue  # user content only (libzim hides other namespaces)
    e = a.get_entry_by_path(path)
    if e.title != title and not (e.title == "" and title == path):
        print("TITLE MISMATCH", path, repr(e.title), repr(title)); bad += 1
    if kind == "R":
        assert e.is_redirect, path
        tgt = by_idx[int(r[5])][2]
        if e.get_redirect_entry().path.split('/',1)[-1] != tgt and e.get_redirect_entry().path != tgt:
            print("REDIRECT MISMATCH", path); bad += 1
        redirects += 1
    else:
        item = e.get_item()
        data = bytes(item.content)
        if item.mimetype != r[5] or len(data) != int(r[6]) or fnv(data) != int(r[7]):
            print("CONTENT MISMATCH", path, item.mimetype, r[5], len(data), r[6]); bad += 1
        content += 1
print(f"checked {content} content entries, {redirects} redirects; user-content total {a.entry_count}")
if not OLD and content + redirects != a.entry_count: print("COUNT MISMATCH"); bad += 1

# title index order & prefix search
res = subprocess.run([tool, zim, "title", "", "100000"], capture_output=True, check=True).stdout.decode().splitlines()
titles = [l.split("\t")[0] for l in res]
if OLD:
    exp = dict(exp, titles=sorted([r[3] for r in rows if r[1] == "A"], key=lambda t: t.encode()))
if titles != exp["titles"]:
    print("TITLE ORDER MISMATCH", len(titles), len(exp["titles"]));
    for i, (x, y) in enumerate(zip(titles, exp["titles"])):
        if x != y: print(i, x, y); break
    bad += 1
for pref in ["Art", "Artigo 00", "Á", "Zzz", "Primeiros", "Big"]:
    got = subprocess.run([tool, zim, "title", pref, "1000"], capture_output=True, check=True).stdout.decode().splitlines()
    want = [t for t in exp["titles"] if t.startswith(pref)]
    if [g.split("\t")[0] for g in got] != want:
        print("PREFIX MISMATCH", pref, len(got), len(want)); bad += 1
# tiles
for p, ln in json.load(open(expected))["tiles"].items():
    d = subprocess.run([tool, zim, "get", p], capture_output=True, check=True).stdout
    if len(d) != ln or not d.startswith(b"\x89PNG"): print("TILE MISMATCH", p); bad += 1
print("main:", subprocess.run([tool, zim, "main"], capture_output=True).stdout.decode().strip())
print("RESULT:", "PASS" if bad == 0 else f"FAIL ({bad})")
sys.exit(1 if bad else 0)
