# AN-111: How to Upgrade X410-X440 MCU Firmware {#appnote_an_111_how_to_upgrade_x410_x440_mcu_firmware}

> Note: AN-111 is used by multiple application-note pages in the KB source. This page title distinguishes this entry.

## Application Note Number and Authors

**AN-111** by Michael Dickens (draft of 2024-07-15)
<!-- Internal use only: please do keep this updated!
## Revision History

| Date | Author | Details |
| --- | --- | --- |
| 2024-07-01 | Michael Dickens | Initial creation |

-->

## Abstract

This document details how to download, extract, and install the X410/X440 USRP microcontroller ("MCU") firmware updates. This specific guide shows how to do the update to MCU firmware version `0.0.13823-82c52e33a` for any revision X410/X440 USRP (currently 5, 6, or 7).

The Procedure for the Read Only (RO) MCU firmware can be done from a Linux host computer/server or on the USRP itself assuming the X410/X440 USRP boots and can stay active and running for a minimum of 20 minutes. The Read/Write (RW) MCU firmware *must* be loaded from the Linux host computer/server; hence we recommend starting with the first Procedure on Step (1) and if that works then both the RO and RW MCU firmware will be successfully update. If you start with the second Procedure at Step (15) then only the RO portion will be updated, so you would then need to run the installer from the Linux host computer/server to get the RW portion updated.

Both are covered here; select the one that matches your current X410/X440 USRP situation & if possible, start with the first Procedure to try to get both the RO and RW firmware updated in one set of commands.

## Procedure from Linux Host

NOTE: This guide assumes the following:

<ol type="a">
  <li>A Linux host computer. The instructions use Ubuntu and APT-based package management, but other Linux distributions should also work.</li>
  <li>The X410/X440 USRP is accessible to the Linux host computer through a USB cable connected to the USRP USB JTAG port.</li>
  <li>The X410/X440 USRP has power but is <em>not</em> powered on and is currently shut down.</li>
  <li>The X410/X440 USRP is the only USRP device connected to the Linux host computer.</li>
  <li>This procedure <em>should</em> work regardless of whether the USRP can boot.</li>
</ol>

### Procedure

1. Make sure `openocd` is installed on the Linux host computer/server. The following command works for Ubuntu / aptitude-based: 
    
    `sudo apt-get -y install openocd`.

2. Make sure the USRP and host computer are connected via the USB cable as noted in (b) above.

3. Use `screen` to access the MCU on serial port 2:<br>
  `sudo screen /dev/serial/by-id/usb-Digilent_Digilent_USB_Device_XXXX-if02-port0 115200`<br>
NOTE: `XXXX` will be some unique string for this specific serial device and Linux configuration, for example `25163520B2FE`. If you copy/paste the first part of the command, up to `usb-` and then press the `<tab>` key once or twice, then all the options will be listed. Use the entry for `if02` and then finish off the command as noted with `115200`. 

4. Press the `<return>` key and the prompt `>` should appear. Assuming it does, then enter the command:<br>
  `eepromdump mb`<br>
NOTE: The first few lines of output will look something like the following:<br>
    For an X410 USRP:<br>
    `cache hit mb` <br>
    `usrp_eeprom_board_info (0x10) pid: 0x0410, rev: 0x0005, compat_rev: 0x0005, serial: 320B2FE`<br>
    `usrp_eeprom_module_info (0x11) pid: 0xa410, rev: 0x0003, serial: 32190B4`<br>
    For an X440 USRP:<br>
    `cache hit mb`<br>
    `usrp_eeprom_board_info (0x10) pid: 0x0440, rev: 0x0006, compat_rev: 0x0006, serial: 3284FCB`<br>
    `usrp_eeprom_module_info (0x11) pid: 0xa440, rev: 0x0004, serial: 32896F8`<br>
    
