#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors

# check_csky_dsp.sh <build dir> <tool prefix>
# The -mdsp build of the library must not call __muldi3: with the HI/LO
# multiply unit every 32x32->64 product is inline. A call left behind means
# the flag did not reach that object. Exits non-zero and names the objects.

set -eu
export LC_ALL=C

if [ "$#" -ne 2 ]; then
    echo "usage: tools/check_csky_dsp.sh <build dir> <tool prefix>" >&2
    exit 2
fi

dir=$1
nm=${2}nm
count=0
bad=0
for obj in $(find "$dir" -name '*.o' | sort); do
    count=$((count + 1))
    if "$nm" -u "$obj" | awk '$NF == "__muldi3" { found = 1 } END { exit !found }'; then
        echo "check_csky_dsp: $obj calls __muldi3" >&2
        bad=1
    fi
done
if [ "$count" -eq 0 ]; then
    echo "check_csky_dsp: no objects in $dir" >&2
    exit 2
fi
if [ "$bad" -ne 0 ]; then
    exit 1
fi
echo "check_csky_dsp: ok ($count object(s), no __muldi3 call)"
