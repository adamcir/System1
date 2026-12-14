import importlib.util
import pathlib
import struct
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("mkswap", ROOT / "tools/mkswap.py")
mkswap = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(mkswap)


class SwapImageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.image = pathlib.Path(self.temp.name) / "swap.img"

    def test_device_preserves_existing_image(self):
        self.image.write_bytes(b"existing files")
        with self.assertRaises(FileExistsError):
            mkswap.create_device(self.image, 2)
        self.assertEqual(self.image.read_bytes(), b"existing files")

    def test_device_has_header_and_page_aligned_payload_length(self):
        mkswap.create_device(self.image, 2)
        contents = self.image.read_bytes()
        self.assertEqual(contents[:12], b"S1SWAP1\0" + struct.pack("<I", 2))
        self.assertEqual(len(contents), 512 + 2 * 4096)

    def test_floppy_places_marker_outside_logical_fat_volume(self):
        volume_sectors = 2366
        volume = bytearray(volume_sectors * 512)
        struct.pack_into("<H", volume, 11, 512)
        struct.pack_into("<H", volume, 19, volume_sectors)
        volume[510:512] = b"\x55\xaa"
        self.image.write_bytes(volume)
        mkswap.finish_floppy(self.image, 64)
        contents = self.image.read_bytes()
        self.assertEqual(contents[:len(volume)], volume)
        self.assertEqual(contents[len(volume):len(volume) + 12],
                         b"S1SWAP1\0" + struct.pack("<I", 64))
        self.assertEqual(len(contents), 2880 * 512)

    def test_bad_floppy_does_not_change_image(self):
        original = b"\0" * (2880 * 512)
        self.image.write_bytes(original)
        with self.assertRaises(ValueError):
            mkswap.finish_floppy(self.image, 64)
        self.assertEqual(self.image.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
