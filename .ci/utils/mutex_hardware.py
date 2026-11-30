"""mutex_hardware contains helper methods to acquire a lock on a device.

mutex_hardware uses redis to get a lock on hardware to prevent other Azure
Pipeline agents from use. It also provides helper functions to get devices
into a state where it can be used for testing.
"""

import argparse
import ipaddress
import os
import pathlib
import shlex
import socket
import subprocess
import sys
import time
import shutil

import labgrid
from fabric import Connection
from httpd import HTTPServer
from pottery import Redlock
from redis import Redis
from tftp import TFTPServer

bitfile_name = "usrp_{}_fpga_{}.bit"


class AcquiredPlace:
    """This class provides the default target from a given yaml configuration file.
    A context manager is used to automatically acquire and release the associated
    place. Instantiate the class using the 'with' statement as follows:

    with AcquiredPlace(config) as target:
        (...)
    """

    def __init__(self, config, force_release=False):
        self.config = config
        self.force_release = force_release
        self.env = labgrid.environment.Environment(self.config)

    def __enter__(self):
        """Acquire the place and return the target"""
        proc = subprocess.run(["labgrid-client", "-c", self.config, "acquire"])
        if (proc.returncode != 0) and self.force_release:
            proc = subprocess.run(["labgrid-client", "-c", self.config, "release", "--kick"])
            proc = subprocess.run(["labgrid-client", "-c", self.config, "acquire"])
        if proc.returncode != 0:
            sys.exit(proc.returncode)
        return self.env.get_target()

    def __exit__(self, *args):
        """Release the place"""
        subprocess.run(["labgrid-client", "-c", self.config, "release"])


def jtag_x3xx(dev_type, dev_model, jtag_server, jtag_serial, fpga_folder, fpga, redis_server):
    """Download the bitfile to the FPGA using jtag interface."""
    if dev_model not in ["x300", "x310"]:
        raise RuntimeError(f"{dev_type} not supported with jtag_x3xx")
    remote_working_dir = "pipeline_fpga"
    vivado_lab = shutil.which("vivado_lab")
    if vivado_lab is None:
        raise RuntimeError("vivado_lab is not available on PATH")

    vivado_program_jtag = (
        f"{shlex.quote(vivado_lab)} -mode batch "
        f"-source {remote_working_dir}/viv_hardware_utils.tcl "
        "-nolog -nojournal -tclargs program"
    )

    print("Waiting on jtag mutex for {}".format(jtag_server), flush=True)
    with Redlock(
        key="hw_jtag_{}".format(jtag_server), masters=redis_server, auto_release_time=1000 * 60 * 5
    ):
        print("Got jtag mutex for {}".format(jtag_server), flush=True)
        with Connection(host=jtag_server) as jtag_host:
            jtag_host.run("mkdir -p " + remote_working_dir)
            jtag_host.run("rm -rf {}/*".format(remote_working_dir))
            jtag_host.put(
                os.path.join(
                    pathlib.Path(__file__).parent.absolute(), "jtag/viv_hardware_utils.tcl"
                ),
                remote=remote_working_dir,
            )
            fpga_path = os.path.join(fpga_folder, bitfile_name.format(dev_model, fpga))
            jtag_host.put(fpga_path, remote=remote_working_dir)
            jtag_host.run(
                vivado_program_jtag
                + " "
                + os.path.join(remote_working_dir, os.path.basename(fpga_path))
                + " "
                + jtag_serial
            )
        print("Waiting 15 seconds for device to come back up and for Vivado to close", flush=True)
        time.sleep(15)


def forget_host_keys(*hosts):
    """Remove known_hosts entries for a freshly flashed device.

    The device generates a new SSH host key on every flash. Tests may connect
    via the short name, the FQDN or an IP address. Include the short names
    derived from FQDNs even when only an IP address was supplied.
    Otherwise OpenSSH refuses password/keyboard-interactive authentication
    even with StrictHostKeyChecking=no.
    """
    names = set()
    for host in filter(None, hosts):
        names.add(host)
        names.add(socket.getfqdn(host))
        try:
            for info in socket.getaddrinfo(host, None, flags=socket.AI_CANONNAME):
                names.update(filter(None, (info[3], info[4][0])))
        except socket.gaierror:
            pass
    for name in tuple(names):
        short_name, dot, _ = name.partition(".")
        if not short_name or not dot:
            continue
        try:
            ipaddress.ip_address(name)
        except ValueError:
            names.add(short_name)
    known_hosts_path = os.path.expanduser("~/.ssh/known_hosts")
    for name in sorted({name.lower() for name in names}):
        subprocess.run(["ssh-keygen", "-f", known_hosts_path, "-R", name], check=False)


