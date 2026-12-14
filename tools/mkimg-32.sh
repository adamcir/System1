#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_SUFFIX=""
if [[ "${PANIC_TEST:-0}" == 1 ]]; then IMAGE_SUFFIX="-panic"; fi
BUILD_DIR="$ROOT_DIR/build"
ARTIFACT_DIR="$BUILD_DIR/artifacts"
STAGING_DIR="$BUILD_DIR/staging/floppy"
ROOTFS_SRC_DIR="$ROOT_DIR/rootfs/i386-floppy"
ROOTFS_BUILD_DIR="$BUILD_DIR/staging/rootfs-img32"
IMG="$ARTIFACT_DIR/images/system1-img-32${IMAGE_SUFFIX}.img"
STAGE1="$STAGING_DIR/stage1.bin"
STAGE2="$STAGING_DIR/stage2.bin"
KERNEL_SKRN="$ARTIFACT_DIR/i386-floppy/kernel.skr"
USERLAND_DIR="$ROOT_DIR/src/userland/build/i386"

NASM_BIN="${NASM:-nasm}"
MKFS_FAT_BIN="${MKFS_FAT:-mkfs.fat}"
MCOPY_BIN="${MCOPY:-mcopy}"
MMD_BIN="${MMD:-mmd}"
MDIR_BIN="${MDIR:-mdir}"
DD_BIN="${DD:-dd}"
PERL_BIN="${PERL:-perl}"

STAGE2_LBA=1
RESERVED_SECTORS=80
MAX_STAGE2_SECTORS=65 # 0x7e00..0xffff, never overlap the SKRN at 0x10000
FLOPPY_SECTORS=2880
FAT_MIN_SECTORS=$((RESERVED_SECTORS + 14 + 2 + 1)) # Root directory, FAT copies and one data sector.
SWAP_KIB="${FLOPPY_SWAP_KIB:-0}"
if [[ ! "$SWAP_KIB" =~ ^[0-9]{1,4}$ ]]; then
  echo "FLOPPY_SWAP_KIB must be a nonnegative multiple of 4" >&2
  exit 1
