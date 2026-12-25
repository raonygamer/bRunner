"""Fetch each public mod release and verify its archive before assembling the pack."""

import hashlib
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

PACK = json.loads(Path(__file__).with_name("pack.json").read_text())


def download(mod, source, directory):
    repo = "raonygamer/" + source["repository"]
    tag = subprocess.check_output(["gh", "api", f"repos/{repo}/releases/latest",
                                   "--jq", ".tag_name"], text=True).strip()
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag):
        raise ValueError(f"Unexpected release tag for {repo}")
    # Pin both downloads to one tag even if another release goes live during the build.
    archive = directory / f"{mod}-{tag[1:]}.bmod"
    subprocess.run(["gh", "release", "download", tag, "--repo", repo, "--pattern", archive.name,
                    "--pattern", "SHA256SUMS", "--dir", directory], check=True)
    with archive.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    if (directory / "SHA256SUMS").read_text().split() != [digest, archive.name]:
        raise ValueError(f"Release checksum mismatch for {archive.name}")
    return archive


def collect(output):
    if output.exists():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        staging = Path(folder) / "published"
        staging.mkdir()
        for mod, source in PACK.items():
            directory = Path(folder) / mod
            directory.mkdir()
            archive = download(mod, source, directory)
            print(f"Verified {archive.name}")
            archive.rename(staging / archive.name)
        staging.rename(output)


if __name__ == "__main__":
    collect(Path(sys.argv[1]))
