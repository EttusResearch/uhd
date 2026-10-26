//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Module: axi_dma_master_tb
//
// Description:
//
//   Testbench for axi_dma_master. Each AXI4 channel and each DMA port is
//   driven by an AxiStreamBfm. A gate on the AW and AR channels keeps READY
//   asserted while the channel is idle and deasserts it for a configurable
//   number of cycles once VALID is asserted. This is legal AXI slave behavior
//   (READY may change freely while VALID is low) and checks that the master
//   holds VALID and the address payload stable until the handshake completes.
//
// Parameters:
//
//   AWIDTH            : Address width of the DUT
//   DWIDTH            : Data width of the DUT
//   MASTER_STALL_PROB : Stall probability (0-100) of the BFMs that drive VALID
//   SLAVE_STALL_PROB  : Stall probability (0-100) of the BFMs that drive READY
//

module axi_dma_master_tb #(
  parameter int AWIDTH            = 32,
  parameter int DWIDTH            = 64,
  parameter int MASTER_STALL_PROB = 25,
  parameter int SLAVE_STALL_PROB  = 25
);

  `include "test_exec.svh"
  `include "../../../axi/axi_defs.v"
  import PkgTestExec::*;
  import PkgAxiStreamBfm::*;

  //-----------------------------------------------------------------------------------------------
  // Local Parameters and Type Definitions
  //-----------------------------------------------------------------------------------------------

  localparam int BYTES_PER_WORD = DWIDTH/8;
  localparam int ADDR_REQ_W     = AWIDTH+8;

  localparam logic [2:0] AXI_SIZE       = $clog2(BYTES_PER_WORD);
  localparam logic [1:0] AXI_BURST_INCR = 2'b01;

  typedef logic [AWIDTH-1:0] addr_t;
  typedef logic [DWIDTH-1:0] data_t;

  typedef struct packed {
    addr_t      addr;
    logic [7:0] len;
  } addr_req_t;

  typedef AxiStreamBfm #(.DATA_WIDTH(ADDR_REQ_W), .TUSER(0), .TKEEP(0)) addr_bfm_t;
  typedef AxiStreamBfm #(.DATA_WIDTH(DWIDTH),     .TUSER(0), .TKEEP(0)) data_bfm_t;
  typedef AxiStreamBfm #(.DATA_WIDTH(2),          .TUSER(0), .TKEEP(0)) resp_bfm_t;

  typedef AxiStreamPacket #(ADDR_REQ_W) addr_pkt_t;
  typedef AxiStreamPacket #(DWIDTH)     data_pkt_t;
  typedef AxiStreamPacket #(2)          resp_pkt_t;

  //-----------------------------------------------------------------------------------------------
  // Clocks and Resets
  //-----------------------------------------------------------------------------------------------

  bit clk;
  bit rst;

  sim_clock_gen #(.PERIOD(4.0), .AUTOSTART(0)) clk_gen (.clk(clk), .rst(rst));

  //-----------------------------------------------------------------------------------------------
  // Bus Functional Models
  //-----------------------------------------------------------------------------------------------

  // AXI4 channels
  AxiStreamIf #(.DATA_WIDTH(ADDR_REQ_W), .TUSER(0), .TKEEP(0)) aw_if (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(DWIDTH),     .TUSER(0), .TKEEP(0)) w_if  (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(2),          .TUSER(0), .TKEEP(0)) b_if  (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(ADDR_REQ_W), .TUSER(0), .TKEEP(0)) ar_if (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(DWIDTH),     .TUSER(0), .TKEEP(0)) r_if  (clk, rst);

  // DMA ports
  AxiStreamIf #(.DATA_WIDTH(ADDR_REQ_W), .TUSER(0), .TKEEP(0)) wr_ctrl_if (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(DWIDTH),     .TUSER(0), .TKEEP(0)) wr_data_if (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(ADDR_REQ_W), .TUSER(0), .TKEEP(0)) rd_ctrl_if (clk, rst);
  AxiStreamIf #(.DATA_WIDTH(DWIDTH),     .TUSER(0), .TKEEP(0)) rd_data_if (clk, rst);

  addr_bfm_t wr_addr_bfm  = new(wr_ctrl_if, aw_if);
  addr_bfm_t rd_addr_bfm  = new(rd_ctrl_if, ar_if);
  data_bfm_t dma_data_bfm = new(wr_data_if, rd_data_if);
  data_bfm_t mem_data_bfm = new(r_if, w_if);
  resp_bfm_t b_bfm        = new(b_if, null);

  //-----------------------------------------------------------------------------------------------
  // DUT
  //-----------------------------------------------------------------------------------------------

  addr_t      m_axi_awaddr;
  logic [7:0] m_axi_awlen;
  logic [2:0] m_axi_awsize;
  logic [1:0] m_axi_awburst;
  logic       m_axi_awvalid;
  logic       m_axi_awready;
  addr_t      m_axi_araddr;
  logic [7:0] m_axi_arlen;
  logic [2:0] m_axi_arsize;
  logic [1:0] m_axi_arburst;
  logic       m_axi_arvalid;
  logic       m_axi_arready;

  logic [BYTES_PER_WORD-1:0] m_axi_wstrb;

  addr_req_t write_req;
  addr_req_t read_req;

  assign write_req = wr_ctrl_if.tdata;
  assign read_req  = rd_ctrl_if.tdata;

  // read_data is a pass-through of R, so RLAST frames the bursts
  assign rd_data_if.tlast = r_if.tlast;

  axi_dma_master #(
    .AWIDTH(AWIDTH),
    .DWIDTH(DWIDTH)
  ) dut (
    .aclk            (clk),
    .areset          (rst),
    .m_axi_awid      (),
    .m_axi_awaddr    (m_axi_awaddr),
    .m_axi_awlen     (m_axi_awlen),
    .m_axi_awsize    (m_axi_awsize),
    .m_axi_awburst   (m_axi_awburst),
    .m_axi_awlock    (),
    .m_axi_awcache   (),
    .m_axi_awprot    (),
    .m_axi_awqos     (),
    .m_axi_awregion  (),
    .m_axi_awuser    (),
    .m_axi_awvalid   (m_axi_awvalid),
    .m_axi_awready   (m_axi_awready),
    .m_axi_wdata     (w_if.tdata),
    .m_axi_wstrb     (m_axi_wstrb),
    .m_axi_wlast     (w_if.tlast),
    .m_axi_wuser     (),
    .m_axi_wvalid    (w_if.tvalid),
    .m_axi_wready    (w_if.tready),
    .m_axi_bid       (1'b0),
    .m_axi_bresp     (b_if.tdata),
    .m_axi_buser     (1'b0),
    .m_axi_bvalid    (b_if.tvalid),
    .m_axi_bready    (b_if.tready),
    .m_axi_arid      (),
    .m_axi_araddr    (m_axi_araddr),
    .m_axi_arlen     (m_axi_arlen),
    .m_axi_arsize    (m_axi_arsize),
    .m_axi_arburst   (m_axi_arburst),
    .m_axi_arlock    (),
    .m_axi_arcache   (),
    .m_axi_arprot    (),
    .m_axi_arqos     (),
    .m_axi_arregion  (),
    .m_axi_aruser    (),
    .m_axi_arvalid   (m_axi_arvalid),
    .m_axi_arready   (m_axi_arready),
    .m_axi_rid       (1'b0),
    .m_axi_rdata     (r_if.tdata),
    .m_axi_rresp     (`AXI4_RESP_OKAY),
    .m_axi_rlast     (r_if.tlast),
    .m_axi_ruser     (1'b0),
    .m_axi_rvalid    (r_if.tvalid),
    .m_axi_rready    (r_if.tready),
    .write_addr      (write_req.addr),
    .write_count     (write_req.len),
    .write_ctrl_valid(wr_ctrl_if.tvalid),
    .write_ctrl_ready(wr_ctrl_if.tready),
    .write_data      (wr_data_if.tdata),
    .write_data_valid(wr_data_if.tvalid),
    .write_data_ready(wr_data_if.tready),
    .read_addr       (read_req.addr),
    .read_count      (read_req.len),
    .read_ctrl_valid (rd_ctrl_if.tvalid),
    .read_ctrl_ready (rd_ctrl_if.tready),
    .read_data       (rd_data_if.tdata),
    .read_data_valid (rd_data_if.tvalid),
    .read_data_ready (rd_data_if.tready),
    .debug           ()
  );

  //-----------------------------------------------------------------------------------------------
  // Address READY Gate
  //-----------------------------------------------------------------------------------------------

  // Number of cycles to hold AWREADY/ARREADY low after VALID is first seen
  int addr_stall = 0;

  int   aw_wait, ar_wait;
  logic aw_stall, ar_stall;

  assign aw_stall = m_axi_awvalid && (aw_wait < addr_stall);
  assign ar_stall = m_axi_arvalid && (ar_wait < addr_stall);

  // The BFM only sees VALID after the stall, so both sides agree on the handshake
  assign aw_if.tdata   = {m_axi_awaddr, m_axi_awlen};
  assign aw_if.tlast   = 1'b1;
  assign aw_if.tvalid  = m_axi_awvalid && !aw_stall;
  assign m_axi_awready = !m_axi_awvalid || (aw_if.tready && !aw_stall);

  assign ar_if.tdata   = {m_axi_araddr, m_axi_arlen};
  assign ar_if.tlast   = 1'b1;
  assign ar_if.tvalid  = m_axi_arvalid && !ar_stall;
  assign m_axi_arready = !m_axi_arvalid || (ar_if.tready && !ar_stall);

  always @(posedge clk) begin : addr_wait_counters
    if (rst) begin
      aw_wait <= 0;
      ar_wait <= 0;
    end else begin
      aw_wait <= (m_axi_awvalid && !m_axi_awready) ? aw_wait + 1 : 0;
      ar_wait <= (m_axi_arvalid && !m_axi_arready) ? ar_wait + 1 : 0;
    end
  end : addr_wait_counters

  //-----------------------------------------------------------------------------------------------
  // Bus Monitor
  //-----------------------------------------------------------------------------------------------

  addr_req_t aw_log[$];
  addr_req_t ar_log[$];
  int        b_count;

  always @(posedge clk) begin : bus_monitor
    if (!rst) begin
      if (m_axi_awvalid && m_axi_awready) begin
        aw_log.push_back('{addr: m_axi_awaddr, len: m_axi_awlen});
        `ASSERT_ERROR(m_axi_awsize == AXI_SIZE && m_axi_awburst == AXI_BURST_INCR,
          "AWSIZE/AWBURST must select full-width INCR bursts");
      end
      if (w_if.tvalid && w_if.tready) begin
        `ASSERT_ERROR(&m_axi_wstrb, "WSTRB must enable all bytes");
      end
      if (m_axi_arvalid && m_axi_arready) begin
        ar_log.push_back('{addr: m_axi_araddr, len: m_axi_arlen});
        `ASSERT_ERROR(m_axi_arsize == AXI_SIZE && m_axi_arburst == AXI_BURST_INCR,
          "ARSIZE/ARBURST must select full-width INCR bursts");
      end
      if (b_if.tvalid && b_if.tready) b_count++;
    end
  end : bus_monitor

  //-----------------------------------------------------------------------------------------------
  // Simulated Memory
  //-----------------------------------------------------------------------------------------------

  data_t mem[addr_t];

  task automatic write_responder();
    addr_pkt_t aw_pkt;
    data_pkt_t w_pkt;
    resp_pkt_t b_pkt;
    addr_req_t req;

    forever begin
      wr_addr_bfm.get(aw_pkt);
      req = aw_pkt.data[0];
      mem_data_bfm.get(w_pkt);
      `ASSERT_ERROR(w_pkt.data.size() == req.len+1,
        $sformatf("W burst has %0d beats, expected %0d", w_pkt.data.size(), req.len+1));
      foreach (w_pkt.data[i]) begin
        mem[addr_t'(req.addr + i*BYTES_PER_WORD)] = w_pkt.data[i];
      end
      b_pkt = new();
      b_pkt.data.push_back(`AXI4_RESP_OKAY);
      b_bfm.put(b_pkt);
    end
  endtask : write_responder

  task automatic read_responder();
    addr_pkt_t ar_pkt;
    data_pkt_t r_pkt;
    addr_req_t req;

    forever begin
      rd_addr_bfm.get(ar_pkt);
      req   = ar_pkt.data[0];
      r_pkt = new();
      for (int i = 0; i <= req.len; i++) begin
        r_pkt.data.push_back(mem[addr_t'(req.addr + i*BYTES_PER_WORD)]);
      end
      mem_data_bfm.put(r_pkt);
    end
  endtask : read_responder

  //-----------------------------------------------------------------------------------------------
  // Protocol Checker
  //-----------------------------------------------------------------------------------------------

  // Once VALID is asserted, it and the payload must hold until READY is seen
  logic      aw_stalled, ar_stalled;
  addr_req_t aw_held, ar_held;

  always @(posedge clk) begin : protocol_checker
    if (rst) begin
      aw_stalled <= 1'b0;
      ar_stalled <= 1'b0;
    end else begin
      if (aw_stalled) begin
        `ASSERT_ERROR(m_axi_awvalid, "AWVALID deasserted before AWREADY handshake");
        `ASSERT_ERROR(m_axi_awaddr == aw_held.addr && m_axi_awlen == aw_held.len,
          "AW payload changed while waiting for AWREADY");
      end
      if (ar_stalled) begin
        `ASSERT_ERROR(m_axi_arvalid, "ARVALID deasserted before ARREADY handshake");
        `ASSERT_ERROR(m_axi_araddr == ar_held.addr && m_axi_arlen == ar_held.len,
          "AR payload changed while waiting for ARREADY");
      end
      aw_stalled <= m_axi_awvalid && !m_axi_awready;
      ar_stalled <= m_axi_arvalid && !m_axi_arready;
      aw_held    <= '{addr: m_axi_awaddr, len: m_axi_awlen};
      ar_held    <= '{addr: m_axi_araddr, len: m_axi_arlen};
    end
  end : protocol_checker

  //-----------------------------------------------------------------------------------------------
  // Test Utilities
  //-----------------------------------------------------------------------------------------------

  function automatic data_t rand_word();
    data_t word;
    for (int i = 0; i < DWIDTH; i += 32) word[i +: 32] = $urandom();
    return word;
  endfunction : rand_word

  function automatic addr_pkt_t addr_req_pkt(addr_t addr, int num_words);
    addr_pkt_t pkt = new();
    pkt.data.push_back({addr, 8'(num_words-1)});
    return pkt;
  endfunction : addr_req_pkt

  // The DUT accepts a new request only once the previous one has fully completed
  task automatic write_burst(addr_t addr, data_t words[$]);
    data_pkt_t data_pkt = new();
    int        aw_start = aw_log.size();
    int        b_start  = b_count;

    data_pkt.data = words;
    wr_addr_bfm.put(addr_req_pkt(addr, words.size()));
    dma_data_bfm.put(data_pkt);

    while (b_count == b_start) @(posedge clk);
    while (!wr_ctrl_if.tready) @(posedge clk);

    `ASSERT_ERROR(aw_log.size() == aw_start + 1, "Expected exactly one AW handshake per burst");
    `ASSERT_ERROR(aw_log[aw_start].addr == addr, "Incorrect AWADDR");
    `ASSERT_ERROR(aw_log[aw_start].len == words.size()-1, "Incorrect AWLEN");
    foreach (words[i]) begin
      addr_t word_addr = addr + i*BYTES_PER_WORD;
      `ASSERT_ERROR(mem.exists(word_addr) && mem[word_addr] == words[i],
        $sformatf("Incorrect data written to address 0x%X", word_addr));
    end
  endtask : write_burst

  task automatic read_burst(addr_t addr, data_t words[$]);
    data_pkt_t data_pkt;
    int        ar_start = ar_log.size();

    rd_addr_bfm.put(addr_req_pkt(addr, words.size()));
    dma_data_bfm.get(data_pkt);

    while (!rd_ctrl_if.tready) @(posedge clk);

    `ASSERT_ERROR(ar_log.size() == ar_start + 1, "Expected exactly one AR handshake per burst");
    `ASSERT_ERROR(ar_log[ar_start].addr == addr, "Incorrect ARADDR");
    `ASSERT_ERROR(ar_log[ar_start].len == words.size()-1, "Incorrect ARLEN");
    `ASSERT_ERROR(data_pkt.data.size() == words.size(),
      $sformatf("Read %0d words, expected %0d", data_pkt.data.size(), words.size()));
    foreach (words[i]) begin
      `ASSERT_ERROR(data_pkt.data[i] == words[i],
        $sformatf("Incorrect read data at word %0d", i));
    end
  endtask : read_burst

  //-----------------------------------------------------------------------------------------------
  // Testcases
  //-----------------------------------------------------------------------------------------------

  task automatic test_reset();
    test.start_test("Wait for reset", 10us);
    clk_gen.reset();
    wait (!rst);
    repeat (10) @(posedge clk);
    test.end_test();
  endtask : test_reset

  task automatic test_bursts(int stall);
    int    lengths[] = '{1, 2, 3, 16, 256};
    addr_t addr      = 'h1000;
    data_t words[$];

    test.start_test($sformatf("Bursts with address READY low for %0d cycles after VALID", stall),
      200us);
    addr_stall = stall;
    foreach (lengths[i]) begin
      words = {};
      repeat (lengths[i]) words.push_back(rand_word());
      write_burst(addr, words);
      read_burst(addr, words);
      addr += lengths[i]*BYTES_PER_WORD;
    end
    test.end_test();
  endtask : test_bursts

  //-----------------------------------------------------------------------------------------------
  // Main Testbench Process
  //-----------------------------------------------------------------------------------------------

  initial begin : tb_main
    test.start_tb($sformatf({"axi_dma_master_tb: AWIDTH=%0d, DWIDTH=%0d, ",
      "MASTER_STALL_PROB=%0d, SLAVE_STALL_PROB=%0d"},
      AWIDTH, DWIDTH, MASTER_STALL_PROB, SLAVE_STALL_PROB));

    // Start the clock after start_tb() so other instances don't toggle while waiting
    clk_gen.start();

    // Keep address READY high while idle; the gate controls when it drops
    wr_addr_bfm.slave_tready_init = 1'b1;
    rd_addr_bfm.slave_tready_init = 1'b1;
    wr_addr_bfm.set_slave_stall_prob(0);
    rd_addr_bfm.set_slave_stall_prob(0);

    wr_addr_bfm.set_master_stall_prob(MASTER_STALL_PROB);
    rd_addr_bfm.set_master_stall_prob(MASTER_STALL_PROB);
    dma_data_bfm.set_master_stall_prob(MASTER_STALL_PROB);
    mem_data_bfm.set_master_stall_prob(MASTER_STALL_PROB);
    b_bfm.set_master_stall_prob(MASTER_STALL_PROB);
    dma_data_bfm.set_slave_stall_prob(SLAVE_STALL_PROB);
    mem_data_bfm.set_slave_stall_prob(SLAVE_STALL_PROB);

    wr_addr_bfm.run();
    rd_addr_bfm.run();
    dma_data_bfm.run();
    mem_data_bfm.run();
    b_bfm.run();

    fork
      write_responder();
      read_responder();
    join_none

    test_reset();
    test_bursts(0);
    test_bursts(1);
    test_bursts(4);

    test.end_tb(0);
    clk_gen.kill();
  end : tb_main

endmodule : axi_dma_master_tb
