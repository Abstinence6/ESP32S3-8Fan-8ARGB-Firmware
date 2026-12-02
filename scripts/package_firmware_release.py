"""Atomically package and verify the R2 update using the pinned desktop updater.

Set PYTHONPATH to the compatible Software checkout, as CI does. This deliberately
tests the real consumer, including target/GPIO checks and both full/app images.
"""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import tempfile
import zipfile

try:
    from .build_manifest import FLASH_OFFSETS, generate_manifest
    from .release_policy import version_tuple
except ImportError:
    from build_manifest import FLASH_OFFSETS, generate_manifest
    from release_policy import version_tuple

from pc_app.github_updates import (
    FIRMWARE_ZIP, FULL_FIRMWARE_IMAGE, extract_verified_asset,
)

ENVIRONMENT = "esp32s3_n16r8_native_usb_prototype_dc_validated"


def package_release(directory: str | Path, output: str | Path, *,
                    version: str, commit: str) -> dict:
    if version != "development":
        version_tuple(version)
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("Expected the complete source commit")
    root, destination = Path(directory), Path(output)
    identity = f" RELEASE={version} BUILD={commit}\0".encode("ascii")
    if identity not in (root / "firmware.bin").read_bytes():
        raise ValueError("Firmware build identity differs from the requested release/source")
    if destination.name != FIRMWARE_ZIP:
        raise ValueError(f"The updater requires archive name {FIRMWARE_ZIP}")
    binaries = sorted(set(FLASH_OFFSETS) | {FULL_FIRMWARE_IMAGE})
    generate_manifest(root, component="firmware", commit=commit,
                      environment=ENVIRONMENT, filenames=binaries)
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".firmware-package-", dir=destination.parent) as tmp:
        staging = Path(tmp)
        archive = staging / FIRMWARE_ZIP
        with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
            for name in sorted(binaries + ["manifest.json", "SHA256SUMS"]):
                entry = zipfile.ZipInfo(name, date_time=(2000, 1, 1, 0, 0, 0))
                entry.compress_type = zipfile.ZIP_DEFLATED
                entry.external_attr = 0o100644 << 16
                bundle.writestr(entry, (root / name).read_bytes())
        payload = archive.read_bytes()
        for application, name in ((False, FULL_FIRMWARE_IMAGE), (True, "firmware.bin")):
            extracted = staging / name
            extract_verified_asset(payload, "firmware", extracted, application=application)
            if extracted.read_bytes() != (root / name).read_bytes():
                raise ValueError("Updater extraction differs from the built image")
        info = {"bytes": len(payload), "sha256": hashlib.sha256(payload).hexdigest(),
                "source_commit": commit, "version": version}
        os.replace(archive, destination)
    return info


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--commit", required=True)
    args = parser.parse_args()
    info = package_release(args.directory, args.output, version=args.version, commit=args.commit)
    print(f"Verified {args.output.name}: {info['bytes']} bytes, SHA256={info['sha256']}")


if __name__ == "__main__":
    main()
