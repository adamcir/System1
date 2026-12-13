#!/usr/bin/env bash
# Common BIOS El Torito packaging path for both x86 architectures.
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
case "${1:-}" in
  i386) arch=i386; profile=32; arch_id=1; output=system1-iso-32 ;;
  x86_64) arch=x86_64; profile=64; arch_id=2; output=system1-iso-x86_64 ;;
  *) echo "usage: $0 i386|x86_64" >&2; exit 2 ;;
esac
suffix=""
if [[ "${PANIC_TEST:-0}" == 1 ]]; then suffix="-panic"; fi
stage="$ROOT_DIR/build/staging/iso$profile$suffix"
rootfs="$ROOT_DIR/build/staging/rootfs-iso$profile$suffix"
inner="$ROOT_DIR/build/staging/rootfs-iso$profile$suffix.iso"
out="$ROOT_DIR/build/artifacts/images/$output$suffix.iso"
src="$ROOT_DIR/rootfs/$arch"
programs="$ROOT_DIR/src/userland/build/$arch"
kernel="$ROOT_DIR/build/artifacts/$arch/kernel.skr"
slb="$ROOT_DIR/src/boot/slb"
rm -rf "$stage" "$rootfs"
mkdir -p "$stage/boot/slb" "$(dirname "$out")"
cp -a "$src" "$rootfs"
# The native default image contains no GRUB binaries or configuration.
rm -rf "$rootfs/boot/grub"
python3 "$ROOT_DIR/tools/mkauth.py" "$rootfs"
find "$rootfs" -type f -name '.gitkeep' -delete
mkdir -p "$rootfs/boot/modules" "$rootfs/boot/slb" "$rootfs/bin"
for mod in ${SMOD_MODULES:-com1 cmos picpit vga ps2 fdc}; do
    cp "$ROOT_DIR/build/artifacts/modules/$arch/$mod.mod" "$rootfs/boot/modules/"
done
source "$ROOT_DIR/tools/stage-userland.sh"
stage_userland "$rootfs" "$programs"
cp "$kernel" "$rootfs/boot/kernel.skr"
python3 "$ROOT_DIR/tools/mkskrn.py" check --profile "$arch" "$kernel"
"${NASM:-nasm}" -f bin -I "$slb/" -DSLB_ARCH="$arch_id" "$slb/platform/x86/bios/iso.asm" -o "$rootfs/boot/slb/slb.bin"
# ISO level 1 identifiers are used by SLB; Rock Ridge preserves the
# original names for System/1 and host tools.
xorriso -as mkisofs -iso-level 1 -R -J -o "$inner" "$rootfs"
cp -a "$rootfs/." "$stage/"
cp "$inner" "$stage/boot/rootfs.iso"
# 32 virtual 512-byte sectors = the complete 16 KiB native loader.
xorriso -as mkisofs -iso-level 1 -R -J -V SYSTEM1 -b boot/slb/slb.bin \
    -c boot/slb/boot.cat -no-emul-boot -boot-load-size 32 -o "$out" "$stage"
echo "Created native SLB image $out"
