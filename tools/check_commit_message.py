#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Reject Copilot authors and co-authors in the reachable commit history."""

import argparse
import os
import re
import subprocess
import sys


def check_commit_authors(repo_path, source_branch, excluded_commits=""):
    """Reject Copilot authors and co-authors in the reachable commit history."""
    source = subprocess.check_output(
        ["git", "rev-parse", "--verify", f"{source_branch or 'HEAD'}^{{commit}}"],
        cwd=repo_path,
        encoding="utf-8",
    ).strip()
    excluded = set()
    for commit in excluded_commits.split(","):
        commit = commit.strip().lower()
        if not commit:
            continue
        if not re.fullmatch(r"[0-9a-f]{4,64}", commit) or len(commit) > len(source):
            raise ValueError(f"Invalid excluded commit hash: {commit!r}")
        if len(commit) < len(source):
            matches = subprocess.check_output(
                ["git", "rev-parse", f"--disambiguate={commit}"],
                cwd=repo_path,
                encoding="utf-8",
            ).splitlines()
            if not matches:
                raise ValueError(f"Unknown excluded commit hash: {commit!r}")
            if len(matches) != 1:
                raise ValueError(f"Ambiguous excluded commit hash: {commit!r}")
            object_type = subprocess.check_output(
                ["git", "cat-file", "-t", matches[0]],
                cwd=repo_path,
                encoding="utf-8",
            ).strip()
            if object_type != "commit":
                raise ValueError(f"Excluded hash is not a commit: {commit!r}")
            commit = matches[0].lower()
        excluded.add(commit)
    # Each commit produces three NUL-separated fields: hash, author, and
    # Co-authored-by trailers. The trailers can contain multiple lines.
    records = subprocess.check_output(
        [
            "git",
            "log",
            "-z",
            "--format=%H%x00%an <%ae>%x00%(trailers:key=Co-authored-by)",
            source,
        ],
        cwd=repo_path,
        encoding="utf-8",
    ).split("\0")
    # Git ends its output with a NUL; the preceding fields form groups of three.
    if records[-1] or (len(records) - 1) % 3:
        raise ValueError("Unexpected output from git log.")
    found = False
    for index in range(0, len(records) - 1, 3):
        commit, author, coauthors = records[index : index + 3]
        if commit.lower() in excluded:
            continue
        authors = "\n".join(filter(None, (author, coauthors)))
        if "copilot" in authors.lower():
            print(f"Copilot author found in commit {commit}:\n{authors}", file=sys.stderr)
            found = True
    if found:
        raise ValueError("Commit history must not list Copilot as an author or co-author.")


def main():
    """Check the history of the selected commit, defaulting to HEAD."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-branch", help="Starting commit or branch. Defaults to HEAD.")
    parser.add_argument("--repo-path", default=os.getcwd(), help="Path to the Git repository.")
    parser.add_argument(
        "--excluded-commits",
        default="",
        help="Comma-separated commit hashes to exclude from the check.",
    )
    args = parser.parse_args()
    try:
        check_commit_authors(
            args.repo_path,
            args.source_branch,
            args.excluded_commits,
        )
    except (ValueError, subprocess.CalledProcessError) as error:
        print(f"Commit author check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
