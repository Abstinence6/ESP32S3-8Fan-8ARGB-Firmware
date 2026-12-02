"""Fail-closed publication checks for the independent Firmware repository."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess

STABLE_TAG = re.compile(r"v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\Z")
MIGRATION_FLOOR = (1, 0, 41)


def version_tuple(tag: str) -> tuple[int, int, int]:
    match = STABLE_TAG.fullmatch(tag)
    if match is None:
        raise ValueError("Expected a canonical stable vMAJOR.MINOR.PATCH tag")
    return tuple(int(part) for part in match.groups())


def check_release(repository: str | Path, tag: str, built_commit: str,
                  existing_releases: list[dict]) -> str:
    """Check actual peeled tag/history and the complete Releases API response."""
    version = version_tuple(tag)
    if not re.fullmatch(r"[0-9a-f]{40}", built_commit):
        raise ValueError("Invalid built commit")
    if not isinstance(existing_releases, list):
        raise ValueError("Incomplete Releases API response")
    latest = MIGRATION_FLOOR
    for release in existing_releases:
        if (not isinstance(release, dict)
                or not isinstance(release.get("tag_name"), str)
                or type(release.get("draft")) is not bool
                or type(release.get("prerelease")) is not bool):
            raise ValueError("Incomplete Releases API response")
        previous = release["tag_name"]
        if previous == tag:
            raise ValueError(f"Release {tag} already exists; never overwrite it")
        if not release["draft"] and not release["prerelease"] and STABLE_TAG.fullmatch(previous):
            latest = max(latest, version_tuple(previous))
    if version <= latest:
        raise ValueError(f"Release must be newer than v{'.'.join(map(str, latest))}")

    try:
        source = subprocess.check_output(
            ["git", "rev-parse", "--verify", f"refs/tags/{tag}^{{commit}}"],
            cwd=repository, text=True, stderr=subprocess.PIPE).strip()
        if source != built_commit:
            raise ValueError("Tag does not resolve to the built commit")
        ancestry = subprocess.run(
            ["git", "merge-base", "--is-ancestor", source, "refs/remotes/origin/main"],
            cwd=repository, check=False, capture_output=True)
        if ancestry.returncode != 0:
            raise ValueError("Tagged commit must belong to fetched origin/main history")
    except (OSError, subprocess.CalledProcessError) as error:
        raise ValueError("Cannot verify tag and main history") from error
    return source


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--releases", type=Path, required=True)
    parser.add_argument("--repository", type=Path, default=Path.cwd())
    args = parser.parse_args()
    source = check_release(args.repository, args.tag, args.commit,
                           json.loads(args.releases.read_text(encoding="utf-8")))
    print(f"Eligible Firmware release {args.tag} from {source}")


if __name__ == "__main__":
    main()
