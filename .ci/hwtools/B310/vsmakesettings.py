#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: MIT
#

from hwtools.api import vapi

# Set to False to exclude the DDR3 interface (ENABLE_DRAM) from the build.
ENABLE_DRAM = True


def do_options():
    vapi.set_project_name(name="B310_FPGA", pretty_name="USRP B310 FPGA")
    vapi.set_top_sim_entity("b310")
    vapi.set_top_synth_entity("b310")


def do_files():
    if ENABLE_DRAM:
        vapi.add_sv_compile_macro("ENABLE_DRAM", 1)

    # b310 related files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/b300")

    # library
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/rfnoc")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/control")

    vapi.remove_from_fileset("/build-ip/")
    vapi.remove_from_fileset("/build")
    vapi.remove_from_fileset("/xsim_proj/")
    vapi.remove_from_fileset(".*lib/rfnoc/.*_tb")
    vapi.remove_from_fileset("pll-v")


def do_preparse():
    pass


def do_precompile():
    pass


def do_presynth():
    pass


def do_finish():
    pass


def vhook_warn_filter(msgstr):
    return False
