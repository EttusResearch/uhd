//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Module: axi_tag_time_ms
//
// Description:
//   Tags individual samples within a multi-sample-per-clock word based on
//   timed control port commands. For each timed write to REG_TAG_ADDR, the module
//   determines which sample in the output word corresponds to the command
//   timestamp and asserts the corresponding bit in m_axis_dout_ttags when the
//   current timestamp reaches the commanded time. Untimed commands are eligible
//   on the next accepted output sample transfer. Timed and untimed commands are
//   held in the command FIFO, which has 2**CMD_FIFO_SIZE entries.
// NOTE:
//   This module has a command processing latency of 4 cycles:
//   1 cycle - add command to FIFO,
//   1 cycle - tag generation,
//   1 cycle - timestamp check,
//   1 cycle - pop command FIFO and AXI-Stream output
//   Therefore, data stream is stalled till a timestamp check is performed to
//   ensure no samples slip through during this processing. However, please
//   allow atleast one cycle between commands to ensure the command tags the
//   correct sample in the output word.
//
// Parameters:
//   SPC           - Samples per clock word. Must be a power of 2
//   SAMP_W        - Width of each sample in bits
//   CMD_FIFO_SIZE - Log2 depth of the timed-command holding FIFOs
//   TICK_RATE_W   - Width of TICKS_PER_SAMPLE in bits
//   CMD_DATA_W    - Width of m_axis_cmd_tdata; Defaults to CTRLPORT_DATA_W
//   MSB_ALIGN     - Left align ctrlport data


