#!/usr/bin/env python3
"""Assemble verified native builds without reading a player's run directory."""

import argparse
import filecmp
import hashlib
import json
import re
import shutil
import struct
import tarfile
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = {"linux": "linux/amd64", "windows": "windows/amd64", "android": "android/aarch64"}
PACK = json.loads((ROOT / "tools/ci/pack.json").read_text())
PLAYER_FILES = {"settings.json", "enabled.json", "session.json", "profile"}
EXCLUDED_SUFFIXES = {".iso", ".xbe", ".pcm", ".bks", ".pdb", ".bmod", ".bpack"}
DIRECT_ASSET_SIZE = 1024 * 1024
LIBRARIES = ("bRunnerCore", "bJIT", "bKRNL", "asmjit", "Zydis", "Zycore", "miniz")
LICENSES = ("bKRNL/LICENSE", "bJIT/LICENSE", "json/LICENSE.MIT", "miniz/LICENSE",
            "bJIT/vendor/asmjit/LICENSE.md", "bJIT/vendor/zydis/LICENSE",
            "bJIT/vendor/zydis/dependencies/zycore/LICENSE")


def check_binary(path, system):
    with path.open("rb") as binary:
        check_header(binary, path, system)


def check_header(binary, path, system):
    header = binary.read(64)
    if system == "windows":
        binary.seek(struct.unpack_from("<I", header, 60)[0])
        if header[:2] == b"MZ" and binary.read(6) == b"PE\0\0\x64\x86":
            return
    elif header[:6] == b"\x7fELF\x02\x01" and header[18] == (183 if system == "android" else 62):
        return
    raise ValueError(f"Wrong architecture for {system} in {path}")


def assemble(roots, name, staging, *, native_shaders=False):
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
        if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", current["version"]):
            raise ValueError(f"Invalid release version in {source}")
        lib = Path("lib") / abi
        executable = Path(current["executables"][system])
        if executable.parent != lib:
            raise ValueError(f"Wrong ABI directory in {source}")
        check_binary(source / executable, system)
        for item in ("mod.json", "LICENSE", "assets", "licences", "licenses", lib):
            folder = source / item
            if not folder.exists() and item in {"licences", "licenses"}:
                continue
            for file in (folder.rglob("*") if folder.is_dir() else [folder]):
                relative = file.relative_to(source)
                if relative.parts[:2] == ("assets", "textures") and not (
                        name == "gameplay-enhancements" and relative.as_posix() in
                        {"assets/textures/glock.bin", "assets/textures/glock.uv", "assets/textures/gold.mask"}):
                    continue
                if file.is_symlink() or file.suffix.lower() in EXCLUDED_SUFFIXES or file.name.lower() in PLAYER_FILES:
                    raise ValueError(f"Unexpected package entry {file}")
                if file.is_dir():
                    continue
                output = target / relative
                # Windows and Linux ship different shader compilers. Use one complete
                # set of Vulkan modules for every ABI, built in the Linux job.
                if native_shaders and name == "bgraphics" and file.suffix == ".spv" and system != "linux":
                    if not output.is_file():
                        raise ValueError(f"Missing Linux shader {relative}")
                    continue
                if output.exists() and not filecmp.cmp(output, file, shallow=False):
                    if file.suffix in {".txt", ".json"} and output.read_text() == file.read_text():
                        continue
                    raise ValueError(f"Conflicting shared asset {file}")
                output.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(file, output)
    return manifest


def published_mod(published, mod, source, runtime_api):
    archives = list(published.glob(mod + "-*.bmod"))
    if len(archives) != 1:
        raise ValueError(f"Expected one published {mod} archive, found {len(archives)}")
    archive = archives[0]
    with zipfile.ZipFile(archive) as package:
        entries = package.namelist()
        if len(entries) != len(set(entries)):
            raise ValueError(f"Duplicate entry in {archive}")
        manifest = json.loads(package.read("mod.json"))
        version = manifest["version"]
        if (manifest["id"] != mod or manifest["uuid"] != source["uuid"]
                or bool(manifest.get("is_runtime")) != (mod == "bfoundry")
                or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version)
                or archive.name != f"{mod}-{version}.bmod"):
            raise ValueError(f"Unexpected mod identity in {archive}")
        api = manifest.get("api_version")
        if type(api) is not int or api != runtime_api:
            raise ValueError(f"{archive.name} declares mod API {api!r}. The bundled runtime requires API {runtime_api}.")
        for system, abi in TARGETS.items():
            path = manifest["executables"][system]
            if Path(path).parent != Path("lib") / abi:
                raise ValueError(f"Wrong ABI directory in {archive}")
            with package.open(path) as binary:
                check_header(binary, path, system)
        for entry in entries:
            path = Path(entry)
            if (not path.parts or path.is_absolute() or ".." in path.parts or "\\" in entry
                    or path.parts[0] not in {"mod.json", "LICENSE", "assets", "lib", "licences", "licenses"}
                    or path.suffix.lower() in EXCLUDED_SUFFIXES or path.name.lower() in PLAYER_FILES):
                raise ValueError(f"Unexpected entry in {archive}")
    return archive


def write_aligned(archive, source, name):
    """Keep direct ranges page-aligned through both layers of the pack."""
    entry = zipfile.ZipInfo.from_file(source, name)
    # A ZIP64 local header has a second extra field for the two 64-bit sizes.
    header = 30 + len(name.encode("utf-8")) + (20 if entry.file_size * 1.05 > zipfile.ZIP64_LIMIT else 0)
    page = 16 * 1024
    padding = -(archive.fp.tell() + header) % page
    if padding:
        if padding < 4:
            padding += page
        entry.extra = struct.pack("<HH", 0xB17E, padding - 4) + bytes(padding - 4)
    with source.open("rb") as src, archive.open(entry, "w") as dst:
        shutil.copyfileobj(src, dst, 1024 * 1024)