5. Note the `compat_rev` part of `usrp_eeprom_board_info`. In this case for the X410 USRP `5` and for the X440 USRP, `6`; this value can currently be 5, 6, or 7 and, in the future, higher numbers.<br>

6. Detach from screen by pressing the keys `^a` (`<control>` then `a`) then `\`, then for the prompt (at the bottom) press the `y` key, which will come back to the usual shell prompt.

7. Download and extract the archive to the Linux host computer to the `~/Downloads` directory:<br>
<code>
cd ~/Downloads<br>
wget https://files.ettus.com/binaries/misc/upgrade_mcu_titanium_v0.0.13823-82c52e33a.tar.gz<br>
tar zxf upgrade_mcu_titanium_v0.0.13823-82c52e33a.tar.gz<br>
cd upgrade_mcu_titanium_v0.0.13823-82c52e33a<br>
</code>

8. Run the "from host" MCU updater script:<br>
    `sudo ./flash-firmware-from-host.sh`<br>
  Note: The script will print the following:
    `This script updates the microcontroller firmware (RO and RW). The change is persistent across power cycles for the RO part. Running this script incorrectly can brick the device. This script may take up to a minute to run successfully.`<br>
    `Ensure that only one X410/X440 device is connected to the host machine at a time.`<br>
    `Steps:`<br>
    `a. Power off the X410/X440 device by running the "shutdown -h now" or "poweroff" command from the Linux console. Leave the power connected and turned on.`<br>
    `b. Connect the X410/X440 device to the host machine using a USB cable connected to the USB JTAG port.`<br>
    `c. Ensure that only one X410/X440 device is connected at a time. No other USRP device should be connected.`<br>
    `d. Run this script.`<br>
    `e. Do not disconnect the USB cable while the script is running, because doing so may brick the device.`<br>
    `f. Power-cycle the device after the script completes successfully.`<br>
    `Updating the microcontroller firmware (RO part) is required only if Ettus Research support has instructed you to do so.`<br>
    `Press "y" to continue.`
    
9. Press the `y` key. The script will print:<br>
    
    `Please enter the motherboard compat_rev number:`
    

10. Enter the `#` from the compat_rev info from step (5) (in this case `5` for the X410 USRP or `6` for the X440 USRP but use whatever you determined & the printout below will change accordingly), then press the `<return>` key. The script will now print: <br>
    
    `The compat_rev 5 is within the supported range.`<br>
    `Hardare Rev: 5`<br>
    `ill use firmware file /home/uhd/Desktop/upgrade_mcu_titanium_v0.0.13823-82c52e33a/ec-titanium-rev5.bin`<br>
    `Press "y" to continue`<br>
    
11. Press the `y` key; the script will now print out something like the following then terminate as well as try to boot the USRP:<br>
<code>
Flashing ec-titanium-rev5.bin on hardware...<br>
Open On-Chip Debugger 0.11.0<br>
Licensed under GNU GPL v2<br>
For bug reports, read<br>
http://openocd.org/doc/doxygen/bugs.html<br>
titanium<br>
/home/uhd/Desktop/upgrade_mcu_titanium_v0.0.13823-82c52e33a<br>
DEPRECATED! use 'adapter driver' not 'interface'<br>
DEPRECATED! use 'adapter speed' not 'adapter_khz'<br>
Info : clock speed 2000 kHz<br>
Info : JTAG tap: stm32f4x.cpu tap/device found: 0x4ba00477 (mfg: 0x23b (ARM Ltd), part: 0xba00, ver: 0x4)<br>
Info : JTAG tap: stm32f4x.bs tap/device found: 0x06441041 (mfg: 0x020 (STMicroelectronics), part: 0x6441, ver: 0x0)<br>
Info : stm32f4x.cpu: hardware has 6 breakpoints, 4 watchpoints<br>
Info : stm32f4x.cpu: external reset detected<br>
Info : starting gdb server for stm32f4x.cpu on 3121<br>
Info : Listening on port 3121 for gdb connections<br>
Info : JTAG tap: stm32f4x.cpu tap/device found: 0x4ba00477 (mfg: 0x23b (ARM Ltd), part: 0xba00, ver: 0x4)<br>
Info : JTAG tap: stm32f4x.bs tap/device found: 0x06441041 (mfg: 0x020 (STMicroelectronics), part: 0x6441, ver: 0x0)<br>
target halted due to debug-request, current mode: Thread<br>
xPSR: 0x01000000 pc: 0x080001f8 msp: 0x20000400<br>
Info : device id = 0x30006441<br>
Info : flash size = 512 kbytes<br>
Info : JTAG tap: stm32f4x.cpu tap/device found: 0x4ba00477 (mfg: 0x23b (ARM Ltd), part: 0xba00, ver: 0x4)<br>
Info : JTAG tap: stm32f4x.bs tap/device found: 0x06441041 (mfg: 0x020 (STMicroelectronics), part: 0x6441, ver: 0x0)<br>
target halted due to debug-request, current mode: Thread<br>
xPSR: 0x01000000 pc: 0x080001f8 msp: 0x20000400<br>
shutdown command invoked<br>
</code>

