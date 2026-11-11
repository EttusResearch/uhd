# N200/N210 {#appnote_hardware_n200_n210}

## End-of-Life (EOL)

<span style="color:#FF0000">**Please note that this product is now End-of-Life (EOL) and is no longer available for sale through Ettus Research. It is not recommended for use in new designs or in new projects.**</span>

## Device Overview

The USRP Network Series offers high-bandwidth, high-dynamic range processing capability. The Gigabit Ethernet interface of the USRP Network Series allows high-speed streaming capability up to 50 MS/s in both directions (8-bit samples). These features, combined with plug-and-play MIMO capability make the USRP Network an ideal candidate for software defined radio systems with demanding performance requirements.

## Key Features

### N200

\image html app_notes/Product_n200.jpg width=250px

### N210

\image html app_notes/Product_n210.jpg width=250px

## Compatible Daughterboards

* SBX-40
* UBX-40
* WBX-40
* CBX-40
* LFRX / LFTX
* BasicRX / BasicTX
* DBSRX2 (EOL)
* RFX Series (EOL)
* TVRX2 (EOL)

## RF Specifications

### RF Performance Data (with WBX)

* SSB/LO Suppression -35/50 dBc
* Phase Noise 1.8 GHz 10kHz -80 dBc/Hz
* Phase Noise 1.8 GHz 100kHz -100 dBc/Hz
* Phase Noise 1.8 GHz 1MHz -137 dBc/Hz
* Power Output 15 dBm
* IIP3 (\@ typ NF) 0 dBm
* Typical Noise Figure 5 dB

## Hardware Specifications

* Ettus Research recommends to always use the latest stable version of UHD

### N200

* Current Hardware Revision: 4
* Minimum version of UHD required: 3.8.0

### N210

* Current Hardware Revision: 4
* Minimum version of UHD required: 3.8.0

## Physical Specifications

### Dimensions

22 x 16 x 5 cm

### Weight

1.2 kg

### Drawings

* [Download cu usrp-n2x0 motherboard.pdf](cu_usrp-n2x0_motherboard.pdf)
* [Download cu ettus-usrp-n2x0.pdf](cu_ettus-usrp-n2x0.pdf)

### CAD/STP Models

#### N2xx

* TODO: media link `cu usrp-n2x0 motherboard.stp.gz`

#### N2xx Enclosure

* TODO: media link `cu ettus-usrp-n2x0.stp.gz`

## Environmental Specifications

### Operating Temperature Range

* N200/N210: 25 °C

### Operating Humidity Range

* 10% to 90% non-condensing

## Schematics

For detailed design files such as schematics and certain other more in-depth USRP documentation submit a request via the Support Request Manager.

## Key Component Datasheets

| Part Number | Description | Schematic ID (Page) |
| --- | --- | --- |
| [AD9777](http://www.analog.com/media/en/technical-documentation/data-sheets/AD9777.pdf) | Dual Channel, 16-Bit DAC | U3 (1) |
| [ADS62P4X](http://www.ti.com/lit/ds/symlink/ads62p45.pdf) | Dual Channel, 14-Bit ADC | U2 (1) |
| [XC3SD3400AFG676](http://www.xilinx.com/support/documentation/data_sheets/ds529.pdf) | FPGA | U1 (2,8,9,10,11,12) |
| [AD9510](http://www.analog.com/media/en/technical-documentation/data-sheets/AD9510.pdf) | Clock Distribution IC | U9 (4) |
| [ET1011C2](http://download.siliconexpert.com/pdfs/2008/04/26/isys/lsi/ds06-161gphy_et1011c_09-28-2007.pdf) | Gigabit Ethernet Transceiver | U12 (6) |
| [CY7C1354C](http://www.cypress.com/file/43236/download) | Pipelined SRAM | U19 (7) |
| [MAX232](http://www.ti.com/lit/ds/symlink/max232.pdf) | Drivers/Receiver | U25 (10) |

## FPGA

* Utilization statistics are subject to change between UHD releases. This information is current as of UHD 3.9.4 and was taken directly from Xilinx Vivado 2014.4.

### N200

```
Device utilization summary:
---------------------------

Selected Device : 3sd1800afg676-5

 Number of Slices:                    18356  out of  16640   110% (*)
 Number of Slice Flip Flops:          20466  out of  33280    61%
 Number of 4 input LUTs:              32968  out of  33280    99%
    Number used as logic:             28511
    Number used as Shift registers:    3945
    Number used as RAMs:                512
 Number of IOs:                         338
 Number of bonded IOBs:                 331  out of    519    63%
    IOB Flip Flops:                     342
 Number of BRAMs:                        41  out of     84    48%
 Number of GCLKs:                         6  out of     24    25%
 Number of DCMs:                          1  out of      8    12%
 Number of DSP48s:                       31  out of     84    36%
```

### N210

```
Device utilization summary:
---------------------------

Selected Device : 3sd3400afg676-5

 Number of Slices:                    18349  out of  23872    76%
 Number of Slice Flip Flops:          20475  out of  47744    42%
 Number of 4 input LUTs:              32986  out of  47744    69%
    Number used as logic:             28529
    Number used as Shift registers:    3945
    Number used as RAMs:                512
 Number of IOs:                         338
 Number of bonded IOBs:                 331  out of    469    70%
    IOB Flip Flops:                     342
 Number of BRAMs:                        41  out of    126    32%
 Number of GCLKs:                         6  out of     24    25%
 Number of DCMs:                          1  out of      8    12%
 Number of DSP48s:                       31  out of    126    24%

```

## Interfaces and Connectivity

### N200/N210

* Gigabit Ethernet

## Certifications

### RoHS

As of December 1st, 2010 all Ettus Research products are RoHS compliant unless otherwise noted. More information can be found at [http://ettus.com/legal/rohs-information](http://ettus.com/legal/rohs-information)

### China RoHS

**Management Methods for Controlling Pollution Caused by Electronic Information Products Regulation**

**Chinese Customers** 

National Instruments is in compliance with the Chinese policy on the Restriction of Hazardous Substances (RoHS) used in Electronic Information Products. For more information about the National Instruments China RoHS compliance, visit [ni.com/environment/rohs_china](http://www.ni.com/environment/rohs_china).

## Letter of Volatility

Found on the [NI Product Certifications lookup tool](https://www.ni.com/en/support/documentation/product-certifications.html) [here](https://www.ni.com/pdf/manuals/377355a.pdf).

## Recovering the N200/N210

For a detailed guide to recovering the N200/N210, please see the N200/N210 Device Recovery application note.

## Downloads

[FPGA Resources](\ref page_fpga)

[UHD Stable Binaries](https://files.ettus.com/binaries/uhd_stable/)

[UHD Source Code on Github](https://github.com/EttusResearch/uhd)
