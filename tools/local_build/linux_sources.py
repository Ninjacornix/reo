"""Licences and exact sources of every third-party file in the linux-x64 build kit.

linux_sdk/sources.json pins them. Copyleft sources travel inside the kit; the
others are cited by URL and SHA-256.
"""

import argparse
from fnmatch import fnmatchcase
import json
from pathlib import Path
import re
import shutil
import tarfile
import urllib.request
import zipfile

from compile_game import digest

PINS = Path(__file__).with_name("linux_sdk") / "sources.json"
RECORD = "notices/linux-components.json"
SDK_ARCHIVE = "independent-sdk-sources.zip"
THIRD_PARTY = ("toolchain/", "libraries/", "tools/python/", "tools/ps2_recomp")


def fetch(archives, name, pin):
    """Return a pinned source archive, downloading it on first use."""
    target = archives / "sources" / name
    if not target.is_file():
        target.parent.mkdir(parents=True, exist_ok=True)
        pending = target.with_name(name + ".pending")
        with urllib.request.urlopen(pin["url"], timeout=60) as response, pending.open("wb") as stream:
            shutil.copyfileobj(response, stream)
        pending.rename(target)
    if digest(target) != pin["sha256"]:
        raise ValueError(f"Source archive differs from its pin; inspect and remove {target}")
    return target


def stage(archives, kit, package_files, pins=PINS):
    """Copy licence texts and copyleft sources, and record which component each kit file belongs to."""
    archives, notices = Path(archives), Path(kit) / "notices"
    pins = json.loads(Path(pins).read_text(encoding="utf-8"))
    components = []
    for pin in pins["components"]:
        component = {key: pin[key] for key in ("name", "version", "licence", "requires") if key in pin}
        component["files"] = sorted(pin.get("files", []) + [
            path for package in pin.get("packages", []) for path in package_files[package]])
        component["notices"], component["sources"] = [], []
        for notice in pin["notices"]:
            archive, _, member = notice.partition("/")
            if archive in pins["archives"]:
                with tarfile.open(fetch(archives, archive, pins["archives"][archive])) as stream:
                    text = stream.extractfile(member).read()
                # seal_linux.py reserves .lib for Windows archives; COPYING.LIB is a licence text.
                notice = f"components/{pin['name']}/{Path(member).name.removesuffix('.txt')}.txt"
                target = notices / notice
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(text)
            component["notices"].append(notice)
        for name in pin["sources"]:
            if name not in pins["archives"]:
                component["sources"].append({"path": name})
                continue
            source = {"archive": name, **pins["archives"][name]}
            if pin.get("bundled"):
                source["path"] = "sources/" + name
                (notices / "sources").mkdir(parents=True, exist_ok=True)
                shutil.copyfile(fetch(archives, name, source), notices / source["path"])
            component["sources"].append(source)
        components.append(component)
    (Path(kit) / RECORD).write_text(json.dumps(components, indent=1) + "\n", encoding="utf-8")


def native(path):
    with path.open("rb") as stream:
        return stream.read(8).startswith((b"\x7fELF", b"!<arch>\n"))


def verify(kit):
    """Reject a kit with a third-party file that lacks its licence or its exact source."""
    kit = Path(kit)
    notices = kit / "notices"
    if not (kit / RECORD).is_file():
        raise ValueError("The kit has no component record: " + RECORD)
    components = json.loads((kit / RECORD).read_text(encoding="utf-8"))
    with zipfile.ZipFile(notices / SDK_ARCHIVE) as archive:
        members = {name: archive.getinfo(name).file_size for name in archive.namelist()}

    def has_text(name):
        folder, _, member = name.partition("/")
        if folder == SDK_ARCHIVE:
            return members.get(member, 0) > 0
        return (notices / name).is_file() and (notices / name).stat().st_size > 0

    def has_source(source):
        path = source.get("path", "")
        if path.startswith(SDK_ARCHIVE + "/"):
            return any(name.startswith(path.partition("/")[2] + "/") for name in members)
        pinned = source.get("url", "").startswith("https://") and re.fullmatch("[0-9a-f]{64}", source.get("sha256", ""))
        return bool(pinned) and (not path or (notices / path).is_file() and digest(notices / path) == source["sha256"])

    names = {component["name"] for component in components}
    exact, patterns = set(), []
    for component in components:
        name = component["name"]
        missing = [notice for notice in component["notices"] if not has_text(notice)]
        if missing or not component["notices"]:
            raise ValueError(f"Missing licence text for {name}: " + ", ".join(missing))
        if not component["sources"] or not all(map(has_source, component["sources"])):
            raise ValueError("Missing or altered source for " + name)
        absent = set(component.get("requires", ())) - names
        if absent:
            raise ValueError(f"{name} contains undocumented components: " + ", ".join(sorted(absent)))
        for entry in component["files"]:
            if "*" in entry:
                patterns.append(entry)
            else:
                exact.add(entry)
    present = {path.relative_to(kit).as_posix(): path for path in kit.rglob("*") if path.is_file()}
    for name, path in present.items():
        if not name.startswith(THIRD_PARTY) and not native(path):
            continue
        if name not in exact and not any(fnmatchcase(name, pattern) for pattern in patterns):
            raise ValueError("No licence and source recorded for " + name)
    stale = [entry for entry in sorted(exact) if entry not in present]
    stale += [pattern for pattern in patterns if not any(fnmatchcase(name, pattern) for name in present)]
    if stale:
        raise ValueError("Recorded files are not in the kit: " + ", ".join(stale[:8]))
    return components


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit", type=Path, required=True)
    print(f"Licence and source recorded for {len(verify(parser.parse_args().kit))} components")
