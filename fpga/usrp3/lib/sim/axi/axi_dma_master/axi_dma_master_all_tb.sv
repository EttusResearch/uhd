//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Module: axi_dma_master_all_tb
//
// Description:
//
//   Top-level testbench for axi_dma_master. It instantiates several variants
//   of axi_dma_master_tb to test different data widths and stall patterns.
//

module axi_dma_master_all_tb;

  `include "test_exec.svh"

  //-----------------------------------------------------------------------------------------------
  // Test Definitions
  //-----------------------------------------------------------------------------------------------

  typedef struct {
    int DWIDTH;
    int MASTER_STALL_PROB;
    int SLAVE_STALL_PROB;
  } test_config_t;

  localparam int NUM_TESTS = 9;

  localparam test_config_t TEST_CONFIG[NUM_TESTS] = '{
    // Data widths
    '{DWIDTH:  32, MASTER_STALL_PROB: 25, SLAVE_STALL_PROB: 25},
    '{DWIDTH:  64, MASTER_STALL_PROB: 25, SLAVE_STALL_PROB: 25},
    '{DWIDTH: 128, MASTER_STALL_PROB: 25, SLAVE_STALL_PROB: 25},
    '{DWIDTH: 256, MASTER_STALL_PROB: 25, SLAVE_STALL_PROB: 25},
    '{DWIDTH: 512, MASTER_STALL_PROB: 25, SLAVE_STALL_PROB: 25},
    // Stall patterns: none, mostly backpressure, mostly starvation
    '{DWIDTH:  64, MASTER_STALL_PROB:  0, SLAVE_STALL_PROB:  0},
    '{DWIDTH:  64, MASTER_STALL_PROB: 30, SLAVE_STALL_PROB: 70},
    '{DWIDTH:  64, MASTER_STALL_PROB: 70, SLAVE_STALL_PROB: 30},
    // X4xx DRAM configuration
    '{DWIDTH: 512, MASTER_STALL_PROB:  0, SLAVE_STALL_PROB:  0}
  };

  //-----------------------------------------------------------------------------------------------
  // Testbench Instances
  //-----------------------------------------------------------------------------------------------

  for (genvar i = 0; i < NUM_TESTS; i++) begin : gen_test_config
    axi_dma_master_tb #(
      .AWIDTH           (32),
      .DWIDTH           (TEST_CONFIG[i].DWIDTH),
      .MASTER_STALL_PROB(TEST_CONFIG[i].MASTER_STALL_PROB),
      .SLAVE_STALL_PROB (TEST_CONFIG[i].SLAVE_STALL_PROB)
    ) axi_dma_master_tb_i ();
  end : gen_test_config

endmodule : axi_dma_master_all_tb
