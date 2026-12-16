#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Tests for X4xx BSP DRAM configuration expressions."""

import unittest
from pathlib import Path
from types import SimpleNamespace

from uhd.rfnoc_utils.utils import resolve
from uhd.rfnoc_utils.yaml_utils import load_config


class X4xxBspDramTest(unittest.TestCase):
    """Verify DRAM parameter validation and IO port counts."""

    def test_dram_parameters(self):
        """Test DRAM parameter defaults are internally consistent."""
        core_dir = Path(__file__).resolve().parent.parent / "include" / "uhd" / "rfnoc" / "core"
        if not core_dir.is_dir():
            from uhd import get_pkg_data_path

            core_dir = Path(get_pkg_data_path()) / "rfnoc" / "core"
        for device in ("x410", "x420", "x440"):
            bsp = load_config(str(core_dir / f"{device}_bsp.yml"))
            check = next(
                check
                for check in bsp["checks"]
                if check.get("message", "").startswith("NUM_DRAM_BANKS and NUM_DRAM_CHANS")
            )
            enabled_check = next(
                check
                for check in bsp["checks"]
                if check.get("message", "").startswith("ENABLE_DRAM requires")
            )
            for enabled, banks, chans, valid, enabled_valid, ports in (
                (False, 0, 0, True, True, 1),
                (True, 0, 0, True, False, 1),
                (True, 1, 4, True, True, 4),
                (True, 2, 4, True, True, 2),
                (True, 2, 1, True, True, 1),
                (False, 1, 4, True, True, 1),
                (True, 0, 4, False, False, 1),
                (True, 1, 0, False, False, 1),
                (False, 0, 4, False, True, 1),
                (False, 1, 0, False, True, 1),
            ):
                with self.subTest(device=device, enabled=enabled, banks=banks, chans=chans):
                    parameters = {
                        "ENABLE_DRAM": enabled,
                        "NUM_DRAM_BANKS": banks,
                        "NUM_DRAM_CHANS": chans,
                    }
                    self.assertEqual(resolve(check["condition"], parameters=parameters), valid)
                    self.assertEqual(
                        resolve(enabled_check["condition"], parameters=parameters), enabled_valid
                    )
                    if not valid:
                        self.assertIn(str(banks), resolve(check["message"], parameters=parameters))
                        self.assertIn(str(chans), resolve(check["message"], parameters=parameters))
                    config = SimpleNamespace(device=SimpleNamespace(parameters=parameters))
                    for port in ("dram0", "dram1"):
                        expr = bsp["io_ports"][port]["parameters"]["num_ports"]
                        self.assertEqual(resolve(expr, config=config), ports)


if __name__ == "__main__":
    unittest.main()
