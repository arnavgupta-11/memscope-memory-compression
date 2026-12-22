#!/bin/sh
# Runs every check, or only the stages named: lint, test, address, undefined.
# The last two are sanitizer builds. Needs Linux.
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

lint() {
    find include src tests -name '*.hpp' -o -name '*.cpp' | xargs clang-format --dry-run -Werror
    configure "$build_root/build-lint" ""
    find src tests -name '*.cpp' | xargs clang-tidy --quiet -p "$build_root/build-lint"
}

[ $# -gt 0 ] || set -- lint test address undefined
for stage in "$@"; do
    echo "== $stage"
    case $stage in
        lint) lint ;;
        test) build_and_test "$build_root/build" "" ;;
        address | undefined) build_and_test "$build_root/build-$stage" "$stage" ;;
        *) echo "unknown stage: $stage (use lint, test, address or undefined)" >&2; exit 2 ;;
    esac
done
