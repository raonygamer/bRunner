"""Offline release checks. No GitHub writes or live mod.io calls."""

import hashlib
import json
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

import bundle
import modio


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.archive = Path(folder.name) / "baudio-1.2.3.bmod"
        paths = {name: f"lib/{name}/test" for name in modio.PLATFORMS}
        with zipfile.ZipFile(self.archive, "w") as package:
            package.writestr("mod.json", json.dumps({"version": "1.2.3", "id": "baudio",
                              "executables": paths, "uuid": bundle.MODS["baudio"]}))
            for binary in paths.values():
                package.writestr(binary, b"library")
        self.file = {"version": "1.2.3", "mod_id": 15, "id": 16,
                     "filehash": {"md5": hashlib.md5(self.archive.read_bytes()).hexdigest()}}
        self.game = {"id": modio.GAME, "platforms": [{"platform": p} for p in modio.PLATFORMS]}
        self.profile = {"game_id": modio.GAME, "id": 15}

    def test_archive_version(self):
        old = self.archive.rename(self.archive.with_name("baudio-1.2.2.bmod"))
        self.assertEqual(bundle.version(old, "baudio"), (1, 2, 3))
        with self.assertRaises(ValueError):
            bundle.version(old, "bgraphics")

    @patch.dict("os.environ", MODIO_BAUDIO_ID="15", MODIO_READ_KEY="fixture")
    @patch("bundle.subprocess.run")
    def test_private_audio(self, request):
        request.return_value.stdout = '{"error":{"code":404}}'
        bundle.audio(self.archive.parent)
        self.assertEqual(request.call_count, 1)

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