12. After the USRP shuts down, power it back up. Repeat command (3) then at the `>` prompt issue the command `version`; the output should look like the following for when the `compat_rev` is `5`; the # `rev5` will match that from Step (5):<br>
<code>
Chip:    stm stm32f412<br>
Board:   0<br>
RO:      titanium-rev5_v0.0.13823-82c52e<br>
RW:      titanium-rev5_v0.0.13823-82c52e<br>
Build:   titanium-rev5_v0.0.13823-82c52e<br>
2024-03-04 15:58:54 ``\@c09af2c5ef57``<br>
</code>

13. Power on the USRP if it did not automatically do so after Step (12).

14. Make sure that the USRP is connected to the host computer via a QSFP28 10/100 GbE link and/or the RJ-45 1 GbE link and that the networking is configured for your desired use-case, then run the following and see if the device comes up:<br>
`uhd_find_devices`<br>
NOTE:<br><ol type="a">
      <li> If you followed Steps (1) through (12) and if this command successfully finds the USRP then you are done! Congratulations on successfully upgrading the MCU firmware on your X410/X440 USRP!<br></li>
      <li> If the USRP does not boot or if this command does not succeed in finding the USRP, then try this whole procedure section again starting at Step (3). If you tried this already and the X410/X440 USRP is still having issues, contact Ettus support for assistance.<br></li>
</ol>

## Procedure on USRP device

NOTE: This guide assumes the following:
<ol type="a">
<li>The X410/X440 USRP has internet access, or is networked to the Linux host computer via the RJ-45 1 GbE or 10/100 GbE QSFP28 ports; <br></li>
<li> The X410/X440 USRR is powered on;</li>
</ol>

### Procedure
<ol start="15">
<li> Power on the USRP if it did not automatically do so after Step (13), or if jumping here because the USRP successfully boots.</li>

<li> Make sure that the USRP is connected to the host computer via a QSFP28 10/100 GbE link and/or the RJ-45 1 GbE link and that the networking is configured for your desired use-case, then run the following and see if the device comes up:<br>
`uhd_find_devices`<br>
NOTE: Assuming this command successfully finds the USRP note the `mgmt_addr`. Typical values are `192.168.10.2` through `192.168.40.2`, but this entirely depends on how the networking is configured. Let's call this value (whatever it actually is) `MGMT_ADDR`.</li>

<li> Login to this USRP via the UHD-found `MGMT_ADDR`:<br>
`ssh root\@MGMT_ADDR`</li>

<li> Download the archive, either directly or from the networked host computer attached to the USRP:<br>
`wget https://files.ettus.com/binaries/misc/upgrade_mcu_titanium_v0.0.13823-82c52e33a.tar.gz`</li>

