# GhosTech QNX Cockpit OS

**An entire vehicle operating layer on QNX 8.0 — diagnostics in plain
words, a safety set that witnesses what hits the car, radar warning,
tamper witness, voice control, switchable gauge designs, body
automations, and the owner's phone as the key. One cockpit system,
built the QNX way: resource managers, native message passing, and PPS
at the core, not decorated with them.**

A check-engine light tells a driver almost nothing: a code like
"P0171" is an address, not an answer. A dash that only draws gauges
tells them even less. GhosTech QNX Cockpit OS is the layer that sits
between the vehicle and the human and runs the whole conversation:
it knows the car's state, explains its faults in words a driver can
act on, watches the road ahead and the body around it, answers fire
zone by zone, runs the crash sequence in its order while a sealed
witness log writes it all down, and takes orders only from its owner.

*Entry for the QNX Global Hackathon 2026, Automotive & Mobility
category — aimed also at "Best Use of QNX-specific Technologies":
every subsystem below is designed as QNX processes speaking the
contracts in this repo.*

## The system

### Diagnostics that answer, not just report
Raw trouble codes are looked up in a definitions layer that returns
the system a code belongs to, what it actually means in plain words,
how serious it is (info / attention / serious / critical), and what
to check first. A code with no definition on file still gets an
honest partial answer from its shape — system and scope per SAE
J2012 — never silence and never a bare code. Stored, pending, and
permanent code sets are tracked separately, alongside live data
(RPM, speed, coolant, throttle, load, fuel, voltage, odometer) in
OBD-II Mode 01 units.

### The safety set — the car watches itself
- **Damage sensing and diagram:** impacts register at eight body
  positions, graded orange for contact and red for a real hit on one
  magnitude language shared with the tamper and airbag lines.
- **Parking-lot hit flow:** a hit-grade impact while parked is
  tamper-grade — the struck side's camera flag seals into the same
  witness record, and the owner is told through the one alert path
  they asked for.
- **10-zone fire suppression:** flame is answered zone by zone with
  tank state tracked (full / partial / empty); a melt dump is
  distinguished from a discharge in the record.
- **The ordered crash sequence:** windows, belt, battery isolation,
  suppression, witness — in that order, and the order is enforced:
  while the car is still moving the sequence waits at the belt step;
  only the halt lets it proceed.
- **Distress beacon:** when a crash sequence completes, a distress
  message is built from the car's own feeds — GPS position, crash
  severity, the sealed crash record's identity. It is never dropped:
  it store-and-forwards across a dead link and keeps re-sending with
  fresh position until the server acknowledges.
- **Sealed witness log:** every safety transition seals an
  append-only record. Nothing edits, removes, or reorders a record
  after the fact; even a refused append (log full) is counted, so
  the loss itself is on the record.

### Radar and road awareness
Forward radar target range and closing speed feed a forward-obstacle
readout and a time-to-collision collision warning; blind-spot
occupancy is tracked on both sides. A GPS hazard table (pothole,
roadwork, dangerous, bad tar) derives the hazard-ahead readout from
the car's position. Readouts are pulled from state — the system
informs, it does not nag.

### Tamper witness
A shock at or above the break-in line while the car is parked raises
the tamper alert — one of exactly two pushes in the whole design
(the other is airbag deployment). Everything else is pull: codes,
live values, radar, hazards are read when the driver wants them.
That law is structural, enforced in the PPS layout and pinned by
tests, not a UI preference.

### Body automations
Pure functions of vehicle state, running every tick: moisture-driven
wipers, LDR auto-headlights with hysteresis, dash dimming, fender
work-light coupling, servo leveling (servos, not air), LDR-driven
rear-window tint with manual hold, instant and trip fuel economy,
and a proximity locator blink that knows when the owner is near.
Manual controls sit beside the automations without fighting them:
hazards, HVAC mode/fan and climate setpoint, windows, locks, engine
start/stop, locator ping, trip reset.

### Voice intents
Recognized phrases map to the existing owner control commands —
"turn on the hazards", climate setpoints spoken in Fahrenheit and
converted at the surface, fan levels, locator, tint, gauge design.
The intent layer never guesses: an unknown phrase is refused, not
approximated to the nearest command, and a parameter outside its
command's range is no match. Voice lands on the same signed control
path as the phone and the dash; it changes nothing about
authorization.

### Switchable gauge designs
Five first-class cockpit faces — Classic, Sport, GhostTech Designz,
Night, and BlackBerry QNX — as contract data every process agrees
on: the active design travels in a bus control command and is
published in PPS, settable from the dash or the phone. The vehicle
does not have a gauge face; the cockpit does, and the state model
keeps that line.

### The owner's phone is the key
Pairing creates a key pair; the private key never leaves the phone,
the vehicle keeps only the public key. Owner-tier actions are
authorized by one-time challenge-response signatures, verified
locally with no internet — no reusable code is ever sent. Working
keys rotate under identity-signed certificates: an Ed25519 identity
key (the root of trust, phone-side only) signs rotation certs
binding fresh X25519 working keys, each carrying a strictly
increasing epoch and an expiry. Anti-replay is durable — the last
accepted epoch persists to disk atomically, fail-closed, so a cert
never verifies twice, not even across a restart. Proof of possession
is explicit: the vehicle challenges, the phone proves it holds the
new working private key via X25519 shared secret, compared in
constant time. Rotation never means re-pairing.

