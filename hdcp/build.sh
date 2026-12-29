#!/bin/bash
# Makes /vendor/bin/o20n-hdcp out of o20n-hdcp.c, for the vendor tree, with webOS' C library like dolby/build.sh.
# build.sh <folder with LG's libraries> <output>
set -e
L=$(realpath "$1"); O=$(realpath -m "$2"); cd "$(dirname "$0")"; G=arm-linux-gnueabi-gcc
$G -std=gnu11 -O2 -Wall -D_GNU_SOURCE -U_FILE_OFFSET_BITS -D_FILE_OFFSET_BITS=32 -U_TIME_BITS -U_FORTIFY_SOURCE -fno-stack-protector -fno-builtin \
    -fno-pie -no-pie -nostdlib -s -o "$O" "$($G -print-file-name=crt1.o)" o20n-hdcp.c \
    "$L"/libkadaptor.so.2 "$L"/libpthread.so.0 "$L"/libc.so.6 -lgcc -rdynamic -Wl,--allow-shlib-undefined -Wl,-rpath-link,"$L" \
    -Wl,-z,noexecstack -Wl,--disable-new-dtags -Wl,-rpath,/vendor/lib/o20n-dolby -Wl,-dynamic-linker,/vendor/bin/o20n-dolby-ld