def mod_pack(published, destination, runtime_api):
    """Preserve the released files and their checksums in a separate, opt-in pack."""
    if type(runtime_api) is not int or runtime_api < 1:
        raise ValueError("The bundled runtime must declare a positive integer mod API version")
    archives = [published_mod(published, mod, source, runtime_api) for mod, source in PACK.items()]
    with zipfile.ZipFile(destination, "x", zipfile.ZIP_STORED) as pack:
        for archive in archives:
            write_aligned(pack, archive, archive.name)


def zip_tree(folder, destination):
    package = destination.suffix == ".bmod"
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED, compresslevel=5) as archive:
        for file in sorted(folder.rglob("*")):
            if file.is_file():
                relative = file.relative_to(folder)
                library = relative.parts[:3] == ("lib", "android", "aarch64") and file.suffix == ".so"
                # Seeking in a deflated member can require decoding it again from byte zero.
                direct = package and relative.parts[0] == "assets" and file.stat().st_size >= DIRECT_ASSET_SIZE
                if library or direct:
                    write_aligned(archive, file, relative.as_posix())
                else:
                    archive.write(file, relative)


def desktop(system, binaries, staging, runtime, output, version):
    name = f"bRunner-{version}-{system}-amd64"
    folder = staging / name
    folder.mkdir()
    windows = system == "windows"
    files = ["bRunner.exe" if windows else "brunner"]
    files.extend(f"{stem}.dll" if windows else f"lib{stem}.so" for stem in LIBRARIES)
    for file in files:
        check_binary(binaries / file, system)
        shutil.copy2(binaries / file, folder)
    if not windows:
        (folder / "brunner").chmod(0o755)
    shutil.copy2(binaries / "brunner.png", folder)
    shutil.copy2(ROOT / "LICENSE", folder)
    (folder / "licences").mkdir()
    for license_path in LICENSES:
        source = ROOT / "vendor" / license_path
        shutil.copy2(source, folder / "licences" / (source.parent.name + ".txt"))
    package = folder / "mods/bundled" / ("bfoundry@" + runtime["version"])
    for item in ("mod.json", "LICENSE", "assets", "licences", "lib/" + TARGETS[system]):
        source = staging / "bfoundry" / item
        dest = package / item
        if source.is_dir():
            shutil.copytree(source, dest)
        elif source.is_file():
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, dest)
    if not windows and (staging / "gcc").is_dir():
        shutil.copytree(staging / "gcc", folder, dirs_exist_ok=True)
    # Both desktop installers use the same seekable archive. Keep the tarball
    # for Linux users who unpack the distribution with executable modes intact.
    zip_tree(folder, output / (name + ".zip"))
    if not windows:
        with tarfile.open(output / (name + ".tar.gz"), "w:gz", compresslevel=5) as archive:
            archive.add(folder, arcname=name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for system in TARGETS:
        parser.add_argument("--" + system, type=Path, action="append", required=True, help="Clean staged mods root")
    parser.add_argument("--mod", choices=(*PACK, "baudio"), help="Build a single universal .bmod")
    parser.add_argument("--published-mods", type=Path, help="Build the separate .bpack from the published .bmod files")
    parser.add_argument("--native-shaders", action="store_true", help="Use Linux shader outputs across native build hosts")
    parser.add_argument("--linux-bin", type=Path)
    parser.add_argument("--windows-bin", type=Path)
    parser.add_argument("--gcc-runtime", type=Path, help="Linux GCC library directory with libstdc++ and libgcc_s")
    parser.add_argument("--gcc-exception", type=Path, help="Corresponding GCC Runtime Library Exception")
    parser.add_argument("--apk", type=Path)
    parser.add_argument("--version")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not args.mod and not all((args.linux_bin, args.windows_bin, args.apk, args.version)):
        parser.error("Runner packages require both bin directories, APK and version")
    output = args.output
    if output.exists() and any(output.iterdir()):
        parser.error("Use an empty output directory for each release")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        staging = Path(temp)
        name = args.mod or "bfoundry"
        manifest = assemble(vars(args), name, staging, native_shaders=args.native_shaders)
        if args.mod:
            mods = output / "mods"
            mods.mkdir()
            zip_tree(staging / name, mods / f"{name}-{manifest['version']}.bmod")
            return
        if args.gcc_runtime:
            if not args.gcc_exception:
                parser.error("--gcc-runtime requires --gcc-exception")
            gcc = staging / "gcc"
            (gcc / "licences").mkdir(parents=True)
            for lib in ("libstdc++.so.6", "libgcc_s.so.1"):
                check_binary(args.gcc_runtime / lib, "linux")
                shutil.copy2(args.gcc_runtime / lib, gcc / lib)
            shutil.copy2(args.gcc_exception, gcc / "licences/GCC.txt")
        runner = output / "bRunner"
        runner.mkdir()
        if args.published_mods:
            mod_pack(args.published_mods, runner / f"bRunner-{args.version}-mods.bpack", manifest.get("api_version"))
        for platform in ("linux", "windows"):
            desktop(platform, getattr(args, platform + "_bin"), staging, manifest, runner, args.version)
        with zipfile.ZipFile(args.apk) as apk:
            if any(name.lower().endswith((".bmod", ".bpack")) for name in apk.namelist()):
                raise ValueError("Unexpected mod archive in APK")
            expected = {"lib/arm64-v8a/lib" + lib + ".so" for lib in (*LIBRARIES, "main", "SDL3", "c++_shared", "bFoundry")}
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
