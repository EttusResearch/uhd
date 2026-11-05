#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
"""Request graceful shutdown of the RFNoC image-core Cocotb UDP server."""

from __future__ import annotations

import argparse
import socket

SHUTDOWN_PACKET = b"shutdown"
SHUTDOWN_ACK = b"shutdown-ack"


def main() -> int:
    """Send a shutdown request to the CLI-specified UDP endpoint.

    Return 0 after receiving the expected acknowledgement; raise on socket
    errors, timeout, or an unexpected reply.
    """
    parser = argparse.ArgumentParser(description="Stop the Cocotb UDP testbench")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", default=49153, type=int)
    parser.add_argument("--timeout", default=10.0, type=float)
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")

    destination = (args.host, args.port)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(args.timeout)
        sock.sendto(SHUTDOWN_PACKET, destination)
        response, _ = sock.recvfrom(128)

    if response != SHUTDOWN_ACK:
        raise RuntimeError(f"Unexpected shutdown response: {response!r}")
    print("stopped Cocotb testbench")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())