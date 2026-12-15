# Build log - GhostScan QNX

## 2026-12-04: the distress call - crash locator beacon + distress message through a server (Daniel's addition, 2026-12-04 03:48)

**Status: portable core addition, built and host-tested.
Same standing line as every chunk so far: NOT yet compiled
under the QNX SDP.**

Daniel, minutes after the safety set landed: "Add crash
locator beacon and distress message thru a server also."
Built as the tail of section 12, inside the same safety
module (include/safety.h + src/safety.c + tests/test_safety.c)
- no new module, no new push: the distress flow never touches
the vehicle model's outbox; its channel is the server link,
modeled as a contract feed the same way the sensors are
(link up/down a level input, the server's ack a one-shot
input, both filled by whoever feeds the bench or the car).
Suite totals: 1579 -> 1695 checks green (157 dtc + 417 sim +
707 contracts + 76 auth + 338 safety), clean under
-Wall -Wextra -Werror -pedantic. The sim's 416 -> 417 is its
per-scenario sweep counting SCN_DISTRESS. No standing check
was weakened or deleted; two crash-sequence tests now FIND
their CRASH record instead of assuming it is the log's last
(the distress QUEUED/SENT records seal on the same tick the
sequence completes, after the CRASH record - the assertions
on the record itself are unchanged). BUS_CONTRACT_VERSION
does not move: bus/PPS carriage of the distress state rides
Items 2/5 with the rest of the safety state.

- **Arming.** When a crash sequence completes (the phase
  reaches DONE for a crash_count the flow has not served),
  the distress flow arms - from IDLE, or from ACKED when a
  later crash completes. A second crash completing while a
  message stands QUEUED refreshes that message in place
  (same serial; the newest crash is the one the call
  describes). A second crash completing while a message
  stands SENT does not displace it - the first call for help
  is the one being beaconed, and the newer crash's own CRASH
  record stands on its own.
- **The payload (safety_distress_msg_t).** Serial (1 for the
  first call, counting up), GPS latitude/longitude from the
  vehicle model's own sensors with the tick the position was
  taken, queued/sent/ack ticks, the crash's magnitude and
  grade (SAFETY_DISTRESS_GRADE_CRASH - the flow arms only on
  a completed crash sequence), the crash's position, the
  witness-log index of the sealed CRASH record the message
  serves (-1 when the log refused that record - the call for
  help does not depend on log space), and an opaque vehicle
  descriptor copied verbatim from a contract input at arming
  (max 32 bytes; none handed in, none carried - nothing is
  invented to fill the field).
- **Dispatch.** QUEUED -> SENT -> ACKED. QUEUED with the
  link down: a send attempt every SAFETY_DISTRESS_RETRY_TICKS
  (10), counted in distress_retry_count, never recorded per
  attempt and NEVER dropped - store-and-forward; the message
  persists in state, readable through safety_distress_get(),
  until it sends. The send, when the link returns, refreshes
  the position first: what goes out is where the car is when
  the words leave, not where it was when they were queued.
  SENT and unacknowledged: the locator beacon re-sends every
  SAFETY_DISTRESS_BEACON_TICKS (30), each re-send refreshing
  the position (a towed or rolling wreck reports where it is
  now) and counting in distress_beacon_count. The ack (the
  one-shot input, consumed by the run like the impact mask)
  lands ACKED and stops the beacon.
- **The witness.** Every transition seals a DISTRESS record:
  SAFETY_WF_QUEUED / SENT / BEACON / ACKED, one per record,
  carrying the crash's position and magnitude and, in the
  record's gap_id field, the CRASH record's witness index
  (0xFF when that record was refused). Retries are the one
  dispatch event NOT recorded - the count is their record.
- **Proof.** Rig tests: link-up crash queues and sends on
  the same tick (QUEUED seals before SENT), payload fields
  read back against the GPS feed and the CRASH record; a
  second crash after ack arms serial 2. Store-and-forward:
  25 dead ticks leave the message QUEUED with retries
  counted and no SENT record; the position moves while
  queued and the send carries the new one; the beacon fires
  on interval with a fresher position still; the ack stops
  it; the log's transition order reads QUEUED < SENT <
  BEACON < ACKED. Refresh-while-queued, no-crash-no-call
  (a hit-grade impact and a stray ack change nothing), and
  the descriptor (verbatim copy; absent descriptor carries
  none) are pinned too. Sim SCN_DISTRESS runs the whole
  story: crash at tick 30 through the safety feed only (no
  vehicle outbox event - the two-pushes sweep still holds),
  link down until tick 90, halt at 35, tow creep from tick
  60, send on the link's return with the moved position,
  ack at tick 110; a twin run reproduces it exactly.
- **Unspecified, named not invented.** The build list names
  no server: no endpoint, no wire format, no recipient, and
  no source for the retry/beacon intervals - the intervals
  live in safety.h as named bench constants
  (SAFETY_DISTRESS_RETRY_TICKS / SAFETY_DISTRESS_BEACON_TICKS,
  in the core's tick language). The vehicle descriptor's
  content is the platform's business; this module carries
  the bytes it is handed and invents none. No VIN, no owner
  name, no phone number exists anywhere in the payload.

## 2026-12-04: the safety set - damage sensors + diagram, parking-lot hit, fire suppression, crash sequence (Daniel's priority call, 2026-12-04)

**Status: portable core addition, built and host-tested.
Same standing line as every chunk so far: NOT yet compiled
under the QNX SDP.**

Daniel's call at 03:35: "the safety features are going to
be the reason for a trophy in this build, by judge eyes so,
they are going to be a must." The Dec-1 design-only subjects
9-12 move to the front of the work order (finish plan Item
6A) and are built here as ONE module - include/safety.h +
src/safety.c, a sibling of the vehicle-state model with its
own state and per-tick input feed - plus a new suite,
tests/test_safety.c. Suite totals: 1353 -> 1579 checks green
(157 dtc + 416 sim + 707 contracts + 76 auth + 223 safety),
clean under -Wall -Wextra -Werror -pedantic. The sim's 413
-> 416 is its per-scenario sweep loop counting the three new
scenarios; no existing check was weakened or deleted, and
BUS_CONTRACT_VERSION does not move - bus/PPS carriage of the
safety state rides the process-split/face items, like every
surface before it.

- **The sealed witness log (the spine).** Append-only by
  construction: records are written whole, in order, and no
  API anywhere edits, removes, or reorders one - the read
  side hands out copies. Capacity 32; a full log refuses the
  append and counts the refusal (witness_overflow), so even
  the loss is on the record. Kinds: DAMAGE, GAP_OPEN,
  GAP_CLOSE, SUPPRESSION, CRASH.
- **Damage sensors + the diagram (section 9).** Eight
  perimeter positions (ids append-only). A registered impact
  carries tick, position, magnitude into a DAMAGE record and
  onto the diagram: orange CONTACT under the hit line, red
  HIT at or above it - the boundary is the core's own
  VS_SHOCK_ALERT_MIN (2.5) and crash grade is
  VS_SHOCK_DEPLOY_MIN (6.0), one magnitude language for the
  whole car. A brush under 0.5 registers nothing. A later
  contact never downgrades a hit. Owner clear is per
  position; the log keeps what the diagram forgets. The
  owner-tier shutdown seals GAP_OPEN; re-enabling seals
  GAP_CLOSE with the same gap_id - two records, so neither
  is ever edited to complete the other - and while the
  sensors are down, impacts register nothing at all.
- **The parking-lot hit (section 10).** Parked is read from
  the vehicle truth (engine off + doors locked), never a
  second copy. A hit-grade impact while parked wakes the
  struck position's cameras (recording + face/plate zoom
  flags - the cameras and the vision are a platform piece,
  named as such in the header) and sets SAFETY_WF_CAMERA on
  the SAME DAMAGE record: diagram + footage on one sealed
  event, as designed. A contact while parked, or a hit while
  driving or unlocked, wakes nothing. Acknowledge stops the
  cameras (the vs_tamper_ack pattern); the record is
  byte-identical afterwards, and the tests memcmp it. The
  set pushes NOTHING - a parked hit is tamper-grade, so the
  owner being told rides section 8's existing push; the
  outbox stays at its two legal types, pinned by test.
