Firmware for USRP Devices
========================================================

## fx2/

__Description:__ This is the firmware for the FX2 USB PHY.

__Devices:__ USRP1 and B100 devices.

__Tools:__ sdcc, cmake

__Build Instructions:__

1. mkdir `<build directory>`
2. cd `<build directory>`
3. cmake `<source directory>`
4. make

## fx3/

__Description:__ This is the firmware for the FX3 USB PHY.

__Devices:__ USRP B200 and USRP B210

__Tools:__ Cypress FX3 SDK

__Build Instructions:__

Please see the `fx3/README.md` file for additional instructions.

## octoclock/

__Description:__ Firmware for the Octoclock device.

__Devices:__ Octoclock.

__Tools:__ avrtools, cmake

__Build Instructions:__

1. mkdir `<build directory>`
2. cd `<build directory>`
3. cmake `<source directory>`
4. make

## zpu/

__Description:__ Firmware for the soft CPUs in the UHD FPGA images.

__Devices:__ USRP2 and N-Series devices.

__Tools:__ zpu-gcc, cmake

This code requires the gcc-zpu tool-chain which can be found here:

https://github.com/zylin/zpugcc

Installation of gcc-zpu (Ubuntu):
- Get dependencies: `sudo apt-get install gettext flex bison`
- `git clone https://github.com/zylin/zpugcc.git`
- `cd zpugcc/toolchain`
- `sh fixperm.sh`
- `. env.sh`
- MODIFY build.sh: add `export CC="gcc -std=gnu89 -fgnu89-inline"` at the beginning
- Run `sh build.sh`
- `tar -cjvf zpugcclinux_unstable.tar.bz2 install`


zpu-elf-gcc should be in your `$PATH`, re-run `. env.sh` in a new shell.

__Build Instructions:__

1. mkdir `<build directory>`
2. cd `<build directory>`
3. cmake `<source directory>`
4. make
