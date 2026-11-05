//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Module: rfnoc_image_core_tb
//
// Description:
//
//   Top-level Cocotb testbench for the X420 RFNoC image core. It supplies the
//   simulated clocks, reset, and board-interface tie-offs, and exposes the
//   host-DMA streams to Cocotb.
//
//   `dut` below instantiates the generated X420 `CG_1000` RFNoC image core.
//   It is generated from
//   `fpga/usrp3/top/x400/x420_CG_1000_rfnoc_image_core.yml`
//   (`image_core_name: usrp_x420_fpga_CG_1000`). From
//   `fpga/usrp3/top/x400`, run:
//     rfnoc_image_builder -y x420_CG_1000_rfnoc_image_core.yml -G
//   This generates `build-usrp_x420_fpga_CG_1000/rfnoc_image_core.sv`.
//
// Parameters:
//
//   None.
//
// Signals:
//
//   The host-DMA ports connect Cocotb traffic to the simulated image core.
//

`include "rfnoc_image_core.vh"

module rfnoc_image_core_tb (
  input  wire [ 63:0] s_dma_tdata,
  input  wire [  7:0] s_dma_tkeep,
  input  wire         s_dma_tlast,
  input  wire         s_dma_tvalid,
  output wire         s_dma_tready,
  input  wire         m_dma_tready,
  output wire [ 63:0] m_dma_tdata,
  output wire [  7:0] m_dma_tkeep,
  output wire         m_dma_tlast,
  output wire         m_dma_tvalid,
  output wire [127:0] radio_tx_data_radio0,
  output wire         radio_tx_running_radio0
);

  timeunit 1ns/1ps;

  wire chdr_aclk;
  wire ctrl_aclk;
  wire ce_clk;
  wire fast_ce_clk;
  wire radio0_clk;
  wire radio1_clk;
  wire radio0_2x_clk;
  wire radio1_2x_clk;
  wire dram0_clk;
  wire dram1_clk;
  // X420 radio ports transfer four complex samples per radio-clock cycle.
  localparam [63:0] RADIO_SPC = 64'd4;
  logic [63:0] radio0_time = '0;
  logic [63:0] radio1_time = '0;
  logic [127:0] radio1_rx_data = '0;
  logic        radio1_rx_stb = 1'b1;
  wire         radio1_rx_running;

  localparam real RX_TONE_FREQUENCY_HZ = 1.0e6;
  localparam real RX_TONE_AMPLITUDE = 0.3;
  localparam real TWO_PI = PkgMath::TAU;
  localparam real RADIO1_SAMPLE_RATE_HZ = 1.25e9;
  localparam real RX_PHASE_STEP_RAD =
    TWO_PI * RX_TONE_FREQUENCY_HZ / RADIO1_SAMPLE_RATE_HZ;

  real radio1_rx_phase = 0.0;
  wire [511:0] e2v_dma_tdata;
  wire         e2v_dma_tlast;
  wire         e2v_dma_tready;
  wire         e2v_dma_tvalid;
  wire [511:0] v2e_dma_tdata;
  wire         v2e_dma_tlast;
  wire         v2e_dma_tready;
  wire         v2e_dma_tvalid;
  logic        tb_reset = 1'b1;
  wire         radio0_ctrl_req_wr;
  wire         radio0_ctrl_req_rd;
  wire [19:0]  radio0_ctrl_req_addr;
  wire [31:0]  radio0_ctrl_req_data;
  wire         radio1_ctrl_req_wr;
  wire         radio1_ctrl_req_rd;
  wire [19:0]  radio1_ctrl_req_addr;
  wire [31:0]  radio1_ctrl_req_data;
  logic        radio0_ctrl_resp_ack = 1'b0;
  logic        radio1_ctrl_resp_ack = 1'b0;
  logic [31:0] radio0_ctrl_resp_data = '0;
  logic [31:0] radio1_ctrl_resp_data = '0;

  function automatic logic [31:0] encode_radio1_rx_sample(input real phase);
    PkgComplex::sc16_t sample;
    begin
      sample = PkgComplex::polar_to_sc16(RX_TONE_AMPLITUDE, phase);
      encode_radio1_rx_sample = {sample.re, sample.im};
    end
  endfunction

  sim_clock_gen #(.PERIOD(5.0)) chdr_aclk_gen (.clk(chdr_aclk), .rst());
  sim_clock_gen #(.PERIOD(25.0)) ctrl_aclk_gen (.clk(ctrl_aclk), .rst());
  sim_clock_gen #(.PERIOD(3.75), .AUTOSTART(0)) ce_clk_gen (.clk(ce_clk), .rst());
  sim_clock_gen #(.PERIOD(3.2)) radio0_clk_gen (.clk(radio0_clk), .rst());
  sim_clock_gen #(.PERIOD(3.2)) radio1_clk_gen (.clk(radio1_clk), .rst());
  sim_clock_gen #(.PERIOD(3.0), .AUTOSTART(1)) fast_ce_clk_gen (.clk(fast_ce_clk), .rst());
  sim_clock_gen #(.PERIOD(1.6), .AUTOSTART(0)) radio0_2x_clk_gen (.clk(radio0_2x_clk), .rst());
  sim_clock_gen #(.PERIOD(1.6), .AUTOSTART(0)) radio1_2x_clk_gen (.clk(radio1_2x_clk), .rst());
  sim_clock_gen #(.PERIOD(4.0), .AUTOSTART(1)) dram0_clk_gen (.clk(dram0_clk), .rst());
  sim_clock_gen #(.PERIOD(4.0), .AUTOSTART(1)) dram1_clk_gen (.clk(dram1_clk), .rst());

  initial begin
    repeat (8) @(posedge ctrl_aclk);
    tb_reset <= 1'b0;
  end

  always_ff @(posedge radio0_clk) begin
    if (tb_reset)
      radio0_time <= '0;
    else
      radio0_time <= radio0_time + RADIO_SPC;
  end

  always_ff @(posedge radio1_clk) begin
    if (tb_reset)
      radio1_time <= '0;
    else
      radio1_time <= radio1_time + RADIO_SPC;
  end

  // Acknowledge radio ControlPort requests; the debug dboard requires no DB model.
  always_ff @(posedge radio0_clk) begin
    if (tb_reset) begin
      radio0_ctrl_resp_ack <= 1'b0;
      radio0_ctrl_resp_data <= '0;
    end else begin
      radio0_ctrl_resp_ack <= radio0_ctrl_req_wr | radio0_ctrl_req_rd;
      radio0_ctrl_resp_data <= '0;
    end
  end

  always_ff @(posedge radio1_clk) begin
    if (tb_reset) begin
      radio1_ctrl_resp_ack <= 1'b0;
      radio1_ctrl_resp_data <= '0;
    end else begin
      radio1_ctrl_resp_ack <= radio1_ctrl_req_wr | radio1_ctrl_req_rd;
      radio1_ctrl_resp_data <= '0;
    end
  end

  always @(posedge radio1_clk) begin : radio1_rx_tone_gen
    real phase;
    if (tb_reset) begin
      radio1_rx_data <= '0;
      radio1_rx_stb <= 1'b0;
      radio1_rx_phase <= 0.0;
    end else begin
      phase = radio1_rx_phase;
      for (int lane = 0; lane < RADIO_SPC; lane++) begin
        radio1_rx_data[lane*32 +: 32] <= encode_radio1_rx_sample(phase);
        phase = phase + RX_PHASE_STEP_RAD;
        if (phase >= TWO_PI)
          phase = phase - TWO_PI;
      end
      radio1_rx_phase <= phase;
      radio1_rx_stb <= 1'b1;
    end
  end

  eth_ipv4_internal #(
    .CHDR_W         (512),
    .NET_CHDR_W     (512),
    .BYTE_MTU       (13),
    .DWIDTH         (32),
    .AWIDTH         (15),
    .PORTNUM        (8'd0),
    .RFNOC_PROTOVER (`RFNOC_PROTOVER),
    .NODE_INST      (5)
  ) eth_ipv4_internal_i (
    .bus_clk       (chdr_aclk),
    .bus_rst       (tb_reset),
    .s_axi_aclk    (ctrl_aclk),
    .s_axi_aresetn (1'b1),
    .s_axi_awaddr  ('0),
    .s_axi_awvalid (1'b0),
    .s_axi_awready (),
    .s_axi_wdata   ('0),
    .s_axi_wstrb   ('0),
    .s_axi_wvalid  (1'b0),
    .s_axi_wready  (),
    .s_axi_bresp   (),
    .s_axi_bvalid  (),
    .s_axi_bready  (1'b0),
    .s_axi_araddr  ('0),
    .s_axi_arvalid (1'b0),
    .s_axi_arready (),
    .s_axi_rdata   (),
    .s_axi_rresp   (),
    .s_axi_rvalid  (),
    .s_axi_rready  (1'b0),
    .e2h_tdata     (m_dma_tdata),
    .e2h_tkeep     (m_dma_tkeep),
    .e2h_tlast     (m_dma_tlast),
    .e2h_tvalid    (m_dma_tvalid),
    .e2h_tready    (m_dma_tready),
    .h2e_tdata     (s_dma_tdata),
    .h2e_tkeep     (s_dma_tkeep),
    .h2e_tlast     (s_dma_tlast),
    .h2e_tvalid    (s_dma_tvalid),
    .h2e_tready    (s_dma_tready),
    .e2v_tdata     (e2v_dma_tdata),
    .e2v_tlast     (e2v_dma_tlast),
    .e2v_tvalid    (e2v_dma_tvalid),
    .e2v_tready    (e2v_dma_tready),
    .v2e_tdata     (v2e_dma_tdata),
    .v2e_tlast     (v2e_dma_tlast),
    .v2e_tvalid    (v2e_dma_tvalid),
    .v2e_tready    (v2e_dma_tready),
    .device_id     (16'd1)
  );

  rfnoc_image_core dut (
    .chdr_aclk                    (chdr_aclk),
    .ctrl_aclk                    (ctrl_aclk),
    .core_arst                    (tb_reset),
    .ce_clk                       (ce_clk),
    .fast_ce_clk                  (fast_ce_clk),
    .radio0_clk                   (radio0_clk),
    .radio1_clk                   (radio1_clk),
    .radio0_2x_clk                (radio0_2x_clk),
    .radio1_2x_clk                (radio1_2x_clk),
    .dram0_clk                    (dram0_clk),
    .dram1_clk                    (dram1_clk),
    .device_id                    (16'd1),
    .m_ctrlport_radio0_resp_ack   (radio0_ctrl_resp_ack),
    .m_ctrlport_radio0_resp_status('0),
    .m_ctrlport_radio0_resp_data  (radio0_ctrl_resp_data),
    .m_ctrlport_radio1_resp_ack   (radio1_ctrl_resp_ack),
    .m_ctrlport_radio1_resp_status('0),
    .m_ctrlport_radio1_resp_data  (radio1_ctrl_resp_data),
    .radio_time0                  (radio0_time),
    .radio_time1                  (radio1_time),
    .pps0                         ('0),
    .pps1                         ('0),
    .radio_rx_data_radio0         ('0),
    .radio_rx_stb_radio0          ('1),
    .radio_tx_stb_radio0          ('1),
    .radio_rx_data_radio1         (radio1_rx_data),
    .radio_rx_stb_radio1          (radio1_rx_stb),
    .radio_rx_running_radio1      (radio1_rx_running),
    .radio_tx_stb_radio1          ('0),
    .dram0_axi_rst                ('0),
    .dram0_m_axi_awready          ('0),
    .dram0_m_axi_wready           ('0),
    .dram0_m_axi_bid              ('0),
    .dram0_m_axi_bresp            ('0),
    .dram0_m_axi_buser            ('0),
    .dram0_m_axi_bvalid           ('0),
    .dram0_m_axi_arready           ('0),
    .dram0_m_axi_rid               ('0),
    .dram0_m_axi_rdata             ('0),
    .dram0_m_axi_rresp             ('0),
    .dram0_m_axi_rlast             ('0),
    .dram0_m_axi_ruser             ('0),
    .dram0_m_axi_rvalid            ('0),
    .dram1_axi_rst                 ('0),
    .dram1_m_axi_awready           ('0),
    .dram1_m_axi_wready            ('0),
    .dram1_m_axi_bid               ('0),
    .dram1_m_axi_bresp             ('0),
    .dram1_m_axi_buser             ('0),
    .dram1_m_axi_bvalid            ('0),
    .dram1_m_axi_arready           ('0),
    .dram1_m_axi_rid               ('0),
    .dram1_m_axi_rdata             ('0),
    .dram1_m_axi_rresp             ('0),
    .dram1_m_axi_rlast             ('0),
    .dram1_m_axi_ruser             ('0),
    .dram1_m_axi_rvalid            ('0),
    .qsfp0_refclk_p               ('0),
    .qsfp0_refclk_n               ('0),
    .qsfp0_dclk                   ('0),
    .qsfp0_rx_p                   ('0),
    .qsfp0_rx_n                   ('0),
    .qsfp0_device_id              ('0),
    .qsfp0_axil_rst               ('0),
    .qsfp0_axil_clk               ('0),
    .qsfp0_axil_awaddr            ('0),
    .qsfp0_axil_awvalid           ('0),
    .qsfp0_axil_wdata             ('0),
    .qsfp0_axil_wstrb             ('0),
    .qsfp0_axil_wvalid            ('0),
    .qsfp0_axil_bready            ('0),
    .qsfp0_axil_araddr            ('0),
    .qsfp0_axil_arvalid           ('0),
    .qsfp0_axil_rready            ('0),
    .qsfp0_axi_rst                ('0),
    .qsfp0_axi_clk                ('0),
    .qsfp0_axi_arready            ('0),
    .qsfp0_axi_awready            ('0),
    .qsfp0_axi_bresp              ('0),
    .qsfp0_axi_bvalid             ('0),
    .qsfp0_axi_rdata              ('0),
    .qsfp0_axi_rlast              ('0),
    .qsfp0_axi_rresp              ('0),
    .qsfp0_axi_rvalid             ('0),
    .qsfp0_axi_wready             ('0),
    .qsfp1_refclk_p               ('0),
    .qsfp1_refclk_n               ('0),
    .qsfp1_dclk                   ('0),
    .qsfp1_rx_p                   ('0),
    .qsfp1_rx_n                   ('0),
    .qsfp1_device_id              ('0),
    .qsfp1_axil_rst               ('0),
    .qsfp1_axil_clk               ('0),
    .qsfp1_axil_awaddr            ('0),
    .qsfp1_axil_awvalid           ('0),
    .qsfp1_axil_wdata             ('0),
    .qsfp1_axil_wstrb             ('0),
    .qsfp1_axil_wvalid            ('0),
    .qsfp1_axil_bready            ('0),
    .qsfp1_axil_araddr            ('0),
    .qsfp1_axil_arvalid           ('0),
    .qsfp1_axil_rready            ('0),
    .qsfp1_axi_rst                ('0),
    .qsfp1_axi_clk                ('0),
    .qsfp1_axi_arready            ('0),
    .qsfp1_axi_awready            ('0),
    .qsfp1_axi_bresp              ('0),
    .qsfp1_axi_bvalid             ('0),
    .qsfp1_axi_rdata              ('0),
    .qsfp1_axi_rlast              ('0),
    .qsfp1_axi_rresp              ('0),
    .qsfp1_axi_rvalid             ('0),
    .qsfp1_axi_wready             ('0),
    .s_dma_tdata                  (e2v_dma_tdata),
    .s_dma_tlast                  (e2v_dma_tlast),
    .s_dma_tvalid                 (e2v_dma_tvalid),
    .s_dma_tready                 (e2v_dma_tready),
    .m_dma_tready                 (v2e_dma_tready),
    .gpio0_in                     ('0),
    .gpio1_in                     ('0),
    .m_dma_tdata                  (v2e_dma_tdata),
    .m_dma_tlast                  (v2e_dma_tlast),
    .m_dma_tvalid                 (v2e_dma_tvalid),
    .m_ctrlport_radio0_req_wr     (radio0_ctrl_req_wr),
    .m_ctrlport_radio0_req_rd     (radio0_ctrl_req_rd),
    .m_ctrlport_radio0_req_addr   (radio0_ctrl_req_addr),
    .m_ctrlport_radio0_req_data   (radio0_ctrl_req_data),
    .m_ctrlport_radio0_req_byte_en(),
    .m_ctrlport_radio0_req_has_time(),
    .m_ctrlport_radio0_req_time   (),
    .m_ctrlport_radio1_req_wr     (radio1_ctrl_req_wr),
    .m_ctrlport_radio1_req_rd     (radio1_ctrl_req_rd),
    .m_ctrlport_radio1_req_addr   (radio1_ctrl_req_addr),
    .m_ctrlport_radio1_req_data   (radio1_ctrl_req_data),
    .m_ctrlport_radio1_req_byte_en(),
    .m_ctrlport_radio1_req_has_time(),
    .m_ctrlport_radio1_req_time   (),
    .radio_rx_running_radio0      (),
    .radio_tx_data_radio0         (radio_tx_data_radio0),
    .radio_tx_running_radio0      (radio_tx_running_radio0),
    .radio_tx_data_radio1         (),
    .radio_tx_running_radio1      (),
    .dram0_m_axi_awid             (),
    .dram0_m_axi_awaddr           (),
    .dram0_m_axi_awlen            (),
    .dram0_m_axi_awsize           (),
    .dram0_m_axi_awburst          (),
    .dram0_m_axi_awlock           (),
    .dram0_m_axi_awcache          (),
    .dram0_m_axi_awprot           (),
    .dram0_m_axi_awqos            (),
    .dram0_m_axi_awregion         (),
    .dram0_m_axi_awuser           (),
    .dram0_m_axi_awvalid          (),
    .dram0_m_axi_wdata            (),
    .dram0_m_axi_wstrb            (),
    .dram0_m_axi_wlast            (),
    .dram0_m_axi_wuser            (),
    .dram0_m_axi_wvalid           (),
    .dram0_m_axi_bready           (),
    .dram0_m_axi_arid             (),
    .dram0_m_axi_araddr           (),
    .dram0_m_axi_arlen            (),
    .dram0_m_axi_arsize           (),
    .dram0_m_axi_arburst          (),
    .dram0_m_axi_arlock           (),
    .dram0_m_axi_arcache          (),
    .dram0_m_axi_arprot           (),
    .dram0_m_axi_arqos            (),
    .dram0_m_axi_arregion         (),
    .dram0_m_axi_aruser           (),
    .dram0_m_axi_arvalid          (),
    .dram0_m_axi_rready           (),
    .dram1_m_axi_awid             (),
    .dram1_m_axi_awaddr           (),
    .dram1_m_axi_awlen            (),
    .dram1_m_axi_awsize           (),
    .dram1_m_axi_awburst          (),
    .dram1_m_axi_awlock           (),
    .dram1_m_axi_awcache          (),
    .dram1_m_axi_awprot           (),
    .dram1_m_axi_awqos            (),
    .dram1_m_axi_awregion         (),
    .dram1_m_axi_awuser           (),
    .dram1_m_axi_awvalid          (),
    .dram1_m_axi_wdata            (),
    .dram1_m_axi_wstrb            (),
    .dram1_m_axi_wlast            (),
    .dram1_m_axi_wuser            (),
    .dram1_m_axi_wvalid           (),
    .dram1_m_axi_bready           (),
    .dram1_m_axi_arid             (),
    .dram1_m_axi_araddr           (),
    .dram1_m_axi_arlen            (),
    .dram1_m_axi_arsize           (),
    .dram1_m_axi_arburst          (),
    .dram1_m_axi_arlock           (),
    .dram1_m_axi_arcache          (),
    .dram1_m_axi_arprot           (),
    .dram1_m_axi_arqos            (),
    .dram1_m_axi_arregion         (),
    .dram1_m_axi_aruser           (),
    .dram1_m_axi_arvalid          (),
    .dram1_m_axi_rready           (),
    .dna                          (),
    .qsfp0_tx_p                   (),
    .qsfp0_tx_n                   (),
    .qsfp0_recovered_clk          (),
    .qsfp0_rx_irq                 (),
    .qsfp0_tx_irq                 (),
    .qsfp0_port_info              (),
    .qsfp0_link_up                (),
    .qsfp0_activity               (),
    .qsfp0_axil_awready           (),
    .qsfp0_axil_wready            (),
    .qsfp0_axil_bresp             (),
    .qsfp0_axil_bvalid            (),
    .qsfp0_axil_arready           (),
    .qsfp0_axil_rdata             (),
    .qsfp0_axil_rresp             (),
    .qsfp0_axil_rvalid            (),
    .qsfp0_axi_araddr             (),
    .qsfp0_axi_arburst            (),
    .qsfp0_axi_arcache            (),
    .qsfp0_axi_arlen              (),
    .qsfp0_axi_arlock             (),
    .qsfp0_axi_arprot             (),
    .qsfp0_axi_arqos              (),
    .qsfp0_axi_arsize             (),
    .qsfp0_axi_arvalid            (),
    .qsfp0_axi_awaddr             (),
    .qsfp0_axi_awburst            (),
    .qsfp0_axi_awcache            (),
    .qsfp0_axi_awlen              (),
    .qsfp0_axi_awlock             (),
    .qsfp0_axi_awprot             (),
    .qsfp0_axi_awqos              (),
    .qsfp0_axi_awsize             (),
    .qsfp0_axi_awvalid            (),
    .qsfp0_axi_bready             (),
    .qsfp0_axi_rready             (),
    .qsfp0_axi_wdata              (),
    .qsfp0_axi_wlast              (),
    .qsfp0_axi_wstrb              (),
    .qsfp0_axi_wvalid             (),
    .qsfp1_tx_p                   (),
    .qsfp1_tx_n                   (),
    .qsfp1_recovered_clk          (),
    .qsfp1_rx_irq                 (),
    .qsfp1_tx_irq                 (),
    .qsfp1_port_info              (),
    .qsfp1_link_up                (),
    .qsfp1_activity               (),
    .qsfp1_axil_awready           (),
    .qsfp1_axil_wready            (),
    .qsfp1_axil_bresp             (),
    .qsfp1_axil_bvalid            (),
    .qsfp1_axil_arready           (),
    .qsfp1_axil_rdata             (),
    .qsfp1_axil_rresp             (),
    .qsfp1_axil_rvalid            (),
    .qsfp1_axi_araddr             (),
    .qsfp1_axi_arburst            (),
    .qsfp1_axi_arcache            (),
    .qsfp1_axi_arlen              (),
    .qsfp1_axi_arlock             (),
    .qsfp1_axi_arprot             (),
    .qsfp1_axi_arqos              (),
    .qsfp1_axi_arsize             (),
    .qsfp1_axi_arvalid            (),
    .qsfp1_axi_awaddr             (),
    .qsfp1_axi_awburst            (),
    .qsfp1_axi_awcache            (),
    .qsfp1_axi_awlen              (),
    .qsfp1_axi_awlock             (),
    .qsfp1_axi_awprot             (),
    .qsfp1_axi_awqos              (),
    .qsfp1_axi_awsize             (),
    .qsfp1_axi_awvalid            (),
    .qsfp1_axi_bready             (),
    .qsfp1_axi_rready             (),
    .qsfp1_axi_wdata              (),
    .qsfp1_axi_wlast              (),
    .qsfp1_axi_wstrb              (),
    .qsfp1_axi_wvalid             (),
    .gpio0_out                    (),
    .gpio0_ddr                    (),
    .gpio1_out                    (),
    .gpio1_ddr                    ()
  );
endmodule