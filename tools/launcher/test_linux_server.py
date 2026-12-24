from pathlib import Path
import re
import sys
import tempfile
import unittest

import linux_server

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(sys.platform == "linux", "The Linux server is frozen on Linux")
class LinuxServerTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()

    def file(self, name, data=b"text"):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def test_wheels_match_the_server_pins_and_carry_hashes(self):
        lines = [line for line in linux_server.REQUIREMENTS.read_text().splitlines() if not line.startswith("#")]
        frozen = {}
        for line in lines:
            name, version = re.fullmatch(r"(\S+)==(\S+) --hash=sha256:[0-9a-f]{64}", line).groups()
            frozen[name.lower()] = version
        for line in (ROOT / "network/server/requirements-portable.txt").read_text().split():
            name, version = line.lower().split("==")
            self.assertEqual(frozen.get(name), version, name)

    def test_libraries_from_the_packaging_system_are_rejected(self):
        self.file("_internal/libpython3.14.so.1.0", b"\x7fELF GLIBC_2.17")
        self.file("_internal/libgcc_s.so.1", b"\x7fELF GLIBC_2.14")
        self.file("_internal/server/notes.txt", b"GLIBC_2.99")
        linux_server.check(self.root)
        module = self.file("_internal/module.so", b"\x7fELF GLIBC_2.4\0GLIBC_2.34")
        with self.assertRaisesRegex(SystemExit, "glibc 2.34"):
            linux_server.check(self.root)
        module.unlink()
        self.file("_internal/libncursesw.so.6", b"\x7fELF GLIBC_2.17")
        with self.assertRaisesRegex(SystemExit, "libncursesw"):
            linux_server.check(self.root)

    def test_every_frozen_package_needs_a_licence(self):
        source = self.file("source/LICENSE").parent
        self.file("site/first-1.dist-info/licenses/LICENSE.txt")
        self.file("kit/notices/components/python/LICENSE.txt")
        linux_server.licences(self.root / "site", source, self.root / "kit", self.root / "out")
        self.assertEqual({path.relative_to(self.root / "out").as_posix() for path in (self.root / "out").rglob("*.*")},
                         {"first-1-LICENSE.txt", "python/LICENSE.txt"})
        self.assertTrue((self.root / "out/openSNAP-LICENSE").is_file())
        self.file("site/second-2.dist-info/METADATA")
        with self.assertRaisesRegex(SystemExit, "second-2"):
            linux_server.licences(self.root / "site", source, self.root / "kit", self.root / "again")


if __name__ == "__main__":
    unittest.main()
