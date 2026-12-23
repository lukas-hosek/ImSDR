#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds a prototype against the libraries of a build, and runs it: run.sh <build folder> <Conversion|Unpacking> [rounds] [variant]
set -e
here=$(dirname "$0")
program=$(mktemp)
gcc -O2 -c "$here/Libairspy.c" -o "$program.o"
g++ -std=c++23 -O3 -fno-predictive-commoning -DNDEBUG -mavx2 -mfma -I"$here/../../../src" "$here/$2.cpp" "$program.o" "$1/src/dsp/libimsdr_dsp.a" \
	"$1/src/base/libimsdr_base.a" -lfftw3f -o "$program"
"$program" $3 "$4"
rm "$program" "$program.o"
