# Virtual solar meter — offline compatibility experiment

**The Python fixture is not installable. Do not pipe its output into nc or
the live BoxTalk hub.** It is a lab fixture, not a driver, and is excluded
from Toon installation packages. It has no networking, filesystem state,
RRD writing, Modbus access or thermostat controls.

## Why this experiment exists

The existing native publisher successfully feeds the solar flow logger,
but on the tested Toon the solar quantity logger repeatedly returns to
the hdrv_p1 solar device UUID after rebinding. Repeatedly forcing the
logger binding would fight the native engine. The alternative is to
feed the measurement driver upstream through a virtual export meter,
letting Toon itself manage the solar output and its existing RRAs.

Evidence from the user's Toon 1 hdrv_p1 binary (offline inspection):

- Discovery filters include hdrv_zwave and happ_zware. The meter
  discovery handler recognises ZMNHTD1/ZMNHXD1 and export children.
  Discovery can create a connection record and schedule a config save.
- Initialisation requests product number, revision and serial, then
  report configuration (40/10/1, 42/600/2) and meter scales 0 and 2.
- Solar routing in the flow/quantity handlers checks the analogSolar
  measureTypes bit (64) and export usage type 12. The user's physical
  P1 adapter has measureTypes 18; do not change that adapter. The live
  GetSensorConfiguration response confirmed only p1Elec and p1Gas.
  SetSensorConfiguration clears and rebuilds the mask for each listed
  device, so any future solar-only assignment must target the virtual
  device exclusively. The Qubino supported-device records have the
  analogSolar capability flag set; registration is still untested.
- Quantity handling computes deltas; the observed code is not proof
  that an arbitrary initial counter or reset will preserve history.

The fixture uses the ZMNHXD1 family with a distinct parent and export
child, synthetic IDs and synthetic firmware values. The XML discovery,
action response shapes are candidates, not captured successful driver
traffic. The QueryStateVariable request and nested response wrapper now
match a successful read-only ElectricityFlowMeter exchange on the actual
Toon. The ConnectedState/IsConnected query is confirmed by the driver
binary; its integer 0/1 response values remain a fixture assumption. The exact product identity format, MeterGet response
fields, connection status semantics, subscription semantics, registration and
selection of analogSolar, and scaling are still to be verified against
real driver messages. No actual Z-Wave hardware is emulated.

## Run on a Mac/Linux development machine

    cd experiments/virtual-meter
    python3 -m unittest -v
    python3 meter.py --demo

The fixture models the initialization dialogue, in-memory configuration,
candidate meter scale 0 (kWh) / 2 (W) responses and separate W/Wh export
notifications. Import is zero in this synthetic scenario. The export
counter cannot decrease, and invalid samples or configuration requests
are rejected. This does not replace the persistent reset-aware counter
in the real EcoFlow daemon. No battery measurements participate.

## Gates before any live implementation

1. Obtain and inspect actual compatible meter discovery, product/serial
   and initialization response examples; verify service and unit handling.
2. Determine how the driver assigns analogSolar to the virtual device
   without altering P1, gas, or electricity configuration.
3. Exercise an isolated copy of the native driver and configuration,
   if possible, with synthetic zero/increasing energy and restarts.
   Check for unintended device/config creation and initial counter jumps.
4. Only after explicit approval, stage a separate reversible on-device
   experiment with backups, old solar writer disabled, and no competing
   publisher. Verify the native solar output device and RRD reads, and
   compare P1 readings before and after. No direct production RRD edits.
5. Port just the verified protocol to the existing C daemon with explicit
   opt-in, persistent counter continuity, rollback, and guarded installer.

Current status: offline fixture and registration-probe mock tests only.
Neither compatibility with the actual driver nor safe production measurement
ingestion is established.

## Registration-only C probe

`probe.c` is a separate, deliberately incomplete experiment. It can respond
to connection status, synthetic product/version/serial identification and
the two observed report-configuration actions. It deliberately withholds
every MeterGet and electricity measurement query, never sends notify
messages, never invokes configuration or RRD actions and never accesses
EcoFlow. It cannot provide actual solar production.

Run the offline C self-tests and loopback mock hub (Mac/Linux only):

    python3 -m unittest -v test_probe

Build a separate Toon 1 artifact from the repository root:

    sh experiments/virtual-meter/build-toon1.sh

The pinned ARMv5TE build performs offline tests and the existing preliminary
ABI checks. The output is `dist/meter-probe/toon-ecoflow-meter-probe`.
It is intentionally outside the normal package and is never auto-started.

**Live discovery is not read-only:** hdrv_p1 can create persistent records,
change connected-device state and trigger configuration saves. Neither the
mock-hub tests nor the fixture prove how the real driver will react. Before
any approved live test, stop competing experimental publishers, ensure
legacy Solar Panel polling is disabled, verify SSH recovery, capture the
current P1 readings and back up the real hdrv_p1 and hcb_rrd configuration.
Do not rerun if a previous test left a virtual meter in the configuration.
Never restore a stale whole config blindly while services are running.

After review, copy the separate executable into /tmp, run its self-test,
and explicitly acknowledge the persistent registration risk:

    /tmp/toon-ecoflow-meter-probe --self-test
    /tmp/toon-ecoflow-meter-probe --live-registration --ack-persistent-device 90

The probe connects only to localhost:1337, checks for existing advertised
lab identities for three seconds, announces once and logs bounded traffic
for a maximum of 120 seconds. It sends a best-effort byebye on exit;
this does **not** guarantee the driver removes the persistent device.
It only responds to the local hostname's hdrv_p1 identifier and its own
device UUIDs. The synthetic identities and product/serial metadata remain
unverified against real registration. No SetSensorConfiguration call is
implemented. Inspect the resulting config and P1 readings before any next
stage. If there are unexpected changes, stop and investigate rather than
reannouncing or enabling solar.

Host checks: 17 parser/response cases, CLI rejection, identity collision
refusal, fragmented/coalesced query traffic, withheld telemetry and byebye
tested with a fake loopback hub. Native ARM build and real Toon registration
remain untested.

### First Toon registration trial (2026-12-31)

The ARM probe self-test passed on actual Toon. Its discovery was accepted:
hdrv_p1 announced a distinct connection_device and separate import/export
usageInfo records. The first IsConnected query was ignored because native
async requests include inner requestId and timeout fields. This was fixed:
both fields are validated independently of action parameters and responses
echo the request ID in both the root attribute and operation child, matching
the native hbxt_setMsgRequestID_nd implementation. Regression tests cover
the captured protocol, malformed metadata, and configuration parameters
with metadata. The first trial did not produce the lab UUID in the on-disk
hdrv_p1 configuration. An in-memory registration may still exist: the
collision guard remains enabled; do not bypass it. Successful initialization
and solar assignment have not yet been demonstrated.
