#!/bin/bash
# Builds FENTANYL-o3.   Usage:  ./build.sh arm     (ROCKNIX console, aarch64, needs Zig)
#                              ./build.sh host    (your computer, for testing; needs clang and SDL2)
# For "arm" set SDL_LIB to a copy of the console's libSDL2-2.0.so.0 and SDL_INC to the SDL2 headers (-I...).
set -e
cd "$(dirname "$0")"
TGT=${1:-arm}
OUT=build/$TGT
mkdir -p "$OUT/obj"
X=third_party/x0x
M=third_party/mi
case "$TGT" in
  arm)  CC="zig cc -target aarch64-linux-gnu.2.36"; CXX="zig c++ -target aarch64-linux-gnu.2.36"
        SDL_INC=${SDL_INC:--I/usr/include/SDL2}; LIBS="${SDL_LIB:?set SDL_LIB to the console libSDL2-2.0.so.0}";;
  host) CC=${CC:-clang}; CXX=${CXX:-clang++}; SDL_INC=${SDL_INC:-$(sdl2-config --cflags)}; LIBS="$(sdl2-config --libs)";;
  *) echo "usage: $0 arm|host"; exit 1;;
esac
PM="-ffile-prefix-map=$PWD=. -fdebug-prefix-map=$PWD=."     # keep local paths out of the binary
cat src/acid303_v3_head.c src/acid303_v3_tail.c > "$OUT/acid303_v3.c"
$CC $PM -O2 -Wno-date-time -Isrc -I$X/dsp -I$X/seq $SDL_INC -D_REENTRANT -c "$OUT/acid303_v3.c" -o "$OUT/obj/app.o"
$CC $PM -O2 -Isrc -I$X/dsp -c src/acid_voice.c -o "$OUT/obj/acid_voice.o"
$CC $PM -O2 -I$X/dsp -I$X/seq -c $X/dsp/bass303.c -o "$OUT/obj/bass303.o"
$CC $PM -O2 -I$X/dsp -I$X/seq -c $X/seq/tb3po.c -o "$OUT/obj/tb3po.o"
i=0
while read -r f; do i=$((i+1)); echo "$f $i"; done < tools/mi_sources.txt | \
  xargs -P 6 -n 2 sh -c "$CXX $PM -std=c++14 -O2 -DTEST -w -I$M -I$M/eurorack -Isrc/mi -c \"\$0\" -o $OUT/obj/mi\$1.o"
STRIP=""; [ "$TGT" = arm ] && STRIP="-s"       # release binary: strip all symbols and debug info (it would also carry local build paths)
$CXX $STRIP "$OUT"/obj/*.o $LIBS -lm -o "$OUT/acid303"
echo "built $OUT/acid303"
