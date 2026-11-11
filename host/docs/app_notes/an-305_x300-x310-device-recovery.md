# AN-305: X300/X310 Device Recovery {#appnote_an_305_x300_x310_device_recovery}

## Application Note Information

**AN-305** by Neel Pandeya, Michael Dickens and Siddhant Dhawan

## Overview

This application note covers the process of recovering the USRP X300/X310 by flashing the FPGA image via the JTAG interface.

Note: This guide is written for Linux only. In theory it can be made to work on any OS that supports Xilinx Vivado.

## Manual

For reference, please refer to the [user manual page for the X300/X310](page_usrp_x3x0.html)

## Required Tools

- Host computer
    - USB 2.0 or USB 3.0 port
    - 1 GbE or 10 GbE network interface card (NIC)
    - Supports installation of Xilinx Vivado Lab
    - Supports installation of UHD

- Connections from the host computer to the X3x0 USRP
    - USB 2.0 cable
    - One of the following, depending on the host computer's NIC:
        - SFP+ to RJ45 adapter and Ethernet cable
        - SFP+ direct-attach copper (DAC) cable

## Prerequisites

This guide assumes you have a Linux-based host computer that supports Xilinx Vivado, with UHD installed into the default prefix `/usr/local`; for example we are using Ubuntu Linux and installed UHD from source using the default `CMAKE_INSTALL_PREFIX`. If you do not have UHD installed, please install it, for example via the Building and Installing the USRP Open-Source Toolchain (UHD and GNU Radio) on Linux Application Note.

We recommend using an X310 FPGA image provided by the host computer's UHD install, so that their versions match up. During runtime, UHD checks its version against that of all target USRPs' FPGA versions, and if they are too different then UHD prints a note about the mismatch and errors out.

There are circumstances where using different versions for the host UHD and FPGA image is necessary; performing this scenario is very similar to the steps in this guide, but requires some additional steps once the USRP is accessible via networking. We do not cover this scenario in this guide. If you need assistance under this scenario, please contact Ettus Support for assistance and we will provide you with the extra note steps.

If you do not have the FPGA images downloaded for your current host UHD install, you can obtain them by executing the command:

    sudo uhd_images_downloader

Verify you have the FPGA images downloaded by running the command:

    ls -alh /usr/local/share/uhd/images/usrp_x3*

\image html app_notes/1_x300_device_recovery_2026.jpg width=700px

## Installing Xilinx Vivado Lab Edition

You will need to have an install of Xilinx Vivado Lab Edition, Xilinx Vivado Design Edition, or Xilinx Vivado System Edition. If you have none of those installed, then the minimum install is via Xilinx Vivado Lab Edition -- and that's what we cover in this guide. If you are using the Xilinx Vivado Design or System Edition then the paths may differ slightly from those described herein but the basic steps and process are the same; you can skip this section and go to the next one.

