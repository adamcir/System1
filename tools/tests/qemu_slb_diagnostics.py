"""Verify the SLB stage-two error popup on a deliberately broken SKRN."""
import json
import pathlib
import selectors
import shutil
import subprocess
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
IMAGE = ROOT / "build/artifacts/images/system1-img-32.img"


def check_popup(image, work):
    dump = work / "vga.bin"
    proc = subprocess.Popen(
        ["qemu-system-i386", "-m", "4M", "-boot", "a",
         "-drive", f"file={image},format=raw,if=floppy",
         "-display", "none", "-serial", "null", "-monitor", "none",
         "-qmp", "stdio", "-no-reboot"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, bufsize=0,
    )
    selector = selectors.DefaultSelector()
    selector.register(proc.stdout, selectors.EVENT_READ)

    def reply():
        if not selector.select(10):
            raise RuntimeError("SLB diagnostics QMP timeout")
        return json.loads(proc.stdout.readline())

    def command(execute, arguments=None):
        request = {"execute": execute}
        if arguments is not None:
            request["arguments"] = arguments
        proc.stdin.write((json.dumps(request) + "\n").encode())
        proc.stdin.flush()
        while True:
            result = reply()
            if "error" in result:
                raise RuntimeError(result["error"])
            if "return" in result:
                return result["return"]

    try:
        reply()
        command("qmp_capabilities")
        deadline = time.monotonic() + 60
        rows = []
        while time.monotonic() < deadline:
            command("human-monitor-command", {
                "command-line": f'pmemsave 0xb8000 4000 "{dump}"'
            })
            data = dump.read_bytes()
            rows = [data[i:i + 160:2].decode("cp437")
                    for i in range(0, 4000, 160)]
            if "BOOT FAILURE" in rows[1]:
                # Wait until the popup is completely drawn.
                if "Boot stopped" not in rows[6]:
                    time.sleep(0.1)
                    continue
                assert "Invalid SKRN kernel" in rows[3], rows
                assert "SKRN: checking signature" in "\n".join(rows[9:24]), rows
                assert "LBA:" in rows[24] and "BIOS AH:" in rows[24], rows
                assert data[(80 + 3) * 2 + 1] == 0x4f
                print("SLB corrupt SKRN popup PASS")
                return
            time.sleep(0.15)
        raise RuntimeError("No complete SLB failure popup:\n" + "\n".join(rows))
    finally:
        selector.close()
        if proc.poll() is None:
            proc.terminate()
        try:
            proc.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.communicate()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        work = pathlib.Path(temp)
        image = work / "broken.img"
        kernel = work / "kernel.skr"
        shutil.copyfile(IMAGE, image)
        subprocess.run(["mcopy", "-i", str(image), "::/BOOT/KERNEL.SKR", str(kernel)], check=True)
        data = bytearray(kernel.read_bytes())
        assert data[:4] == b"SKRN"
        data[0] = 0
        kernel.write_bytes(data)
        subprocess.run(["mcopy", "-o", "-i", str(image), str(kernel), "::/BOOT/KERNEL.SKR"], check=True)
        check_popup(image, work)
