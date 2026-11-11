# X440 {#appnote_hardware_x440}

## Notice

**When you receive a brand-new device, it is strongly recommended that you download the most recent filesystem image from the Ettus Research website and write it to the NI Ettus USRP X4x0. Instructions on downloading the latest filesystem image and writing it to the X4x0 are described in the [USRP X4x0 Getting Started Guide](https://kb.ettus.com/USRP_X410/X440_Getting_Started_Guide).**

**Note that if you are operating the device in Network Mode, then the versions of UHD running on the host computer and on the NI Ettus USRP X4x0 device must match.**

## Device Overview

### X440

The NI Ettus USRP X440 is the widest bandwidth USRP software defined radio device. It differs architecturally from most USRPs, utilizing a direct sampling architecture that provides balun-coupled access to the ADCs and DACs on the onboard Xilinx Zynq RFSoC. This makes it well suited to use as an intermediate frequency transceiver, connecting to external front ends for applications like satellite communications (SATCOM) prototyping, SATCOM ground station deployment, and mmWave or sub-THz 6G research. USRP X440 features high channel density – 8 Tx and 8 Rx channels per device – with phase coherency across channels by sharing sample clocks. Therefore, it is ideal for applications like direction finding and radar research and prototyping.  

## Key Features

### X440

\image html app_notes/X440.jpg width=500px

## Hardware Specifications

### X440

* Current Hardware Revision: Module revision D and Motherboard revision F
* Minimum version of UHD required: 4.5.0
* USRP X440 is covered by Export Administration Regulations (EAR) NS2. Refer to [US Department of Commerce](https://www.bis.doc.gov/) for details and country chart. 

https://www.ni.com/docs/en-US/bundle/ettus-usrp-x440-specs/page/specs.html
https://github.com/EttusResearch/uhd/releases/tag/v4.5.0.0

### Schematics

For detailed design files such as schematics and certain other more in-depth USRP documentation submit a request via the Support Request Manager.

## FPGA

### FPGA User Modifications

The Verilog code for the FPGA in the NI Ettus USRP X4x0 is open-source, and users are free to modify and customize it for their needs. However, certain modifications may result in either bricking the device, or even in physical damage to the unit. Specifically, changing the I/O interface of the FPGA in any way, or modifying the pin and timing constraint files, could result in physical damage to other components on the motherboard, external to the FPGA, and doing this will void the warranty. Also, even if the PCIe interface is not being used, you cannot remove or reassign these pins in the constraint file. The constraint files should not be modified. Please note that modifications to the FPGA are made at the risk of the user, and may not be covered by the warranty of the device.

## Interfaces and Connectivity

### Front Panel

#### X440

\image html app_notes/x440_front_panel.jpg width=500px

### Rear Panel

\image html app_notes/x440_back_panel.jpg width=500px

### Ref Clock - 10 MHz

An external 10 MHz reference clock may be used. The optimal signal is a square wave as created by the [OctoClock/CDDA-2990](https://kb.ettus.com/OctoClock_CDA-2990). The input signal power level of the reference clock must not exceed +15 dBm.

### PPS - Pulse Per Second

Using a PPS signal for timestamp synchronization requires a square wave signal (a typical PPS signal has a 20%-25% duty cycle) with a 5 Vpp amplitude. 

To test the PPS input, you can use the following tool from the UHD examples:

* `&lt;args&gt;` are device address arguments (optional if only one USRP device is on your machine)

    cd &lt;install-path&gt;/lib/uhd/examples ./test_pps_input –args=&lt;args&gt;

### Front Panel GPIO

* \ref x4x0gpio_fpanel "X4x0 front-panel GPIO"

#### Power on state

* https://kb.ettus.com/USRP_X410/X440_Getting_Started_Guide#Autoboot
* \ref x4xx_usage_rearpanelleds_power "X4xx rear-panel power LED"

## Accessories

For datasheet, drawings, pricing, and purchasing please search for the Part Number listed below via https://www.ni.com/en-us/search.html

* Dual 100 Gigabit Ethernet PCIe Interface Kit For Ettus USRP X4xx
** Part Number: 788216-01

* USRP X4xx Power Supply, 100-240VAC 50/60HZ 12VDC 24AMP
** Part Number: 788204-01

* QSFP28 To 4xSFP28 Breakout Cable, 1M
** Part Number: 788214-01

* QSFP28 Twinaxial Cable, 3M 
** Part Number: 788215-03

* USRP X4xx 19" Rack Mount Accessory, 1U, 2 USRP X4xx Devices, Shoulder to Shoulder 
** Part Number: 788147-01

* USRP X4xx Desktop Stack Accessory, Single USRP X4xx Device Fastened Buildup 
** Part Number: 788148-01

* USRP X4xx 19" Rack Mount Accessory, 1U, 1 USRP X4xx Device, w/Surrogate Extension 
** Part Number: 788149-01

* GPIO Communication Cable
** SHH19-H19-AUX Shielded Single-Ended Cable, 1M 
*** Part Number: 152629-01
** SHH19-H19-AUX Shielded Single-Ended Cable, 2M 
*** Part Number: 152629-02

* SCB-19 Noise Rejecting, Shielded Aux I/O Connector 
** Part Number: 782444-01

* Fan Replacement Cartridges
** USRP X4xx Fan Cartridge Accessory, Exhaust
*** Part Number: 788164-01
** USRP X4xx Fan Cartridge Accessory, Intake
*** Part Number: 788165-01

## 10 Gigabit Ethernet

**Recommended 10 Gigabit Ethernet Cards**
* Dual 10 Gigabit Ethernet Interface for Ettus USRP 
** [ni.com part number 788600-01](https://search.ni.com/nisearch/app/main/p/bot/no/ap/global/lang/en/pg/1/q/788600-01/)
* Intel X710-DA2
** [Intel® Ethernet Converged Network Adapter X710-DA2](http://ark.intel.com/products/83964/Intel-Ethernet-Converged-Network-Adapter-X710-DA2)
* Intel X710-DA4
** [Intel® Ethernet Converged Network Adapter X710-DA4](http://ark.intel.com/products/83965/Intel-Ethernet-Converged-Network-Adapter-X710-DA4)

## 100 Gigabit Ethernet

### X440

* Requires UHD 4.5 or later: https://github.com/EttusResearch/uhd/releases/tag/v4.5.0.0  
* 100GbE Streaming only supports Linux Hosts 

**Recommended 100 Gigabit Ethernet Cards**
* Mellanox/NVIDIA ConnectX-5 EX 100 GbE NIC (MCX516A-CDAT (PCIe Gen4 x16))

**Recommended 100 Gigabit Ethernet Cables**
* Mellanox/NVIDIA 3m QSFP28 MCP1600-C003E26N
** Shorter length variants also recommended

**Recommended Host PC**
* At least 32 CPU Cores
* At least 64 GB RAM
* Ubuntu 20.04 (5.13.0-44-generic)

** Validated Hardware and Software Configuration Examples **
* Ubuntu 20.04 (5.13.0-44-generic kernel), DPDK 20.11, with AMD Ryzen Threadripper 3960X 24-Core Processor - 48 CPU - 3.6 GHz CPU freq - 64 GB RAM. Mellanox/NVIDIA ConnectX-5 EX 100 GbE NIC (MCX516A-CDAT (PCIe Gen4 x16)). Mellanox/NVIDIA 3m QSFP28 MCP1600-C003E26N cables.

** Data Throughput Rates **

Testing was completed with the following conditions
* Hardware and Software Configurations listed above
* CPU configured for performance mode: https://kb.ettus.com/USRP_Host_Performance_Tuning_Tips_and_Tricks#CPU_Governor
* DPDK Setup: \ref page_dpdk "DPDK documentation" and https://kb.ettus.com/Getting_Started_with_DPDK_and_UHD#UHD_4.0
* Enabling Tx pause Frames on X4x0 for the SFP port(s) utilized for streaming: \ref transport_udp_linux "Linux UDP transport notes"
** `ethtool -A sfp0 tx on`
** `ethtool -A sfp1 tx on`
* uhd.conf: See \ref dpdk_nic_config "DPDK NIC configuration"

Executing [benchmark_rate](https://github.com/EttusResearch/uhd/blob/UHD-4.5/host/examples/benchmark_rate.cpp) over multiple iterations as well as over an extended continuous time period (>12 Hours) without data loss resulted in the following maximum rates and channel counts
* Usage of the `--priority` argument set to `high` in benchmark_rate which requires benchmark rate to be executed with root privileges via `sudo`
* Usage of single versus multiple threads in the benchmark_rate utility - controlled by using the `--multi_streamer` argument. Specifying this argument assigns one thread per channel being streamed.
* Utilizing the CG_400 and CG_1600 bitfile.

* CG_400 
** Dual Port DPDK 
*** 6 Rx \@ 500 MS/s 
*** 8 Rx \@ 400 MS/s 
*** 6 Tx \@ 500 MS/s 
*** 8 Tx \@ 450 MS/s 
*** 4 Rx + 4 Tx \@ 500 MS/s 
*** 8 Rx + 8 Tx \@ 250 MS/s 
* CG_1600 
** Dual Port DPDK 
*** 2 Rx \@ 1000 MS/s 
*** 2 Tx \@ 1800 MS/s 
*** 2 Rx + 2 Tx \@ 1000 MS/s 

All testing was done using dual 100GbE ports. For a single port, expect around half the number of channels as compared to the dual port equivalent configuration at the same streaming rate. 

## Guidance on SFP+ Adapters for Fiber Connectivity on NI Ettus USRP X4x0

Ettus Research currently offers direct-connect, copper cabling accessories for the NI Ettus USRP X4x0. However, it is also possible to use multi-mode fiber instead of copper connections for these devices. In this section, we will provide general guidance on the types of fiber adapters and cables that can be used with these products.

The NI Ettus USRP X4x0 is compatible with most brands of SFP+ fiber adapters. In some cases, other equipment in the systems such as 1/10/100 Gigabit Ethernet switches are only compatible with specific brands of SFP+ adapters and cables. As a general rule, we recommend checking compatibility with the switches and network cards in your system before purchasing an adapter.

Ettus Research does test the NI Ettus USRP X4x0 devices with the listed hardware as noted in the above section https://kb.ettus.com/X440#100_Gigabit_Ethernet

## Certifications

### RoHS

As of December 1st, 2010 all Ettus Research products are RoHS compliant unless otherwise noted. More information can be found at [http://ettus.com/legal/rohs-information](http://ettus.com/legal/rohs-information)

### China RoHS

**Management Methods for Controlling Pollution Caused by Electronic Information Products Regulation**

**Chinese Customers** 

National Instruments is in compliance with the Chinese policy on the Restriction of Hazardous Substances (RoHS) used in Electronic Information Products. For more information about the National Instruments China RoHS compliance, visit [ni.com/environment/rohs_china](http://www.ni.com/environment/rohs_china).

## Certificate / Letter of Volatility

Certifications will soon be findable on the [NI Product Certifications lookup tool](https://www.ni.com/en/support/documentation/product-certifications.html). 

[The Letter of Volatility Link.](https://www.ni.com/docs/en-US/bundle/ni-ettus-usrp-x440-lov/resource/ni-ettus-usrp-x440-lov.pdf)

## Downloads

[FPGA Resources](\ref page_fpga)

[UHD Stable Binaries](http://files.ettus.com/binaries/uhd_stable/)

[UHD Source Code on Github](https://github.com/EttusResearch/uhd)