Xilinx Vivado Lab Edition (latest version or legacy versions for older OSs) can be downloaded from [here](https://www.amd.com/en/support/downloads/adaptive-socs-and-fpgas/development-tools/2026-1.html)

### Steps to Install Vivado Lab Edition (License Free)

After the download is complete, you can verify the MD5 sum of the file if you choose to do so, since Xilinx provides a MD5 SUM Value for each download:

    cd ~/Downloads
    md5sum Xilinx_Vivado_Lab_Lin_2015.4_1118_2.tar.gz

**Note:** The filename and MD5 hash may differ from the screen capture shown. Verify the MD5 sum against the hash listed on the Xilinx download page.

\image html app_notes/2_x300_device_recovery_2026.jpg width=700px

Next, decompress the downloaded tarball:

    tar -xvf Vivado_Lab_Lin_2025.2_1114_2157.tar

This creates:

    Vivado_Lab_Lin_2025.2_1114_2157/

\image html app_notes/3_x300_device_recovery_2026.jpg width=700px

Next, go into the new directory and run the `xsetup` installer using superuser `sudo` permissions:

    cd Vivado_Lab_Lin_2025.2_1114_2157
    sudo ./xsetup

The installer will then be at a Welcome screen, click  Next.

\image html app_notes/4_x300_device_recovery_2026.jpg width=700px

Check the following Check Box and click `Next`.

\image html app_notes/5_x300_device_recovery_2026.jpg width=700px

You will then be prompted to accept the various License Agreements, select all of the "I Agree" boxes then click `Next`.

\image html app_notes/6_x300_device_recovery_2026.jpg width=700px

You will then be prompted with the installation locations. The default value for older Xilinx Vivado Lab is `/opt/Xilinx` while for newer versions it is `/tools/Xilinx`. We will be using the latter here; what you use is your choice, but please note the install directory so that you can make sure to use it correctly later in this guide.

If the install directory does not exist, you will be prompted immediately to create it. Click `Yes`.

\image html app_notes/7_x300_device_recovery_2026.jpg width=700px

Finally, you will be at the Installation Summary prompt. Click `Install`.

\image html app_notes/8_x300_device_recovery_2026.jpg width=700px

The installer has to download files from the internet, but they are not large and hence the installation process typically takes only a few minutes.

\image html app_notes/9_x300_device_recovery_2026.jpg width=700px

You will then be prompted that the installation was successful. Click `Ok`, and the installer will close.

\image html app_notes/10_x300_device_recovery_2026.jpg width=700px

## Installing the Digilent Cable Driver

In order to use the JTAG interface built into the USRP X300/X310 front panel, you will need to install the Digilent Cable Driver. It is included with the Xilinx Vivado Lab Edition package.

Navigate to the folder `/tools/Xilinx/2025.2/data/xicom/cable_drivers/lin64/install_script/install_drivers`, and run the installer script.

    cd /tools/Xilinx/2025.2/data/xicom/cable_drivers/lin64/install_script/install_drivers

Verify contents in the directory:

    ls

Expected Output:

    install_digilent.sh
    52-xilinx-digilent-usb.rules

\image html app_notes/11_x300_device_recovery_2026.jpg width=700px

Now run the installer script:

    # The installer requires RDI_BINROOT to be set manually.

    export RDI_BINROOT=$(pwd)
    sudo -E ./install_digilent.sh

\image html app_notes/12_x300_device_recovery_2026.jpg width=700px

Next, reload the UDEV rules:

    sudo udevadm control --reload
    sudo udevadm trigger

\image html app_notes/13_x300_device_recovery_2026.jpg width=700px

Verify:

    ls /etc/udev/rules.d | grep digilent

Expected Output:

    52-xilinx-digilent-usb.rules

## Configuring Network Interface

You will need to set your ethernet interface that will be connected to the USRP X300/X310 to a static IP address of `192.168.10.1` along with setting a MTU of `1500`.

Attach the SFP+/RJ45 adapter to Port 0 and connect your computer via ethernet.

\image html app_notes/14_x300_device_recovery_2026.jpg width=450px
\image html app_notes/15_x300_device_recovery_2026.jpg width=450px

## Prepare the X300/X310

Connect the host computer where Xilinx Vivado was installed to the USRP X300/X310 via a USB2 cable. On the USRP X300/X310, plug the USB2 cable into the JTAG port on the front face plate. Once the USB cable is connected on both sides, power on the USRP X300/X310.

\image html app_notes/16_x300_device_recovery_2026.jpg width=700px

## Starting Xilinx Vivado Lab Edition

Start by navigating back to your home directory:

    cd ~/

Next, start Xilinx Vivado Lab via the command line:

    /tools/Xilinx/2025.2/Vivado_Lab/bin/vivado_lab

You can also add Vivado Lab to the path so that you can open it from any directory:

    echo 'source /tools/Xilinx/2025.2/Vivado_Lab/settings64.sh' >> ~/.bashrc
    source ~/.bashrc

\image html app_notes/17_x300_device_recovery_2026.jpg width=700px

Now, go to any directory (for example `cd ~/`) and run:

    vivado_lab

This will bring up the main Vivado Lab window.

\image html app_notes/18_x300_device_recovery_2026.jpg width=700px

Open the Hardware Manager by selecting `Open Hardware Manager`.

\image html app_notes/19_x300_device_recovery_2026.jpg width=700px

Next, within the menu of the Hardware Manager select `Tools` -> `Auto Connect`.

\image html app_notes/20_x300_device_recovery_2026.jpg width=700px

The details of the FPGA should populate the window on the left side of the Hardware Manager. Right click on the FPGA listed, and select `Program Device`.

\image html app_notes/21_x300_device_recovery_2026.jpg width=700px

This will popup a new window. Click on the file selection button and navigate to the location of the UHD FPGA images, and select the correct FPGA image for your device (`/usr/local/share/uhd/images`).

**Note:** Select the correct FPGA image that matches your USRP (either `_x300` or `_x310`) with the `.bit` file extension. It is recommended to select the `_HG` FPGA image, which will initialize Port 0 as 1 GbE and Port 1 as 10 GbE. Advanced users operating with dual 10 GbE may select the `_XG` image, however you will need to adjust the instructions listed within this document to match the dual 10GbE configuration (IP Addresses, MTU settings, etc).

\image html app_notes/22_x300_device_recovery_2026.jpg width=700px

Next, click `Program`.

\image html app_notes/23_x300_device_recovery_2026.jpg width=700px

A progress bar will popup as the FPGA is programmed.

\image html app_notes/24_x300_device_recovery_2026.jpg width=700px

Once the programming is completed, close Vivado Lab.

**Note:** If Vivado is actively attached to the USRP (`auto-connect` is enabled for the specific target), then at USRP power cycle Vivado *will stop* the USRP from auto-loading whatever FPGA image is stored on it.

\image html app_notes/25_x300_device_recovery_2026.jpg width=700px

**Note:** Do NOT power-cycle the device at this stage since it’s the temporary image. Flashing the FPGA image via JTAG only does not write the FPGA image to EEPROM, you must run the `uhd_image_loader` to write the FPGA image to the internal EEPROM.

Now, remove the JTAG cable from X310 and try to ping X310 using the command:

    ping 192.168.10.2

(It should work if IP configuration step is performed correctly.)

At this point, if you're able to ping the USRP X300/X310, attempt to run the UHD utility `uhd_usrp_probe`.

    uhd_usrp_probe

Example output from `uhd_usrp_probe`:

\image html app_notes/26_x300_device_recovery_2026.jpg width=700px

If running `uhd_usrp_probe` is successful, proceed with flashing the FPGA image with the UHD utility `uhd_image_loader`.

**Note:** Flashing the FPGA image via JTAG only does not write the FPGA image to EEPROM, you must run the `uhd_image_loader` to write the FPGA image to the internal EEPROM.

    uhd_image_loader --args "type=x300,addr=192.168.10.2,fpga=HG"

When `uhd_image_loader` has completed the flashing process, it will recommend to power cycle the USRP X300/X310.

\image html app_notes/27_x300_device_recovery_2026.jpg width=700px

Power off the USRP X300/X310, and then power on the USRP X300/X310.

The USRP X300/X310 is now recovered. You should be able to `ping`, run `uhd_usrp_probe` and any other UHD utility/application as normal.

\image html app_notes/26_x300_device_recovery_2026.jpg width=700px
