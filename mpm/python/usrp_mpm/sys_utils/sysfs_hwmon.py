#
# Copyright 2017-2019 Ettus Research, A National Instruments Company
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
sysfs thermal sensors API
"""
import os
import statistics
import time

import pyudev


class HwmonTempSensors:
    """
    This class provides access to the temperature and fan sensors under the subsystem.
    It queries udev once during initialization to locate the device and map sensor
    labels to their sysfs file paths, then reads sensor values directly from sysfs
    to avoid stale libudev attribute caching.
    """

    def __init__(self, log=None, subsystem="hwmon", dev_filter={}, sensor_list=["temp", "fan"]):
        self.context = pyudev.Context()
        self.sensor_map = dict()
        self.log = log
        self.subsystem = subsystem

        self.device = [x for x in self.context.list_devices(subsystem=subsystem, **dev_filter)]
        if len(self.device) == 0:
            raise RuntimeError(f"Could not find {subsystem} device with filter {dev_filter}")

        self.device = self.device[0]

        # create map of sensors -> tempX_label, tempY_input, fanZ_input
        for attr in self.device.attributes.available_attributes:
            input_attr = ""
            if "temp" in sensor_list and "temp" in attr:
                if attr.startswith("temp") and attr.endswith("_label"):
                    label = self.device.attributes.get(attr).decode(errors="ignore")
                    input_attr = attr.replace("_label", "_input")
                elif attr.startswith("in_temp"):
                    label = attr
                    input_attr = attr
                else:
                    continue
            elif "fan" in sensor_list and attr.startswith("fan") and attr.endswith("_input"):
                # for backward compatibility, map value "fan1_input" to label "fan0", etc.
                fan_idx = int(attr[3:-6]) - 1
                label = f"fan{fan_idx}"
                input_attr = attr
            else:
                continue
            sensor_path = os.path.join(self.device.sys_path, input_attr)
            try:
                # dummy read - this will fail if either
                # - the sysfs file is not available or
                # - the sysfs file is available but no valid numeric data can be read from it
                float(self._read_sysfs_value(sensor_path))
                self.sensor_map[label] = sensor_path
            except (OSError, ValueError):
                if self.log:
                    self.log.warning(f"Sensor {label} cannot be read")
            if self.log:
                self.log.trace(f"Sensor map: {self.sensor_map}")

    @staticmethod
    def _read_sysfs_value(sensor_path):
        """Read and strip the current value directly from a sysfs attribute file."""
        with open(sensor_path, "r", encoding="utf-8") as sensor_file:
            return sensor_file.read().strip()

    def get_sensor_names(self):
        """Return the sensor names"""
        return self.sensor_map.keys()

    def print_sensors(self):
        """Print the sensor values"""
        for sensor_name, sensor_path in self.sensor_map.items():
            attr_name = os.path.basename(sensor_path)
            if attr_name.startswith("temp"):
                temp_C = int(self._read_sysfs_value(sensor_path)) / 1000
                if self.log:
                    self.log.debug(f"{sensor_name} {attr_name}: {temp_C} C")
            elif attr_name.startswith("fan"):
                rpm = int(self._read_sysfs_value(sensor_path))
                if self.log:
                    self.log.debug(f"{sensor_name} {attr_name}: {rpm} RPM")

    def read_thermal_sensor_value(self, sensor_names, reduce_fn=statistics.mean):
        """
        This function will return the float value of the thermal sensor.

        Arguments:
        sensor_names -- Iterable of sensor names from sensor_map.
        reduce_fn    -- callable applied to the list of temperatures
        """
        temps = []
        for sensor_name in sensor_names:
            if sensor_name not in self.sensor_map:
                raise KeyError(f"{self.subsystem} subsystem sensor {sensor_name} not found!")
            try:
                temp_C = int(self._read_sysfs_value(self.sensor_map[sensor_name])) / 1000.0
                temps.append(temp_C)
            except (ValueError, OSError) as ex:
                if self.log:
                    self.log.warning(f"Error when reading/converting temperature value: {ex}")
            temps = [-1]
        return {
            "name": "temperature",
            "type": "REALNUM",
            "unit": "C",
            "value": str(reduce_fn(temps)),
        }

    def read_fan_sensor_value(self, fan_name):
        """
        This function will return the rpm value of the fan sensor.

        Arguments:
        fan_name -- Name prefix of the fan sensor in sensor_map (e.g. 'fan0').
        """
        for sensor_name, sensor_path in self.sensor_map.items():
            if sensor_name.startswith(fan_name):
                rpm = -1
                try:
                    rpm = int(self._read_sysfs_value(sensor_path))
                    if self.log:
                        self.log.debug(f"{sensor_name}: {rpm} RPM")
                except (ValueError, OSError) as ex:
                    if self.log:
                        self.log.warning(
                            f"Error occurred when getting {fan_name} speed value: {ex}"
                        )
                return {
                    "name": "cooling fan",
                    "type": "INTEGER",
                    "unit": "rpm",
                    "value": str(rpm),
                }
        if self.log:
            self.log.warning(f"HWMON subsystem sensor '{fan_name}' not found.")

    def read_raw_sensor_value(self, sensor_name):
        """
        This function will return the raw float value of the sensor.

        Arguments:
        sensor_name -- Sensor name in sensor_map.
        """
        raw_val = -1
        if sensor_name not in self.sensor_map:
            raise KeyError(f"{self.subsystem} subsystem sensor {sensor_name} not found!")
        try:
            raw_val = float(self._read_sysfs_value(self.sensor_map[sensor_name]))
        except (ValueError, OSError) as ex:
            if self.log:
                self.log.warning(f"Error when reading/converting sensor value: {ex}")
        return raw_val


def main():
    import argparse

    from usrp_mpm.mpmlog import DEBUG, get_main_logger

    """ Main function for testing this system utility stand-alone."""
    parser = argparse.ArgumentParser(description="Test HwmonTempSensors")
    parser.add_argument(
        "--device",
        choices=["x4xx", "n3xx", "e32x", "e31x"],
        required=True,
        help="Target device type",
    )
    args = parser.parse_args()

    DEVICE_FILTER = {
        "n3xx": {"OF_NAME": "embedded-controller"},
        "x4xx": {"OF_NAME": "cros-ec"},
        "e32x": {"OF_NAME": "embedded-controller"},
        "e31x_hwmon": {"OF_NAME": "temp"},
        "e31x_iio": {"OF_NAME": "adc"},
    }

    log = get_main_logger()
    log.setLevel(DEBUG)

    if "e31x" not in args.device:
        dev_filter = DEVICE_FILTER[args.device]
        # log.debug(f"Using dev_filter: {dev_filter} for device: {args.device}")
        sensors = HwmonTempSensors(log=log, dev_filter=dev_filter, sensor_list=["temp", "fan"])
        sensors.print_sensors()
    if args.device == "x4xx":
        time.sleep(5)
        log.debug(f"RFSoC: {sensors.read_thermal_sensor_value(['RFSoC'])}")
        time.sleep(5)
        log.debug(f"RFSoC: {sensors.read_thermal_sensor_value(['RFSoC'])}")
        time.sleep(5)
        log.debug(f"RFSoC: {sensors.read_thermal_sensor_value(['RFSoC'])}")
        log.debug(f"fan0: {sensors.read_fan_sensor_value('fan0')}")
        log.debug(f"fan1: {sensors.read_fan_sensor_value('fan1')}")
    elif args.device == "n3xx":
        log.debug(f"fan1: {sensors.read_fan_sensor_value('fan1')}")
        log.debug(f"fan2: {sensors.read_fan_sensor_value('fan2')}")
        log.debug(f"TMP431_Internal: {sensors.read_thermal_sensor_value(['TMP431_Internal'])}")
        log.debug(f"TMP431_Remote: {sensors.read_thermal_sensor_value(['TMP431_Remote'])}")
    elif args.device == "e32x":
        temp_sensor_list = [
            "TMP464_Internal",
            "TMP464_Remote_1",
            "TMP464_Remote_2",
            "TMP464_Remote_3",
            "TMP464_Remote_4",
        ]
        for sensor in temp_sensor_list:
            log.debug(f"{sensor}: {sensors.read_thermal_sensor_value([sensor])}")
        log.debug(f"fan1: {sensors.read_fan_sensor_value('fan1')}")
    elif args.device == "e31x":
        dev_filter = DEVICE_FILTER["e31x_hwmon"]
        sensors_hwmon = HwmonTempSensors(
            log=None, subsystem="hwmon", dev_filter=dev_filter, sensor_list=["temp", "fan"]
        )
        sensors_hwmon.print_sensors()
        temp_sensor_list = ["temp1_input"]
        for sensor in temp_sensor_list:
            log.debug(f"{sensor}: {sensors_hwmon.read_thermal_sensor_value([sensor])}")
        dev_filter = DEVICE_FILTER["e31x_iio"]
        sensors_iio = HwmonTempSensors(
            log=None, subsystem="iio", dev_filter=dev_filter, sensor_list=["temp"]
        )
        temp_sensor_list = ["in_temp0_raw", "in_temp0_offset", "in_temp0_scale"]
        raw_val = [sensors_iio.read_raw_sensor_value(sensor) for sensor in temp_sensor_list]
        temp = (raw_val[0] + raw_val[1]) * raw_val[2] / 1000
        log.debug(f"get_fpga_temp_sensor: {temp} C")
    else:
        log.debug(f"Unsupported device type: {args.device}")

    # log.debug(f"type {type(sensors)}")


if __name__ == "__main__":
    main()
