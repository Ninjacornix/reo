import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from build_game import game_profile, plan_file
from export_linux import Graph, compile_options, extract, plan_units, source_groups, stage_python, stage_sysroot
from generate_game import GAMES


class LinuxExportTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()

    def write(self, name, text=""):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def graph(self, game="file1", authored="recomp/a.cpp"):
        """A synthetic development build: one unity batch, one authored unit, both backends and the runtime."""
        work = "build" if game == "file1" else "build/file2"
        project = "" if game == "file1" else "build/file2/project/"
        generated = "build/generated" if game == "file1" else "build/file2/project/recomp/config/output_file2"
        target = "reo_recomp" if game == "file1" else "reo_recomp_file2"
        members = [self.write(f"{generated}/{name}") for name in
                   ("output/f.cpp", "output_ovl/o2/g.cpp", "output_extra/h.cpp", "output_overlay/i.cpp")]
        unity = self.write(f"{work}/game/recomp/CMakeFiles/{target}.dir/Unity/unity_0_cxx.cxx",
                           "".join(f'#include "{path}"\n' for path in members))
        include = shlex.quote(f"-I{self.root / generated / 'output'}")

        def row(name, source, options=""):
            return {"file": str(source), "output": f"recomp/CMakeFiles/{name}.dir/{Path(source).name}.o",
                    "command": f"clang++ {include} {options} -O2 -o x.o -c {source}"}
        rows = [row(target, unity), row(target, self.write(project + authored)),
                row("reo_parallel_backend_native", self.write(project + "tools/backend.cpp")),
                row("reo_parallel_gs_resident_native", self.write(project + "tools/resident.cpp"))]
        runtime = [row("ps2_runtime", self.write(project + "third_party/PS2Recomp/run.cpp"), "-flto=thin")]
        self.write(f"{work}/game/compile_commands.json", json.dumps(rows))
        self.write(f"{work}/ps2recomp/compile_commands.json", json.dumps(runtime))
        return Graph(self.root, self.root / "build", game)

    def test_both_games_map_to_the_players_workspace(self):
        tracked = {"recomp/a.cpp", "tools/backend.cpp", "tools/resident.cpp", "third_party/PS2Recomp/run.cpp"}
        for game in GAMES:
            with self.subTest(game=game):
                graph, copied = self.graph(game), []
                units, generated, options = plan_units(graph, tracked, set(), copied.append)
                self.assertEqual(set(copied), tracked)
                self.assertEqual([unit.get("archive") for unit in units], [None, "backend", "resident", "runtime"])
                self.assertEqual(units[0]["sources"], ["{work}/project/recomp/a.cpp"])
                self.assertEqual(options, ["-I{generated}/output", "-O2"])
                self.assertNotIn(str(self.root), json.dumps(units))
                self.assertEqual({group["id"] for group in source_groups(graph, generated, options)},
                                 {"main", "overlay", "extra", "legacy"})
                (graph.generated / "output/unbuilt.cpp").write_text("")
                with self.assertRaisesRegex(ValueError, "differ"):
                    source_groups(graph, generated, options)

    def test_disc_derived_sources_are_never_copied(self):
        others = {"tools/backend.cpp", "tools/resident.cpp", "third_party/PS2Recomp/run.cpp"}
        copied = []
        units, _, _ = plan_units(self.graph(), others, {"recomp/a.cpp"}, copied.append)
        self.assertEqual(units[0]["sources"], ["{work}/project/recomp/a.cpp"])
        self.assertNotIn("recomp/a.cpp", copied)
        with self.assertRaisesRegex(ValueError, "tracked"):
            plan_units(self.graph(), others, set(), copied.append)

    def test_camera_exports_only_linked_native_libraries(self):
        camera = "recomp/overrides/native_camera/room_camera_adapter.cpp"
        tracked = {camera, "tools/backend.cpp", "tools/resident.cpp", "third_party/PS2Recomp/run.cpp"}
        for game in GAMES:
            with self.subTest(game=game):
                graph = self.graph(game, camera)
                for name in ("scenario", "world", "unused"):
                    graph.commands.append({
                        "file": str(graph.project / ("game/native/" + name + ".cpp")),
                        "output": f"CMakeFiles/reo_native_gameplay_{name}.dir/source.cpp.o",
                        "command": "clang++ -O2 -c source.cpp"})
                linked = ["reo_native_gameplay_scenario", "reo_native_gameplay_world"]
                inputs = "".join(f"    | recomp/native-gameplay/lib{target}.a\n" for target in linked + linked)
                with patch("export_linux.subprocess.check_output", return_value=inputs):
                    units, _, _ = plan_units(graph, tracked | {"game/native/scenario.cpp", "game/native/world.cpp"},
                                             set(), lambda name: None)
                self.assertEqual([u["archive"] for u in units if u["id"].startswith("native")], linked)
                with patch("export_linux.subprocess.check_output", return_value=""):
                    with self.assertRaisesRegex(ValueError, "scenario library"):
                        graph.camera_libraries()

    def test_external_paths_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "external"):
            self.graph().relocate("/usr/include/example")

    def test_only_code_generation_options_are_kept(self):
        root = shlex.quote(str(self.root))
        command = (f"clang++ -DA=1 -I{root} -isystem {root} -I/missing -O3 -std=gnu++20 -msse4.1 "
                   "-ffp-contract=off -flto=thin -Winvalid-pch -Xclang -include-pch -Xclang a.pch "
                   "-MD -MT a.o -MF a.d -o a.o -c a.cpp")
        self.assertEqual(compile_options(command, lambda path: "{work}"),
                         ["-DA=1", "-I{work}", "-I{work}", "-O3", "-std=gnu++20", "-msse4.1", "-ffp-contract=off"])

    def test_unpinned_archive_is_rejected(self):
        with self.assertRaisesRegex(FileNotFoundError, "Download https"):
            extract(self.root, "clang")
        self.write("xpack-clang-21.1.8-1-linux-x64.tar.gz", "different")
        with self.assertRaisesRegex(ValueError, "pinned"):
            extract(self.root, "clang")

    @unittest.skipIf(sys.platform == "win32", "Sysroot archives contain symlinks")
    def test_sysroot_keeps_only_listed_packages_as_real_files(self):
        for name in ("usr/include/a.h", "usr/include/other.h", "usr/lib/liba.so.1.0", "usr/bin/tool"):
            self.write("sysroot/" + name, name)
        (self.root / "sysroot/usr/lib/liba.so").symlink_to("liba.so.1.0")
        self.write("sysroot/debian/a/DEBIAN/md5sums",
                   "0  usr/include/a.h\n0  usr/lib/liba.so.1.0\n0  usr/bin/tool\n0  usr/share/doc/a/copyright\n")
        target = self.root / "kit"
        packages = stage_sysroot(self.root / "sysroot", target, ("a",))
        files = {path.relative_to(target).as_posix() for path in target.rglob("*") if path.is_file()}
        self.assertEqual(files, {"usr/include/a.h", "usr/lib/liba.so.1.0", "usr/lib/liba.so"})
        self.assertEqual(set(packages["a"]), files)
        self.assertFalse((target / "usr/lib/liba.so").is_symlink())

    def test_python_omits_installers_tests_and_objects(self):
        self.write("python/bin/python3")
        for name in ("json/decoder.py", "site-packages/pip/t64.exe", "test/a.py", "config-3.14-x/python.o",
                     "json/__pycache__/decoder.pyc", "lib-dynload/_dbm.cpython-314.so", "lib-dynload/_json.cpython-314.so"):
            self.write("python/lib/python3.14/" + name)
        target = self.root / "kit"
        stage_python(self.root / "python", target)
        self.assertEqual({path.relative_to(target).as_posix() for path in target.rglob("*") if path.is_file()},
                         {"bin/python3", "lib/python3.14/json/decoder.py",
                          "lib/python3.14/lib-dynload/_json.cpython-314.so"})

    def test_worker_reads_the_linux_plan(self):
        for game in GAMES:
            kit = self.root / game
            self.write(game + "/compile-plan-linux.json", json.dumps({"game": game}))
            self.assertEqual(game_profile(kit, game), (game, GAMES[game]))
        self.write("windows/compile-plan.json", "{}")
        self.assertEqual(plan_file(self.root / "windows").name, "compile-plan.json")

    @unittest.skipUnless(sys.platform == "linux" and shutil.which("clang++"), "Requires Clang on Linux")
    def test_compatibility_source_compiles(self):
        source = Path(__file__).with_name("linux_sdk") / "glibc_compat.cpp"
        subprocess.run(["clang++", "-c", str(source), "-o", str(self.root / "compat.o")], check=True)


if __name__ == "__main__":
    unittest.main()
