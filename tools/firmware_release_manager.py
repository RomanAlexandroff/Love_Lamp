#!/usr/bin/env python3
## @file
# @brief Builds a release and updates the list used for wireless updates.
"""Build a lamp release and prepare its OTA manifest entry."""

import hashlib
import json
import os
import pathlib
import re
import subprocess
import sys
import urllib.parse


ROOT = pathlib.Path(__file__).resolve().parent.parent
REPO = "RomanAlexandroff/Love_Lamp"
MANIFEST = ROOT / "ota" / "manifest.json"
CONFIG = ROOT / "src" / "config.h"
BUILD = ROOT / "build" / "firmware-release"


## @brief Stop the release with an error message.
def fail(message):
    raise SystemExit(f"ERROR: {message}")


## @brief Run a command in the project folder and optionally return its output.
def command(*args, capture=False):
    result = subprocess.run(
        args, cwd=ROOT, check=True, text=True, capture_output=capture
    )
    return result.stdout.strip() if capture else ""


## @brief Read a named text setting from the firmware configuration.
def source_value(name):
    text = CONFIG.read_text(encoding="utf-8")
    match = re.search(
        rf'^\s*constexpr\s+char\s+{re.escape(name)}\[\]\s*=\s*"([^"]+)";',
        text,
        re.MULTILINE,
    )
    if not match:
        fail(f"{name} not found in {CONFIG}")
    return match.group(1)


## @brief Check a version like 1.2.3 and return its three numbers.
def version_parts(version):
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        fail(f"Invalid firmware version: {version}")
    return tuple(int(part) for part in version.split("."))


## @brief Find the GitHub owner and repository in a supported remote URL.
def origin_repository(url):
    match = re.fullmatch(
        r"(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)"
        r"([^/]+/[^/]+?)(?:\.git)?/?",
        url,
    )
    if not match:
        fail("origin must use a supported GitHub URL")
    return match.group(1)


## @brief Read a JSON file.
def load_json(path):
    with path.open(encoding="utf-8") as file:
        return json.load(file)


## @brief Check that release details have the expected names and values.
def validate_info(info, release_tag):
    device = info.get("DEVICE_NAME")
    version = info.get("SOFTWARE_VERSION")
    tag = info.get("RELEASE_TAG")
    asset = info.get("FIRMWARE_ASSET")
    digest = info.get("SHA-256")
    size = info.get("SIZE")
    if not isinstance(device, str) or not re.fullmatch(r"[a-zA-Z0-9_-]+", device):
        fail("Invalid device in release metadata")
    if not isinstance(version, str):
        fail("Missing version in release metadata")
    version_parts(version)
    if tag != f"v{version}" or (release_tag and tag != release_tag):
        fail("Release tag does not match firmware version")
    if asset != f"firmware_{device}_v{version}.bin":
        fail("Invalid firmware asset name")
    if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
        fail("Invalid SHA-256 in release metadata")
    if not isinstance(size, int) or isinstance(size, bool) or size <= 0:
        fail("Invalid firmware size in release metadata")


## @brief Check the firmware file, then enable it in the update list.
def publish_manifest(info_path, release_tag):
    info = load_json(info_path)
    validate_info(info, release_tag)
    firmware = info_path.parent / info["FIRMWARE_ASSET"]
    data = firmware.read_bytes()
    if len(data) != info["SIZE"] or hashlib.sha256(data).hexdigest() != info["SHA-256"]:
        fail("Firmware asset does not match release metadata")
    manifest = load_json(MANIFEST)
    device = info["DEVICE_NAME"]
    if manifest.get("schema_version") != 1 or device not in manifest.get("devices", {}):
        fail("Device not found in supported manifest")
    entry = manifest["devices"][device]
    if version_parts(info["SOFTWARE_VERSION"]) <= version_parts(entry["version"]):
        fail("Release version must be newer than the manifest version")
    entry["enabled"] = True
    entry["version"] = info["SOFTWARE_VERSION"]
    entry["url"] = (
        f"https://github.com/{REPO}/releases/download/"
        f"{urllib.parse.quote(info['RELEASE_TAG'], safe='')}/"
        f"{urllib.parse.quote(info['FIRMWARE_ASSET'], safe='')}"
    )
    entry["size"] = info["SIZE"]
    entry["sha256"] = info["SHA-256"]
    MANIFEST.write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    print(f"Updated and enabled {MANIFEST}.")


