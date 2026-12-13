"""Run optional process test on fresh images via the serial Logon."""
import os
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

def run(name, args):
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
        until(b"login: ")
        send(b"root\r")
        until(b" > ")
        send(b"/sbin/proctest.prg\r")
        until(b"PROC TEST PASS")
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
    for name, args in PROFILES:
        run(name, args)
