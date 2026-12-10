#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: MIT
#

from hwtools.api import vapi

# Device config passed as compile macros (see do_files() below).
# Change these to select 1GbE (False) or 10GbE (True) for each SFP port.
SFP0_10GBE = True
SFP1_10GBE = True


def do_options():
    vapi.set_project_name(name="X310_FPGA", pretty_name="USRP X310 FPGA")
    vapi.set_top_sim_entity("x300")
    vapi.set_top_synth_entity("x300")


def do_files():
    # x300 related files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x300", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x300/coregen_dsp")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x300/ip")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x300/dboards/obx")

    # library
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/rfnoc")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/control")

    # simulation files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x300/sim")

    vapi.remove_from_fileset("/build-ip/")
    vapi.remove_from_fileset("/build")
    vapi.remove_from_fileset("/xsim_proj/")
    vapi.remove_from_fileset(".*lib/rfnoc/.*_tb")
    vapi.remove_from_fileset("pll-v")

    vapi.add_sv_compile_macro("X300", 1)
    # Suppress duplicate `module glbl` definitions in coregen_dsp/hbdec{1,2,3}.v.
    vapi.add_sv_compile_macro("GLBL", 1)
    if SFP0_10GBE or SFP1_10GBE:
        vapi.add_sv_compile_macro("BUILD_10G", 1)
    if not SFP0_10GBE or not SFP1_10GBE:
        vapi.add_sv_compile_macro("BUILD_1G", 1)
    if SFP0_10GBE:
        vapi.add_sv_compile_macro("SFP0_10GBE", 1)
    else:
        vapi.add_sv_compile_macro("SFP0_1GBE", 1)
    if SFP1_10GBE:
        vapi.add_sv_compile_macro("SFP1_10GBE", 1)
    else:
        vapi.add_sv_compile_macro("SFP1_1GBE", 1)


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
