//
// Copyright 2012-2013 Ettus Research LLC
// Copyright 2018 Ettus Research, a National Instruments Company
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef INCLUDED_B200_REGS_HPP
#define INCLUDED_B200_REGS_HPP

#include <stdint.h>

#define TOREG(x) ((x)*4)

#define localparam static constexpr int

localparam SR_CORE_SPI      = 8;
localparam SR_CORE_MISC     = 16;
localparam SR_CORE_COMPAT   = 24;
localparam SR_CORE_GPSDO_ST = 40;
localparam SR_CORE_SYNC     = 48;
localparam RB32_CORE_SPI    = 8;
localparam RB32_CORE_MISC   = 16;
localparam RB32_CORE_STATUS = 20;
localparam RB32_CORE_PLL    = 24;

localparam SR_SPI          = 8;
localparam SR_ATR          = 12;
localparam SR_TEST         = 21;
localparam SR_CODEC_IDLE   = 22;
localparam SR_READBACK     = 32;
localparam SR_TX_CTRL      = 64;
localparam SR_RX_CTRL      = 96;
localparam SR_RX_DSP       = 144;
localparam SR_TX_DSP       = 184;
localparam SR_TIME         = 128;
localparam SR_RX_FMT       = 136;
localparam SR_TX_FMT       = 138;
localparam SR_FP_GPIO      = 200;
localparam SR_USER_SR_BASE = 253;
localparam SR_USER_RB_ADDR = 255;

localparam RB32_TEST           = 0;
localparam RB64_TIME_NOW       = 8;
localparam RB64_TIME_PPS       = 16;
localparam RB64_CODEC_READBACK = 24;
localparam RB32_FP_GPIO        = 32;

// pll constants
static constexpr int AD9361_SLAVENO     = (1 << 0);
static constexpr int ADF4001_SLAVENO    = (1 << 1);
static constexpr double AD9361_SPI_RATE = 1e6;
static constexpr double ADF4001_SPI_RATE =
    10e3; // slow for large time constant on spi lines

/* ATR Control Bits */
/*
 * RF routing (it works the same on side 1/2 for B210):
 *
 *                          │
 *                          │SFDX_TX,
 *                          │SRX_TX
 *                          V
 *                   ┌───────────┐
 * RFIC-TX──────────>│OUT1       │
 *                   │       SFDX├──────────────────>TX/RX
 *                 ┌─┤OUT2       │
 *                 │ └───────────┘
 *                 └─────────────────┐
 *                   ┌───────────┐   │
 *                   │       OUT2│<──┘
 * RFIC-RX<──────────┤SRX        │
 *                   │       OUT1│<───────────────── RX2
 *                   └───────────┘
 *                          ^
 *                          │SFDX_RX,
 *                          │SRX_RX
 *                          │
 *
 * SFDX_TX == !SRX_TX == 1: TX/RX connects to OUT1 of SFDX
 * SFDX_TX == !SRX_TX == 0: TX/RX connects to OUT2 of SFDX
 * SFDX_RX == !SRX_RX == 1: RX connects to OUT1 of SRX
 * SFDX_RX == !SRX_RX == 0: RX connects to OUT2 of SRX
 *
 * For transmit, set SFDX_TX and SRX_TX as following:
 * SFDX_TX == 1, SRX_TX == 0. SFDX_RX maybe 0 or 1 (and SRX_RX the inverse of that).
 *
 * For receiving on the TX/RX antenna without transmitting, set switches as
 * following: SFDX_TX == 0, SRX_TX == 1, SFDX_RX == 1, SRX_RX == 0.
 *
 * For receiving on the RX2 antenna without transmitting, set switches as following:
 * SFDX_RX == 0, SRX_RX == 1. SFDX_TX can be either 0 or 1 (and SRX_TX the
 * inverse of that), depending on preferences.
 *
 * When doing full-duplex, we typically prioritize TX over RX, meaning that
 * SFDX_TX should be 1 in this case (and SRX_TX == 0).
 *
 * The switches are one-hot, meaning only one of SFDX_TX or SRX_TX should
 * be set at a time. Same for SFDX_RX and SRX_RX.
 */
static constexpr uint32_t TX_ENABLE   = (1 << 7);
static constexpr uint32_t SFDX_RX     = (1 << 6);
static constexpr uint32_t SFDX_TX     = (1 << 5);
static constexpr uint32_t SRX_RX      = (1 << 4);
static constexpr uint32_t SRX_TX      = (1 << 3);
static constexpr uint32_t LED_RX      = (1 << 2);
static constexpr uint32_t LED_TXRX_RX = (1 << 1);
static constexpr uint32_t LED_TXRX_TX = (1 << 0);


/* ATR State Definitions. */
///////////////////////// side 1 ///////////////////////////////////
/*!
 * \brief RF switch states for all the ATR states
 *
 * Defines the various switch states for the ATR system, including
 * idle, RX2 antenna reception, TX/RX antenna reception, full duplex operation,
 * and TX-only operation.
 */
