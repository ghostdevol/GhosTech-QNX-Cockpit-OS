# sim/ - vehicle simulator

A simulated vehicle that feeds the system the same live values
and DTCs a real OBD-II/CAN interface would, so the cockpit can be
demoed and tested on QEMU / Raspberry Pi 5 with no car attached.

Landed in chunk 2 (see `../BUILD-LOG.md`): `sim_engine.h` /
`sim_engine.c` - a deterministic, tick-based engine (fixed 1-second
timestep, own seeded xorshift32 PRNG, no wall clock) that evolves
the shared `vehicle_state_t` from `include/vehicle_state.h`
through a canned healthy drive, with named scenarios on top:
HEALTHY, MISFIRE (P0301), LEAN (P0171), RAIN, DUSK, SHOCK
(tamper), PROXIMITY (locator blink, key-gated). The state model's
automations - wipers, dash dim, tamper alert, locator - run inside
the tick, so the bench exercises the real rules. The owner's
manual controls sit beside the automations in the state model
(chunk 4b): the locator blink can also be started by command and
stopped early - a shut-off holds while the owner stays inside the
radius - and the hazard flashers and the HVAC mode/fan are
manual-only state no automation touches.

The resource manager will source this same engine behind its /dev
path space in a later chunk; the codes it raises are rendered
through the definitions layer in `src/`.
