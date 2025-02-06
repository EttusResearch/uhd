//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhd/config.hpp>
#include <uhd/types/serial.hpp>
#include <uhd/types/wb_iface.hpp>
#include <uhd/utils/noncopyable.hpp>
#include <functional>
#include <memory>

namespace uhd { namespace cores {
// There are two ports, each with 12 user-configurable pins (GPIO0: [0..11], GPIO1:
// [12..23])
constexpr size_t NUM_PINS_PER_PORT = 12;

// In the FPGA register map, Port B pin indices start at 16 (not 12)
constexpr size_t PORT_NUMBER_OFFSET = 16;

class spi_core_4000 : uhd::noncopyable, public uhd::spi_iface
{
public:
    using sptr        = std::shared_ptr<spi_core_4000>;
    using poke32_fn_t = std::function<void(uint32_t, uint32_t)>;
    using poke64_fn_t = std::function<void(uint32_t, uint64_t)>;
    using peek32_fn_t = std::function<uint32_t(uint32_t)>;
    using poll32_fn_t =
        std::function<uint32_t(uint32_t, uint32_t, uint32_t, double, bool)>;

    virtual ~spi_core_4000(void) = default;

    //! makes a new spi core from iface and peripheral base
    static sptr make(
        uhd::wb_iface::sptr iface, const uint32_t base, const uint32_t readback);

    //! makes a new spi core from register iface and peripheral
    static sptr make(poke32_fn_t&& poke32_fn,
        poke64_fn_t&& poke64_fn,
        peek32_fn_t&& peek32_fn,
        poll32_fn_t&& poll32_fn,
        const uint32_t spi_periph_cfg,
        const uint32_t spi_transaction_cfg,
        const uint32_t spi_transaction_go,
        const uint32_t spi_transaction_lsb,
        const uint32_t spi_status,
        const uint32_t spi_full_response_msb,
        const uint32_t spi_controller_info);

    //! Configures the SPI transaction. The vector index refers to the peripheral number.
    virtual void set_spi_periph_config(
        const std::vector<uhd::features::spi_periph_config_t>& spi_periph_configs) = 0;
};

}} // namespace uhd::cores
