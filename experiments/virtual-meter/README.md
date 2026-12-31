# Virtual solar meter — offline compatibility experiment

**The Python fixture is not installable. Do not pipe its output into nc or
the live BoxTalk hub.** It is a lab fixture, not a driver, and is excluded
from Toon installation packages. It has no networking, filesystem state,
RRD writing, Modbus access or thermostat controls.

## Why this experiment exists

The existing native publisher previously fed the solar flow logger directly,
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

Current status: real registration and capability discovery observed; production
measurement ingestion is not established. See trial notes below.

## Registration-only C probe

`probe.c` is a separate, deliberately incomplete experiment. It can respond
to connection status, synthetic product/version/serial identification and
the two observed report-configuration actions. In registration-only mode it deliberately withholds
every MeterGet and electricity measurement query, never sends notify
messages, never invokes configuration or RRD actions and never accesses
EcoFlow. Registration-only mode cannot provide actual solar production.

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
tested with a fake loopback hub. The initial ARM build and registration were subsequently tested on Toon,
as described below.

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

### Measured-query trial (not a production integration)

A subsequent on-device trial confirmed the virtual device's targeted
GetMeasureCapabilities response included analogElec and analogSolar.
A SetSensorConfiguration response initially returned success, but the
device was subsequently absent and a later request returned unknown device.
The physical P1 adapter retained measureTypes 18. Withheld measurements
or the short-lived probe may have contributed; the cause is not proven.

The separate `--live-measurements` mode answers the captured electricity
QueryStateVariable requests with the existing daemon's solar power and
**durably checkpointed** cumulative solar Wh. The parent/import channel is
zero by design for this export-only solar meter; it is not household
consumption. This mode does not poll Modbus, fabricate solar readings,
send unsolicited notifications or answer MeterGet with guessed units.
It still acknowledges the two observed configuration requests without
configuring any hardware. The registration-only and measured-query modes never invoke SetSensorConfiguration
or writes configuration/RRD files, although Toon itself may change
configuration or record measurements as a result of registering a meter.

Before the trial: check no probe or other experimental publisher is
running, disable legacy Solar Panel polling and ensure the GUI has
reloaded that setting, keep backups and verify normal P1/gas readings.
Run only the existing read-only EcoFlow service. Do not assign analogSolar
during this trial. The measurement mode additionally refuses a persisted
lab UUID, unverifiable legacy settings, a missing/stale (>120s) or partial
snapshot, counter mismatch, or counter regression during a measurement
request. Native publication mode is rejected even when its last send
failed. The snapshot reader expects the daemon's exact compact schema 1
field layout and the matching STREAM1 state. The durable counter may lag
the live adjusted counter until the next checkpoint. No offset is applied.

    /tmp/toon-ecoflow-meter-probe --check-snapshot
    /tmp/toon-ecoflow-meter-probe --live-measurements --ack-persistent-device 120

The check is offline and read-only; the live experiment may create device
records. It answers only the local hdrv_p1 and its own UUIDs, and exits
with best-effort byebye on a bad measurement request sample. Verify
configuration, P1 readings and the probe log afterward. Do not run
automatic retries or change existing solar assignments. This is a
registration-stability test, not yet proof that native solar accounting
will work. Host tests cover actual response framing, durable totals,
freshness, topology/counter checks, a competing publisher and malformed
samples. ARM build and real Toon measured-query validation remain pending.

### Explicit solar assignment trial (2026-12-31)

The measured-query trial completed on Toon 1: 18 frames, 10 replies, 6
intentionally withheld MeterGet actions. The export quantity reply was
1449 Wh. No lab UUID remained in the saved hdrv_p1 configuration afterward,
and the existing physical adapter's mask remained 18.

A new **separate** live mode is intended only for the observed setup:
one existing P1 adapter with p1Elec + p1Gas, no existing assigned solar
sensor or persisted lab identity. Retain the original backups and take
fresh copies of the configurations before testing. Disable legacy Solar
Panel polling (including in the running GUI), stop other native publishers
and run the normal read-only EcoFlow service.

    /tmp/toon-ecoflow-meter-probe --check-snapshot
    /tmp/toon-ecoflow-meter-probe --live-solar-assignment --ack-persistent-device 120

