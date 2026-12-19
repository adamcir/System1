"""Verify native VGA cells, attributes and PS/2 editing in QEMU."""
import argparse
import json
import pathlib
import shutil
import selectors
import subprocess
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
IMAGES = ROOT / "build/artifacts/images"


def run(name, args, screenshot=None):
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        cells = tmp / "vga.bin"
        p = subprocess.Popen(args + ["-display", "none", "-serial", "null", "-monitor", "none",
                                     "-qmp", "stdio", "-no-reboot"], stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
        selector = selectors.DefaultSelector()
        selector.register(p.stdout, selectors.EVENT_READ)
        try:
            def read_reply():
                if not selector.select(10):
                    raise RuntimeError(f"{name}: QMP timeout")
                line = p.stdout.readline()
                if not line:
                    raise RuntimeError(f"{name}: QMP closed")
                return json.loads(line)

            read_reply()  # QMP greeting

            def command(execute, arguments=None):
                request = {"execute": execute}
                if arguments is not None:
                    request["arguments"] = arguments
                p.stdin.write((json.dumps(request) + "\n").encode())
                p.stdin.flush()
                while True:
                    reply = read_reply()
                    if "error" in reply:
                        raise RuntimeError(f"{name}: {reply['error']}")
                    if "return" in reply:
                        return reply["return"]

            command("qmp_capabilities")

            def snapshot():
                command("human-monitor-command", {"command-line": f'pmemsave 0xb8000 4000 "{cells}"'})
                data = cells.read_bytes()
                if len(data) != 4000:
                    raise RuntimeError(f"{name}: invalid VGA dump")
                rows = [data[i:i + 160:2].decode("cp437") for i in range(0, 4000, 160)]
                return data, rows

            def until(marker, timeout=45):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    data, rows = snapshot()
                    if any(marker in row for row in rows):
                        return data, rows
                    if p.poll() is not None:
                        break
                    time.sleep(0.1)
                print("\n".join(rows))
                raise RuntimeError(f"{name}: missing VGA text {marker!r}")

            def key(*codes):
                command("send-key", {"keys": [{"type": "qcode", "data": code} for code in codes], "hold-time": 35})
                time.sleep(0.07)

            def type_text(text):
                for ch in text:
                    key("spc" if ch == " " else ch)

            until("login:")
            type_text("root")
            key("ret")
            until("root@system1")
            type_text("adatext")
            key("ret")
            data, rows = until("AdaText 0.2.0")
            # The driver must write real CP437 box corners and color attributes.
            if data[160] != 218 or data[160 + 158] != 191 or (data[1] >> 4) != 1:
                raise RuntimeError(f"{name}: VGA frame glyphs/colors incorrect")
            type_text("hello")
            until("hello")
            key("ret")
            type_text("world")
            until("world")
            key("home")
            key("x")
            until("xworld")
            key("end")
            key("backspace")
            until("xworl ")
            data, rows = snapshot()
            if rows[2][7:12] != "hello" or rows[3][7:13] != "xworl ":
                raise RuntimeError(f"{name}: edited text layout incorrect\n" + "\n".join(rows))
            key("ctrl", "t")
            until("CP437 symbols")
            key("right")
            key("ret")
            data, rows = until("xworlü")
            if data[(3 * 80 + 12) * 2] != 129:
                raise RuntimeError(f"{name}: CP437 symbol was not inserted")
            if screenshot:
                command("screendump", {"filename": str(screenshot)})
            for _ in range(20):
                key("ret")
            type_text("bottom")
            _, rows = until("bottom")
            if "bottom" not in rows[20] or any("hello" in row for row in rows):
                raise RuntimeError(f"{name}: viewport did not scroll")
            key("pgup")
            key("pgup")
            until("hello")
            key("ctrl", "x")
            data, rows = until("Save changes?")
            if data[(8 * 80 + 8) * 2] != 201:
                raise RuntimeError(f"{name}: dialog double border missing")
            key("n")
            until("root@system1")
            print(name, "VGA EDITOR PASS")
        finally:
            selector.close()
            if p.poll() is None:
                p.terminate()
            try:
                p.communicate(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.communicate()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--screenshot", type=pathlib.Path, help="optional screenshot of i386 editor")
    args = parser.parse_args()
    run("i386", ["qemu-system-i386", "-m", "32M", "-cdrom", str(IMAGES / "system1-iso-32.iso")], args.screenshot)
    run("x86_64", ["qemu-system-x86_64", "-m", "64M", "-cdrom", str(IMAGES / "system1-iso-x86_64.iso")])
    with tempfile.TemporaryDirectory() as tmp:
        floppy = pathlib.Path(tmp) / "floppy.img"
        shutil.copyfile(IMAGES / "system1-img-32.img", floppy)
        run("i386-floppy", ["qemu-system-i386", "-m", "8M", "-drive", f"file={floppy},format=raw,if=floppy"])
