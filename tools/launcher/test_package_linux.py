import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest

import package_linux
from generate_game import GAMES


@unittest.skipUnless(sys.platform == "linux", "Linux packages are assembled on Linux")
class LinuxPackageTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()

    def kit(self, game, files):
        kit = self.root / "kits" / game
        inventory = []
        for name, text in files.items():
            path = kit / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            path.chmod(0o755 if name.startswith("bin/") else 0o644)
            inventory.append({"path": name, "sha256": hashlib.sha256(text.encode()).hexdigest()})
        (kit / "build-kit.json").write_text(json.dumps(
            {"architecture": "linux-x64", "elfSha256": GAMES[game]["sha256"], "files": inventory}))
        return kit

    def test_kits_share_identical_files_and_keep_their_modes(self):
        first = self.kit("file1", {"bin/clang": "compiler", "plan.json": "one"})
        second = self.kit("file2", {"bin/clang": "compiler", "plan.json": "two", "notes.txt": "compiler"})
        (second / "__pycache__").mkdir()
        (second / "__pycache__/a.pyc").write_text("cache")
        app, seen = self.root / "app", {}
        identity = package_linux.copy_kit(first, "file1", app / "build-kit", seen)
        package_linux.copy_kit(second, "file2", app / "build-kit-file2", seen)
        self.assertEqual(identity, hashlib.sha256((first / "build-kit.json").read_bytes()).hexdigest())
        self.assertTrue(os.path.samefile(app / "build-kit/bin/clang", app / "build-kit-file2/bin/clang"))
        self.assertFalse(os.access(app / "build-kit-file2/notes.txt", os.X_OK))
        self.assertFalse((app / "build-kit-file2/__pycache__").exists())
        with tarfile.open(self.root / "app.tar", "w") as stream:
            stream.add(app, "app")
        with tarfile.open(self.root / "app.tar") as stream:
            stream.extractall(self.root / "out", filter="data")
        self.assertEqual((self.root / "out/app/build-kit-file2/bin/clang").read_text(), "compiler")
        self.assertTrue(os.access(self.root / "out/app/build-kit-file2/bin/clang", os.X_OK))
        self.assertEqual((self.root / "out/app/build-kit-file2/plan.json").read_text(), "two")

    def test_altered_or_wrong_kits_are_rejected(self):
        kit = self.kit("file1", {"plan.json": "one"})
        with self.assertRaises(SystemExit):
            package_linux.copy_kit(kit, "file2", self.root / "wrong", {})
        (kit / "plan.json").write_text("changed")
        with self.assertRaises(SystemExit):
            package_linux.copy_kit(kit, "file1", self.root / "altered", {})

    def test_desktop_entry_starts_the_launcher_beside_it(self):
        app = self.root / "a folder"
        app.mkdir()
        launcher = app / "Outbreak.Launcher"
        launcher.write_text('#!/bin/sh\necho started > "$(dirname "$0")/result"\n')
        launcher.chmod(0o755)
        command = next(line for line in package_linux.ENTRY.splitlines() if line.startswith("Exec="))
        script = command.removeprefix('Exec=sh -c "').rpartition('" outbreak %k')[0]
        script = script.replace("\\\\", "\\").replace('\\"', '"').replace("\\$", "$")
        subprocess.run(["sh", "-c", script, "outbreak", str(app / "RE-Outbreak.desktop")], check=True)
        self.assertEqual((app / "result").read_text(), "started\n")


if __name__ == "__main__":
    unittest.main()
