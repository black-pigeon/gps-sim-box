# E316 Host GPS Monitor Implementation Plan

**Goal:** Read E316 GPS data on the host and show current fixes and satellite observations in a local browser.

**Architecture:** Use the existing E316 `gpsd` as the only UART owner. Forward `gpspipe -w` JSON lines to a standard-library Python HTTP server on the host. Normalize TPV and SKY independently, serving local assets and a read-only snapshot. Provide a separate labeled replay mode for offline review.

**Constraints:** Bind only to `127.0.0.1`. Use no browser network services. Do not change the E316 receiver, its UART configuration, or E200 transmit state. Only the selected gpsd device contributes. Age reports with the host's monotonic clock; preserve GNSS time separately.

- [x] Exercise the host HTTP interface with a fixture flowing through stdin: ignore other devices, distinguish waiting/live/no fix, expire TPV and SKY independently, and mark EOF disconnected.
- [x] Implement the receiver snapshot and localhost service in `tools/e316/gps-monitor.py`.
- [x] Present position, speed, estimated accuracy, GNSS time, arrival age and satellite geometry on `tools/e316/gps-monitor-web/`.
- [x] Document the SSH and replay commands and verify with automated tests plus a browser preview of saved E316 output. Record whether live E316 access was available.

**Verification:** Host tests exercised the live stdin path, disconnect, and fix freshness. Chromium rendered the saved E316 run as a 3D fix with eight used satellites. E316 SSH rejected the current noninteractive key; the live run through an authenticated operator session remains to be confirmed.
