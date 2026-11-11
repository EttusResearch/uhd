# N200/N210 Getting Started Guides {#appnote_getting_started_n200_n210_getting_started_guides}

## End-of-Life (EOL)

<span style="color:#FF0000">**Please note that this product is now End-of-Life (EOL) and is no longer available for sale through Ettus Research. It is not recommended for use in new designs or in new projects.**</span>

## Kit Contents

* USRP N200/N210
* 1 Gigabit Ethernet Cable
* Power Supply
* 2 SMA-Bulkhead Cables
\image html app_notes/Product_n200.jpg width=250px
\image html app_notes/Product_n210.jpg width=250px

## Verify the Contents of Your Kit

Make sure that your kit contains all the items listed above. If any items are missing, please contact your sales agent or Ettus Research Technical support immediately.

## You Will Need

* A host computer with an available 1-GigE port

## Proper Care and Handling

All Ettus Research products are individually tested before shipment. The USRP™ is guaranteed to be functional at the time it is received by the customer. Improper use or handling of the USRP™ can easily cause the device to become non-functional. Listed below are some examples of actions which can prevent damage to the unit:

*Never allow metal objects to touch the circuit board while powered.
*Always properly terminate the transmit port with an antenna or 50Ω load.
*Always handle the board with proper anti-static methods.
*Never allow the board to directly or indirectly come into contact with any voltage spikes.
*Never allow any water, or condensing moisture, to come into contact with the boards.
*Always use caution with FPGA, firmware, or software modifications.
|  | Never apply more than -15 dBm of power into any RF input. |
|  | Always use at least 30dB attenuation if operating in loopback configuration |
\image html app_notes/Caution.png width=24px
\image html app_notes/Caution.png width=24px

## Assembly

The USRP N200/N210 and compatible RF daughterboards are shipped separately.  To operate the device you will need to install the RF daughterboards and supplied bulkhead cables.  This can be accomplished by removing the top plate of the USRP N200/N210, which is secured with two screws.  After installation, the daughterboards and cables should be secured with the hardware provided.  The device must be powered off when installing daughterboards to avoid potential damage. For detailed step-by-step instructions on assembling up your USRP N200/N210, see the USRP N Series Quick Start (Daughterboard Installation) page.

## Install and Setup the Software Tools on Your Host Computer

In order to use your Universal Software Radio Peripheral (USRP™), you must have the software tools correctly installed and configured on your host computer. A step-by-step guide for doing this is available at the Building and Installing the USRP Open-Source Toolchain (UHD and GNU Radio) on Linux, OS X and Windows Application Notes. Release 3.8.4 or later of the USRP Hardware Driver, UHD, is required. It is recommended to use the latest stable version of UHD that is available. 

If you have a USB stick with the Live SDR Environment installed on it, then you may boot your host computer from that. The LiveUSB SDR Environment does not require anything to be installed on your host computer, and contains a Linux-based environment with the UHD software and the GNU Radio framework already installed. More information about the Live SDR Environment is available at the Live SDR Environment Getting Started Guides page.

## Test and Verify the Operation of the USRP

Once the software tools are installed on the host computer, or using the Live SDR Environment, verify the correct operation of the USRP by running the utility programs on the host computer. More information is available at the Verifying the Operation of the USRP Using UHD and GNU Radio Application Note.