def set_sfp_addrs(mgmt_addr, sfp_addrs):
    """Configure IP addresses of the SFP adapters."""
    with Connection(
        host=mgmt_addr,
        user="root",
        connect_kwargs={"password": "", "timeout": 120, "banner_timeout": 120, "auth_timeout": 120},
    ) as dut:
        for idx, sfp_addr in enumerate(sfp_addrs):
            dut.run(f"ip link set sfp{idx} down")
            dut.run(f"ip addr flush dev sfp{idx}")
            dut.run(f"ip addr add {sfp_addr}/24 dev sfp{idx}")
            dut.run(f"ip link set sfp{idx} up")
    time.sleep(30)


def flash_sdimage_sdmux(
    dev_model, sdimage_path, labgrid_device_yaml, mgmt_addr, sfp_addrs, force_release=False
):
    """Flash image using sdmux.

    This method uses an sdmux (https://linux-automation.com/en/products/usb-sd-mux.html)
    to reimage the sd card.
    """
    if dev_model not in ["n300", "n310", "n320", "n321"]:
        raise RuntimeError(f"{dev_model} not supported with sdimage_sdmux")

    with AcquiredPlace(labgrid_device_yaml, force_release) as target:

        cp_scu = target.get_driver(labgrid.protocol.ConsoleProtocol, name="scu_serial_driver")
        cp_linux = target.get_driver(labgrid.protocol.ConsoleProtocol, name="linux_serial_driver")

        print("Powering down DUT", flush=True)
        cp_scu.write("\napshutdown\n".encode())

        print("Switching SDMux to Host", flush=True)
        sdmux = target.get_driver(labgrid.driver.USBSDMuxDriver)
        sdmux.set_mode("host")

        print(f"Writing SDMux using {sdimage_path}", flush=True)
        massstore = target.get_driver(labgrid.driver.USBStorageDriver)
        # This uses bmaptool in --nobmap mode to write the sdimg,
        # since it automatically decompresses the image. Do not
        # include the .bmap file since it can cause corruption with mender.
        # See: https://github.com/mendersoftware/meta-mender/pull/1076
        massstore.write_image(sdimage_path, mode=labgrid.driver.usbstoragedriver.Mode.BMAPTOOL)
        time.sleep(30)

        print("Switching SDMux to DUT", flush=True)
        sdmux.set_mode("dut")
        time.sleep(30)

        print("Powering on DUT", flush=True)
        cp_scu.write("\npowerbtn\n".encode())

        try:
            cp_linux.expect("Enter 'noautoboot' to enter prompt without timeout", timeout=5)
        except Exception:
            # Sometimes it requires multiple powerbtn calls to turn on device
            print("Device didn't power on with first attempt. Trying again...")
            cp_scu.write("\npowerbtn\n".encode())
            cp_linux.expect("Enter 'noautoboot' to enter prompt without timeout", timeout=5)

        print("Waiting 2 minutes for device to boot", flush=True)
        time.sleep(120)
        cp_linux.write("\n".encode())
        cp_linux.expect("login:", timeout=5)
        forget_host_keys(mgmt_addr, *(sfp_addrs or []))

        if sfp_addrs:
            set_sfp_addrs(mgmt_addr, sfp_addrs)


