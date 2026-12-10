#!/usr/bin/env python3
#
# Copyright 2025 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: MIT
#

import os
import sys

from hwtools.api import vapi, pathapi, pp

# Device config passed as compile macros (see do_files() below).
# Mirrors x420_bsp.yml: RF_CORE is derived, not set directly. Setting RF_BW to 200 or 400
# (anything but 1000) selects the resampler-equipped rf_core_400m_x420 core.
RF_BW = 1000
RF_CORE = "RF_CORE_1000M" if RF_BW == 1000 else "RF_CORE_400M"

def do_options():
    vapi.set_project_name(name="X420_FPGA", pretty_name="USRP X420 FPGA")
    vapi.set_top_synth_entity("x4xx")
    vapi.set_top_sim_entity("x4xx")
    pathapi.set_workspace_base("repo")

def do_files():
    # Pull in xilinx libraries.
    if not vapi.is_xmlparse():
        vapi.find_files_and_add_to_fileset(
            path="%XILINX%/data/verilog/src/unisims"
        )

    # x400 related files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/common")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/x410")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/dboards", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/dboards/hbx")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/common")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/x420")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/1000m")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/400m_x420")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/400m", regex="adc*")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/400m", regex="dac*")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/rf/full/rf_core_full.sv")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/ip/x4xx_ps_rfdc_bd/common/regmap")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/ip/x4xx_ps_rfdc_bd/x420_ps_rfdc_bd/regmap")
    # library
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/axi")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/axi4s_sv")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/control")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/dsp")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/fifo")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/rfnoc")
    vapi.remove_from_fileset("axi_fifo_2clk.v")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/lib/sim/fifo/axi_fifo_2clk_sim.v")

    # regmap files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/regmap", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/regmap/x420", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/regmap", tree=False)
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/top/x400/cpld/regmap/x410", tree=False)

    # duplicate exclusions
    vapi.remove_from_fileset("build-.*")
    vapi.remove_from_fileset("xsim_proj")
    vapi.remove_from_fileset("lattice/impl1")
    vapi.remove_from_fileset("crossbar_tb/")
    vapi.remove_from_fileset("glbl.v")

    # simulation files
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/sim/packages")
    vapi.find_files_and_add_to_fileset(base="repo", path="fpga/usrp3/sim/rfnoc")

    # check for hbx CPLD
    cpld_impl_path = "fpga/usrp3/top/x400/dboards/hbx/cpld/"
    cpld_source_path = pathapi.get_abs_path(base="repo", path=cpld_impl_path, checkexist=False)
    if not os.path.isdir(cpld_source_path):
        pp.printerr(f"HBX implementation is missing. {os.linesep}"
                    f"Please copy the HBX files to your workspace by executing the following command: {os.linesep}"
                    f"git restore --source HBX_SOURCE_BRANCH -- {cpld_source_path}")
        sys.exit(1)

    vapi.add_sv_compile_macro("X420", 1)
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
