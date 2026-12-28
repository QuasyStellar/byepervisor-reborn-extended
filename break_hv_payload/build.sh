#!/bin/sh
set -e
cd "$(dirname "$0")"

# Always clean so BYPV_TIER changes get picked up (payload is small).
rm -f break_hv.o entry.o break_hv.elf break_hv.bin break_hv.h

CC=${CC:-gcc}
LD=${LD:-ld}
OBJCOPY=${OBJCOPY:-objcopy}
BYPV_TIER=${BYPV_TIER:-3}
BYPV_KEEP_CR3W=${BYPV_KEEP_CR3W:-0}

CFLAGS="-O2 -ffreestanding -nostdlib -fno-pic -fno-plt \
  -fno-stack-protector -fno-stack-clash-protection \
  -fomit-frame-pointer -fno-asynchronous-unwind-tables \
  -fcf-protection=none -fno-jump-tables -mgeneral-regs-only \
  -mno-red-zone -Wall -Wextra -Wno-unused-function \
  -DBYPV_TIER=$BYPV_TIER \
  -DBYPV_KEEP_CR3W=$BYPV_KEEP_CR3W"

echo "[break_hv] BYPV_TIER=$BYPV_TIER KEEP_CR3W=$BYPV_KEEP_CR3W"

$CC $CFLAGS -c break_hv.c -o break_hv.o
$CC -c entry.S -o entry.o

$LD -nostdlib -no-pie -T link.ld entry.o break_hv.o -o break_hv.elf

$OBJCOPY -O binary break_hv.elf break_hv.bin
xxd -i -n break_hv break_hv.bin > break_hv.h
