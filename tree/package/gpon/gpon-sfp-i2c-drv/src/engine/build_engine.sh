#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# build_engine.sh CC OBJCOPY OUTDIR — sfp_i2c_tc.bin from sfp_i2c_tc.c + start.S (called by the package's Build/Compile; also
# usable by hand with the OpenWrt toolchain). Freestanding, absolute (linked at SFP_TC_LINK), no PIC, no DSP, no FPU.
set -e
CC=$1; OBJCOPY=$2; OUT=$3
D=$(cd "$(dirname "$0")" && pwd)
CFLAGS="-march=mips32r2 -mtune=34kc -Os -G0 -fno-pic -mno-abicalls -mno-dsp -msoft-float -ffreestanding -fno-builtin \
 -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -Wall -Wextra -Werror -std=gnu11"
$CC $CFLAGS -c -o "$OUT/sfp_i2c_tc.o" "$D/sfp_i2c_tc.c"
$CC $CFLAGS -c -o "$OUT/start.o" "$D/start.S"
$CC $CFLAGS -nostdlib -nostartfiles -Wl,-T,"$D/engine.ld" -Wl,--build-id=none -Wl,-z,norelro -o "$OUT/sfp_i2c_tc.elf" \
 "$OUT/start.o" "$OUT/sfp_i2c_tc.o"
$OBJCOPY -O binary --only-section=.text --only-section=.rodata --only-section=.data "$OUT/sfp_i2c_tc.elf" "$OUT/sfp_i2c_tc.bin"
