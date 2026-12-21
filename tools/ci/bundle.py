"""Collect the newest published optional mods without exposing a private repository token."""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
from urllib.parse import urlsplit

from modio import API

MODS = {"baudio": "92aa7562-44bf-432a-aaba-dac55a70bcc8",
        "bgraphics": "6a1afe38-933e-4aa2-9efd-1cf263771839",
        "gameplay-enhancements": "b6f892dd-423f-484b-a563-52e81e95be9a"}


def download(repo, pattern, folder):
    subprocess.run(["gh", "release", "download", "--repo", "raonygamer/" + repo,
                    "--pattern", pattern, "--dir", folder], check=True)


def release_audio(folder, asset):
    """Fetch one checksum-pinned GitHub release asset without repository credentials."""
    version, digest, link = asset.split()
    if (not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version)
            or not re.fullmatch("[a-f0-9]{64}", digest)
            or not link.startswith("https://release-assets.githubusercontent.com/github-production-release-asset/")
            or '"' in link or "\\" in link):
        raise ValueError("Invalid bAudio release asset")
    path = folder / f"baudio-{version}.bmod"
    subprocess.run(["curl", "-fsS", "--proto", "=https", "--max-filesize", "500000000",
                    "--output", path, "--config", "-"], input=f'url = "{link}"\n', text=True, check=True)
    with path.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != digest:
            raise ValueError("bAudio release checksum mismatch")


def audio(folder):
    # A short-lived link lets a private GitHub release ship before the mod.io page is public.
    asset = os.environ.get("BAUDIO_RELEASE_ASSET")
    if asset:
        release_audio(folder, asset)
        return
    profile = os.environ.get("MODIO_BAUDIO_ID")
    key = os.environ.get("MODIO_READ_KEY")
    if not profile or not key:
        return
    url = f"{API}/mods/{int(profile)}"
    result = subprocess.run(["curl", "-sS", "--header", "Accept: application/json",
                             "--header", "X-Modio-Platform: linux", "--config", "-"],
                            input=f'url = "{url}?api_key={key}"\n', text=True, stdout=subprocess.PIPE, check=True)
    response = json.loads(result.stdout)
    if "error" in response:
        if response["error"]["code"] in (403, 404):
            print("bAudio is not public yet. Keeping the previous release.")
            return
        raise ValueError("Could not check bAudio on mod.io")
    file = response.get("modfile")
    if not file or file["virus_status"] != 1 or file["virus_positive"] != 0:
        return
    if file["mod_id"] != int(profile) or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", file["version"]):
        raise ValueError("Unexpected bAudio release")
    path = folder / f"baudio-{file['version']}.bmod"
    link = file["download"]["binary_url"]
    endpoint = urlsplit(link)
    if (endpoint.scheme != "https" or not endpoint.hostname or
            not endpoint.hostname.endswith((".modapi.io", ".mod.io", ".modcdn.io"))):
        raise ValueError("Invalid mod.io download URL")
    subprocess.run(["curl", "-fsSL", "--proto", "=https", "--max-filesize", "500000000",
                    "--output", path, link], check=True)
    with path.open("rb") as stream:
        if hashlib.file_digest(stream, "md5").hexdigest() != file["filehash"]["md5"]:
            raise ValueError("bAudio checksum mismatch")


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
            if mod == "baudio" and os.environ.get("GITHUB_REF") == "refs/heads/main":
                with zipfile.ZipFile(chosen) as package:
                    if any(Path(name).stem.lower() == "baudioworker" for name in package.namelist()):
                        raise ValueError("Publish an in-process bAudio build before releasing this pack")
            print(f"Packing {chosen.name}")
            number = ".".join(map(str, version(chosen, mod)))
            shutil.copyfile(chosen, output / f"{mod}-{number}.bmod")


if __name__ == "__main__":
    collect(Path(sys.argv[1]))
