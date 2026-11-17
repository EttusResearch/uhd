#!/usr/bin/env bash
#
# Copyright 2026 Ettus Research, a National Instruments Brand
# SPDX-License-Identifier: GPL-3.0-or-later
#
set -euo pipefail

if [[ $# != 4 || ! "$1" =~ ^(install|restore|install-ip)$ ]]; then
    echo "Usage: $0 {install|install-ip|restore} TOP_DIR ARTIFACT_DIR BACKUP_FILE" >&2
    exit 1
fi

action=$1
top_dir=$(realpath "$2")
backup=$4
coe="$top_dir/ip/bootram/bootram.coe"
if [[ ! -f "$coe" ]]; then
    echo "Missing X3xx bootram source: $coe" >&2
    exit 1
fi

if [[ "$action" == restore ]]; then
    if [[ -f "$backup" ]]; then
        cp "$backup" "$coe"
        rm "$backup"
    fi
    exit 0
fi

artifact_dir=$(realpath "$3")
if [[ -f "$backup" ]]; then
    echo "Refusing to overwrite an existing bootram backup: $backup" >&2
    exit 1
fi
(
    cd "$artifact_dir"
    sha256sum --check SHA256SUMS
)
if [[ ! -s "$artifact_dir/x300_main.coe" ]]; then
    echo "Missing generated X3xx firmware COE." >&2
    exit 1
fi
cp "$coe" "$backup"
cp "$artifact_dir/x300_main.coe" "$coe"

# Vivado IP is staged per part, e.g. build-ip/xc7k325tffg900-2/bootram.
shopt -s nullglob
if [[ "$action" == install-ip ]]; then
    # refresh_ip.sh compares Git history, which cannot identify generated firmware.
    # Rebuild only bootram after cache restoration, retaining all other cached IP.
    rm -rf "$top_dir"/build-ip/*/bootram
else
    built_coes=("$top_dir"/build-ip/*/bootram/bootram.coe)
    if [[ ${#built_coes[@]} == 0 ]]; then
        echo "Missing built X3xx bootram IP under $top_dir/build-ip/*/bootram." >&2
        exit 1
    fi
    for built_coe in "${built_coes[@]}"; do
        cmp "$coe" "$built_coe"
    done
fi
