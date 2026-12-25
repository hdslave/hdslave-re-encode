#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Builds the plug-in for the SP-16 and checks it on the SP-16's processor in QEMU. Run it inside the SP-16 toolchain
# container, in the project's folder:
#   tools/unit-check.sh [path to sp16plugins-check built for the unit]
# BUILD is where it builds (default build-unit).
set -eu
cd "$(dirname "$0")/.."
ulimit -c 0
build=${BUILD:-build-unit}
sysroot=${SP16_SYSROOT:-/opt/sp16/sysroot}
bin=/opt/sp16/toolchain/bin/arm-linux-gnueabi-
run="qemu-arm -cpu cortex-a9 -L $sysroot"
cmake -S . -B "$build" -DCMAKE_TOOLCHAIN_FILE=cmake/sp16plugins-unit.cmake > "$build.log" 2>&1 || { tail -20 "$build.log"; exit 1; }
cmake --build "$build" -j 4 >> "$build.log" 2>&1 || { grep -E "error|warning" "$build.log" | head -20; exit 1; }
grep -E "warning:" "$build.log" || true
clap=$build/re-encode.clap
echo "size $(wc -c < "$clap")  sha256 $(sha256sum < "$clap" | cut -c1-64)"
echo "needs: $("$bin"readelf -d "$clap" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p' | tr '\n' ' ')"
echo "newest glibc symbol: $("$bin"readelf -V "$clap" | grep -o 'GLIBC_[0-9.]*' | sort -V | tail -1)"
echo "exports: $("$bin"nm -D --defined-only "$clap" | tr '\n' ' ')"
# The Cortex-A9 has VFPv3 without fused multiply-adds, and no integer divide.
"$bin"readelf -A "$clap" > "$build/attributes.txt"
grep -qE 'Tag_FP_arch: VFPv3(-D16)?$' "$build/attributes.txt" && grep -q 'Tag_DIV_use: Not allowed' "$build/attributes.txt" ||
    { echo "FAIL: built for a newer processor"; cat "$build/attributes.txt"; exit 1; }
echo "processor: VFPv3, no divide instruction"
# The checks do not depend on each other, so parts of them run side by side, JOBS at a time.
rm -rf "$build/parts"
mkdir -p "$build/parts"
export run build clap
{
    [ -z "${1:-}" ] || echo "check 1 1"
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24; do echo "plugin $i 24"; done
    for i in 1 2 3 4 5 6 7 8; do echo "dsp $i 8"; done
} > "$build/parts/list"
if [ -n "${1:-}" ]; then
    mkdir -p "$build/parts/clap"
    cp "$clap" "$build/parts/clap/re-encode.clap"
fi
export checker="${1:-}"
xargs -P "${JOBS:-4}" -L 1 sh -c '
    out=$build/parts/$1-$2.txt
    status=0
    case $1 in
    plugin) $run "$build/re-encode-plugin-test" "$clap" --part "$2" "$3" > "$out" 2>&1 || status=$? ;;
    dsp) $run "$build/re-encode-dsp-test" --part "$2" "$3" > "$out" 2>&1 || status=$? ;;
    check) $run "$checker" --unit -j 2 --timeout 600 "$build/parts/clap/re-encode.clap" > "$out" 2>&1 || status=$? ;;
    esac
    echo "$status" > "$build/parts/$1-$2.status"' part < "$build/parts/list"
grep -hE "FAIL|Assert" "$build"/parts/plugin-*.txt "$build"/parts/dsp-*.txt | head -20 || true
bad=0
for kind in dsp plugin; do
    cat "$build"/parts/$kind-*.txt | awk -v kind=$kind '/ checks, .* failed$/ { c += $1; f += $3; n++ } END { printf "%s: %d checks, %d failed, in %d parts\n", kind, c, f, n }'
done
[ -z "${1:-}" ] || { grep -E "FAIL|WARN|fail|warn|passed|summary|advis" "$build/parts/check-1.txt" || tail -20 "$build/parts/check-1.txt"; }
# Every part must have come to its end, and well.
while read -r kind piece pieces; do
    status=$(cat "$build/parts/$kind-$piece.status" 2>/dev/null || echo missing)
    [ "$status" = 0 ] || { echo "$kind part $piece of $pieces ended with $status"; bad=1; }
done < "$build/parts/list"
exit "$bad"
