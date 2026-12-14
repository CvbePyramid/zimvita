#!/bin/bash
# Build everything for the host (ASAN/UBSAN) and run every test. usage: tests/run_all.sh [WORKDIR]
# Needs: gcc, libzstd-dev, liblzma-dev, python3 with `libzim` and `zstandard` (pip install libzim zstandard).
set -e
cd "$(dirname "$0")/.."
W=${1:-$(mktemp -d)}; mkdir -p "$W/zims" build
CF="-O1 -g -Wall -Wextra -fsanitize=address,undefined"
SRC="src/zimcore.c src/htmltext.c src/tilemap.c"

echo "[1/6] build"
gcc $CF -o build/zimtool tools/zimtool.c src/zimcore.c -lzstd -llzma
gcc $CF -o build/test_units tests/test_units.c src/htmltext.c src/tilemap.c -lm
gcc $CF -o build/zimvita_headless src/main_headless.c src/app.c src/platform_headless.c $SRC -lzstd -llzma -lm

echo "[2/6] generate test archives"
python3 tests/make_test_zim.py "$W/zims" | tail -1
( cd "$W/zims"
  R="python3 $OLDPWD/tests/rewrite_zim.py"
  $R test_zstd.zim v_xz.zim --comp xz;                    $R test_zstd.zim v_zstdext.zim --comp zstd --ext
  $R test_zstd.zim v_noneext.zim --comp none --ext;       $R test_zstd.zim v_xzext.zim --comp xz --ext
  $R test_zstd.zim v_xzschemeold.zim --comp xz --scheme old
  $R test_zstd.zim v_zstdschemeold.zim --comp zstd --scheme old
  $R test_zstd.zim v_noneschemeoldext.zim --comp none --scheme old --ext
  $R test_zstd.zim v_xzall.zim --comp xz --compress-listing )

echo "[3/6] ZIM core vs libzim (content, titles, redirects, title index, tiles)"
for v in test_zstd test_none v_xz v_zstdext v_noneext v_xzext v_xzschemeold v_zstdschemeold v_noneschemeoldext; do
  O=0; case $v in *old*) O=1;; esac
  printf '  %-22s' $v; ZIM_SLOTS=1 OLD=$O python3 tests/verify.py build/zimtool "$W/zims/$v.zim" "$W/zims/expected.json" | tail -1
done
echo "  compressed title listing (libzim cannot open these; compared with verified output):"
diff <(build/zimtool "$W/zims/v_xzall.zim" dump) <(build/zimtool "$W/zims/test_zstd.zim" dump) >/dev/null && echo "    dump identical"
diff <(build/zimtool "$W/zims/v_xzall.zim" title Art 100000) <(build/zimtool "$W/zims/test_zstd.zim" title Art 100000) >/dev/null && echo "    title search identical"

echo "[4/6] html/tile unit tests";  build/test_units
echo "[5/6] UI end-to-end";         tests/run_app_tests.sh build/zimvita_headless "$W/zims"
echo "[6/6] corruption fuzz (ASAN)"
python3 tests/fuzz.py build/zimtool 7 120 "$W/zims/test_zstd.zim" "$W/zims/v_xz.zim" "$W/zims/v_zstdext.zim" "$W/zims/v_zstdschemeold.zim" "$W/zims/v_xzall.zim"
echo "ALL DONE"
