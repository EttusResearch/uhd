#
# Copyright 2025 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""
System Information Gathering Module

Collects system information at test start (temperature, uptime, boot time, etc.)
for detecting device reboots during testing.
"""

import os
import platform
import socket
from datetime import datetime
from pathlib import Path
from xml.dom import minidom
from xml.etree.ElementTree import Element, SubElement, tostring

try:
    import psutil
except ImportError:
    psutil = None


def gather_sys_info():
    """Collect system information and return as dictionary."""
    info = {
        "timestamp": datetime.now().isoformat(),
        "hostname": get_hostname(),
        "platform": get_platform_info(),
        "cpu": get_cpu_info(),
        "memory": get_memory_info(),
        "temperature": get_temperature_info(),
        "uptime": get_uptime_info(),
        "boot_time": get_boot_time(),
    }
    return info


def save_sys_info_xml(info, output_path):
    """Save system information as a JUnit XML artifact."""
    testsuites = Element("testsuites")
    testsuites.set("name", "SystemInformation")
    testsuites.set("tests", "1")
    testsuites.set("failures", "0")
    testsuites.set("errors", "0")

    testsuite = SubElement(testsuites, "testsuite")
    testsuite.set("name", "HostSystemInformation")
    testsuite.set("tests", "1")
    testsuite.set("failures", "0")
    testsuite.set("errors", "0")
    testsuite.set("time", "0")
    testsuite.set("timestamp", str(info.get("timestamp", "")))
    testsuite.set("hostname", str(info.get("hostname", {}).get("hostname", "unknown")))

    properties = SubElement(testsuite, "properties")
    for category in ["hostname", "platform", "cpu", "memory", "temperature", "uptime"]:
        data = info.get(category, {})
        if isinstance(data, dict):
            for key, value in data.items():
                prop = SubElement(properties, "property")
                prop.set("name", f"{category}.{key}")
                prop.set("value", str(value))

    if info.get("boot_time"):
        boot_prop = SubElement(properties, "property")
        boot_prop.set("name", "boot_time")
        boot_prop.set("value", str(info["boot_time"]))

    testcase = SubElement(testsuite, "testcase")
    testcase.set("name", "host_system_info_at_test_start")
    testcase.set("classname", "SystemInformation")
    testcase.set("time", "0")

    xml_content = tostring(testsuites, encoding="unicode")
    try:
        dom = minidom.parseString(xml_content)
        xml_content = dom.toprettyxml(indent="  ")
    except Exception:
        pass

    Path(output_path).write_text(xml_content, encoding="utf-8")


def get_hostname():
    """Get hostname and IP address."""
    try:
        hostname = socket.gethostname()
        ip_addr = socket.gethostbyname(hostname)
        return {"hostname": hostname, "ip_address": ip_addr}
    except Exception as e:
        return {"error": str(e)}


def get_platform_info():
    """Get platform and OS information."""
    return {
        "system": platform.system(),
        "release": platform.release(),
        "version": platform.version(),
        "machine": platform.machine(),
    }


def get_cpu_info():
    """Get CPU information."""
    try:
        if psutil:
            return {
                "physical_cores": psutil.cpu_count(logical=False),
                "logical_cores": psutil.cpu_count(logical=True),
                "cpu_percent": psutil.cpu_percent(interval=1),
            }
        else:
            return {"logical_cores": os.cpu_count()}
    except Exception as e:
        return {"error": str(e)}


def get_memory_info():
    """Get memory information."""
    try:
        if psutil:
            mem = psutil.virtual_memory()
            return {
                "total_gb": round(mem.total / (1024**3), 2),
                "available_gb": round(mem.available / (1024**3), 2),
                "used_gb": round(mem.used / (1024**3), 2),
                "percent_used": mem.percent,
            }
        else:
            return {"status": "psutil not available"}
    except Exception as e:
        return {"error": str(e)}


def get_temperature_info():
    """Get CPU/system temperature information."""
    temps = {}

    # Try psutil sensors
    if psutil:
        try:
            temps_psutil = psutil.sensors_temperatures()
            if temps_psutil:
                for name, entries in temps_psutil.items():
                    temps[name] = [
                        {
                            "label": entry.label or "unknown",
                            "current": round(entry.current, 2),
                        }
                        for entry in entries
                    ]
        except Exception:
            pass

    if not temps:
        temps["status"] = "Temperature sensors not available"

    return temps


def get_uptime_info():
    """Get system uptime and boot time."""
    try:
        if psutil:
            boot_time_ts = psutil.boot_time()
            uptime_seconds = datetime.now().timestamp() - boot_time_ts
            return {
                "uptime_seconds": int(uptime_seconds),
                "uptime_hours": round(uptime_seconds / 3600, 2),
                "uptime_days": round(uptime_seconds / 86400, 2),
            }
        else:
            return {"status": "psutil not available"}
    except Exception as e:
        return {"error": str(e)}


def get_boot_time():
    """Get last boot time - critical for reboot detection."""
    try:
        if psutil:
            boot_time_ts = psutil.boot_time()
            boot_time = datetime.fromtimestamp(boot_time_ts)
            return boot_time.isoformat()
        else:
            return None
    except Exception as e:
        return {"error": str(e)}
