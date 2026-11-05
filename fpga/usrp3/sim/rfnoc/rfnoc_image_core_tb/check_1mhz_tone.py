#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
"""Validate that a captured complex sample stream contains the expected tone."""

from __future__ import annotations

import argparse
from pathlib import Path
import sys

import numpy as np


def main() -> int:
    """Validate a CLI-specified capture's tone frequency and fit quality.

    Print the measurements and return 0 on success or 1 if validation fails.
    """
    parser = argparse.ArgumentParser(description="Verify a complex capture contains a tone")
    parser.add_argument("capture", type=Path)
    parser.add_argument("--sample-rate", type=float, default=1.25e9)
    parser.add_argument("--frequency", type=float, default=1e6)
    parser.add_argument("--tolerance", type=float, default=20e3)
    args = parser.parse_args()

    samples = np.load(args.capture, allow_pickle=False).reshape(-1)
    if samples.size < 16 or not np.isfinite(samples).all():
        print("ERROR: capture is too short or contains non-finite samples", file=sys.stderr)
        return 1
    if args.sample_rate <= 0 or args.tolerance < 0:
        parser.error("sample rate must be positive and tolerance must be nonnegative")

    peak = float(np.max(np.abs(samples)))
    if peak < 1e-3:
        print(f"ERROR: capture has no measurable signal (peak={peak:.6g})", file=sys.stderr)
        return 1

    active = np.flatnonzero(np.abs(samples) >= peak * 0.1)
    tone_samples = samples[active[0] : active[-1] + 1]
    tone_samples = tone_samples - np.mean(tone_samples)
    correlation = np.sum(tone_samples[1:] * np.conj(tone_samples[:-1]))
    measured_frequency = float(
        np.angle(correlation) * args.sample_rate / (2.0 * np.pi)
    )

    sample_indices = np.arange(tone_samples.size)
    tone_basis = np.exp(
        2j * np.pi * measured_frequency * sample_indices / args.sample_rate
    )
    fit_matrix = np.column_stack((tone_basis, np.ones(tone_samples.size)))
    coefficients, _, _, _ = np.linalg.lstsq(fit_matrix, tone_samples, rcond=None)
    fitted = fit_matrix @ coefficients
    signal_power = float(np.mean(np.abs(tone_samples) ** 2))
    residual_power = float(np.mean(np.abs(tone_samples - fitted) ** 2))
    fit_quality = 1.0 - residual_power / signal_power if signal_power else 0.0
    tone_amplitude = float(2.0 * np.abs(coefficients[0]))

    print(
        f"{args.capture}: {samples.size} samples, estimated tone "
        f"{measured_frequency:.2f} Hz, amplitude {tone_amplitude:.6f}, "
        f"fit quality {fit_quality:.6f}"
    )
    if (
        abs(measured_frequency - args.frequency) > args.tolerance
        or tone_amplitude < 1e-3
        or fit_quality < 0.9
    ):
        print(
            f"ERROR: expected a {args.frequency:.2f} Hz tone within "
            f"{args.tolerance:.2f} Hz",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
