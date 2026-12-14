#!/bin/bash
# End-to-end UI tests: scripted button presses against real ZIM files, headless platform.
# usage: run_app_tests.sh APP_BINARY ZIM_DIR
APP=$1; ZD=$2
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
cp "$ZD/test_zstd.zim" "$W/"; cp "$ZD/v_xzschemeold.zim" "$W/old_scheme_xz.zim"
pass=0; fail=0
frame() { awk -v L="$2" '/^=== frame/{p=index($0,L)>0} p' "$1"; }
ok() { if [ "$1" = 0 ]; then pass=$((pass+1)); else fail=$((fail+1)); echo "FAIL: $2"; fi; }
has()  { frame "$1" "$2" | grep -qF -- "$3"; ok $? "[$2] expected '$3'"; }
hasnt(){ frame "$1" "$2" | grep -qF -- "$3"; r=$?; [ $r = 0 ] && r=1 || r=0; ok $r "[$2] did not expect '$3'"; }
run() { ZIMVITA_DIR="$W" ZIMVITA_SCRIPT="$1" "$APP" > "$2" 2> "$2.err"; ok $? "app exited non-zero for $1 (see $2.err)"; }

# --- 1. open, follow links, history, search ---------------------------------
cat > "$W/s1.txt" <<'S'
dump LIST
press down
press cross
dump MAIN
press right
dump LINK1
press cross
dump HIPO
press right
press circle
dump BACK
press right
dump LINK2
press cross
dump WATER
press circle
press right
dump LINK3
press cross
dump MISSING
press right
press cross
dump FIRE
press circle
dump AFTERBACK
press triangle
press right 5
press cross
dump SRCH
press triangle
press cross
dump OPENED
press circle 2
dump HOME2
press circle
S
run "$W/s1.txt" "$W/o1.txt"
has "$W/o1.txt" LIST "old_scheme_xz.zim"
has "$W/o1.txt" LIST "test_zstd.zim"
has "$W/o1.txt" MAIN "Primeiros Socorros"
has "$W/o1.txt" MAIN "Conteúdo de Primeiros Socorros & mais."
has "$W/o1.txt" LINK1 "#ffffff Hipotermia"            # selected link is drawn in the highlight colour
has "$W/o1.txt" HIPO "test_zstd.zim  |  Hipotermia"
has "$W/o1.txt" BACK "test_zstd.zim  |  Primeiros Socorros"
has "$W/o1.txt" LINK2 "#ffffff water"
has "$W/o1.txt" WATER "|  Água potável"
has "$W/o1.txt" MISSING "Not in this archive: Missing_page"
has "$W/o1.txt" MISSING "|  Primeiros Socorros"        # failed navigation leaves the article untouched
has "$W/o1.txt" FIRE "|  Fogo"
hasnt "$W/o1.txt" LINK1 "#ffffff ext"
has "$W/o1.txt" AFTERBACK "|  Primeiros Socorros"
has "$W/o1.txt" SRCH "Search titles: f_"
has "$W/o1.txt" SRCH "Fogo"
has "$W/o1.txt" OPENED "|  Fogo"
has "$W/o1.txt" HOME2 "choose an archive"

# --- 2. old-scheme ZIM with xz clusters: main page, search -------------------
cat > "$W/s2.txt" <<'S'
press cross
dump OLDMAIN
press triangle
press right 3
press down
press cross
dump OLDSRCH
S
run "$W/s2.txt" "$W/o2.txt"
has "$W/o2.txt" OLDMAIN "old_scheme_xz.zim  |  Primeiros Socorros"
has "$W/o2.txt" OLDSRCH "Search titles: n_"
has "$W/o2.txt" OLDSRCH "Navegação"

# --- 3. map: tiles, zoom, pan (stick and touch drag), layer/limit handling ---
cat > "$W/s3.txt" <<'S'
press down
press cross
press select
dump MAP0
press r
dump MAPZ4
press l 3
dump MAPZ1
stick 127 0 20
dump PANNED
drag 700 300 300 300 10
dump DRAGGED
press circle
dump BACKTOARTICLE
S
run "$W/s3.txt" "$W/o3.txt"
has "$W/o3.txt" MAP0 "z3  0.0000, 0.0000"
n=$(frame "$W/o3.txt" MAP0 | grep -c '^X '); [ "$n" -ge 6 ]; ok $? "MAP0 expected >=6 tiles drawn, got $n"
has "$W/o3.txt" MAP0 "(src 32x32)"
has "$W/o3.txt" MAPZ4 "z4"
hasnt "$W/o3.txt" MAPZ4 "X "                        # no z4 tiles in the test archive: nothing drawn, no crash
has "$W/o3.txt" MAPZ1 "z1"
n=$(frame "$W/o3.txt" MAPZ1 | grep -c '^X '); [ "$n" -ge 4 ]; ok $? "MAPZ1 expected >=4 tiles, got $n"
frame "$W/o3.txt" PANNED | grep -q "z1  0.0000, [1-9]"; ok $? "stick right should increase longitude"
frame "$W/o3.txt" DRAGGED | grep -q "z1  0.0000, -\?[0-9]"; ok $? "touch drag should still render"
has "$W/o3.txt" BACKTOARTICLE "|  Primeiros Socorros"

# --- 4. config.ini (start zoom, cpu), no-map archive message ----------------
printf 'zoom=2\nlat=51.5\nlon=-0.1\ncpu_mhz=222\ntiles=nothing/{z}/{x}/{y}.png\n' > "$W/config.ini"
cat > "$W/s4.txt" <<'S'
press down
press cross
press select
dump NOMAP
S
run "$W/s4.txt" "$W/o4.txt"
has "$W/o4.txt" NOMAP "No map tiles in this archive"
grep -q "cpu 222" "$W/o4.txt.err"; ok $? "cpu_mhz from config.ini should be applied"
printf 'zoom=2\nlat=51.5\nlon=-0.1\n' > "$W/config.ini"
cat > "$W/s5.txt" <<'S'
press down
press cross
press select
dump CFGMAP
S
run "$W/s5.txt" "$W/o5.txt"
has "$W/o5.txt" CFGMAP "z2  51.5000, -0.1000"

echo "app tests: $pass passed, $fail failed"
[ $fail = 0 ]
