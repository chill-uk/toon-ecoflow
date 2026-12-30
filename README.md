# toon-ecoflow

Experimental standalone, read-only EcoFlow STREAM Modbus TCP telemetry for rooted Toon thermostats. Not yet a production integration. No Python, netcat, cloud API, MQTT or external runtime dependencies on Toon. The current development milestone is a Linux C CLI, not an installed Toon app.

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

## Optional checkpoint and experimental publication

```sh
./toon-ecoflow --host MASTER_IPV4 --state /tmp/toon-ecoflow-demo.state --init --once
./toon-ecoflow --host MASTER_IPV4 --state /tmp/toon-ecoflow-demo.state
```

Use a dedicated state path; never use the Solar Panel plugin's existing files. Missing/corrupt state fails closed unless explicitly initialized. Checkpoint at baseline, confirmed reset, then at most once per five minutes of changed generation. Stable counter changes can be recovered from the raw EcoFlow counter across restarts. A reset during downtime or a crash before confirming a reset can require manual reconciliation and can lose unobserved energy; nothing silently guesses the missing generation. A low counter must be observed repeatedly with positive generation before confirmation; ambiguous drops are held. Pending reset evidence is RAM-only. A checkpoint uses atomic rename plus file and directory fsync; no writes to RRD files.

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
- Next: verified ARM build, controlled on-device preview, persistent BoxTalk reconnect tests, power and battery register verification, native solar logger migration, QML tiles and rollback-aware installer.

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

The script enforces the ARM EABI/loader, soft-float, glibc version and Linux ABI note, runs counter tests under ARM emulation, strips the binary and writes `dist/toon1/` containing the executable, checksum and ABI report. GitHub Actions uploads those files only if the build passes. It is an experimental artifact, not a release or installer. ARM emulation uses the host kernel and cannot demonstrate compatibility with the actual old Toon kernel or firmware libc builds. On-device preview remains mandatory.
