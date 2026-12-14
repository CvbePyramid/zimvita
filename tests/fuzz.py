#!/usr/bin/env python3
"""Mutate ZIM files (bit flips, header field smash, truncation) and make sure the
ASAN/UBSAN build of zimtool never crashes or hangs - it must fail cleanly."""
import random, subprocess, sys, tempfile, os
tool, seed, n = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
files = sys.argv[4:]
rnd = random.Random(seed)
crashes = hangs = clean_err = ok = 0
tmp = tempfile.mkdtemp()
for it in range(n):
    src = rnd.choice(files)
    b = bytearray(open(src, 'rb').read())
    mode = rnd.choice(['flip', 'hdr', 'trunc', 'tables'])
    if mode == 'flip':
        for _ in range(rnd.randint(1, 20)): b[rnd.randrange(len(b))] ^= 1 << rnd.randrange(8)
    elif mode == 'hdr':
        for _ in range(rnd.randint(1, 6)): b[rnd.randrange(80)] = rnd.randrange(256)
    elif mode == 'trunc':
        b = b[:rnd.randrange(len(b))]
    else:  # smash the pointer tables near the end
        for _ in range(rnd.randint(1, 30)): b[len(b) - 16 - rnd.randrange(min(4000, len(b) - 100))] = rnd.randrange(256)
    p = os.path.join(tmp, 'f.zim'); open(p, 'wb').write(b)
    for cmd in (['dump'], ['title', 'A', '50'], ['get', 'Hipotermia'], ['main'], ['info']):
        try:
            r = subprocess.run([tool, p] + cmd, capture_output=True, timeout=20)
        except subprocess.TimeoutExpired:
            hangs += 1; print('HANG', it, mode, cmd); open(f'/tmp/hang_{it}.zim', 'wb').write(b); continue
        err = r.stderr.decode(errors='replace')
        if 'Sanitizer' in err or 'runtime error' in err or r.returncode < 0:
            crashes += 1; print('CRASH', it, mode, cmd, err[:400]); open(f'/tmp/crash_{it}.zim', 'wb').write(b)
        elif r.returncode: clean_err += 1
        else: ok += 1
print(f'runs: ok={ok} clean_error={clean_err} crashes={crashes} hangs={hangs}')
sys.exit(1 if crashes or hangs else 0)
