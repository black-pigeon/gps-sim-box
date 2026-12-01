# E200 resident GPS web control

Goal: one static/ordered map track GPS L1 C/A form on the E200; show accepted, FPGA start, DAC drain, and cleanup as separate observations. Neither the box nor E316 is a software dependency.

- [x] Test and add the strict local CGI/worker contract. HTTP remains `www-data`; a dedicated local Unix socket sends only validated start/status/stop requests to a single supervisor. No root CGI, arbitrary paths, shell text, or process IDs in requests. Test with a substitute worker: contention, request-bound stops, missing/out-of-order evidence, cancellation, deadline, and unconfirmed cleanup.
- [x] Add the narrow resident runner: existing session/clock locks, check shell/GPSDO, prepare static historical scene, verified TX1 register readback, register-backed FPGA `ARM_ACK` and DAC `DRAINED`, and quiet/IDLE/overlay cleanup. Do not alter the existing bench modes or bitstream. A failed cleanup blocks a subsequent start; no power-on TX.
- [x] Add small page controls and status polling, cross-build ARM bundle and run full native regression. Development verification must not start an E200 TX session; report any missing hardware tests separately.

- [x] Same playback path for tracks: ECEF waypoints with smooth velocity, 45-second acquisition dwell before motion, 5-second terminal dwell; fixed satellites and continuous GPS navigation time. Browser uses a local Natural Earth map, accepts map or exact coordinate waypoints. Independently test generated frame and range on the host.
- [ ] With measured link floor and verified DC isolation, collect time-aligned E316 UBX/gpsd fixes for a static point and a mapped track. Check starts, stop, and movement against actual board receipts. This is not inferred from host tests or the deployed page.
