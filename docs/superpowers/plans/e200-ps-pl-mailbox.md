# E200 PS/PL Mailbox Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Prove that Linux on E200 can submit the project’s GPS1 fixture to the PL and distinguish a valid submission, header error and CRC error.

**Architecture:** Two standard AXI GPIO instances on GP0 expose a 32-bit word, a 32-bit command and a 32-bit reply. The fabric checks the envelope using a stop-and-wait handshake, all in FCLK0. Linux uses two explicit UIO maps. The mailbox has no radio connections.

- [x] Use the existing GPS1 fixture to test successful, corrupt, malformed, out-of-sequence and reset/retry transactions in RTL simulation.
- [x] Hook the RTL to the private BD, bind only the two new ranges to UIO, and add the ARM self-test and firmware package checks.
- [x] Run regression tests and Vivado implementation. Test valid/corrupt transactions on E200 with a recoverable SD trial; record any unverified deployment steps.
