import hashlib
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest
import zipfile

from export_linux import ARCHIVES, SYSROOT_PACKAGES
from linux_sources import PINS, RECORD, fetch, stage, verify

LIBRARY = "toolchain/libexec/liba.so.1"
HEADER = "toolchain/sysroot/usr/include/a.h"
TOOL = "tools/ps2_recomp"


class LinuxSourcesTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.kit = self.root / "kit"
        for name in (LIBRARY, HEADER, TOOL, "metadata/plan.csv"):
            self.write(self.kit / name, "synthetic " + name)
        (self.kit / "notices").mkdir()
        with zipfile.ZipFile(self.kit / "notices/independent-sdk-sources.zip", "w") as archive:
            archive.writestr("tool/LICENSE", "terms")
        self.archive = self.root / "archives/sources/a.tar.gz"
        self.archive.parent.mkdir(parents=True)
        with tarfile.open(self.archive, "w:gz") as stream:
            member = tarfile.TarInfo("a-1/COPYING.LIB")
            member.size = 5
            stream.addfile(member, io.BytesIO(b"terms"))
        pin = {"url": "https://example.invalid/a.tar.gz", "sha256": hashlib.sha256(self.archive.read_bytes()).hexdigest()}
        zipped = "independent-sdk-sources.zip/tool"
        self.pins = self.root / "sources.json"
        self.pins.write_text(json.dumps({"archives": {"a.tar.gz": pin}, "components": [
            {"name": "a", "version": "1", "licence": "LGPL-2.1-or-later", "files": ["toolchain/libexec/*"],
             "packages": ["a-dev"], "notices": ["a.tar.gz/a-1/COPYING.LIB"], "sources": ["a.tar.gz"], "bundled": True},
            {"name": "tool", "licence": "MIT", "files": [TOOL], "notices": [zipped + "/LICENSE"],
             "sources": [zipped], "requires": ["a"]}]}))
        stage(self.root / "archives", self.kit, {"a-dev": [HEADER]}, self.pins)

    def write(self, path, text):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def change(self, edit):
        record = json.loads((self.kit / RECORD).read_text())
        edit(record)
        (self.kit / RECORD).write_text(json.dumps(record))

    def test_complete_kit_is_accepted(self):
        self.assertEqual([component["name"] for component in verify(self.kit)], ["a", "tool"])
        self.assertEqual((self.kit / "notices/components/a/COPYING.LIB.txt").read_text(), "terms")
        self.assertEqual((self.kit / "notices/sources/a.tar.gz").read_bytes(), self.archive.read_bytes())

    def test_removing_any_notice_or_source_is_rejected(self):
        for name, message in (("components/a/COPYING.LIB.txt", "licence text for a"),
                              ("sources/a.tar.gz", "source for a"),
                              ("linux-components.json", "no component record")):
            with self.subTest(name=name):
                path = self.kit / "notices" / name
                content = path.read_bytes()
                path.unlink()
                with self.assertRaisesRegex(ValueError, message):
                    verify(self.kit)
                path.write_bytes(content)
        with zipfile.ZipFile(self.kit / "notices/independent-sdk-sources.zip", "w") as archive:
            archive.writestr("other/LICENSE", "terms")
        with self.assertRaisesRegex(ValueError, "licence text for tool"):
            verify(self.kit)

    def test_altered_source_is_rejected(self):
        (self.kit / "notices/sources/a.tar.gz").write_bytes(b"different")
        with self.assertRaisesRegex(ValueError, "altered source for a"):
            verify(self.kit)

    def test_cited_source_needs_its_url_and_hash(self):
        for key in ("url", "sha256"):
            with self.subTest(key=key):
                stage(self.root / "archives", self.kit, {"a-dev": [HEADER]}, self.pins)
                self.change(lambda record: record[0]["sources"][0].pop(key))
                with self.assertRaisesRegex(ValueError, "source for a"):
                    verify(self.kit)

    def test_removed_component_is_rejected(self):
        self.change(lambda record: record.pop(0))
        with self.assertRaisesRegex(ValueError, "tool contains undocumented components: a"):
            verify(self.kit)

    def test_undocumented_files_are_rejected(self):
        for name, content in (("toolchain/bin/new", b"text"), ("extra/tool", b"\x7fELF\x02\x01\x01\x00"),
                              ("extra/library.a", b"!<arch>\nmember")):
            with self.subTest(name=name):
                path = self.kit / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(content)
                with self.assertRaisesRegex(ValueError, "No licence and source recorded for " + name):
                    verify(self.kit)
                path.unlink()

    def test_records_without_their_files_are_rejected(self):
        for name in (LIBRARY, HEADER):
            with self.subTest(name=name):
                path = self.kit / name
                content = path.read_bytes()
                path.unlink()
                with self.assertRaisesRegex(ValueError, "not in the kit"):
                    verify(self.kit)
                path.write_bytes(content)

    def test_altered_download_is_rejected(self):
        pin = json.loads(self.pins.read_text())["archives"]["a.tar.gz"]
        self.archive.write_bytes(b"different")
        with self.assertRaisesRegex(ValueError, "differs from its pin"):
            fetch(self.root / "archives", "a.tar.gz", pin)

    def test_pins_cover_every_sysroot_package_and_only_known_archives(self):
        pins = json.loads(PINS.read_text())
        packages = [package for component in pins["components"] for package in component.get("packages", [])]
        self.assertEqual(sorted(packages), sorted(SYSROOT_PACKAGES))
        owners = [component["name"] for component in pins["components"] if TOOL in component.get("files", [])]
        self.assertEqual(owners, ["PS2Recomp"])
        reached = {name for component in pins["components"] for name in component.get("requires", [])}
        for component in pins["components"]:
            self.assertTrue(component.get("files") or component.get("packages") or component["name"] in reached)
        used = {name.partition("/")[0] for component in pins["components"]
                for name in component["sources"] + component["notices"]}
        self.assertLessEqual(set(pins["archives"]), used)
        self.assertFalse({pin["name"] for pin in ARCHIVES.values()} & set(pins["archives"]))
        for name, pin in pins["archives"].items():
            with self.subTest(archive=name):
                self.assertTrue(pin["url"].startswith("https://"))
                self.assertRegex(pin["sha256"], "^[0-9a-f]{64}$")


if __name__ == "__main__":
    unittest.main()
