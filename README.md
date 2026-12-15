# GhostScan QNX

**A diagnostic scanner built into the vehicle, running on QNX 8.0.**

A check-engine light tells a driver almost nothing: a code like
"P2059" is an address, not an answer. GhostScan QNX puts scanner-grade
truth in the dash, in words a human can act on — the system a code
belongs to, what it actually means, how serious it is, and what to
check first — alongside themed gauges, live values, and a diagnostics
page the driver pulls up when they want it.

*Working name; entry for the QNX Global Hackathon 2026,
Automotive & Mobility category. Aimed also at the "Best Use of
QNX-specific Technologies" bonus: this build is made of resource
managers, native message passing, and PPS, not decorated with them.*

## How it works

- **A QNX resource manager owns the vehicle interface.** It holds the
  CAN/OBD bus and serves DTCs and live data to the rest of the system
  through its /dev path space. It is its own process: if it dies, the
  process manager restarts it and the dash never goes down.
- **Native message passing is the data path.** Resource manager →
  diagnostics service → cockpit face communicate over channels with
  MsgSend/MsgReceive/MsgReply. Live vehicle state is published
  through PPS (Persistent Publish/Subscribe) for the dash to follow.
- **A definitions layer translates codes into meaning.** Raw codes
  are looked up in a definition table (system, plain-words meaning,
  severity, what to check first). A code with no definition still
  gets an honest partial answer from its shape — system and scope —
  never silence and never a bare code.
- **The cockpit face is a designed product**: themed gauges,
  indicators, and a diagnostics page (stored vs pending codes,
  plain-language descriptions, live values). Insights are pull,
  never push — nothing nags the driver. The one exception is the
  tamper alert the owner asked for.
- **The owner's phone is the key.** Pairing creates a key pair; the
  private key never leaves the phone, the vehicle keeps the public
  key. Owner-tier actions are authorized by one-time
  challenge-response signatures, verified locally with no internet.
  Working keys rotate under identity-signed certificates.

## Repository layout

```
include/   Public headers for the portable core.
src/       Portable core: the DTC definitions layer (C99, no OS
           dependencies) - shared by the QNX services and host tools.
tests/     Host tests for the portable core.
sim/       Vehicle simulator: feeds the core the same data a real
           bus would, for bench and QEMU demos. Built and tested.
phone/     Owner phone companion contract: key pairing and the
           signed-command link. Android + iOS, one protocol.
docs/      Design notes, demo script, judging-facing documents.
```

## Build and run

### Host (today): portable core + tests

The definitions layer is portable C99 and is built and tested with
the host compiler — no QNX anything required:

```
make test
```

This builds and runs all five suites (`-std=c99 -Wall -Wextra
-Werror -pedantic`): DTC definitions, vehicle-state simulator,
interface contracts, owner-device rotation auth, and the safety
set. As of 2026-12-13: **1,695 checks, 0 failures** (157 + 417 +
707 + 76 + 338).

### Target (the plan): QNX SDP 8.0

The vehicle-facing services are built with the QNX Software
Development Platform 8.0 (QNX Everywhere, non-commercial license)
once the SDP is installed:

1. Install the QNX SDP 8.0 via the QNX Software Center and source
   the SDP environment script (`qnxsdp-env.sh`).
2. Build the resource manager, diagnostics service, and cockpit
   face with `qcc` for the chosen target (QEMU x86_64 first;
   Raspberry Pi 5 image after).
3. Assemble the boot image so the resource manager starts at boot,
   publishes its /dev path space, and is restarted by the process
   manager if it faults.
4. Run on QEMU; the simulator in `sim/` stands in for the vehicle
   bus.

This section describes the target flow. The portable core above is
built and host-tested today; the QNX-side build is proven chunk by
chunk and recorded in `BUILD-LOG.md` — nothing is claimed there
that has not run.

## Status

Built and host-tested (1,695 checks, 0 failures, re-run
2026-12-13): the DTC definitions layer in plain words, the
vehicle-state model and simulator, radar collision warning,
tamper/theft witness, voice intents, five switchable gauge
themes as contract data, the bus/message/PPS contracts the QNX
processes speak, the RotationCert owner-auth core, and the
safety set — per-side damage states and diagram data,
parking-lot hit flow, 10-zone fire suppression, the ordered
crash sequence, and the store-and-forward distress beacon that
re-sends with fresh position until acknowledged. Every safety
transition seals a witness record.

Proven on QNX SDP 8.0 (2026-11-21, see `BUILD-LOG.md`): the
suites cross-compile clean under `qcc -Vgcc_ntox86_64`, and QNX
8.0.0 boots to "Startup complete" under QEMU and VirtualBox.

Next on the target: the suites running as QNX processes, the
resource-manager / diagnostics-service split over native
message passing with PPS publishing live, and the cockpit face
rendering on Screen. The contracts those processes speak are
built and pinned by the test suites above.

## License

MIT — see `LICENSE`. Copyright (c) 2026 Daniel James Sielaff
(GhostTech).
