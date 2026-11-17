#!/usr/bin/env bash
#
# Copyright 2026 Ettus Research, a National Instruments Brand
# SPDX-License-Identifier: GPL-3.0-or-later
#
set -euo pipefail

if [[ $# != 4 ]]; then
    echo "Usage: $0 {fx3|x3xx|octoclock} SOURCE_DIR TEMP_DIR OUTPUT_DIR" >&2
    exit 1
fi

target=$1
source_dir=$(realpath "$2")
job_dir=$(mktemp -d "$3/firmware-job.XXXXXXXX")
trap 'rm -rf -- "$job_dir"' EXIT
unset FIRMWARE_INPUTS_SHA256

fetch_archive() {
    local directory=$1 filename=$2 archive=$3
    python3 "$source_dir/.ci/utils/fetch_export.py" --export-dir "$directory" \
        --file "$filename" --output "$job_dir/$archive"
    (cd "$job_dir" && sha256sum "$archive") >> "$job_dir/firmware-inputs.sha256"
}

case "$target" in
    fx3)
        fetch_archive "$FX3_SDK_EXPORT_DIR" "$FX3_SDK_EXPORT_FILE" fx3-sdk.tar.gz
        fetch_archive "$ARM_TOOLCHAIN_EXPORT_DIR" "$ARM_TOOLCHAIN_EXPORT_FILE" arm-toolchain.tar.xz
        export FX3_SDK_ROOT="$job_dir/fx3-sdk" ARMGCC_INSTALL_PATH="$job_dir/arm-toolchain"
        mkdir -p "$FX3_SDK_ROOT" "$ARMGCC_INSTALL_PATH"
        tar -xOzf "$job_dir/fx3-sdk.tar.gz" -- fx3_firmware_linux.tar.gz \
            > "$job_dir/fx3_firmware_linux.tar.gz"
        tar -xzf "$job_dir/fx3_firmware_linux.tar.gz" --strip-components=1 -C "$FX3_SDK_ROOT"
        tar -xJf "$job_dir/arm-toolchain.tar.xz" --strip-components=1 -C "$ARMGCC_INSTALL_PATH"
        if [[ ! -f "$FX3_SDK_ROOT/firmware/common/fx3_build_config.mak" ||
            ! -f "$FX3_SDK_ROOT/fw_build/boot_fw/fx3_build_config.mak" ||
            ! -x "$ARMGCC_INSTALL_PATH/bin/arm-none-eabi-gcc" ]]; then
            echo "Invalid FX3 SDK or ARM toolchain archive layout." >&2
            exit 1
        fi
        ;;
    x3xx)
        fetch_archive "$ZPUGCC_EXPORT_DIR" "$ZPUGCC_EXPORT_FILE" zpugcc.zip
        mkdir "$job_dir/zpugcc"
        unzip -q "$job_dir/zpugcc.zip" -d "$job_dir/zpugcc"
        toolchain="$job_dir/zpugcc/zpugcc-master/toolchain"
        if [[ ! -f "$toolchain/fixperm.sh" || ! -f "$toolchain/env.sh" ||
            ! -f "$toolchain/build.sh" ]]; then
            echo "Invalid ZPU source archive: missing toolchain build scripts." >&2
            exit 1
        fi
        (
            cd "$toolchain"
            sh -e fixperm.sh
            . ./env.sh
            export CC="gcc -std=gnu89 -fgnu89-inline"
            sh build.sh
        )
        if [[ ! -x "$toolchain/install/bin/zpu-elf-gcc" ]]; then
            echo "ZPU toolchain build did not produce executable install/bin/zpu-elf-gcc." >&2
            exit 1
        fi
        export PATH="$toolchain/install/bin:$PATH"
        ;;
    octoclock)
        ;;
    *)
        echo "Unknown firmware target: $target" >&2
        exit 1
        ;;
esac

if [[ -f "$job_dir/firmware-inputs.sha256" ]]; then
    export FIRMWARE_INPUTS_SHA256="$job_dir/firmware-inputs.sha256"
fi
bash "$source_dir/.ci/firmware/build.sh" "$target" "$source_dir" "$job_dir/work" "$4"
