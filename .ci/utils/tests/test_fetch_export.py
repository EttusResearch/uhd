#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Tests for retrieving and verifying export files."""

import csv
import hashlib
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile

SCRIPT = Path(__file__).resolve().parents[1] / "fetch_export.py"


class FetchExportTests(unittest.TestCase):
    """Test retrieval and verification of files from exports server."""

    def setUp(self):
        """Create a temporary export and checksum fixtures."""
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.export = self.root / "export"
        self.export.mkdir()
        (self.export / ".archives").mkdir()
        self.destination = self.root / "output"
        self.filename = "some folder/sdk.tar.gz"
        self.content = b"export contents\r\n"
        self.sha1 = hashlib.sha1(self.content).hexdigest()

    def manifest(self, rows):
        """Write a manifest containing the given rows."""
        with (self.export / "manifest-all.txt").open("w", newline="", encoding="utf-8") as file:
            writer = csv.writer(file, delimiter="\t")
            writer.writerow([".file", ".archive", ".type", ".sha1.lf", ".sha1.crlf"])
            writer.writerows(rows)

    def entry(self, archive=".archives/windows.zip", sha1=None):
        """Return a manifest row for the fixture file."""
        return [
            self.filename,
            archive,
            "txt",
            "0" * 40,
            self.sha1 if sha1 is None else sha1,
        ]

    def zip(self, content=None):
        """Create a ZIP archive containing the fixture file."""
        with ZipFile(self.export / ".archives/windows.zip", "w") as archive:
            archive.writestr(self.filename, self.content if content is None else content)

    def run_fetch(self, filename=None, location_args=None):
        """Run the fetcher against the temporary export."""
        return subprocess.run(
            [
                sys.executable,
                str(SCRIPT),
                *(location_args or ["--export-dir", str(self.export)]),
                "--file",
                filename or self.filename,
                "--output",
                str(self.destination),
            ],
            capture_output=True,
            text=True,
        )

    def add_version(self, channel, group, version, content):
        """Create a versioned export with a matching manifest."""
        export = self.root / "component" / channel / "export" / group / version
        source = export / self.filename
        source.parent.mkdir(parents=True)
        source.write_bytes(content)
        sha1 = hashlib.sha1(content).hexdigest()
        (export / "manifest-all.txt").write_text(
            ".file\t.archive\t.type\t.sha1.lf\t.sha1.crlf\n"
            f"{self.filename}\t\tbin\t{sha1}\t{sha1}\n",
            encoding="utf-8",
        )

    def test_latest_orders_version_components_and_builds_numerically(self):
        """Pick the latest complete official export, not the lexically last directory."""
        self.add_version("official", "1.9", "1.9.9f99", b"older group")
        self.add_version("official", "1.10", "1.10.3f99", b"older patch")
        self.add_version("official", "1.10", "1.10.4f9", b"older build")
        self.add_version("official", "1.10", "1.10.4f10", b"latest official")
        self.add_version("prototype", "2.0", "2.0.0f0", b"newer but different channel")
        base = self.root / "component"
        (base / "official/export/1.10/1.10.5f0").mkdir()
        result = self.run_fetch(location_args=["--base-dir", str(base), "--latest"])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("1.10.4f10", result.stdout)
        self.assertEqual(self.destination.read_bytes(), b"latest official")

    def test_exact_version_uses_only_requested_channel(self):
        """Fetch the exact prototype version even if other exports are available."""
        self.add_version("official", "1.3", "1.3.4f0", b"official")
        self.add_version("prototype", "1.3", "1.3.4f0", b"prototype")
        self.add_version("prototype", "1.3", "1.3.5f0", b"newer prototype")
        args = ["--base-dir", str(self.root / "component"), "--channel", "prototype", "--version"]
        result = self.run_fetch(location_args=[*args, "1.3.4f0"])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.destination.read_bytes(), b"prototype")
        missing = self.run_fetch(location_args=[*args, "1.3.6f0"])
        self.assertNotEqual(missing.returncode, 0)
        self.assertIn("No export with a manifest", missing.stderr)

    def test_latest_does_not_fall_back_on_manifest_mismatch(self):
        """Reject a bad manifest on the latest export instead of using an older export."""
        self.add_version("official", "1.3", "1.3.4f0", b"older")
        self.add_version("official", "1.3", "1.3.5f0", b"newest")
        latest_manifest = self.root / "component/official/export/1.3/1.3.5f0/manifest-all.txt"
        latest_manifest.write_text(
            ".file\t.archive\t.type\t.sha1.lf\t.sha1.crlf\n"
            f"{self.filename}\t\tbin\t{'0' * 40}\t{'0' * 40}\n",
            encoding="utf-8",
        )
        args = ["--base-dir", str(self.root / "component"), "--latest"]
        result = self.run_fetch(location_args=args)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Manifest SHA-1 mismatch", result.stderr)
        self.assertFalse(self.destination.exists())

    def test_base_dir_requires_one_version_selector(self):
        """Reject missing and conflicting version selectors."""
        base = ["--base-dir", str(self.root / "component")]
        for flags in ([], ["--latest", "--version", "1.3.4f0"]):
            with self.subTest(flags=flags):
                result = self.run_fetch(location_args=[*base, *flags])
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertFalse(self.destination.exists())

    def test_fetch_from_archive_using_crlf_manifest_hash(self):
        """Fetch an archived file using the CRLF manifest hash."""
        self.zip()
        self.manifest([self.entry()])
        result = self.run_fetch()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.destination.read_bytes(), self.content)

    def test_fetch_direct_file_using_lf_manifest_hash(self):
        """Fetch a direct export file using the LF manifest hash."""
        source = self.export / self.filename
        source.parent.mkdir()
        source.write_bytes(self.content)
        self.manifest([[self.filename, "", "bin", self.sha1, self.sha1]])
        result = self.run_fetch()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.destination.read_bytes(), self.content)

    def test_manifest_checksum_failure_does_not_replace_destination(self):
        """Keep the existing destination when the manifest checksum fails."""
        self.zip()
        self.destination.write_bytes(b"existing")
        self.manifest([self.entry(sha1="f" * 40)])
        result = self.run_fetch()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Manifest SHA-1 mismatch", result.stderr)
        self.assertEqual(self.destination.read_bytes(), b"existing")
        self.assertFalse(list(self.root.glob(".export-*")))

    def test_missing_duplicate_or_malformed_manifest_entries_fail(self):
        """Reject missing, duplicate, or malformed manifest entries."""
        self.zip()
        for rows in ([], [self.entry(), self.entry()], [self.entry(sha1="invalid")]):
            with self.subTest(rows=rows):
                self.manifest(rows)
                self.assertNotEqual(self.run_fetch().returncode, 0)
                self.assertFalse(self.destination.exists())

    def test_rejects_traversal_and_escaping_archive_symlinks(self):
        """Reject export paths and archive symlinks that escape the root."""
        self.manifest([self.entry()])
        self.assertNotEqual(self.run_fetch(filename="../outside").returncode, 0)
        self.manifest([self.entry(archive="../outside.zip")])
        self.assertNotEqual(self.run_fetch().returncode, 0)
        (self.export / ".archives/windows.zip").symlink_to(self.root / "outside.zip")
        self.manifest([self.entry()])
        self.assertNotEqual(self.run_fetch().returncode, 0)
        self.assertFalse(self.destination.exists())

    def test_missing_archive_member_fails(self):
        """Reject an archive without the requested file."""
        self.manifest([self.entry()])
        with ZipFile(self.export / ".archives/windows.zip", "w") as archive:
            archive.writestr("other", self.content)
        self.assertNotEqual(self.run_fetch().returncode, 0)
        self.assertFalse(self.destination.exists())


if __name__ == "__main__":
    unittest.main()
