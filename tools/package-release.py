#!/usr/bin/env python3
"""Assemble verified native builds without reading a player's run directory."""

import argparse
import filecmp
import hashlib
import json
import shutil
import struct
import tarfile
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = {"linux": "linux/amd64", "windows": "windows/amd64", "android": "android/aarch64"}
MODS = ("bfoundry", "baudio", "bgraphics", "gameplay-enhancements")
LIBRARIES = ("bRunnerCore", "bJIT", "bKRNL", "asmjit", "Zydis", "Zycore")
LICENSES = ("bKRNL/LICENSE", "bJIT/LICENSE", "SDL/LICENSE.txt", "json/LICENSE.MIT",
            "bJIT/vendor/asmjit/LICENSE.md", "bJIT/vendor/zydis/LICENSE",
            "bJIT/vendor/zydis/dependencies/zycore/LICENSE")


def check_binary(path, system):
    with path.open("rb") as binary:
        header = binary.read(64)
        if system == "windows":
            binary.seek(struct.unpack_from("<I", header, 60)[0])
            if header[:2] == b"MZ" and binary.read(6) == b"PE\0\0\x64\x86":
                return
        elif header[:6] == b"\x7fELF\x02\x01" and header[18] == (183 if system == "android" else 62):
            return
    raise ValueError(f"Wrong architecture for {system} in {path}")


def assemble(roots, name, staging):
    """Merge common assets only if identical and take each ABI from its own build."""
    target = staging / name
    manifest = None
    for system, abi in TARGETS.items():
        packages = [path for root in roots[system] for path in
                    (root.glob("bundled/bfoundry@*") if name == "bfoundry" else [root / name])
                    if (path / "mod.json").is_file()]
        if len(packages) != 1:
            raise ValueError(f"Expected one {system} build of {name}, found {packages}")
        source = packages[0]
        current = json.loads((source / "mod.json").read_text())
        if current["id"] != name or (manifest and current != manifest):
            raise ValueError(f"Inconsistent manifest in {source}")
        if bool(current.get("is_runtime")) != (name == "bfoundry"):
            raise ValueError(f"Invalid runtime flag in {source}")
        manifest = current
        lib = Path("lib") / abi
        executable = Path(current["executables"][system])
        if executable.parent != lib:
            raise ValueError(f"Wrong ABI directory in {source}")
        check_binary(source / executable, system)
        for item in ("mod.json", "LICENSE", "assets", "licences", lib):
            folder = source / item
            if not folder.exists() and item == "licences":
                continue
            for file in (folder.rglob("*") if folder.is_dir() else [folder]):
                relative = file.relative_to(source)
                if relative.parts[:2] == ("assets", "textures"):
                    continue
                if file.is_symlink() or file.suffix.lower() in {".iso", ".xbe", ".pcm", ".bks", ".pdb"} or file.name in {"settings.json", "enabled.json"}:
                    raise ValueError(f"Unexpected package entry {file}")
                if file.is_dir():
                    continue
                output = target / relative
                if output.exists() and not filecmp.cmp(output, file, shallow=False):
                    if file.suffix == ".txt" and output.read_text() == file.read_text():
                        continue
                    raise ValueError(f"Conflicting shared asset {file}")
                output.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(file, output)
    return manifest


def zip_tree(folder, destination):
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED, compresslevel=5) as archive:
        for file in sorted(folder.rglob("*")):
            if file.is_file():
                archive.write(file, file.relative_to(folder))


