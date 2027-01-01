"""Maintainer exporter for the linux-x64 local build kit (never a game binary).

Reads the graph of a completed tools/linux/build.py build to preserve its units,
compile definitions and dependency versions. The kit carries its own Clang,
sysroot and Python; seal it with seal_linux.py.
"""

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tarfile

from compilation_batches import GENERATED_BATCH_SIZE
from compile_game import digest
from compile_linux import EXECUTABLES
from export_sdk_sources import export as export_sources
from generate_game import GAMES
from linux_sources import stage as stage_sources

ARCHIVES = {
    "clang": {"name": "xpack-clang-21.1.8-1-linux-x64.tar.gz", "root": "xpack-clang-21.1.8-1",
              "sha256": "0db58136aedb58b9af8c605a1b1570defbe06618f82bff60d24d3327f81d8321",
              "url": "https://github.com/xpack-dev-tools/clang-xpack/releases/download/v21.1.8-1/"
                     "xpack-clang-21.1.8-1-linux-x64.tar.gz"},
    # Chromium names this object by its hash; save it under the tarball name.
    "sysroot": {"name": "debian_bullseye_amd64_sysroot.tar.xz", "root": "",
                "sha256": "f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e",
                "url": "https://commondatastorage.googleapis.com/chrome-linux-sysroot/"
                       "f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e"},
    "python": {"name": "cpython-3.14.11+20261215-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz",
               "root": "python",
               "sha256": "af8720bd1e0d71d84f3da6cbf0d8ac93fc1bc381e868f173c880a3f134bd0b19",
               "url": "https://github.com/astral-sh/python-build-standalone/releases/download/20261215/"
                      "cpython-3.14.11%2B20261215-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz"},
}
TARGET = "x86_64-unknown-linux-gnu"
# Debian packages whose headers, startup objects and shared libraries the game compiles and links with.
SYSROOT_PACKAGES = (
    "libc6", "libc6-dev", "linux-libc-dev", "libcrypt-dev", "x11proto-dev", "libx11-6", "libx11-dev",
    "libxcb1", "libxcb1-dev", "libxau6", "libxau-dev", "libxdmcp6", "libxdmcp-dev", "libbsd0", "libmd0",
    "libglvnd0", "libopengl0", "libopengl-dev", "libglx0", "libglx-dev", "libgl-dev")
PYTHON_UNUSED = {"site-packages", "ensurepip", "idlelib", "tkinter", "turtledemo", "test", "__pycache__"}
# Extensions that load libraries outside the kit (ncurses, Tcl/Tk) or that no build step uses (Berkeley DB).
PYTHON_UNUSED_EXTENSIONS = {"_curses", "_curses_panel", "_dbm", "_tkinter", "readline"}
HEADERS = {".h", ".hpp", ".inl", ".inc"}
LINK = ["-stdlib=libc++", "-fuse-ld=lld", "-rtlib=compiler-rt", "-unwindlib=libunwind",
        "-static-libgcc", "-static-libstdc++", "-l:libc++abi.a"]
# Paths generated from the user's disc; they never enter the kit.
PRIVATE = ("third_party/PS2Recomp/ps2xRuntime/src/lib/irq_cpu_original/",
           "third_party/PS2Recomp/ps2xRuntime/src/lib/local_source_catalogues/")


def copy(source, target):
    """Kits hold real files only, so they survive archives without symlink support."""
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    if os.access(source, os.X_OK):
        target.chmod(0o755)
    return target


def extract(archives, name):
    pin = ARCHIVES[name]
    archive, folder = archives / pin["name"], archives / "extracted" / name
    if not archive.is_file():
        raise FileNotFoundError(f"Download {pin['url']} to {archive}")
    if digest(archive) != pin["sha256"]:
        raise ValueError("Use the pinned official archive: " + pin["name"])
    if not folder.exists():
        pending = folder.with_name(name + ".pending")
        if pending.exists():
            shutil.rmtree(pending)
        with tarfile.open(archive) as stream:
            stream.extractall(pending, filter="tar")
        pending.rename(folder)
    return folder / pin["root"]