## Architecture — QNX-native by construction

- **A resource manager owns the vehicle interface.** It holds the
  CAN/OBD bus and registers a `/dev/vehicle/` path space
  (`resmgr_attach`); every other process opens those paths and
  speaks the fixed-layout contract in `include/bus_contract.h` —
  paths, command ids, payload structs, status codes, wire sizes
  pinned by tests so a silent layout change fails the build. The
  resource manager is its own process: if it dies, the process
  manager restarts it and the dash never goes down.
- **Native message passing is the data path.** Resource manager →
  diagnostics service → cockpit face communicate over channels with
  MsgSend/MsgReceive/MsgReply (`include/msg_proto.h`). The two
  legal pushes — tamper and airbag — ride MsgSendPulse; everything
  else is a pull exchange.
- **PPS publishes live state.** `/pps/vehicle/state`,
  `/pps/vehicle/dtcs`, `/pps/vehicle/alerts`, `/pps/vehicle/theme`
  (`include/pps_layout.h`), with a portable formatter/parser so the
  bench and the tests speak byte-identical PPS to the target build.
  The alerts object carries tamper and airbag and *only* those —
  the pull-not-push law made structural.
- **One vehicle-state model is the whole truth**
  (`include/vehicle_state.h`): live data, the three DTC sets,
  sensor inputs, actuator and automation state, radar and hazard
  readouts, and the two-event outbox. If a value matters, it lives
  there exactly once.
- **Portable C99 core.** The subsystems are written with no QNX
  headers and no OS calls, shared verbatim between the QNX services
  and the host tests — which is how 1,695 checks run anywhere while
  the target build cross-compiles clean under `qcc`.

## Proof

```
make test
```

builds and runs all five suites (`-std=c99 -Wall -Wextra -Werror
-pedantic`):

| Suite | Covers | Checks |
|---|---|---|
| `test_dtc_defs` | Definitions layer: plain-words answers, severity, classification fallback | 157 |
| `test_sim` | Vehicle-state model, automations, simulator scenarios | 417 |
| `test_contracts` | Bus contract, message protocol, PPS layout, gauge themes, voice intents | 707 |
| `test_auth` | RotationCert owner auth, epoch store anti-replay | 76 |
| `test_safety` | Damage diagram, parking hit, suppression, crash sequence, distress beacon, witness log | 338 |
| **Total** | | **1,695 checks, 0 failures** |

The simulator (`sim/`) is deterministic — fixed 1-second timestep,
own seeded PRNG, no wall clock — and drives named scenarios
(HEALTHY, MISFIRE P0301, LEAN P0171, RAIN, DUSK, SHOCK tamper,
PROXIMITY locator) through the real automation rules, so the bench
exercises the same logic the car runs.

## Status — exactly where it stands

**Built and host-tested** (1,695 checks, 0 failures, re-run
2026-12-14): the full portable core above — diagnostics definitions,
vehicle-state model and automations, radar/hazard readouts, tamper
witness, the safety set, voice intents, gauge themes, the
bus/message/PPS contracts, and the RotationCert owner-auth core.

**Proven on QNX SDP 8.0** (2026-11-21, recorded in `BUILD-LOG.md`):
the suites cross-compile clean under `qcc -Vgcc_ntox86_64`, and QNX
8.0.0 boots to "Startup complete" under QEMU and VirtualBox.

**Next on the target:** the suites running as QNX processes, the
resource-manager / diagnostics-service split live over native
message passing with PPS publishing, the cockpit face rendering on
Screen (Screen has not come up yet — the boot log and the package
fight are in `BUILD-LOG.md`), and the phone companion apps against
the auth contract. The contracts those pieces speak are built and
pinned by the suites above; nothing here is claimed that has not
run.

## Repository layout

```
include/   Public headers: the contracts and subsystem interfaces.
src/       Portable C99 core: definitions, vehicle state, safety
           set, bus/PPS formatting, gauge themes, voice intents,
           rotation auth, epoch store.
tests/     The five host suites (1,695 checks).
sim/       Deterministic vehicle simulator and scenarios.
phone/     Owner phone companion contract: pairing and the
           signed-command link. Android + iOS, one protocol.
docs/      Design notes and the demo script.
BUILD-LOG.md  The target-build record, chunk by chunk.
```

## Build and run

Host (today): `make test` — no QNX anything required.

Target: install QNX SDP 8.0 via the QNX Software Center, source
`qnxsdp-env.sh`, and build with `qcc -Vgcc_ntox86_64` (QEMU x86_64
first; Raspberry Pi 5 image after). `BUILD-LOG.md` records the
proven target steps and the Screen package state.

## License

MIT — see `LICENSE`. Copyright (c) 2026 Daniel James Sielaff
(GhostTech).
