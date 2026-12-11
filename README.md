# E200 GNSS Production Test Source

> [!WARNING]
> **RF and legal safety. Operate only in a verified laboratory RF shield box.**
> Simulated GPS and BeiDou signals can interfere with real navigation and timing receivers. Unauthorized radiation or harmful interference may violate local radio regulations and lead to penalties.
>
> Never connect a transmitting antenna or radiate into open air. Use a conducted RF connection with the required attenuation, keep the shield box closed during the test, and verify containment before enabling RF. Stop transmission and verify that it has stopped before opening the box or changing RF connections. The operator is responsible for compliance with applicable local rules and any required authorization.

[简体中文](README.zh-CN.md)

The E200 provides GPS L1 C/A or BeiDou B1I, one at a time, for testing GNSS receivers. It supports static positions and routes, built-in historical ephemeris replay, custom navigation files, and manual transmission control. The web console also displays digital PLL status and supports a 10 MHz or PPS reference and manual DAC control.

## Quick start

1. Prepare the shielded test setup and verify that transmission is stopped.
2. Connect your PC to the isolated lab Ethernet. Assign the PC an unused address on `192.168.1.0/24`, such as `192.168.1.99`. The E200 uses static IP `192.168.1.10/24`. Open [the E200 console](http://192.168.1.10:8080/) and select **English** or **中文**.
3. Select **GPS L1 C/A** or **BeiDou B1I**. Choose **Static point** and set the coordinates, or choose **Route** and add waypoints. The console calculates route duration.
4. Use the built-in ephemeris for historical replay or upload a compatible RINEX navigation file. Check ephemeris coverage and use the attenuation approved for the test setup.
5. With the shield box closed, select **Start transmission**. When the test ends, select **Stop transmission** and wait for the device to confirm shutdown.

The built-in GPS and BeiDou files use the same historical UTC replay start. Route length depends on ephemeris coverage. Clock reference and lock indicators are advisory. Transmission is controlled by the operator.

## FPGA bitstream

Download the [E200 GPS L1 C/A and BeiDou B1I bitstream](firmware/releases/e200-gps-production/bitstream/e200_gnss_dual_b1i_20261203.bit) and its [SHA-256 checksum](firmware/releases/e200-gps-production/bitstream/SHA256SUMS). A complete boot setup also requires the E200 software boot files.

## Repository contents

`app/` contains the firmware software, `firmware/` contains E200 board files, the web console, and release packaging, and `tests/` contains regression tests. `tools/ublox/` contains host-side serial tools for receiver testing. The FPGA project is not part of this repository.
