import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from compile_linux import compile_plan
from import_iso import GAMES, import_iso
from seal_linux import seal

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "launcher/linux"))
from core import game_environment, inside, native_elf, output_hashes, verify_kit


class LinuxPortableTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def iso(self, unsafe=False, game="file1"):
        image = bytearray(26 * 2048)

        def entry(name, lba, size, flags=0):
            record = bytearray(33 + len(name) + (len(name) % 2 == 0))
            record[0], record[25], record[32] = len(record), flags, len(name)
            struct.pack_into("<I", record, 2, lba)
            struct.pack_into("<I", record, 10, size)
            record[33:33 + len(name)] = name
            return record

        executable = b"synthetic-owned-elf-no-game-code"
        pvd = memoryview(image)[16 * 2048:17 * 2048]
        pvd[:7] = b"\x01CD001\x01"
        struct.pack_into("<H", pvd, 128, 2048)
        pvd[156:190] = entry(b"\x00", 20, 2048, 2)
        records = (entry(b"\x00", 20, 2048, 2) + entry(b"\x01", 20, 2048, 2) +
                   entry(b"../escape;1" if unsafe else (GAMES[game]["elf"] + ";1").encode(), 21, len(executable)))
        image[20 * 2048:20 * 2048 + len(records)] = records
        image[21 * 2048:21 * 2048 + len(executable)] = executable
        path = self.root / (game + "-owned.iso")
        path.write_bytes(image)
        return path, executable

    def test_iso_is_imported_and_reverified_without_mount(self):
        for game in ("file1", "file2"):
            with self.subTest(game=game):
                iso, executable = self.iso(game=game)
                with patch.dict(GAMES[game], {"sha256": hashlib.sha256(executable).hexdigest()}):
                    data = import_iso(iso, self.root / "cache", game=game)
                    self.assertEqual((data / GAMES[game]["elf"]).read_bytes(), executable)
                    self.assertEqual(import_iso(iso, self.root / "cache", game=game), data)
                    (data / GAMES[game]["elf"]).write_bytes(b"tampered")
                    with self.assertRaisesRegex(ValueError, "verification"):
                        import_iso(iso, self.root / "cache", game=game)

    def test_iso_traversal_is_rejected(self):
        iso, _ = self.iso(unsafe=True)
        with self.assertRaisesRegex(ValueError, "Unsafe"):
            import_iso(iso, self.root / "cache")
        self.assertFalse((self.root / "escape").exists())

    def test_wrong_game_revision_is_not_admitted(self):
        iso, _ = self.iso()
        with self.assertRaisesRegex(ValueError, "revision"):
            import_iso(iso, self.root / "cache")
        self.assertFalse(list((self.root / "cache").glob("*/import.json")))

    def test_kit_paths_cannot_escape(self):
        for name in ("../out", "/root", "a/../b", "a\\b", "C:/bad", "./tool"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                inside(self.root, name)

    def test_windows_kit_is_refused(self):
        (self.root / "build-kit.json").write_text(json.dumps({"format": 1, "architecture": "win-x64"}))
        with self.assertRaisesRegex(ValueError, "linux-x64"):
            verify_kit(self.root)

    def test_native_game_output_is_required(self):
        (self.root / "reo_recomp").write_bytes(b"MZ-not-a-Linux-game")
        with self.assertRaisesRegex(ValueError, "native Linux"):
            output_hashes(self.root, ["reo_recomp"])

    def test_environment_matches_windows_launcher_baseline(self):
        windows = (Path(__file__).resolve().parents[2] / "launcher/GameSession.cs").read_text(encoding="utf-8")
        environment = game_environment(self.root / "owned.iso", {})
        for name in ("REO_NATURAL", "REO_TURBO", "REO_GS_BACKEND", "REO_GS_THREAD", "REO_GS_GPU_PRESENT",
                     "REO_GS_DISPATCH_PACE", "REO_GS_SPRITE_DEPTH_PARALLEL", "REO_VIF1_GPU_RESIDENT"):
            self.assertIn(f'Set("{name}", "{environment[name]}")', windows)

    def test_debug_environment_does_not_leak_into_game(self):
        with patch.dict(os.environ, {"REO_TEST_ROUTE": "unsafe-test", "REO_FORCE_BAD": "1"}):
            env = game_environment(self.root / "owned.iso", {"Brightness": 110, "Gamma": 1.2})
        self.assertNotIn("REO_TEST_ROUTE", env)
        self.assertNotIn("REO_FORCE_BAD", env)
        self.assertEqual(env["REO_BRIGHTNESS"], "1.10")
        self.assertEqual(env["REO_GAMMA"], "1.20")

    def test_display_defaults_and_invalid_values_match_windows(self):
        defaults = game_environment(self.root / "owned.iso", {})
        self.assertEqual((defaults["REO_WINDOW_WIDTH"], defaults["REO_WINDOW_HEIGHT"]), ("1024", "768"))
        invalid = game_environment(self.root / "owned.iso", {"ScreenFit": "invalid", "AspectRatio": "invalid",
            "Anisotropy": 3, "Gamma": float("nan"), "Brightness": 200, "AntiAliasing": False})
        self.assertEqual(invalid["REO_DISPLAY_FIT"], "fit")
        self.assertEqual(invalid["REO_DISPLAY_ASPECT"], "4:3")
        self.assertEqual(invalid["REO_TEXTURE_ANISOTROPY"], "1")
        self.assertEqual(invalid["REO_GAMMA"], "1.00")
        self.assertEqual(invalid["REO_BRIGHTNESS"], "1.50")
        self.assertEqual(invalid["REO_POST_AA"], "off")

    def seal_fixture(self, name="kit", forbidden=None, **fields):
        kit = self.root / name
        plan = {"format": 1, "architecture": "linux-x64", "runtimeAbi": "synthetic-test",
                "compiler": "{kit}/toolchain/bin/clang++", "archiver": "{kit}/toolchain/bin/llvm-ar", **fields}
        # Synthetic x86-64 ELF header; never executed.
        header = b"\x7fELF\x02\x01\x01" + bytes(11) + (62).to_bytes(2, "little")
        for tool in ("tools/python/bin/python3", "tools/ps2_recomp", "toolchain/bin/clang++", "toolchain/bin/llvm-ar"):
            (kit / tool).parent.mkdir(parents=True, exist_ok=True)
            (kit / tool).write_bytes(header)
        (kit / "notices").mkdir()
        with zipfile.ZipFile(kit / "notices/independent-sdk-sources.zip", "w") as archive:
            archive.writestr("tools/LICENSE", "Synthetic licence fixture.")
        source = "independent-sdk-sources.zip/tools"
        (kit / "notices/linux-components.json").write_text(json.dumps([
            {"name": "tools", "files": ["tools/*", "toolchain/bin/*"], "notices": [source + "/LICENSE"],
             "sources": [{"path": source}]}]))
        (kit / "compile-plan-linux.json").write_text(json.dumps(plan))
        if forbidden:
            (kit / forbidden).write_text("Synthetic forbidden-name fixture, no game bytes.")
        seal(kit)
        return json.loads((kit / "build-kit.json").read_text())

    def test_plan_without_game_still_seals_file1(self):
        record = self.seal_fixture()
        self.assertEqual(record["elfSha256"], GAMES["file1"]["sha256"])
        self.assertEqual(record["outputs"], ["reo_recomp"])
        self.assertNotIn("game", record)

    def test_sealed_kit_names_the_build_step_the_launcher_runs(self):
        record = self.seal_fixture()
        step, = record["steps"]
        self.assertIn(step["tool"], [entry["path"] for entry in record["files"]])
        self.assertIn("{kit}/tools/local_build/build_game.py", step["arguments"])
        for name in ("kit", "disc", "work", "output", "jobs"):
            self.assertEqual(step["arguments"][step["arguments"].index("--" + name) + 1], "{" + name + "}")

    def test_file2_plan_seals_with_file2_elf_and_executable(self):
        record = self.seal_fixture(game="file2", elfSha256=GAMES["file2"]["sha256"])
        self.assertEqual(record["game"], "file2")
        self.assertEqual(record["elfSha256"], "5c0411a26247ef9974cd94b844ac5aecbcbf4705db543f51814aeed89da0fd8d")
        self.assertEqual(record["outputs"], ["reo_recomp_file2"])

    def test_kit_without_a_documented_source_cannot_be_sealed(self):
        with self.assertRaisesRegex(ValueError, "No licence and source recorded"):
            self.seal_fixture(forbidden="toolchain/undocumented")

    def test_unknown_or_mixed_game_cannot_be_sealed(self):
        for name, fields in (("unknown", {"game": "file3"}),
                             ("mixed", {"game": "file2", "elfSha256": GAMES["file1"]["sha256"]})):
            with self.subTest(name=name):
                with self.assertRaisesRegex(ValueError, "supported game"):
                    self.seal_fixture(name, **fields)
                self.assertFalse((self.root / name / "build-kit.json").exists())

    def test_game_executables_cannot_enter_the_kit(self):
        for executable in ("reo_recomp", "reo_recomp_file2"):
            with self.subTest(executable=executable):
                with self.assertRaisesRegex(ValueError, "Private/Windows"):
                    self.seal_fixture("with-" + executable, forbidden=executable)

    @unittest.skipUnless(sys.platform == "linux", "Native compile/link/cache integration runs on Linux CI")
    def test_real_native_compilation_archive_link_and_cache(self):
        compiler, archiver = shutil.which("clang++"), shutil.which("llvm-ar")
        if not compiler or not archiver:
            self.skipTest("Clang and llvm-ar are required")
        kit, generated, work, output = [self.root / name for name in ("kit", "generated", "work", "output")]
        kit.mkdir()
        generated.mkdir()
        for source, name in ((compiler, "clang++"), (archiver, "llvm-ar")):
            shutil.copyfile(Path(source).resolve(), kit / name)
            (kit / name).chmod(0o755)
        (generated / "main.cpp").write_text("int helper(); int main() { return helper() != 42; }")
        (generated / "helper.cpp").write_text("int helper() { return 42; }")
        plan = {"format": 1, "architecture": "linux-x64", "runtimeAbi": "synthetic-test",
                "compiler": "{kit}/clang++", "archiver": "{kit}/llvm-ar",
                "units": [{"id": "main", "sources": ["{generated}/main.cpp"]},
                          {"id": "helper", "sources": ["{generated}/helper.cpp"], "archive": "runtime"}]}
        (kit / "compile-plan-linux.json").write_text(json.dumps(plan))
        compile_plan(kit, generated, work, output, 2)
        self.assertTrue(native_elf(output / "reo_recomp"))
        subprocess.run([str(output / "reo_recomp")], check=True)
        first = (work / "linux-objects/main.o").stat().st_mtime_ns
        compile_plan(kit, generated, work, output, 2)
        self.assertEqual((work / "linux-objects/main.o").stat().st_mtime_ns, first)
        (work / "linux-objects/main.json").write_text('[]')
        compile_plan(kit, generated, work, output, 2)
        self.assertNotEqual((work / "linux-objects/main.o").stat().st_mtime_ns, first)
        subprocess.run([str(output / "reo_recomp")], check=True)
        plan["game"] = "file2"
        (kit / "compile-plan-linux.json").write_text(json.dumps(plan))
        second = self.root / "output-file2"
        compile_plan(kit, generated, self.root / "work-file2", second, 2)
        self.assertEqual([path.name for path in second.iterdir()], ["reo_recomp_file2"])
        subprocess.run([str(second / "reo_recomp_file2")], check=True)
        plan["game"] = "file3"
        (kit / "compile-plan-linux.json").write_text(json.dumps(plan))
        with self.assertRaisesRegex(ValueError, "supported game"):
            compile_plan(kit, generated, self.root / "work-file3", self.root / "output-file3", 2)


if __name__ == "__main__":
    unittest.main()