def needed_libraries(readelf, path):
    output = subprocess.check_output([str(readelf), "--needed-libs", str(path)], text=True)
    return re.findall(r"^\s+(\S+\.so[.\d]*)$", output, re.M)


def stage_clang(clang, target):
    """Clang, lld and llvm-ar with the shared libraries they load, libc++ and compiler-rt builtins."""
    # compile_linux.py resolves symlinks, and Clang picks its C++ driver by file name.
    pending = [copy(clang / "bin" / source, target / "bin" / name) for source, name in
               (("clang++", "clang++"), ("lld", "ld.lld"), ("llvm-ar", "llvm-ar"))]
    system = {"libc.so.6", "libm.so.6", "libpthread.so.0", "libdl.so.2", "librt.so.1", "ld-linux-x86-64.so.2"}
    seen = set(system)
    while pending:
        for library in needed_libraries(clang / "bin/llvm-readelf", pending.pop()):
            if library in seen:
                continue
            seen.add(library)
            source = next((clang / folder / library for folder in ("lib", "libexec")
                           if (clang / folder / library).is_file()), None)
            if source is None:
                raise FileNotFoundError("The Clang archive lacks a library it loads: " + library)
            pending.append(copy(source, target / source.parent.name / library))
    resource = Path("lib/clang/21")
    trees = [resource / "include", Path("include/c++"), Path("include") / TARGET]
    for tree in trees:
        for source in (clang / tree).rglob("*"):
            if source.is_file():
                copy(source, target / source.relative_to(clang))
    for name in ("libclang_rt.builtins.a", "clang_rt.crtbegin.o", "clang_rt.crtend.o"):
        copy(clang / resource / "lib" / TARGET / name, target / resource / "lib" / TARGET / name)
    for name in ("libc++.a", "libc++abi.a", "libunwind.a"):
        copy(clang / "lib" / TARGET / name, target / "lib" / TARGET / name)


def stage_sysroot(sysroot, target, packages=SYSROOT_PACKAGES):
    """Copy the listed Debian packages' headers, startup objects and shared libraries; return each one's files."""
    owners = {}
    for package in packages:
        listing = sysroot / "debian" / package / "DEBIAN/md5sums"
        for line in listing.read_text(encoding="utf-8").splitlines():
            path = Path(line.split(maxsplit=1)[1])
            wanted = (path.parts[:2] == ("usr", "include") or path.suffix == ".o" or
                      path.name.endswith("_nonshared.a") or ".so" in path.suffixes)
            if wanted and (sysroot / path).is_file():
                owners.setdefault((sysroot / path).resolve(), (package, set()))[1].add(path)
    # Package lists omit symlinks such as libX11.so and libc.so.6.
    for link in sysroot.rglob("*"):
        if link.is_symlink() and link.is_file() and link.resolve() in owners:
            owners[link.resolve()][1].add(link.relative_to(sysroot))
    files = {package: [] for package in packages}
    for package, paths in owners.values():
        for path in paths:
            copy(sysroot / path, target / path)
            files[package].append(path.as_posix())
    return files


def stage_python(python, target):
    version = next((python / "lib").glob("python3.*"))
    copy(python / "bin/python3", target / "bin/python3")
    for source in version.rglob("*"):
        relative = source.relative_to(version)
        if source.is_file() and not PYTHON_UNUSED.intersection(relative.parts) and \
                not relative.parts[0].startswith("config-") and \
                not (source.suffix == ".so" and source.name.split(".")[0] in PYTHON_UNUSED_EXTENSIONS):
            copy(source, target / "lib" / version.name / relative)


