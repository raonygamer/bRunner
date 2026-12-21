"""Publish an already released universal archive to the owning mod.io profile."""

import hashlib
import json
import os
import re
import subprocess
import sys
import zipfile
from pathlib import Path

GAME = 15104
API = f"https://g-{GAME}.modapi.io/v1/games/{GAME}"
PLATFORMS = {"windows", "linux", "android"}


def request(path, *fields):
    # Keep credentials out of process arguments and never follow API redirects.
    token = os.environ["MODIO_TOKEN"]
    if not token or any(c.isspace() for c in token):
        raise ValueError("MODIO_TOKEN must be a raw OAuth token")
    args = ["curl", "--silent", "--show-error", "--fail", "--max-time", "900",
            "--header", "@-", "--header", "Accept: application/json", API + path]
    for field in fields:
        args += ["--form", field]
    result = subprocess.run(args, input=f"Authorization: Bearer {token}\n", text=True,
                            stdout=subprocess.PIPE, check=True)
    return json.loads(result.stdout)


def publish(archive, profile):
    if profile <= 0 or archive.stat().st_size > 500_000_000:
        raise ValueError("Invalid profile or archive too large for a single upload")
    with zipfile.ZipFile(archive) as package:
        manifest = json.loads(package.read("mod.json"))
        version = manifest["version"]
        if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version) or archive.name != f"{manifest['id']}-{version}.bmod":
            raise ValueError("Archive does not match manifest")
        if not PLATFORMS.issubset(manifest["executables"]):
            raise ValueError("Incomplete release")
        for binary in manifest["executables"].values():
            package.getinfo(binary)
    game = request("")
    owner = request(f"/mods/{profile}")
    if game["id"] != GAME or owner["game_id"] != GAME or owner["id"] != profile:
        raise ValueError("Unexpected destination")
    path = f"/mods/{profile}/files"
    # A failed job may be retried after the service already accepted the upload.
    with archive.open("rb") as file:
        checksum = hashlib.file_digest(file, "md5").hexdigest()
    offset = 0
    while True:
        history = request(f"{path}?_offset={offset}&_limit=100")
        for entry in history["data"]:
            if entry.get("version") == version:
                if entry["filehash"]["md5"] != checksum:
                    raise ValueError("This version exists with different bytes. Bump the mod version.")
                print(f"Already uploaded version {version} as file {entry['id']}")
                return
        offset += len(history["data"])
        if not history["data"] or offset >= history["result_total"]:
            break
    available = {item["platform"] for item in game.get("platforms", [])}
    targets = PLATFORMS.intersection(available)
    if available and not targets:
        raise ValueError("No supported platforms enabled for this game")
    # A .bmod is itself a ZIP. Serve the same bytes under the extension mod.io accepts.
    result = request(path, f"filedata=@{archive};filename={archive.stem}.zip;type=application/zip",
                     f"version={version}", f"filehash={checksum}", "active=true",
                     *[f"platforms[]={name}" for name in sorted(targets)])
    if result["mod_id"] != profile or result["version"] != version or result["filehash"]["md5"] != checksum:
        raise ValueError("mod.io did not return the published file")
    print(f"Uploaded version {version} as file {result['id']}")


if __name__ == "__main__":
    publish(Path(sys.argv[1]), int(os.environ["MODIO_MOD_ID"]))