`default_nettype none

module axi_tag_time_ms
  import ctrlport_pkg::*;
  import rfnoc_chdr_utils_pkg::*;
#(
  parameter int SPC           = 1,
  parameter int SAMP_W        = 32,
  parameter int CMD_FIFO_SIZE = 5,
  parameter int TICK_RATE_W   = 16,
  parameter int CMD_DATA_W    = CTRLPORT_DATA_W,
  parameter int MSB_ALIGN     = 0
) (
  input wire logic clk,
  input wire logic rst,

  output     logic                         cmd_fifo_full,

  // Input sample stream
  input wire logic [ SPC-1:0][SAMP_W-1:0]  s_axis_din_tdata,
  input wire logic                         s_axis_din_tlast,
  input wire logic                         s_axis_din_tvalid,
  input wire logic                         s_axis_din_thas_time,
  input wire logic [CHDR_TIMESTAMP_W-1:0]  s_axis_din_ttimestamp,
  input wire logic                         s_axis_din_teob,
  input wire logic [CHDR_LENGTH_W-1:0]     s_axis_din_tlength,
  output     logic                         s_axis_din_tready,

  // Output sample stream
  output     logic [ SPC-1:0][SAMP_W-1:0]  m_axis_dout_tdata,
  output     logic [             SPC-1:0]  m_axis_dout_ttags,
  output     logic                         m_axis_dout_tlast,
  output     logic                         m_axis_dout_tvalid,
  output     logic                         m_axis_dout_thas_time,
  output     logic [CHDR_TIMESTAMP_W-1:0]  m_axis_dout_ttimestamp,
  output     logic                         m_axis_dout_teob,
  output     logic [   CHDR_LENGTH_W-1:0]  m_axis_dout_tlength,
  input wire logic                         m_axis_dout_tready,

  // Control port interface to write register value
  input wire logic                          ctrlport_req_wr,
  input wire logic                          ctrlport_req_rd,
  input wire logic [   CTRLPORT_ADDR_W-1:0] ctrlport_req_addr,
  input wire logic [   CTRLPORT_DATA_W-1:0] ctrlport_req_data,
  input wire logic                          ctrlport_req_has_time,
  input wire logic [   CTRLPORT_TIME_W-1:0] ctrlport_req_time,
  output     logic                          ctrlport_resp_ack,
  output     logic [   CTRLPORT_DATA_W-1:0] ctrlport_resp_data,
  output     ctrlport_status_t              ctrlport_resp_status,

  // Stream out register write commands
  output     logic [        CMD_DATA_W-1:0] m_axis_cmd_tdata,
  output     logic                          m_axis_cmd_tvalid,
  // Propagate has_time on tuser
  output     logic                          m_axis_cmd_tuser,
  input wire logic                          m_axis_cmd_tready
);

  import axi_tag_time_ms_pkg::*;

  //------------------------------------------------------------------
  // Localparams
  //------------------------------------------------------------------
  // CMD FIFO = timestamp + data + has_time
  localparam int CMD_FIFO_WIDTH   = CTRLPORT_TIME_W + CMD_DATA_W + 1;
  // Data FIFO = data + timestamp + tlast, thas_time, teob + tlength
  localparam int DATA_FIFO_WIDTH  = SPC*SAMP_W + CHDR_TIMESTAMP_W + 3 + CHDR_LENGTH_W;
  localparam int SPC_LOG2         = $clog2(SPC);

  // Number of ticks per sample used to increment timestamp for each word
  // Current design works for only 1 tick per sample.
  // This makes timestamp increment always a power of 2 (depends only on SPC,
  // also currently only power of 2) and simplifes computing sample tag for
  // command timestamp.
  localparam logic [TICK_RATE_W-1:0] TICKS_PER_SAMPLE = 1;
  // Timestamp increment per cycle
  localparam logic [CHDR_TIMESTAMP_W-1:0] TS_INCR     = TICKS_PER_SAMPLE * SPC;
  // Constant for modulo timestamp increment operation
  localparam logic [CHDR_TIMESTAMP_W-1:0] MOD_TS_INCR = TS_INCR - 1;

  // Track FIFO full status
  typedef enum logic { ST_IDLE, ST_FULL } state_t;
  state_t current_state, next_state;

  //------------------------------------------------------------------
  // Time tracking
  //------------------------------------------------------------------
  logic                        start_of_burst = 1'b1;
  logic [CHDR_TIMESTAMP_W-1:0] current_timestamp;

  // Estimate timestamp of words in packet
  // Only first packet in burst is expected to have a timestamp, if timed.
  always_ff @(posedge clk) begin
    if (rst) begin
      start_of_burst    <= 1'b1;
      current_timestamp <= '0;
    end else if (s_axis_din_tvalid && s_axis_din_tready) begin
      start_of_burst    <= s_axis_din_tlast && s_axis_din_teob;
      if (start_of_burst) begin
        if (s_axis_din_thas_time) current_timestamp <= s_axis_din_ttimestamp;
        else                      current_timestamp <= '0;
      end else begin
        current_timestamp <= current_timestamp + TS_INCR;
      end
    end
  end

  //------------------------------------------------------------------
  // Ctrlport request handling
  //------------------------------------------------------------------
  logic [CMD_DATA_W-1:0]      ctrlport_data_reg;
  logic [CTRLPORT_TIME_W-1:0] ctrlport_time;
  logic                       add_to_fifo, timed_req;
  logic                       send_ack;
  logic                       cmd_fifo_full_n;

  // State machine to handle ctrlport requests and add to FIFO
  always_ff @(posedge clk) begin
    if (rst) begin
      ctrlport_resp_ack    <= 1'b0;
      ctrlport_resp_data   <= '0;
      ctrlport_data_reg    <= '0;
      ctrlport_resp_status <= STS_OKAY;
      current_state        <= ST_IDLE;
    end else begin
      add_to_fifo          <= 1'b0;
      timed_req            <= 1'b0;
      ctrlport_time        <= '0;
      ctrlport_resp_data   <= '0;
      current_state        <= next_state;
      ctrlport_resp_ack    <= send_ack;
      if (ctrlport_req_wr) begin
        if (ctrlport_req_addr == REG_TAG_ADDR) begin
          if (MSB_ALIGN) ctrlport_data_reg <= ctrlport_req_data[CTRLPORT_DATA_W-1 -: CMD_DATA_W];
          else           ctrlport_data_reg <= ctrlport_req_data;
          add_to_fifo          <= 1'b1;
          timed_req            <= ctrlport_req_has_time;
          ctrlport_time        <= ctrlport_req_time;
          ctrlport_resp_status <= STS_OKAY;
        end else begin
          ctrlport_resp_status <= STS_CMDERR;
        end
      end
      // Register is write-only.
      // Returns STS_OKAY for reads to REG_TAG_ADDR but does not return any data.
      if (ctrlport_req_rd) begin
        if (ctrlport_req_addr == REG_TAG_ADDR) begin
          ctrlport_resp_status <= STS_OKAY;
        end else begin
          ctrlport_resp_status <= STS_CMDERR;
        end
      end
    end
  end

  // Send ctrlport_resp_ack when FIFO has space for the next command
  // If FIFO becomes full with current write, hold ack
  // until FIFO has space.
  always_comb begin
    next_state = current_state;
    send_ack   = 1'b0;
    case (current_state)
      ST_IDLE : begin
        if (ctrlport_req_rd ||
            (cmd_fifo_full_n && ctrlport_req_wr)) begin
          send_ack = 1'b1;
        end else if (ctrlport_req_wr) begin
          next_state = ST_FULL;
        end
      end
      ST_FULL : begin
        if (cmd_fifo_full_n) begin
          send_ack   = 1'b1;
          next_state = ST_IDLE;
        end
      end
      default: begin
        next_state = ST_IDLE;
      end
    endcase
  end

  // ------------------------------------------------------------------
  // Add ctrlport commands to a FIFO which is popped when the timestamp
  // reaches the command time or immediately when untimed.
  // ------------------------------------------------------------------

  // FIFO to queue incoming commands
  logic [CMD_DATA_W-1:0]      cmd_data, fifo_data;
  logic [CTRLPORT_TIME_W-1:0] cmd_time, fifo_time;
  logic                       cmd_has_time, fifo_has_time;
  logic                       cmd_valid, cmd_ready;
  logic                       cmd_fifo_tvalid, cmd_fifo_tready;
  logic                       cmd_write_en;

  axi_fifo #(
    .WIDTH (CMD_FIFO_WIDTH),
    .SIZE  (CMD_FIFO_SIZE)
  ) cmd_data_fifo (
    .clk      (clk),
    .reset    (rst),
    .clear    (1'b0),
    .i_tdata  ({timed_req, ctrlport_time, ctrlport_data_reg}),
    .i_tvalid (add_to_fifo),
    .i_tready (cmd_fifo_full_n),
    .o_tdata  ({cmd_has_time, cmd_time, cmd_data}),
    .o_tvalid (cmd_valid),
    .o_tready (cmd_ready),
    .space    (),
    .occupied ()
  );

  // output register after FIFO to simplify timing closure
  axi_fifo #(
    .WIDTH (CMD_FIFO_WIDTH),
    .SIZE  (1)
  ) tag_out_fifo (
    .clk      (clk),
    .reset    (rst),
    .clear    (1'b0),
    .i_tdata  ({cmd_has_time, cmd_time, cmd_data}),
    .i_tvalid (cmd_valid),
    .i_tready (cmd_ready),
    .o_tdata  ({fifo_has_time, fifo_time, fifo_data}),
    .o_tvalid (cmd_fifo_tvalid),
    .o_tready (cmd_fifo_tready),
    .space    (),
    .occupied ()
  );

  //------------------------------------------------------------------
  // Command pop logic
  //------------------------------------------------------------------

  // Pre-register the threshold to lookahead for the command timestamp
  // and the targeted sample within the word.
  logic [CTRLPORT_TIME_W-1:0] fifo_time_threshold;
  logic [SPC-1:0]             sample_alignment;
  logic [SPC-1:0]             sample_tag;

  // Temporarily hold data while command is being processed to ensure
  // initial data samples do not slip through while we lookahead.
  logic hold_data = '1;

  logic data_fifo_tvalid, data_fifo_tready;

  logic data_xfer, fifo_has_cmd;
  assign data_xfer    = data_fifo_tvalid && data_fifo_tready;
  assign fifo_has_cmd = cmd_fifo_tvalid && !cmd_fifo_tready;

  // State machine to pop command FIFO when internal timekeeper reaches command timestamp
  // Untimed commands are popped immediately
  typedef enum logic [2:0] {
    IDLE,
    TAG_GEN,
    LOOKAHEAD,
    ARM_TO_POP,
    POP
  } cmd_queue_state_t;

  cmd_queue_state_t cmd_queue_state;

  always_ff @(posedge clk) begin
    unique case (cmd_queue_state)
      IDLE: begin
        // Defaults for untimed command
        sample_tag          <= '0;
        fifo_time_threshold <= '1;
        if (fifo_has_cmd && fifo_has_time) begin
          // Generate tag if command has a timestamp
          cmd_queue_state <= TAG_GEN;
          hold_data       <= 1'b1;
        end else begin
          // Handle untimed command immediately
          hold_data <= 1'b0;
        end
      end
      TAG_GEN: begin
        // Compute offset to start of word containing the sample corresponding to
        // the command timestamp
        sample_alignment    <= (fifo_time[SPC_LOG2:0] - current_timestamp[SPC_LOG2:0])
                                & MOD_TS_INCR;

        // Persist tag generation until valid data arrives
        // If data has timestamp, this allows to compute sample alignment accurately.
        if (data_fifo_tvalid) begin
          cmd_queue_state <= LOOKAHEAD;
        end
      end
      LOOKAHEAD: begin
        // One-hot encoded tag to indicate sample within the word corresponding to
        // the command timestamp
        sample_tag <= SPC'(1'b1) << sample_alignment;

        // Compute the lookahead offset (by one word) based on the current timestamp and the
        // command timestamp, then arm the queue to pop when the lookahead condition is met.
        fifo_time_threshold <= fifo_time - TS_INCR - sample_alignment;

        // Check if the command can be popped on the next cycle. If not,
        // wait till it can be.
        if ((fifo_time - sample_alignment) <= current_timestamp) begin
          cmd_queue_state <= POP;
        end else begin
          cmd_queue_state     <= ARM_TO_POP;
        end
      end
      ARM_TO_POP: begin
        hold_data <= 1'b0;
        if (data_xfer) begin
          // Regenerate the tag if an independent burst updates the timestamp and thereby
          // changes the sample alignment within a word.
          // "start_of_burst" indicates that the next cycle is a new burst with potentially
          // new timestamp that may affect the sample alignment within the word.
          // Data is held and the FSM transitions back to "TAG_GEN" (& waits for valid data)
          // to recompute the sample alignment within the word.
          if (start_of_burst) begin
            cmd_queue_state <= TAG_GEN;
            hold_data       <= 1'b1;
          end
          // Stop on the target word, then wait for the command and data outputs
          // to transfer together in POP.
          else if (fifo_time_threshold <= current_timestamp) begin
            cmd_queue_state <= POP;
          end
        end
      end
      POP: begin
        hold_data <= 1'b0;
        // Wait for the command to be written before returning to IDLE
        if (cmd_write_en) begin
          cmd_queue_state <= IDLE;
          hold_data       <= 1'b1;
        end
      end
      default: begin
        cmd_queue_state         <= IDLE;
        sample_alignment        <= '0;
        sample_tag              <= '0;
        fifo_time_threshold     <= '1;
        hold_data               <= 1'b0;
      end
    endcase

    if (rst) begin
      cmd_queue_state <= IDLE;
    end
  end

  assign cmd_fifo_full    = !cmd_fifo_full_n;
  assign cmd_fifo_tready  = ((cmd_queue_state == POP) || !fifo_has_time)
                            && m_axis_cmd_tready && data_xfer;
  assign cmd_write_en     = cmd_fifo_tready && cmd_fifo_tvalid;

  assign m_axis_dout_ttags = (cmd_write_en) ? sample_tag : '0;
  assign m_axis_cmd_tdata  = fifo_data;
  assign m_axis_cmd_tvalid = cmd_write_en;
  assign m_axis_cmd_tuser  = fifo_has_time;

  //------------------------------------------------------------------
  // Output AXI-Stream handling
  //------------------------------------------------------------------
  // Delay data by 1 cycle to allow current timestamp to update
  axi_fifo_flop #(
    .WIDTH (DATA_FIFO_WIDTH)
  ) data_fifo (
    .clk      (clk),
    .reset    (rst),
    .clear    (1'b0),
    .i_tdata  ({ s_axis_din_tdata, s_axis_din_tlast, s_axis_din_teob,
              s_axis_din_ttimestamp, s_axis_din_thas_time, s_axis_din_tlength}),
    .i_tvalid (s_axis_din_tvalid),
    .i_tready (s_axis_din_tready),
    .o_tdata  ({ m_axis_dout_tdata, m_axis_dout_tlast, m_axis_dout_teob,
              m_axis_dout_ttimestamp, m_axis_dout_thas_time, m_axis_dout_tlength}),
    .o_tvalid (data_fifo_tvalid),
    .o_tready (data_fifo_tready),
    .space    (),
    .occupied ()
  );
  assign m_axis_dout_tvalid = data_fifo_tvalid && !hold_data;
  assign data_fifo_tready   = m_axis_dout_tready && !hold_data;

endmodule
`default_nettype wire
