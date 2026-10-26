//
// Copyright 2026 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// NEON (AArch64) version of the fc32 -> sc16 CHDR converter, used by the B3xx
// PCIe transport and other RFNoC devices. It follows the semantics of the SSE2
// version: float -> int16 rounds to nearest even and saturates.
//
// There is no NEON version of the sc16 CHDR -> fc32 converter. On AArch64 it is
// not measurably faster than the generic converter.

#include "convert_common.hpp"
#include <arm_neon.h>

using namespace uhd::convert;

DECLARE_CONVERTER(fc32, 1, sc16_chdr, 1, PRIORITY_SIMD)
{
    const fc32_t* input = reinterpret_cast<const fc32_t*>(inputs[0]);
    sc16_t* output      = reinterpret_cast<sc16_t*>(outputs[0]);
    const float scalar  = float(scale_factor);

    size_t i = 0;
    // 8 samples (64 bytes in, 32 bytes out) per iteration
    for (; i + 7 < nsamps; i += 8) {
        const float* in    = reinterpret_cast<const float*>(input + i);
        const int32x4_t i0 = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(in + 0), scalar));
        const int32x4_t i1 = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(in + 4), scalar));
        const int32x4_t i2 = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(in + 8), scalar));
        const int32x4_t i3 = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(in + 12), scalar));
        int16_t* out       = reinterpret_cast<int16_t*>(output + i);
        vst1q_s16(out + 0, vcombine_s16(vqmovn_s32(i0), vqmovn_s32(i1)));
        vst1q_s16(out + 8, vcombine_s16(vqmovn_s32(i2), vqmovn_s32(i3)));
    }
    for (; i + 1 < nsamps; i += 2) {
        const float* in    = reinterpret_cast<const float*>(input + i);
        const int32x4_t i0 = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(in), scalar));
        vst1_s16(reinterpret_cast<int16_t*>(output + i), vqmovn_s32(i0));
    }
    // convert any remaining sample
    xx_to_chdr_sc16(input + i, output + i, nsamps - i, scale_factor);
}
