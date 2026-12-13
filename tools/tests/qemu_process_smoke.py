"""Run optional process test on fresh images via the serial Logon."""
import argparse
import os
import tempfile
import shutil
import pathlib
import selectors
import subprocess
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
IMAGES = ROOT / "build/artifacts/images"
PROFILES = (
    ("i386", ["qemu-system-i386", "-m", "32M", "-cdrom", str(IMAGES / "system1-iso-32.iso")]),
    ("x86_64", ["qemu-system-x86_64", "-m", "64M", "-cdrom", str(IMAGES / "system1-iso-x86_64.iso")]),
    ("i386-floppy", ["qemu-system-i386", "-m", "4M", "-drive",
                     "file=" + str(IMAGES / "system1-img-32.img") + ",format=raw,if=floppy,snapshot=on"]),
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

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--mode", choices=("boot", "process", "no-vga"), default="process")
    mode = parser.parse_args().mode
    if mode == "no-vga":
        with tempfile.TemporaryDirectory() as tmp:
            image = pathlib.Path(tmp) / "no-vga.img"
            shutil.copyfile(IMAGES / "system1-img-32.img", image)
            subprocess.run(["mdel", "-i", str(image), "::/boot/modules/vga.mod"], check=True)
            run("i386-floppy-no-vga", ["qemu-system-i386", "-m", "4M", "-drive",
                "file=" + str(image) + ",format=raw,if=floppy,snapshot=on"], mode)
    else:
        for name, args in PROFILES:
            run(name, args, mode)
