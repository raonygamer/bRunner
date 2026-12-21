"""Collect the newest published optional mods without exposing a private repository token."""

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from modio import API

MODS = {"baudio": "92aa7562-44bf-432a-aaba-dac55a70bcc8",
        "bgraphics": "6a1afe38-933e-4aa2-9efd-1cf263771839",
        "gameplay-enhancements": "b6f892dd-423f-484b-a563-52e81e95be9a"}


def download(repo, pattern, folder):
    subprocess.run(["gh", "release", "download", "--repo", "raonygamer/" + repo,
                    "--pattern", pattern, "--dir", folder], check=True)


def audio(folder):
    # bAudio's GitHub repository is private. Only use the public, scanned mod.io file.
    profile = os.environ.get("MODIO_BAUDIO_ID")
    key = os.environ.get("MODIO_READ_KEY")
    if not profile or not key:
        return
    url = f"{API}/mods/{int(profile)}"
    result = subprocess.run(["curl", "-fsS", "--header", "Accept: application/json",
                             "--header", "X-Modio-Platform: linux", "--config", "-"],
                            input=f'url = "{url}?api_key={key}"\n', text=True, stdout=subprocess.PIPE, check=True)
    file = json.loads(result.stdout).get("modfile")
    if not file or file["virus_status"] != 1 or file["virus_positive"] != 0:
        return
    if file["mod_id"] != int(profile) or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", file["version"]):
        raise ValueError("Unexpected bAudio release")
    path = folder / f"baudio-{file['version']}.bmod"
    subprocess.run(["curl", "-fsSL", "--proto", "=https", "--max-filesize", "500000000",
                    "--output", path, f"{url}/files/{int(file['id'])}/download?api_key={key}"], check=True)


def version(path, mod):
    with zipfile.ZipFile(path) as archive:
        meta = json.loads(archive.read("mod.json"))
    if (meta["uuid"] != MODS[mod] or meta["id"] != mod or
            not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", meta["version"])):
        raise ValueError(f"Invalid {mod} release")
    return tuple(map(int, meta["version"].split(".")))


def collect(output):
    output.mkdir()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        download("bRunner", "*.bpack", root)
        pack, = root.glob("*.bpack")
        with zipfile.ZipFile(pack) as archive:
            for entry in archive.namelist():
                if Path(entry).name != entry or not entry.endswith(".bmod"):
                    raise ValueError("Unexpected pack member")
                archive.extract(entry, root)
        updates = root / "updates"
        updates.mkdir()
        download("bGraphics", "bgraphics-*.bmod", updates)
        download("gameplay-enhancements", "gameplay-enhancements-*.bmod", updates)
        audio(updates)
        for mod in MODS:
            chosen = max(root.rglob(mod + "-*.bmod"), key=lambda path: version(path, mod))
            print(f"Bundling {chosen.name}")
            number = ".".join(map(str, version(chosen, mod)))
            shutil.copyfile(chosen, output / f"{mod}-{number}.bmod")


if __name__ == "__main__":
    collect(Path(sys.argv[1]))
