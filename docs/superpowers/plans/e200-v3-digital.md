# E200 v3 digital bring-up

The first closed loop runs one GPS channel (slot 0, PRN 1–32) at 7.68 MS/s. Keep the existing GPS1 byte format and use an incompatible mailbox tag (`0xA2`). Build v3 in a separate output directory; keep the installed v2 and RF ties unchanged.

- [x] Verify wire admission and publication, eight pending frames, explicit start, exact sample boundaries, final drain and underflow with an integrated RTL test.
- [x] Generate signed single-channel I/Q; compare the complete output of the digital scenario against an independent integer recurrence and reference code.
- [x] Connect the ARM PS producer to v3 with bounded polling, exclusive access, and failure recovery by clearing the session. Build the routed board design with TX disabled.
- [x] Exercise the PS stream and production transport against the RTL in a Verilator simulation, including live refill and sample-level IQ checks.
- [x] Run the candidate on the board and measure real-time watermarks and refill latency on the single-channel candidate. Confirm exact underflow, recovery, and restoration to v2.
- [ ] Extend the GPS1 playback to multiple channels and repeat the real-time watermarks and refill checks under the full load.

The single-channel subset accepts up to eight events per frame, including one at the start. Full numeric and format validation runs in PS. PL checks CRC, shape, continuity, channel identity and event order and keeps all stage data private until the CRC word arrives. The queue stores complete decoded descriptors; a descriptor carries the final bit. Pending descriptors become active only at exact sample boundaries. A separate v3 runtime and bitstream profile allow the v2 fixture diagnostic to remain unchanged.
