//
// Copyright 2025 Ettus Research, A National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "b300_clock_ctrl.hpp"
#include "b300_regs.hpp"
#include <uhd/exception.hpp>
#include <uhd/utils/log.hpp>
#include <uhd/utils/math.hpp>
#include <uhdlib/usrp/common/lmk04832.hpp>
#include <thread>

namespace uhd { namespace usrp { namespace b300 {

class b300_clock_ctrl_impl : public b300_clock_ctrl
{
public:
    b300_clock_ctrl_impl(bar0_regmap_t::sptr bar0_regmap,
        uhd::spi_iface::sptr spi,
        double ext_clock_rate,
        uint16_t board_rev)
        : _bar0_regmap(bar0_regmap)
        , _master_clock_rate(0.0)
        , _ext_clk_rate(ext_clock_rate)
        , _output_divider(20)
        , _pll1_n_div(3072)
        , _pll2_n_div(10)
        , _pll2_n_cal_div(10)
        , _pll2_prescaler(2)
        , _clkin0_r_div(1000)
        , _clkin1_r_div(250)
        , _clkin2_r_div(500)
        , _sysref_div(640)
        , _distributed_clocks(false)
        , _10M_ext_ref(false)
        , _board_rev(board_rev)
    {
        // Validate that the external clock rate is one of the allowable options
        bool valid_rate = false;
        for (const auto& valid_freq : EXTERNAL_FREQ_OPTIONS) {
            if (uhd::math::frequencies_are_equal(ext_clock_rate, valid_freq)) {
                valid_rate = true;
                break;
            }
        }
        if (!valid_rate) {
            throw uhd::value_error(
                "Invalid external clock rate: " + std::to_string(ext_clock_rate)
                + " Hz. Valid rates are: 10 MHz, 122.88 MHz, 125 MHz");
        }

        if (_board_rev == 1) {
            // Setup the DAC for tuning the internal reference clock.
            // Power up DAC Internal Reference Clock.
            spi->write_spi(BAR0_DAC_TCXO_SEN, spi_config_t::EDGE_FALL, 0x380001, 24);
            // Power Down VOUTB.
            spi->write_spi(BAR0_DAC_TCXO_SEN, spi_config_t::EDGE_FALL, 0x200022, 24);
            // Disable LDAC pin control.
            spi->write_spi(BAR0_DAC_TCXO_SEN, spi_config_t::EDGE_FALL, 0x300001, 24);
            // Write and Update DAC A to 0xA90 to set DAC output voltage to 1.65 to tune
            // TCXO to 40MHz.
            spi->write_spi(BAR0_DAC_TCXO_SEN, spi_config_t::EDGE_FALL, 0x18A900, 24);
            _clkin_sel = CLKin0;
        } else {
            _clkin_sel = CLKin2;
        }

        // Create LMK04832 interface
        _lmk04832 = lmk04832_iface::make(
            [spi](uint16_t addr, uint8_t value) {
                // Create a 24-bit value: R/W=0 (Write), next 15 bits=addr, 8 LSB=value
                uint32_t val_to_write = (0u << 23) | ((addr & 0x7FFF) << 8) | value;
                spi->write_spi(
                    BAR0_LMK04832_SEN, spi_config_t::EDGE_RISE, val_to_write, 24);
            },
            [spi](uint16_t addr) -> uint8_t {
                // Create a 24-bit value: R/W=1 (Read), next 15 bits=addr
                uint32_t val_to_write = (1u << 23) | ((addr & 0x7FFF) << 8);
                return static_cast<uint8_t>(spi->read_spi(
                    BAR0_LMK04832_SEN, spi_config_t::EDGE_RISE, val_to_write, 24));
            },
            "B310");

        _lmk05318 = lmk05318_iface::make(
            [spi](uint16_t addr, uint8_t value) {
                // Create a 24-bit value: R/W=0 (Write), next 15 bits=addr, 8 LSB=value
                uint32_t val_to_write = (0u << 23) | ((addr & 0x7FFF) << 8) | value;
                spi->write_spi(
                    BAR0_LMK05318_SEN, spi_config_t::EDGE_RISE, val_to_write, 24);
            },
            [spi](uint16_t addr) {
                // Create a 24-bit value: R/W=1 (Read), next 15 bits=addr
                uint32_t val_to_write = (1u << 23) | ((addr & 0x7FFF) << 8);
                return static_cast<uint8_t>(spi->read_spi(
                    BAR0_LMK05318_SEN, spi_config_t::EDGE_RISE, val_to_write, 24));
            });
    }