struct rf_switch_state_t
{
    //! Switch state when idle (i.e., no active TX or RX streams)
    uint32_t off;
    //! Switch state when receiving on the RX2 antenna, but no Tx is active
    uint32_t rx2;
    //! Switch state when receiving on the TX/RX antenna, but no Tx is active
    uint32_t txrx;
    //! Switch state when both TX and RX are active (full duplex)
    uint32_t fdx;
    //! Switch state when only TX is active
    uint32_t tx;
};

static constexpr rf_switch_state_t ATR_STATES_SIDE1 = {
    // Idle state: Tx switch is set to RX, Rx switch is set to RX2 antenna
    // No matter how the UHD session is configured, this state represents the idle
    // state of the ATR switches (i.e., when no one is streaming).
    (SFDX_RX | SRX_TX),
    // RX2 antenna RX state: Tx switch is set to RX, Rx switch is set to RX2
    (SFDX_RX | SRX_TX | LED_RX),
    // TX/RX antenna RX state: Tx switch is set to RX, Rx switch is set to TX/RX
    (SRX_RX | SRX_TX | LED_TXRX_RX),
    // Full duplex state: Tx switch is set to TX, Rx switch is set to RX2.
    // Note: This state is used when TX and RX are both using the same antenna,
    // and both streams are currently active. In this case, we prioritize Tx over
    // Rx. The Rx switch is switched away from the TX/RX antenna to improve isolation.
    // When we are doing full duplex, but the RX2 antenna is selected for RX, this
    // configuration therefore also makes sense.
    (TX_ENABLE | SFDX_RX | SFDX_TX | LED_TXRX_TX | LED_RX),
    // TX state: Tx switch is set to TX, Rx switch is set to the RX2 antenna.
    (TX_ENABLE | SFDX_RX | SFDX_TX | LED_TXRX_TX)};

///////////////////////// side 2 ///////////////////////////////////
// The switch states are identical to side 1.
static constexpr rf_switch_state_t ATR_STATES_SIDE2 = {(SFDX_RX | SRX_TX),
    (SFDX_RX | SRX_TX | LED_RX),
    (SRX_TX | SRX_RX | LED_TXRX_RX),
    (TX_ENABLE | SFDX_RX | SFDX_TX | LED_TXRX_TX | LED_RX),
    (TX_ENABLE | SFDX_RX | SFDX_TX | LED_TXRX_TX)};

static constexpr rf_switch_state_t ATR_STATES_FAST_TX_SIDE1 = {(SFDX_RX | SFDX_TX),
    (SFDX_RX | SFDX_TX | LED_RX),
    ATR_STATES_SIDE1.txrx,
    ATR_STATES_SIDE1.fdx,
    ATR_STATES_SIDE1.tx};

static constexpr rf_switch_state_t ATR_STATES_FAST_TX_SIDE2 = {(SFDX_RX | SFDX_TX),
    (SFDX_RX | SFDX_TX | LED_RX),
    ATR_STATES_SIDE2.txrx,
    ATR_STATES_SIDE2.fdx,
    ATR_STATES_SIDE2.tx};

// Compile-time checks to make sure exactly one input is selected per switch.
constexpr bool atr_state_has_one_hot_switches(
    uint32_t state, uint32_t sfdx_rx, uint32_t srx_rx, uint32_t sfdx_tx, uint32_t srx_tx)
{
    return ((state & sfdx_rx) != 0) != ((state & srx_rx) != 0)
           && ((state & sfdx_tx) != 0) != ((state & srx_tx) != 0);
}

static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE1.off, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_RX1_OFF must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE1.rx2, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_RX1_RX2 must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE1.txrx, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_RX1_TXRX must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE1.fdx, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_FDX1_TXRX must select exactly one input per switch");
static_assert(
    atr_state_has_one_hot_switches(ATR_STATES_SIDE1.tx, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_TX1_TXRX must select exactly one input per switch");

static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE2.off, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_RX2_OFF must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE2.rx2, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_RX2_RX2 must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE2.txrx, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_RX2_TXRX must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_SIDE2.fdx, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_FDX2_TXRX must select exactly one input per switch");
static_assert(
    atr_state_has_one_hot_switches(ATR_STATES_SIDE2.tx, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "STATE_TX2_TXRX must select exactly one input per switch");

static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_FAST_TX_SIDE1.off, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "FAST_TX_SIDE1.off must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_FAST_TX_SIDE1.rx2, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "FAST_TX_SIDE1.rx2 must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_FAST_TX_SIDE2.off, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "FAST_TX_SIDE2.off must select exactly one input per switch");
static_assert(atr_state_has_one_hot_switches(
                  ATR_STATES_FAST_TX_SIDE2.rx2, SFDX_RX, SRX_RX, SFDX_TX, SRX_TX),
    "FAST_TX_SIDE2.rx2 must select exactly one input per switch");


#endif /* INCLUDED_B200_REGS_HPP */
