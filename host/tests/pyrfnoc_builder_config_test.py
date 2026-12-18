#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Tests for RFNoC image builder configuration."""

import copy
import unittest
from pathlib import Path
from types import SimpleNamespace

from uhd.rfnoc_utils.builder_config import ImageBuilderConfig
from uhd.rfnoc_utils.yaml_utils import IOConfig, io_signatures, load_config


class ImageBuilderIOPortsTest(unittest.TestCase):
    """Test IO port expansion for instances sharing a descriptor."""

    def test_mixed_port_counts(self):
        """Resolve each instance without modifying its shared descriptor."""
        rfnoc_dir = Path(__file__).resolve().parent.parent / "include" / "uhd" / "rfnoc"
        if not rfnoc_dir.is_dir():
            from uhd import get_pkg_data_path

            rfnoc_dir = Path(get_pkg_data_path()) / "rfnoc"
        signatures = io_signatures(str(rfnoc_dir / "core"))
        for block_type in ("replay", "axi_ram_fifo"):
            for counts in ((1, 4), (4, 1)):
                with self.subTest(block_type=block_type, counts=counts):
                    desc = IOConfig(
                        load_config(str(rfnoc_dir / "blocks" / f"{block_type}.yml")), signatures
                    )
                    original_ports = copy.deepcopy(desc.io_ports)
                    blocks = []
                    for count in counts:
                        block = IOConfig({"parameters": {"NUM_PORTS": count}}, signatures)
                        block.desc = desc
                        blocks.append(block)
                    config = ImageBuilderConfig.__new__(ImageBuilderConfig)
                    config.noc_blocks = dict(enumerate(blocks))
                    config.modules = {}
                    config.transport_adapters = {}
                    config.device = SimpleNamespace(io_ports={})
                    config._collect_io_ports()

                    for block, count in zip(blocks, counts):
                        port = block.io_ports["axi_ram"]
                        self.assertEqual(port["parameters"]["num_ports"], count)
                        wires = {wire["name"]: wire["width"] for wire in port["wires"]}
                        self.assertEqual(wires["m_axi_awvalid"], count)
                        self.assertEqual(wires["m_axi_awready"], count)
                        self.assertEqual(wires["m_axi_awaddr"], 48 * count)
                    self.assertEqual(desc.io_ports, original_ports)


if __name__ == "__main__":
    unittest.main()
