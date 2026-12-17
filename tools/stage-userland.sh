#!/usr/bin/env bash
# Called only with a freshly copied staging filesystem, never the source tree.
stage_userland() {
  local stage="$1" programs="$2" file name
  mkdir -p "$stage/bin" "$stage/sbin" "$stage/mnt/disk" "$stage/mnt/disk2" "$stage/mnt/cd" "$stage/mnt/floppy"
  if [[ "${WITH_SMU:-1}" == 1 ]]; then
    for file in "$programs"/*.prg; do
      name="${file##*/}"
      case "$name" in init.prg|proctest.prg|vmtest.prg|mounttest.prg) continue ;; esac
      cp "$file" "$stage/bin/"
    done
  else
    rm -rf "$stage/bin"
    mkdir -p "$stage/bin"
  fi
  rm -f "$stage/bin/init.prg" "$stage/bin/proctest.prg" "$stage/sbin/init.prg" "$stage/sbin/proctest.prg"
  rm -f "$stage/bin/vmtest.prg" "$stage/sbin/vmtest.prg" "$stage/bin/mounttest.prg" "$stage/sbin/mounttest.prg"
  if [[ "${WITH_INIT:-1}" == 1 ]]; then
    cp "$programs/init.prg" "$stage/sbin/"
  fi
  if [[ "${WITH_TESTS:-0}" == 1 ]]; then
    cp "$programs/proctest.prg" "$programs/mounttest.prg" "$stage/sbin/"
    if [[ "${SPRG_VERSION:-2}" == 2 ]]; then
      cp "$programs/vmtest.prg" "$stage/sbin/"
    fi
  fi
  if [[ "${PANIC_TEST:-0}" == 1 ]]; then
    cp "$programs/bomb.prg" "$stage/sbin/panic.prg"
    # Change only the staged configuration, never the source or normal image.
    printf "version=2\ninit=/sbin/panic.prg\n" > "$stage/etc/kernel.cfg"
  fi
}
