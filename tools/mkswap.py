#!/usr/bin/env python3
"""Prepare System/1 swap in a new disk image or a reserved floppy tail."""
import argparse
import pathlib
import struct
import sys

SECTOR_SIZE = 512
PAGE_SIZE = 4096
FLOPPY_SECTORS = 2880
FLOPPY_BYTES = FLOPPY_SECTORS * SECTOR_SIZE
MAGIC = b"S1SWAP1\0"
HEADER = struct.Struct("<8sI")
ATA28_SECTORS = 1 << 28


def header(page_count):
    if not 0 < page_count <= (ATA28_SECTORS - 1) // (PAGE_SIZE // SECTOR_SIZE):
        raise ValueError("invalid swap page count")
    return HEADER.pack(MAGIC, page_count).ljust(SECTOR_SIZE, b"\0")


def create_device(image, page_count):
    sector = header(page_count)
    with image.open("xb") as file:
        file.write(sector)
        file.truncate(SECTOR_SIZE + page_count * PAGE_SIZE)


def finish_floppy(image, page_count):
    sector = header(page_count)
    size = image.stat().st_size
    with image.open("r+b") as file:
        boot = file.read(SECTOR_SIZE)
        if len(boot) != SECTOR_SIZE or boot[510:] != b"\x55\xaa":
            raise ValueError("missing floppy boot sector")
        bps = struct.unpack_from("<H", boot, 11)[0]
        sectors = struct.unpack_from("<H", boot, 19)[0]
        if (bps != SECTOR_SIZE or size != sectors * SECTOR_SIZE
                or size + SECTOR_SIZE + page_count * PAGE_SIZE > FLOPPY_BYTES):
            raise ValueError("FAT12 volume and swap do not fit on the floppy")
        file.seek(size)
        file.write(sector)
        file.truncate(FLOPPY_BYTES)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("device", "floppy"))
    parser.add_argument("image", type=pathlib.Path)
    parser.add_argument("kib", type=int, help="swap capacity in KiB, a multiple of 4")
    args = parser.parse_args()
    if args.kib <= 0 or args.kib % 4:
        parser.error("swap capacity must be a positive multiple of 4 KiB")
    try:
        action = create_device if args.target == "device" else finish_floppy
        action(args.image, args.kib // 4)
    except (ValueError, OSError) as exc:
        sys.exit(f"mkswap: {exc}")


if __name__ == "__main__":
    main()
