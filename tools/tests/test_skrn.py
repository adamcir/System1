import pathlib
import struct
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import mkskrn

class KernelFormatTests(unittest.TestCase):
    def image(self, profile):
        arch, load, flags = mkskrn.PROFILES[profile]
        size = 97 if flags else 33
        entry = load + size - 1
        memory = 4096
        data = mkskrn.HEADER.pack(b"SKRN", 1, arch, 32, size, memory, load, entry, flags)
        if flags:
            magic = 0xe85250d6
            data += struct.pack("<4I", magic, 0, 64, (-magic-64) & 0xffffffff)
            data += struct.pack("<HH5I", 2, 0, 24, load+32, load, load+size, load+memory)
            data += struct.pack("<HHIII", 3, 0, 12, entry, 0)
            data += struct.pack("<HHI", 0, 0, 8)
        return data + b"\xc3"

    def test_profiles(self):
        for profile in mkskrn.PROFILES:
            data = self.image(profile)
            self.assertEqual(mkskrn.parse(data, profile)["size"], len(data))

    def test_truncation(self):
        with self.assertRaises(ValueError):
            mkskrn.parse(self.image("i386")[:-1], "i386")

    def test_architecture(self):
        with self.assertRaises(ValueError):
            mkskrn.parse(self.image("i386"), "x86_64")

    def test_wrong_magic(self):
        with self.assertRaises(ValueError):
            mkskrn.parse(b"\x7fELF" + self.image("i386")[4:], "i386")

    def test_bad_entry(self):
        data = bytearray(self.image("i386-floppy"))
        struct.pack_into("<I", data, 24, 0x10000)
        with self.assertRaises(ValueError):
            mkskrn.parse(data, "i386-floppy")

    def test_bad_multiboot_address(self):
        data = bytearray(self.image("x86_64"))
        struct.pack_into("<I", data, 32+28, 0)
        with self.assertRaises(ValueError):
            mkskrn.parse(data, "x86_64")
