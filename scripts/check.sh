#!/bin/sh
# Runs every check, or only the stages named: lint, test, address, undefined,
# benchmark. address and undefined are sanitizer builds; benchmark is a quick trial of the
# benchmark suite, whose numbers mean nothing. Needs Linux.
# Set BUILD_ROOT to keep build output outside the source tree.
set -eu
cd "$(dirname "$0")/.."
build_root=${BUILD_ROOT:-.}

configure() {
    cmake -S . -B "$1" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMEMSCOPE_SANITIZE="$2"
}

build_and_test() {
    configure "$1" "$2"
    cmake --build "$1"
    ctest --test-dir "$1" --output-on-failure --no-tests=error
}

benchmark() {
    configure "$build_root/build" ""
    cmake --build "$build_root/build"
    benchmarks/run_benchmarks.py --quick --repeats 2 --build "$build_root/build" \
        --output "$build_root/build/quick-benchmark"
}

lint() {
    find include src tests benchmarks -name '*.hpp' -o -name '*.cpp' | xargs clang-format --dry-run -Werror
    configure "$build_root/build-lint" ""
    find src tests benchmarks -name '*.cpp' | xargs clang-tidy --quiet -p "$build_root/build-lint"
}

[ $# -gt 0 ] || set -- lint test address undefined benchmark
for stage in "$@"; do
    echo "== $stage"
    case $stage in
        lint) lint ;;
        test) build_and_test "$build_root/build" "" ;;
        address | undefined) build_and_test "$build_root/build-$stage" "$stage" ;;
        benchmark) benchmark ;;
        *) echo "unknown stage: $stage (use lint, test, address, undefined or benchmark)" >&2; exit 2 ;;
    esac
done