fi
SWAP_KIB=$((10#$SWAP_KIB))
if (( SWAP_KIB % 4 != 0 || SWAP_KIB * 2 + 2 + FAT_MIN_SECTORS > FLOPPY_SECTORS )); then
  echo "FLOPPY_SWAP_KIB must be a multiple of 4 that leaves room for the FAT12 volume" >&2
  exit 1
fi

if [[ ! -f "$KERNEL_SKRN" ]]; then
  echo "Missing $KERNEL_SKRN"
  exit 1
fi

if ! command -v "$PERL_BIN" >/dev/null 2>&1; then
  echo "Missing perl"
  exit 1
fi

if [[ ! -d "$ROOTFS_SRC_DIR" ]]; then
  echo "Missing root filesystem source: $ROOTFS_SRC_DIR"
  exit 1
fi

mkdir -p "$STAGING_DIR" "$(dirname "$IMG")"
rm -rf "$ROOTFS_BUILD_DIR"

"$NASM_BIN" -f bin -I "$ROOT_DIR/src/boot/slb/" "$ROOT_DIR/src/boot/slb/platform/x86/bios/floppy/stage2.asm" -o "$STAGE2"

STAGE2_SIZE=$(stat -c '%s' "$STAGE2")
STAGE2_SECTORS=$(( (STAGE2_SIZE + 511) / 512 ))

if (( STAGE2_SECTORS > MAX_STAGE2_SECTORS )); then
  echo "stage2 too large: ${STAGE2_SECTORS} sectors (max ${MAX_STAGE2_SECTORS})"
  exit 1
fi

"$NASM_BIN" -f bin \
  -DSTAGE2_LBA="$STAGE2_LBA" \
  -DSTAGE2_SECTORS="$STAGE2_SECTORS" \
  -DRESERVED_SECTORS="$RESERVED_SECTORS" \
  "$ROOT_DIR/src/boot/slb/platform/x86/bios/floppy/stage1.asm" -o "$STAGE1"

python3 "$ROOT_DIR/tools/mkskrn.py" check --profile i386-floppy "$KERNEL_SKRN"

IMAGE_TMP="$(mktemp "${IMG}.XXXXXX")"
trap 'rm -f -- "$IMAGE_TMP"' EXIT

# Reserve sector 0 and the next 79 sectors for the bootloader. When swap
# is enabled, format the FAT volume short of the end of the physical disk.
FAT_SECTORS=$FLOPPY_SECTORS
if (( SWAP_KIB == 0 )); then
  truncate -s $((FAT_SECTORS * 512)) "$IMAGE_TMP"
  "$MKFS_FAT_BIN" -F 12 -R "$RESERVED_SECTORS" -n SYSTEM1 "$IMAGE_TMP"
else
  # Reserve a header and one padding sector in addition to the swap pages.
  FAT_SECTORS=$((FLOPPY_SECTORS - SWAP_KIB * 2 - 2))
  truncate -s $((FAT_SECTORS * 512)) "$IMAGE_TMP"
  "$MKFS_FAT_BIN" -a -F 12 -S 512 -s 1 -f 2 -r 224 -M 0xf0 -g 2/18 \
    -R "$RESERVED_SECTORS" -n SYSTEM1 "$IMAGE_TMP"
  # The native boot code uses the formatter's BPB, including its FAT and volume sizes.
  "$DD_BIN" if="$IMAGE_TMP" of="$STAGE1" bs=1 skip=11 seek=11 count=25 conv=notrunc status=none
fi

cp -a "$ROOTFS_SRC_DIR" "$ROOTFS_BUILD_DIR"
# Preserve credentials and hostname on ordinary image rebuilds. A clean
# removes the old image, intentionally starting a new installation.
if [[ -f "$IMG" ]]; then
  for name in authseed shadow hostname groups perms; do
    if "$MDIR_BIN" -i "$IMG" "::/etc/$name" >/dev/null 2>&1; then
      "$MCOPY_BIN" -o -i "$IMG" "::/etc/$name" "$ROOTFS_BUILD_DIR/etc/$name"
    fi
  done
fi
python3 "$ROOT_DIR/tools/mkauth.py" "$ROOTFS_BUILD_DIR"
find "$ROOTFS_BUILD_DIR" -type f -name '.gitkeep' -delete
mkdir -p "$ROOTFS_BUILD_DIR/bin" "$ROOTFS_BUILD_DIR/boot/modules"
for module in ${SMOD_MODULES:-com1 cmos}; do
  cp "$ARTIFACT_DIR/modules/i386/${module}.mod" "$ROOTFS_BUILD_DIR/boot/modules/"
done
source "$ROOT_DIR/tools/stage-userland.sh"
stage_userland "$ROOTFS_BUILD_DIR" "$USERLAND_DIR"
if [[ -d "$ROOTFS_BUILD_DIR/boot" ]]; then
  cp "$KERNEL_SKRN" "$ROOTFS_BUILD_DIR/boot/KERNEL.SKR"
  cp "$STAGE1" "$ROOTFS_BUILD_DIR/boot/STAGE1.BIN"
  cp "$STAGE2" "$ROOTFS_BUILD_DIR/boot/STAGE2.BIN"
fi

"$PERL_BIN" -e '
  use strict;
  use warnings;
  my ($src, $dst, $offset) = @ARGV;
  open my $in, q{<}, $src or die "open src: $!";
  open my $out, q{+<}, $dst or die "open dst: $!";
  binmode $in;
  binmode $out;
  seek $out, $offset, 0 or die "seek: $!";
  my $buf;
  while (read($in, $buf, 65536)) {
    print {$out} $buf or die "write: $!";
  }
' "$STAGE1" "$IMAGE_TMP" 0

"$PERL_BIN" -e '
  use strict;
  use warnings;
  my ($src, $dst, $offset) = @ARGV;
  open my $in, q{<}, $src or die "open src: $!";
  open my $out, q{+<}, $dst or die "open dst: $!";
  binmode $in;
  binmode $out;
  seek $out, $offset, 0 or die "seek: $!";
  my $buf;
  while (read($in, $buf, 65536)) {
    print {$out} $buf or die "write: $!";
  }
' "$STAGE2" "$IMAGE_TMP" $(( STAGE2_LBA * 512 ))

shopt -s nullglob dotglob
ROOTFS_ITEMS=("$ROOTFS_BUILD_DIR"/*)
filesystem_free_bytes() {
  LC_ALL=C "$MDIR_BIN" -i "$1" :: | awk '/bytes free/ {gsub(/[^0-9]/, ""); print; exit}'
}

# On overflow, stage the same files on a larger scratch FAT12 volume to
# measure the exact allocated file and subdirectory space in 512-byte clusters.
report_swap_shortfall() (
  local available="$1" scratch before after required
  scratch="$(mktemp)"
  trap 'rm -f -- "$scratch"' EXIT
  truncate -s $((4000 * 512)) "$scratch"
  "$MKFS_FAT_BIN" -a -F 12 -S 512 -s 1 -f 2 -r 224 -M 0xf0 -g 2/18 \
    -R "$RESERVED_SECTORS" -n SYSTEM1 "$scratch" >/dev/null
  before="$(filesystem_free_bytes "$scratch")"
  if "$MCOPY_BIN" -i "$scratch" -s "${ROOTFS_ITEMS[@]}" :: 2>/dev/null; then
    after="$(filesystem_free_bytes "$scratch")"
    if [[ -n "$available" && -n "$before" && -n "$after" ]]; then
      required=$((before - after))
      if (( required > available )); then
        echo "FAT12 contents need $((required - available)) more bytes with this swap reservation." >&2
      fi
    fi
  fi
)

if (( ${#ROOTFS_ITEMS[@]} > 0 )); then
  AVAILABLE_BYTES=""
  if (( SWAP_KIB != 0 )); then AVAILABLE_BYTES="$(filesystem_free_bytes "$IMAGE_TMP")"; fi
  if ! "$MCOPY_BIN" -i "$IMAGE_TMP" -s "${ROOTFS_ITEMS[@]}" ::; then
    echo "Root files do not fit or cannot be copied (FAT12 partition: $((FAT_SECTORS * 512)) bytes, swap payload: $((SWAP_KIB * 1024)) bytes)." >&2
    if (( SWAP_KIB != 0 )); then report_swap_shortfall "$AVAILABLE_BYTES"; fi
    LC_ALL=C "$MDIR_BIN" -i "$IMAGE_TMP" :: | tail -n 4 >&2
    exit 1
  fi
fi
shopt -u nullglob dotglob

if (( SWAP_KIB != 0 )); then
  python3 "$ROOT_DIR/tools/mkswap.py" floppy "$IMAGE_TMP" "$SWAP_KIB"
fi

# Build-time sanity checks for the persistent filesystem layout.
"$MDIR_BIN" -i "$IMAGE_TMP" ::/boot >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/root >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/boot/KERNEL.SKR >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/boot/slb/slb.cfg >/dev/null
if [[ "${WITH_SMU:-1}" == 1 ]]; then
"$MDIR_BIN" -i "$IMAGE_TMP" ::/bin/msh.prg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/bin/sh.prg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/bin/history.prg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/bin/adatext.prg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/bin/write.prg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/bin/clear.prg >/dev/null
fi
if [[ "${WITH_INIT:-1}" == 1 ]]; then
  "$MDIR_BIN" -i "$IMAGE_TMP" ::/sbin/init.prg >/dev/null
fi
"$MDIR_BIN" -i "$IMAGE_TMP" ::/etc/kernel.cfg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/etc/msh.cfg >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/etc/shells >/dev/null
"$MDIR_BIN" -i "$IMAGE_TMP" ::/etc/motd >/dev/null

echo "FAT12 partition: $((FAT_SECTORS * 512)) bytes, swap payload: $((SWAP_KIB * 1024)) bytes"
LC_ALL=C "$MDIR_BIN" -i "$IMAGE_TMP" :: | tail -n 2
if [[ -f "$IMG" ]]; then
  chmod --reference="$IMG" "$IMAGE_TMP"
else
  IMAGE_UMASK="$(umask)"
  chmod "$(printf '%o' "$((0666 & ~8#$IMAGE_UMASK))")" "$IMAGE_TMP"
fi
mv -f -- "$IMAGE_TMP" "$IMG"
echo "Created $IMG"
