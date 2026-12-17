#!/usr/bin/env bash
set -euo pipefail

lab_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$lab_dir/scripts/build_options.sh"
parse_build_options build ON OFF "$@"
build_dir=$(mktemp -d "${TMPDIR:-/tmp}/gutsalov-lab3-build.XXXXXX")
binary_tmp=''
cleanup() {
    rm -rf -- "$build_dir"
    if [[ -n "$binary_tmp" ]]; then
        rm -f -- "$binary_tmp"
    fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

cmake -S "$lab_dir" -B "$build_dir" "${CMAKE_OPTIONS[@]}"
cmake --build "$build_dir" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"
if [[ "$ENABLE_TESTING" == ON ]]; then
    ctest --test-dir "$build_dir" --output-on-failure
fi
binary_tmp=$(mktemp "$lab_dir/.lab3.XXXXXX")
install -m 755 "$build_dir/bin/lab3" "$binary_tmp"
mv -f -- "$binary_tmp" "$lab_dir/lab3"
printf 'Executable: %s/lab3\n' "$lab_dir"
