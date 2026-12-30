#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds a prototype against the source tree and the libraries of a build: build.sh <source> <build> <name> <output>
set -e
here=$(dirname "$0")
libs="$2/src/modules/demods/metop_ahrpt/libimsdr_metop_ahrpt.a $2/src/modules/libimsdr_modules.a \
	$2/src/bitstream/libimsdr_bitstream.a $2/src/dsp/libimsdr_dsp.a $2/src/base/libimsdr_base.a"
g++ -std=c++23 -O3 -g -DNDEBUG -mavx2 -mfma $EXTRA -I"$1/src" -I"$1/tests" -I"$here" "$here/$3.cpp" -Wl,--start-group $libs \
	-Wl,--end-group $LIBS -lpthread -o "$4"
