#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Both test programs with the address and undefined-behaviour sanitizers, and the two-thread test with the thread
# sanitizer (without address randomisation, which it cannot always handle). For Linux with GCC or Clang (on macOS 26 the address and thread sanitizers do not start).
# OUT is where it builds (default build-sanitize).
set -eu
cd "$(dirname "$0")/.."
ulimit -c 0
out=${OUT:-build-sanitize}
mkdir -p "$out"
flags="-std=c++17 -O2 -g -fPIC -ffp-contract=off -fvisibility=hidden -Isrc -isystem external/clap/include -Iexternal/sp16plugins -DREENCODE_VERSION=\"0.2.0\""
build() {
    kind=$1
    shift
    n=0
    objects=
    for f in src/dsp/*.cpp src/*.cpp; do
        object=$out/$kind-$(basename "$f" .cpp).o
        objects="$objects $object"
        ${CXX:-c++} $flags "$@" -c "$f" -o "$object" &
        n=$((n + 1))
        [ $((n % 4)) -ne 0 ] || wait
    done
    ${CXX:-c++} $flags "$@" -c tests/dsp_test.cpp -o "$out/$kind-dsp_test.o" &
    ${CXX:-c++} $flags "$@" -c tests/plain_engine.cpp -o "$out/$kind-plain_engine.o" &
    ${CXX:-c++} $flags "$@" "-DREENCODE_TEST_DATA=\"$PWD/tests/data\"" -c tests/plugin_test.cpp -o "$out/$kind-plugin_test.o" &
    wait
    ${CXX:-c++} "$@" -shared $objects -o "$out/$kind.clap"
    ${CXX:-c++} "$@" "$out/$kind-dsp_test.o" "$out/$kind-plain_engine.o" "$out/$kind-clear.o" "$out/$kind-cores.o" "$out/$kind-engine.o" "$out/$kind-formula.o" -o "$out/$kind-dsp"
    ${CXX:-c++} "$@" "$out/$kind-plugin_test.o" -ldl -lpthread -o "$out/$kind-plugin"
}
build address -fsanitize=address,undefined -fno-sanitize-recover=undefined
build thread -fsanitize=thread
# With GCC on arm64 the check for used-after-return costs microseconds in every call;
# ASAN_OPTIONS=detect_stack_use_after_return=0 leaves it out.
export UBSAN_OPTIONS=print_stacktrace=1 ASAN_OPTIONS="detect_leaks=1${ASAN_OPTIONS:+:$ASAN_OPTIONS}"
rm -rf "$out/parts"
mkdir -p "$out/parts"
export out
{
    echo "thread 1 1"
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do echo "plugin $i 16"; done
    for i in 1 2 3 4 5 6 7 8; do echo "dsp $i 8"; done
} > "$out/parts/list"
xargs -P "${JOBS:-4}" -L 1 sh -c '
    status=0
    case $1 in
    dsp) "$out/address-dsp" --part "$2" "$3" ;;
    plugin) "$out/address-plugin" "$out/address.clap" --part "$2" "$3" ;;
    thread) setarch "$(uname -m)" -R "$out/thread-plugin" "$out/thread.clap" --threads 2500 ;;
    esac > "$out/parts/$1-$2.txt" 2>&1 || status=$?
    echo "$status" > "$out/parts/$1-$2.status"' part < "$out/parts/list"
bad=0
for kind in dsp plugin thread; do
    cat "$out"/parts/$kind-*.txt | grep -E "FAIL|Assert|runtime error|WARNING|ERROR|SUMMARY" | sort | uniq -c | head -20 || true
    cat "$out"/parts/$kind-*.txt | sed 's/^[a-z]*: //' | awk -v kind=$kind '/ checks, .* failed$/ { c += $1; f += $3; n++ } END { printf "%s: %d checks, %d failed, in %d parts\n", kind, c, f, n }'
done
# Every part must have come to its end, and well.
while read -r kind piece pieces; do
    status=$(cat "$out/parts/$kind-$piece.status" 2>/dev/null || echo missing)
    [ "$status" = 0 ] || { echo "$kind part $piece of $pieces ended with $status"; bad=1; }
done < "$out/parts/list"
exit "$bad"