- **Fire suppression (section 11).** Ten zones. A valve
  fires only on direct flame heat at that valve and only
  the burning zone discharges; a spent valve never refires;
  the melt input makes the melt point the nozzle and dumps
  the whole tank there (SAFETY_WF_MELT). Every discharge is
  a SUPPRESSION record and shows on the diagram
  (suppression_shown, owner-clearable per zone). No volumes
  are invented - the list gives no tank size or per-zone
  share, so the tank's truth is FULL / PARTIAL / EMPTY,
  derived: melt or all-zones-spent empties it, any discharge
  spends it, and an empty tank feeds nothing.
- **The crash sequence (section 12).** An ordered state
  machine over the built pieces, one step per run after the
  first. Step 1 (windows) lands on the trigger tick: power
  present writes the vehicle model's windows_pct to 100;
  no power records SKIPPED_NO_POWER and the order moves on.
  Step 2 (belt) WAITS for the halt input - the belt is
  untouched while the car moves, pinned by test - then the
  secondary buckle releases. Step 3 isolates the battery.
  Step 4 records the suppression answer during the sequence
  (DISCHARGED / NO_FLAME); suppression itself runs every
  tick, crash or no crash. Step 5 seals ONE CRASH record
  carrying all five outcomes and their ticks. Two triggers:
  a crash-grade damage impact, or the airbags DEPLOYED with
  no grading (the deployment is the impact's own word; the
  record takes the shock magnitude and names FRONT, since a
  deployment carries no side). A completed sequence bars
  nothing - the next crash runs its own.
- **Simulator.** sim_engine carries the safety state + feed
  (refilled clean each tick, power on) and runs safety_run
  after the vehicle automations. New scenarios SCN_DAMAGE
  (contact left, hit rear), SCN_PARKING (parked posture
  forced; hit right at tick 30), SCN_FIRE (flame at zone 3,
  melt at zone 7). SCN_CRASH now also feeds the front
  crash-grade impact and raises the halted input from tick
  120, so the sequence runs its full order inside the
  existing scenario - its belt step lands only after the
  halt, and the outbox still carries exactly the one
  deployment push.
- **What the build list leaves unspecified** (named in the
  finish-plan work record, not invented here): the sensor
  positions/count in section 9 (the model fixes eight), the
  numeric severity scale (aligned to the core's shock lines
  instead), camera count/recording duration/footage format
  in section 10 (platform piece), the zone-to-perimeter
  mapping, tank size, and agent in section 11, and the
  power/halt feeds' vehicle sources in section 12 (contract
  inputs here).

## 2026-11-22: the eight-feature set - airbags, voice intents, fender lights, servo leveling, fuel economy, rear tint, GPS hazards, radar

**Status: portable core addition, built and host-tested.
Same standing line as every chunk so far: NOT yet compiled
under the QNX SDP.**

Daniel named five features in one breath, then two more,
then "can we add radar lol" - yes. All eight built whole in
one pass, each plumbed state -> contract -> PPS -> sim ->
tests in the headlights pattern. Suite totals: 830 -> 1353
checks green (157 dtc + 413 sim + 707 contracts + 76 auth),
clean build under -Wall -Wextra -Werror -pedantic.
BUS_CONTRACT_VERSION bumps 3 -> 4: the snapshot gained all
the fields below (size 600 -> 776 - the new doubles outgrew
the tail padding), control ids 16-20 and sensor ids 5-10
appended, nothing renumbered.

- **Airbags (SRS).** Actuators airbags_status
  (OK/FAULT/DEPLOYED), airbag_fault_lamp, airbag_deploy_count;
  sensor input srs_fault (BUS_SENSOR_SRS_FAULT = 5). The
  shock rule splits at VS_SHOCK_DEPLOY_MIN (6.0, above the
  2.5 tamper line): a crash-grade hit deploys - latched,
  counted, and emits VS_EVENT_AIRBAG_DEPLOYED - and does NOT
  also raise tamper; a 4.2-class hit stays tamper-only with
  the bags OK. Deployment is the design's SECOND named push:
  MSG_PULSE_AIRBAG_CODE (0x41) joins MSG_PULSE_TAMPER_CODE,
  and the PPS alerts object now carries the tamper state and
  the airbag state and nothing else (7 lines; the purity
  test's line pin moved 4 -> 7 with the design change). An
  SRS module fault sets FAULT + lamp, no event, clears when
  the module reports healthy. No DTC codes invented -
  manufacturer SRS codes stay classified-never-guessed.
  Sim: SCN_CRASH (8.5 hit + the usual soft bump that must
  add nothing).
- **Voice commands - intent layer only.** New
  include/voice_intents.h + src/voice_intents.c. Maps a
  recognized phrase to an EXISTING bus control command:
  hazards on/off, locator ping/off, HVAC off/heat/AC,
  climate set, fan set, gauge theme by name (all five
  designs, arg0 = the THEME_* id), fender lights on/off.
  Speech recognition is a later platform piece and the
  header says so; authorization is unchanged - intents land
  on the same signed control path. Matching is exact after
  normalization (case folded, whitespace collapsed,
  trailing punctuation dropped), with a "%d" slot for the
  numeric intents. Spoken setpoints are Fahrenheit,
  converted here to the bus's tenths-of-C (72 F -> arg0
  222); fan percent outside 0-100 and setpoints outside
  40-95 F are NO_MATCH, never a clamped guess. Unknown
  phrases return VOICE_INTENT_NONE. There is deliberately
  no headlight intent: the command set has no headlight
  override, so there is nothing legal for it to land on.
