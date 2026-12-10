#!/usr/bin/env python3
#
# Copyright 2025 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: MIT
#

from hwtools.api import vapi, pathapi

# Device config passed as compile macros (see do_files() below).
# Mirrors x440_bsp.yml: RF_CORE and X440_2SPC_PS_RFDC_BD are derived, not set directly,
# so we can't reproduce an invalid combination (e.g. RF_CORE_400M, which the real BSP
# can never produce).
RF_BW = 1600
USE_FABRIC_RESAMPLERS = False  # Only legal when RF_BW == 200.
RF_CORE = "RF_CORE_200M" if USE_FABRIC_RESAMPLERS else "RF_CORE_FULL"

def do_options():
    vapi.set_project_name(name="X440_FPGA", pretty_name="USRP X440 FPGA")
    vapi.set_top_synth_entity("x4xx")
    vapi.set_top_sim_entity("x4xx")
    pathapi.set_workspace_base("repo")

def do_files():
    # x400 related files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/common")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/x440")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/dboards", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/dboards/fbx")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/common")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/full")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/200m_x440")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/ip/x4xx_ps_rfdc_bd/common/regmap")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/ip/x4xx_ps_rfdc_bd/x440_ps_rfdc_bd/regmap")

    # library
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/rfnoc")

    # regmap files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/regmap", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/regmap/x440", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/regmap", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/regmap/x440", tree=False)

    # remove duplicates
    vapi.remove_from_fileset("crossbar_tb/")

    vapi.add_sv_compile_macro("X440", 1)
    vapi.add_sv_compile_macro("RF_BW", RF_BW)
    vapi.add_sv_compile_macro(RF_CORE, 1)
    if USE_FABRIC_RESAMPLERS:
        vapi.add_sv_compile_macro("X440_2SPC_PS_RFDC_BD", 1)

def do_preparse():
    pass

def do_precompile():
    pass

def do_presynth():
    pass

def do_finish():
    vapi.run_user_function(function="update_xmlparse_files", base="self", path="../common.py")

def vhook_warn_filter(msgstr):
    return False