def build_dependencies(root, build, sdk, sysroot, output, jobs):
    """Build the recompiler and third-party libraries with the kit's compiler and pinned sources."""
    output.mkdir(parents=True, exist_ok=True)
    compat = output / "glibc_compat.o"
    base = [f"--sysroot={sysroot}"]
    subprocess.run([str(sdk / "bin/clang++"), *base, "-O2", "-c",
                    str(root / "tools/local_build/linux_sdk/glibc_compat.cpp"), "-o", str(compat)], check=True)
    common = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_SYSROOT={sysroot}",
              f"-DCMAKE_C_COMPILER={sdk / 'bin/clang'}", f"-DCMAKE_CXX_COMPILER={sdk / 'bin/clang++'}",
              f"-DCMAKE_AR={sdk / 'bin/llvm-ar'}", f"-DCMAKE_RANLIB={sdk / 'bin/llvm-ranlib'}",
              "-DCMAKE_CXX_FLAGS=-stdlib=libc++",
              "-DCMAKE_EXE_LINKER_FLAGS=" + " ".join([*LINK, str(compat)]),
              *[f"-DCMAKE_FIND_ROOT_PATH_MODE_{kind}=ONLY" for kind in ("LIBRARY", "INCLUDE", "PACKAGE")]]
    environment = dict(os.environ, PKG_CONFIG_SYSROOT_DIR=str(sysroot), PKG_CONFIG_LIBDIR=os.pathsep.join(
        str(sysroot / path) for path in ("usr/lib/x86_64-linux-gnu/pkgconfig", "usr/share/pkgconfig")))
    fetched = build / "ps2recomp/_deps"
    sources = {"ELFIO": build / "elfio-source", **{name.upper(): fetched / (name + "-src") for name in
               ("toml11", "fmt", "libdwarf", "rabbitizer", "raylib")}}
    for source, folder, options, targets in (
            (root / "third_party/PS2Recomp", "ps2recomp",
             ["-DPS2X_BUILD_RECOMP=ON", "-DPS2X_BUILD_RUNTIME=ON", "-DPS2X_BUILD_ANALYZER=OFF",
              "-DPS2X_BUILD_TEST=OFF", "-DPS2X_BUILD_STUDIO=OFF", "-DPS2X_ENABLE_SCCACHE=OFF",
              "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
              *[f"-DFETCHCONTENT_SOURCE_DIR_{name}={path}" for name, path in sources.items()]],
             ("ps2_recomp", "raylib", "fmt")),
            (root / "tools/parallel_gs_check", "graphics",
             [f"-DPARALLEL_GS_SOURCE={build / 'parallel-gs-source'}"],
             ("granite-vulkan", "granite-volk", "granite-util", "granite-math"))):
        subprocess.run(["cmake", "-S", str(source), "-B", str(output / folder), *common, *options],
                       check=True, env=environment)
        subprocess.run(["cmake", "--build", str(output / folder), "--parallel", str(jobs), "--target", *targets],
                       check=True, env=environment)
    libraries = []
    for name in ("raylib", "fmt", "granite-vulkan", "granite-volk", "granite-util", "granite-math"):
        matches = list(output.rglob("lib" + name + ".a"))
        if len(matches) != 1:
            raise ValueError("Expected exactly one library: " + name)
        libraries.append(matches[0])
    return output / "ps2recomp/ps2xRecomp/ps2_recomp", libraries


def compile_options(command, relocate):
    """Keep the graph's code-generation options; drop outputs, dependency files, PCH and LTO."""
    arguments = shlex.split(command)[1:]
    options, position = [], 0
    while position < len(arguments):
        argument = arguments[position]
        position += 1
        if argument in {"-o", "-c", "-MF", "-MT", "-Xclang"}:
            position += 1
            continue
        prefix = next((p for p in ("-isystem", "-I") if argument.startswith(p)), None)
        if prefix:
            value = argument.removeprefix(prefix)
            if not value:
                value = arguments[position]
                position += 1
            # The graph lists include directories that a pinned dependency override leaves unused.
            if Path(value).is_dir():
                options.append("-I" + relocate(value))
        elif argument.startswith(("-D", "-O", "-std=", "-m")) or (
                argument.startswith("-f") and not argument.startswith(("-flto", "-fpch", "-fuse-ld"))):
            options.append(argument)
    return options


