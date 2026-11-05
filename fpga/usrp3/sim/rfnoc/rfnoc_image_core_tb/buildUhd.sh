#!/usr/bin/env bash
#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
# Build UHD and the MPM simulator, then export paths for the Cocotb testbench.

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    echo "Source this script from bash: source $0" >&2
    exit 2
fi

__uhd_prepend_path() {
    local variable_name="$1"
    local entry="$2"
    local -n variable_ref="$variable_name"

    case ":${variable_ref}:" in
        *":${entry}:"*) ;;
        *) variable_ref="${entry}${variable_ref:+:${variable_ref}}" ;;
    esac
    export "$variable_name"
}

__build_uhd_mpm_sim() {
    local testbench_dir repo_root repo_name prefix
    local python_executable python_bin_dir python_site_rel python_site_dir
    local python_lib_dir jobs cmake_executable

    testbench_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)" || return 1
    repo_root="$(git -C "$testbench_dir" rev-parse --show-toplevel)" || return 1
    repo_name="$(basename -- "$repo_root")"
    prefix="${UHD_SIM_PREFIX:-$HOME/uhd/$repo_name}"
    mkdir -p "$prefix" || return 1
    prefix="$(cd -- "$prefix" && pwd)" || return 1

    if [[ -n "${VIRTUAL_ENV:-}" && -x "$VIRTUAL_ENV/bin/python3" ]]; then
        python_executable="$VIRTUAL_ENV/bin/python3"
    else
        python_executable="$(command -v python3)" || return 1
    fi
    python_bin_dir="$(dirname -- "$python_executable")"
    cmake_executable="${UHD_SIM_CMAKE:-$(command -v cmake)}"
    if [[ ! -x "$cmake_executable" ]]; then
        echo "CMake executable not found: $cmake_executable" >&2
        return 1
    fi

    if ! "$python_executable" - <<'PY'
import importlib
import sys

required = {
    "Mako": "mako",
    "requests": "requests",
    "numpy": "numpy",
    "ruamel.yaml": "ruamel.yaml",
    "grpcio": "grpc",
    "grpcio-tools": "grpc_tools",
    "gevent": "gevent",
    "pyudev": "pyudev",
    "pyroute2": "pyroute2",
    "six": "six",
    "netaddr": "netaddr",
}
missing = []
for package, module in required.items():
    try:
        importlib.import_module(module)
    except ImportError:
        missing.append(package)

if missing:
    print("Missing Python packages: " + ", ".join(missing), file=sys.stderr)
    print(
        "Install them into this interpreter with: "
        + sys.executable
        + " -m pip install "
        + " ".join(missing),
        file=sys.stderr,
    )
    raise SystemExit(1)
PY
    then
        return 1
    fi

    jobs="${UHD_SIM_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || printf '4')}"
    echo "Building UHD host tools and MPM simulator"
    echo "Source: $repo_root"
    echo "Python: $python_executable"
    echo "Install prefix: $prefix"
    echo "Build jobs: $jobs"

    local -a extra_cmake_args=()
    if [[ -n "${UHD_SIM_EXTRA_CMAKE_ARGS:-}" ]]; then
        read -r -a extra_cmake_args <<< "$UHD_SIM_EXTRA_CMAKE_ARGS"
    fi

    # sysconfig's relpath(platlib, prefix) is unusable inside a venv whose
    # site-packages lies outside the base interpreter prefix (it yields "../..."),
    # so pin the Python packages to the standard lib/pythonX.Y/site-packages layout.
    python_site_rel="$("$python_executable" -c \
        'import sys; print(f"lib/python{sys.version_info.major}.{sys.version_info.minor}/site-packages")')" || return 1
    python_site_dir="$prefix/$python_site_rel"

    "$cmake_executable" -S "$repo_root/host" -B "$repo_root/host/build" \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DENABLE_SIM=ON \
        -DENABLE_LIBUHD=ON \
        -DENABLE_PYMOD_UTILS=ON \
        -DUHD_BOOST_REQUIRED=ON \
        -DUHD_PYTHON_DIR="$python_site_rel" \
        -DPYTHON_EXECUTABLE="$python_executable" \
        -DRUNTIME_PYTHON_EXECUTABLE="$python_executable" \
        "${extra_cmake_args[@]}" || return $?
    "$cmake_executable" --build "$repo_root/host/build" --parallel "$jobs" || return $?
    "$cmake_executable" --install "$repo_root/host/build" || return $?

    if [[ "${UHD_SIM_SKIP_MPM:-0}" != "1" ]]; then
        "$cmake_executable" -S "$repo_root/mpm" -B "$repo_root/mpm/build-sim" \
            -DCMAKE_INSTALL_PREFIX="$prefix" \
            -DENABLE_SIM=ON \
            -DMPM_DEVICE=sim \
            -DENABLE_MYKONOS=OFF \
            -DENABLE_MAGNESIUM=OFF \
            -DUSRP_MPM_PYTHON_DIR="$python_site_rel" \
            -DPYTHON_EXECUTABLE="$python_executable" \
            -DRUNTIME_PYTHON_EXECUTABLE="$python_executable" || return $?
        "$cmake_executable" --build "$repo_root/mpm/build-sim" --parallel "$jobs" || return $?
        "$cmake_executable" --install "$repo_root/mpm/build-sim" || return $?
    fi

    python_lib_dir="$("$python_executable" -c \
        'import sysconfig; print(sysconfig.get_config_var("LIBDIR") or "")')" || return 1

    if [[ ! -x "$prefix/bin/uhd_usrp_probe" \
        || ! -x "$prefix/bin/rfnoc_image_builder" ]]; then
        echo "Expected UHD tools were not installed under $prefix/bin" >&2
        return 1
    fi
    if [[ "${UHD_SIM_SKIP_MPM:-0}" != "1" ]]; then
        if [[ ! -x "$prefix/bin/usrp_hwd.py" ]]; then
            echo "Expected MPM tools were not installed under $prefix/bin" >&2
            return 1
        fi
        if [[ ! -d "$python_site_dir/usrp_mpm" ]]; then
            echo "The MPM package was not installed under $python_site_dir" >&2
            return 1
        fi
    fi

    __uhd_prepend_path PATH "$python_bin_dir"
    __uhd_prepend_path PATH "$prefix/bin"
    __uhd_prepend_path PYTHONPATH "$python_site_dir"
    __uhd_prepend_path PYTHONPATH "$prefix/bin"
    __uhd_prepend_path LD_LIBRARY_PATH "$prefix/lib"
    if [[ -n "$python_lib_dir" ]]; then
        __uhd_prepend_path LD_LIBRARY_PATH "$python_lib_dir"
    fi

    export UHD_SIM_PREFIX="$prefix"
}

if __build_uhd_mpm_sim; then
    unset -f __build_uhd_mpm_sim __uhd_prepend_path
else
    __uhd_sim_status=$?
    unset -f __build_uhd_mpm_sim __uhd_prepend_path
    return "$__uhd_sim_status"
fi

echo
echo "UHD and the MPM simulator were built from this checkout."
echo "MPM: UHD_SIM_EXTERNAL_CHDR=1 usrp_hwd.py --no-logbuf --default-args \"preset=X420\""
echo "TX: python3 host/examples/python/tx_waveforms.py --args \"type=x4xx,addr=127.0.0.1\" --rate 1.25e9 --freq 2.4e9 --duration 6.4e-6 --channels 0 --waveform sine --wave-freq 1e6 --tx-delay 0.00052"