<li> Extract the archive and move into the directory:<br>
<code>tar zxf upgrade_mcu_titanium_v0.0.13823-82c52e33a.tar.gz<br>
cd upgrade_mcu_titanium_v0.0.13823-82c52e33a</code></li>

<li> Run the "from device" MCU updater script:<br>
`./flash-firmware-from-device.sh`<br>
NOTE: This script will print the following:<br>
<code>This script updates the microcontroller firmware (RO part). The change is persistent across power cycles. Incorrect updates may brick the device and may need you to use the host based update process. This script may take upto a minute to run successfully.<br>
Updating the microcontroller firmware (RO part) is only required if the Ettus Research support told you to do so.<br>
Press "y" to continue</code></li>

<li> Press the `y` key; the script will now print out something like the following:<br>
<code>This script will flash ec-titanium-rev5.RO.flat to the device<br>
old RO version:    titanium_v0.0.13797-11efcf3e6<br>
new RO:      titanium-rev5_v0.0.13823-82c52e<br>
Press "y" to continue</code></li>

<li> Press the `y` key (again); the script will now print out the following (note that the USRP here is `rev5`; `rev6`, `rev7` etc will show that revision number in the text instead of `5`; this revision number is automatically detected by the `device` version of the install script):<br>
<code># Disable periodic led control commands to reduce i2c activity to the   controller.<br>
ledctrl led0 none<br>
/usr/sbin/ectool --interface=dev reboot_ec RW<br>
/usr/sbin/ectool --interface=dev flashread 0x0 262144 ec-titanium-rev5.RO.flat.old<br>
Reading 262144 bytes at offset 0...<br>
done.<br>
<code># This call may throw some i2c errors due to long erase times
/usr/sbin/ectool --interface=dev flasheraseasync 0x0 262144<br>
Erasing 262144 bytes at offset 0...<br>
ioctl -1, errno 16 (Device or resource busy), EC result 255 (&lt;unknown&gt;)<br>
done.<br>
<code># Sleep and try erase again, this should succeed.
sleep 3<br>
/usr/sbin/ectool --interface=dev flasheraseasync 0x0 262144<br>
Erasing 262144 bytes at offset 0...<br>
done.<br>
/usr/sbin/ectool --interface=dev flashwrite 0x0 ec-titanium-rev5.RO.flat<br>
Reading 84032 bytes from ec-titanium-rev5.RO.flat...<br>
Writing to offset 0...<br>
Write size 112...<br>
done.<br>
copying new firmware files<br>
'ec-titanium-rev5.bin' -> '/lib/firmware/ni/ec-titanium-rev5.bin'<br>
'ec-titanium-rev5.RW.bin' -> '/lib/firmware/ni/ec-titanium-rev5.RW.bin'
</code>
</code>
</code></li>

<li> Reboot the USRP:<br>
`reboot`
</li>
<li> All done! If you want to verify that the firmware is updated, then repeat step (12) and the output for `RO` should now be the following for `rev5` USRPs; the other entries might still be different:<br>
<code>Chip:    stm stm32f411<br>
Board:   0<br>
RO:      titanium-rev5_v0.0.13823-82c52e<br>
RW:      titanium-rev5_v0.0.13823-82c52e<br>
Build:   titanium-rev5_v0.0.13823-82c52e<br>
         2024-03-04 15:58:54 ``\@c09af2c5ef57``</code><br>
<br>
For `rev6` and newer USRPs, the `rev#` text will not be present and the `Chip` might be different:<br>
<code>Chip:    stm stm32f412<br>
Board:   0<br>
RO:      titanium_v0.0.13823-82c52e<br>
RW:      titanium_v0.0.13823-82c52e<br>
Build:   titanium_v0.0.13823-82c52e<br>
         2024-03-04 15:58:54 ``\@c09af2c5ef57``</code>
</li>
</ol>