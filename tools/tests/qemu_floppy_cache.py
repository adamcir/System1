"""Boot the cached floppy profile, verify RAM-only reads and persistent writes.

Requires QEMU, mtools, and make img-32 WITH_TESTS=1. The original image is never changed.
"""
import json
import os
import pathlib
import select
import shutil
import struct
import subprocess
import tempfile
import time

IMAGE = pathlib.Path(__file__).resolve().parents[2] / "build/artifacts/images/system1-img-32.img"


def check_cache(work, cached=True):
    disk = work / "disk.img"
    shutil.copyfile(IMAGE, disk)
    serial = work / "serial"
    os.mkfifo(str(serial) + ".in")
    os.mkfifo(str(serial) + ".out")
    read_fd = os.open(str(serial) + ".out", os.O_RDWR | os.O_NONBLOCK)
    write_fd = os.open(str(serial) + ".in", os.O_RDWR | os.O_NONBLOCK)
    proc = subprocess.Popen(
        ["qemu-system-i386", "-m", "8M" if cached else "4M", "-boot", "a",
         "-drive", f"file={disk},format=raw,if=floppy",
         "-display", "none", "-monitor", "none", "-serial", f"pipe:{serial}",
         "-qmp", "stdio", "-no-reboot"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, bufsize=0,
    )
    pending = bytearray()

    def reply():
        if not select.select([proc.stdout], [], [], 10)[0]:
            raise RuntimeError("QMP timeout")
        return json.loads(proc.stdout.readline())

    def command(execute, arguments=None):
        request = {"execute": execute}
        if arguments is not None:
            request["arguments"] = arguments
        proc.stdin.write((json.dumps(request) + "\n").encode())
        proc.stdin.flush()
        while True:
            result = reply()
            if "return" in result:
                return result["return"]
            if "error" in result:
                raise RuntimeError(result["error"])

    def until(marker):
        deadline = time.monotonic() + 60
        while marker not in pending:
            if time.monotonic() >= deadline or proc.poll() is not None:
                raise RuntimeError(f"No {marker!r}: {pending[-2000:]!r}")
            if select.select([read_fd], [], [], 0.25)[0]:
                pending.extend(os.read(read_fd, 8192))
        end = pending.index(marker) + len(marker)
        result = bytes(pending[:end])
        del pending[:end]
        return result

    def send(text):
        os.write(write_fd, text + b"\r")
        return until(b" > ")

    def dor():
        value = command("human-monitor-command", {"command-line": "i /b 0x3f2"})
        return int(value.strip().split()[-1], 16)

    try:
        reply()
        command("qmp_capabilities")
        until(b"login: ")
        send(b"root")
        dump = work / "boot.bin"
        command("human-monitor-command", {"command-line": f'pmemsave 0x90000 48 "{dump}"'})
        info = struct.unpack("<12I", dump.read_bytes())
        if not cached:
            assert info[10] == 0, info  # no partial RAM snapshot
            modules = send(b"cat /proc/modules")
            for name in (b"com1.mod", b"vga.mod", b"fdc.mod", b"ps2.mod"):
                assert name + b"\r\n" in modules, modules
            assert b"system1\r\n" in send(b"cat /etc/hostname")
            command("quit")
            proc.wait(timeout=10)
            print("FLOPPY 4 MiB STREAMING BOOT PASS")
            return
        assert info[10] == 0x100000, info  # SLB passed a complete snapshot
        assert dor() & 0xF0 == 0, "Motor running after cached boot"
        assert b"msh.prg" in send(b"ls -1 --color=never /bin")
        assert b"system1\r\n" in send(b"cat /etc/hostname")
        assert b"system1\r\n" in send(b"cat /etc/hostna\t")
        assert dor() & 0xF0 == 0, "Cached reads woke the physical motor"

        # SIGINT must stop a CPU-only process as well as a sleeping syscall,
        # without killing the login shell or leaking Ctrl+C into its prompt.
        os.write(write_fd, b"/sbin/proctest.prg spin\r")
        until(b"SPIN READY")
        os.write(write_fd, b"\x03")
        result = until(b" > ")
        assert b"^C" in result, result
        os.write(write_fd, b"sleep 60\r")
        time.sleep(0.5)
        os.write(write_fd, b"\x03")
        assert b"^C" in until(b" > ")
        assert b"PROC TEST PASS" in send(b"/sbin/proctest.prg")

        # PS/2 (local VGA) has its own foreground job. VGA Ctrl+C must
        # not cancel the serial command, and vice versa.
        def vga_text():
            screen = work / "vga.bin"
            command("human-monitor-command", {"command-line": f'pmemsave 0xb8000 4000 "{screen}"'})
            data = screen.read_bytes()
            return "\n".join(data[i:i+160:2].decode("cp437").rstrip()
                             for i in range(0, 4000, 160))
        def vga_until(marker):
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                screen = vga_text()
                if marker in screen:
                    return screen
                time.sleep(0.1)
            raise RuntimeError(f"No VGA {marker!r}: {screen}")
        def key(*codes):
            command("send-key", {"keys": [{"type": "qcode", "data": k} for k in codes],
                                 "hold-time": 35})
            time.sleep(0.07)
        def type_vga(line):
            for ch in line:
                key("spc" if ch == " " else ch)
            key("ret")

        vga_until("login:")
        type_vga("root")
        vga_until("root@system1")
        type_vga("sleep 60")
        time.sleep(0.4)
        os.write(write_fd, b"/sbin/proctest.prg spin\r")
        until(b"SPIN READY")
        key("ctrl", "c")
        vga_until("^C")
        # No serial prompt until it receives its own interrupt.
        time.sleep(0.3)
        if select.select([read_fd], [], [], 0)[0]:
            pending.extend(os.read(read_fd, 8192))
        assert b" > " not in pending, pending
        os.write(write_fd, b"\x03")
        assert b"^C" in until(b" > ")
        assert b"cache" in send(b"echo cache")

        # Write-through and invalidation: a subsequent cached lookup/read
        # must observe the newly created file, and the disk must contain it.
        result = send(b"write /root/cache.txt cache-ok")
        assert b"cannot open" not in result, result
        assert b"cache-ok" in send(b"cat /root/cache.txt")
        assert dor() & 0x10, "Physical write did not start drive A"
        time.sleep(3)
        assert dor() & 0xF0 == 0, "Motor did not stop after idle timeout"
        command("quit")
        proc.wait(timeout=10)
        data = subprocess.check_output(["mtype", "-i", str(disk), "::/root/cache.txt"])
        assert b"cache-ok" in data, data
        print("FLOPPY CACHE / TAB / WRITE-THROUGH / MOTOR IDLE / CTRL+C PASS")
    finally:
        os.close(read_fd)
        os.close(write_fd)
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        check_cache(pathlib.Path(temp))
    with tempfile.TemporaryDirectory() as temp:
        check_cache(pathlib.Path(temp), cached=False)