def desktop(system, binaries, staging, packages, output, version):
    name = f"bRunner-{version}-{system}-amd64"
    folder = staging / name
    folder.mkdir()
    windows = system == "windows"
    files = ["bRunner.exe" if windows else "brunner"]
    files.extend(f"{stem}.dll" if windows else f"lib{stem}.so" for stem in LIBRARIES)
    for file in files:
        check_binary(binaries / file, system)
        shutil.copy2(binaries / file, folder)
    shutil.copy2(binaries / "brunner.png", folder)
    shutil.copy2(ROOT / "LICENSE", folder)
    (folder / "licences").mkdir()
    for license_path in LICENSES:
        source = ROOT / "vendor" / license_path
        shutil.copy2(source, folder / "licences" / (source.parent.name + ".txt"))
    for mod, manifest in packages.items():
        base = folder / "mods"
        if manifest.get("is_runtime"):
            base /= "bundled"
        package = base / (mod + "@" + manifest["version"])
        for item in ("mod.json", "LICENSE", "assets", "licences", "lib/" + TARGETS[system]):
            source = staging / mod / item
            dest = package / item
            if source.is_dir():
                shutil.copytree(source, dest)
            elif source.is_file():
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, dest)
    worker = staging / "baudio/lib/linux/amd64"
    if not windows and (worker / "libstdc++.so.6").exists():
        for lib in ("libstdc++.so.6", "libgcc_s.so.1"):
            shutil.copy2(worker / lib, folder)
        shutil.copy2(staging / "baudio/assets/licenses/GCC.txt", folder / "licences/GCC.txt")
    if windows:
        zip_tree(folder, output / (name + ".zip"))
    else:
        with tarfile.open(output / (name + ".tar.gz"), "w:gz", compresslevel=5) as archive:
            archive.add(folder, arcname=name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for system in TARGETS:
        parser.add_argument("--" + system, type=Path, action="append", required=True, help="Clean staged mods root")
    parser.add_argument("--linux-bin", type=Path, required=True)
    parser.add_argument("--windows-bin", type=Path, required=True)
    parser.add_argument("--gcc-runtime", type=Path, help="Linux GCC library directory with libstdc++ and libgcc_s")
    parser.add_argument("--gcc-exception", type=Path, help="Corresponding GCC Runtime Library Exception")
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output
    if output.exists() and any(output.iterdir()):
        parser.error("Use an empty output directory for each release")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        staging = Path(temp)
        packages = {mod: assemble(vars(args), mod, staging) for mod in MODS}
        if args.gcc_runtime:
            if not args.gcc_exception:
                parser.error("--gcc-runtime requires --gcc-exception")
            # The generation worker is a separate process with its own $ORIGIN.
            for lib in ("libstdc++.so.6", "libgcc_s.so.1"):
                check_binary(args.gcc_runtime / lib, "linux")
                shutil.copy2(args.gcc_runtime / lib, staging / "baudio/lib/linux/amd64")
            shutil.copy2(args.gcc_exception, staging / "baudio/assets/licenses/GCC.txt")
        mods = output / "mods"
        mods.mkdir(exist_ok=True)
        runner = output / "bRunner"
        runner.mkdir(exist_ok=True)
        with zipfile.ZipFile(runner / f"bRunner-{args.version}-mods.bpack", "w") as pack:
            for mod, manifest in packages.items():
                archive = mods / (mod + "-" + manifest["version"] + ".bmod")
                zip_tree(staging / mod, archive)
                if not manifest.get("is_runtime"):
                    pack.write(archive, archive.name)
        for platform in ("linux", "windows"):
            desktop(platform, getattr(args, platform + "_bin"), staging, packages, runner, args.version)
        with zipfile.ZipFile(args.apk) as apk:
            expected = {"lib/arm64-v8a/lib" + lib + ".so" for lib in (*LIBRARIES, "main", "c++_shared", "bFoundry")}
            if {name for name in apk.namelist() if name.endswith(".so")} != expected:
                raise ValueError("Unexpected native libraries in APK")
            if [name for name in apk.namelist() if name.endswith("/mod.json")] != ["assets/bundled/bfoundry/libbFoundry.so/mod.json"]:
                raise ValueError("APK must bundle only bFoundry")
        shutil.copy2(args.apk, runner / f"bRunner-{args.version}-android-aarch64.apk")
        with (runner / "SHA256SUMS").open("w") as sums:
            for file in sorted(runner.iterdir()):
                if file.name != "SHA256SUMS":
                    with file.open("rb") as stream:
                        print(hashlib.file_digest(stream, "sha256").hexdigest(), " " + file.name, file=sums)


if __name__ == "__main__":
    main()
