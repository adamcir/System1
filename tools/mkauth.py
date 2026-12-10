#!/usr/bin/env python3
"""Prepare a System/1 image's public salt seed and optionally provision root.
No plaintext password is passed on the command line or written to disk.
"""
import argparse
import getpass
import hashlib
import pathlib
import re
import secrets
import struct
import os

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rootfs", type=pathlib.Path)
    parser.add_argument("--set-root-password", action="store_true")
    parser.add_argument("--world", action="store_true", help="prepare a root-only passwordless WORLD image")
    args = parser.parse_args()
    etc = args.rootfs / "etc"
    etc.mkdir(parents=True, exist_ok=True)
    seedfile, shadow = etc / "authseed", etc / "shadow"
    if args.world:
        if args.set_root_password or shadow.exists():
            parser.error("WORLD mode cannot be combined with password provisioning or an existing shadow")
        (etc / "authmode").write_text("world\n")
        return
    if (etc / "authmode").exists() and (etc / "authmode").read_text().strip() == "world":
        if args.set_root_password or shadow.exists():
            parser.error("WORLD mode does not support a shadow database")
        return
    if shadow.exists() and not seedfile.exists():
        parser.error("shadow exists without authseed; restore both files")
    if not seedfile.exists():
        seedfile.write_bytes(secrets.token_bytes(16))
    seed = seedfile.read_bytes()
    if len(seed) != 16:
        parser.error("invalid authseed")
    if not args.set_root_password:
        return
    if shadow.exists():
        parser.error("refusing to overwrite an existing account database")
    p = getpass.getpass("New root password (8-63 printable ASCII characters): ")
    if not re.fullmatch(r"[ -~]{8,63}", p):
        parser.error("invalid password length or character")
    if p != getpass.getpass("Retype root password: "):
        parser.error("passwords differ")
    names = ["root", "guest"]
    if (etc / "users").exists():
        for name in (etc / "users").read_text().splitlines():
            if re.fullmatch(r"[a-z][a-z0-9_-]{0,7}", name) and name not in names and len(names) < 16:
                names.append(name)
    data = struct.pack("<8sI", b"S1AUTH1", len(names))
    for i, name in enumerate(names):
        uid = 999 + i if i else 0
        home = "/home/" + name if i else "/root"
        (args.rootfs / home.lstrip("/")).mkdir(parents=True, exist_ok=True)
        if i:
            revision, salt, digest = 0, bytes(16), bytes(32)
        else:
            revision = 1
            salt = hashlib.sha256(seed + struct.pack("<II", uid, revision)).digest()[:16]
            digest = hashlib.pbkdf2_hmac("sha256", p.encode("ascii"), salt, 600000)
        data += struct.pack("<I16s40sI16s32s", uid, name.encode(), home.encode(), revision, salt, digest)
    data += bytes((16-len(names))*112)
    data += hashlib.sha256(data).digest()
    fd = os.open(shadow, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
    print("Root credential provisioned; other accounts have no password.")

if __name__ == "__main__":
    main()
