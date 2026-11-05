# X420 RFNoC Image Core Cocotb Testbench

This testbench defaults to the generated X420 `CG_1000` RFNoC image core and its `eth_ipv4_internal`
interface. Cocotb sends and receives UDP datagrams on `127.0.0.1:49153`; the testbench converts them
to and from the 64-bit host-DMA AXI stream connected to `eth_ipv4_internal`.

The workflow builds UHD and the MPM simulator, starts MPM and Cocotb, and runs the selected test.
MPM is required whenever UHD host tools need to discover or control the simulated device.

## How the simulation is connected

- `rfnoc_image_core_tb.sv` supplies the generated `rfnoc_image_core`, clock generators, reset, and
  simple models/tie-offs for board interfaces that are not exercised by this test.
- `rfnoc_ta_x4xx_eth_stub.sv` replaces the physical X4xx Ethernet transport adapter. The simulated
  path under test is `eth_ipv4_internal` and its host-DMA interface.
- Cocotb bridges application-generated UDP CHDR traffic to and from the host-DMA interface. It wraps
  incoming CHDR packets in Ethernet/IPv4/UDP bytes addressed to the simulated internal Ethernet
  interface, drives those bytes over the 64-bit host-DMA input, and returns any CHDR traffic
  produced by the simulated fabric to the application.
- The MPM simulator is required for UHD host tools to discover and communicate with the simulated
  X420. It provides management/RPC and device-discovery services, separately from the HDL data path.
  The simulator selects the X420 hardware preset with the runtime argument `preset=X420` and must
  run with `UHD_SIM_EXTERNAL_CHDR=1` so it does not claim the CHDR UDP socket on port 49153
- Cocotb owns that socket. The standalone Cocotb/UDP datapath test can run without MPM, but UHD host
  discovery cannot.
- `run_mpm_cocotb_probe.py` starts MPM, Cocotb, and the selected application, then
  shuts them down when it exits. MPM reports UHD's built-in debug-dboard PID, so UHD skips HBX/FBX
  initialization and uses its no-op debug dboard. No physical daughterboard GPIO is connected;
- The image core uses a 512-bit CHDR interface. Its simulated clocks and simplified
  radio/physical-I/O connections mean this test focuses on the internal Ethernet/DMA-to-image-core
  path; it is not a complete X420 hardware or RF simulation.

## Waveforms

The Questa run captures the signals listed in `qwave_signals.txt` to
`qwave.db`. Edit that file to select signals.
Run `visualizer -designfile design.bin -wavefile qwave.db` to view the captured waveforms.

## Prerequisites

- Ubuntu 24.04 is recommended. The UHD/MPM simulator build needs a newer CMake
  and `protoc` than Ubuntu 22.04 provides, together with the UHD build
  dependencies listed in the UHD build instructions.
- The generated X420 image-core build files under
  `fpga/usrp3/top/x400/build-usrp_x420_fpga_CG_1000/`. If they are missing or
  the image-core YAML has changed, generate them with `rfnoc_image_builder`
  (available on `PATH`) from the X400 top directory:

  ```sh
  cd /path/to/uhddev/fpga/usrp3/top/x400
  rfnoc_image_builder -y x420_CG_1000_rfnoc_image_core.yml -G
  ```

  `-G` generates the HDL and build files without building an FPGA bitfile.
  The YAML sets `image_core_name` to `usrp_x420_fpga_CG_1000`, so running this
  command from `top/x400` creates the default directory used by this testbench.
  Regenerate after changing either the YAML or an RFNoC image-builder template.
  `make` consumes the generated `Makefile.inc` and `rfnoc_image_core.sv`; it
  does not generate the image core.
- Xilinx Vivado 2025.2 and Questa/ModelSim 2025.3 installed. Source
  `fpga/usrp3/top/x400/setupenv.sh` to set up their environment and add the
  Vivado and simulator tools to `PATH`.
- The compiled Vivado simulation libraries. After `source
  fpga/usrp3/top/x400/setupenv.sh`, the Makefile uses the `MODELSIM_INI`
  environment variable for both HDL compilation and simulation. This variable
  must be set; `make` reports an error otherwise.
- Python with the UHD, MPM, and Cocotb packages available in the environment
  used to build UHD and run `make`; install steps are described below.

### Install Python packages

MPM imports `systemd`, and building `systemd-python` needs the systemd
development headers and `pkg-config`. On Ubuntu, install them first:

```sh
sudo apt-get install libsystemd-dev pkg-config
```

Activate the Python environment that will be used to build UHD and run `make`,
then install the UHD requirements, the MPM simulator dependencies, and Cocotb
into that same environment from the repository root:

```sh
python3 -m pip install -r host/python/requirements.txt \
    grpcio grpcio-tools gevent pyudev pyroute2 six netaddr systemd-python cocotb
cocotb-config --version
```

`host/python/requirements.txt` pins NumPy below 2.0, which the UHD Python
examples require.

