//
// Copyright 2026 Ettus Research, a National Instruments Company
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhd/config.hpp>

namespace uhd {

/*!
 * Return the default timeout scaled by UHD_TIMEOUT_MULTIPLIER.
 *
 * When the environment variable is unset, return \p normal_timeout unchanged.
 * Otherwise, multiply \p normal_timeout by its positive, finite numeric value.
 * For example, UHD_TIMEOUT_MULTIPLIER=100 scales 0.1 seconds to 10 seconds.
 *
 * \throws uhd::exception if the multiplier is invalid or the result is not finite.
 */
UHD_API double get_default_timeout(double normal_timeout);

} // namespace uhd
