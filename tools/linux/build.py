#!/usr/bin/env python3
"""Build File #1 natively on Linux x86-64 from an owned ISO (development only).

Mirrors tools/macos/build.py: the same pinned dependencies, runtime patches and
local game generation, with Linux choices for presentation (Vulkan through an
X11 surface, which also runs under XWayland), input (raylib/GLFW keyboard, SDL2
game controllers) and compilers (clang). The modern camera links a Release build
of game/native. Disc-derived code stays in git-ignored locations
(build-linux/ and the recomp/config/output* links).
"""

import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools/local_build"), str(ROOT / "tools/macos")]
# Pinned revisions and the patch/receipt logic are shared with the macOS developer build.
from build import (ELFIO_PIN, GS_PIN, PS2_PIN, TOML11_PIN,  # noqa: E402
                   prepare, run, sha, source_state)
from generate_game import generate  # noqa: E402
from generate_queue_control import generate as generate_queue  # noqa: E402
from import_iso import import_iso  # noqa: E402
from reconstruct_vu import reconstruct  # noqa: E402
from source_recipes import apply_plan  # noqa: E402

GRANITE_PIN = "16e7395f6a4858c1783dbf6f521f90b9d5f82ac5"
TOOLS = ("git", "cmake", "ninja", "clang", "clang++", "glslangValidator", "spirv-val")
# game/native libraries behind the modern camera (recomp/overrides/native_camera and
# native_gameplay adapters); their dependencies build with them.
NATIVE_CAMERA_TARGETS = ("reo_native_gameplay_scenario", "reo_native_gameplay_world",
                         "reo_native_gameplay_actors")


def compilers():
    return {"CC": shutil.which("clang"), "CXX": shutil.which("clang++")}


APPLIED = "reo-linux-applied-patches"


def prepare_patched(path, url, pin, patch_directory):
    """prepare(), and after the patch series changed (a pull), undo the series recorded
    when it was applied here and apply the current one. Local edits to the dependency
    still stop the build: undoing needs the tree exactly as the recorded series left it."""
    patches = sorted(patch_directory.glob("*.patch"))
    identity = sha(b"".join(p.name.encode() + p.read_bytes() for p in patches))
    if (path / ".git").exists():
        git_directory = Path(subprocess.check_output(
            ["git", "rev-parse", "--absolute-git-dir"], cwd=path).decode().strip())
        receipt, recorded = git_directory / "reo-macos-patches.json", git_directory / APPLIED
        saved = json.loads(receipt.read_text()) if receipt.exists() else None
        if saved and saved["patches"] != identity:
            applied = sorted(recorded.glob("*.patch")) if recorded.is_dir() else []
            if not applied or saved["source"] != source_state(path, applied):
                raise RuntimeError(f"Patches for {path} changed and its sources differ from the series "
                                   "applied earlier; preserve local edits, then clean that checkout")
            print(f"Patch series changed: re-applying to {path}", flush=True)
            for patch in reversed(applied):
                payload = patch.read_bytes().replace(b"\r\n", b"\n")
                run("git", "apply", "-R", "--check", "-", cwd=path, input=payload)
                run("git", "apply", "-R", "-", cwd=path, input=payload)
            if subprocess.run(["git", "diff", "--quiet"], cwd=path).returncode:
                raise RuntimeError(f"{path} is not clean after undoing the earlier patch series")
            for patch in patches:
                payload = patch.read_bytes().replace(b"\r\n", b"\n")
                run("git", "apply", "--check", "-", cwd=path, input=payload)
                run("git", "apply", "-", cwd=path, input=payload)
            receipt.write_text(json.dumps({"patches": identity, "source": source_state(path, patches)}, indent=2))
    prepare(path, url, pin, patch_directory)
    git_directory = Path(subprocess.check_output(
        ["git", "rev-parse", "--absolute-git-dir"], cwd=path).decode().strip())
    recorded = git_directory / APPLIED
    if sorted(p.name for p in recorded.glob("*.patch")) != [p.name for p in patches] or any(
            (recorded / p.name).read_bytes() != p.read_bytes() for p in patches):
        shutil.rmtree(recorded, ignore_errors=True)
        recorded.mkdir()
        for patch in patches:
            shutil.copyfile(patch, recorded / patch.name)


