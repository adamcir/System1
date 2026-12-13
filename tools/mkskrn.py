#!/usr/bin/env python3
"""Validate native SKRN v1 images and their optional Multiboot2 adapter."""
import argparse
import pathlib
import struct

HEADER = struct.Struct("<4sHHIIIIII")
PROFILES = {"i386": (1, 0x100000, 1),
            "x86_64": (2, 0x100000, 1),
            "i386-floppy": (1, 0x10000, 0)}

def parse(data, profile):
    if len(data) < HEADER.size:
        raise ValueError("truncated SKRN")
    magic, version, arch, header, size, memory, load, entry, flags = HEADER.unpack_from(data)
    if (magic, version, header) != (b"SKRN", 1, HEADER.size):
        raise ValueError("invalid SKRN magic/version/header")
    if (arch, load, flags) != PROFILES[profile]:
        raise ValueError("wrong SKRN profile")
    if not HEADER.size < size == len(data) <= memory or load + memory > 0xffffffff:
        raise ValueError("invalid SKRN image size")
    if not load + HEADER.size <= entry < load + size:
        raise ValueError("invalid SKRN entry")
    if not flags:
        if load + memory > 0x60000:
            raise ValueError("floppy kernel overlaps userspace")
    else:
        # Adapter is placed immediately after the native header by the linker.
        off = HEADER.size
        if len(data) < off + 64:
            raise ValueError("truncated Multiboot2 header")
        magic2, machine, length, checksum = struct.unpack_from("<4I", data, off)
        if (magic2, machine, length) != (0xe85250d6, 0, 64) or (magic2 + machine + length + checksum) & 0xffffffff:
            raise ValueError("invalid Multiboot2 header")
        if struct.unpack_from("<HH5I", data, off + 16) != (2, 0, 24, load + off, load, load + size, load + memory):
            raise ValueError("Multiboot2 address tag disagrees with SKRN")
        if struct.unpack_from("<HHII", data, off + 40) != (3, 0, 12, entry):
            raise ValueError("Multiboot2 entry tag disagrees with SKRN")
        if struct.unpack_from("<HHI", data, off + 56) != (0, 0, 8):
            raise ValueError("invalid Multiboot2 end tag")
    return {"size": size, "memory": memory, "load": load, "entry": entry}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["check"])
    parser.add_argument("--profile", required=True, choices=PROFILES)
    parser.add_argument("source", type=pathlib.Path)
    args = parser.parse_args()
    try:
        info = parse(args.source.read_bytes(), args.profile)
    except ValueError as exc:
        parser.error(str(exc))
    print("SKRN v1", args.profile, info)

if __name__ == "__main__":
    main()
