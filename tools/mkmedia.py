#!/usr/bin/env python3
"""Build data media from local directories, without modifying their contents."""
import argparse
import pathlib
import shutil
import struct
import subprocess
import tempfile


def run(*args):
    subprocess.run(args, check=True)


def populate_fat(image, source, work):
    stage = work / source.name
    shutil.copytree(source, stage, ignore=shutil.ignore_patterns(".gitkeep"))
    for entry in sorted(stage.iterdir()):
        run("mcopy", "-s", "-i", str(image), str(entry), "::/")


def build(source, output, disk_mib):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        work = pathlib.Path(temp)
        floppy = work / "floppy.img"
        with floppy.open("wb") as file:
            file.truncate(1440 * 1024)
        run("mkfs.fat", "-F", "12", "-n", "CUSTOMFD", str(floppy))
        populate_fat(floppy, source / "floppy", work)

        # A primary FAT16 partition beginning at LBA 2048.
        partition = work / "partition.img"
        sectors = disk_mib * 2048 - 2048
        with partition.open("wb") as file:
            file.truncate(sectors * 512)
        run("mkfs.fat", "-F", "16", "-n", "CUSTOMDISK", "-h", "2048", str(partition))
        populate_fat(partition, source / "disk", work)
        disk = work / "disk.img"
        mbr = bytearray(512)
        struct.pack_into("<B3sB3sII", mbr, 446, 0, b"\xfe\xff\xff",
                         0x06, b"\xfe\xff\xff", 2048, sectors)
        mbr[510:512] = b"\x55\xaa"
        with disk.open("wb") as file:
            file.write(mbr)
            file.seek(2048 * 512)
            with partition.open("rb") as data:
                shutil.copyfileobj(data, file)

        cd = work / "cd.iso"
        stage = work / "cd"
        shutil.copytree(source / "cd", stage, ignore=shutil.ignore_patterns(".gitkeep"))
        run("xorriso", "-as", "mkisofs", "-R", "-V", "CUSTOMCD",
            "-o", str(cd), str(stage))

        for image in (disk, cd, floppy):
            image.replace(output / image.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--disk-mib", type=int, default=32)
    args = parser.parse_args()
    if not 16 <= args.disk_mib <= 2048:
        parser.error("--disk-mib must be between 16 and 2048")
    build(args.source, args.output, args.disk_mib)