    void init() override
    {
        // Enable the 12MHz Oscillator
        _bar0_regmap->clock_ctrl_reg.write(bar0_regmap_t::clk_ctrl_reg_t::TCXO_EN, 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        // Power up the LMK05318
        _bar0_regmap->clock_ctrl_reg.write(
            bar0_regmap_t::clk_ctrl_reg_t::LMK05318_PD_N, 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        reset_lmk04832(false, true);
        reset_lmk04832(true);
        reset_lmk04832(false);
        _lmk05318->soft_reset(true);
        _lmk05318->soft_reset(false);
        if (!_lmk04832->verify_chip_id()) {
            throw uhd::runtime_error("unable to locate LMK04832!");
        }
        if (!_lmk05318->verify_chip_id()) {
            throw uhd::runtime_error("unable to locate LMK05318!");
        }
        if (_board_rev != 1) {
            config_lmk05318();
        }
    }

    void reset_lmk04832(bool value, bool hard = false) override
    {
        if (hard) {
            _bar0_regmap->clock_ctrl_reg.write(
                bar0_regmap_t::clk_ctrl_reg_t::LMK04832_RST, value);
        } else {
            _lmk04832->soft_reset(value);
        }

        if (!value) {
            // Enable 4-wire spi readback after a reset. 4-wire SPI is disabled by default
            // after a reset of the LMK, but is required to perform SPI reads on the b300.
            _lmk04832->enable_4wire_spi();
        }
    }

    void set_vcxo(vcxo_sel_t vcxo_sel) override
    {
        if (vcxo_sel == VCXO_122p88MHz) {
            _bar0_regmap->clock_ctrl_reg.write(bar0_regmap_t::clk_ctrl_reg_t::LMK_SRC_SEL,
                bar0_regmap_t::clk_ctrl_reg_t::SRC_122M);
        } else if (vcxo_sel == VCXO_125MHz) {
            _bar0_regmap->clock_ctrl_reg.write(bar0_regmap_t::clk_ctrl_reg_t::LMK_SRC_SEL,
                bar0_regmap_t::clk_ctrl_reg_t::SRC_125M);
        } else {
            throw uhd::runtime_error("Invalid VCXO selection!");
        }
    }

    void config_lmk04832(double master_clock_rate) override
    {
        if (uhd::math::frequencies_are_equal(master_clock_rate, 122.88e6)) {
            _vcxo_freq    = VCXO_122p88MHz;
            _pll1_n_div   = _10M_ext_ref ? 96 : 3072;
            _clkin0_r_div = 1000;
            _clkin1_r_div = 250;
        } else if (uhd::math::frequencies_are_equal(master_clock_rate, 125e6)) {
            _vcxo_freq    = VCXO_125MHz;
            _pll1_n_div   = _10M_ext_ref ? 100 : 3125;
            _clkin0_r_div = _10M_ext_ref ? 1024 : 1000;
            _clkin1_r_div = _10M_ext_ref ? 256 : 250;
        } else {
            throw uhd::runtime_error("Invalid master clock rate requested: "
                                     + std::to_string(master_clock_rate)
                                     + " valid rates are 122.88 MHz or 125 MHz");
        }
        _master_clock_rate = master_clock_rate;

        set_vcxo(_vcxo_freq);

        // Clear hard reset and trigger soft reset.
        reset_lmk04832(false, true);
        reset_lmk04832(true, false);
        reset_lmk04832(false, false);

        uint32_t prescaler =
            _lmk04832->pll2_pre_to_reg(static_cast<uint8_t>(_pll2_prescaler));

        // Calculate delays
        int clk_ddly = _get_clk_digital_delay(10, _output_divider);
        // CLKout8 needs a different digital delay, but only for non-distributed mode.
        int clkout8_ddly = _get_clk_digital_delay(9, _output_divider);
        // Sysref delay is derived from the formula in the LMK04832 datasheet
        // chapter 8.3.5. Take the constant SYSREF SCLK digital delay from each clock
        // pair. 8 used as the miniumum value for SYSREF clock digital delay (see LMK Data
        // Sheet Section 8.6.2.2.7).
        // 20 is chosen to allow the global + local sysref delay (both min 8) to sum up to
        // this value (including small adjustments based on the clock divider).
        int sysref_delay = _get_clk_digital_delay(26) - 1 - 8;

        // Program output dividers to 4 first (see datasheet, Table 18)
        _lmk04832->pokes8({
            {uint16_t{0x0100}, uint8_t{0x04}},
            {uint16_t{0x0108}, uint8_t{0x04}},
            {uint16_t{0x0130}, uint8_t{0x04}},
        });

        if (_distributed_clocks) {
            _program_distributed_clkout(clk_ddly);
        } else {
            _program_non_distributed_clkout(clk_ddly, clkout8_ddly);
        }
        _prog_plls_enabled(sysref_delay, prescaler);
    }

    void set_lmk04832_clock_in(clkin_sel_t clkin_sel) override
    {
        if (_board_rev == 1) {
            if (clkin_sel != CLKin0 && clkin_sel != CLKin1) {
                throw uhd::value_error(
                    "Invalid CLKin selection: " + std::to_string(clkin_sel)
                    + ". Valid options are: CLKin0 (0) or CLKin1 (1).");
            }
        } else {
            if (clkin_sel != CLKin2 && clkin_sel != CLKin1) {
                throw uhd::value_error(
                    "Invalid CLKin selection: " + std::to_string(clkin_sel)
                    + ". Valid options are: CLKin2 (2) or CLKin1 (1).");
            }
        }

        // If the external clock being use is 122.88MHz or 125MHz on CLKin1, we need to
        // distribute the clocks.
        _clkin_sel = clkin_sel;
        if (_clkin_sel == CLKin1
            && (uhd::math::frequencies_are_equal(_ext_clk_rate, 122.88e6)
                or uhd::math::frequencies_are_equal(_ext_clk_rate, 125e6))) {
            _10M_ext_ref        = false;
            _distributed_clocks = true;
            _output_divider     = 1;
            _sysref_div         = 32;
            if (_board_rev == 1) {
                _bar0_regmap->lmk_sync_ctrl_reg.write(
                    bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_CLKIN0_SYNC_SEL,
                    bar0_regmap_t::lmk_sync_ctrl_reg_t::SYNC_PIN_SYNC);
            } else {
                _bar0_regmap->lmk_sync_ctrl_reg.write(
                    bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_CLKIN0_SYNC_SEL,
                    bar0_regmap_t::lmk_sync_ctrl_reg_t::SYNC_PIN_CLKIN0);
            }
        } else {
            _10M_ext_ref        = (_clkin_sel == CLKin1);
            _distributed_clocks = false;
            _output_divider     = 20;
            _sysref_div         = 640;
            _bar0_regmap->lmk_sync_ctrl_reg.write(
                bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_CLKIN0_SYNC_SEL,
                bar0_regmap_t::lmk_sync_ctrl_reg_t::SYNC_PIN_SYNC);
        }
        config_lmk04832(_master_clock_rate);
    }

    void config_lmk05318() override
    {
        _lmk05318->pokes8({{uint16_t{0x000}, uint8_t{0x10}},
            {uint16_t{0x001}, uint8_t{0x0B}},
            {uint16_t{0x002}, uint8_t{0x35}},
            {uint16_t{0x003}, uint8_t{0x00}},
            {uint16_t{0x004}, uint8_t{0x00}},
            {uint16_t{0x005}, uint8_t{0x00}},
            {uint16_t{0x006}, uint8_t{0x00}},
            {uint16_t{0x007}, uint8_t{0x00}},
            {uint16_t{0x008}, uint8_t{0x02}},
            {uint16_t{0x00A}, uint8_t{0xC8}},
            {uint16_t{0x00B}, uint8_t{0x00}},
            {uint16_t{0x00C}, uint8_t{0x3B}},
            {uint16_t{0x00D}, uint8_t{0x08}},
            {uint16_t{0x00E}, uint8_t{0x80}},
            {uint16_t{0x00F}, uint8_t{0x00}},
            {uint16_t{0x010}, uint8_t{0x20}},
            {uint16_t{0x011}, uint8_t{0x1D}},
            {uint16_t{0x012}, uint8_t{0xFF}},
            {uint16_t{0x013}, uint8_t{0x00}},
            {uint16_t{0x014}, uint8_t{0x00}},
            {uint16_t{0x015}, uint8_t{0x01}},
            {uint16_t{0x016}, uint8_t{0x00}},
            {uint16_t{0x017}, uint8_t{0x55}},
            {uint16_t{0x018}, uint8_t{0x55}},
            {uint16_t{0x019}, uint8_t{0x00}},
            {uint16_t{0x01A}, uint8_t{0x00}},
            {uint16_t{0x01B}, uint8_t{0x00}},
            {uint16_t{0x01C}, uint8_t{0x01}},
            {uint16_t{0x01D}, uint8_t{0x13}},
            {uint16_t{0x01E}, uint8_t{0x40}},
            {uint16_t{0x020}, uint8_t{0x44}},
            {uint16_t{0x023}, uint8_t{0x00}},
            {uint16_t{0x024}, uint8_t{0x03}},
            {uint16_t{0x025}, uint8_t{0x00}},
            {uint16_t{0x026}, uint8_t{0x00}},
            {uint16_t{0x027}, uint8_t{0x02}},
            {uint16_t{0x028}, uint8_t{0x0F}},
            {uint16_t{0x029}, uint8_t{0x00}},
            {uint16_t{0x02A}, uint8_t{0x01}},
            {uint16_t{0x02B}, uint8_t{0xC2}},
            {uint16_t{0x02C}, uint8_t{0x00}},
            {uint16_t{0x02D}, uint8_t{0x0C}},
            {uint16_t{0x02E}, uint8_t{0xC8}},
            {uint16_t{0x02F}, uint8_t{0x07}},
            {uint16_t{0x030}, uint8_t{0x40}},
            {uint16_t{0x031}, uint8_t{0x4E}},
            {uint16_t{0x032}, uint8_t{0x00}},
            {uint16_t{0x033}, uint8_t{0x80}},
            {uint16_t{0x034}, uint8_t{0x00}},
            {uint16_t{0x035}, uint8_t{0x2F}},
            {uint16_t{0x036}, uint8_t{0x80}},
            {uint16_t{0x037}, uint8_t{0x00}},
            {uint16_t{0x038}, uint8_t{0x2F}},
            {uint16_t{0x039}, uint8_t{0x00}},
            {uint16_t{0x03A}, uint8_t{0x7C}},
            {uint16_t{0x03B}, uint8_t{0x3B}},
            {uint16_t{0x03C}, uint8_t{0x7C}},
            {uint16_t{0x03D}, uint8_t{0x3B}},
            {uint16_t{0x03E}, uint8_t{0x7C}},
            {uint16_t{0x03F}, uint8_t{0x3B}},
            {uint16_t{0x040}, uint8_t{0x95}},
            {uint16_t{0x041}, uint8_t{0x02}},
            {uint16_t{0x042}, uint8_t{0xF8}},
            {uint16_t{0x043}, uint8_t{0xFF}},
            {uint16_t{0x044}, uint8_t{0x01}},
            {uint16_t{0x045}, uint8_t{0x00}},
            {uint16_t{0x046}, uint8_t{0x00}},
            {uint16_t{0x047}, uint8_t{0x00}},
            {uint16_t{0x048}, uint8_t{0x26}},
            {uint16_t{0x049}, uint8_t{0x00}},
            {uint16_t{0x04A}, uint8_t{0x00}},
            {uint16_t{0x04B}, uint8_t{0x03}},
            {uint16_t{0x04C}, uint8_t{0x00}},
            {uint16_t{0x04D}, uint8_t{0x0F}},
            {uint16_t{0x04E}, uint8_t{0x00}},
            {uint16_t{0x04F}, uint8_t{0x11}},
            {uint16_t{0x050}, uint8_t{0x80}},
            {uint16_t{0x051}, uint8_t{0x0A}},
            {uint16_t{0x052}, uint8_t{0x00}},
            {uint16_t{0x053}, uint8_t{0x03}},
            {uint16_t{0x054}, uint8_t{0x84}},
            {uint16_t{0x055}, uint8_t{0x00}},
            {uint16_t{0x056}, uint8_t{0x00}},
            {uint16_t{0x057}, uint8_t{0x1E}},
            {uint16_t{0x058}, uint8_t{0x84}},
            {uint16_t{0x059}, uint8_t{0x80}},
            {uint16_t{0x05A}, uint8_t{0x00}},
            {uint16_t{0x05B}, uint8_t{0x14}},
            {uint16_t{0x05C}, uint8_t{0x00}},
            {uint16_t{0x05D}, uint8_t{0x03}},
            {uint16_t{0x05E}, uint8_t{0x84}},
            {uint16_t{0x05F}, uint8_t{0x00}},
            {uint16_t{0x060}, uint8_t{0x00}},
            {uint16_t{0x061}, uint8_t{0x1E}},
            {uint16_t{0x062}, uint8_t{0x84}},
            {uint16_t{0x063}, uint8_t{0x80}},
            {uint16_t{0x064}, uint8_t{0x29}},
            {uint16_t{0x065}, uint8_t{0x03}},
            {uint16_t{0x066}, uint8_t{0x22}},
            {uint16_t{0x067}, uint8_t{0x0F}},
            {uint16_t{0x068}, uint8_t{0x18}},
            {uint16_t{0x069}, uint8_t{0x09}},
            {uint16_t{0x06A}, uint8_t{0x00}},
            {uint16_t{0x06B}, uint8_t{0x64}},
            {uint16_t{0x06C}, uint8_t{0x00}},
            {uint16_t{0x06D}, uint8_t{0xD0}},
            {uint16_t{0x06E}, uint8_t{0x55}},
            {uint16_t{0x06F}, uint8_t{0x55}},
            {uint16_t{0x070}, uint8_t{0x55}},
            {uint16_t{0x071}, uint8_t{0x55}},
            {uint16_t{0x072}, uint8_t{0x55}},
            {uint16_t{0x073}, uint8_t{0x03}},
            {uint16_t{0x074}, uint8_t{0x01}},
            {uint16_t{0x075}, uint8_t{0x00}},
            {uint16_t{0x076}, uint8_t{0x00}},
            {uint16_t{0x077}, uint8_t{0x00}},
            {uint16_t{0x078}, uint8_t{0x00}},
            {uint16_t{0x079}, uint8_t{0x00}},
            {uint16_t{0x07A}, uint8_t{0x00}},
            {uint16_t{0x07B}, uint8_t{0x50}},
            {uint16_t{0x07C}, uint8_t{0x00}},
            {uint16_t{0x07D}, uint8_t{0x00}},
            {uint16_t{0x07E}, uint8_t{0x00}},
            {uint16_t{0x07F}, uint8_t{0x00}},
            {uint16_t{0x080}, uint8_t{0x00}},
            {uint16_t{0x081}, uint8_t{0x02}},
            {uint16_t{0x082}, uint8_t{0x00}},
            {uint16_t{0x083}, uint8_t{0x01}},
            {uint16_t{0x084}, uint8_t{0x01}},
            {uint16_t{0x085}, uint8_t{0x77}},
            {uint16_t{0x086}, uint8_t{0x00}},
            {uint16_t{0x087}, uint8_t{0x29}},
            {uint16_t{0x088}, uint8_t{0x00}},
            {uint16_t{0x089}, uint8_t{0x17}},
            {uint16_t{0x08A}, uint8_t{0x0C}},
            {uint16_t{0x08B}, uint8_t{0x03}},
            {uint16_t{0x08C}, uint8_t{0x02}},
            {uint16_t{0x08D}, uint8_t{0x00}},
            {uint16_t{0x08E}, uint8_t{0x01}},
            {uint16_t{0x08F}, uint8_t{0x01}},
            {uint16_t{0x090}, uint8_t{0x77}},
            {uint16_t{0x091}, uint8_t{0x05}},
            {uint16_t{0x092}, uint8_t{0x81}},
            {uint16_t{0x093}, uint8_t{0x20}},
            {uint16_t{0x095}, uint8_t{0x0D}},
            {uint16_t{0x096}, uint8_t{0x00}},
            {uint16_t{0x097}, uint8_t{0x01}},
            {uint16_t{0x098}, uint8_t{0x0D}},
            {uint16_t{0x099}, uint8_t{0x29}},
            {uint16_t{0x09A}, uint8_t{0x24}},
            {uint16_t{0x09B}, uint8_t{0x34}},
            {uint16_t{0x09C}, uint8_t{0x01}},
            {uint16_t{0x09D}, uint8_t{0x00}},
            {uint16_t{0x09E}, uint8_t{0x00}},
            {uint16_t{0x09F}, uint8_t{0x00}},
            {uint16_t{0x0A0}, uint8_t{0x00}},
            {uint16_t{0x0A1}, uint8_t{0xC8}},
            {uint16_t{0x0A2}, uint8_t{0x97}},
            {uint16_t{0x0A4}, uint8_t{0x00}},
            {uint16_t{0x0A5}, uint8_t{0x00}},
            {uint16_t{0x0A7}, uint8_t{0x00}},
            {uint16_t{0x0B2}, uint8_t{0x00}},
            {uint16_t{0x0B4}, uint8_t{0x00}},
            {uint16_t{0x0B5}, uint8_t{0x00}},
            {uint16_t{0x0B6}, uint8_t{0x00}},
            {uint16_t{0x0B7}, uint8_t{0x00}},
            {uint16_t{0x0B8}, uint8_t{0x00}},
            {uint16_t{0x0B9}, uint8_t{0xF5}},
            {uint16_t{0x0BA}, uint8_t{0x01}},
            {uint16_t{0x0BB}, uint8_t{0x00}},
            {uint16_t{0x0BC}, uint8_t{0x00}},
            {uint16_t{0x0BD}, uint8_t{0x00}},
            {uint16_t{0x0BE}, uint8_t{0x00}},
            {uint16_t{0x0BF}, uint8_t{0x00}},
            {uint16_t{0x0C0}, uint8_t{0x50}},
            {uint16_t{0x0C1}, uint8_t{0x18}},
            {uint16_t{0x0C2}, uint8_t{0x00}},
            {uint16_t{0x0C3}, uint8_t{0x1F}},
            {uint16_t{0x0C4}, uint8_t{0xFF}},
            {uint16_t{0x0C5}, uint8_t{0xFF}},
            {uint16_t{0x0C6}, uint8_t{0x1F}},
            {uint16_t{0x0C7}, uint8_t{0xFF}},
            {uint16_t{0x0C8}, uint8_t{0xFF}},
            {uint16_t{0x0C9}, uint8_t{0x00}},
            {uint16_t{0x0CA}, uint8_t{0x1F}},
            {uint16_t{0x0CB}, uint8_t{0xFF}},
            {uint16_t{0x0CC}, uint8_t{0xFF}},
            {uint16_t{0x0CD}, uint8_t{0x1F}},
            {uint16_t{0x0CE}, uint8_t{0xFF}},
            {uint16_t{0x0CF}, uint8_t{0xFF}},
            {uint16_t{0x0D0}, uint8_t{0x00}},
            {uint16_t{0x0D1}, uint8_t{0x03}},
            {uint16_t{0x0D2}, uint8_t{0x00}},
            {uint16_t{0x0D3}, uint8_t{0x03}},
            {uint16_t{0x0D4}, uint8_t{0x00}},
            {uint16_t{0x0D5}, uint8_t{0x03}},
            {uint16_t{0x0D6}, uint8_t{0x00}},
            {uint16_t{0x0D7}, uint8_t{0x03}},
            {uint16_t{0x0D8}, uint8_t{0x00}},
            {uint16_t{0x0D9}, uint8_t{0x00}},
            {uint16_t{0x0DA}, uint8_t{0x03}},
            {uint16_t{0x0DB}, uint8_t{0xF9}},
            {uint16_t{0x0DC}, uint8_t{0x41}},
            {uint16_t{0x0DD}, uint8_t{0x00}},
            {uint16_t{0x0DE}, uint8_t{0x02}},
            {uint16_t{0x0DF}, uint8_t{0x08}},
            {uint16_t{0x0E0}, uint8_t{0xD6}},
            {uint16_t{0x0E1}, uint8_t{0x00}},
            {uint16_t{0x0E2}, uint8_t{0x03}},
            {uint16_t{0x0E3}, uint8_t{0xF9}},
            {uint16_t{0x0E4}, uint8_t{0x41}},
            {uint16_t{0x0E5}, uint8_t{0x00}},
            {uint16_t{0x0E6}, uint8_t{0x02}},
            {uint16_t{0x0E7}, uint8_t{0x08}},
            {uint16_t{0x0E8}, uint8_t{0xD6}},
            {uint16_t{0x0E9}, uint8_t{0x10}},
            {uint16_t{0x0EA}, uint8_t{0x10}},
            {uint16_t{0x0EB}, uint8_t{0x00}},
            {uint16_t{0x0EC}, uint8_t{0xB7}},
            {uint16_t{0x0ED}, uint8_t{0x1B}},
            {uint16_t{0x0EE}, uint8_t{0x00}},
            {uint16_t{0x0EF}, uint8_t{0x00}},
            {uint16_t{0x0F0}, uint8_t{0xB7}},
            {uint16_t{0x0F1}, uint8_t{0x1B}},
            {uint16_t{0x0F2}, uint8_t{0x00}},
            {uint16_t{0x0F3}, uint8_t{0x3F}},
            {uint16_t{0x0F4}, uint8_t{0x00}},
            {uint16_t{0x0F9}, uint8_t{0x21}},
            {uint16_t{0x0FA}, uint8_t{0x00}},
            {uint16_t{0x0FB}, uint8_t{0x03}},
            {uint16_t{0x0FC}, uint8_t{0xE9}},
            {uint16_t{0x0FD}, uint8_t{0x12}},
            {uint16_t{0x0FE}, uint8_t{0x06}},
            {uint16_t{0x0FF}, uint8_t{0xFC}},
            {uint16_t{0x100}, uint8_t{0x00}},
            {uint16_t{0x101}, uint8_t{0x01}},
            {uint16_t{0x102}, uint8_t{0x00}},
            {uint16_t{0x103}, uint8_t{0x00}},
            {uint16_t{0x104}, uint8_t{0x02}},
            {uint16_t{0x105}, uint8_t{0x80}},
            {uint16_t{0x106}, uint8_t{0x01}},
            {uint16_t{0x107}, uint8_t{0x2A}},
            {uint16_t{0x108}, uint8_t{0x05}},
            {uint16_t{0x109}, uint8_t{0xF2}},
            {uint16_t{0x10A}, uint8_t{0x00}},
            {uint16_t{0x10B}, uint8_t{0xA0}},
            {uint16_t{0x10C}, uint8_t{0x04}},
            {uint16_t{0x10D}, uint8_t{0x00}},
            {uint16_t{0x10E}, uint8_t{0x03}},
            {uint16_t{0x10F}, uint8_t{0x76}},
            {uint16_t{0x110}, uint8_t{0x00}},
            {uint16_t{0x111}, uint8_t{0x00}},
            {uint16_t{0x112}, uint8_t{0x00}},
            {uint16_t{0x113}, uint8_t{0x19}},
            {uint16_t{0x114}, uint8_t{0x19}},
            {uint16_t{0x115}, uint8_t{0x19}},
            {uint16_t{0x116}, uint8_t{0x00}},
            {uint16_t{0x117}, uint8_t{0x00}},
            {uint16_t{0x118}, uint8_t{0x00}},
            {uint16_t{0x119}, uint8_t{0x00}},
            {uint16_t{0x11A}, uint8_t{0x00}},
            {uint16_t{0x11B}, uint8_t{0x00}},
            {uint16_t{0x11C}, uint8_t{0x1E}},
            {uint16_t{0x11D}, uint8_t{0x1E}},
            {uint16_t{0x11E}, uint8_t{0x00}},
            {uint16_t{0x11F}, uint8_t{0x00}},
            {uint16_t{0x120}, uint8_t{0x00}},
            {uint16_t{0x121}, uint8_t{0x00}},
            {uint16_t{0x122}, uint8_t{0x01}},
            {uint16_t{0x123}, uint8_t{0x40}},
            {uint16_t{0x124}, uint8_t{0x00}},
            {uint16_t{0x125}, uint8_t{0x01}},
            {uint16_t{0x126}, uint8_t{0x00}},
            {uint16_t{0x127}, uint8_t{0x21}},
            {uint16_t{0x128}, uint8_t{0x02}},
            {uint16_t{0x129}, uint8_t{0x02}},
            {uint16_t{0x12A}, uint8_t{0x02}},
            {uint16_t{0x12B}, uint8_t{0x01}},
            {uint16_t{0x12C}, uint8_t{0x00}},
            {uint16_t{0x12D}, uint8_t{0x19}},
            {uint16_t{0x12E}, uint8_t{0x1B}},
            {uint16_t{0x12F}, uint8_t{0x00}},
            {uint16_t{0x130}, uint8_t{0x0F}},
            {uint16_t{0x131}, uint8_t{0x04}},
            {uint16_t{0x132}, uint8_t{0x61}},
            {uint16_t{0x133}, uint8_t{0xF8}},
            {uint16_t{0x134}, uint8_t{0x43}},
            {uint16_t{0x135}, uint8_t{0xC3}},
            {uint16_t{0x136}, uint8_t{0xC3}},
            {uint16_t{0x137}, uint8_t{0xC3}},
            {uint16_t{0x138}, uint8_t{0xC3}},
            {uint16_t{0x139}, uint8_t{0xC3}},
            {uint16_t{0x13A}, uint8_t{0xFF}},
            {uint16_t{0x13B}, uint8_t{0xFF}},
            {uint16_t{0x13C}, uint8_t{0xFF}},
            {uint16_t{0x13D}, uint8_t{0xFF}},
            {uint16_t{0x13E}, uint8_t{0xFF}},
            {uint16_t{0x13F}, uint8_t{0x03}},
            {uint16_t{0x140}, uint8_t{0x00}},
            {uint16_t{0x141}, uint8_t{0x0A}},
            {uint16_t{0x142}, uint8_t{0x00}},
            {uint16_t{0x143}, uint8_t{0x00}},
            {uint16_t{0x144}, uint8_t{0x00}},
            {uint16_t{0x145}, uint8_t{0x01}},
            {uint16_t{0x146}, uint8_t{0x06}},
            {uint16_t{0x147}, uint8_t{0x35}},
            {uint16_t{0x148}, uint8_t{0x75}},
            {uint16_t{0x149}, uint8_t{0x0B}},
            {uint16_t{0x14A}, uint8_t{0x00}},
            {uint16_t{0x14B}, uint8_t{0x64}},
            {uint16_t{0x14C}, uint8_t{0x00}},
            {uint16_t{0x14D}, uint8_t{0x00}},
            {uint16_t{0x14E}, uint8_t{0x30}},
            {uint16_t{0x14F}, uint8_t{0xD4}},
            {uint16_t{0x150}, uint8_t{0x06}},
            {uint16_t{0x151}, uint8_t{0x35}},
            {uint16_t{0x152}, uint8_t{0x75}},
            {uint16_t{0x153}, uint8_t{0x0B}},
            {uint16_t{0x154}, uint8_t{0x00}},
            {uint16_t{0x155}, uint8_t{0x00}},
            {uint16_t{0x156}, uint8_t{0x00}},
            {uint16_t{0x157}, uint8_t{0x00}},
            {uint16_t{0x158}, uint8_t{0x00}},
            {uint16_t{0x159}, uint8_t{0x00}},
            {uint16_t{0x15A}, uint8_t{0x00}},
            {uint16_t{0x15B}, uint8_t{0x00}},
            {uint16_t{0x15C}, uint8_t{0x30}},
            {uint16_t{0x15D}, uint8_t{0x2E}},
            {uint16_t{0x15E}, uint8_t{0x6F}},
            {uint16_t{0x15F}, uint8_t{0xA9}},
            {uint16_t{0x160}, uint8_t{0x00}},
            {uint16_t{0x165}, uint8_t{0x28}},
            {uint16_t{0x16F}, uint8_t{0x00}},
            {uint16_t{0x19B}, uint8_t{0x08}}});
    }

    void power_down_lmk04832_sysref() override
    {
        // This takes the original value programmed to R140 and changes SYSREF to be
        // powered down. This is because it is only needed during initialization and can
        // cause RF spurs while running.
        _lmk04832->pokes8({
            {uint16_t{0x0140},
                static_cast<uint8_t>(
                    (_distributed_clocks
                            ? 0x65
                            : 0x05))}, // Enabled PLL1, VCO_LDO, VCO, OSCin, SYSREF
                                       // Digital Delay; Disabled: SYSREF, SYSREF Pulser.
                                       // For distributed clocking, VCO and VCO_LDO are
                                       // powered down as well.
        });
    }

    void config_lmk04832_for_sync() override
    {
        if (_distributed_clocks) {
            _lmk04832->pokes8({
                {uint16_t{0x0143}, uint8_t{0x91}},
                {uint16_t{0x0144}, uint8_t{0x7F}},
                {uint16_t{0x0139}, uint8_t{0x00}},
            });
        } else if (_10M_ext_ref) {
            _lmk04832->init_pll1_r_divider_sync();
        }

        uint16_t delay = 0;
        if (_10M_ext_ref) {
            delay = uhd::math::frequencies_are_equal(_master_clock_rate, 125e6) ? 62 : 61;
        }

        // Set Ref Clock PPS Delay
        _bar0_regmap->pps_in_ctrl_reg.write(
            bar0_regmap_t::pps_in_ctrl_reg_t::PPS_IN_TO_RCLK_DELAY, delay);
        // Set PPS Sync LMK Delay
        _bar0_regmap->lmk_sync_ctrl_reg.write(
            bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_DELAY, 0);
        // Set LMK Sync Edge
        if (_10M_ext_ref) {
            _bar0_regmap->lmk_sync_ctrl_reg.write(
                bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_CLK_SEL,
                bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_REF_CLK);
        } else {
            _bar0_regmap->lmk_sync_ctrl_reg.write(
                bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_CLK_SEL,
                bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_RADIO_CLK);
        }
        // Set LMK Trigger Sync
        _bar0_regmap->lmk_sync_ctrl_reg.write(
            bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_TRIGGER, 1);
    }

    void finish_lmk04832_sync() override
    {
        // Wait for LMK_SYNC_DONE with 1 second timeout. This will happen on the next
        // PPS pulse
        auto start     = std::chrono::steady_clock::now();
        bool sync_done = false;
        while (!sync_done) {
            uint32_t reg_value = _bar0_regmap->lmk_sync_ctrl_reg.read(
                bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_DONE);
            sync_done = (reg_value != 0);

            if (!sync_done) {
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start)
                                   .count();
                // Give a 100 ms buffer for the second timeout.
                if (elapsed >= 1100) {
                    throw uhd::runtime_error(
                        "Timeout waiting for LMK04832 sync to complete");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }

        // Unset LMK Trigger Sync
        _bar0_regmap->lmk_sync_ctrl_reg.write(
            bar0_regmap_t::lmk_sync_ctrl_reg_t::LMK_SYNC_TRIGGER, 0);

        _lmk04832->pokes8({
            {uint16_t{0x0144}, uint8_t{0xFF}},
            {uint16_t{0x0139}, uint8_t{0x03}},
            {uint16_t{0x0143}, uint8_t{0x11}},
        });

        if (_10M_ext_ref) {
            _lmk04832->deinit_pll1_r_divider_sync();
        }

        if (!_distributed_clocks) {
            _bar0_regmap->sw_resets_reg.write(
                bar0_regmap_t::sw_resets_reg_t::RADIO_CLK_GEN_RST, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            _bar0_regmap->sw_resets_reg.write(
                bar0_regmap_t::sw_resets_reg_t::RADIO_CLK_GEN_RST, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    void set_ext_clk_rate(const double ext_clk_rate) override
    {
        if (!uhd::math::frequencies_are_equal(ext_clk_rate, _master_clock_rate)
            && !uhd::math::frequencies_are_equal(ext_clk_rate, 10e6)) {
            throw uhd::value_error(
                "Invalid external clock rate: " + std::to_string(ext_clk_rate / 1e6)
                + " MHz. Valid rates are 10 MHz or the master clock rate.");
        }
        _ext_clk_rate = ext_clk_rate;
    }

    bool get_ref_locked() const override
    {
        if (_distributed_clocks) {
            // The distributed clocking case only uses PLL1.
            return _lmk04832->check_plls_locked(lmk04832_iface::lmk04832_pll_sel::PLL1);
        } else {
            return _lmk04832->check_plls_locked(lmk04832_iface::lmk04832_pll_sel::BOTH);
        }
    }

    bool get_ref_stable() const override
    {
        if (_distributed_clocks) {
            // The distributed clocking case only uses PLL1.
            return _lmk04832->check_plls_locked(
                lmk04832_iface::lmk04832_pll_sel::PLL1, true);
        } else {
            return _lmk04832->check_plls_locked(
                lmk04832_iface::lmk04832_pll_sel::BOTH, true);
        }
    }

    bool get_dpll_locked(lmk05318_iface::dpll_lock_check_t check =
                             lmk05318_iface::dpll_lock_check_t::BOTH) const override
    {
        return _lmk05318->get_dpll_lock(check);
    }

    bool wait_for_ref_locked(uint32_t timeout_ms) const override
    {
        if (_distributed_clocks) {
            // The distributed clocking case only uses PLL1.
            return _lmk04832->wait_for_pll_lock(
                lmk04832_iface::lmk04832_pll_sel::PLL1, timeout_ms);
        } else {
            return _lmk04832->wait_for_pll_lock(
                lmk04832_iface::lmk04832_pll_sel::BOTH, timeout_ms);
        }
    }

    double get_master_clock_rate(void) override
    {
        return _master_clock_rate;
    }

    bool validate_lmk05318_priref(void) const override
    {
        // Check if the LMK05318 primary reference is valid by reading the PRIREF_VALSTAT
        // bit.
        uint8_t status = _lmk05318->peek8(0x19B);
        return ((status >> 2) & 0x01) != 0; // Check the PRIREF_VALSTAT bit.
    }

private:
    lmk04832_iface::sptr _lmk04832;
    lmk05318_iface::sptr _lmk05318;
    bar0_regmap_t::sptr _bar0_regmap;
    // This is technically constant, but it can be coerced during initialization
    double _master_clock_rate;
    double _ext_clk_rate;
    int _output_divider;
    int _pll1_n_div;
    int _pll2_n_div;
    int _pll2_n_cal_div;
    int _pll2_prescaler;
    int _clkin0_r_div;
    int _clkin1_r_div;
    int _clkin2_r_div;
    int _sysref_div;
    clkin_sel_t _clkin_sel;
    vcxo_sel_t _vcxo_freq;
    bool _distributed_clocks;
    bool _10M_ext_ref;
    uint16_t _board_rev;

    void _program_non_distributed_clkout(int clk_ddly, int clkout8_ddly)
    {
        double vco_freq = _master_clock_rate * _output_divider;
        uint8_t int_vco = 0x1;
        if (vco_freq >= LMK04832_VCO0_RANGE_MIN && vco_freq <= LMK04832_VCO0_RANGE_MAX) {
            int_vco = 0x0;
        } else if (vco_freq >= LMK04832_VCO1_RANGE_MIN
                   && vco_freq <= LMK04832_VCO1_RANGE_MAX) {
            int_vco = 0x1;
        } else {
            throw uhd::runtime_error("Invalid VCO frequency requested for LMK04832");
        }
        // CLKout Config
        _lmk04832->pokes8({
            // CLKout 0 goes to Palma DEVCLK, CLKout 1 goes to Palma SYSREF Input
            {uint16_t{0x0100},
                static_cast<uint8_t>(
                    _output_divider)}, // set Device CLKout 0 and 1 divider
            {uint16_t{0x0101},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 0 and 1
            {uint16_t{0x0102},
                uint8_t{
                    0x60}}, // enable CLKout 0 and 1, set output and input drive to higher
            // current consumption, enable digital delay for 0 and 1
            {uint16_t{0x0103},
                uint8_t{
                    0x46}}, // select Device clock output for 0, enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction
            // enabled, inverted polarity, no half step adjustment
            {uint16_t{0x0104},
                uint8_t{0x22}}, // select SYSREF Clock output for 1, enable SYSREF path,
                                // normal SYSREF disable mode, inverted SYSREF polarity,
                                // disable half step adjustment
            {uint16_t{0x0105}, uint8_t{0x00}}, // disable analog SYSREF delay for 0 and 1,
                                               // default analog delay value set to 125 ps
            {uint16_t{0x0106}, uint8_t{0x01}}, // set local SYSREF digital delay to 1
            {uint16_t{0x0107}, uint8_t{0x14}}, // Set Output format of CLKout 0 to LVPECL
                                               // 1600mV and 1 to LVDS

            // CLKout 8 goes to the LMK Test Point, CLKout 9 is NC
            {uint16_t{0x0120},
                static_cast<uint8_t>(
                    (_sysref_div & 0x00FF))}, // set Device CLKout 8 and 9 divider
            {uint16_t{0x0121},
                static_cast<uint8_t>(
                    clkout8_ddly)}, // set Digital Delay for CLKout 8 and 9
            {uint16_t{0x0122},
                static_cast<uint8_t>(
                    (_10M_ext_ref ? 0x60 : 0x90)
                    | ((_sysref_div & 0x0300)
                        >> 8))}, // disable CLKout 8 and 9 except for 10MHz external
                                 // ref, set output and input drive to higher current
                                 // consumption, enable digital delay for 8 and 9 for
                                 // 10MHz external ref only
            {uint16_t{0x0123},
                uint8_t{
                    0x44}}, // select Device clock output for 8, enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction
            // enabled, normal polarity, no half step adjustment
            {uint16_t{0x0124},
                uint8_t{0x10}}, // select Device Clock output for 9, disable SYSREF path,
                                // normal SYSREF disable mode, normal SYSREF polarity,
                                // disable half step adjustment
            {uint16_t{0x0125}, uint8_t{0x00}}, // disable analog SYSREF delay for 8 and 9,
                                               // default analog delay value set to 125 ps
            {uint16_t{0x0126}, uint8_t{0x01}}, // set local SYSREF SCLK digital delay to 1
            {uint16_t{0x0127},
                uint8_t{0x00}}, // Set Output format of CLKout 8 and 9 to Powerdown

            // CLKout 10 goes to the FPGA (DevCLK), CLKout 11 goes to the FPGA as
            // SysRef
            {uint16_t{0x0128},
                static_cast<uint8_t>(
                    _output_divider)}, // set Device CLKout 10 and 11 divider
            {uint16_t{0x0129},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 10 and 11
            {uint16_t{0x012A}, uint8_t{0x60}}, // enable CLKout 10 and 11, set output and
                                               // input drive to higher
            // current consumption, enable digital delay for 10 and 11
            {uint16_t{0x012B}, uint8_t{0x44}}, // select SYSREF clock output for 10,
                                               // enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction enabled,
            // normal polarity, no half step adjustment
            {uint16_t{0x012C},
                uint8_t{0x20}}, // select SYSREF Clock output for 11, enable SYSREF path,
                                // normal SYSREF disable mode, normal SYSREF polarity,
                                // disable half step adjustment
            {uint16_t{0x012D},
                uint8_t{0x00}}, // disable analog SYSREF delay for 10 and 11, default
                                // analog delay value set to 125 ps
            {uint16_t{0x012E}, uint8_t{0x01}}, // set local SYSREF SCLK digital delay to 1
            {uint16_t{0x012F},
                uint8_t{0x11}}, // Set Output format of CLKout 10 and 11 both to LVDS

            // CLKout 12 is NC, CLKout 13 goes to the FPGA MGT Ref Clock for the MGT
            // lanes
            // associated with JESD
            {uint16_t{0x0130},
                static_cast<uint8_t>(
                    _output_divider)}, // set Device CLKout 12 and 13 divider
            {uint16_t{0x0131},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 12 and 13
            {uint16_t{0x0132},
                uint8_t{0x00}}, // enable CLKout 12 and 13, set output and input drive
                                // level normal, enable digital delay for 12 and 13
            {uint16_t{0x0133},
                uint8_t{
                    0x44}}, // select Device clock output for 12, enable CLKout 12 and 13,
            // high performance bypass disabled, duty cycle correction
            // enabled, normal polarity, no half step adjustment
            {uint16_t{0x0134},
                uint8_t{0x10}}, // select Device Clock output for 13, disable SYSREF path,
                                // normal SYSREF disable mode, normal SYSREF polarity,
                                // disable half step adjustment
            {uint16_t{0x0135},
                uint8_t{0x00}}, // disable analog SYSREF delay for 12 and 13, default
                                // analog delay value set to 125 ps
            {uint16_t{0x0136}, uint8_t{0x01}}, // set local SYSREF SCLK digital delay to 1
            {uint16_t{0x0137},
                uint8_t{
                    0x10}}, // Set Output format of CLKout 12 to Powerdown and 13 to LVDS
            {uint16_t{0x0138},
                static_cast<uint8_t>(
                    (int_vco & 0x1)
                    << 5)}, // VCO_MUX, choose VCO0 or VCO1, power down OSCout
        });
    }

    void _program_distributed_clkout(int clk_ddly)
    {
        // CLKout Config
        _lmk04832->pokes8({
            // CLKout 0 goes to Palma DEVCLK, CLKout 1 goes to Palma SYSREF Input
            {uint16_t{0x0100},
                static_cast<uint8_t>(
                    _output_divider)}, // set Device CLKout 0 and 1 divider
            {uint16_t{0x0101},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 0 and 1
            {uint16_t{0x0102},
                uint8_t{
                    0x70}}, // enable CLKout 0 and 1, set output and input drive to higher
            // current consumption, disable digital delay for 0 and 1
            {uint16_t{0x0103},
                uint8_t{
                    0x46}}, // select Device clock output for 0, enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction
            // enabled, inverted polarity, no half step adjustment
            {uint16_t{0x0104},
                uint8_t{0x23}}, // select SYSREF Clock output for 1, enable SYSREF path,
                                // normal SYSREF disable mode, inverted SYSREF polarity,
                                // enable half step adjustment
            {uint16_t{0x0105}, uint8_t{0x00}}, // disable analog SYSREF delay for 0 and 1,
                                               // default analog delay value set to 125 ps
            {uint16_t{0x0106}, uint8_t{0x01}}, // set local SYSREF digital delay to 1
            {uint16_t{0x0107}, uint8_t{0x14}}, // Set Output format of CLKout 0 to LVPECL
                                               // 1600mV and 1 to LVDS

            // CLKout 8 goes to the LMK Test Point, CLKout 9 is NC
            {uint16_t{0x0120},
                static_cast<uint8_t>(
                    (_sysref_div & 0x00FF))}, // set Device CLKout 8 and 9 divider
            {uint16_t{0x0121},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 8 and 9
            {uint16_t{0x0122},
                static_cast<uint8_t>(
                    0x80
                    | ((_sysref_div & 0x0300)
                        >> 8))}, // disable CLKout 8 and 9, set output and input drive
                                 // level normal, disable digital delay for 8 and 9
            {uint16_t{0x0123},
                uint8_t{
                    0x44}}, // select Device clock output for 8, enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction
            // enabled, normal polarity, no half step adjustment
            {uint16_t{0x0124},
                uint8_t{0x10}}, // select Device Clock output for 9, disable SYSREF path,
                                // normal SYSREF disable mode, normal SYSREF polarity,
                                // disable half step adjustment
            {uint16_t{0x0125}, uint8_t{0x00}}, // disable analog SYSREF delay for 8 and 9,
                                               // default analog delay value set to 125 ps
            {uint16_t{0x0126}, uint8_t{0x01}}, // set local SYSREF SCLK digital delay to 1
            {uint16_t{0x0127},
                uint8_t{0x00}}, // Set Output format of CLKout 8 and 9 to Powerdown

            // CLKout 10 goes to the FPGA (DevCLK), CLKout 11 goes to the FPGA as
            // SysRef
            {uint16_t{0x0128},
                static_cast<uint8_t>(
                    _output_divider)}, // set Device CLKout 10 and 11 divider
            {uint16_t{0x0129},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 10 and 11
            {uint16_t{0x012A}, uint8_t{0x70}}, // enable CLKout 10 and 11, set output and
                                               // input drive to higher
            // current consumption, disable digital delay for 10 and 11
            {uint16_t{0x012B}, uint8_t{0x44}}, // select Device clock output for 10,
                                               // enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction
            // enabled, normal polarity, no half step adjustment
            {uint16_t{0x012C},
                uint8_t{0x21}}, // select SYSREF Clock output for 11, enable SYSREF path,
                                // normal SYSREF disable mode, normal SYSREF polarity,
                                // enable half step adjustment
            {uint16_t{0x012D},
                uint8_t{0x00}}, // disable analog SYSREF delay for 10 and 11, default
                                // analog delay value set to 125 ps
            {uint16_t{0x012E}, uint8_t{0x01}}, // set local SYSREF SCLK digital delay to 1
            {uint16_t{0x012F},
                uint8_t{0x11}}, // Set Output format of CLKout 10 and 11 both to LVDS

            // CLKout 12 is NC, CLKout 13 goes to the FPGA MGT Ref Clock for the MGT
            // lanes associated with JESD
            {uint16_t{0x0130},
                static_cast<uint8_t>(
                    _output_divider)}, // set Device CLKout 12 and 13 divider
            {uint16_t{0x0131},
                static_cast<uint8_t>(clk_ddly)}, // set Digital Delay for CLKout 12 and 13
            {uint16_t{0x0132},
                uint8_t{0x00}}, // enable CLKout 12 and 13, set output and input drive
                                // level normal, enable digital delay for 12 and 13
            {uint16_t{0x0133}, uint8_t{0x44}}, // select Device clock output for 12,
                                               // enable Device Clk Output,
            // high performance bypass disabled, duty cycle correction
            // enabled, normal polarity, no half step adjustment
            {uint16_t{0x0134},
                uint8_t{0x10}}, // select Device Clock output for 13, disable SYSREF path,
                                // normal SYSREF disable mode, normal SYSREF polarity,
                                // disable half step adjustment
            {uint16_t{0x0135},
                uint8_t{0x00}}, // disable analog SYSREF delay for 12 and 13, default
                                // analog delay value set to 125 ps
            {uint16_t{0x0136}, uint8_t{0x01}}, // set local SYSREF SCLK digital delay to 1
            {uint16_t{0x0137},
                uint8_t{
                    0x10}}, // Set Output format of CLKout 12 to Powerdown and 13 to LVDS
            {uint16_t{0x0138}, uint8_t{0x50}}, // VCO_MUX set to Fin1 / CLKin1, OSCout_MUX
                                               // set to Feedback Mux
        });
    }

    void _prog_plls_enabled(int sysref_delay, uint32_t prescaler)
    {
        int clkin_select_val;
        if (_board_rev == 1) {
            clkin_select_val =
                (_clkin_sel == CLKin0) ? 0x8E : (_distributed_clocks ? 0x82 : 0x9B);
        } else {
            clkin_select_val =
                (_clkin_sel == CLKin2) ? 0xAC : (_distributed_clocks ? 0xA0 : 0x98);
        }
        // PLL Config
        _lmk04832->pokes8({
            {uint16_t{0x0139},
                uint8_t{
                    0x00}}, // Set SysRef source to 'Normal SYNC' (SYSREF_MUX=0) as we
                            // initially use the sync signal to synchronize dividers,
                            // disable SYSREF_REQ pin, normal SYSREF polarity, normal SYNC
            {uint16_t{0x013A},
                static_cast<uint8_t>(
                    (_sysref_div & 0x1F00)
                    >> 8)}, // SYSREF Divide [12:8], set global SYSREF divider
            {uint16_t{0x013B},
                static_cast<uint8_t>(
                    (_sysref_div & 0x00FF)
                    >> 0)}, // SYSREF Divide [7:0], set global SYSREF divider
            {uint16_t{0x013C},
                static_cast<uint8_t>(
                    (sysref_delay & 0x1F00)
                    >> 8)}, // SYSREF DDLY [12:8], set global SYSREF digital delay
            {uint16_t{0x013D},
                static_cast<uint8_t>((sysref_delay & 0x00FF)
                                     >> 0)}, // shift SYSREF according to LMK data sheet
            {uint16_t{0x013E}, uint8_t{0x03}}, // set number of SYSREF pulse to 8(Default)
            {uint16_t{0x013F},
                static_cast<uint8_t>(
                    _10M_ext_ref ? 0x0B
                                 : 0x00)}, // PLL2_RCLK_MUX = OSCin, PLL2_NCLK_MUX = PLL2
                                           // Prescaler, PLL1_NCLK_MUX = OSCin, FB_MUX =
                                           // CLKout6, FB_MUX_EN = Powered Down. For
                                           // external 10MHz clock PLL1_NCLK_MUX =
                                           // Feedback Mux, FB_MUX enabled at CLKout8.
            {uint16_t{0x0140},
                static_cast<uint8_t>(
                    (_distributed_clocks
                            ? 0x61
                            : 0x01))}, // Enabled PLL1, VCO_LDO, VCO, OSCin, SYSREF,
                                       // SYSREF Digital Delay; Disabled: SYSREF Pulser.
                                       // For distributed clocking, VCO and VCO_LDO are
                                       // powered down as well.
            {uint16_t{0x0141}, uint8_t{0x00}}, // Disable dynamic digital delay.
            {uint16_t{0x0142},
                uint8_t{0x00}}, // Set dynamic digital delay step count to 0.
            {uint16_t{0x0143},
                uint8_t{
                    0x11}}, // Initial SYNC configuration: SYSREF_CLR=0, SYNC_1SHOT_EN=0,
                            // SYNC_POL=0, SYNC_EN=1, SYNC_PLL{1,2}_DLD=0, SYNC_MODE=1
            {uint16_t{0x0144},
                uint8_t{0x00}}, // Most Clock Outputs prevented from being synchronized.
            {uint16_t{0x0145},
                static_cast<uint8_t>(
                    (_board_rev == 1)
                        ? 0x10
                        : 0x20)}, // Disable PLL1 R divider SYNC, source for PLL1 R
                                  // Divider Sync set to SYNC Pin for Rev A, CLKin0 for
                                  // later revs, disable PLL2 R divider SYNC
            {uint16_t{0x0146},
                static_cast<uint8_t>(
                    (_board_rev == 1)
                        ? 0x1C
                        : 0x31)}, // disable CLKin_SEL_PIN, set CLKin_SEL_PIN to normal
                                  // polarity, Rev A: enable CLKIn0/1 auto-switching mode
                                  // - later revs: enable CLKin1/2 auto-switching mode,
                                  // disable CLKIn2 auto-switching mode, CLKIN0 type =
                                  // Bipolar for Rev A and MOS for later revs, CLKIN1 type
                                  // = Bipolar, CLKIN2 type = MOS for Rev A and Bipolar
                                  // for later revs.
            {uint16_t{0x0147},
                static_cast<uint8_t>(
                    clkin_select_val)}, // Auto Clkin Select disabled,
                                        // CLKin_SEL_MANUAL= _clkin_sel, for active
                                        // clocking source DEMUX set to PLL1, inactive
                                        // set to Off. In distributed clocking mode,
                                        // CLKin1 set to Fin for distribution and
                                        // CLKin0 set to PLL1 for tracking.
            {uint16_t{0x0148}, uint8_t{0x33}}, // CLKIn_SEL0_MUX = SPI readback with
                                               // CLKin_SEL0_TYPE output set to push-pull
            {uint16_t{0x0149}, uint8_t{0x42}}, // Set SPI readback Output, open drain
            {uint16_t{0x014A}, uint8_t{0x00}}, // Set RESET pin as Input
            {uint16_t{0x014B}, uint8_t{0x06}}, // Default
            {uint16_t{0x014C}, uint8_t{0x00}}, // Default
            {uint16_t{0x014D}, uint8_t{0x00}}, // Default
            {uint16_t{0x014E}, uint8_t{0xC0}}, // Default
            {uint16_t{0x014F}, uint8_t{0x7F}}, // Default
            {uint16_t{0x0150},
                uint8_t{0x20}}, // Default and holdover set to Exit based on PLL1 DLD
            {uint16_t{0x0151}, uint8_t{0x02}}, // Default
            {uint16_t{0x0152}, uint8_t{0x00}}, // Default
            {uint16_t{0x0153},
                static_cast<uint8_t>(
                    (_clkin0_r_div & 0x3F00) >> 8)}, // CLKin0_R divider [13:8]
            {uint16_t{0x0154},
                static_cast<uint8_t>(
                    (_clkin0_r_div & 0x00FF) >> 0)}, // CLKin0_R divider [7:0]
            {uint16_t{0x0155},
                static_cast<uint8_t>(
                    (_clkin1_r_div & 0x3F00) >> 8)}, // CLKin1_R divider [13:8]
            {uint16_t{0x0156},
                static_cast<uint8_t>(
                    (_clkin1_r_div & 0x00FF) >> 0)}, // CLKin1_R divider [7:0]
            {uint16_t{0x0157},
                static_cast<uint8_t>(
                    (_clkin2_r_div & 0x3F00) >> 8)}, // CLKin2_R divider [13:8]
            {uint16_t{0x0158},
                static_cast<uint8_t>(
                    (_clkin2_r_div & 0x00FF) >> 0)}, // CLKin2_R divider [7:0]
            {uint16_t{0x0159},
                static_cast<uint8_t>(
                    (_pll1_n_div & 0x3F00) >> 8)}, // PLL1 N divider [13:8], default = 0
            {uint16_t{0x015A},
                static_cast<uint8_t>(
                    (_pll1_n_div & 0x00FF) >> 0)}, // PLL1 N divider [7:0], default = d120
            {uint16_t{0x015B},
                static_cast<uint8_t>(
                    (_board_rev == 1)
                        ? 0xDE
                        : 0xC5)}, // Set PLL1 window size to 43ns, PLL1 CP ON, negative
                                  // polarity (rev A is positive polarity), CP gain
                                  // is 1.45 mA for Rev A and 550 uA for later revs.
            {uint16_t{0x015C},
                uint8_t{0x20}}, // Pll1 lock detect count is 8192 cycles (default)
            {uint16_t{0x015D},
                uint8_t{0x00}}, // Pll1 lock detect count is 8192 cycles (default)
            {uint16_t{0x015E}, uint8_t{0x1E}}, // Default holdover relative time between
                                               // PLL1 R and PLL1 N divider of "30"
            {uint16_t{0x015F},
                static_cast<uint8_t>(
                    _distributed_clocks
                        ? 0x0B
                        : 0x1B)}, // PLL1 & PLL2 locked status in Status_LD1
                                  // pin, only PLL1 for distributed clocks.
                                  // Status_LD1 pin is output (push-pull).
            {uint16_t{0x0160}, uint8_t{0x00}}, // PLL2 R divider is 1
            {uint16_t{0x0161}, uint8_t{0x01}}, // PLL2 R divider is 1
            {uint16_t{0x0162},
                static_cast<uint8_t>(prescaler)}, // PLL2 prescaler; OSCin freq;
            {uint16_t{0x0163},
                static_cast<uint8_t>(
                    (_pll2_n_cal_div & 0x030000) >> 16)}, // PLL2 N Cal[17:16]
            {uint16_t{0x0164},
                static_cast<uint8_t>(
                    (_pll2_n_cal_div & 0x00FF00) >> 8)}, // PLL2 N Cal[15:8]
            {uint16_t{0x0165},
                static_cast<uint8_t>(
                    (_pll2_n_cal_div & 0x0000FF) >> 0)}, // PLL2 N Cal[7:0]
            {uint16_t{0x0169},
                uint8_t{0x58}}, // PLL2 CP gain is 3.2 mA, PLL2 window is 1.8 ns, negative
                                // CP polarity, PLL2_DLD is forced on
            {uint16_t{0x016A},
                uint8_t{0x20}}, // PLL2 lock detect count is 8192 cycles (default)
            {uint16_t{0x016B},
                uint8_t{0x00}}, // PLL2 lock detect count is 8192 cycles (default)
            {uint16_t{0x016E},
                uint8_t{0x13}}, // Status_LD2 pin not used. Don't care about this
                                // register, select PLL2_DLD as output (push-pull)
            {uint16_t{0x0173},
                static_cast<uint8_t>((
                    _distributed_clocks
                        ? 0x70
                        : 0x10))}, // PLL2 prescaler and PLL2 are enabled, for
                                   // distributed clocking mode they are both disabled.
            {uint16_t{0x0177}, uint8_t{0x00}}, // PLL1 R divider not in reset
            // programming the register 0x168 last as it triggers the VCO calibration
            // routine
            {uint16_t{0x0166},
                static_cast<uint8_t>((_pll2_n_div & 0x030000) >> 16)}, // PLL2 N[17:16]
            {uint16_t{0x0167},
                static_cast<uint8_t>((_pll2_n_div & 0x00FF00) >> 8)}, // PLL2 N[15:8]
            {uint16_t{0x0168},
                static_cast<uint8_t>((_pll2_n_div & 0x0000FF) >> 0)}, // PLL2 N[7:0]
        });

        // Synchronize Output and SYSREF Dividers
        _lmk04832->pokes8({
            {uint16_t{0x0143}, uint8_t{0x91}}, // Set SYNC_EN=1
            {uint16_t{0x0143}, uint8_t{0xB1}}, // Toggle SYNC_POL on
            {uint16_t{0x0143}, uint8_t{0x91}}, // ...and off again
            {uint16_t{0x0144},
                uint8_t{0xFF}}, // Prevent sysref and other clock outputs from being
                                // synchronized or interrupted by a SYNC event
            {uint16_t{0x0143},
                uint8_t{0x11}}, // Now set SYNC_EN=1, SYNC_MODE=1, and clear SYSREF_CLR
            {uint16_t{0x0139},
                uint8_t{0x03}}, // SYSREF_REQ_EN=0, SYSREF_MUX=3 (continuous SYSREF)
        });

        // Wait for PLL lock

        if (!_distributed_clocks) {
            // PLL2 should lock first and be relatively fast (300 us)
            if (!_lmk04832->wait_for_pll_lock(
                    lmk04832_iface::lmk04832_pll_sel::PLL2, 100)) {
                throw uhd::runtime_error("Sample Clock PLL2 failed to lock!");
            }
        }
        // PLL1 may take up to 2 seconds to lock
        if (!_lmk04832->wait_for_pll_lock(lmk04832_iface::lmk04832_pll_sel::PLL1, 2000)) {
            throw uhd::runtime_error("Sample Clock PLL1 failed to lock!");
        }
    }

    int _get_clk_digital_delay(int digital_delay, int clock_divider = -1) const
    {
        // Table 18 adjustments from LMK04832 datasheet.
        // e.g. with a Dev. CLK divider of '2' the Data Sheet mentions an adjustment
        // value of '-2' which requires us to compensate by adding '+2' to the digital
        // delay
        if (clock_divider != -1) {
            switch (clock_divider) {
                case 2:
                case 3:
                    digital_delay += 2;
                    break;
                case 5:
                    digital_delay -= 3;
                    break;
                case 6:
                    digital_delay -= 1;
                    break;
                default:
                    break;
            }
        }
        return digital_delay;
    }
};

b300_clock_ctrl::sptr b300_clock_ctrl::make(bar0_regmap_t::sptr bar0_regmap,
    uhd::spi_iface::sptr spi,
    double ext_clock_rate,
    uint16_t board_rev)
{
    return std::make_shared<b300_clock_ctrl_impl>(
        std::move(bar0_regmap), std::move(spi), ext_clock_rate, board_rev);
}
}}} // namespace uhd::usrp::b300
