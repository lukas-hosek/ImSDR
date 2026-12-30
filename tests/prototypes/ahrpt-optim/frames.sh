#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs `frames` in eight parts side by side: frames.sh <program> <seeds> <output> [marginal]
for part in 0 1 2 3 4 5 6 7; do "$1" "$2" $part 8 $4 > "$3.$part" & done
wait
cat "$3".[0-7] > "$3"; rm "$3".[0-7]
