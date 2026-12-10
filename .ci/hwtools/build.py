#!/usr/bin/env python3
#
# Copyright 2025 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: MIT
#
# Generates the register maps for the X400 based FPGA designs.
#

import os
from hwtools.api import WorkingFolder, cmd

# X400-based targets that generate and check register maps via xmlparse
# (HBX is present when the HBX branch is merged in CI).
X400_VARIANTS = ("X410", "X420", "X440", "HBX")

# assume the variant is called as the directory
for variant in X400_VARIANTS:
    if not os.path.isdir(variant):
        continue
    with WorkingFolder(variant, delete_and_recreate=False, create_ok=False):
        # check if vsmakesettings.py exists
        if not os.path.isfile("vsmakesettings.py"):
            continue
        # generate register map
        cmd.runlive("xmlparse", "--clean", raise_on_err=True)
        cmd.runlive("xmlparse", raise_on_err=True)