def flash_sdimage_tftp(
    dev_model, sdimage_path, initramfs_path, labgrid_device_yaml, sfp_addrs, force_release=False
):
    """Flash image using tftp.

    This method uses tftp to boot the device into a small Linux envionment to
    write to the device's sd card. This method is used on the E320 since it has
    a hardware incompatibility with sdmuxes.
    """
    if dev_model not in ["e320"]:
        raise RuntimeError(f"{dev_model} not supported with sdimage_tftp")

    if dev_model == "e320":
        dev_ram_address = "0x20000000"
        dev_bootm_config = "conf@zynq-ni-${mboard}.dtb"

    with AcquiredPlace(labgrid_device_yaml, force_release) as target:

        cp_scu = target.get_driver(labgrid.protocol.ConsoleProtocol, name="scu_serial_driver")
        cp_linux = target.get_driver(labgrid.protocol.ConsoleProtocol, name="linux_serial_driver")

        print("Powering down DUT", flush=True)
        cp_scu.write("\napshutdown\n".encode())
        time.sleep(10)

        print("Powering on DUT", flush=True)
        cp_scu.write("\npowerbtn\n".encode())
        # Sometimes it requires multiple powerbtn calls to turn on device
        try:
            cp_linux.expect("Enter 'noautoboot' to enter prompt without timeout", timeout=5)
        except Exception:
            print("Device didn't power on with first attempt. Trying again...", flush=True)
            cp_scu.write("\npowerbtn\n".encode())
            cp_linux.expect("Enter 'noautoboot' to enter prompt without timeout", timeout=5)

        print("Attempting to get into uboot console", flush=True)
        cp_linux.write("noautoboot".encode())
        # Handle if the watchdog triggers
        try:
            cp_linux.expect("Enter 'noautoboot' to enter prompt without timeout", timeout=30)
            cp_linux.write("noautoboot".encode())
        except Exception:
            pass
        cp_linux.expect("uboot>")
        print("Waiting for NIC to come up", flush=True)
        time.sleep(10)
        cp_linux.write(f"setenv autoload no; dhcp;\n".encode())
        cp_linux.expect("DHCP client bound to address")
        expect_index, expect_before, expect_match, expect_after = cp_linux.expect(
            r"\b\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}\b"
        )
        mgmt_addr = expect_match[0].decode()
        print(f"Dev got IP Address {mgmt_addr}")

        with TFTPServer(initramfs_path, mgmt_addr) as server:
            time.sleep(10)
            cp_linux.expect("uboot>")
            cp_linux.write(f"setenv tftpdstp {server.port}\n".encode())
            cp_linux.expect("uboot>")
            print("TFTPing initramfs image", flush=True)
            cp_linux.write(
                f"tftpboot {dev_ram_address} {server.ip}:{os.path.basename(initramfs_path)}\n".encode()
            )
            cp_linux.expect("uboot>", timeout=120)
            print("Booting into initramfs", flush=True)
            cp_linux.write(f"bootm {dev_ram_address}#{dev_bootm_config}\n".encode())
            cp_linux.expect("mender login:", timeout=120)
            print("Logging into Linux", flush=True)
            cp_linux.write("root\n".encode())
            cp_linux.expect("mender:~#")
            print("Waiting for NIC to DHCP", flush=True)
            time.sleep(10)

        with HTTPServer(os.path.dirname(sdimage_path), mgmt_addr) as server:
            print(f"Writing SD Card using {sdimage_path}", flush=True)
            print("Running bmaptool... This will take awhile", flush=True)
            cp_linux.write(
                f"bmaptool copy --nobmap {server.get_url(os.path.basename(sdimage_path))} /dev/mmcblk0\n".encode()
            )
            cp_linux.expect("mender:~#", timeout=1800)
            cp_linux.write("echo bmaptool exit code: $?\n".encode())
            cp_linux.expect("bmaptool exit code: 0", timeout=10)
            time.sleep(10)
            print("Rebooting into new image from sd card", flush=True)
            cp_linux.write("reboot\n".encode())

        print("Waiting 2 minutes for device to boot", flush=True)
        time.sleep(120)
        cp_linux.expect("login:", timeout=30)
        forget_host_keys(mgmt_addr, *(sfp_addrs or []))

        if sfp_addrs:
            set_sfp_addrs(mgmt_addr, sfp_addrs)

        return mgmt_addr


def get_redis_server(args):
    """Return the Redis object from the given URL (args.redis_server) or None if no URL was provided."""
    if args.redis_server:
        print("Using redis server at {}".format(args.redis_server), flush=True)
        return {Redis.from_url("redis://{}:6379/0".format(args.redis_server))}
    else:
        return None


def main_mutexed(args):
    """Main entry point for mutex_hardware."""
    print("Waiting to acquire mutex for {}".format(args.dut_name), flush=True)
    print("ARGS: {}".format(args), flush=True)
    with Redlock(
        key=args.dut_name,
        masters=get_redis_server(args),
        auto_release_time=1000 * 60 * args.dut_timeout,
    ):
        print("Got mutex for {}".format(args.dut_name), flush=True)
        main(args)


