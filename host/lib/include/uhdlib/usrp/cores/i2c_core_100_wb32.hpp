//
// Copyright 2011-2014 Ettus Research LLC
// Copyright 2018 Ettus Research, a National Instruments Company
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhd/config.hpp>
#include <uhd/types/serial.hpp>
#include <uhd/types/wb_iface.hpp>
#include <uhd/utils/noncopyable.hpp>
#include <memory>

class i2c_core_100_wb32 : uhd::noncopyable, public uhd::i2c_iface
{
public:
    typedef std::shared_ptr<i2c_core_100_wb32> sptr;

    ~i2c_core_100_wb32(void) override = 0;

    /*!
     * Makes a new i2c core from iface and slave base
     *
     * \param iface the wb_iface to use
     * \param base the base address of the i2c core
     * \param multi_byte_eeprom_offset true if the eeprom uses two bytes from the 16-bit
     *        offset passed into the write_eeprom function, false if it uses one byte
     */
    static sptr make(uhd::wb_iface::sptr iface,
        const uint32_t base,
        const bool multi_byte_eeprom_offset = false);

    /*!
     * Sets the clock rate of the i2c core
     *
     * \param rate the clock rate in Hz
     * \param i2c_datarate the data rate of the i2c bus in Hz
     */
    virtual void set_clock_rate(
        const double rate, const uint32_t i2c_datarate = 400000) = 0;
};