The mode captures the physical P1 dependency UUID from the saved
configuration (mask 18), then waits for all four distinct initial
measurement queries. It requests GetSensorConfiguration and accepts only
the original physical P1 electricity/gas assignment. It invokes
SetSensorConfiguration **once**, targeting only the lab parent and
analogSolar, and reads back the live configuration. Only when the reply
shows both the unchanged physical assignment and the virtual solar-only
assignment does it send real export W and durable Wh notifications,
at most every 30 seconds. Disk configuration is monitored for unexpected
measurement assignments; snapshot freshness and counter monotonicity are
checked before each measurement. The guard deliberately does not support
other measurement configurations. The reply parser accepts the observed
native envelope and sensor order variants, not arbitrary XML.

This is a time-limited (120 second maximum) experiment, **not an
installer feature or a persistent service**. It does not directly write
RRDs or edit configuration files; the native SetSensorConfiguration call
may persist a device assignment and Toon may update its own solar and
energy history. Existing counter history is not rebased: the effect of
the initial durable total on native accounting is unverified. No automatic
rollback, retry or rebind is attempted. On failure, verify live and on-disk
configuration and P1 readings before doing anything else. A successful
response confirms the live assignment, not that it persisted or that
the solar logger received data. Verify native RRDs and solar API separately.
Do not rerun with a persisted virtual device. ARM build and on-device
assignment/notification validation are pending; mock hub tests exercise
the full exchange and refusal cases.

### Asynchronous MeterGet trial — disassembly findings

The on-device assignment experiment reached phase 4, with physical P1
electricity/gas unchanged, but the solar API did not update. The lab
assignment was not present in the saved P1 configuration afterward.
Earlier Python fixture MeterGet response bodies were hypotheses, **not**
the native protocol.

Read-only ARM disassembly of the supplied Toon 1 binaries establishes:

| Component / virtual address | Observed behavior |
| --- | --- |
| hdrv_p1 `zwave_sendMeterGet` 0x68f4c | Sends scale 0 (quantity) or 2 (flow) via hcom_sendFreeMsg, not a correlated async request. |
| hdrv_zwave `bxt_meter_get` 0x22564 | Parses scale and optional rateType, calls CC_meter_get_v4 at 0x2260c and returns 0, without constructing MeterGetResponse. |
| libhcb_drv `hdrv_handleMsg` 0xb630 | Dispatches the action and optional post-handler; no automatic action acknowledgement. The hdrv_zwave handler at 0x232c4 only updates timing state and returns. |
| hdrv_p1 `queryStatevar` 0x509dc | Installs a notify handler before issuing its separately correlated QueryStateVariable request. |
| libhcb_drv `hdrv_addNotifyHandler` 0xcc14, `hdrv_subscribeByUuid` 0xbef4 | Sends a subscription for a device UUID and service; no device-side subscription acknowledgement is required. |
| hcb_comm `process_subscribe_msg_L4` 0x20320, `process_notify_msg_L1` 0x205d4 | Hub manages subscriptions and fans out notifications by sender UUID and service, without destuuid. |
| libhcb_drv `svar_setValue` 0x27750, `_hdrv_notifyValue` 0x23d04 | Builds a state-variable notify using the device UUID, service ID and variable value. |
| hdrv_zwave `CC_meter` 0x16268, `handledMeterReportValueDeviceSpecific` 0x12ed0 | Special electric export scale-0 branch multiplies kWh by 1000 (0x12fd0) before publishing quantity; scale-2 branch splits signed flow across import/export channels (0x12fec–0x13178). |
| hdrv_p1 `handleQuantitySvar` 0x4cb48, `handleElecFlowTotalImportExport` 0x4ecc4 | Consumes state-variable values (integer Wh and W), including notifications; quantity path uses getQuantityChange. |

Addresses are virtual addresses in these specific binaries, not portable
offsets. BoxTalk shared-library templates independently confirm subscribe
and notify framing. Relevant SHA-256 fingerprints:

