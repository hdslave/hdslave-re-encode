#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Counts the instructions a block of 64 frames takes on the SP-16's processor, scene by scene. Run it inside a container
# with the SP-16 toolchain and QEMU 7.x, with the folder of qemu-plugin.h in QEMU_PLUGIN_INCLUDE:
#   QEMU_PLUGIN_INCLUDE=dir tools/cost.sh [--profile] engine|plugin [SCENE ...]
# `engine` runs the sound engine alone (tests/engine_bench.cpp), `plugin` the whole plug-in with its presets and its panel
# (tests/plugin_bench.cpp). OUT is where it builds (default build-cost). COUNT may name a tools/qemu-count.c that is built.
set -eu
cd "$(dirname "$0")/.."
out=${OUT:-build-cost}
profile=
[ "${1:-}" != --profile ] || { profile=1; shift; }
what=${1:-engine}
[ "$#" -eq 0 ] || shift
case $what in
    engine) sources="src/dsp/*.cpp tests/engine_bench.cpp" ;;
    plugin) sources="src/dsp/*.cpp src/*.cpp tests/plugin_bench.cpp" ;;
    *) echo "engine or plugin?" >&2; exit 2 ;;
esac
out=$out/$what
mkdir -p "$out"
cxx=${CXX:-/opt/sp16/toolchain/bin/arm-linux-gnueabi-g++}
nm=${NM:-/opt/sp16/toolchain/bin/arm-linux-gnueabi-nm}
sysroot=${SP16_SYSROOT:-/opt/sp16/sysroot}
flags="-std=c++17 -O3 -DNDEBUG -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp --sysroot=$sysroot -ffp-contract=off -fvisibility=hidden -Isrc -Iexternal/clap/include -Iexternal/sp16plugins -DREENCODE_VERSION=\"bench\""
n=0
objects=
for f in $sources; do
    object=$out/$(basename "$f" .cpp).o
    objects="$objects $object"
    $cxx $flags -fno-ipa-icf -c "$f" -o "$object" &
    n=$((n + 1))
    [ $((n % 4)) -ne 0 ] || wait
done
wait
$cxx $flags $objects -no-pie -static-libstdc++ -static-libgcc -lpthread -o "$out/bench"
count=${COUNT:-$out/count.so}
[ -n "${COUNT:-}" ] || cc -O2 -fPIC -shared -I"${QEMU_PLUGIN_INCLUDE:-.}" tools/qemu-count.c -o "$count"
$nm -C "$out/bench" > "$out/names"
marks=$($nm "$out/bench" | awk '$3=="bench_begin" {b=$1} $3=="bench_end" {e=$1} END {print "begin=" b ",end=" e}')
[ "$#" -gt 0 ] || set -- $(qemu-arm -cpu cortex-a9 -L "$sysroot" "$out/bench")
one() {
    more=
    [ -z "$profile" ] || more=",profile=$out/$1.profile"
    qemu-arm -cpu cortex-a9 -L "$sysroot" -plugin "$count,$marks$more" "$out/bench" "$1" > "$out/$1.txt" 2>&1 || echo "failed" >> "$out/$1.txt"
}
n=0
for s do
    one "$s" &
    n=$((n + 1))
    [ $((n % 3)) -ne 0 ] || wait
done
wait
for s do
    printf '%-18s %s\n' "$s" "$(tr '\n' ' ' < "$out/$s.txt")"
    [ -z "$profile" ] || python3 tools/profile.py "$out/names" "$out/$s.profile" 2400
done
