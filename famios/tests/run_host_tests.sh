#!/bin/sh
# Host tests of the FamiOS version's portable parts (no Amiga needed): ila_libc.c's arithmetic, formatting and
# memory, built 32-bit as the 68k's long is 32 bits. Run from famios/: sh tests/run_host_tests.sh
set -e
: "${FAMIOS_SDK:?Set FAMIOS_SDK to the FamiOS SDK folder}"
out=build/tests
mkdir -p "$out"
gcc -m32 -O1 -w -Itests/fake -I. -I"$FAMIOS_SDK/include" tests/libc_host_test.c "$FAMIOS_SDK/include/core/core_bytes.c" \
    "$FAMIOS_SDK/include/core/core_math.c" -o "$out/libc_host_test" -lm
"$out/libc_host_test"
