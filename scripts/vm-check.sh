#!/bin/sh
# Copies the source into the Lima VM and runs scripts/check.sh there. Arguments are passed on.
# The VM cannot see the Mac's files, so this copy is the only thing it receives.
set -eu
cd "$(dirname "$0")/.."
vm=${MEMSCOPE_VM:-memscope}

COPYFILE_DISABLE=1 tar --no-xattrs --exclude './build*' --exclude ./.git --exclude '*.snapshot' -cf - . |
    limactl shell --workdir / "$vm" sh -c \
        'rm -rf ~/memscope/source && mkdir -p ~/memscope/source && tar -xf - -C ~/memscope/source'
limactl shell --workdir / "$vm" sh -c 'BUILD_ROOT=~/memscope ~/memscope/source/scripts/check.sh "$@"' check "$@"
