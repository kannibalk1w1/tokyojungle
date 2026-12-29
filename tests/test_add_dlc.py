import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import add_dlc
import prepare_native_inputs as native
from Crypto.Cipher import AES


def edat(content_id, licence):
    head = bytearray(0x110)
    head[:4] = b"NPD\0"
    struct.pack_into(">II", head, 4, 2, licence)
    head[0x10:0x10 + len(content_id)] = content_id.encode()
    struct.pack_into(">Q", head, 0x88, 16)
    return bytes(head)


def package(path, content_id, name, data):
    ref = native.module("ref", native.ROOT / "ps3recomp-upstream/tools/pkg_extract.py")
    body = struct.pack(">IIQQII", 32, len(name), 32 + len(name), len(data), 3, 0) + name.encode() + data
    header = bytearray(0xA0)
    header[:4] = b"\x7fPKG"
    struct.pack_into(">H", header, 4, 0x8000)
    struct.pack_into(">I", header, 0x14, 1)
    struct.pack_into(">QQ", header, 0x20, 0xA0, len(body))
    header[0x30:0x30 + len(content_id)] = content_id.encode()
    body = AES.new(ref.PS3_GPKG_KEY, AES.MODE_CTR, nonce=b"", initial_value=0).encrypt(body)
    path.write_bytes(bytes(header) + body)


class AddDlc(unittest.TestCase):
    ID = "EP9000-NPEA00275_00-DLC1000000000010"
    SLOT = "USRDIR/data/dlc/dlc0001.edat"

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name)
        self.assets = self.dir / "game/assets"
        (self.assets / "USRDIR/data").mkdir(parents=True)

    def run_one(self, content_id, name, licence):
        pkg = self.dir / "a.pkg"
        package(pkg, content_id, name, edat(content_id, licence))
        return add_dlc.install(pkg, {}, self.assets)

    def test_free_licence_is_copied(self):
        self.assertEqual(self.run_one(self.ID, self.SLOT, 3), ["0001"])
        self.assertEqual((self.assets / self.SLOT).read_bytes(), edat(self.ID, 3))

    def test_paid_licence_needs_its_rap(self):
        with self.assertRaisesRegex(ValueError, "needs its licence"):
            self.run_one(self.ID, self.SLOT, 2)
        self.assertFalse((self.assets / self.SLOT).exists())

    def test_us_package_fills_the_same_slot(self):
        self.assertEqual(self.run_one("UP9000-NPUA80523_00-DLC1000000000010", self.SLOT, 3), ["0001"])

    def test_other_games_are_refused(self):
        with self.assertRaisesRegex(ValueError, "not Tokyo Jungle"):
            self.run_one("UP9000-NPUA12345_00-DLC1000000000010", self.SLOT, 3)

    def test_other_files_are_refused(self):
        with self.assertRaisesRegex(ValueError, "no Tokyo Jungle DLC"):
            self.run_one(self.ID, "USRDIR/data/tj.edat", 3)


if __name__ == "__main__":
    unittest.main()
