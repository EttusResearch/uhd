# WBX {#appnote_hardware_wbx}

## Device Overview

The WBX is a wide bandwidth transceiver that provides up to 100 mW of output power and a noise figure of 5 dB. The LO's for the receive and transmit chains operate independently. The WBX daughterboard is supported by the USRP Hardware Driver™ (UHD) software API for seamless integration into existing applications.

The WBX provides phase coherent operation, although with a 180-degree ambiguity, which must be calibrated out in the application. For phase-coherent applications, Ettus Research recommends the SBX with the N200/N210 or the SBX or UBX with the X300/X310.

## Key Features

\image html app_notes/Product_wbx_40.jpg width=250px
\image html app_notes/Product_wbx_120.jpg width=250px

## Daughterboard Specifications

### Features

* 2 quadrature frontends (1 transmit, 1 receive)
** Defaults to direct conversion
** Can be used in low IF mode through lo_offset with uhd::tune_request_t
* Independent receive and transmit LO's and synthesizers
** Allows for full-duplex operation on different transmit and receive frequencies
** Can be set to use Integer-N tuning for better spur performance with uhd::tune_request_t

### Antennas

Transmit: **TX/RX**

Receive: **TX/RX** or **RX2**
* **Frontend 0:** Complex baseband signal for selected antenna
* **Note:** The user may set the receive antenna to be TX/RX or RX2. However, when using a WBX board in full-duplex mode, the receive antenna will always be set to RX2, regardless of the settings.

### Gains

* Transmit Gains: **PGA0**, Range: 0-31.5dB
* Receive Gains: **PGA0**, Range: 0-31.5dB

### Bandwidths

* WBX: 40 MHz, RX & TX
* WBX-120: 120 MHz, RX & TX

### Sensors

* **lo_locked:** boolean for LO lock state

## RF Specifications

### Freq Range

* 50MHz - 2.2GHz

### Noise Figure

* 2 - 4 dB \@ (50MHz ~ 1.2GHz) 
* 4 - 8 dB \@ (1.2GHz ~ 2.2GHz)

### RX IIP3 (Max)

* 10 - 18 dBm

### RX IQ Imbalance

* -30 dBc

### TX Power (Max)

* 18 - 20 dBm \@ (50MHz ~ 1.4 GHz) 
* 12 - 18dBm \@ (1.4GHz ~ 2.2 GHz)

### TX OIP3

* 30 - 32 dBm \@ (50MHz ~ 800MHz) 
* 25 - 30 dBm \@ (800MHz ~ 2.2GHz)

### TX IQ Imbalance

* -30 dBc \@ (50MHz ~ 1.9GHz) 
*- 24 dBc \@ (1.9GHz ~ 2.2GHz)

### Input/Output Impedance

* All RF Ports are matched to 50 Ohm with -10dB or better return loss generally. Detailed test is pending.

### Input Power Levels

* The maximum input power for the WBX is -15 dBm.

## RF Performance Data

* [WBX without UHD Corrections](http://files.ettus.com/performance_data/wbx/WBX-without-UHD-corrections.pdf)

## Hardware Specifications

* Ettus Research recommends to always use the latest stable version of UHD

### WBX-40

* Current Hardware Revision: 1
* Minimum version of UHD required: 3.8.0

### WBX-120

* Current Hardware Revision: 1
* Minimum version of UHD required: 3.8.0

## Environmental Specifications

### Operating Temperature Range

* 0-40 °C

### Operating Humidity Range

* 10% to 90% non-condensing

## USRP Compatibility

### WBX-40

* N or X Series

### WBX-120

* X Series only

## Phase Synchronization

The WBX daughterboard is capable of phase-synchronous operation, but with a with a 180-degree ambiguity, which must be calibrated out in the user application. The SBX, UBX, TwinRX daughterboards are recommended for phase-coherent applications.

## Schematics

For detailed design files such as schematics and certain other more in-depth USRP documentation submit a request via the Support Request Manager.

## Key Component Datasheets

| Part Number | Description | Schematic ID (Page) |
| --- | --- | --- |
| [ADA4937](http://www.analog.com/media/en/technical-documentation/data-sheets/ADA4937-1_4937-2.pdf) | Ultralow Distortion Differential ADC Driver | U304 (2) |
| [ADP3336](http://www.analog.com/media/en/technical-documentation/data-sheets/ADP3336.pdf) | High Accuracy Ultralow IQ, 500 mA anyCAP® Adjustable Low Dropout Regulator | U306, U308 (2); U503, U505 (4) |
| [ADL5387](http://www.analog.com/media/en/technical-documentation/evaluation-documentation/ADL5387.pdf) | 50 MHz to 2 GHz Quadrature Demodulator | U307 (2) |
| [ADL5385](http://www.analog.com/media/en/technical-documentation/data-sheets/ADL5385.pdf) | 50 MHz to 2200 MHz Quadrature Modulator | U501 (4,5) |
| [ADF4350](http://www.analog.com/media/en/technical-documentation/data-sheets/ADF4350.pdf) / [ADF4351](http://www.analog.com/media/en/technical-documentation/data-sheets/ADF4351.pdf) | Wideband Synthesizer with Integrated VCO | U201 (3); U401 (5) |
| [HMC472LP4](http://media.digikey.com/pdf/Data%20Sheets/Analog%20Devices%20PDFs/HMC472LP4.pdf) | Attenuator | U302 (2); U504 (4,5) |
| [MGA82563](http://www.avagotech.com/docs/AV02-1985EN) | Amplifier | U313 (2) |
| [24LC024](http://ww1.microchip.com/downloads/en/DeviceDoc/21210G.pdf) | EEPROM | U202 (3); U403 (5) |
| [GVA−84+](https://www.minicircuits.com/pdfs/GVA-84+.pdf) | Amplifier | U502 (4) |

## Mechanical Information

### Drawings

* TODO: media link `cu ettus-wbx-cca.pdf`

## RF Connectors

* The WBX daughterboard features female MCX connectors for both the TX/RX and RX2 connectors.

## Certifications

### RoHS

As of December 1st, 2010 all Ettus Research products are RoHS compliant unless otherwise noted. More information can be found at [http://ettus.com/legal/rohs-information](http://ettus.com/legal/rohs-information)

### China RoHS

**Management Methods for Controlling Pollution Caused by Electronic Information Products Regulation**

**Chinese Customers** 

National Instruments is in compliance with the Chinese policy on the Restriction of Hazardous Substances (RoHS) used in Electronic Information Products. For more information about the National Instruments China RoHS compliance, visit [ni.com/environment/rohs_china](http://www.ni.com/environment/rohs_china).

## Certificate of Volatility

### WBX-40/WBX-120

* TODO: media link `volatility UBX CBX WBX SBX r1 1.pdf`

## Downloads

[FPGA Resources](\ref page_fpga)

[UHD Stable Binaries](http://files.ettus.com/binaries/uhd_stable/)

[UHD Source Code on Github](https://github.com/EttusResearch/uhd)
