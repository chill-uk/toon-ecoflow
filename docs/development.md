# Technical development reference

Historical implementation notes and experimental procedures. This document retains earlier development findings; version-specific pending checks may have been superseded. The standard installation does not enable experimental native publication.

Experimental standalone, read-only EcoFlow STREAM Modbus TCP telemetry for rooted Toon thermostats. Not yet a production integration. No Python, netcat, cloud API, MQTT or external runtime dependencies on Toon. The native CLI has been tested on rooted Toon 1; the read-only QML app and all four tiles were verified on rooted Toon 1 (firmware 6.1.8).

## Experimental Toon 1 installer and automatic startup

Build on your Mac/Linux Docker host: `sh scripts/build-toon1.sh`. This now also creates
`dist/toon1/toon-ecoflow-toon1.tar.gz`. Copy the archive to Toon using SCP
(or download the CI test artifact and copy its archive). On Toon, stop any
manual driver first with Ctrl+C, then run:

```sh
cd /tmp
tar -xzf toon-ecoflow-toon1.tar.gz
cd toon-ecoflow-toon1
sh install.sh
```

For the existing development installation, preserve its native checkpoint by
adding `--state-from /tmp/ecoflow-native-test.state` **on first install only**.
Use the latest valid, stopped driver's checkpoint, not the older backup or the
Solar Panel JSON counter. On fresh installation, the host is optional:
reboot to register the app, then open Settings → EcoFlow and enter the master IPv4
address. The service runs without polling while unconfigured. An initial
complete Modbus sample establishes the zero baseline before the address is
committed; if a checkpoint was imported, the selected group must match it.
For scripted installations, `sh install.sh --host MASTER_IPV4` remains supported.
Reinstalls and upgrades keep the saved master IP and energy checkpoint.
Use the UI (not the installer) for verified address changes.

The installer verifies checksums, refuses a running development driver or
conflicting app, adopts an identical existing QML installation, installs the
native binary and configuration in `/mnt/data/tsc/toon-ecoflow/`, and registers
`/etc/init.d/toon-ecoflow` for SysV runlevel 5 (S95). It starts the driver
with a 30-second startup delay before polling. A first-time QML installation or UI upgrade needs a normal reboot to load the QML; an existing matching app does not. No stock firmware apps, P1 counters,
RRD configurations or Solar Panel files are modified.

```sh
/etc/init.d/toon-ecoflow status
cat /tmp/toon-ecoflow-live.json
/etc/init.d/toon-ecoflow stop
/etc/init.d/toon-ecoflow start
```

The service uses the same reset-aware persistent checkpoint cadence (at most
every five minutes of changed generation, plus baseline/reset). UI samples
and PID file are in RAM. The service retries failed reads in its polling loop;
it starts at boot but does not automatically respawn after an unexpected
process exit. It leaves experimental BoxTalk publishing off, and does not
write unbounded log files. It keeps a RAM-only diagnostic log at /tmp/toon-ecoflow-service.log, trimmed at 16 KiB between polling cycles. For diagnostics, stop the service before running
the executable manually with `--verbose` and the installed checkpoint.
To disable boot startup without deleting data:

```sh
/etc/init.d/toon-ecoflow stop
update-rc.d -f toon-ecoflow remove
```

The 0.1.0 installer and automatic boot launch were verified on Toon 1. The native Settings category appeared on Toon 1 after removing a circular QML type dependency from 0.2.1; 0.2.2 includes that confirmed fix. 0.2.3 refreshes the network settings layout with separate current and proposed addresses, a touch keypad and clear validation feedback. Full package installation, the redesigned layout and address-change testing remain to be verified on device. This remains a
development package, not a ToonStore release. Existing Solar Panel integration
may coexist, but avoid running duplicate native snapshot publishers.

### Upgrade from 0.1.0 through 0.2.5 to 0.2.6

Stop the installed service, copy and extract the rebuilt package, and run
the installer with the explicit upgrade flag (the saved host is reused):

```sh
/etc/init.d/toon-ecoflow stop
sh install.sh --upgrade
```

Do not pass --state-from on upgrades. The old QML directory remains installed
but inactive, and the old driver, init script, host and checkpoint are backed
up in /mnt/data/tsc/toon-ecoflow/backup-0.1.0/, backup-0.2.0/, backup-0.2.1/, backup-0.2.2/, backup-0.2.3/, backup-0.2.4/ or backup-0.2.5/. The daily checkpoint, if present, is also backed up. The live persistent checkpoint
is retained, not restored from the backup. Reboot after installation to load
the new QML. Only the known shipped service scripts are eligible for automatic replacement when they differ from the current service.

