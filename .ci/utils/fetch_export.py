#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Fetch one file from a mounted Perforce export and verify its checksums."""

import argparse
import csv
import hashlib
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path, PurePosixPath
from zipfile import BadZipFile, ZipFile


VERSION_PATTERN = re.compile(r"([0-9]+(?:\.[0-9]+)*)(?:([a-z]+)([0-9]+))?", re.IGNORECASE)


def export_path(root, relative):
    """Resolve an export-relative path, rejecting traversal and escaping links."""
    path = PurePosixPath(relative)
    if (
        not relative
        or not path.parts
        or "\\" in relative
        or path.is_absolute()
        or ".." in path.parts
    ):
        raise ValueError(f"Invalid export-relative path: {relative!r}")
    resolved = root.joinpath(*path.parts).resolve()
    try:
        resolved.relative_to(root)
    except ValueError:
        raise ValueError(f"Export path escapes its root: {relative!r}")
    return resolved


def resolve_version(base_dir, channel, version):
    """Find an exact version, or the newest version with a manifest in the channel."""
    if version is not None and not VERSION_PATTERN.fullmatch(version):
        raise ValueError(f"Invalid export version: {version!r}")

    base = Path(base_dir).resolve(strict=True)
    channel_dir = export_path(base, f"{channel}/export")
    candidates = []
    for group in channel_dir.iterdir():
        if not re.fullmatch(r"[0-9]+(?:\.[0-9]+)*", group.name) or not group.is_dir():
            continue
        group_dir = export_path(channel_dir, group.name)
        for entry in group_dir.iterdir():
            match = VERSION_PATTERN.fullmatch(entry.name)
            if not match or (version is not None and entry.name != version) or not entry.is_dir():
                continue
            directory = export_path(group_dir, entry.name)
            if not export_path(directory, "manifest-all.txt").is_file():
                continue
            number, stage, build = match.groups()
            key = (tuple(map(int, number.split("."))), (stage or "").lower(), int(build or 0))
            candidates.append((key, directory))

    if not candidates:
        requested = repr(version) if version is not None else "any version"
        raise ValueError(f"No export with a manifest found for {requested} in {channel_dir}")
    newest = max(key for key, _ in candidates)
    matches = [directory for key, directory in candidates if key == newest]
    if len(matches) != 1:
        raise ValueError(
            f"Ambiguous export version in {channel_dir}: {', '.join(map(str, matches))}"
        )
    return matches[0]


def manifest_entry(root, filename):
    """Find and validate the manifest entry for an export file."""
    manifest = export_path(root, "manifest-all.txt")
    with manifest.open(encoding="utf-8-sig", newline="") as stream:
        rows = csv.DictReader(stream, delimiter="\t")
        required = {".file", ".archive", ".type", ".sha1.lf", ".sha1.crlf"}
        if not rows.fieldnames or not required.issubset(rows.fieldnames):
            raise ValueError(f"Unsupported export manifest format: {manifest}")
        matches = [row for row in rows if row[".file"] == filename]
    if len(matches) != 1:
        raise ValueError(f"Expected one manifest entry for {filename!r}, found {len(matches)}")
    row = matches[0]
    if any(
        not re.fullmatch(r"[0-9a-fA-F]{40}", row[key] or "") for key in (".sha1.lf", ".sha1.crlf")
    ):
        raise ValueError(f"Invalid SHA-1 in manifest entry for {filename!r}")
    return row


def fetch(root, filename, destination):
    """Fetch an export file and verify its checksums before replacing the destination."""
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise ValueError(f"Export root is not a directory: {root}")
    export_path(root, filename)
    row = manifest_entry(root, filename)
    destination = Path(destination)
    if not destination.parent.is_dir():
        raise ValueError(f"Destination directory does not exist: {destination.parent}")

    with tempfile.NamedTemporaryFile(
        dir=destination.parent, prefix=".perforce-export-", delete=False
    ) as temp:
        temporary = Path(temp.name)
    try:
        if row[".archive"]:
            archive = export_path(root, row[".archive"])
            with ZipFile(archive) as zip_file:
                entries = [info for info in zip_file.infolist() if info.filename == filename]
                if len(entries) != 1 or entries[0].is_dir():
                    raise ValueError(f"Expected one file named {filename!r} in {archive}")
                with zip_file.open(entries[0]) as source, temporary.open("wb") as target:
                    shutil.copyfileobj(source, target)
        else:
            with export_path(root, filename).open("rb") as source, temporary.open("wb") as target:
                shutil.copyfileobj(source, target)

        sha1 = hashlib.sha1()
        with temporary.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                sha1.update(block)
        if sha1.hexdigest() not in {row[".sha1.lf"].lower(), row[".sha1.crlf"].lower()}:
            raise ValueError(f"Manifest SHA-1 mismatch for {filename!r}")
        os.replace(temporary, destination)
    finally:
        temporary.unlink(missing_ok=True)


def main():
    """Parse command-line arguments and fetch the requested export file."""
    parser = argparse.ArgumentParser(description=__doc__)
    location = parser.add_mutually_exclusive_group(required=True)
    location.add_argument("--base-dir", help="Mounted component directory above the channels")
    location.add_argument("--export-dir", help="Mounted export version directory (no selection)")
    parser.add_argument(
        "--channel", choices=("official", "prototype"), help="Export channel (default: official)"
    )
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument(
        "--latest", action="store_true", help="Select the newest version in the channel"
    )
    selection.add_argument("--version", help="Select an exact export version, e.g. 1.3.4f0")
    parser.add_argument(
        "--file", required=True, help="Export-relative file path from manifest-all.txt"
    )
    parser.add_argument("--output", required=True, help="Destination file")
    args = parser.parse_args()
    if args.base_dir is not None and not (args.latest or args.version is not None):
        parser.error("--base-dir requires --latest or --version")
    if args.export_dir is not None and (args.channel or args.latest or args.version is not None):
        parser.error("--channel, --latest, and --version require --base-dir")
    try:
        root = args.export_dir
        if args.base_dir is not None:
            root = resolve_version(args.base_dir, args.channel or "official", args.version)
            print(f"Selected Perforce export: {root}", flush=True)
        fetch(root, args.file, args.output)
    except (OSError, ValueError, KeyError, BadZipFile) as exc:
        print(f"Perforce export fetch failed: {exc}", file=sys.stderr)
        return 1
    print(f"Verified {args.file} -> {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
