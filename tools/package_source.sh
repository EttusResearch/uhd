#!/bin/sh
# Copyright 2020 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Shell script to generate uhd tar.gz packages.
# Builds 2 packages. One with the firmware, fpga, and mpm folders and one without

set -e

echo_help () {
    echo "-h/--help: This help doc"
    echo "-d/--dir /path/to/uhd/root: Point to custom path. Defaults to '../'"
    echo "-n/--name Specifies package name. Required"
    echo "-f/--fpganame Specifies fpga package name. If unspecified, '_fpga' gets appended to provided name"
}

check_tools () {
    missing_tools=0
    for tool in tar bzip2 gzip xz compress; do
        if tool_path=$(command -v "$tool"); then
            printf '\nTool: %s (%s)\n' "$tool" "$tool_path"
            # ncompress uses -V rather than --version. Version output may go
            # to stderr; leave both streams visible in the build log.
            if [ "$tool" = compress ]; then
                "$tool" -V || echo "WARNING: Could not determine $tool version" >&2
            else
                "$tool" --version || echo "WARNING: Could not determine $tool version" >&2
            fi
        else
            echo "ERROR: Required tool '$tool' was not found on PATH" >&2
            missing_tools=1
        fi
    done
    if [ "$missing_tools" -ne 0 ]; then
        echo "Install the missing tools before packaging (Ubuntu: tar bzip2 gzip xz-utils ncompress)." >&2
        exit 1
    fi
}

build_archive () {
    archive_name=$1
    archive_format=$2
    shift 2
    archive_path="$UHD_ROOTDIR/build/$archive_name.tar.$archive_format"
    started_at=$(date +%s)
    printf '\n[%s] Building %s\n' "$(date -u '+%Y-%m-%dT%H:%M:%SZ')" "$archive_path"

    # Keep tar/compressor diagnostics on their original streams. Capture the
    # status in the else branch so set -e does not stop the remaining archives.
    if tar --exclude='.git*' "$@" -cf "$archive_path" -C "$UHD_ROOTDIR/build/root/" .; then
        archive_status=0
        archive_result=OK
    else
        archive_status=$?
        archive_result=FAILED
        UHD_EXITSTATUS=1
        printf 'ERROR: Archive %s failed: format=.tar.%s, tar_exit=%s\n' \
            "$archive_path" "$archive_format" "$archive_status" >&2
        if [ "$archive_format" = Z ]; then
            echo "NOTE: compress can return 2 when no size reduction is achieved; see its diagnostics above. This is not necessarily a missing tool." >&2
        fi
        if [ -f "$archive_path" ]; then
            echo "WARNING: $archive_path may be incomplete; do not use it as a release artifact." >&2
        fi
    fi

    elapsed_seconds=$(( $(date +%s) - started_at ))
    archive_bytes=missing
    if [ -f "$archive_path" ]; then
        archive_bytes=$(wc -c < "$archive_path" | tr -d '[:space:]')
    fi
    archive_report="$archive_result | $archive_path | tar_exit=$archive_status | duration=${elapsed_seconds}s | bytes=$archive_bytes"
    printf '[%s] %s\n' "$(date -u '+%Y-%m-%dT%H:%M:%SZ')" "$archive_report"
    archive_summary="${archive_summary}${archive_report}
"
}

while [ $# -gt 0 ]
do
key="$1"

case $key in
    -h|--help)
        echo_help
        exit 0
        ;;
    -d|--dir)
        UHD_ROOTDIR="$2"
        shift # past argument
        shift # past value
        ;;
    -n|--name)
        UHD_TARNAME="$2"
        shift # past argument
        shift # past value
        ;;
    -f|--fpganame)
        UHD_TARFPGANAME="$2"
        shift # past argument
        shift # past value
        ;;
    *)    # unknown option
        echo "Unknown argument"
        exit 1
        ;;
esac
done

if [ -z "$UHD_ROOTDIR" ]; then
    UHD_ROOTDIR='..'
fi
echo "Root Dir: "$UHD_ROOTDIR

if [ -z "$UHD_TARNAME" ]; then
    echo_help
    exit 1
fi

if [ -z "$UHD_TARFPGANAME" ]; then
    UHD_TARFPGANAME="${UHD_TARNAME}_fpga"
fi

check_tools
UHD_EXITSTATUS=0
archive_summary=

# Create working directory if it doesn't already exist otherwise clear it
if [ ! -d "$UHD_ROOTDIR/build/root" ]; then
    mkdir -p $UHD_ROOTDIR/build/root
else
    rm -r $UHD_ROOTDIR/build/root/*
fi

# Copy basic source and create tar.gz
cp -R $UHD_ROOTDIR/host $UHD_ROOTDIR/build/root
cp -R $UHD_ROOTDIR/images $UHD_ROOTDIR/build/root
cp -R $UHD_ROOTDIR/tools $UHD_ROOTDIR/build/root
find $UHD_ROOTDIR/build/root/ -type d -name "build*" -exec rm -r {} +

build_archive "$UHD_TARNAME" bz2 -j
build_archive "$UHD_TARNAME" gz -z
build_archive "$UHD_TARNAME" xz -J
# Allow output without size reduction; verbose mode reports the compression ratio.
build_archive "$UHD_TARNAME" Z --use-compress-program='compress -f -v'

# Copy firmware, fpga, and mpm folders and create tar.gz
cp -R $UHD_ROOTDIR/firmware $UHD_ROOTDIR/build/root
cp -R $UHD_ROOTDIR/fpga $UHD_ROOTDIR/build/root
cp -R $UHD_ROOTDIR/mpm $UHD_ROOTDIR/build/root
find $UHD_ROOTDIR/build/root/ -type d -name "build*" -exec rm -r {} +

build_archive "$UHD_TARFPGANAME" bz2 -j
build_archive "$UHD_TARFPGANAME" gz -z
build_archive "$UHD_TARFPGANAME" xz -J
build_archive "$UHD_TARFPGANAME" Z --use-compress-program='compress -f -v'

printf '\nArchive summary:\n%s' "$archive_summary"
printf 'Package source exit status: %s\n' "$UHD_EXITSTATUS"
exit $UHD_EXITSTATUS