Open the main Toon menu, then Settings → EcoFlow to enter a new IPv4 address
using a numeric keypad. No tile needs to be added first. The settingsFrame
registration follows [TSC Settings](https://github.com/ToonSoftwareCollective/tscSettings)
and requires the rooted firmware’s support for third-party settings categories.
The overview and four home tiles remain available independently. The UI writes a request in RAM. The driver validates FC03
responses, master flag, group ID, member count, and all members online
before atomically saving the new address. When first configuring the
app, an explicit `UNCONFIGURED` marker distinguishes setup from a damaged
installation. If no lifetime checkpoint exists, the driver durably creates it
before saving the address; interruption between these two operations preserves
the group binding for the next attempt. An established host with a missing
checkpoint still fails closed, and no unknown host is polled.
A failed or different-group
request retains the old address and resumes old-host polling next cycle.
No Modbus writes or shell execution from the UI; the existing counter remains
bound to the original group. Changing to a different group requires manual
counter reconciliation. The status/confirmation can take a polling interval
plus Modbus retries.

The service requires two consistent initial or materially changed battery
capacity readings (within 100 Wh or 5%) before exposing the stored-energy
estimate. SOC and signed power still update while capacity is unconfirmed.
A persistent but incorrect EcoFlow reading may still pass this heuristic.
The diagnostic --once mode shows the raw valid reading without this filter.

```sh
tail -n 25 /tmp/toon-ecoflow-service.log
cat /tmp/toon-ecoflow-settings.json
```

## Why native?

The earlier [Solar Panel plugin](https://github.com/chill-uk/solarpanel-plugins) calls the Solar Panel application to publish history. On rooted Toon 1, an independent virtual BoxTalk electricity meter successfully fed a new RRD logger automatically, with no direct database injection. A second experiment showed that RRD accepts decreasing raw counters, so reset protection remains necessary.

## Build and preview (Linux)

```sh
make test
./toon-ecoflow --host MASTER_IPV4 --once
./toon-ecoflow --host MASTER_IPV4 --interval 30
```

Replace MASTER_IPV4 with your STREAM system master's address. Default Modbus port 502, unit 1. Polling uses one TCP connection per FC03 request, a 2-second gap between connections, a 5-second response deadline and up to two retries on transient failures. Permanent Modbus exceptions (01–03) are not retried. Interval is a sleep after a poll, not a fixed-rate schedule. A successful six-request sample takes at least about 10 seconds.

For intermittent read errors, run `./toon-ecoflow --host MASTER_IPV4 --once --verbose`. This logs each register, attempt and transport/protocol failure to stderr, while keeping JSON on stdout. If the device needs more recovery time, add `--request-gap-ms 4000` (range 0–10000). The delay is a conservative compatibility measure, not a verified fix for every firmware. Other simultaneous Modbus clients may also affect reliability.

The default preview is RAM-only and has no BoxTalk connection. Adjusted energy starts at zero at the first complete sample in each process. No production logger, app, configuration or energy counter is changed.

## Register contract

FC03 holding registers; zero-based wire addresses, high word first.

| Address | Count | Meaning |
|---|---:|---|
| 0xAC41 | 3 | Member count, master flag, online count |
| 0xAC45 | 2 | Group ID (uint32) |
| 0x9E4B | 2 | System PV power (float32 W) |
| 0xA511 | 2 | System cumulative solar energy (float32 kWh) |

References: [working Solar Panel plugin](https://github.com/chill-uk/solarpanel-plugins/tree/feature/ecoflow-stream-modbus) and [EcoFlow official HA integration](https://github.com/ecoflow-oasis-official/ha-ecoflow-official). These four register mappings have been exercised through the previous plugin on a five-device STREAM group with AC 5000 master. Per-model and additional battery registers are not yet independently verified. Read one group master, never sum individual group members. Read topology and group ID before and after the power/energy pair; hold counter if group or member count changes, if members are offline, or readings are suspect.

## Optional battery telemetry preview

```sh
./toon-ecoflow --host MASTER_IPV4 --once --battery --verbose
```

The optional `--battery` flag adds a JSON battery object to successful solar samples. It does not publish battery metrics to BoxTalk or write a battery database. Without this flag the solar-only polling path is unchanged.

| Wire address | Words | Meaning |
|---|---:|---|
| 0x9E4D | 2 | System battery power, signed float32 W |
| 0x9E4F | 1 | System SOC, unsigned percent |
| 0x9E68 | 2 | Full battery capacity, uint32 Wh |

Source: [EcoFlow official HA register schema, pinned revision](https://github.com/ecoflow-oasis-official/ha-ecoflow-official/blob/26160a94eff37ae0fc319e8716dce0df2020477d/custom_components/ha_ecoflow_official/registers_schema.py), default address offset 40001. On the five-member AC 5000 master, these registers returned 8 W, 25% (corroborated by the user) and 16528 Wh. The capacity's scope and power sign convention still need independent validation; do not infer direction from sign yet. `estimatedStoredWh` is capacity × SOC / 100 rounded to Wh, not a measured energy counter or usable discharge guarantee.

Battery reads use the same validated FC03 transport and add five requests including a topology/group recheck. Battery fields are null on incomplete, invalid, inconsistent or failed readings. Battery errors do not prevent an otherwise accepted solar sample from updating its counter or being published to the isolated test devices. Exit status still reflects the solar path; inspect the nested battery status separately. With the default two-second gap, optional battery polling adds at least ten seconds per cycle. No Modbus writes are used.

## Experimental touchscreen app

The app under `app/ecoFlow/` is a Toon 1/2 QtQuick 2.1-compatible design candidate, using the existing Toon app/widget APIs demonstrated by [Solar Panel](https://github.com/ToonSoftwareCollective/solarPanel). Device rendering and launcher registration were verified on rooted Toon 1 with firmware 6.1.8. No installation, reboot or configuration modification is performed by the build.

Four recommended home tiles open an overview: battery SOC with estimated stored energy, signed battery power, instantaneous solar power, and cumulative solar today. The original standalone stored-energy tile remains registered for existing layouts. The app reads a small RAM-backed file through Toon's existing FileIO module every ten seconds. It never contacts EcoFlow, writes to RRD, or launches a background process; the settings screen submits a validated address request in RAM for the driver. Zero is a valid measurement; malformed, disconnected, incomplete and stale readings display as unavailable. The UI considers snapshots older than 180 seconds stale, and battery timestamps are checked separately.

```sh
./toon-ecoflow --host MASTER_IPV4 --battery --interval 30 \
  --snapshot /tmp/toon-ecoflow-live.json
```

The optional `--snapshot PATH` writes the same versioned JSON as stdout using a temporary file and atomic rename, with no fsync. Keep the path on RAM-backed /tmp; use a different file from any energy checkpoint. The app expects the exact path above. A failed solar read overwrites the snapshot with an explicit error; a failed battery read produces null battery metrics. If the driver stops the last sample expires after 180 seconds. This is live telemetry, not a history database. Do not run two snapshot publishers against the same path.

To test the data contract locally:
```sh
make test
node tests/test_telemetry.js
```

Before copying the app into the active QML directory, verify the Toon firmware's actual launcher discovery/install procedure and available RAM. Stage the app directory separately; do not overwrite existing apps or modify the stock QML launcher. The app uses local PNG icons and simple Qt Quick primitives, no graph libraries, RRD schema changes, or battery-control API. The power sign convention and Qt runtime behavior still need device tests.

## Optional checkpoint and experimental publication

```sh
./toon-ecoflow --host MASTER_IPV4 --state /tmp/toon-ecoflow-demo.state --init --once
./toon-ecoflow --host MASTER_IPV4 --state /tmp/toon-ecoflow-demo.state
```

Use a dedicated state path; never use the Solar Panel plugin's existing files. Missing/corrupt state fails closed unless explicitly initialized or in the installer-created first-setup state. Checkpoint at baseline, confirmed reset, then at most once per five minutes of changed generation. Stable counter changes can be recovered from the raw EcoFlow counter across restarts. A reset during downtime or a crash before confirming a reset can require manual reconciliation and can lose unobserved energy; nothing silently guesses the missing generation. A low counter must be observed repeatedly with positive generation before confirmation; ambiguous drops are held. Pending reset evidence is RAM-only. A checkpoint uses atomic rename plus file and directory fsync; no writes to RRD files.

The **developer-only** `--publish-test` flag requires a state file and publishes the durable cumulative counter to the previously tested dedicated virtual device UUID ending e2, plus instantaneous solar power to a separate experimental device UUID ending e4. This is intentionally restricted to the scratch logger created manually during development. Do not use concurrently with another test publisher. The test archive already contains synthetic measurements; never use it for production statistics. It may show discontinuities when switching experiments. No existing P1 or solar logger binding is modified. Publication reports transport submission, not RRD acceptance. The five-minute durable checkpoint cadence intentionally delays experimental publication of advancing energy, to avoid a rollback after process restart. Live PV power is also printed to stdout and sent as rounded watts on each accepted sample, without waiting for a changed energy checkpoint. Both publications are held if the group is incomplete or counter validation fails. A successful send does not prove that the hub or RRD accepted the notification.

### Optional test power logger

The native publisher announces a second isolated device `a671f811-92cf-4e31-bd05-80c3782a2eb4` (`ElectricityFlowMeter`). For a short development experiment only, a separate RRD logger can subscribe to it using the following XML fragment inserted before the existing closing `</Config>` of `config_hcb_rrd.xml`. Keep the old experimental quantity logger and all production loggers unchanged.

```xml
<rrdLogger>
  <package>hcb_rrd</package>
  <uuid>a671f811-92cf-4e31-bd05-80c3782a2eb5</uuid>
  <name>ecoflow_test_power</name>
  <internalAddress>ecoflow_test_power</internalAddress>
  <visibility>0</visibility>
  <deviceUuid>a671f811-92cf-4e31-bd05-80c3782a2eb4</deviceUuid>
  <deviceVar>CurrentElectricityFlow</deviceVar>
  <deviceSvc>ElectricityFlowMeter</deviceSvc>
  <sampleType>double</sampleType>
  <rra>
    <binLength>60</binLength>
    <bins>60</bins>
    <futureBins>0</futureBins>
    <consolidator>avg</consolidator>
    <name>1minhour</name>
    <minSamplesPerBin>1</minSamplesPerBin>
    <saveInterval>1</saveInterval>
  </rra>
</rrdLogger>
```

This is a proposed test configuration, not an installer. Stage and review a diff before applying, preserve the original config and permissions, and stop the test publisher before reconfiguration. A one-minute archive is for temporary validation, not long-term storage. Do not bind these UUIDs to production loggers. Once the new logger is loaded by the firmware, query `getRrdData` with `loggerName=ecoflow_test_power&rra=1minhour`. Compare with the driver's stdout; zero at night is expected, but a daylight test is necessary to validate the magnitude. Stop using `--init` when restarting with an existing valid state file.

## Compatibility and status

- Native Linux build and mock FC03 tests; no device access in CI.
- Toon 1 target: ARMv5TE soft-float, glibc 2.21, kernel 2.6.36.
- Toon 2 target: ARMv7, ABI must be verified separately.
- No ARM binary released yet. A modern arm-linux-gnueabi build alone is insufficient: use an old-kernel-compatible toolchain/sysroot, verify ELF interpreter, architecture, glibc symbol versions and minimum kernel, then smoke-test on device. See [FreeToon's toolchain notes](https://github.com/Ierlandfan/freetoon-lvgl/blob/main/scripts/setup-toolchains.sh) for context.
- Next: verify UI snapshot and launcher registration on-device, verify battery power direction and daytime energy rollover, then plan native production solar migration and rollback-aware installation.

BoxTalk protocol reference: [FreeToon P1Bridge](https://github.com/Ierlandfan/freetoon-lvgl/blob/main/p1bridge/p1bridge.c) (MIT, copyright 2026 Ierlandfan) and independent on-device testing. This implementation uses only unique experimental UUIDs and the demonstrated NUL-framed discovery/notification protocol; it never invokes SetRrdDeviceUuid.

For a suitable external Toon 1 toolchain, build and run the preliminary ABI gate:
```sh
make clean
make CC=/path/to/arm-linux-gnueabi-gcc CFLAGS="-Os -Wall -Wextra -Werror -std=c99 -march=armv5te -marm -mfloat-abi=soft"
sh scripts/check-arm.sh toon-ecoflow /path/to/arm-linux-gnueabi-readelf
```
The gate deliberately rejects binaries with missing or incompatible kernel notes instead of stripping them to bypass checks. It is necessary but not sufficient: the firmware may lack individual symbols even when the version matches.

### Reproducible Toon 1 build (Docker / GitHub Actions)

Run `sh scripts/build-toon1.sh` on a Docker host with ARM Linux emulation enabled. The script uses an official, digest-pinned ARMv5 Debian Jessie image that already includes GCC 4.9-era development tools and glibc 2.19 ([image history](https://hub.docker.com/layers/library/php/7.1-jessie/images/sha256-a089cca89fc945c4a3fcbf425484985e1f121b06473bb1ae1f1e3afa3671f346)). Its image happens to be distributed as PHP 7.1 Jessie; PHP is never executed, linked or deployed. This legacy software is end-of-life and is used only in a read-only, non-root, network-isolated build container. No apt downloads, credential mounting or insecure repository-signature overrides are needed.

The script enforces the ARM EABI/loader, soft-float, glibc version and Linux ABI note, runs counter tests under ARM emulation, strips the binary and writes `dist/toon1/` containing the executable, checksum and ABI report. GitHub Actions uploads those files and the offline installer archive only if the build passes. These are experimental test artifacts, not a production release. ARM emulation uses the host kernel and cannot demonstrate compatibility with the actual old Toon kernel or firmware libc builds. On-device preview remains mandatory.


### 0.2.6 optional dedicated picker section

- Toon 6.1.8's HomeApp.js is a shared QML JavaScript library. The optional picker bridge adds an EcoFlow category **in memory only**, provided the imported library already contains a live native General category. Otherwise, all widgets register under General with ordered weights. No stock QML/RCC file is changed.
- The four current tiles are ordered Battery %, Battery W, Solar W, Solar day; the legacy Stored tile remains selectable last. All tile URLs stay unchanged.
- The native thumbnail exposes an image-source alias. Only our registered widget instances are updated, with locally preloaded 40×40 transparent PNGs matching the dashboard artwork. Missing images or unsupported picker mechanisms leave the existing native thumbnails in place. The normal telemetry timer retries decoration of late-created thumbnails.
- This is an optional adaptation to internal firmware APIs, not a supported category registration API. Actual shared-library initialization order, category placement, icon rendering/size, and add/remove behavior must be confirmed on each target firmware. If the bridge cannot be loaded, the 0.2.5-style picker remains usable. No production logger is changed.

### 0.2.5 native tile removal and picker compatibility

- Short taps use the inherited Tile click signal to open the existing overview.
- Press and hold a home tile for about one second, then choose Toon's native remove button. This removes only the selected tile instance, not the app or its history.
- The previous full-size MouseArea consumed the native long-press gesture. Widget URLs, telemetry and RRD configuration are unchanged.
- The Toon 1 picker allocates 88 logical pixels for an unwrapped label and loads thumbnails via its scaled image provider. Local PNG URLs did not render there on firmware 6.1.8. The picker now uses short labels and existing Toon/TSC resource URLs, while the actual tiles retain the packaged EcoFlow PNGs. The legacy stored-energy tile remains selectable as "Stored".
- No firmware resource bundles are modified. Picker resource availability on other firmware/TSC versions is not yet verified.
- Device validation pending: demonstrate short taps and native removal on Toon 1, re-add a removed tile, verify all five thumbnails and compact labels render without overlap.

### 0.2.4 dashboard and daily energy

- The combined charge tile retains the original SOC widget URL and includes estimated stored/full capacity. The old energy tile remains selectable so saved layouts do not break. Replace it manually with Solar today if desired.
- Transparent 96×96 PNG thumbnails are packaged locally; no Qt SVG plugin or network access required.
- Battery power is still a signed float from FC03 address 0x9E4D. Positive and negative readings are displayed without asserting charge/discharge direction. Compare with EcoFlow during known grid charging and known battery discharge before enabling directional labels.
- Solar today derives from accepted, reset-aware system-wide cumulative PV increments, not from battery power or the native Toon RRD. The service reads Toon's configured timezone at startup; for Europe/Amsterdam without tzdata it uses the modern CET/CEST rule. Unsupported zones or damaged daily checkpoints disable only the daily metric.
- The separate `counter.state.daily` checkpoint is written at first accepted daily sample and at rollover; lifetime state is checkpointed first. Upgrade preserves the existing STREAM1 file. A first installation/upgrade during the day, a gap spanning midnight with an unknown increment, or a confirmed meter reset can undercount that day's generation; the tile explicitly marks it partial. It never imports pre-install historical production or claims an exact total from missing samples.
- Small cumulative bars are sampled in RAM only; one point per elapsed local-day hour (23/24/25-hour DST days), no historical backfill. GUI restart clears the bars, not today's underlying counter.
- No production RRD logger, configuration, or database is modified. Native publication remains disabled by the installed service.
- Device checks pending: actual picker rendering, tile layout (normal and dimmed), timezone rollover, restart/upgrade on Toon 1, and battery sign during confirmed charge/discharge.

### Native solar integration: discovery preflight (development)

Offline inspection of the supplied Toon 1 firmware's `happ_pwrusage` identifies
the `devDiscoHandler` branch for `hdrv_p1`. Its solar child is recognised by
the legacy device type or by `outputDevice` with `intAddr="solar"`. It
subscribes to `ElectricityFlowMeter.CurrentElectricityFlow` (W) and
`ElectricityQuantityMeter.CurrentElectricityQuantity` (cumulative Wh) and
associates the discovered UUID with `elec_solar_flow` and
`elec_solar_quantity`. A standalone test meter feeding an RRD is therefore
not sufficient evidence of native GUI integration. Do not impersonate
`hdrv_p1`, reuse a P1-owned UUID, or forcibly change a production binding.

The development binary provides an independent, bounded, read-only discovery
audit, while the installed telemetry service can remain running:

```sh
/path/to/new/toon-ecoflow --probe-native
```

It connects only to localhost:1337 with a separate diagnostic client identity,
sends the existing NUL-framed connection handshake, receives discovery frames
for up to eight seconds, and prints complete matches containing `hdrv_p1`.
It never sends a meter announcement, notification, subscription, state query,
or logger update. No settings, state, installer or database file is opened
or edited by the probe. No match is inconclusive; review full discovery if
necessary. Review the discovery output before sharing it because it can contain
device identifiers.

Before enabling native publication, verify:

1. Which UUID actually owns the solar child and which services it advertises.
2. Which UUID the existing production solar loggers currently subscribe to,
   and whether the legacy Solar Panel plugin is still publishing.
3. Whether a distinct EcoFlow meter can be registered using a supported
   mechanism without replacing P1 or racing its automatic logger bindings.
4. How to preserve the existing cumulative solar history without a counter
   discontinuity at migration; prove rollover and restart on the isolated
   test archives first.
5. The impact on calculated household consumption with battery charge/discharge.

### Experimental native history publisher (development)

Live discovery confirmed that the existing P1-owned solar child advertises
only electricity quantity, not flow. The independent native publisher
therefore uses new device UUIDs, rather than impersonating that device or
the P1 driver:

| Measurement | Publisher UUID |
| --- | --- |
| Cumulative solar Wh | `a671f811-92cf-4e31-bd05-80c3782a2eba` |
| Instantaneous solar W | `a671f811-92cf-4e31-bd05-80c3782a2ebb` |

`--publish-native OFFSET_WH` is a developer-only migration mode, mutually
exclusive with `--publish-test` and `--init`. It requires an existing
group-bound state file and publishes the durable counter plus a fixed signed
offset, bounded to the Toon integer range, independently of live power.
Compute that offset once from the last native cumulative reading minus the
durable EcoFlow reading at cutover. Keep it fixed across restarts; never
recompute it as generation advances. No battery measurements are published.
The existing five-minute durable checkpoint cadence can delay increments.

If the Solar Panel settings file exists, native mode requires exactly one
`enablePolling: "No"` setting. An installed plugin with missing or unreadable
settings also blocks publication. Restart the GUI after disabling its polling
so the running plugin actually observes the setting; file checks alone cannot
guarantee that an old writer has stopped.

The daemon does **not** create or modify any logger or send
`SetRrdDeviceUuid`. It only publishes notifications using its own UUIDs.
Existing native logger bindings must be changed separately by the operator
after backing up relevant configuration and archives. The firmware action
accepts `deviceUuid` and `keepData` arguments; verify the action response and
the effective binding. Do not bind `elec_solar_produced` or any P1 logger
during the initial history experiment. Restore the original solar bindings
before re-enabling the old publisher. No auto-rebind or repeated attempts
to override firmware discovery are permitted.

The installed service and version remain unchanged. The experimental mode
is not a production release: actual native history retention, automatic
rebind behaviour after P1 rediscovery/reboot, and the stock GUI's separate
live measurement path are still unverified. `publishedNative:true` means
transport submitted, not logger acceptance. Do not install or activate this
mode unattended until those checks pass.
