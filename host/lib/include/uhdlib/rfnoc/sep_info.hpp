//
// Copyright 2023 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhdlib/rfnoc/rfnoc_common.hpp>
#include <cstddef>
#include <cstdint>

namespace uhd { namespace rfnoc { namespace detail {

//! Information about a stream endpoint
struct sep_info_t
{
    //! Does the endpoint support control traffic?
    bool has_ctrl;
    //! Does the endpoint support data traffic?
    bool has_data;
    //! Number of input data ports
    size_t num_input_ports;
    //! Number of output data ports
    size_t num_output_ports;
    //! Does the endpoint send a stream status packet in case of errors
    bool reports_strm_errs;
    //! Address of the endpoint
    sep_addr_t addr;

    //! Populate fields (except for addr)
    void parse_ext_info(const uint32_t ext_info)
    {
        has_ctrl          = (ext_info >> 0) & 0x1;
        has_data          = (ext_info >> 1) & 0x1;
        num_input_ports   = has_data ? ((ext_info >> 2) & 0x3F) : 0;
        num_output_ports  = has_data ? ((ext_info >> 8) & 0x3F) : 0;
        reports_strm_errs = (ext_info >> 14) & 0x1;
    }

    sep_info_t(const sep_addr_t addr, const uint32_t ext_info) : addr(addr)
    {
        parse_ext_info(ext_info);
    }

    sep_info_t(const uint32_t ext_info)
    {
        parse_ext_info(ext_info);
    }
};


}}} // namespace uhd::rfnoc::detail
