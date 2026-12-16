#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Unit test for uhd.rfnoc_utils.connections."""

import unittest

from uhd.rfnoc_utils.connections import _check_io_port_compatibility


class MockLog:
    """Records warnings and errors."""

    def __init__(self):
        self.warnings = []
        self.errors = []

    def warning(self, msg, *args):
        self.warnings.append(msg % args if args else msg)

    def error(self, msg, *args):
        self.errors.append(msg % args if args else msg)


def make_iosig(sig_type, drive, num_ports, width_per_port=48):
    """Create an expanded IO port description with a single wire."""
    return {
        "type": sig_type,
        "drive": drive,
        "parameters": {"num_ports": num_ports},
        "wires": [{"name": "m_axi_awaddr", "width": width_per_port * num_ports}],
    }


def make_con(src_iosig, dst_iosig):
    """Create a connection between a block and the device."""
    return {
        "srcblk": "replay0",
        "srcport": "axi_ram",
        "dstblk": "_device_",
        "dstport": "dram",
        "src_iosig": src_iosig,
        "dst_iosig": dst_iosig,
    }


class RfnocConnectionsTest(unittest.TestCase):
    """Test IO port compatibility checks."""

    def check(self, sig_type, master_ports, slave_ports):
        """Check a master -> slave connection and return the log."""
        log = MockLog()
        con = make_con(
            make_iosig(sig_type, "master", master_ports),
            make_iosig(sig_type, "slave", slave_ports),
        )
        _check_io_port_compatibility(con, log)
        return log

    def test_axi4_mm_num_ports(self):
        """A master may use fewer, but not more, axi4_mm ports than the slave."""
        log = self.check("axi4_mm", 2, 2)
        self.assertEqual((log.warnings, log.errors), ([], []))
        log = self.check("axi4_mm", 2, 8)
        self.assertEqual((log.warnings, log.errors), ([], []))
        log = self.check("axi4_mm", 4, 2)
        self.assertEqual(len(log.errors), 1)
        # Same result when the connection is written slave -> master
        log = MockLog()
        _check_io_port_compatibility(
            make_con(make_iosig("axi4_mm", "slave", 2), make_iosig("axi4_mm", "master", 4)), log
        )
        self.assertEqual(len(log.errors), 1)

    def test_other_types_require_equal_widths(self):
        """Other signatures with num_ports still warn on width mismatches."""
        log = self.check("radio", 2, 8)
        self.assertEqual(len(log.warnings), 1)
        self.assertEqual(log.errors, [])


if __name__ == "__main__":
    unittest.main()
