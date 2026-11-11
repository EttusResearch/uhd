# AN-111: UHD Device Eraser and Certificates of Volatility {#appnote_an_111_uhd_device_eraser_and_certificates_of_volatility}

> Note: AN-111 is used by multiple application-note pages in the KB source. This page title distinguishes this entry.

## Application Note Number and Author

**AN-111** by Michael Dickens
<!-- Internal use only: please do keep this updated!
## Revision History

| Date | Author | Details |
| --- | --- | --- |
| 2020-04-07 | Michael Dickens | Initial creation |
-->

## Abstract

This Application Note provides an overview of the UHD Device Eraser utility as well as links to the Certificates of Volatility for all Ettus products.

## UHD Device Eraser Utility

The *uhd_device_eraser* utility overwrites all non-volatile memory from any Ettus device supported by it: most USRPs, OctoClock, and daughterboards.

Note that any *volatile* memory on the device is cleared simply by removing all power from the device. This utility overwrites information that persist after removing all power, that stored in *non-volatile* memory.

The utility is provided as source code, and requires UHD (headers and library) to be installed as well as the UHD source code be available on the build computer. It uses CMake to build (just like UHD does) and works with any version of UHD from 3.7.2 through 3.15.

This utility will be provided per your specific request; submit your query via the Support Request Manager. Ettus support will first require you to note receipt of our standard warnings in a first email, then once noted will provide a tarball of the utility.

NOTE: This utility, because it erases settings used by your USRP for runtime functionality, will render your Ettus device unusable ("bricked"). It is entirely possible to make your Ettus device usable again ("unbrick" it), details of which are provided by Ettus support in emails as well as the top-level README of the utility tarball.

## Certificates of Volatility

### OctoClock

[OctoClock](appnote_hardware_octoclock_cda_2990.html#autotoc_md2441)

### USRPs

[B200 / B210](appnote_hardware_b200_b210_b200mini_b205mini_b206mini.html#autotoc_md1979)

[E310 / E312 / E313](appnote_hardware_ettus_usrp_e300_embedded_family_hardware_resources.html#autotoc_md2198)

[E320](appnote_hardware_e320.html#autotoc_md2142)

[N200 / N210](appnote_hardware_n200_n210.html#autotoc_md2278)

[N300 / N310](appnote_hardware_n300_n310.html#autotoc_md2325)

[N320 / N321](appnote_hardware_n320_n321.html#autotoc_md2384)

[X300 / X310](appnote_hardware_x300_x310.html#autotoc_md2696)

[X410](appnote_hardware_x410.html#autotoc_md2737)

[X440](appnote_hardware_x440.html#autotoc_md2765)

### Daughterboards

[BasicRX / BasicTX](appnote_hardware_basictx_basicrx.html#autotoc_md2007)

[CBX](appnote_hardware_cbx.html#autotoc_md2045)

[LFRX / LFTX](appnote_hardware_lftx_lfrx.html#autotoc_md2245)

[SBX](appnote_hardware_sbx.html#autotoc_md2481)

[TwinRX](appnote_hardware_twinrx.html#autotoc_md2521)

[UBX (40 / 160 / 160-LP)](appnote_hardware_ubx.html#autotoc_md2561)

[WBX](appnote_hardware_wbx.html#autotoc_md2649)

#### End-Of-Life Daughterboards

[DBSRX2](https://www.ni.com/pdf/manuals/377300a.pdf)

[TVRX2](https://www.ni.com/pdf/manuals/377300a.pdf)