## @brief List files that Git sees as changed or untracked.
def changed_paths():
    lines = subprocess.run(
        ["git", "status", "--porcelain", "--untracked-files=all"],
        cwd=ROOT, check=True, text=True, capture_output=True).stdout.splitlines()
    return [line[3:].split(" -> ")[-1].strip('"') for line in lines]


## @brief Check, build, and publish a release after asking for confirmation.
def release():
    if command("git", "branch", "--show-current", capture=True) != "main":
        fail("Release from the main branch")
    foreign = [path for path in changed_paths()
               if not path.startswith("src/") and path != "ota/manifest.json"]
    if foreign:
        fail("Commit or discard changes outside src/ first: " + ", ".join(foreign))
    origin = origin_repository(command("git", "remote", "get-url", "origin", capture=True))
    if origin.lower() != REPO.lower():
        fail(f"origin must point to {REPO}")
    command("git", "fetch", "--quiet", "origin")
    behind = subprocess.run(
        ["git", "merge-base", "--is-ancestor", "refs/remotes/origin/main", "HEAD"],
        cwd=ROOT)
    if behind.returncode != 0:
        fail("Pull origin/main before releasing")
    device = source_value("device_id")
    version = source_value("firmware_version")
    version_parts(version)
    manifest = load_json(MANIFEST)
    entry = manifest.get("devices", {}).get(device)
    if entry is None:
        fail(f"{device} is missing from the manifest")
    if version_parts(version) <= version_parts(entry["version"]):
        fail("Increase firmware_version above the manifest version before release")
    tag = f"v{version}"
    asset = f"firmware_{device}_v{version}.bin"
    local_tag = subprocess.run(
        ["git", "show-ref", "--verify", "--quiet", f"refs/tags/{tag}"], cwd=ROOT
    )
    if local_tag.returncode == 0:
        fail(f"Local tag {tag} already exists")
    if local_tag.returncode != 1:
        fail("Could not check local tags")
    remote_tag = subprocess.run(
        ["git", "ls-remote", "--exit-code", "--tags", "origin", f"refs/tags/{tag}"],
        cwd=ROOT, stdout=subprocess.DEVNULL
    )
    if remote_tag.returncode == 0:
        fail(f"Remote tag {tag} already exists")
    if remote_tag.returncode != 2:
        fail("Could not check remote tags")
    print(f"Repository: {REPO}\nDevice: {device}\nVersion: {version}\nTag: {tag}")
    if input("Build and publish this release? [y/N] ").strip().lower() not in ("y", "yes"):
        fail("Release cancelled")
    BUILD.mkdir(parents=True, exist_ok=True)
    command("arduino-cli", "compile", "--profile", "default", "--output-dir",
            str(BUILD), str(ROOT / "src"))
    firmware = BUILD / "src.ino.bin"
    data = firmware.read_bytes()
    if not data:
        fail("Compiled firmware is empty")
    asset_path = BUILD / asset
    asset_path.write_bytes(data)
    info = {
        "DEVICE_NAME": device,
        "SOFTWARE_VERSION": version,
        "FIRMWARE_ASSET": asset,
        "RELEASE_TAG": tag,
        "SHA-256": hashlib.sha256(data).hexdigest(),
        "SIZE": len(data),
    }
    validate_info(info, tag)
    info_path = BUILD / "release-info.json"
    info_path.write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    command("git", "add", "-A", "src", "ota/manifest.json")
    if subprocess.run(["git", "diff", "--cached", "--quiet"], cwd=ROOT).returncode:
        command("git", "commit", "-m", f"Release {tag}")
    command("git", "push", "origin", "main")
    head = command("git", "rev-parse", "HEAD", capture=True)
    command("gh", "release", "create", tag, str(asset_path), str(info_path),
            "--repo", REPO, "--target", head, "--title", f"Love Lamp {version}",
            "--notes", f"Love Lamp firmware {version}.")
    publish_manifest(info_path, tag)
    command("git", "add", "ota/manifest.json")
    command("git", "commit", "-m", f"Update OTA manifest for {tag}")
    command("git", "push", "origin", "main")
    print(f"Release {tag} published and enabled. Send /ota to the lamp.")


## @brief Choose the release or manifest action from the command line.
def main():
    if len(sys.argv) == 2 and sys.argv[1] == "release":
        release()
    elif len(sys.argv) == 3 and sys.argv[1] == "publish-manifest":
        publish_manifest(pathlib.Path(sys.argv[2]), os.environ.get("RELEASE_TAG", ""))
    else:
        fail("Use: release | publish-manifest <release-info.json>")


if __name__ == "__main__":
    main()
