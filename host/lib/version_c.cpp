//
// Copyright 2019 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <uhd/version.h>
#include <uhd/version.hpp>
#include <uhdlib/utils/c_str_copy.hpp>
#include <string.h>

uhd_error uhd_get_abi_string(char* abi_string_out, size_t buffer_len)
{
    UHD_SAFE_C(const std::string cpp_abi_string = uhd::get_abi_string();

               uhd::c_str_copy(abi_string_out, buffer_len, cpp_abi_string);)
}

uhd_error uhd_get_version_string(char* version_out, size_t buffer_len)
{
    UHD_SAFE_C(const std::string cpp_version = uhd::get_version_string();

               uhd::c_str_copy(version_out, buffer_len, cpp_version);)
}
