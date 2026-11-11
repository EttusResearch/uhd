# AN-355: Modifying an X310 Chassis for External LO Sharing {#appnote_an_355_modifying_an_x310_chassis_for_external_lo_sharing}

## Application Note Number

**AN-355**

## Revision History

| Date | Author | Details |
| --- | --- | --- |
| 2019-10-02 | Sam Reiter | Initial creation |

## Overview

This document describes how to modify an X310 chassis to wire the LO out of the back plate. Doing this will allow the user to export and import an LO signal as desired when using a compatible daughterboard such as the TwinRX. Tools and cables are not available for purchase from Ettus Research, but product recommendations are made. All modifications are performed at the user's own risk.

## Product Compatibility

This guide is only for devices with following Part Numbers:

* 156485C-09L
* 156485C-10L
* 156485F-09L 
* 156485F-10L 
* 156485G-09L 
* 156485G-10L 

## Cable Recommendation

Cable type: SMA (F) to Right-angle MMCX (M) Cable Assembly
Cable Length: 25cm

Example Manufacturer: Cinch Connectivity Solutions Johnson
Example Part Number: 415-0073-MM250

\image html app_notes/SMAtoMMCX.jpg width=200px

## Steps

# Remove the top cover of the X310
* There are two Phillips head screws to remove
* Use the notch in the case to lift up and slide back the cover
\image html app_notes/TopCover_a1df4a5898.webp width=900px
<div align="center">
<em>
*X310 Cover Screws and Notch*</em>
</div>
# Remove the back plate of the X310
* There are four Torx t8 screws to remove
* There are 5 nuts around the PPS I/O, REF I/O, and GPS SMA connectors
\image html app_notes/BackWithHW_94eb00026d.JPG width=900px
<div align="center">
<em>
*X310 Back Plate*</em>
</div>
* Slide the back plate directly out from the rear of the device to remove.
\image html app_notes/BackWOHW_6b6de37f09.webp width=900px
<div align="center">
<em>
*X310 Back Plate Removal*</em>
</div>
# Cut holes in the backplate sticker as appropriate
* There are 6 holes pre-drilled in the backplate, no need for any drilling or modifying of the aluminium case. 
* Note, if you don't have these pre-drilled holes, ensure your chassis P/N matches those in the "Product Compatibility" section.
* NI-Branded USRPs with TwinRX boards such as the NI-2945 and NI-2955 use these holes with a product specific sticker. A picture of this is included below, for reference.
\image html app_notes/backplate_nohardware_bf704eadc8.jpg width=900px
<div align="center">
<em>
*NI-2955 Back Plate Hole Configuration*</em>
</div>
\image html app_notes/2945backplatw_hardware_bc1bafd013.JPG width=900px
<div align="center">
<em>
*NI-2955 Back Plate with Hardware Populated*</em>
</div>
# Replace the back plate of the X310
* This process is the opposite of removal (see step 2)
# Add the new SMA cables to the holes in the chassis
* Unscrew the nut from each SMA, push it through the back of the device, and replace the nut + lock washer.
\image html app_notes/AddSMA_2b98b7cacd.webp width=900px
<div align="center">
<em>
*X310 Back Plate With SMA to MMCX Cables*</em>
</div>
# Connect the MMCX connectors to the TwinRX boards
* See the \subpage appnote_getting_started_twinrx_getting_started_guides for details regarding connections
* When routing cables, it's recommended to place them between the daughterboard and heat sync. Cables on top of the TwinRX or heat sync may cause lid clearance issues. 
# Additional Notes
* Unfortunately, there is currently no replacement sticker available to add to an Ettus-branded X310. Labels will need to be DIY, if desired.
* Performing this change to an X310 with a part number listed in the "Product Compatibility" section *will not* void its warranty.

## Configuration Options

### 8 Channel RX, Star Configuration, External LO

* Green and blue cables are external connections and components
\image html app_notes/Star.png width=1000px

### 8 Channel RX, Daisy-Chain Configuration

* Green and blue cables are external connections and components
* Make sure to measure LO power at each stage. Active splitters or amplifiers are recommended, especially with larger daisy-chain configurations.
\image html app_notes/DaisyChain.png width=1000px

## Additional Notes

\subpage appnote_getting_started_twinrx_getting_started_guides