def prepare_dependencies(build):
    ps2 = ROOT / "third_party/PS2Recomp"
    gs = build / "parallel-gs-source"
    elfio = build / "elfio-source"
    prepare_patched(ps2, "https://github.com/sp00nznet/PS2Recomp.git", PS2_PIN,
                    ROOT / "third_party/patches/ps2recomp")
    prepare_patched(gs, "https://github.com/Arntzen-Software/parallel-gs.git", GS_PIN,
                    ROOT / "third_party/patches/parallel-gs")
    run("git", "submodule", "update", "--init", "Granite", cwd=gs)
    granite = gs / "Granite"
    prepare_patched(granite, "https://github.com/Themaister/Granite.git", GRANITE_PIN,
                    ROOT / "third_party/patches/granite")
    run("git", "submodule", "update", "--init", "third_party/khronos/vulkan-headers",
        "third_party/volk", "third_party/rapidjson", "third_party/stb/stb", cwd=granite)
    prepare(elfio, "https://github.com/serge1/ELFIO.git", ELFIO_PIN)
    toml11 = build / "ps2recomp/_deps/toml11-src"
    prepare(toml11, "https://github.com/ToruNiina/toml11.git", TOML11_PIN)
    return ps2, gs, elfio, toml11


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path)
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    parser.add_argument("--build", type=Path, default=ROOT / "build-linux")
    parser.add_argument("--vulkan-min", default="1.4.304",
                        help="oldest Vulkan SDK (glslang/spirv-val) accepted for shader compilation")
    parser.add_argument("--deps-only", action="store_true",
                        help="fetch and patch the pinned dependencies, then stop")
    args = parser.parse_args()
    if sys.platform != "linux" or platform.machine() not in ("x86_64", "AMD64"):
        parser.error("Run natively on Linux x86-64")
    if sys.version_info < (3, 11):
        parser.error("The developer build requires Python 3.11 or newer")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if not args.deps_only and not args.iso:
        parser.error("--iso is required (the supported NTSC-U File #1 v2.00 disc)")
    needed = ("git",) if args.deps_only else TOOLS
    missing = [tool for tool in needed if not shutil.which(tool)]
    if missing:
        parser.error("Missing developer tools: " + ", ".join(missing) +
                     " (Fedora: sudo dnf install clang glslang spirv-tools vulkan-headers vulkan-loader-devel)")
    build = args.build.resolve()
    build.mkdir(parents=True, exist_ok=True)
    ps2, gs, elfio, toml11 = prepare_dependencies(build)
    if args.deps_only:
        print("Dependencies prepared in", build)
        return
    build_file1(args, build, ps2, gs, elfio, toml11)


def link_generated(metadata, generated):
    # Authored instrumentation retains its reviewed relative include paths (git-ignored links).
    for name in ("output", "output_extra", "output_overlay", "output_ovl"):
        link = metadata / name
        target = generated / name
        if link.exists() or link.is_symlink():
            if not link.is_symlink() or link.resolve() != target:
                raise RuntimeError(f"Existing generated directory preserved: {link}")
        else:
            link.symlink_to(target, target_is_directory=True)


def verify_generated(generated, elf, recompiler):
    record = json.loads((generated / "generation.json").read_text())
    if record["elfSha256"] != sha(elf.read_bytes()) or record["recompilerSha256"] != sha(recompiler.read_bytes()):
        raise RuntimeError("Generated sources belong to a different disc or recompiler; "
                           "preserve them and use a fresh build directory")
    for item in record["files"]:
        if sha((generated / item["path"]).read_bytes()) != item["sha256"]:
            raise RuntimeError("Generated source changed: " + item["path"])


