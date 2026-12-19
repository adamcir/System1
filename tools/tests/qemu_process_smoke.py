"""Run boot, process, VM and disk tests on fresh images via serial Logon."""
import argparse
import os
import tempfile
import shutil
import pathlib
import selectors
import subprocess
import struct
import re
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
IMAGES = ROOT / "build/artifacts/images"
PROFILES = (
    ("i386", ["qemu-system-i386", "-m", "32M", "-cdrom", str(IMAGES / "system1-iso-32.iso")]),
    ("x86_64", ["qemu-system-x86_64", "-m", "64M", "-cdrom", str(IMAGES / "system1-iso-x86_64.iso")]),
)

def run(name, args, mode):
    p = subprocess.Popen(args + ["-display", "none", "-serial", "stdio", "-monitor", "none",
                                  "-no-reboot"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT)
    log = bytearray()
    selector = selectors.DefaultSelector()
    selector.register(p.stdout, selectors.EVENT_READ)
    cursor = 0

    def until(marker, timeout=45):
        nonlocal cursor
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            pos = log.find(marker, cursor)
            if pos >= 0:
                cursor = pos + len(marker)
                return
            if p.poll() is not None:
                break
            if selector.select(0.25):
                data = os.read(p.stdout.fileno(), 4096)
                if not data:
                    break
                log.extend(data)
        raise RuntimeError(f"{name}: missing {marker!r}")

    def send(data):
        p.stdin.write(data)
        p.stdin.flush()

    try:
        until(b"System/1 Logon (ttyS0)")
        until(b"login: ")
        # No kernel or SMOD debug messages may precede the serial login.
        for marker in (b"INFO  ", b"PANIC kernel:", b"SMOD begin:", b"SMOD ready:", b"SMOD rejected:", b"System Init (SInit)"):
            if marker in log[:cursor]:
                raise RuntimeError(f"{name}: boot output leaked to ttyS0: {marker!r}")
        send(b"root\r")
        until(b" > ")
        if mode == "process":
            send(b"/sbin/proctest.prg\r")
            until(b"PROC TEST PASS")
        elif mode == "media":
            floppy = "fd1" if name == "i386-floppy" else "fd0"
            start = cursor
            send(b"ls -1 --color=never /dev\r")
            until(b" > ")
            devices = log[start:cursor].splitlines()
            for device in (b"ata0", b"ata0p1", b"cdr3", floppy.encode()):
                if device not in devices:
                    raise RuntimeError(f"{name}: missing custom device {device!r}")
            for device, mountpoint, marker in (
                ("ata0p1", "disk", b"DISK-FIXTURE"),
                ("cdr3", "cd", b"CD-FIXTURE"),
                (floppy, "floppy", b"FLOPPY-FIXTURE"),
            ):
                send(f"mount /dev/{device} /mnt/{mountpoint}\r".encode())
                until(b" > ")
                send(f"cat /mnt/{mountpoint}/nested/data.txt\r".encode())
                until(marker)
                until(b" > ")
            send(b"cat /etc/hostname\r")
            until(b"system1\r\n")
            until(b" > ")
            for mountpoint in ("floppy", "cd", "disk"):
                send(f"umount /mnt/{mountpoint}\r".encode())
                until(b" > ")
        elif mode == "editor":
            send(b"mount -w /dev/ata0p1 /mnt/disk\r")
            until(b" > ")
            send(b"adatext /mnt/disk/edit.txt\r")
            until(b"AdaText 0.2.0")
            until("┌".encode())
            send(b"hello")
            until(b"hello")
            send(b"\rworld")
            until(b"world")
            send(b"\x1b[H>")
            until(b">world")
            send(b"\x1b[F!")
            until(b">world!")
            send(b"\x17")  # Ctrl-W
            until(b"Find text")
            send(b"world\r")
            until(b"Match found")
            send(b"\x13")  # Ctrl-S
            until(b"File saved")
            send(b"\x18")  # Ctrl-X
            until(b" > ")
            send(b"cat /mnt/disk/edit.txt\r")
            until(b"hello")
            until(b">world!")
            until(b" > ")
            send(b"adatext /mnt/disk/edit.txt\r")
            until(b"AdaText 0.2.0")
            until(b">world!")
            send(b"Q")
            until(b"Qhello")
            send(b"\x18")
            until(b"Save changes?")
            send(b"n")
            until(b" > ")
            start = cursor
            send(b"cat /mnt/disk/edit.txt\r")
            until(b" > ")
            if b"hello\r\n>world!" not in log[start:cursor] or b"Qhello" in log[start:cursor]:
                raise RuntimeError(f"{name}: discard altered saved data")
            send(b"adatext\r")
            until(b"AdaText 0.2.0")
            until(b"[Untitled]")
            send(b"second")
            until(b"second")
            send(b"\x0f")  # Ctrl-O
            until(b"Write file as")
            send(b"/mnt/disk/other.txt\r")
            until(b"File saved")
            send(b"\x18")
            until(b" > ")
            send(b"cat /mnt/disk/other.txt\r")
            until(b"second")
            until(b" > ")
            send(b"umount /mnt/disk\r")
            until(b" > ")
        elif mode in ("write", "fat-write"):
            start = cursor
            send(b"/sbin/mounttest.prg rw\r")
            until(b" > ", timeout=180)
            if b"WRITE TEST PASS" not in log[start:cursor] or b"WRITE EXEC PASS" not in log[start:cursor]:
                raise RuntimeError(f"{name}: writable mount test failed")
            send(b"mount -w /dev/ata0p1 /mnt/disk\r")
            until(b" > ")
            send(b"mount\r")
            until(b"ata0p1 /mnt/disk rw " + (b"fat32" if mode == "fat-write" else b"fat12"))
            until(b" > ")
            send(b"umount /mnt/disk\r")
            until(b" > ")
        elif mode in ("mount", "fat"):
            start = cursor
            send(b"/sbin/mounttest.prg\r")
            until(b" > ", timeout=90)
            if b"MOUNT TEST PASS" not in log[start:cursor] or b"MOUNT EXEC PASS" not in log[start:cursor]:
                raise RuntimeError(f"{name}: mount test failed")
            send(b"mount /dev/ata0p1 /mnt/disk\r")
            until(b" > ")
            send(b"mount /dev/ata0p3 /mnt/disk2\r")
            until(b" > ")
            send(b"mount\r")
            until(b"ata0p1 /mnt/disk ro " + (b"fat32" if mode == "fat" else b"fat12"))
            until(b"ata0p3 /mnt/disk2 ro " + (b"fat16" if mode == "fat" else b"fat12"))
            until(b" > ")
            send(b"umount /mnt/disk2\r")
            until(b" > ")
            send(b"umount /mnt/disk\r")
            until(b" > ")
            start = cursor
            send(b"mount\r")
            until(b" > ")
            if b"ata0p1 /mnt/disk ro" in log[start:cursor] or b"ata0p3 /mnt/disk2 ro" in log[start:cursor]:
                raise RuntimeError(f"{name}: mount remained active")
        elif mode == "disk":
            start = cursor
            send(b"cat /proc/partitions\r")
            until(b" > ")
            listing = log[start:cursor].splitlines()
            for entry in (b"ata0 4096", b"ata0p1 2", b"ata0p3 4"):
                if entry not in listing:
                    raise RuntimeError(f"{name}: missing partition {entry!r}")
            send(b"stat /dev/ata0p1\r")
            until(b"Type: block device")
            until(b"Size: 1024 bytes")
            until(b" > ")
            send(b"write /dev/ata0p1 refused\r")
            until(b"write: cannot open ")
            until(b" > ")
            start = cursor
            send(b"cat /dev/ata0p1\r")
            until(b" > ")
            data = log[start:cursor]
            if b"A" * 512 + b"B" * 512 not in data or b"OUTSIDE_PARTITION" in data:
                raise RuntimeError(f"{name}: partition read or bounds incorrect")
        elif mode == "vm":
            send(b"/sbin/vmtest.prg\r")
            start = cursor
            until(b" > ", timeout=180)
            if b"VM TEST PASS" not in log[start:cursor]:
                raise RuntimeError(f"{name}: VM test failed")
            send(b"swapstat\r")
            until(b"ata1")
            until(b" > ")
            send(b"swapoff ata1\r")
            until(b"swapoff: OK")
            until(b" > ")
            send(b"swapstat\r")
            until(b"No active swap.")
            until(b" > ")
            if name == "i386-floppy":
                send(b"rm /sbin/vmtest.prg\r")
                until(b" > ")
                send(b"stat /sbin/vmtest.prg\r")
                until(b"stat: cannot stat ")
                until(b"/sbin/vmtest.prg")
        else:
            start = cursor
            send(b"cat /proc/modules\r")
            until(b" > ")
            listing = log[start:cursor]
            for module in (b"com1.mod", b"cmos.mod", b"picpit.mod", b"ps2.mod", b"fdc.mod", b"vga.mod"):
                if mode == "no-vga" and module == b"vga.mod":
                    if module in listing:
                        raise RuntimeError(f"{name}: VGA module still active after removal")
                elif module not in listing:
                    raise RuntimeError(f"{name}: missing active module {module!r}")
            start = cursor
            send(b"ls -1 --color=never /dev\r")
            until(b" > ")
            devices = log[start:cursor].splitlines()
            if b"ttyS0" not in devices:
                raise RuntimeError(f"{name}: /dev listing missing ttyS0")
            has_vga = b"vga0" in devices
            if has_vga != (mode != "no-vga"):
                raise RuntimeError(f"{name}: unexpected /dev/vga0 presence: {has_vga}")
            send(b"cat /proc/uptime\r")
            until(b" > ")
        print(name, "PASS")
    finally:
        print(log.decode("utf-8", errors="replace"))
        selector.close()
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()

def swap_drives(tmp):
    args = []
    for index in range(2):
        image = pathlib.Path(tmp) / f"swap{index}.img"
        subprocess.run(["python3", str(ROOT / "tools/mkswap.py"), "device",
                        str(image), "8192"], check=True)
        args += ["-drive", f"file={image},format=raw,if=ide,index={index}"]
    return args


def partition_drive(tmp):
    image = pathlib.Path(tmp) / "partition.img"
    mbr = bytearray(512)
    mbr[510:512] = b"\x55\xaa"
    for index, start, count in ((0, 2048, 2), (2, 3072, 4)):
        mbr[446 + index * 16 + 4] = 0x06
        struct.pack_into("<II", mbr, 446 + index * 16 + 8, start, count)
    with image.open("xb") as disk:
        disk.write(mbr)
        disk.truncate(4096 * 512)
        disk.seek(2048 * 512)
        disk.write(b"A" * 512 + b"B" * 512 + b"OUTSIDE_PARTITION")
    return ["-drive", f"file={image},format=raw,if=ide,index=0"]


def fragment_file(volume, bits):
    # Relocate the middle cluster of the three-cluster file to a distant free
    # cluster, keeping both FAT copies consistent until the active-FAT test.
    output = subprocess.check_output(["mshowfat", "-i", str(volume), "::/subdir/long data.bin"], text=True)
    match = re.search(r"<(\d+)-(\d+)>", output)
    if not match or int(match[2]) != int(match[1]) + 2:
        raise RuntimeError(f"unexpected file allocation: {output}")
    first = int(match[1])
    if bits == 32 and first <= 65535:
        raise RuntimeError("FAT32 test file did not reach a high cluster")
    with volume.open("r+b") as file:
        bpb = file.read(512)
        reserved = struct.unpack_from("<H", bpb, 14)[0]
        fats = bpb[16]
        root_entries = struct.unpack_from("<H", bpb, 17)[0]
        total = struct.unpack_from("<H", bpb, 19)[0] or struct.unpack_from("<I", bpb, 32)[0]
        fat_sectors = struct.unpack_from("<H", bpb, 22)[0] or struct.unpack_from("<I", bpb, 36)[0]
        data_lba = reserved + fats * fat_sectors + (root_entries * 32 + 511) // 512
        assert bpb[13] == 1
        remote = total - data_lba - 16
        width = bits // 8
        fmt = "<H" if bits == 16 else "<I"
        file.seek(reserved * 512 + remote * width)
        if struct.unpack(fmt, file.read(width))[0] != 0:
            raise RuntimeError("fragmentation target is not free")
        file.seek((data_lba + first + 1 - 2) * 512)
        middle = file.read(512)
        file.seek((data_lba + remote - 2) * 512)
        file.write(middle)
        for copy in range(fats):
            fat_start = (reserved + copy * fat_sectors) * 512
            for cluster, next_cluster in ((first, remote), (remote, first + 2), (first + 1, 0)):
                file.seek(fat_start + cluster * width)
                file.write(struct.pack(fmt, next_cluster))


def mount_drive(tmp, arch, mixed=False, writable=False):
    image = pathlib.Path(tmp) / "mount.img"
    # FAT32 needs at least 65525 data clusters; use 512-byte clusters.
    volumes = ((0, 2048, 131072, 32, b"Aa"), (2, 135168, 32768, 16, b"Bb")) if mixed else (
        (0, 2048, 2880, 12, b"Aa"), (2, 5120, 2880, 12, b"Bb"))
    mbr = bytearray(512)
    mbr[510:512] = b"\x55\xaa"
    with image.open("xb") as disk:
        disk.truncate(max(start + sectors for _, start, sectors, _, _ in volumes) * 512)
        for index, start, sectors, bits, data in volumes:
            volume = pathlib.Path(tmp) / f"volume{index}.img"
            with volume.open("xb") as file:
                file.truncate(sectors * 512)
            subprocess.run(["mkfs.fat", "-F", str(bits), "-s", "1", str(volume)],
                           check=True, stdout=subprocess.DEVNULL)
            if bits == 32:
                # Force later file and directory clusters above 65535 and the
                # root directory to extend beyond its first cluster.
                filler = pathlib.Path(tmp) / "filler.bin"
                with filler.open("wb") as file:
                    file.truncate(34 * 1024 * 1024)
                subprocess.run(["mcopy", "-i", str(volume), str(filler), "::/filler.bin"], check=True)
                empty = pathlib.Path(tmp) / "empty"
                empty.touch()
                for n in range(16):
                    subprocess.run(["mcopy", "-i", str(volume), str(empty), f"::/F{n:02}.TXT"], check=True)
            content = pathlib.Path(tmp) / "text.txt"
            content.write_bytes(data)
            subprocess.run(["mcopy", "-i", str(volume), str(content), "::/text.txt"], check=True)
            subprocess.run(["mmd", "-i", str(volume), "::/subdir"], check=True)
            chained = pathlib.Path(tmp) / "long data.bin"
            chained.write_bytes(b"A" * 512 + b"B" * 512 + b"C" * 512)
            subprocess.run(["mcopy", "-i", str(volume), str(chained), "::/subdir/long data.bin"], check=True)
            if mixed:
                fragment_file(volume, bits)
            if index == 0:
                echo = ROOT / "src/userland/build" / arch / "echo.prg"
                subprocess.run(["mcopy", "-i", str(volume), str(echo), "::/echo.prg"], check=True)
            if bits == 32 and not writable:
                # Select FAT copy 1 and invalidate copy 0. A reader must honor
                # the active FAT flag instead of silently using the first FAT.
                with volume.open("r+b") as file:
                    bpb = file.read(512)
                    reserved = struct.unpack_from("<H", bpb, 14)[0]
                    fat_sectors = struct.unpack_from("<I", bpb, 36)[0]
                    file.seek(40)
                    file.write(struct.pack("<H", 0x81))
                    file.seek(reserved * 512)
                    file.write(bytes(fat_sectors * 512))
            mbr[446 + index * 16 + 4] = {12: 0x01, 16: 0x06, 32: 0x0c}[bits]
            struct.pack_into("<II", mbr, 446 + index * 16 + 8, start, sectors)
            disk.seek(start * 512)
            with volume.open("rb") as file:
                shutil.copyfileobj(file, disk, 1024 * 1024)
        mbr[446 + 16 + 4] = 0x01
        struct.pack_into("<II", mbr, 446 + 16 + 8, 128, 100)
        disk.seek(128 * 512)
        if writable:
            # Leave less than 6 KiB free so a replacement fails after
            # allocating part of the new chain. The old file must survive.
            tiny = pathlib.Path(tmp) / "tiny.img"
            with tiny.open("xb") as file:
                file.truncate(100 * 512)
            subprocess.run(["mkfs.fat", "-F", "12", "-s", "1", str(tiny)], check=True, stdout=subprocess.DEVNULL)
            filler = pathlib.Path(tmp) / "tinyfill.bin"
            filler.write_bytes(bytes(28000))
            small = pathlib.Path(tmp) / "small.txt"
            small.write_bytes(b"old")
            subprocess.run(["mcopy", "-i", str(tiny), str(filler), "::/fill.bin"], check=True)
            subprocess.run(["mcopy", "-i", str(tiny), str(small), "::/small.txt"], check=True)
            disk.write(tiny.read_bytes())
        else:
            # BPB claiming sectors outside its partition extent.
            with (pathlib.Path(tmp) / "volume0.img").open("rb") as volume:
                disk.write(volume.read(512))
        disk.seek(0)
        disk.write(mbr)
    return ["-drive", f"file={image},format=raw,if=ide,index=0"]


def check_written_disk(tmp):
    image = pathlib.Path(tmp) / "mount.img"
    expected = bytearray(i % 251 for i in range(6144))
    expected[255] = ord("Z")
    expected.extend(bytes(7000 - len(expected)))
    expected.extend(b"XY")
    with image.open("rb") as disk:
        mbr = disk.read(512)
        for index in (0, 1, 2):
            start, count = struct.unpack_from("<II", mbr, 446 + index * 16 + 8)
            volume = pathlib.Path(tmp) / f"verified{index}.img"
            disk.seek(start * 512)
            with volume.open("wb") as file:
                remaining = count * 512
                while remaining:
                    data = disk.read(min(remaining, 1024 * 1024))
                    if not data:
                        raise RuntimeError("truncated disk image")
                    file.write(data)
                    remaining -= len(data)
            subprocess.run(["fsck.fat", "-n", str(volume)], check=True)
            extracted = pathlib.Path(tmp) / f"keep{index}.bin"
            source = "::/small.txt" if index == 1 else "::/keep.bin"
            subprocess.run(["mcopy", "-i", str(volume), source, str(extracted)], check=True)
            if extracted.read_bytes() != (b"old" if index == 1 else expected):
                raise RuntimeError("persisted file differs on host")


def custom_media(tmp, floppy_index):
    source = pathlib.Path(tmp) / "sources"
    output = pathlib.Path(tmp) / "media"
    for name in ("disk", "cd", "floppy"):
        folder = source / name / "nested"
        folder.mkdir(parents=True)
        (folder / "data.txt").write_text(name.upper() + "-FIXTURE")
    subprocess.run(["python3", str(ROOT / "tools/mkmedia.py"), str(source), str(output)],
                   check=True)
    return ["-drive", f"file={output / 'disk.img'},format=raw,if=ide,index=0",
            "-drive", f"file={output / 'cd.iso'},format=raw,if=ide,index=3,media=cdrom,readonly=on",
            "-drive", f"file={output / 'floppy.img'},format=raw,if=floppy,index={floppy_index}"]


def run_floppy(mode):
    with tempfile.TemporaryDirectory() as tmp:
        image = pathlib.Path(tmp) / "floppy.img"
        shutil.copyfile(IMAGES / "system1-img-32.img", image)
        name = "i386-floppy"
        if mode == "no-vga":
            subprocess.run(["mdel", "-i", str(image), "::/boot/modules/vga.mod"], check=True)
            name += "-no-vga"
        args = ["qemu-system-i386", "-m", os.environ.get("SYSTEM1_FLOPPY_RAM", "8M"), "-drive",
                f"file={image},format=raw,if=floppy"]
        if mode == "media":
            args += ["-boot", "a"] + custom_media(tmp, 1)
        elif mode == "vm":
            args += ["-boot", "a"] + swap_drives(tmp)
        elif mode == "disk":
            args += ["-boot", "a"] + partition_drive(tmp)
        elif mode in ("mount", "fat", "write", "fat-write", "editor"):
            args += ["-boot", "a"] + mount_drive(tmp, "i386", mode in ("fat", "fat-write"), mode in ("write", "fat-write"))
        run(name, args, mode)
        if mode in ("write", "fat-write"):
            check_written_disk(tmp)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--mode", choices=("boot", "process", "no-vga", "vm", "disk", "mount", "fat", "write", "fat-write", "editor", "media"), default="process")
    mode = parser.parse_args().mode
    if mode != "no-vga":
        for name, args in PROFILES:
            if mode == "media":
                with tempfile.TemporaryDirectory() as tmp:
                    run(name, args + ["-boot", "d"] + custom_media(tmp, 0), mode)
            elif mode == "vm":
                with tempfile.TemporaryDirectory() as tmp:
                    args = args.copy()
                    args[args.index("-m") + 1] = "16M"
                    run(name, args + ["-boot", "d"] + swap_drives(tmp), mode)
            elif mode == "disk":
                with tempfile.TemporaryDirectory() as tmp:
                    run(name, args + ["-boot", "d"] + partition_drive(tmp), mode)
            elif mode in ("mount", "fat", "write", "fat-write", "editor"):
                with tempfile.TemporaryDirectory() as tmp:
                    run(name, args + ["-boot", "d"] + mount_drive(tmp, name, mode in ("fat", "fat-write"), mode in ("write", "fat-write")), mode)
                    if mode in ("write", "fat-write"):
                        check_written_disk(tmp)
            else:
                run(name, args, mode)
    run_floppy(mode)
