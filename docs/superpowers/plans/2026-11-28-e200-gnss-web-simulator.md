# E200 GNSS Web Simulator Implementation Plan

> **For agentic workers:** Execute inline using superpowers:executing-plans and superpowers:test-driven-development.

**Goal:** Deliver a runnable loopback-only console for completing the accepted phase-one workflow without hardware access.

**Architecture:** Python standard-library HTTP service, static browser assets, and a deterministic simulated single-task executor. No real backend is installed or selectable in this milestone.

**Tech Stack:** Python 3.10+, unittest, HTML/CSS/JavaScript. No dependencies beyond the standard library on the host.

**Spec:** `docs/superpowers/specs/2026-11-28-e200-gnss-web-design.md`.

## Global constraints

- No E316 access, MMIO, SPI, GPIO, SSH calls from the application, changes to existing signal chain, or board deployment.
- Only GPS L1 C/A static scenes; GPX is a browser-only preview, never an input to task execution.
- Emulate the 60-second duration cap and an example attenuation floor; explicitly label these as simulation, never as actual calibration or device readback.
- Never restore a running job after process restart. Do not claim physical silence from simulated state.

### 1. Core, persistence and executor

**Files:** `tools/e200/gnss_web/core.py`, `tests/test_e200_gnss_web.py`.

- [x] Write tests for `validate_scene(raw)` canonical UTC and parameter rejection. Run `python3 -m unittest discover -s tests -p test_e200_gnss_web.py -v` and require a red interface test.
- [x] Implement `Console(directory, now=...)` with `save_scene(key, raw)`, `preflight(key, revision)`, `start(token, request_id)`, `stop(job_id)`, and `snapshot()`; tests cover frozen revisions, token expiry, exclusion, replay, cancel, deadline and restart. Run the same command until green.

### 2. Local authenticated HTTP and browser

**Files:** `tools/e200/gnss_web/server.py`, `tools/e200/gnss_web/static/{index.html,app.js,style.css}`, same test module.

- [x] Start `make_server(console, password, port=0)` on an ephemeral loopback port in an integration test; require authenticated GET and matching same-origin POST; invalid input, malformed JSON and unauthenticated requests must not change state. Run red before implementing routes.
- [x] Connect the `GET /api/state` snapshot and `POST /api/{scenes,preflight,start,stop}` operations to the form. Use DOM text nodes for user content, avoid network requests for GPX parsing, flag all output as simulated.
- [x] Run unit/HTTP tests, syntax-check the front end, and exercise the full workflow in a headless browser.

### 3. Handoff

**Files:** `tools/e200/gnss_web/README.md`, this plan.

- [x] Document a loopback run command, data location, credentials, scope, and the real-backend gates.
- [x] Run the whole host CTest suite and inspect changed-file scope. Real E200 deployment and RF remain a separate gated milestone (board package/runtime and privileges, isolation and calibration evidence, independent shutdown and hardware acceptance).
