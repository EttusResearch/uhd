//
// Copyright 2015 Ettus Research LLC
// Copyright 2018 Ettus Research, a National Instruments Company
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <uhd/exception.hpp>
#include <uhd/usrp/mboard_eeprom.h>
#include <uhdlib/utils/c_str_copy.hpp>
#include <string.h>

uhd_error uhd_mboard_eeprom_make(uhd_mboard_eeprom_handle* h)
{
    UHD_SAFE_C(*h = new uhd_mboard_eeprom_t;)
}

uhd_error uhd_mboard_eeprom_free(uhd_mboard_eeprom_handle* h)
{
    UHD_SAFE_C(delete *h; *h = NULL;)
}

uhd_error uhd_mboard_eeprom_get_value(
    uhd_mboard_eeprom_handle h, const char* key, char* value_out, size_t strbuffer_len)
{
    UHD_SAFE_C_SAVE_ERROR(h, std::string value_cpp = h->mboard_eeprom_cpp.get(key);
                          uhd::c_str_copy(value_out, strbuffer_len, value_cpp);)
}

uhd_error uhd_mboard_eeprom_set_value(
    uhd_mboard_eeprom_handle h, const char* key, const char* value)
{
    UHD_SAFE_C_SAVE_ERROR(h, h->mboard_eeprom_cpp[key] = value;)
}

uhd_error uhd_mboard_eeprom_last_error(
    uhd_mboard_eeprom_handle h, char* error_out, size_t strbuffer_len)
{
    UHD_SAFE_C(uhd::c_str_copy(error_out, strbuffer_len, h->last_error);)
}
