"""Offline release checks. No GitHub writes or live mod.io calls."""

import hashlib
import json
import runpy
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

import bundle
import modio

release = runpy.run_path(str(Path(__file__).resolve().parents[1] / "package-release.py"))


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.archive = self.make_mod("bmultiplayer")
        self.file = {"version": "1.2.3", "mod_id": 15, "id": 16,
                     "filehash": {"md5": hashlib.md5(self.archive.read_bytes()).hexdigest()}}
        self.game = {"id": modio.GAME, "platforms": [{"platform": p} for p in modio.PLATFORMS]}
        self.profile = {"game_id": modio.GAME, "id": 15}

    def make_mod(self, mod, **overrides):
        archive = self.root / f"{mod}-1.2.3.bmod"
        paths = {name: f"lib/{abi}/test" for name, abi in release["TARGETS"].items()}
        manifest = {"id": mod, "version": "1.2.3", "executables": paths, "uuid": bundle.PACK[mod]["uuid"],
                    "is_runtime": mod == "bfoundry", **overrides}
        with zipfile.ZipFile(archive, "w") as package:
            package.writestr("mod.json", json.dumps(manifest))
            package.writestr("licenses/notice.txt", "test")
            for platform, path in paths.items():
                if platform == "windows":
                    header = b"MZ" + bytes(58) + (64).to_bytes(4, "little") + b"PE\0\0\x64\x86"
                else:
                    header = b"\x7fELF\x02\x01" + bytes(12) + bytes([183 if platform == "android" else 62])
                package.writestr(path, header)
        return archive

    def test_pack(self):
        mods = {"bfoundry", "bgraphics", "bmultiplayer", "gameplay-enhancements"}
        self.assertEqual(set(bundle.PACK), mods)
        archives = [self.make_mod(mod) for mod in mods]
        (self.root / "baudio-1.2.3.bmod").touch()
        output = self.root / "release.bpack"
        release["mod_pack"](self.root, output)
        with zipfile.ZipFile(output) as pack:
            self.assertCountEqual(pack.namelist(), [item.name for item in archives])
            for item in archives:
                self.assertEqual(pack.read(item.name), item.read_bytes())

    def test_reject_incomplete_or_mismatched_pack(self):
        output = self.root / "release.bpack"
        for mod in bundle.PACK:
            if mod != "bfoundry":
                self.make_mod(mod)
        with self.assertRaises(ValueError):
            release["mod_pack"](self.root, output)
        for change in ({"uuid": "wrong"}, {"version": "1.2.4"}, {"is_runtime": False}):
            self.make_mod("bfoundry", **change)
            with self.assertRaises(ValueError):
                release["mod_pack"](self.root, output)
        self.make_mod("bfoundry")
        (self.root / "bmultiplayer-1.2.2.bmod").touch()
        with self.assertRaises(ValueError):
            release["mod_pack"](self.root, output)
        self.assertFalse(output.exists())

    def test_reject_player_data(self):
        with zipfile.ZipFile(self.archive, "a") as package:
            package.writestr("assets/session.json", "{}")
        with self.assertRaisesRegex(ValueError, "Unexpected entry"):
            release["published_mod"](self.root, "bmultiplayer", bundle.PACK["bmultiplayer"])

    @patch("bundle.subprocess.check_output", return_value="v1.2.3\n")
    @patch("bundle.subprocess.run")
    def test_published_checksums(self, request, latest):
        def download(args, check):
            self.assertTrue(check)
            self.assertEqual(args[3], "v1.2.3")
            path = args[args.index("--dir") + 1] / args[args.index("--pattern") + 1]
            path.write_bytes(self.archive.read_bytes())
            (path.parent / "SHA256SUMS").write_text(f"{digest}  {path.name}\n")

        request.side_effect = download
        output = self.root / "published"
        digest = "0" * 64
        with self.assertRaises(ValueError):
            bundle.collect(output)
        self.assertFalse(output.exists())
        digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        bundle.collect(output)
        self.assertCountEqual([entry.name for entry in output.iterdir()],
                              [f"{mod}-1.2.3.bmod" for mod in bundle.PACK])

    @patch("modio.request")
    def test_upload(self, request):
        request.side_effect = [self.game, self.profile, {"data": []}, self.file]
        modio.publish(self.archive, 15)
        path, *fields = request.call_args.args
        self.assertEqual(path, "/mods/15/files")
        self.assertIn("version=1.2.3", fields)
        for name in modio.PLATFORMS:
            self.assertIn(f"platforms[]={name}", fields)

    @patch("modio.request")
    def test_retry(self, request):
        request.side_effect = [self.game, self.profile, {"data": [self.file]}]
        modio.publish(self.archive, 15)
        self.assertEqual(request.call_count, 3)
        self.file["filehash"]["md5"] = "different"
        request.side_effect = [self.game, self.profile, {"data": [self.file]}]
        with self.assertRaises(ValueError):
            modio.publish(self.archive, 15)

    @patch("modio.request")
    def test_wrong_profile(self, request):
        request.side_effect = [self.game, self.profile]
        with self.assertRaises(ValueError):
            modio.publish(self.archive, 22)


if __name__ == "__main__":
    unittest.main()
