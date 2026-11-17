#!/usr/bin/env bash
#
# Copyright 2026 Ettus Research, a National Instruments Brand
# SPDX-License-Identifier: GPL-3.0-or-later
#
set -euo pipefail

if [[ $# != 4 ]]; then
    echo "Usage: $0 {fx3|x3xx|octoclock} SOURCE_DIR WORK_DIR OUTPUT_DIR" >&2
    exit 1
fi

target=$1
source_dir=$(realpath "$2")
mkdir -p "$3" "$4"
work_dir=$(realpath "$3")
output_dir=$(realpath "$4")
if [[ -n $(ls -A "$work_dir") || -n $(ls -A "$output_dir") ]]; then
    echo "Firmware work and output directories must be empty." >&2
    exit 1
fi

case "$target" in
    fx3)
        : "${FX3_SDK_ROOT:?Set FX3_SDK_ROOT to the pristine FX3 SDK}"
        : "${ARMGCC_INSTALL_PATH:?Set ARMGCC_INSTALL_PATH to the ARM toolchain}"
        export PATH="$ARMGCC_INSTALL_PATH/bin:$PATH"
        ARMGCC_VERSION=$(arm-none-eabi-gcc -dumpfullversion)
        export ARMGCC_VERSION
        export FX3FWROOT="$work_dir/sdk"
        cp -a "$FX3_SDK_ROOT" "$FX3FWROOT"
        chmod -R u+w "$FX3FWROOT"
        find "$FX3FWROOT" -type f \( -name '*.c' -o -name '*.h' -o -name '*.S' \
            -o -name '*.ld' -o -name '*.mak' \) -exec dos2unix -q {} +
        patch --batch --fuzz=0 -p1 -d "$FX3FWROOT" \
            < "$source_dir/firmware/fx3/b200/fx3_mem_map.patch"
        cp -a "$source_dir/firmware/fx3/b200" "$work_dir/b200"
        make -C "$work_dir/b200/firmware" clean
        make -C "$work_dir/b200/bootloader" clean
        # Firmware clean does not remove its final HEX; never reuse an old output.
        rm -f "$work_dir/b200/firmware/usrp_b200_fw.hex"
        make -C "$work_dir/b200/firmware" CYFXBUILD=gcc
        cp "$work_dir/b200/firmware/usrp_b200_fw.hex" "$output_dir/"
        # The bootloader and firmware share objects, but not compiler flags.
        make -C "$work_dir/b200/bootloader" clean
        make -C "$work_dir/b200/bootloader"
        cp "$work_dir/b200/bootloader/usrp_b200_bl.img" "$output_dir/"
        required=(usrp_b200_fw.hex usrp_b200_bl.img)
        compiler=arm-none-eabi-gcc
        ;;
    x3xx)
        cmake -S "$source_dir/firmware/usrp3" -B "$work_dir/build"
        cmake --build "$work_dir/build" --parallel
        cp "$work_dir/build/x300/x300_main."{bin,coe,rom,elf,map,ihx,dump} "$output_dir/"
        cp "$output_dir/x300_main.bin" "$output_dir/usrp_x300_fw.bin"
        required=(x300_main.coe usrp_x300_fw.bin)
        compiler=zpu-elf-gcc
        ;;
    octoclock)
        cmake -S "$source_dir/firmware/octoclock" -B "$work_dir/build"
        cmake --build "$work_dir/build" --parallel
        cp "$work_dir/build/"{octoclock_r4_fw.hex,octoclock_r4_fw.bin,octoclock_bootloader.hex} \
            "$output_dir/"
        required=(octoclock_r4_fw.hex octoclock_r4_fw.bin octoclock_bootloader.hex)
        compiler=avr-gcc
        ;;
    *)
        echo "Unknown firmware target: $target" >&2
        exit 1
        ;;
esac

for file in "${required[@]}"; do
    if [[ ! -s "$output_dir/$file" ]]; then
        echo "Missing or empty firmware output: $file" >&2
        exit 1
    fi
done
commit=$(git -C "$source_dir" rev-parse HEAD)
{
    printf 'target=%s\ncommit=%s\n' "$target" "$commit"
    if [[ -n "${FIRMWARE_IMAGE:-}" ]]; then
        printf 'container=%s\n' "$FIRMWARE_IMAGE"
    fi
    "$compiler" --version
    if [[ -n "${FIRMWARE_INPUTS_SHA256:-}" ]]; then
        cat "$FIRMWARE_INPUTS_SHA256"
    fi
} > "$output_dir/build-info.txt"
cd "$output_dir"
sha256sum ./* > SHA256SUMS