- hdrv_p1: `2bb0b6af4812860af6ac2c8116ff53dc94d7f28fc49086a496d50a5185c3d9c9`
- hdrv_zwave: `264850c87f1e218a9d0c5c5dd2cd7187703361df3a0087ffbe7468f4b58f8119`
- hcb_comm: `4460a4c91d45d0c57b1a64ff7967ce48f9e96669237300ba98019d5ff7a70e8d`
- libhcb_drv.so.1: `d70aa20f945e3e2c7ef66a02b88f3e38dd4abb1997b482ed00b1c16b1353d624`
- libhcb_boxtalk.so.1: `526f3f5bccd2f4264393e425ad6cd82439f4c34038f41b7337618be1e46d9948`

The new opt-in `--live-meter-get --ack-persistent-device SECONDS` mode
keeps the existing assignment handshake and fresh-sample validation.
It queues only the observed uncorrelated MeterGet requests from local
hdrv_p1 to the two lab UUIDs, coalesces pending requests, and completes
them after the phase-4 readback. Scale 0 emits the requested channel's
quantity; scale 2 emits export W and zero virtual import W. The parent
zero is a virtual export-only model, never a physical P1 reading.
Quantity is the existing durable Wh counter, not kWh or raw lifetime
solar, and is not multiplied again. No battery measurements participate.
No MeterGetResponse or periodic unsolicited report is sent in this mode.
Unrecognized scales, request IDs, extra parameters and other devices
cannot trigger a report. A bad sample or changed disk assignment stops
the trial. The native forwarding/subscription mechanism is verified,
but acceptance of this virtual meter's notifications by the real
hdrv_p1 and native accounting remains unverified. In particular, the
native driver's default rateType behavior is device-type-specific,
so this mode does not claim general Z-Wave meter emulation.

The old experimental modes retain their existing behavior. This mode is
still bounded, explicitly opted in, not installed or started automatically,
and does not directly edit configuration or RRD files. A live run can
nevertheless change native assignments and history via Toon itself.
Do not run it on a live Toon until backups, the original physical
assignment, and the absence of competing publishers are verified.

Offline checks from the repository root (not on Toon):

    python3 -m unittest discover -s experiments/virtual-meter -v
    sh experiments/virtual-meter/build-toon1.sh

The mock hub checks the action/notification distinction, pre-assignment
suppression, request coalescing, channel/units, invalid requests, fresh
data reload, and physical assignment and sample failure guards. The
macOS feature macro is enabled before any system header, with an
MSG_NOSIGNAL fallback when SIGPIPE is ignored. Real ARM/Darwin builds
and native solar API/RRD acceptance must be validated separately.

### Night-time synthetic diagnostic (explicit opt-in only)

The live asynchronous trial on Toon 1 reached assignment phase 4 and
completed four MeterGet batches. The native `elec_solar_flow` archive
recorded 0 W during the trial, but the quantity archives still returned
null. The saved solar output device afterward exposed only
ElectricityFlowMeter, although the quantity loggers still targeted it.
The legacy `solar.html` file was stale and is not a native acceptance check.

For further diagnosis in darkness, a separate `--live-synthetic-meter`
mode reuses the guarded async handshake. It requires a fresh, complete
real snapshot reporting exactly zero PV watts, and an explicit
operator-confirmed native cumulative baseline in integer Wh. Before
phase 4, initialization queries return zero power and the supplied
export baseline, never a synthetic increment. After phase 4, flow
reports use 10 W export and zero virtual import. The first export
quantity MeterGet completes with the supplied baseline; ten seconds
later the probe sends exactly one additional export quantity
notification at baseline + 1 Wh (even if no second request has arrived).
Subsequent replies remain at that value. That deliberate diagnostic
step is not an integration of the 10 W test power over time.
If no baseline MeterGet or step is sent, the mode exits unsuccessfully.
A fresh valid real sample and unchanged physical assignment are
required on every measurement send; actual generation, durable counter
change, reset, invalid snapshot, or changed physical configuration
aborts the trial. Actual telemetry and persistent EcoFlow state are
never overwritten, and no direct RRD update or installer change occurs.

