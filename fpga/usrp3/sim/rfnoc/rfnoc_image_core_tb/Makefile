#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#

SIM = questa
TOPLEVEL_LANG = verilog

TB_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
BASE_DIR := $(abspath $(TB_DIR)/../../../top)
include $(BASE_DIR)/../tools/make/viv_preamble.mak

X400_DIR := $(BASE_DIR)/x400
USRP3_DIR := $(abspath $(BASE_DIR)/..)
IMAGE_CORE_NAME ?= usrp_x420_fpga_CG_1000
BUILD_DIR ?= $(X400_DIR)/build-$(IMAGE_CORE_NAME)

ifeq ($(strip $(MODELSIM_INI)),)
$(error MODELSIM_INI is not set; source ../../../top/x400/setupenv.sh before running make)
endif

include $(LIB_DIR)/control/Makefile.srcs
include $(LIB_DIR)/rfnoc/Makefile.srcs
include $(LIB_DIR)/axi/Makefile.srcs
include $(LIB_DIR)/fifo/Makefile.srcs
include $(LIB_DIR)/dsp/Makefile.srcs
include $(LIB_DIR)/axi4_sv/Makefile.srcs
include $(LIB_DIR)/axi4s_sv/Makefile.srcs
include $(LIB_DIR)/axi4lite_sv/Makefile.srcs
include $(LIB_DIR)/rfnoc/xport_sv/Makefile.srcs
include $(LIB_DIR)/packet_proc/Makefile.srcs
include $(LIB_DIR)/xge_interface/Makefile.srcs
include $(USRP3_DIR)/sim/packages/Makefile.srcs
include $(LIB_DIR)/rfnoc/blocks/rfnoc_block_replay/Makefile.srcs
RFNOC_REPLAY_SRCS := $(RFNOC_OOT_SRCS)
include $(BUILD_DIR)/Makefile.inc

RFNOC_PACKAGE_SRCS := \
	$(abspath $(LIB_DIR)/rfnoc/core/ctrlport_pkg.sv) \
	$(abspath $(LIB_DIR)/rfnoc/core/rfnoc_chdr_utils_pkg.sv)
CONTROL_LIB_SRCS := $(filter-out $(RFNOC_PACKAGE_SRCS),$(CONTROL_LIB_SRCS))
RFNOC_FRAMEWORK_SRCS := $(filter-out $(RFNOC_PACKAGE_SRCS),$(RFNOC_FRAMEWORK_SRCS))
RFNOC_IMAGE_CORE_SIM_SRCS := $(filter-out $(LIB_DIR)/rfnoc/transport_adapters/rfnoc_ta_x4xx_eth/%,$(RFNOC_IMAGE_CORE_SRCS))
# Questa compiles VERILOG_SOURCES as SystemVerilog, so skip legacy modules
# that use reserved identifiers.
VERILOG_SRCS_INCOMPATIBLE_WITH_SYSTEMVERILOG := $(addprefix $(LIB_DIR)/rfnoc/, \
	const.v \
	fosphor/fifo_srl.v \
	fosphor/f15_core.v \
	fosphor/axi_logpwr.v \
)
SIM_SOURCE_FILES := \
	$(SIM_PACKAGES_SRCS) \
	$(RFNOC_PACKAGE_SRCS) \
	$(AXI4_SV_SRCS) \
	$(AXI4S_SV_SRCS) \
	$(AXI4LITE_SV_SRCS) \
	$(FIFO_SRCS) \
	$(AXI_SRCS) \
	$(RFNOC_FRAMEWORK_SRCS) \
	$(DSP_SRCS) \
	$(CONTROL_LIB_SRCS) \
	$(PACKET_PROC_SRCS) \
	$(XGE_INTERFACE_SRCS) \
	$(RFNOC_SRCS) \
	$(RFNOC_XPORT_SV_SRCS) \
	$(RFNOC_IMAGE_CORE_SIM_SRCS) \
	$(LIB_DIR)/dsp/hb_filter/axis_hb_utils_pkg.sv \
	$(USRP3_DIR)/sim/rfnoc/sim_clock_gen.sv \
	$(TB_DIR)/rfnoc_ta_x4xx_eth_stub.sv \
	$(TB_DIR)/rfnoc_image_core_tb.sv \
	$(VIVADO_PATH)/data/verilog/src/glbl.v \
	$(RFNOC_REPLAY_SRCS)
VERILOG_SOURCES = $(filter-out $(VERILOG_SRCS_INCOMPATIBLE_WITH_SYSTEMVERILOG),$(filter %.v %.sv,$(SIM_SOURCE_FILES)))
VHDL_SOURCES += $(filter %.vhd,$(PACKET_PROC_SRCS))
VHDL_SOURCES += $(LIB_DIR)/rfnoc/blocks/rfnoc_block_duc/build-ip/xc7k410tffg900-2/dds_sin_cos_lut_only/sim/dds_sin_cos_lut_only.vhd
COMPILE_ARGS += +incdir+$(BUILD_DIR) +incdir+$(LIB_DIR) +incdir+$(LIB_DIR)/control +incdir+$(LIB_DIR)/dsp +incdir+$(X400_DIR)
COMPILE_ARGS += $(foreach def,$(RFNOC_IMAGE_CORE_DEFS),+define+$(def))
COMPILE_ARGS += +define+UHD_SIMULATION
SIM_ARGS += -modelsimini $(MODELSIM_INI) -L unisims_ver -L unimacro_ver -L unifast_ver -L xpm -L secureip -L dds_compiler_v6_0_28
SIM_ARGS += -qwavedb=+signal=$(TB_DIR)/qwave_signals.txt+maxbits=8192
# qrun (cocotb's QIS/qrun flow, Questa >= 2025.2) rejects the positional work.glbl that vsim accepts.
# Lazy (=) so QUESTA_VERSION_* from cocotb's Makefile.questa are available at expansion time.
QUESTA_IS_QRUN = $(shell test $(QUESTA_VERSION_MAJOR)$(QUESTA_VERSION_MINOR) -ge 20252 2>/dev/null && echo 1)
# Cocotb passes vopt options separately for qrun, but through vsim for its compat flow.
VOPT_ARGS += $(if $(filter 1,$(QUESTA_IS_QRUN)),-designfile design.bin)
SIM_ARGS += $(if $(filter 1,$(QUESTA_IS_QRUN)),,-voptargs=+designfile)
SIM_ARGS += $(if $(filter 1,$(QUESTA_IS_QRUN)),-top glbl,work.glbl)
VLOG_ARGS = -timescale $(COCOTB_HDL_TIMEUNIT)/$(COCOTB_HDL_TIMEPRECISION)
SIM_BUILD = $(TB_DIR)/sim_build
COCOTB_TOPLEVEL = rfnoc_image_core_tb
COCOTB_TEST_MODULES = test_rfnoc_image_core
export PYTHONPATH := $(TB_DIR):$(PYTHONPATH)

include $(shell cocotb-config --makefiles)/Makefile.sim