class Graph:
    """The development build of one game and how its paths map into a player's private workspace."""

    def __init__(self, root, build, game):
        self.root, self.build, self.game = root, build, game
        if game == "file2":
            work = build / "file2"
            self.project = work / "project"
            self.generated = self.project / "recomp/config/output_file2"
        else:
            work = build
            self.project = root
            self.generated = build / "generated"
        self.executable = EXECUTABLES[game]
        self.recomp = work / "game/recomp"
        self.runtime = json.loads((work / "ps2recomp/compile_commands.json").read_text())
        self.commands = json.loads((work / "game/compile_commands.json").read_text())
        generated = ("output", "output_extra", "output_ovl", "output_overlay", "local_source_catalogues")
        # Longest prefixes first: the build directory may be inside the repository.
        self.mapping = [
            *[(self.generated / name, "{generated}/" + name) for name in generated],
            (work / "vu/specialized", "{generated}/vu/specialized"),
            (work / "vu/whole-registered", "{generated}/vu/whole"),
            (self.recomp / "anisotropic-shaders", "{work}/project/dependencies/anisotropic-shaders"),
            (work / "ps2recomp/_deps", "{work}/project/dependencies"),
            (build / "elfio-source", "{work}/project/dependencies/elfio-source"),
            (build / "parallel-gs-source", "{work}/project/dependencies/parallel-gs-source")]

    def relocate(self, value):
        path = Path(value).resolve()
        for folder, target in self.mapping:
            if path.is_relative_to(folder):
                return (target + "/" + path.relative_to(folder).as_posix()).removesuffix("/.")
        if path.is_relative_to(self.project) and (self.project != self.root or not path.is_relative_to(self.build)):
            return ("{work}/project/" + path.relative_to(self.project).as_posix()).removesuffix("/.")
        raise ValueError("Build references an unexported external path: " + str(path))

    def camera_libraries(self):
        # The camera links the scenario library and its transitive dependencies.
        # compile_commands.json also contains unrelated, excluded native targets.
        output = subprocess.check_output(
            ["ninja", "-C", str(self.recomp.parent), "-t", "query", "recomp/" + self.executable],
            text=True)
        targets = sorted(set(re.findall(r"/lib(reo_native_\w+)\.a$", output, re.MULTILINE)))
        if "reo_native_gameplay_scenario" not in targets:
            raise ValueError("Camera build is missing the native scenario library")
        return targets

    def rows(self, target, commands=None):
        marker = "/" + target + ".dir/"
        return [row for row in (commands or self.commands) if marker in "/" + row["output"]]


def tracked_sources(root):
    """Authored files only: published sources plus the patched PS2Recomp tree."""
    def files(folder, *options):
        output = subprocess.check_output(["git", "ls-files", "-z", *options], cwd=folder)
        return [name for name in output.decode().split("\0") if name]
    dependency = "third_party/PS2Recomp"
    names = {name for name in files(root) if name != dependency}
    names.update(dependency + "/" + name for name in
                 files(root / dependency, "--cached", "--others", "--exclude-standard"))
    return {name for name in names if not name.startswith(PRIVATE) and (root / name).is_file()}


def plan_units(graph, tracked, reconstructed, add_source):
    """Translate the graph into plan units; return them with the generated group options."""
    units, generated, generated_options = [], set(), None
    prefix = "{work}/project/"

    def add(name, source, row, archive=None):
        place = graph.relocate(source)
        relative = place.removeprefix(prefix)
        if place.startswith(prefix) and relative not in reconstructed:
            if relative not in tracked:
                raise ValueError("Only tracked authored sources may enter the kit: " + relative)
            add_source(relative)
        unit = {"id": name + str(len(units)), "sources": [place],
                "options": compile_options(row["command"], graph.relocate)}
        if archive:
            unit["archive"] = archive
        units.append(unit)

    for row in graph.rows(graph.executable):
        source = Path(row["file"]).resolve()
        if source.name.startswith("cmake_pch"):
            continue
        members = [source]
        if "Unity" in source.parts:
            members = [Path(name).resolve() for name in re.findall(r'^#include "(.+)"$', source.read_text(), re.M)]
        places = [graph.relocate(member) for member in members]
        folders = {place.split("/")[1] if place.startswith("{generated}/") else None for place in places}
        if folders <= {"output", "output_extra", "output_ovl", "output_overlay"}:
            generated.update(places)
            options = compile_options(row["command"], graph.relocate)
            if generated_options not in (None, options):
                raise ValueError("Generated sources need one set of compile options")
            generated_options = options
        elif len(members) == 1:
            add("authored", source, row)
        else:
            raise ValueError("Authored sources must not share a unity batch: " + str(source))
    if any(Path(row["file"]).name == "room_camera_adapter.cpp" for row in graph.rows(graph.executable)):
        for target in graph.camera_libraries():
            rows = graph.rows(target)
            if not rows:
                raise ValueError("Missing compile commands for " + target)
            for row in rows:
                add("native", Path(row["file"]).resolve(), row, target)
    for target, archive in (("reo_parallel_backend_native", "backend"),
                            ("reo_parallel_gs_resident_native", "resident")):
        for row in graph.rows(target):
            add("backend", Path(row["file"]).resolve(), row, archive)
    for row in graph.rows("ps2_runtime", graph.runtime):
        add("runtime", Path(row["file"]).resolve(), row, "runtime")
    return units, generated, generated_options