def build_file1(args, build, ps2, gs, elfio, toml11):
    env = dict(os.environ, **compilers())
    disc = import_iso(args.iso, build / "imports")
    elf = disc / "SLUS_207.65"
    metadata = ROOT / "recomp/config"
    run(sys.executable, ROOT / "tools/local_build/generate_catalogues.py", "--elf", elf,
        "--manifest", metadata / "local_source_catalogues.json", "--output",
        ps2 / "ps2xRuntime/src/lib/local_source_catalogues")
    run("cmake", "-S", ps2, "-B", build / "ps2recomp", "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release", "-DPS2X_LINUX_XLIB_PRESENT=ON",
        "-DPS2X_BUILD_RECOMP=ON", "-DPS2X_BUILD_RUNTIME=ON",
        "-DPS2X_BUILD_ANALYZER=OFF", "-DPS2X_BUILD_TEST=OFF", "-DPS2X_BUILD_STUDIO=OFF",
        # The game links raylib statically; GLFW is pinned to X11 at run time (XWayland on Wayland).
        "-DGLFW_BUILD_WAYLAND=OFF", "-DGLFW_BUILD_X11=ON",
        # The runtime uses SSE4.1 intrinsics, which MSVC allows without a flag.
        "-DCMAKE_C_FLAGS=-msse4.1", "-DCMAKE_CXX_FLAGS=-msse4.1",
        "-DFETCHCONTENT_UPDATES_DISCONNECTED=ON", f"-DFETCHCONTENT_SOURCE_DIR_ELFIO={elfio}",
        f"-DFETCHCONTENT_SOURCE_DIR_TOML11={toml11}", env=env)
    run("cmake", "--build", build / "ps2recomp", "--target", "ps2_recomp", "ps2_runtime",
        "--parallel", args.jobs)
    run("cmake", "-S", ROOT / "tools/parallel_gs_check", "-B", build / "graphics", "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release", f"-DPARALLEL_GS_SOURCE={gs}", env=env)
    run("cmake", "--build", build / "graphics", "--target", "parallel_gs_check", "--parallel", args.jobs)
    controls = Path(tempfile.mkdtemp(prefix="parallel-gs-controls-", dir=build))
    run(build / "graphics/parallel_gs_check", controls)
    recompiler = build / "ps2recomp/ps2xRecomp/ps2_recomp"
    generated = build / "generated"
    if generated.exists():
        verify_generated(generated, elf, recompiler)
    else:
        generate(recompiler, disc, metadata, generated, args.jobs)
    apply_plan(elf, generated, metadata / "local_source_recipes.json", ROOT)
    link_generated(metadata, generated)
    generate_queue(elf, metadata / "local_queue_control.json",
                   ROOT / "tools/parallel_gs_backend/resident_geometry/upstream/queue_control_body.inc")
    vu = build / "vu"
    if not vu.exists():
        reconstruct(elf, metadata / "local_vu_images.json", vu)
    whole = vu / "whole-registered"
    if not whole.exists():
        run(sys.executable, ROOT / "tools/vu_whole_aot/generate.py", "--collection", vu, "--out", whole)
    native = build / "native"
    run("cmake", "-S", ROOT / "game/native", "-B", native, "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF", env=env)
    run("cmake", "--build", native, "--target", *NATIVE_CAMERA_TARGETS, "--parallel", args.jobs)
    run("cmake", "-S", ROOT, "-B", build / "game", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        f"-DREO_LINUX_NATIVE_DIR={native}",
        f"-DPS2RECOMP_BUILD={build / 'ps2recomp'}", f"-DREO_RECOMP_CONFIG_ROOT={generated}",
        "-DREO_BUILD_GPU_GS=ON", f"-DREO_PARALLEL_GS_SOURCE={gs}",
        f"-DREO_PARALLEL_GS_BUILD={build / 'graphics'}", "-DREO_RECOMP_PCH=ON",
        f"-DREO_VULKAN_SDK_MIN={args.vulkan_min}",
        f"-DREO_VU_SPECIALIZED_SOURCE={vu / 'specialized/reo_vu_specialized_generated.cpp'}",
        f"-DREO_VU_WHOLE_SOURCE={whole / 'reo_vu_whole_registered_generated.cpp'}", env=env)
    run("cmake", "--build", build / "game", "--target", "reo_recomp", "--parallel", args.jobs)
    executable = build / "game/recomp/reo_recomp"
    record = {
        "format": 1, "iso": str(args.iso.resolve()), "data": str(disc),
        "executable": str(executable), "executableSha256": sha(executable.read_bytes()),
        "gameplayValidated": False, "performanceMeasured": False}
    # The launcher reads build-linux/native-build.json (launcher/shared/PlatformPaths.cs).
    (build / "native-build.json").write_text(json.dumps(record, indent=2))
    print("Native Linux build complete:", executable)


if __name__ == "__main__":
    main()
