import hashlib
import json
import pathlib
import tempfile
import unittest
from unittest import mock

from tools import firmware_release_manager as manager


class OriginTests(unittest.TestCase):
    def test_https_and_ssh_origin(self):
        for url in (
            "https://github.com/RomanAlexandroff/Love_Lamp.git",
            "git@github.com:RomanAlexandroff/Love_Lamp.git",
        ):
            self.assertEqual(
                manager.origin_repository(url), "RomanAlexandroff/Love_Lamp"
            )

    def test_rejects_non_github_origin(self):
        with self.assertRaises(SystemExit):
            manager.origin_repository("https://example.com/RomanAlexandroff/Love_Lamp.git")


class PublishManifestTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = pathlib.Path(self.directory.name)
        self.manifest = self.root / "manifest.json"
        self.info = self.root / "release-info.json"
        self.data = b"firmware image"
        self.asset = "firmware_xiao-esp32s3_v0.2.0.bin"
        self.metadata = {
            "DEVICE_NAME": "xiao-esp32s3",
            "SOFTWARE_VERSION": "0.2.0",
            "FIRMWARE_ASSET": self.asset,
            "RELEASE_TAG": "v0.2.0",
            "SHA-256": hashlib.sha256(self.data).hexdigest(),
            "SIZE": len(self.data),
        }
        self.manifest.write_text(json.dumps({
            "schema_version": 1,
            "default": {"enabled": False},
            "devices": {"xiao-esp32s3": {
                "enabled": False, "version": "0.1.0", "url": "",
                "size": 0, "sha256": "",
            }},
        }))
        self.info.write_text(json.dumps(self.metadata))
        (self.root / self.asset).write_bytes(self.data)
        self.patch = mock.patch.object(manager, "MANIFEST", self.manifest)
        self.patch.start()
        self.addCleanup(self.patch.stop)

    def test_publishes_verified_asset_without_enabling_updates(self):
        manager.publish_manifest(self.info, "v0.2.0")
        entry = json.loads(self.manifest.read_text())["devices"]["xiao-esp32s3"]
        self.assertFalse(entry["enabled"])
        self.assertEqual(entry["version"], "0.2.0")
        self.assertEqual(entry["size"], len(self.data))
        self.assertEqual(entry["sha256"], self.metadata["SHA-256"])
        self.assertEqual(
            entry["url"],
            "https://github.com/RomanAlexandroff/Love_Lamp/releases/download/"
            "v0.2.0/firmware_xiao-esp32s3_v0.2.0.bin",
        )

    def test_rejects_bad_asset_without_modifying_manifest(self):
        original = self.manifest.read_text()
        (self.root / self.asset).write_bytes(b"tampered")
        with self.assertRaises(SystemExit):
            manager.publish_manifest(self.info, "v0.2.0")
        self.assertEqual(self.manifest.read_text(), original)

    def test_rejects_wrong_tag_and_non_newer_version(self):
        with self.assertRaises(SystemExit):
            manager.publish_manifest(self.info, "v0.3.0")
        manifest = json.loads(self.manifest.read_text())
        manifest["devices"]["xiao-esp32s3"]["version"] = "0.2.0"
        self.manifest.write_text(json.dumps(manifest))
        with self.assertRaises(SystemExit):
            manager.publish_manifest(self.info, "v0.2.0")


if __name__ == "__main__":
    unittest.main()
