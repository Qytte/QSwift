#!/bin/sh
set -eu
CC=${CC:-cc}; CXX=${CXX:-c++}
D=$(mktemp -d); trap 'rm -rf "$D"' EXIT
$CC -O3 -c lz4.c -o "$D/lz4.o"
$CC -O3 -c snappy/csnappy_compress.c -o "$D/snappy-c.o"
$CC -O3 -c snappy/csnappy_decompress.c -o "$D/snappy-d.o"
if [ -n "${ZSTD_DIR:-}" ]; then
  $CC -O3 -I"$ZSTD_DIR" -c "$ZSTD_DIR/zstd.c" -o "$D/zstd.o"
  $CXX -O3 -std=c++17 -pthread -I"$ZSTD_DIR" qswift.cpp "$D/lz4.o" "$D/snappy-c.o" "$D/snappy-d.o" "$D/zstd.o" -o qswift
else
  $CXX -O3 -std=c++17 -pthread qswift.cpp "$D/lz4.o" "$D/snappy-c.o" "$D/snappy-d.o" -lzstd -o qswift
fi
