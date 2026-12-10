#!/usr/bin/env python3
#
# Copyright 2025 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: MIT
#

from hwtools.api import vapi

# Device config passed as compile macros (see do_files() below).
# Change these to lint against a different RF bandwidth / RF core variant.
RF_BW = 400
RF_CORE = "RF_CORE_400M"


def do_options():
    vapi.set_project_name(name="X410_FPGA", pretty_name="USRP X410 FPGA")
    vapi.set_top_sim_entity("x4xx")
    vapi.set_top_synth_entity("x4xx")


def do_files():
    # x400 related files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/common")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/x410")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/dboards", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/dboards/zbx")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/common")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/100m")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/200m")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/400m")
    vapi.find_files_and_add_to_fileset(
        base="repo", path="fpga/usrp3/top/x400/ip/x4xx_ps_rfdc_bd/common/regmap"
    )
    vapi.find_files_and_add_to_fileset(
        base="repo", path="fpga/usrp3/top/x400/ip/x4xx_ps_rfdc_bd/x410_ps_rfdc_bd/regmap"
    )

    # library
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/rfnoc")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/control")

    # regmap files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/regmap", tree=False)
    vapi.find_files_and_add_to_fileset(
        base="repo", path="fpga/usrp3/top/x400/regmap/x410", tree=False
    )
    vapi.find_files_and_add_to_fileset(
        base="repo", path="fpga/usrp3/top/x400/cpld/regmap", tree=False
    )
    vapi.find_files_and_add_to_fileset(
        base="repo", path="fpga/usrp3/top/x400/cpld/regmap/x410", tree=False
    )

    # simulation files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/sim")

    vapi.remove_from_fileset("/build-ip/")
    vapi.remove_from_fileset("/build")
    vapi.remove_from_fileset("/xsim_proj/")
    vapi.remove_from_fileset(".*lib/rfnoc/.*_tb")
    vapi.remove_from_fileset("pll-v")

    vapi.add_sv_compile_macro("X410", 1)
    vapi.add_sv_compile_macro("RF_BW", RF_BW)
    vapi.add_sv_compile_macro(RF_CORE, 1)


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
