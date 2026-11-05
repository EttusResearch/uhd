//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Module: rfnoc_ta_x4xx_eth
//
// Description:
//
//   Testbench stub for the X4xx Ethernet transport adapter. It keeps unused
//   physical-interface, control, and AXI signals inactive so the image-core
//   internal Ethernet path can be simulated without the board adapter.
//
// Parameters:
//
//   Interface-compatible parameters are retained for RFNoC instantiation.
//
// Signals:
//
//   Unused adapter and bus outputs are driven inactive.
//

`default_nettype none

module rfnoc_ta_x4xx_eth #(
  parameter integer PROTOCOL [3:0] = {0, 0, 0, 0},
  parameter        CHDR_W     = 64,
  parameter        BYTE_MTU   = $clog2(8*1024),
  parameter [ 7:0] QSFP_NUM   = 8'd0,
  parameter        NODE_INST  = 0,
  parameter [15:0] PROTOVER   = {8'd1, 8'd0}
) (
  input  wire  core_arst,
  input  wire  rfnoc_ctrl_clk,
  input  wire  rfnoc_ctrl_rst,
  input  wire  rfnoc_chdr_clk,
  input  wire  rfnoc_chdr_rst,
  input  wire  refclk_p,
  input  wire  refclk_n,
  input  wire  dclk,
  output logic [3:0] tx_p,
  output logic [3:0] tx_n,
  input  wire  [3:0] rx_p,
  input  wire  [3:0] rx_n,
  output logic         recovered_clk,
  input  wire  [15:0] device_id,
  output logic [ 3:0] rx_irq,
  output logic [ 3:0] tx_irq,
  output logic [127:0] port_info,
  output logic [ 3:0] link_up,
  output logic [ 3:0] activity,
  input  wire         axil_rst,
  input  wire         axil_clk,
  input  wire  [39:0] axil_awaddr,
  input  wire         axil_awvalid,
  output logic        axil_awready,
  input  wire  [31:0] axil_wdata,
  input  wire  [ 3:0] axil_wstrb,
  input  wire         axil_wvalid,
  output logic        axil_wready,
  output logic [ 1:0] axil_bresp,
  output logic        axil_bvalid,
  input  wire         axil_bready,
  input  wire  [39:0] axil_araddr,
  input  wire         axil_arvalid,
  output logic        axil_arready,
  output logic [31:0] axil_rdata,
  output logic [ 1:0] axil_rresp,
  output logic        axil_rvalid,
  input  wire         axil_rready,
  input  wire         axi_rst,
  input  wire         axi_clk,
  output logic [48:0] axi_araddr,
  output logic [ 1:0] axi_arburst,
  output logic [ 3:0] axi_arcache,
  output logic [ 7:0] axi_arlen,
  output logic [ 0:0] axi_arlock,
  output logic [ 2:0] axi_arprot,
  output logic [ 3:0] axi_arqos,
  input  wire         axi_arready,
  output logic [ 2:0] axi_arsize,
  output logic        axi_arvalid,
  output logic [48:0] axi_awaddr,
  output logic [ 1:0] axi_awburst,
  output logic [ 3:0] axi_awcache,
  output logic [ 7:0] axi_awlen,
  output logic [ 0:0] axi_awlock,
  output logic [ 2:0] axi_awprot,
  output logic [ 3:0] axi_awqos,
  input  wire         axi_awready,
  output logic [ 2:0] axi_awsize,
  output logic        axi_awvalid,
  output logic        axi_bready,
  input  wire  [ 1:0] axi_bresp,
  input  wire         axi_bvalid,
  input  wire  [127:0] axi_rdata,
  input  wire         axi_rlast,
  output logic        axi_rready,
  input  wire  [ 1:0] axi_rresp,
  input  wire         axi_rvalid,
  output logic [127:0] axi_wdata,
  output logic        axi_wlast,
  input  wire         axi_wready,
  output logic [15:0] axi_wstrb,
  output logic        axi_wvalid,
  output logic [4*CHDR_W-1:0] s_rfnoc_chdr_tdata,
  output logic [         3:0] s_rfnoc_chdr_tlast,
  output logic [         3:0] s_rfnoc_chdr_tvalid,
  input  wire  [         3:0] s_rfnoc_chdr_tready,
  input  wire  [4*CHDR_W-1:0] m_rfnoc_chdr_tdata,
  input  wire  [         3:0] m_rfnoc_chdr_tlast,
  input  wire  [         3:0] m_rfnoc_chdr_tvalid,
  output logic [         3:0] m_rfnoc_chdr_tready
);
  always_comb begin
    tx_p = '0;
    tx_n = '0;
    recovered_clk = 1'b0;
    rx_irq = '0;
    tx_irq = '0;
    port_info = '0;
    link_up = '0;
    activity = '0;
    axil_awready = 1'b0;
    axil_wready = 1'b0;
    axil_bresp = '0;
    axil_bvalid = 1'b0;
    axil_arready = 1'b0;
    axil_rdata = '0;
    axil_rresp = '0;
    axil_rvalid = 1'b0;
    axi_araddr = '0;
    axi_arburst = '0;
    axi_arcache = '0;
    axi_arlen = '0;
    axi_arlock = '0;
    axi_arprot = '0;
    axi_arqos = '0;
    axi_arsize = '0;
    axi_arvalid = 1'b0;
    axi_awaddr = '0;
    axi_awburst = '0;
    axi_awcache = '0;
    axi_awlen = '0;
    axi_awlock = '0;
    axi_awprot = '0;
    axi_awqos = '0;
    axi_awsize = '0;
    axi_awvalid = 1'b0;
    axi_bready = 1'b0;
    axi_rready = 1'b0;
    axi_wdata = '0;
    axi_wlast = 1'b0;
    axi_wstrb = '0;
    axi_wvalid = 1'b0;
    s_rfnoc_chdr_tdata = '0;
    s_rfnoc_chdr_tlast = '0;
    s_rfnoc_chdr_tvalid = '0;
    m_rfnoc_chdr_tready = '0;
  end
endmodule

`default_nettype wire