**Do not use the stale solar.html value or EcoFlow durable counter as
the native baseline without verifying it independently.** Query recent
native `elec_solar_quantity` and `elec_solar_produced` history with
getRrdData (read only) over a window long enough to contain the last
non-null sample. If the last values conflict, are unavailable, or native
counter continuity is otherwise unclear, do not run the synthetic
mode. The CLI's baseline acknowledgement is an operator assertion,
not an automatic verification of the RRD or hdrv_p1 internal counter.
Keep fresh config/history backups, a single publisher, and the original
P1 electricity/gas assignment. The normal native engine may write
synthetic measurements or introduce a history discontinuity despite
the small step; it is not guaranteed that native accounting changes
by only 1 Wh. Do not retry automatically or switch back to native
publication with a lower counter without examining continuity.
No automatic rollback is performed.

Example (substitute the independently verified baseline for WH):

    /tmp/toon-ecoflow-meter-probe --live-synthetic-meter --ack-persistent-device 120 --ack-native-baseline-wh WH

The test runs for 30–120 seconds plus discovery preflight. Use the
`DIAGNOSTIC BASELINE sent`, `DIAGNOSTIC STEP sent` and
`DIAGNOSTIC complete=1` log lines to distinguish wire sends from native
acceptance. Read the native RRDs and inspect the live solar service
while the probe is still connected; a successful send is not proof of
native accounting. This mode is never installed or started automatically.


### Follow-up: native solar deadband and direct readback

The first synthetic trial transmitted 5 W and 1674 → 1675 Wh, but the
native flow archive recorded only zero and quantity archives had no new
value. Offline disassembly of this firmware's `drm_handleElecFlow`
(0x3e07c–0x3e080) shows `cmp r10, #6; movle r10, #0` on the solar path.
The diagnostic now uses **10 W**, above that deadband; zero flow alone
was not proof of positive ingestion. The `drm_discoHandler` creates
usage types 11/12 for the parent/export child respectively; type 12
(`elec_received`) with assignment bit 64 is explicitly routed to native
solar output type 3 by `drm_handleElecFlow` and `drm_handleElecQuantity`.
A separate `solar.<virtual UUID>` usage entry is not required for this
meter family. Quantity acceptance remains unresolved.

While the synthetic probe is running, use a second terminal and the
native solar output UUID from the `solar` device entry in
`config_hdrv_p1.xml` (NOT either virtual UUID). For the tested Toon:

    /tmp/toon-ecoflow-meter-probe --read-native-solar 5f49a24e-f065-40db-a0fd-75ba0457984b

This independent, read-only client uses a separate BoxTalk identity and
queries the native flow and quantity state variables, not the lab meter.
It does not announce a meter or send notifications, configuration actions,
or RRD updates. It reports correlated query replies or missing values;
exit 0 means both values were returned, not that accounting or history is
correct. Compare before the diagnostic, after `DIAGNOSTIC STEP sent`, and
with the RRDs. A missing quantity profile/response is evidence, not a
reason to overwrite the native config or RRD files. Keep the existing
baseline, dark-sample, physical assignment, and single-writer safeguards.

### Lifecycle investigation (Toon 1)

The 10 W diagnostic was accepted by the native solar flow service: the
device log changed solar to 10 W and calculated household power from
416 W to 426 W. Four seconds later the DinRailModule3Phase asset was
deleted, solar became NaN and household power returned to 416 W, even
though the probe process remained alive. Native quantity never acquired
a usable value. This is a device lifecycle problem, not proof of a
quantity unit or notification-format problem.

Offline analysis of this firmware's hdrv_p1 found a five-second
configuration-save timer (config_scheduleSave, 0x63894), an orphan
removal path (subdev_init, 0x57498–0x57504) and a removal routine
(rmvConnDev, 0x53e28) that clears the solar assignment via clearConnDev.
The timing is consistent with a configuration or device lifecycle
failure, but the exact removal trigger is not yet established.

The assignment probe now re-reads the live sensor configuration six
seconds after initial verification and periodically thereafter. It
pauses measurement publication during verification and exits if the
virtual solar assignment disappears, physical P1 assignments change,
or the read-back fails or times out. The synthetic increment requires
an additional successful read-back immediately before the step.
This is a fail-closed diagnostic safeguard, not a persistence fix.
The probe does not reassign the device in a loop or edit RRD files.
Do not repeat synthetic trials until the removal trigger is understood.
Next: inspect the configuration service and dependency validation
offline; then verify sustained real solar flow and cumulative quantity
on the device, with the original physical P1 assignments intact.