- **Inner fender well lights.** Actuator fender_lights_on
  plus an override state (FOLLOW / FORCE_ON / FORCE_OFF);
  commands BUS_CTL_FENDER_LIGHTS_ON/OFF (16/17). The
  coupling, as a deliberate rule in the header bullets:
  under FOLLOW, hazards on while dark (lux at or below the
  60-lux headlight threshold) lights the fender lamps with
  the hazards; a manual set applies at once and HOLDS
  against the coupling; the hold releases back to FOLLOW
  when the hazards switch off, so the next roadside stop
  starts clean.
- **Auto leveling - servo, not air.** Sensors
  veh_pitch_deg / veh_roll_deg (one SENSOR_SET id,
  BUS_SENSOR_PITCH_ROLL = 6, value/aux). Four corner servo
  actuators (servo_fl/fr/rl/rr_pct, neutral 50). The
  controller is stateful: inside the +-0.5 deg deadband the
  positions HOLD and at_level is set; outside it, each run
  walks the corners by a proportional step (0.5 pct/deg,
  capped 20 pct/run, clamped 0-100) - pitch drives the
  axles against each other, roll the sides. Sim SCN_SLOPE
  closes the loop: the overlay recomputes the measured
  slope from the servo stance, so the body settles into
  the deadband and stays.
- **Fuel economy.** New live input fuel_rate_lph.
  Instant readout in mpg (US units): speed / burn with the
  km->mi and L->gal conversions in the header. Parked
  value is defined, not accidental: speed 0 reads 0.0 mpg
  (burning fuel, going nowhere - honest), and no flow
  measured also reads 0.0; no divide by zero anywhere.
  Trip accumulators (trip_distance_km, trip_fuel_used_l)
  integrate once per automations run, locator-countdown
  style; trip_economy_mpg derives from them;
  BUS_CTL_TRIP_RESET (20) zeroes the trip only. The sim's
  base drive now burns fuel by load + speed (~7.5 L/h at
  the 100 km/h cruise, ~31 mpg); unit tests pin 60 mph at
  2 gal/h to exactly 30.0 mpg.
- **Rear window auto tinting.** Actuator rear_tint_pct +
  rear_tint_auto. In AUTO the tint is a direct function of
  the LDR in the bright band: clear at VS_TINT_LUX_START
  (800) or below, full at VS_TINT_LUX_FULL (2500) or
  above, linear between, clear again in darkness.
  BUS_CTL_REAR_TINT_SET (18, arg0 = pct, REJECTED
  out-of-range like the fan - never clamped) holds a
  manual level against the rule; BUS_CTL_REAR_TINT_AUTO
  (19) hands it back. Sim SCN_GLARE rides the light up to
  3000 lux and back down to dusk.
- **GPS navigation - hazard layer.** Sensors gps_lat_deg /
  gps_lon_deg / gps_heading_deg (SENSOR_SET ids 7/8,
  value/aux). The hazard model: a record {kind
  POTHOLE/BAD_TAR/DANGEROUS/ROADWORK, severity 1-3,
  lat/lon, radius_m} in a fixed 16-entry table loaded via
  vs_hazard_add (-1 bad report, -2 full). Where reports
  come from is a later data piece, and turn-by-turn/maps
  are a later platform piece - both named as such in the
  header. The derive step picks the nearest hazard whose
  centre is within VS_HAZARD_WARN_M (500) plus its radius
  (haversine, vs_distance_m) and publishes hazard_ahead
  {active, kind, severity, distance_m} - PULLED from PPS
  state, never pushed. The table itself stays model-side,
  like the DTC definition table: the snapshot carries
  position + readout, and a restore starts with an empty
  table for the data layer to load again. Sim SCN_NAV
  drives due north past planted roadwork (off-line, nearer
  first) and an on-line pothole: nearest selection flips,
  distance follows to the pass, readout clears behind.
- **Radar.** Sensors radar_fwd_distance_m (no-target =
  VS_RADAR_NO_TARGET_M, -1), radar_fwd_rel_speed_mps
  (positive = closing), radar_blind_left/right
  (SENSOR_SET ids 9/10, value/aux). Readouts: a forward
  obstacle inside VS_RADAR_RANGE_M (150) publishes
  fwd_obstacle {active, distance}; collision_warning when
  actually closing AND (range under VS_RADAR_MIN_GAP_M,
  8 m, OR time-to-collision under VS_RADAR_TTC_WARN_S,
  3 s). Blind spots ride as-is. All PULLED from PPS state -
  the pushes stay tamper + airbag. The model consumes
  radar target reports; the radar hardware is a platform
  piece, the same split as GPS position. Sim SCN_TRAFFIC:
  a slower vehicle closes 120 m -> 8 m (warning on the TTC
  crossing), pulls away past 150 m, and a left-only
  blind-spot pass flags only that side.
- **Test pins that moved with documented design changes**
  (the headlights procedure): BUS_CONTRACT_VERSION 3 -> 4;
  snapshot/reply sizes 600/616 -> 776/792; the command
  coverage set 15 -> 20 ids; the push-law sim test now
  proves the outbox only ever carries TAMPER or
  AIRBAG_DEPLOYED (SCN_SHOCK one tamper, SCN_CRASH one
  deployment, everything else silent); alerts purity
  4 -> 7 lines. No existing check was weakened or deleted.
  One defect from the first pass was caught by the build:
  the hazard API declarations sat above the state struct
  in vehicle_state.h and are now declared with the rest of
  the model API below it.

## 2026-11-22: auto headlights on the LDR (Daniel's word, 2026-11-22)

**Status: portable core addition, built and host-tested.
Same standing line as every chunk so far: NOT yet compiled
under the QNX SDP.**

