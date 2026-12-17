"""Run boot, process, VM and disk tests on fresh images via serial Logon."""
import argparse
import os
import tempfile
import shutil
import pathlib
import selectors
import subprocess
import struct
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
        elif mode == "mount":
            start = cursor
            send(b"/sbin/mounttest.prg\r")
            until(b" > ", timeout=90)
            if b"MOUNT TEST PASS" not in log[start:cursor] or b"MOUNT EXEC PASS" not in log[start:cursor]:
                raise RuntimeError(f"{name}: mount test failed")
            send(b"mount /dev/ata0p1 /mnt/disk\r")
            until(b" > ")
            send(b"mount\r")
            until(b"ata0p1 /mnt/disk ro")
            until(b" > ")
            send(b"umount /mnt/disk\r")
            until(b" > ")
            start = cursor
            send(b"mount\r")
            until(b" > ")
            if b"ata0p1 /mnt/disk ro" in log[start:cursor]:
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


def mount_drive(tmp, arch):
    image = pathlib.Path(tmp) / "mount.img"
    sectors = 2880
    mbr = bytearray(512)
    mbr[510:512] = b"\x55\xaa"
    with image.open("xb") as disk:
        disk.truncate(8192 * 512)
        for index, start, data in ((0, 2048, b"Aa"), (2, 5120, b"Bb")):
            volume = pathlib.Path(tmp) / f"volume{index}.img"
            volume.write_bytes(bytes(sectors * 512))
            subprocess.run(["mkfs.fat", "-F", "12", str(volume)], check=True, stdout=subprocess.DEVNULL)
            content = pathlib.Path(tmp) / "text.txt"
            content.write_bytes(data)
            subprocess.run(["mcopy", "-i", str(volume), str(content), "::/text.txt"], check=True)
            if index == 0:
                echo = ROOT / "src/userland/build" / arch / "echo.prg"
                subprocess.run(["mcopy", "-i", str(volume), str(echo), "::/echo.prg"], check=True)
            mbr[446 + index * 16 + 4] = 0x01
            struct.pack_into("<II", mbr, 446 + index * 16 + 8, start, sectors)
            disk.seek(start * 512)
            disk.write(volume.read_bytes())
        # A primary partition with a BPB claiming sectors outside its extent.
        mbr[446 + 16 + 4] = 0x01
        struct.pack_into("<II", mbr, 446 + 16 + 8, 128, 100)
        bad_bpb = bytearray((pathlib.Path(tmp) / "volume0.img").read_bytes()[:512])
        disk.seek(128 * 512)
        disk.write(bad_bpb)
        disk.seek(0)
        disk.write(mbr)
    return ["-drive", f"file={image},format=raw,if=ide,index=0"]


def run_floppy(mode):
    with tempfile.TemporaryDirectory() as tmp:
        image = pathlib.Path(tmp) / "floppy.img"
        shutil.copyfile(IMAGES / "system1-img-32.img", image)
        name = "i386-floppy"
        if mode == "no-vga":
            subprocess.run(["mdel", "-i", str(image), "::/boot/modules/vga.mod"], check=True)
            name += "-no-vga"
        args = ["qemu-system-i386", "-m", "4M", "-drive",
                f"file={image},format=raw,if=floppy"]
        if mode == "vm":
            args += ["-boot", "a"] + swap_drives(tmp)
        elif mode == "disk":
            args += ["-boot", "a"] + partition_drive(tmp)
        elif mode == "mount":
            args += ["-boot", "a"] + mount_drive(tmp, "i386")
        run(name, args, mode)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--mode", choices=("boot", "process", "no-vga", "vm", "disk", "mount"), default="process")
    mode = parser.parse_args().mode
    if mode != "no-vga":
        for name, args in PROFILES:
            if mode == "vm":
                with tempfile.TemporaryDirectory() as tmp:
                    args = args.copy()
                    args[args.index("-m") + 1] = "16M"
                    run(name, args + ["-boot", "d"] + swap_drives(tmp), mode)
            elif mode == "disk":
                with tempfile.TemporaryDirectory() as tmp:
                    run(name, args + ["-boot", "d"] + partition_drive(tmp), mode)
            elif mode == "mount":
                with tempfile.TemporaryDirectory() as tmp:
                    run(name, args + ["-boot", "d"] + mount_drive(tmp, name), mode)
            else:
                run(name, args, mode)
    run_floppy(mode)
