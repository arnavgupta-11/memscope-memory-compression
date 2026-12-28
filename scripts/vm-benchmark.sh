#!/bin/sh
# Builds MemScope in the Lima VM, runs the benchmarks there and copies the summary files to
# results/<architecture>. Arguments are passed to benchmarks/run_benchmarks.py.
set -eu
cd "$(dirname "$0")/.."
vm=${MEMSCOPE_VM:-memscope}
commit=$(git describe --always --dirty)

scripts/vm-check.sh test
limactl shell --workdir / "$vm" env MEMSCOPE_COMMIT="$commit" sh -c '
    rm -rf ~/memscope/results
    ~/memscope/source/benchmarks/run_benchmarks.py --build ~/memscope/build \
        --output ~/memscope/results "$@"' benchmark "$@"
results=results/$(limactl shell --workdir / "$vm" uname -m)
mkdir -p "$results"
limactl shell --workdir / "$vm" sh -c 'tar -C ~/memscope/results --exclude ./raw -cf - .' |
    tar -xf - -C "$results"
echo "Copied to $results"