The version command should succeed, and `cocotb-config` must come from the
same Python environment as `python3`. Installing the packages in a different
Python environment will not make them available to the testbench.

## Run the full MPM/Cocotb/UHD workflow

From a fresh Bash console at the repository root, build and install UHD with
simulator support and the MPM simulator, then run the orchestrator:

```sh
cd /path/to/uhddev
source fpga/usrp3/sim/rfnoc/rfnoc_image_core_tb/buildUhd.sh
export UHD_TIMEOUT_MULTIPLIER=100
python3 fpga/usrp3/sim/rfnoc/rfnoc_image_core_tb/run_mpm_cocotb_probe.py \
    --test rx_to_file
```

`buildUhd.sh` is a build-and-environment helper, not just an environment
setup script. It installs the tools under `$UHD_SIM_PREFIX` (by default
`$HOME/uhd/uhddev`) and exports the paths needed to run them. It uses
`python3` from the active virtual environment when available, otherwise
`python3` from `PATH`, and checks that the required MPM Python packages are
installed for that interpreter.
Sourcing the helper runs the build/install steps again; allow for that build
time when using it in a fresh shell. Install the Python packages into the
environment the testbench will use, as described above.

UHD scales selected internal timeout defaults using the
`UHD_TIMEOUT_MULTIPLIER` environment variable. Set it to a positive, finite
number such as `100` to accommodate slower simulation. This scales the RFNoC
control-port default from 1 to 100 seconds, management send/receive transactions
from 0.1 to 10 seconds, and the internal `MultiUSRP.recv_num_samps` receive loop
from 0.1 to 10 seconds. Invalid values raise an error.

Unset the variable or set it to `1` to retain the normal defaults. This only
affects timeouts obtained through `get_default_timeout()`; it does not scale
every UHD timeout or explicitly supplied timeout values.

The orchestrator defaults `UHD_TIMEOUT_MULTIPLIER` to `100` for every UHD
application it launches. If the variable is already set, it preserves that
value; set it before running the orchestrator to choose another multiplier.

The orchestrator supports these test cases:

- `uhd_usrp_probe` — runs the C++ UHD probe against the simulated X420.
- `rx_to_file` — captures Radio 1 samples and checks the generated 1 MHz tone.
- `tx_waveforms` — streams a host-generated 1 MHz tone, captures Radio 0 TX, and
  checks the captured tone.

Select a case with `--test <name>`; the default is `tx_waveforms`.

Per-process logs are written to
`fpga/usrp3/sim/rfnoc/rfnoc_image_core_tb/orchestration_logs/` by default.
The run verifies UHD discovery, control, and the selected RFNoC stream path.

## Run individual components

### Start MPM and Cocotb for an application

Open three Bash consoles. MPM provides the simulated device's management and
discovery services; Cocotb owns the external CHDR data socket.

In **console 1**, build/install the UHD tools and MPM simulator, then start MPM:

```sh
cd /path/to/uhddev
source fpga/usrp3/sim/rfnoc/rfnoc_image_core_tb/buildUhd.sh
UHD_SIM_EXTERNAL_CHDR=1 usrp_hwd.py --no-logbuf \
    --default-args "preset=X420"
```

In **console 2**, start the HDL testbench:

```sh
cd /path/to/uhddev/fpga/usrp3/sim/rfnoc/rfnoc_image_core_tb
source ../../../top/x400/setupenv.sh
make
```

The testbench build defines `UHD_SIMULATION`, which enables the stream
endpoint's short flush timeout for simulation. FPGA builds do not define this
macro and retain the normal hardware timeout.

The CHDR bridge listens only on IPv4 loopback (`127.0.0.1:49153`) for local
applications. The port matches the one advertised by MPM. The bridge times out
after 300 seconds without an incoming datagram.

In **console 3**, run the application under test, for example:

```sh
UHD_TIMEOUT_MULTIPLIER=100 \
python3 /path/to/uhddev/host/examples/python/rx_to_file.py \
    --args type=x4xx,addr=127.0.0.1 --output-file /tmp/radio1_rx.npy \
    --freq 2.4e9 --rate 1.25e9 --duration 6.4e-6 --channels 1 --numpy
```

The `UHD_TIMEOUT_MULTIPLIER` setting enables the longer internal simulation timeouts
for this application.

The application must run in an environment where it can find the UHD
installation. `buildUhd.sh` exports the needed paths in the shell where it is
sourced. MPM must use `UHD_SIM_EXTERNAL_CHDR=1` so Cocotb can own the CHDR data
socket. Run the application while MPM and Cocotb are active; this testbench is
intended to observe application traffic, not to inject individual CHDR
datagrams manually.

When the application exits, stop Cocotb cleanly from another console:

```sh
cd /path/to/uhddev/fpga/usrp3/sim/rfnoc/rfnoc_image_core_tb
python3 shutdown_testbench.py
```

The testbench can also be run without MPM when testing the HDL path from a
non-UHD application. In that case, start Cocotb using console 2 above and run
the application against its UDP endpoint.