def source_groups(graph, generated, options):
    groups = [{"id": name, "root": "{generated}/" + folder, "pattern": pattern, "batch": batch, "options": options}
              for name, folder, pattern, batch in (
                  ("main", "output", "*.cpp", GENERATED_BATCH_SIZE),
                  ("overlay", "output_ovl", "**/*.cpp", GENERATED_BATCH_SIZE),
                  ("extra", "output_extra", "*.cpp", GENERATED_BATCH_SIZE),
                  ("legacy", "output_overlay", "*.cpp", 1))]
    selected = {graph.relocate(path) for group in groups
                for path in (graph.generated / Path(group["root"]).name).glob(group["pattern"])}
    if selected != generated:
        raise ValueError("Source groups differ from the generated sources in the build graph: " +
                         ", ".join(sorted(selected ^ generated)[:8]))
    return groups


def export(root, build, archives, output, game="file1", jobs=4):
    root, build, archives, output = (Path(path).resolve() for path in (root, build, archives, output))
    if output.exists():
        raise FileExistsError("Build kit outputs are immutable; choose a fresh directory")
    graph = Graph(root, build, game)
    profile = GAMES[game]
    metadata = root / "recomp/config" / ("file2" if game == "file2" else "")
    recipes = json.loads((metadata / "local_source_recipes.json").read_text())
    if recipes.get("elfSha256") != profile["sha256"]:
        raise ValueError("Source recipes target a different game ELF")
    clang, sysroot, python = (extract(archives, name) for name in ("clang", "sysroot", "python"))
    recompiler, libraries = build_dependencies(root, build, clang, sysroot, archives / "dependencies", jobs)
    kit = output.with_name(output.name + ".pending")
    if kit.exists():
        raise FileExistsError(f"Inspect and remove the interrupted export: {kit}")
    kit.mkdir(parents=True)

    tracked = tracked_sources(root)
    units, generated, options = plan_units(
        graph, tracked, {recipe["destination"] for recipe in recipes["recipes"]},
        lambda name: copy(graph.project / name, kit / "source" / name))
    for name in tracked:
        if Path(name).suffix in HEADERS:
            copy(root / name, kit / "source" / name)
    dependencies = [(build / name, name) for name in ("elfio-source", "parallel-gs-source")]
    dependencies += [(build / "ps2recomp/_deps" / name, name) for name in ("fmt-src", "raylib-src")]
    dependencies += [(graph.recomp / "anisotropic-shaders", "anisotropic-shaders")]
    for folder, name in dependencies:
        for source in folder.rglob("*"):
            relative = source.relative_to(folder)
            if not source.is_file() or ".git" in relative.parts:
                continue
            if source.suffix in HEADERS:
                copy(source, kit / "source/dependencies" / name / relative)
            elif source.name.lower().startswith(("license", "licence", "copying", "copyright")):
                copy(source, kit / "notices/upstream" / name / relative)
    compat = "tools/local_build/linux_sdk/glibc_compat.cpp"
    copy(root / compat, kit / "source" / compat)
    units.append({"id": "glibcCompat", "sources": ["{work}/project/" + compat]})

    stage_clang(clang, kit / "toolchain")
    package_files = stage_sysroot(sysroot, kit / "toolchain/sysroot")
    stage_python(python, kit / "tools/python")
    copy(recompiler, kit / "tools/ps2_recomp")
    independent = []
    for library in libraries:
        target = copy(library, kit / "libraries" / library.name)
        independent.append({"path": "{kit}/libraries/" + target.name, "sha256": digest(target),
                            "provenance": "third-party"})
    shaders = []
    for source in sorted((graph.recomp / (graph.executable + "-present-shaders")).glob("*.spv")):
        copy(source, kit / "shaders" / source.name)
        shaders.append({"source": "{kit}/shaders/" + source.name, "destination": "reo-gpu-present/" + source.name})
    if not shaders:
        raise FileNotFoundError("The build has no presentation shaders")
    plan = {"format": 1, "architecture": "linux-x64", "game": game, "elfSha256": profile["sha256"],
            "runtimeAbi": "outbreak-linux-1" if game == "file1" else "outbreak-file2-linux-1",
            "compiler": "{kit}/toolchain/bin/clang++", "archiver": "{kit}/toolchain/bin/llvm-ar",
            "compileOptions": ["--sysroot={kit}/toolchain/sysroot", "-stdlib=libc++"],
            "units": units, "sourceGroups": source_groups(graph, generated, options),
            "independentInputs": independent,
            "linkOptions": ["--sysroot={kit}/toolchain/sysroot", *LINK, "-lOpenGL", "-lGLX", "-lX11",
                            "-lpthread", "-ldl", "-lrt", "-lm"],
            "copyOutputs": shaders}
    (kit / "compile-plan-linux.json").write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")

    for source in [*metadata.glob("local_*.json"), metadata / "extra_functions.csv",
                   metadata / profile["functions"], metadata / profile["policy"]]:
        copy(source, kit / "metadata" / source.name)
    for source in (metadata / "overlay_maps").glob("*.csv"):
        copy(source, kit / "metadata/overlay_maps" / source.name)
    for folder in ("tools/local_build", "tools/vu_whole_aot"):
        for source in (root / folder).glob("*.py"):
            if not source.name.startswith("test_"):
                copy(source, kit / folder / source.name)
    copy(root / "tools/overlay_extract.py", kit / "tools/overlay_extract.py")
    copy(root / "tools/vu_whole_aot/vu_math_helpers.h", kit / "tools/vu_whole_aot/vu_math_helpers.h")

    for name in ("LICENSE", "NOTICE.md"):
        copy(root / name, kit / "notices" / name)
    for folder, name in ((root / "LICENSES", "LICENSES"), (clang / "distro-info/licenses", "toolchain/clang")):
        for source in folder.rglob("*"):
            if source.is_file():
                # seal_linux.py reserves .lib for Windows archives; COPYING.LIB is a licence text.
                suffix = ".txt" if source.suffix.lower() == ".lib" else ""
                copy(source, kit / "notices" / name / (source.relative_to(folder).as_posix() + suffix))
    for package in SYSROOT_PACKAGES:
        copy(sysroot / "debian" / package / "DEBIAN/control", kit / "notices/toolchain/sysroot" / (package + ".txt"))
    (kit / "notices/LINUX-TOOLCHAIN.json").write_text(json.dumps(
        [{"component": name, "archive": pin["name"], "sha256": pin["sha256"], "url": pin["url"]}
         for name, pin in ARCHIVES.items()], indent=2) + "\n", encoding="utf-8")
    fetched = build / "ps2recomp/_deps"
    export_sources(root, kit, root / "third_party/PS2Recomp", [
        *[(name, fetched / (name + "-src")) for name in ("raylib", "fmt", "libdwarf", "rabbitizer", "toml11")],
        ("ELFIO", build / "elfio-source"), ("parallel-gs", build / "parallel-gs-source"),
        ("PS2Recomp", root / "third_party/PS2Recomp")])
    stage_sources(archives, kit, {package: ["toolchain/sysroot/" + path for path in paths]
                                  for package, paths in package_files.items()})
    kit.rename(output)
    print(f"Exported {len(units)} runtime units plus generated source groups; no game objects/executable")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--build", type=Path, required=True, help="Completed tools/linux/build.py directory")
    parser.add_argument("--archives", type=Path, required=True,
                        help="Folder with the pinned Clang, sysroot and Python archives")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--game", choices=sorted(GAMES), default="file1")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    export(args.root, args.build, args.archives, args.output, args.game, args.jobs)
