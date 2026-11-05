#
# Copyright 2020 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
from usrp_mpm.dboard_manager import DboardManagerBase
from usrp_mpm.mpmlog import get_logger
from usrp_mpm.mpmutils import to_native_str

registry = {}


def register_dboard_class(cls):
    registry[cls.__name__] = cls


class SimulatedDboardBase(DboardManagerBase):
    """
    A class to simulate daughterboards in a simulated device.
    """

    # Extra Overridables:
    # This is a list of extra methods to add to the class
    # Each element should be either a string or a tuple of
    # (string, function). Each element is added to the class
    # with the name being the string and the function being
    # the function, or the default of taking any amount of
    # arguments and returning None
    extra_methods = []

    def __init__(self, slot_idx, **kwargs):
        super().__init__(slot_idx, **kwargs)
        self.log = get_logger("sim_db-{}".format(slot_idx))
        self.device_info = {
            "pid": to_native_str(self.__class__.pids[0]),
            "serial": to_native_str("todo:serial-here"),
            "rev": to_native_str("1"),
            "eeprom_version": to_native_str("0"),
        }
        self.rev = int(self.device_info["rev"])

        self.log.trace("This is a rev: {}".format(chr(65 + self.rev)))
        self._make_extra_methods()

    def init(self, args):
        self.log.trace("sim_db#init called")
        return True

    def tear_down(self):
        self.log.trace("sim_db#tear_down called")

    def _make_extra_methods(self):
        import inspect
        from functools import wraps

        for entry in self.__class__.extra_methods:
            func = None
            prop_name = None
            if type(entry) is tuple:
                func = entry[1]
                prop_name = entry[0]
            else:
                func = lambda **kwargs: None
                prop_name = entry

            # Get the signature of the actual function to preserve parameter names
            try:
                sig = inspect.signature(func)

                # Create wrapper that preserves the original signature
                @wraps(func)
                def make_wrapper(f, name):
                    def wrapper(*args, **kwargs):
                        self.log.debug(
                            "Called {} with args: {}, kwargs: {}".format(name, args, kwargs)
                        )
                        return f(*args, **kwargs)

                    wrapper.__name__ = name
                    wrapper.__signature__ = sig
                    return wrapper

                wrapped_func = make_wrapper(func, prop_name)
            except (ValueError, TypeError):
                # Fallback if signature inspection fails
                def wrapped_func(**kwargs):
                    self.log.debug("Called {} with kwargs: {}".format(prop_name, kwargs))
                    return func(**kwargs)

                wrapped_func.__name__ = prop_name

            setattr(self, prop_name, wrapped_func)


class SimulatedCatalinaDboard(SimulatedDboardBase):
    pids = [0x0110]

    # Sensor callback maps (matching neon.py)
    rx_sensor_callback_map = {
        "ad9361_temperature": "get_catalina_temp_sensor",
        "rssi": "get_rssi_sensor",
        "lo_lock": "get_rx_lo_lock_sensor",
        "lo_locked": "get_rx_lo_lock_sensor",
    }
    tx_sensor_callback_map = {
        "ad9361_temperature": "get_catalina_temp_sensor",
        "lo_lock": "get_tx_lo_lock_sensor",
        "lo_locked": "get_tx_lo_lock_sensor",
    }

    extra_methods = [
        ("set_gain", lambda which, value: value),
        ("catalina_tune", lambda which, freq: freq),
        ("set_bw_filter", lambda which, bw: bw),
        "set_dc_offset_auto",
        "set_iq_balance_auto",
        "set_agc",
        "set_active_chains",
        "set_timing_mode",
        "data_port_loopback",
    ]

    def __init__(self, slot_idx, clock_rate_cb, **kwargs):
        super().__init__(slot_idx, **kwargs)
        self.clock_rate_cb = clock_rate_cb
        self.master_clock_rate = 122.88e6

    def get_master_clock_rate(self):
        return self.master_clock_rate

    def set_catalina_clock_rate(self, rate):
        self.clock_rate_cb(rate)
        return rate

    # Sensor implementations
    def get_catalina_temp_sensor(self, _):
        """Return simulated AD9361 temperature sensor"""
        return {
            "name": "ad9361_temperature",
            "type": "REALNUM",
            "unit": "C",
            "value": "35.0",  # Simulated temperature
        }

    def get_rssi_sensor(self, chan):
        """Return simulated RSSI sensor"""
        return {"name": "rssi", "type": "REALNUM", "unit": "dB", "value": "-50.0"}  # Simulated RSSI

    def get_rx_lo_lock_sensor(self, chan):
        """Return simulated RX LO lock sensor"""
        return {
            "name": "lo_locked",
            "type": "BOOLEAN",
            "unit": "",
            "value": "true",  # Always locked in simulation
        }

    def get_tx_lo_lock_sensor(self, chan):
        """Return simulated TX LO lock sensor"""
        return {
            "name": "lo_locked",
            "type": "BOOLEAN",
            "unit": "",
            "value": "true",  # Always locked in simulation
        }


class SimulatedX420Dboard(SimulatedDboardBase):
    """No-op debug-dboard identity for X420 TX data-path tests."""

    pids = [0x4001]

    def __init__(self, slot_idx, _clock_rate_cb, **kwargs):
        """Initialize the debug-dboard slot with a fixed 1.25 GHz clock rate.

        Accept the unused clock-rate callback for simulator registry compatibility.
        """
        super().__init__(slot_idx, **kwargs)
        self.master_clock_rate = 1250e6

    def get_master_clock_rate(self):
        """Return the simulated daughterboard's master clock rate in Hz."""
        return self.master_clock_rate


register_dboard_class(SimulatedCatalinaDboard)
register_dboard_class(SimulatedX420Dboard)
