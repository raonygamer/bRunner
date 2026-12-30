"""Offline release checks. No GitHub writes or live mod.io calls."""

import hashlib
import json
import runpy
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

import bundle
import modio
import retain

release = runpy.run_path(str(Path(__file__).resolve().parents[1] / "package-release.py"))


class RetentionTests(unittest.TestCase):
    def test_only_superseded_uploads(self):
        current = dict(workflow_id=10, id=9, head_branch="dev", event="push", run_number=6, status="in_progress")
        old = dict(current, id=1, run_number=4, status="completed")
        runs = [old, dict(old, id=2, head_branch="main"), dict(old, id=3, status="in_progress"),
                dict(old, id=4, run_number=7), dict(old, id=5, event="pull_request"),
                dict(old, id=6, workflow_id=11), current]
        artifacts = [dict(id=run["id"] * 10 + i, name=name, expired=False, workflow_run=run)
                     for run in runs for i, name in enumerate(["native-linux", "native-windows", "native-android", "other"])]
        self.assertEqual(retain.superseded(current, runs, artifacts), [10, 11, 12])
        self.assertFalse(retain.superseded(current, runs, artifacts[:-2]))
        self.assertFalse(retain.superseded(dict(current, event="pull_request"), runs, artifacts))
        artifacts[-4]["expired"] = True
        self.assertFalse(retain.superseded(current, runs, artifacts))

    def test_main_needs_an_uploaded_release(self):
        current = dict(workflow_id=10, id=2, head_branch="main", event="push", run_number=6)
        old = dict(current, id=1, run_number=5, status="completed")
        artifacts = [dict(id=i, name=name, expired=False, workflow_run=current)
                     for i, name in enumerate(retain.NATIVE)]
        artifacts.append(dict(id=10, name="release", expired=False, workflow_run=old))
        self.assertFalse(retain.superseded(current, [old], artifacts))
        artifacts.append(dict(id=11, name="release", expired=False, workflow_run=current))
        self.assertEqual(retain.superseded(current, [old], artifacts), [10])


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
                    "is_runtime": mod == "bfoundry", "api_version": 64, **overrides}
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

    def test_authored_weapon_assets(self):
        """Keep the material masks, while excluding texture dumps and private overrides."""
        mod = "gameplay-enhancements"
        source = self.root / "stage"
        with zipfile.ZipFile(self.make_mod(mod)) as package:
            package.extractall(source / mod)
        (source / mod / "LICENSE").write_text("test")
        textures = source / mod / "assets/textures"
        textures.mkdir(parents=True)
        authored = {"glock.bin", "glock.uv", "gold.mask"}
        for name in authored | {"other.mask", "donor.dds", "custom.bin"}:
            (textures / name).write_text(name)
        output = self.root / "merged"
        release["assemble"]({system: [source] for system in release["TARGETS"]}, mod, output)
        result = output / mod / "assets/textures"
        self.assertEqual({entry.name for entry in result.iterdir()}, authored)
        for name in authored:
            self.assertEqual((result / name).read_text(), name)

    def test_pack(self):
        mods = {"bfoundry", "bgraphics", "bmultiplayer", "gameplay-enhancements"}
        self.assertEqual(set(bundle.PACK), mods)
        archives = [self.make_mod(mod) for mod in mods]
        (self.root / "baudio-1.2.3.bmod").touch()
        output = self.root / "release.bpack"
        release["mod_pack"](self.root, output, 64)
        with zipfile.ZipFile(output) as pack:
            self.assertCountEqual(pack.namelist(), [item.name for item in archives])
            for item in archives:
                self.assertEqual(pack.read(item.name), item.read_bytes())
                self.check_alignment(pack, item.name)

    def check_alignment(self, archive, name):
        entry = archive.getinfo(name)
        self.assertEqual(entry.compress_type, zipfile.ZIP_STORED)
        archive.fp.seek(entry.header_offset + 26)
        lengths = struct.unpack("<HH", archive.fp.read(4))
        self.assertEqual((entry.header_offset + 30 + sum(lengths)) % 16384, 0)

    def test_library_offsets(self):
        root = self.root / "tree"
        for name in ("assets/font", "lib/linux/amd64/libtest.so", "lib/android/aarch64/libtest.so",
                     "lib/android/aarch64/libsecond.so"):
            file = root / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(bytes(16320))
        output = self.root / "test.bmod"
        release["zip_tree"](root, output)
        with zipfile.ZipFile(output) as archive:
            for name in archive.namelist():
                if name.startswith("lib/android/"):
                    self.check_alignment(archive, name)
                else:
                    self.assertEqual(archive.getinfo(name).compress_type, zipfile.ZIP_DEFLATED)
                self.assertEqual(archive.read(name), bytes(16320))

    def test_direct_asset_ranges(self):
        root = self.root / "tree"
        (root / "assets").mkdir(parents=True)
        limit = release["DIRECT_ASSET_SIZE"]
        for name, size in (("assets/small", limit - 1), ("assets/map", limit), ("assets/model", limit + 1),
                           ("other", limit)):
            (root / name).write_bytes(bytes(size))
        for extension in ("bmod", "zip"):
            output = self.root / f"test.{extension}"
            release["zip_tree"](root, output)
            with zipfile.ZipFile(output) as archive:
                for name in ("assets/small", "assets/map", "assets/model", "other"):
                    if extension == "bmod" and name in ("assets/map", "assets/model"):
                        self.check_alignment(archive, name)
                    else:
                        self.assertEqual(archive.getinfo(name).compress_type, zipfile.ZIP_DEFLATED)
                    self.assertEqual(archive.read(name), (root / name).read_bytes())

    def test_reject_incomplete_or_mismatched_pack(self):
        output = self.root / "release.bpack"
        for mod in bundle.PACK:
            if mod != "bfoundry":
                self.make_mod(mod)
        with self.assertRaises(ValueError):
            release["mod_pack"](self.root, output, 64)
        for change in ({"uuid": "wrong"}, {"version": "1.2.4"}, {"is_runtime": False}):
            self.make_mod("bfoundry", **change)
            with self.assertRaises(ValueError):
                release["mod_pack"](self.root, output, 64)
        self.make_mod("bfoundry")
        (self.root / "bmultiplayer-1.2.2.bmod").touch()
        with self.assertRaises(ValueError):
            release["mod_pack"](self.root, output, 64)
        self.assertFalse(output.exists())

    def test_check_every_mod_against_bundled_runtime(self):
        output = self.root / "release.bpack"
        for mod in bundle.PACK:
            self.make_mod(mod)
        for api in (None, 0, True, "64"):
            with self.subTest(bundled=api), self.assertRaisesRegex(ValueError, "bundled runtime"):
                release["mod_pack"](self.root, output, api)
        for mod in bundle.PACK:
            for api in (62, 65, 64.0, "64", None):
                self.make_mod(mod, api_version=api)
                with self.subTest(mod=mod, api=api), self.assertRaisesRegex(ValueError, f"{mod}.*requires API 64"):
                    release["mod_pack"](self.root, output, 64)
                self.assertFalse(output.exists())
            self.make_mod(mod, declared_dependencies=["unavailable-library"])
        release["mod_pack"](self.root, output, 64)
        self.assertTrue(output.is_file())

    def test_reject_player_data(self):
        with zipfile.ZipFile(self.archive, "a") as package:
            package.writestr("assets/session.json", "{}")
        with self.assertRaisesRegex(ValueError, "Unexpected entry"):
            release["published_mod"](self.root, "bmultiplayer", bundle.PACK["bmultiplayer"], 64)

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
