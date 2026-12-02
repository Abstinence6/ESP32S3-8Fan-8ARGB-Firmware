"""Exercise real Git ancestry and the same archive consumer used by the app."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
import zipfile

from scripts.release_policy import check_release
from scripts.package_firmware_release import package_release
from scripts.merge_flash_images import merge_images
from pc_app.github_updates import (
    FIRMWARE_ZIP, FULL_FIRMWARE_IMAGE, FIRMWARE_TARGET, extract_verified_asset,
)
from pc_app.tests.esp_image_fixture import make_test_image


class ReleasePolicyTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.git("init", "-q", "-b", "main")
        self.git("config", "user.name", "Release tests")
        self.git("config", "user.email", "release-test@example.invalid")
        self.git("commit", "--allow-empty", "-qm", "main source")
        self.commit = self.git("rev-parse", "HEAD")
        self.git("update-ref", "refs/remotes/origin/main", self.commit)
        self.git("tag", "v1.0.42")

    def git(self, *args):
        return subprocess.check_output(
            ["git", *args], cwd=self.root, text=True,
            stderr=subprocess.STDOUT).strip()

    def test_accepts_lightweight_and_annotated_tags_on_main(self):
        self.assertEqual(check_release(self.root, "v1.0.42", self.commit, []), self.commit)
        self.git("tag", "-a", "v1.0.43", "-m", "annotated release")
        self.assertEqual(check_release(self.root, "v1.0.43", self.commit, []), self.commit)

    def test_rejects_side_branch_and_different_built_commit(self):
        self.git("checkout", "-qb", "feature")
        self.git("commit", "--allow-empty", "-qm", "unmerged source")
        feature = self.git("rev-parse", "HEAD")
        self.git("tag", "v1.0.43")
        with self.assertRaisesRegex(ValueError, "main"):
            check_release(self.root, "v1.0.43", feature, [])
        with self.assertRaisesRegex(ValueError, "built commit"):
            check_release(self.root, "v1.0.42", feature, [])

    def test_rejects_old_or_noncanonical_tags_and_existing_release(self):
        for tag in ("v1.0.41", "v1.0.0", "v01.0.42", "v1.0.42-rc1", "development"):
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                check_release(self.root, tag, self.commit, [])
        for draft in (False, True):
            with self.subTest(draft=draft), self.assertRaisesRegex(ValueError, "exists"):
                check_release(self.root, "v1.0.42", self.commit, [
                    {"tag_name": "v1.0.42", "draft": draft, "prerelease": False}])

    def test_release_order_uses_numeric_published_stable_versions(self):
        existing = [{"tag_name": "v1.0.100", "draft": False, "prerelease": False}]
        with self.assertRaisesRegex(ValueError, "newer"):
            check_release(self.root, "v1.0.42", self.commit, existing)
        for entry in ({"tag_name": "v2.0.0", "draft": True, "prerelease": False},
                      {"tag_name": "v2.0.0-rc1", "draft": False, "prerelease": True}):
            self.assertEqual(check_release(self.root, "v1.0.42", self.commit, [entry]), self.commit)

    def test_incomplete_api_response_fails_closed(self):
        for response in ({"message": "API failure"}, [None], [{"tag_name": "v1.0.41"}]):
            with self.subTest(response=response), self.assertRaises(ValueError):
                check_release(self.root, "v1.0.42", self.commit, response)


class FirmwarePackageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.images = self.root / "images"
        self.images.mkdir()
        self.commit = "a" * 40
        self.version = "v1.0.42"
        self.output = self.root / FIRMWARE_ZIP
        self.write_images()

    def write_images(self, *, target=FIRMWARE_TARGET, version=None, commit=None):
        identity = f" RELEASE={version or self.version} BUILD={commit or self.commit}".encode()
        payload = (bytes(32) + bytes.fromhex("3254cdab") + bytes(2048)
                   + target.encode() + b"\0" + identity + b"\0")
        (self.images / "firmware.bin").write_bytes(make_test_image(content=payload))
        (self.images / "bootloader.bin").write_bytes(make_test_image())
        (self.images / "partitions.bin").write_bytes(b"\xaa\x50" + bytes(62))
        (self.images / "boot_app0.bin").write_bytes(b"OTA" * 32)
        merge_images(self.images, self.images / FULL_FIRMWARE_IMAGE)

    def package(self):
        return package_release(self.images, self.output,
                               version=self.version, commit=self.commit)

    def test_zip_contains_only_contract_files_and_roundtrips_both_images(self):
        (self.images / "INSTRUCTIONS.txt").write_text("Old extra file must not enter the ZIP")
        self.package()
        with zipfile.ZipFile(self.output) as bundle:
            self.assertEqual(set(bundle.namelist()), {
                "firmware.bin", "bootloader.bin", "partitions.bin", "boot_app0.bin",
                FULL_FIRMWARE_IMAGE, "manifest.json", "SHA256SUMS"})
            self.assertEqual(json.loads(bundle.read("manifest.json"))["source_commit"], self.commit)
        for app_only, name in ((False, FULL_FIRMWARE_IMAGE), (True, "firmware.bin")):
            dest = self.root / ("app.bin" if app_only else "full.bin")
            extract_verified_asset(self.output.read_bytes(), "firmware", dest, application=app_only)
            self.assertEqual(dest.read_bytes(), (self.images / name).read_bytes())

    def test_rejects_stale_binary_identity_without_replacing_existing_output(self):
        self.output.write_bytes(b"existing archive")
        for options in ({"version": "development"}, {"commit": "b" * 40}):
            self.write_images(**options)
            with self.subTest(options=options), self.assertRaisesRegex(ValueError, "identity"):
                self.package()
            self.assertEqual(self.output.read_bytes(), b"existing archive")

    def test_rejects_wrong_target_and_mismatched_merged_application(self):
        self.write_images(target="FANARGB-OTA-V1:N16R8-LC25-LOCKED")
        with self.assertRaises(ValueError):
            self.package()
        self.assertFalse(self.output.exists())
        self.write_images()
        full = self.images / FULL_FIRMWARE_IMAGE
        original = full.read_bytes()
        self.write_images(version="development")
        full.write_bytes(original)
        with self.assertRaises(ValueError):
            package_release(self.images, self.output, version="development", commit=self.commit)
        self.assertFalse(self.output.exists())

    def test_development_archive_remains_explicitly_development(self):
        self.write_images(version="development")
        package_release(self.images, self.output, version="development", commit=self.commit)
        with zipfile.ZipFile(self.output) as bundle:
            self.assertIn(b" RELEASE=development BUILD=" + self.commit.encode(),
                          bundle.read("firmware.bin"))


if __name__ == "__main__":
    unittest.main()