Daniel named the feature ("auto dummy headlights bro with
ldr" / "Auto dimmm") the night after chunk 4b: headlights
that answer the same ambient-light sensor the dash dim
already reads. Built whole, in the state model's existing
style:

- New actuator `headlights_on` in vs_actuators_t, driven by
  a new rule in vs_automations_run() right after the dim
  rule, off the same lux reading. Unlike the dim - a direct
  function of light - the headlights run with HYSTERESIS:
  on at VS_HEADLIGHT_LUX_ON (60 lux) or below, off at
  VS_HEADLIGHT_LUX_OFF (120 lux) or above, and between the
  thresholds the flag holds its previous value. The flag is
  the rule's memory, so a streetlight or a tunnel mouth
  cannot flicker the lights. Both thresholds sit inside
  the dim band (40-400): the lights come on before the dash
  reaches full dim and stay on until the light is clearly
  back. Power-on default is off: vs_init parks at 750 lux
  and the flag starts 0.
- Carried through every layer dash_dim_pct crosses, the
  same way: the bus snapshot gains `act_headlights_on`
  (both conversion directions) and the PPS state object
  publishes/parses `headlights_on`. The snapshot field is
  a byte flag in the tail padding, so the struct's size
  (600) and every existing offset are unchanged - but the
  snapshot gained a field, so BUS_CONTRACT_VERSION bumps
  2 -> 3 per the header's own rule, and the test pin moves
  with it. Carrying the flag on the wire matters beyond
  display: a snapshot restore or PPS parse hands the rule
  back its hysteresis memory instead of resetting it.
- Simulator: SCN_DUSK already drove ambient light from
  780 down to 15 lux; the ramp crosses the 60 lux
  on-threshold on the way down, so a DUSK run now ends with
  the dash dimmed AND the headlights on (asserted in
  test_sim). sim_state_hash covers headlights_on, keeping
  its "everything observable" claim true.

Tests (clean build, gcc -std=c99 -Wall -Wextra -Werror
-pedantic):

    test_dtc_defs: 157 checks, 0 failures - ALL TESTS PASSED
    test_sim: 220 checks, 0 failures - ALL TESTS PASSED
    test_contracts: 377 checks, 0 failures - ALL TESTS PASSED
    test_auth: 76 checks, 0 failures - ALL TESTS PASSED
    Total: 830 checks, 0 failures

test_sim grew 208 -> 220: DUSK asserts the lights at both
ends of the ramp, and a new test_headlights() walks the
hysteresis directly - off in the bright default, on at the
on-threshold, holding on through 90/119 lux rising, off at
the off-threshold, holding off through the same 90 lux
falling. test_contracts grew 373 -> 377: the fixture sets
headlights_on and both round-trips (bus snapshot, PPS
state) assert it survives, plus the PPS text carries
"headlights_on::1". No existing check was weakened or
deleted; the only edited pin is BUS_CONTRACT_VERSION
2 -> 3, which the contract's own bump rule requires.

## Chunk 4b - 2026-11-21: locator manual shut-off + hazards + heater controls (Daniel's word, 2026-11-21)

**Status: portable core additions, built and host-tested.
Same standing line as every chunk so far: NOT yet compiled
under the QNX SDP - that proof waits on the SDP install.**

Three owner controls Daniel named the same morning, folded
into one delivery:

- LOCATOR_OFF - the manual shut-off for the parking-lot
  locator blink ("You can manually shut it off tho right").
  As built through chunk 3, a blink ended only when its own
  25-second timer ran out. Now BUS_CTL_LOCATOR_OFF lands on
  vs_locator_off(): the blink stops immediately, seconds-left
  zeroed, and a shut-off with no blink running is a harmless
  no-op. Cancel semantics ride the existing edge rule for
  free: locator_armed is deliberately NOT touched - a
  proximity-fired blink already consumed its edge, so a
  cancelled blink cannot re-fire while the owner stays inside
  the 50 ft radius, and leaving/re-entering re-arms exactly
  as after a natural end. The matching start side,
  vs_locator_ping() (BUS_CTL_LOCATOR_PING), was made explicit
  at the same layer: full window, timer-ended, works from
  anywhere - the command is the owner's, authorized upstream.
- HAZARDS_ON / HAZARDS_OFF - the hazard flashers as their own
  manual control (hazards_active). Purely manual: no
  automation reads or writes the flag. Independent of the
  locator blink by construction - separate lamps, separate
  state - and the tests hold both directions: hazards never
  start/stop a blink, locator controls never touch hazards.
- HVAC_OFF / HVAC_HEAT / HVAC_AC / HVAC_FAN_SET - the cabin
  climate as a trio of controls (Daniel: "Ac/heat I mean").
  HVAC_* set the mode (hvac_mode: OFF/HEAT/AC) and ONLY the
  mode; CLIMATE_SET stays the temperature setpoint both HEAT
  and AC aim at; HVAC_FAN_SET carries the blower level 0-100
  in arg0. Mode, setpoint, and fan are independent state and
  survive each other's changes. The fan range rule is REJECT,
  never clamp: out-of-range returns -1 at the state layer
  (BUS_STATUS_ERR_OUT_OF_RANGE on the wire) and the level is
  left exactly as it was.

How the commands land: there is no dispatcher in the portable
core yet - owner-initiated state changes live in the state
model, the vs_tamper_ack() pattern from chunk 2. Chunk 4b
adds one function per command there (vs_locator_ping,
vs_locator_off, vs_hazards_set, vs_hvac_set_mode,
vs_hvac_set_fan); the future resource manager's SEND_COMMAND
handler calls them, the same path LOCATOR_PING was always
pointed at.

Contract discipline: command ids are APPEND-ONLY -
LOCATOR_OFF=9, HAZARDS_ON=10, HAZARDS_OFF=11, HVAC_OFF=12,
HVAC_HEAT=13, HVAC_AC=14, HVAC_FAN_SET=15; ids 1-8 are
pinned to their values by a new test block, so a renumber
fails the build. The new state rides the same publication
paths the locator took in chunk 3: the bus snapshot mirror
(hazards_active, hvac_mode, hvac_fan_pct) and the PPS state
object - which changes the snapshot's shape, so
BUS_CONTRACT_VERSION bumps 1 -> 2 per the header's own rule
(snapshot 592 -> 600 bytes, GET_STATE reply 608 -> 616).
The sim state hash covers the new fields, keeping its
"everything observable" claim true.

Tests (clean build, gcc -std=c99 -Wall -Wextra -Werror
-pedantic):

    test_dtc_defs: 157 checks, 0 failures - ALL TESTS PASSED
    test_sim: 208 checks, 0 failures - ALL TESTS PASSED
    test_contracts: 373 checks, 0 failures - ALL TESTS PASSED
    test_auth: 76 checks, 0 failures - ALL TESTS PASSED
    Total: 814 checks, 0 failures

test_sim grew 97 -> 208: proximity blink killed at ~5 s and
held dead for the rest of the window plus margin while the
owner stays inside; no-op off; exit + re-entry fires again;
ping from anywhere, timer-ended; hazards/locator independence
both directions; HVAC mode/setpoint/fan independence; fan
boundaries 0/100 legal, 101/-1 rejected unmoved.
test_contracts grew 271 -> 373: the 15-command coverage set
with pairwise distinctness, the append-only value pins,
version == 2, the new size pins, and snapshot + PPS
round-trips carrying the new fields field-exact.

Docs: sim/README.md gained the manual-controls sentence
where the locator is described. The main README never
described the blink, so it was left as it was.

## Chunk 4 - 2026-11-21: owner-device auth core (RotationCert, fixed)

**Status: auth core built and host-tested. NOT yet compiled
under the QNX SDP - that proof still waits on the SDP install
(myQNX license + QNX Software Center, Daniel's side). The
phone apps themselves are a later chunk; this chunk is the
portable library both sides will call - phone-side signing and
proving, vehicle-side verification and the epoch store.**

### What was built

The RotationCert scheme from the code Daniel supplied on
2026-11-21 (banked verbatim at
~/workspace/hackathons/qnx-key-rotation-cert.c, MD5
b8ef7b832c7ea2f3144e90fa10dba60f, untouched by this chunk),
rebuilt as a library with the same-day review's fix list
applied. All four fixes are in, and each has a test that would
catch its regression:

- FIX 1 - fixed byte order. The signed payload is a versioned
  byte format, 90 bytes, identical on every machine: domain
  tag at 0, epoch as BIG-ENDIAN uint64 at 10, expires_at
  big-endian at 18, identity pub at 26, rotated pub at 58.
  (The specimen memcpy'd host-endian struct fields - a cert
  minted on the phone would not have verified on the vehicle.)
  A regression test mints a cert with epoch
  0x0102030405060708 and asserts those exact bytes at those
  exact offsets.
- FIX 2 - domain separation. The literal tag "ROTATIONv1" is
  the first field inside the signed payload. An identity-key
  signature for rotation can never be replayed as a signature
  for anything else.
- FIX 3 - durable anti-replay. `src/epoch_store.c`: last_epoch
  persists in a small file (decimal ASCII, human-readable),
  written atomically - temp file, fflush + fsync, rename.
  Verification runs through
  rotation_cert_verify_and_commit(): the store advances only
  after the durable write lands; a write failure is ROT_ERR_IO
  and the cert is NOT accepted. A corrupt store file fails
  closed (ROT_ERR_IO), never silently resets to 0 - a silent
  reset would be a replay window. Tests cover: same cert
  twice (second is ROT_ERR_EPOCH_REPLAY), and a simulated
  restart (fresh store object reading from disk) still
  rejecting the old cert while the next epoch rotates in.
- FIX 4 - proof of possession, DECIDED and implemented. The
  specimen left it open; X25519 keys cannot sign, so a copied
  cert alone proves nothing about who holds the new private
  key. Decision: possession is proven explicitly at the first
  handshake after a rotation. The vehicle sends a fresh
  ephemeral X25519 public key + a fresh 32-byte challenge; the
  phone answers proof = SHA-256("ROTATIONv1-POP" ||
  challenge || X25519 shared secret || new working pub); the
  vehicle derives the same secret from its ephemeral private
  key and compares in constant time. Tests: the real holder
  proves; a different private key's proof fails (ROT_ERR_POP);
  a genuine proof replayed against a fresh challenge fails.

Files: `include/rotation.h` + `src/rotation.c` (keygen, cert
create/verify, PoP prove/verify), `include/epoch_store.h` +
`src/epoch_store.c` (the durable store), `tests/test_auth.c`.
The side split is documented in the header: identity keygen,
cert create, and PoP prove are PHONE side (every private key
stays on the phone); verify, verify-and-commit, the epoch
store, and PoP verify are VEHICLE side.

The specimen's bool is now an honest enum: ROT_OK,
ROT_ERR_MALFORMED, ROT_ERR_IDENTITY, ROT_ERR_BAD_SIGNATURE,
ROT_ERR_EXPIRED, ROT_ERR_EPOCH_REPLAY, ROT_ERR_POP,
ROT_ERR_IO, ROT_ERR_CRYPTO - because "expired", "replayed",
and "forged" are three different conversations with the owner.

### Decisions made in this chunk

- Time is a parameter. create() takes expires_at and verify()
  takes now, both Unix seconds, instead of calling time()
  inside the library (the specimen baked time() in). Bench,
  vehicle, and tests all see identical behaviour, and the
  expired-cert test needs no clock games.
- Verification check order: identity, epoch, expiry, then
  signature - cheap structural rejections before cryptography,
  and the log line names the most specific cause.
- Epoch store format is decimal ASCII + newline on purpose:
  a tech with a shell can read a vehicle service's
  anti-replay state without a tool.

### Test output (real, from a clean build)

```
$ make test
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_dtc_defs src/dtc_defs.c tests/test_dtc_defs.c
./build/test_dtc_defs
test_dtc_defs: 157 checks, 0 failures
ALL TESTS PASSED
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -Isim -o build/test_sim src/dtc_defs.c src/vehicle_state.c sim/sim_engine.c tests/test_sim.c
./build/test_sim
test_sim: 97 checks, 0 failures
ALL TESTS PASSED
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_contracts src/dtc_defs.c src/vehicle_state.c src/gauge_themes.c src/bus_contract.c src/pps_format.c tests/test_contracts.c
./build/test_contracts
test_contracts: 271 checks, 0 failures
ALL TESTS PASSED
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_auth src/rotation.c src/epoch_store.c tests/test_auth.c -lcrypto
./build/test_auth
test_auth: 76 checks, 0 failures
ALL TESTS PASSED
```

76 auth checks cover: the exact big-endian payload bytes at
the documented offsets; a valid cert verifying and advancing
the store; tampered payload and tampered signature rejected
as bad signature; a foreign identity's cert rejected as
identity mismatch, and the same cert with the real identity
pub pasted over it rejected as bad signature; an expired cert
rejected as expired; replay rejected in-session and across a
simulated restart; the store refusing non-advancing commits
and failing closed on corruption; proof of possession by the
real holder, failure for a wrong key, and failure for a proof
replayed against a fresh challenge.

## Chunk 3 - 2026-11-21: interface contracts (bus, message passing, PPS, gauge themes)

**Status: contracts built and host-tested. NOT yet compiled
under the QNX SDP - that proof still waits on the SDP install
(myQNX license + QNX Software Center, Daniel's side). Nothing
in this chunk contains QNX code; the contracts are portable
C99 headers plus small portable implementations, with the QNX
mechanism each piece maps to documented in comments. The
processes that speak these contracts are a later chunk.**

### What was built

- Bus contract: `include/bus_contract.h` + `src/bus_contract.c`.
  The resource manager's whole agreement: path space
  (/dev/vehicle/state, /dev/vehicle/dtcs, /dev/vehicle/control,
  /dev/vehicle/sensors), a versioned message header
  (BUS_CONTRACT_VERSION 1) that every reply echoes, status
  codes, and four commands - GET_STATE, GET_DTCS (per set),
  SEND_COMMAND, SENSOR_SET (the bench feed that lets the demo
  dial in rain, dusk, a shock, a walk-up). SEND_COMMAND carries
  the owner-tier control set, one id per feature from Daniel's
  remote list: LOCK, UNLOCK, WINDOWS_SET (aggregate %),
  CLIMATE_SET (tenths of a degree on the wire), ENGINE_START,
  ENGINE_STOP, LOCATOR_PING - plus SET_GAUGE_THEME, so the
  phone can switch gauge designs. The live camera feed is
  deliberately NOT a bus command: a feed is a stream on the
  phone link, not a vehicle-bus control.
- Message protocol: `include/msg_proto.h`. The native
  message-passing shapes between the definitions service and
  the cockpit face: DTC_LOOKUP (request a code, receive the
  full definition - or, for an undefined code, the honest
  classification: letter + scope, so the face never shows a
  bare code) and STATE_DIGEST (counts per DTC set + headline
  live values + the flags that change what the dash draws).
  One pulse: MSG_PULSE_TAMPER_CODE, the single legal push,
  carrying no payload - the face pulls details from the PPS
  alerts object. Reply string fields are sized from the
  definitions layer's measured maxima (system 37, meaning 192,
  check-first 170 chars) with headroom: 48 / 224 / 192.
- PPS layout + encoding: `include/pps_layout.h` +
  `src/pps_format.c`. Four objects: /pps/vehicle/state (live
  values, sensors, actuators), /pps/vehicle/dtcs (counts +
  one attribute per code), /pps/vehicle/alerts (the tamper
  state and ONLY the tamper state - the pull-not-push law made
  structural), /pps/vehicle/theme (active gauge design). A
  formatter/parser pair speaks byte-exact PPS string encoding
  (key::value, one per line); doubles ride on %.17g so a
  strtod() parse reproduces the identical value. Parsers apply
  only their own object's attributes and ignore unknown ones -
  a newer publisher never breaks an older reader.
- Gauge themes: `include/gauge_themes.h` + `src/gauge_themes.c`.
  Daniel's switchable gauge designs (2026-11-21) as data: five
  designs, each an id + display name + one-line description -
  Classic, Sport, GhostTech Designz (his brand, his spelling),
  Night, and BlackBerry QNX (the sponsor's brand as a gauge
  face, a nod to the judges; added on Daniel's word at 07:50,
  mid-chunk). The active theme lives in gauge_ui_state_t -
  UI state beside the vehicle state, NOT in vehicle_state_t:
  the vehicle does not have a gauge face, the cockpit does.
  Power-on default is GhostTech Designz. Rendering is the
  cockpit-face chunk's work; this chunk is the contract.

### Test results (real output, host gcc, -std=c99 -Wall -Wextra -Werror -pedantic)

```
$ make test
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_dtc_defs src/dtc_defs.c tests/test_dtc_defs.c
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -Isim -o build/test_sim src/dtc_defs.c src/vehicle_state.c sim/sim_engine.c tests/test_sim.c
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_contracts src/dtc_defs.c src/vehicle_state.c src/gauge_themes.c src/bus_contract.c src/pps_format.c tests/test_contracts.c
./build/test_dtc_defs
test_dtc_defs: 157 checks, 0 failures
ALL TESTS PASSED
./build/test_sim
test_sim: 97 checks, 0 failures
ALL TESTS PASSED
./build/test_contracts
test_contracts: 271 checks, 0 failures
ALL TESTS PASSED
```

The 271 new checks cover: every wire struct's size pinned to
the byte (snapshot 592, GET_STATE reply 608, lookup reply
488, digest reply 72, and the rest) - a layout drift fails
the build and forces a contract version bump; the reply
string capacities against the definitions table's real
longest strings; the path constants; command-id coverage
(every remote control feature has exactly one id, all ids
distinct); a snapshot round-trip through
bus_snapshot_from_state/to_state on a fully populated state
(codes in all three sets, a queued tamper event, every
actuator off default); a PPS round-trip across all three
state objects, field by field, doubles exact; alerts-object
purity (exactly 4 lines, tamper only - no "rpm", no codes,
no set names); the encoding rule (a value carrying a newline
or carriage return, and a key carrying ':', are refused with
nothing written; a too-small buffer fails cleanly; malformed
text fails the parse; unknown attributes are ignored);
theme-table integrity (5 designs, every id resolves fully
populated, names unique, "GhostTech Designz" and
"BlackBerry QNX" exact); the UI-state switch (bad id refused,
state unchanged); and the theme's PPS round-trip, including
a corrupt id (99) never half-switching the face.

### Decisions made in this chunk

- vehicle_state_t never goes on the wire. It carries size_t
  fields and runtime bookkeeping, so GET_STATE returns
  bus_state_snapshot_t, a fixed-width mirror, converted in
  bus_contract.c. Two bookkeeping pieces are reconstructed on
  restore, not restored: pending-promotion streaks restart
  at 0 (a restored pending code must repeat to mature, like
  a fresh sighting), and locator_armed is re-derived from
  the proximity rule (armed exactly when the owner is
  outside the 50 ft radius) - both held by tests.
- PPS illegal characters are REJECTED, never escaped. Every
  value this layer publishes is machine-generated from a
  safe alphabet (numbers, canonical codes, enum values, our
  own theme names); free text never crosses PPS in this
  design - definitions travel by message passing instead.
- The events outbox is not published over PPS. Events are
  consumed from the state owner (and the tamper event also
  rides the snapshot and the pulse); PPS carries state, not
  a broadcast history.
- Theme ids are contract-stable: they travel in the control
  command and the PPS theme object, so designs are only ever
  appended, never renumbered.
- Struct sizes are pinned for the host (LP64) ABI in the
  tests. QNX targets share the fixed-width discipline; if a
  target ABI ever disagreed, the size asserts - not a car -
  would be the thing that finds out.

## Chunk 2 - 2026-11-21: vehicle-state model + simulator engine

**Status: portable core built and host-tested. NOT yet compiled
under the QNX SDP - that proof still waits on the SDP install
(myQNX license + QNX Software Center, Daniel's side). Nothing in
this chunk contains QNX code; the state model and simulator are
the portable spine the QNX services will share.**

### What was built

- Vehicle-state model (portable C99): `include/vehicle_state.h` +
  `src/vehicle_state.c`. One `vehicle_state_t` is the whole truth
  about the vehicle:
  - Live data, OBD-II Mode 01 style and units: rpm, speed (km/h),
    coolant and intake temperature, throttle %, engine load,
    fuel level, fuel pressure, manifold pressure, system voltage,
    odometer.
  - The three DTC sets - stored, pending, permanent - each a
    fixed-size set of canonical 5-char codes with add / remove /
    contains, validated through chunk 1's `dtc_normalize()`.
  - Sensor inputs: moisture (0-100), ambient light (lux), shock
    (magnitude + tick + unconsumed flag), owner proximity
    (distance in feet + authorized-key-present flag; proximity
    alone never counts without the key).
  - Actuator / automation state: wipers (off / intermittent /
    low / high), dash dim (0-100), tamper alert (raised flag +
    total count), locator blink (active + seconds remaining),
    plus remote-feature state - door locks, windows, climate
    setpoint, engine running.
  - The events outbox, with the presentation law encoded in the
    type system: `VS_EVENT_TAMPER` is the only event type that
    exists. Diagnostics are pulled from state, never pushed; the
    outbox's only writer is the tamper automation.
- Promotion rule, defined here and held by the tests: a pending
  fault is promoted to stored when raised on 2 consecutive ticks
  (`vs_fault_raise()` once per tick, `vs_tick_end()` to close the
  tick). A pending fault not raised on the next tick is dropped -
  it did not repeat, so it never matures. `vs_fault_clear()` is
  the scan-tool clear: pending + stored, never permanent.
- Automations as pure functions of state (`vs_automations_run()`),
  the same rules the QNX services will run: moisture >= 30 turns
  the wipers on and the level scales (intermittent / low / high
  at 30 / 50 / 75); dash dim is a direct function of ambient
  light (0 at >= 400 lux, 100 at <= 40 lux, linear between); a
  shock at or above 2.5 raises the tamper alert and emits
  exactly one event (a softer bump is consumed silently); the
  locator blink is edge-triggered on entering 50 ft with the
  authorized key and runs 25 s (inside Daniel's 20-30 s window),
  never retriggering while the owner stays inside.
- Simulator engine: `sim/sim_engine.h` + `sim/sim_engine.c`.
  Deterministic and tick-based: fixed 1-second timestep, own
  xorshift32 PRNG seeded at init, no wall clock, no `rand()`.
  A canned healthy drive (warm-up idle, accelerate, cruise,
  slow down) evolves the state plausibly - rpm / speed / load
  coherent, temperatures soaking up, fuel falling, odometer
  climbing - and named scenarios bend it, selected by id:
  SCN_HEALTHY, SCN_MISFIRE (P0301 raised every tick from tick
  60, rpm stumbles on a fixed pattern), SCN_LEAN (rail pressure
  sags from tick 45, throttle compensates, P0171 from tick 60),
  SCN_RAIN (moisture climbs to 88), SCN_DUSK (light falls to
  near dark), SCN_SHOCK (one 4.2 hit at tick 30, one 1.2 bump at
  tick 90 that must not alert), SCN_PROXIMITY (the owner's
  device walks 200 ft -> 18 ft -> 200 ft; key presence is the
  scenario default and can be forced off by the caller).
  `sim_state_hash()` hashes every observable, so two runs with
  the same seed and scenario must hash identically.
- Host tests: `tests/test_sim.c`, wired into `make test` as a
  second suite alongside chunk 1's. The Makefile's `test` target
  now builds and runs both.

### Test results (real output, host gcc, -std=c99 -Wall -Wextra -Werror -pedantic)

```
$ make test
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_dtc_defs src/dtc_defs.c tests/test_dtc_defs.c
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -Isim -o build/test_sim src/dtc_defs.c src/vehicle_state.c sim/sim_engine.c tests/test_sim.c
./build/test_dtc_defs
test_dtc_defs: 157 checks, 0 failures
ALL TESTS PASSED
./build/test_sim
test_sim: 97 checks, 0 failures
ALL TESTS PASSED
```

The 97 new checks cover: set add/remove/contains incl.
canonicalization and malformed rejection; the promotion rule in
both directions (consecutive ticks mature a fault, a silent tick
drops it); scan-tool clear never touching permanent codes; a
600-tick healthy run with zero codes, zero events, no locator,
and a plausible drive (coolant > 80 C, charging voltage, fuel
down, odometer up); the misfire landing P0301 pending first and
stored one tick later, rendered through the definitions layer
("Cylinder 1 is misfiring", SERIOUS); the lean run landing
P0171 with rail pressure down > 60 kPa and throttle measurably
above a same-seed healthy car; rain ending at wipers HIGH, dusk
ending at dim >= 90 from 0 in daylight; the shock scenario
producing exactly one event (the soft bump adds none) and an
acknowledge that clears the flag but not the count; every
scenario run 400 ticks emitting no event type other than
TAMPER (and none at all except SCN_SHOCK); proximity with the
key firing exactly one blink episode of 24 active ticks (inside
the 20-30 s window) with no retrigger while the owner stays at
the car; the same walk with the key forced off never blinking;
determinism - same seed, same hash, including seed 0.

### Decisions made in this chunk

- Windows are ONE aggregate percentage (0 = all closed,
  100 = all fully open) - the model tracks what the driver
  commands; per-window detail, if a vehicle offers it, is a
  display concern. Recorded in the header where the field lives.
- The locator blink is 25 s - the middle of Daniel's 20-30 s
  window - and edge-triggered: the owner must leave the radius
  before it can fire again.
- Permanent DTCs: the set container offers add/remove like the
  others; the rule that a scan tool cannot clear them is kept
  one level up, in `vs_fault_clear()`, which never touches the
  permanent set. On the vehicle, the ECU's self-clear policy
  will live in the owning service the same way.
- The simulator's drive profile is a function of the tick, not
  of the PRNG - the trip's shape is identical on every run and
  only its texture (sensor noise) varies with the seed. That is
  what makes the scenario tests stable.
- `sim/README.md` updated: the simulator is no longer "planned".

## Chunk 1 - 2026-11-21: repo skeleton + DTC definitions layer

**Status: portable core built and host-tested. NOT yet compiled
under the QNX SDP - that proof waits on the SDP install (myQNX
license + QNX Software Center, Daniel's side). Nothing in this
chunk contains QNX code; that is deliberate, so the core is proven
before the target build begins.**

### What was built

- Repo skeleton: `LICENSE` (MIT, Daniel James Sielaff (GhostTech)),
  `README.md` (project, architecture, layout, host build + the QNX
  SDP target flow written as the plan), `Makefile` (`make test`),
  and `include/ src/ tests/ sim/ phone/ docs/` - the planned dirs
  carry a one-line README each saying what lands there.
- Definitions layer (portable C99, no QNX headers, no OS calls):
  `include/dtc_defs.h` + `src/dtc_defs.c`.
  - Static table of 24 SAE J2012 generic DTCs, each with system,
    plain-words meaning, severity (INFO / ATTENTION / SERIOUS /
    CRITICAL), and a what-to-check-first hint:
    P0011, P0101, P0128, P0135, P0171, P0172, P0174, P0300, P0301,
    P0325, P0335, P0340, P0401, P0420, P0442, P0455, P0500, P0507,
    P0562, P0700, C0035, C0040, U0100, U0121.
  - `dtc_lookup()` - case-insensitive, whitespace-tolerant.
  - `dtc_classify()` - any well-formed code gets its system (from
    P/C/B/U) and scope (generic / manufacturer-specific / mixed,
    from the second character) so an undefined code is answered
    honestly instead of silently.
  - `dtc_format()` - renders one code as a single dash line:
    meaning for known codes, an explicit "No definition on file"
    partial answer for unknown ones, and a format explanation for
    malformed input. Never a bare code.
- Host tests: `tests/test_dtc_defs.c`, run by `make test`.

### Test results (real output, host gcc, -std=c99 -Wall -Wextra -Werror -pedantic)

```
$ make test
cc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude -o build/test_dtc_defs src/dtc_defs.c tests/test_dtc_defs.c
./build/test_dtc_defs
test_dtc_defs: 157 checks, 0 failures
ALL TESTS PASSED
```

157 checks cover: every starter code resolving fully populated;
system/severity spot-checks (P0171 lean/ATTENTION, P0300
misfire/SERIOUS, U0100 CRITICAL, C0035 wheel-speed); case-insensitive
and whitespace-tolerant lookup; malformed input rejected; unknown
codes (incl. P2059) classifying by system and scope; formatter
output containing the plain meaning, never just the bare code.

### Formatter sample (same code, demo driver)

```
P0171 - Fuel and air metering [ATTENTION]: Bank 1 is running lean - too much air, or too little fuel, for the engine computer to correct on its own. Check first: Vacuum and intake leaks first, then fuel pressure and the MAF sensor.

P0300 - Ignition and misfire [SERIOUS]: Multiple cylinders are misfiring at random. The engine is skipping power strokes - expect shaking and lost power - and unburned fuel is reaching the catalytic converter, which can overheat it. Check first: Spark plugs and ignition coils first, then fuel pressure and vacuum leaks.

U0100 - Network communication [CRITICAL]: The vehicle's other modules have lost communication with the engine control module - the engine computer is not answering on the network. Check first: Battery voltage and the engine computer's power and ground connections first, then the network wiring.

P2059 - Powertrain: a generic code, the same on every make. No definition on file for this code.

P1870 - Powertrain: a manufacturer-specific code - its meaning is defined by the maker and varies by vehicle. No definition on file for this code.

XYZ - not a well-formed DTC (expected a letter P, C, B or U followed by four characters, e.g. P0171).
```

### Decisions made in this chunk

- Scope rule corrected during testing: per SAE J2012 the second
  character '2' is also SAE-defined (generic), not mixed; only '3'
  is mixed. The classifier and header say so.
- The table holds generic codes only. Manufacturer-specific codes
  are deliberately absent - they are classified, never guessed at.
- Severity is this project's editorial layer (how urgently a driver
  should act), applied on top of the standard meanings.

## 2026-11-21 — QNX SDP compile proof (Daniel's box)
- SDP 8.0 Build 141 installed at C:\Users\ghostdevol\qnx800 (QNX Software Center, license deployed).
- qcc -V: GCC 12.2.0, targets gcc_ntoaarch64le + gcc_ntox86_64 (default x86_64).
- All four suites cross-compiled with `qcc -Vgcc_ntox86_64`, silent/clean:
  test_dtc_defs, test_sim, test_contracts, test_auth (-lcrypto linked fine).
- Next: build QEMU image (mkqnximage) and run the suites on QNX itself.
- QEMU installed via Chocolatey (v2026.8.11); mkqnximage's runimage failed on
  Windows (rng-random /dev/urandom), so QEMU was launched manually without the
  rng gadget: QNX 8.0.0 booted to "Startup complete" (x86pc x86_64, 22 procs).
- Networking was absent on that boot (no NIC in the manual command line);
  next boot adds virtio-net + user-net hostfwd for scp/ssh file transfer.
- Graphical build attempted 2026-11-21: VirtualBox installed (admin choco,
  after a first non-elevated attempt failed — Daniel called the admin need
  before Jinx did). mkqnximage --type=vbox --graphics=yes built and QNX 8.0.0
  booted in VirtualBox to Startup complete (26 procs), BUT Screen never came
  up: build warnings show the graphics files missing from the SDP install
  (usr/share/fonts, bin/fc-cache, usr/bin/gles2-gears, usr/bin/sw-vsync,
  libfreetype, libfontconfig), boot log: "Unable to access /dev/screen".
  Fix in flight: install the graphics/Screen packages into qnx800 via QNX
  Software Center, then --build=all --run.
- Package hunt state at Daniel's break (2026-11-21 ~15:05 CST): first graphics
  install landed ONLY the Screen Graphics Demo/Sample Applications. Second
  attempt with "Core OS & Screen" included FAILED — that package drags in
  QNX Momentics IDE 7.1.2, which his license doesn't entitle ("Inaccessible:
  Insufficient Entitlements"); IDE not needed (qcc CLI is the build path).
  Retry set = Screen Base Graphics + Screen Utilities + VNC server for QNX
  Screen (target.screen.* only). At the break, a Verify Installation pass was
  running (13%). RESUME POINT: confirm those three in the Installed tab,
  then mkqnximage --build=all --run in qnx-image-gfx and check the boot for
  /dev/screen coming up clean.
