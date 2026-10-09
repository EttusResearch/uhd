//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>

namespace uhd {

//! Copy into a C output buffer, truncating to dst_len - 1 and always NUL-terminating
inline void c_str_copy(char* dst, const size_t dst_len, const std::string& src)
{
    if (dst == nullptr || dst_len == 0) {
        return;
    }
    const size_t n = std::min(src.size(), dst_len - 1);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

} // namespace uhd
