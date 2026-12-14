#!/usr/bin/env python3
"""Re-encode a ZIM written by libzim into other on-disk variants, so the C reader
can be tested on formats modern writers no longer produce.

usage: rewrite_zim.py IN.zim OUT.zim --comp none|xz|zstd [--ext] [--scheme new|old]

  --comp    recompress every cluster (xz = cluster type 4, zstd = 5, none = 1)
  --ext     use extended clusters (64-bit blob offsets, info bit 0x10)
  --scheme  old: rewrite as ZIM 5.0 with A/I namespaces, no X listing, header title list
"""
import argparse, hashlib, lzma, struct, sys
import zstandard


def parse(buf):
    (magic, major, minor, uuid, n, nc, urlp, titp, clp, mimep, mainp, layp, ckp) = struct.unpack_from('<IHH16sIIQQQQIIQ', buf, 0)
    assert magic == 72173914
    mimes, p = [], mimep
    while True:
        e = buf.index(b'\0', p)
        s = buf[p:e]; p = e + 1
        if not s: break
        mimes.append(s.decode())
    entries, offs = [], []
    for i in range(n):
        off = struct.unpack_from('<Q', buf, urlp + 8 * i)[0]; offs.append(off)
        mime, pl, ns, rev = struct.unpack_from('<HBBI', buf, off)
        if mime == 0xFFFF:
            r = struct.unpack_from('<I', buf, off + 8)[0]; q = off + 12; ent = dict(redirect=r)
        else:
            cl, bl = struct.unpack_from('<II', buf, off + 8); q = off + 16; ent = dict(cluster=cl, blob=bl, mime=mimes[mime])
        u = buf[q:buf.index(b'\0', q)]; q += len(u) + 1
        t = buf[q:buf.index(b'\0', q)]
        ent.update(ns=chr(ns), path=u, title=t)
        entries.append(ent)
    cstarts = [struct.unpack_from('<Q', buf, clp + 8 * i)[0] for i in range(nc)]
    bounds = sorted(set(cstarts + offs + [urlp, titp if titp != 2**64 - 1 else 0, clp, ckp, mimep]))
    clusters = []
    for s in cstarts:
        e = min(b for b in bounds if b > s)
        raw = buf[s:e]
        info, payload = raw[0], raw[1:]
        comp, ext = info & 0xF, bool(info & 0x10)
        if comp == 4: data = lzma.decompress(payload)
        elif comp == 5: data = zstandard.ZstdDecompressor().decompressobj().decompress(payload)
        else: data = payload
        osz = 8 if ext else 4
        first = int.from_bytes(data[:osz], 'little'); cnt = first // osz
        offs_ = [int.from_bytes(data[k * osz:(k + 1) * osz], 'little') for k in range(cnt)]
        clusters.append([data[offs_[k]:offs_[k + 1]] for k in range(cnt - 1)])
    return dict(major=major, minor=minor, uuid=uuid, mimes=mimes, entries=entries, clusters=clusters, main=mainp)


def enc_cluster(blobs, comp, ext):
    osz = 8 if ext else 4
    base = (len(blobs) + 1) * osz
    offs, pos = [], base
    for b in blobs:
        offs.append(pos); pos += len(b)
    offs.append(pos)
    data = b''.join(o.to_bytes(osz, 'little') for o in offs) + b''.join(blobs)
    if comp == 'xz': payload, c = lzma.compress(data, format=lzma.FORMAT_XZ), 4
    elif comp == 'zstd': payload, c = zstandard.ZstdCompressor(level=9).compress(data), 5
    else: payload, c = data, 1
    return bytes([c | (0x10 if ext else 0)]) + payload


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('inp'); ap.add_argument('out')
    ap.add_argument('--comp', default='zstd'); ap.add_argument('--ext', action='store_true')
    ap.add_argument('--scheme', default='new')
    ap.add_argument('--compress-listing', action='store_true')
    a = ap.parse_args()
    z = parse(open(a.inp, 'rb').read())
    ents = z['entries']
    old = a.scheme == 'old'
    if old:
        keep = []
        for i, e in enumerate(ents):
            if e['ns'] in 'WX': continue
            e = dict(e, orig=i)
            if e['ns'] == 'C': e['ns'] = 'A' if e.get('mime', 'text/html') == 'text/html' or 'redirect' in e else 'I'
            keep.append(e)
        # redirects pointing at images keep working only if ns stays consistent; our test redirects target html
        keep.sort(key=lambda e: (e['ns'].encode(), e['path']))
        remap = {e['orig']: k for k, e in enumerate(keep)}
        for e in keep:
            if 'redirect' in e: e['redirect'] = remap[e['redirect']]
        main_orig = ents[z['main']]['redirect'] if 'redirect' in ents[z['main']] else z['main']
        ents_out, mainidx = keep, remap.get(main_orig, remap.get(z['main'], 0xFFFFFFFF))
        major, minor = 5, 0
    else:
        ents_out, mainidx = ents, z['main']
        major, minor = z['major'], z['minor']

    mimes = sorted({e['mime'] for e in ents_out if 'mime' in e}) if old else z['mimes']
    mime_blob = b''.join(m.encode() + b'\0' for m in mimes) + b'\0'
    pos = 80 + len(mime_blob)
    ent_bytes, ent_offs = b'', []
    for e in ents_out:
        ent_offs.append(pos + len(ent_bytes))
        if 'redirect' in e:
            rec = struct.pack('<HBBII', 0xFFFF, 0, ord(e['ns']), 0, e['redirect'])
        else:
            rec = struct.pack('<HBBIII', mimes.index(e['mime']), 0, ord(e['ns']), 0, e['cluster'], e['blob'])
        ent_bytes += rec + e['path'] + b'\0' + e['title'] + b'\0'
    pos += len(ent_bytes)
    cl_blob, cl_offs = b'', []
    listing_cl = {e['cluster'] for e in ents if e['ns'] == 'X' and e['path'].startswith(b'listing/')}
    for ci, blobs in enumerate(z['clusters']):
        cl_offs.append(pos + len(cl_blob))
        raw = ci in listing_cl and not a.compress_listing  # libzim itself only accepts an uncompressed listing
        cl_blob += enc_cluster(blobs, 'none' if raw else a.comp, a.ext)
    pos += len(cl_blob)
    url_pos = pos; url_blob = b''.join(struct.pack('<Q', o) for o in ent_offs); pos += len(url_blob)
    if old:
        order = sorted(range(len(ents_out)), key=lambda i: (ents_out[i]['ns'].encode(), ents_out[i]['title'] or ents_out[i]['path']))
        tit_pos = pos; tit_blob = b''.join(struct.pack('<I', i) for i in order); pos += len(tit_blob)
    else:
        tit_pos, tit_blob = 2**64 - 1, b''
    clp_pos = pos; clp_blob = b''.join(struct.pack('<Q', o) for o in cl_offs); pos += len(clp_blob)
    ck_pos = pos
    hdr = struct.pack('<IHH16sIIQQQQIIQ', 72173914, major, minor, z['uuid'], len(ents_out), len(z['clusters']),
                      url_pos, tit_pos, clp_pos, 80, mainidx, 0xFFFFFFFF, ck_pos)
    body = hdr + mime_blob + ent_bytes + cl_blob + url_blob + tit_blob + clp_blob
    open(a.out, 'wb').write(body + hashlib.md5(body).digest())


main()
