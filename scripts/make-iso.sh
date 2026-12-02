#!/usr/bin/env bash
# =============================================================================
# make-iso.sh - build a bootable quartz86 ISO (GRUB + kernel + a Quartz program)
#
# Environment:
#   ARGS="--videomode 2 --ram 8388608"   kernel options (same names as the old quartz CLI)
#   DISK0=disk0.img                      optional: embed a raw disk image as RAM disk module (--disk0 mod1)
#   OUT=build/quartz86.iso               output file
#   RAM, VIDEOMODE                       shortcuts for --ram / --videomode
# =============================================================================
set -euo pipefail
cd "$(dirname "$0")/.."

PROGRAM="${1:-program.bin}"
OUT="${OUT:-build/quartz86.iso}"
RAM="${RAM:-8388608}"
VIDEOMODE="${VIDEOMODE:-1}"
ARGS="${ARGS:---ram $RAM --videomode $VIDEOMODE} --cursor 0"

need() { command -v "$1" >/dev/null 2>&1 || { echo "error: '$1' not found. $2" >&2; exit 1; }; }
GRUB_MKRESCUE=$(command -v grub-mkrescue || command -v grub2-mkrescue || true)
[ -n "$GRUB_MKRESCUE" ] || { echo "error: grub-mkrescue not found (apt install grub-pc-bin grub-common xorriso mtools)" >&2; exit 1; }
need xorriso "(apt install xorriso)"

[ -f build/quartz86.elf ] || make

mkdir -p build/iso/boot/grub
cp "$PROGRAM" build/iso/boot/program.bin

cp build/quartz86.elf build/iso/boot/quartz86.elf

MODULES="    module /boot/program.bin program"
if [ -n "${DISK0:-}" ]; then
    cp "$DISK0" build/iso/boot/disk0.img
    MODULES="$MODULES
    module /boot/disk0.img disk0"
    ARGS="$ARGS --disk0 mod1"
fi

cat > build/iso/boot/grub/grub.cfg <<CFG
set timeout=0
set default=0
insmod all_video

menuentry "quartz86" {
    set gfxpayload=1280x1024x32,1024x768x32,auto
    multiboot /boot/quartz86.elf $ARGS
$MODULES
    boot
}
CFG

echo "[ISO]  $OUT"
"$GRUB_MKRESCUE" -o "$OUT" build/iso >/dev/null 2>&1
echo "done: $OUT  ($(du -h "$OUT" | cut -f1))"
echo "run:  qemu-system-i386 -cdrom $OUT -m 128 -serial stdio"