def main(args):
    """Main entry point for mutex_hardware with aquired mutex."""
    dev_type = args.dev_type
    mgmt_addr = args.mgmt_addr
    sfp_addrs = args.sfp_addrs.split(",") if args.sfp_addrs else None

    if args.operation == "sdimage-sdmux":
        flash_sdimage_sdmux(
            args.dev_model,
            args.sdimage_path,
            args.labgrid_device_yaml,
            mgmt_addr,
            sfp_addrs,
            force_release=args.force_release,
        )

    if args.operation == "sdimage-tftp":
        mgmt_addr = flash_sdimage_tftp(
            args.dev_model,
            args.sdimage_path,
            args.initramfs_path,
            args.labgrid_device_yaml,
            sfp_addrs,
            force_release=args.force_release,
        )

    if args.fpgas:
        working_dir = os.getcwd()
        return_code = 0
        for fpga in args.fpgas.split(","):
            os.mkdir(os.path.join(working_dir, fpga))
            os.chdir(os.path.join(working_dir, fpga))

            if args.operation == "jtag-x3xx":
                jtag_x3xx(
                    dev_type,
                    args.dev_model,
                    args.jtag_server,
                    args.jtag_serial,
                    args.fpga_folder,
                    fpga,
                    get_redis_server(args),
                )

            if dev_type and dev_type in ["n3xx", "e3xx"]:
                subprocess.run(
                    shlex.split(
                        f"uhd_image_loader --args=mgmt_addr={mgmt_addr},type={dev_type},fpga={fpga}"
                    )
                )
                if sfp_addrs:
                    set_sfp_addrs(mgmt_addr, sfp_addrs)

            for command in args.test_commands:
                if args.working_dir:
                    result = subprocess.run(
                        shlex.split(command.format(fpga=fpga)), cwd=args.working_dir
                    )
                else:
                    result = subprocess.run(shlex.split(command.format(fpga=fpga)))
                if result.returncode != 0:
                    print(
                        "Command exited with return code {}".format(result.returncode), flush=True
                    )
                    print("Aborting execution (fpga={})".format(fpga), flush=True)
                    return_code = result.returncode
                    break
        sys.exit(return_code)
    else:
        return_code = 0
        for command in args.test_commands:
            if args.working_dir:
                result = subprocess.run(shlex.split(command), cwd=args.working_dir)
            else:
                result = subprocess.run(shlex.split(command))
            if result.returncode != 0:
                print("Command exited with return code {}".format(result.returncode), flush=True)
                print("Aborting execution", flush=True)
                return_code = result.returncode
                break
        sys.exit(return_code)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    group = parser.add_mutually_exclusive_group()
    # jtag_x3xx will flash the fpga for a given jtag_serial using
    # Vivado on jtag_server. It uses SSH to control jtag_server.
    # Provide fpga_path as a local path and it will be copied
    # to jtag_server.
    group.add_argument(
        "--jtag-x3xx", dest="operation", action="store_const", const="jtag-x3xx"
    )
    group.add_argument(
        "--sdimage-sdmux", dest="operation", action="store_const", const="sdimage-sdmux"
    )
    group.add_argument(
        "--sdimage-tftp", dest="operation", action="store_const", const="sdimage-tftp"
    )
    parser.add_argument("--dev-type", help="Device type")
    parser.add_argument("--dev-model", help="Device model")
    parser.add_argument("--sdimage-path", help="SD card image path")
    parser.add_argument("--initramfs-path", help="Initramfs image path")
    parser.add_argument("--labgrid-device-yaml", help="Labgrid device configuration path")
    parser.add_argument("--mgmt-addr", help="Management IP address")
    parser.add_argument("--jtag-server", help="JTAG server hostname")
    parser.add_argument("--jtag-serial", help="JTAG adapter serial number")
    parser.add_argument("--fpga-folder", help="Directory containing FPGA images")
    parser.add_argument("--sfp-addrs", help="Comma-delimited SFP IP addresses")
    parser.add_argument("--fpgas", help="Comma-delimited list of FPGA flavors to test")
    parser.add_argument("--dut-timeout", type=int, default=60, help="DUT mutex timeout in minutes")
    parser.add_argument(
        "--working-dir", type=str, help="Change working directory for commands to be run"
    )
    parser.add_argument(
        "--no-force-release",
        action="store_true",
        help="Don't force-release labgrid place if it was acquired before",
    )
    parser.add_argument("--redis-server", help="Redis server for mutex")
    parser.add_argument("--dut-name", required=True, help="Unique identifier for device under test")
    parser.add_argument(
        "--test-command", action="append", dest="test_commands", default=[],
        help="Shell command to run (repeat the option to run multiple commands)",
    )
    args = parser.parse_args()
    args.force_release = not args.no_force_release
    if args.operation in ("sdimage-sdmux", "sdimage-tftp") and not all(
        (args.dev_type, args.dev_model, args.sdimage_path, args.labgrid_device_yaml)
    ):
        parser.error("--dev-type, --dev-model, --sdimage-path, and --labgrid-device-yaml are required for SD image operations")
    if args.operation == "sdimage-sdmux" and not args.mgmt_addr:
        parser.error("--mgmt-addr is required with --sdimage-sdmux")
    if args.operation == "sdimage-tftp" and not args.initramfs_path:
        parser.error("--initramfs-path is required with --sdimage-tftp")
    if args.operation == "jtag-x3xx" and not all(
        (args.dev_type, args.dev_model, args.jtag_server, args.jtag_serial, args.fpga_folder)
    ):
        parser.error("--dev-type, --dev-model, --jtag-server, --jtag-serial, and --fpga-folder are required with --jtag-x3xx")
    if args.fpgas and not args.test_commands:
        parser.error("at least one --test-command is required with --fpgas")
    if not args.fpgas and not args.test_commands:
        parser.error("at least one --test-command is required")
    if args.redis_server:
        main_mutexed(args)
    else:
        main(args)
