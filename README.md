# Toon EcoFlow

A native integration for monitoring EcoFlow STREAM solar and battery systems on rooted Toon thermostats.

The integration communicates directly with the STREAM master over local Modbus TCP using a lightweight C service and Toon's native QML application framework. No Home Assistant, MQTT, cloud API or additional runtime packages are required.

## Features

- Real-time solar production and daily solar energy generation.
- Battery state of charge, estimated stored energy and signed instantaneous battery power.
- Native dashboard widgets and overview screen.
- STREAM master configuration through Toon settings.
- Persistent, reset-aware solar energy counters.
- Automatic service startup.

All EcoFlow communication is local and read-only.

## Compatibility

### Toon thermostats

| Device | Firmware | Status |
|---|---|---|
| Toon 1 | 6.1.8 (rooted) | Tested |
| Toon 1 | Other firmware versions | Untested |
| Toon 2 | — | Not yet supported |

### EcoFlow devices

| Device | Status |
|---|---|
| STREAM AC 5000 | Tested as group master |
| STREAM Ultra X | Tested as group member |
| STREAM Ultra | Tested as group member |
| STREAM AC Pro | Tested as group member |

Other STREAM models with local Modbus TCP support may be compatible but have not been independently validated.

## Requirements

- Supported rooted Toon thermostat with SSH access.
- EcoFlow STREAM system with local Modbus TCP enabled.
- Network connectivity between Toon and the STREAM master.

## Building

The Toon 1 build requires Docker with ARM emulation support.

```sh
git clone https://github.com/chill-uk/toon-ecoflow.git
cd toon-ecoflow
sh scripts/build-toon1.sh
```

Select the appropriate development branch or release before building. The build runs automated tests and checks the target binary's ARM, glibc and kernel ABI compatibility.

Installation package:

```text
dist/toon1/toon-ecoflow-toon1.tar.gz
```

Development build artifacts are also available through GitHub Actions.

## Installation

Stop any manually running development driver before installing.

Copy the package to Toon:

```sh
scp -O dist/toon1/toon-ecoflow-toon1.tar.gz root@TOON_IP:/tmp/
```

Older SSH servers may require explicit ssh-rsa compatibility options.

Connect to Toon over SSH, extract the package and install:

```sh
cd /tmp
tar -xzf toon-ecoflow-toon1.tar.gz
cd toon-ecoflow-toon1
sh install.sh
```

Alternatively, supply the STREAM master address during installation:

```sh
sh install.sh --host MASTER_IPV4
```

Restart Toon to register the application:

```sh
shutdown -r now
```

## Configuration

1. Open the main Toon menu.
2. Navigate to **Settings → EcoFlow**.
3. Enter the IPv4 address of the STREAM master.
4. Confirm the configuration.

The service validates connectivity, group identity and member availability before accepting the address. An existing counter remains bound to its original STREAM group.

Add EcoFlow widgets using Toon's native home-screen widget picker.

## Dashboard widgets

| Widget | Measurement |
|---|---|
| Battery | State of charge and estimated stored energy |
| Battery power | Signed instantaneous battery power |
| Solar power | Instantaneous PV production |
| Solar today | Cumulative daily PV generation |

Selecting a widget opens the EcoFlow overview. Battery power direction has not yet been independently validated. Stored energy is an estimate; incomplete daily generation is marked as partial.

## Upgrading

Build or download the updated package and transfer it to Toon. Stop the existing service, extract the new package into a clean staging directory, then run its installer:

```sh
/etc/init.d/toon-ecoflow stop
sh install.sh --upgrade
shutdown -r now
```

Upgrades retain the saved network configuration and energy checkpoints. Do not use the first-install `--state-from` option during upgrades.

## Service management

The service starts automatically at boot.

```sh
/etc/init.d/toon-ecoflow status
/etc/init.d/toon-ecoflow start
/etc/init.d/toon-ecoflow stop
```

Diagnostics:

```sh
tail -n 25 /tmp/toon-ecoflow-service.log
cat /tmp/toon-ecoflow-live.json
```

## Uninstalling

A dedicated uninstall script is not yet available.

To stop the service and disable automatic startup without deleting configuration or energy counters:

```sh
/etc/init.d/toon-ecoflow stop
update-rc.d -f toon-ecoflow remove
```

This disables the service only; the installed application and files remain. Remove dashboard widget instances through Toon's native interface if desired.

## Development status

The standalone telemetry service and QML application have been tested on rooted Toon 1. This is a development package, not a production or ToonStore release.

Native solar history integration through Toon's BoxTalk and RRD infrastructure remains experimental and is disabled in the standard installation. The standard installer does not modify native RRD configurations or existing P1 assignments.

## Technical documentation

- [Technical development reference](docs/development.md) — architecture, Modbus registers, counter management, build details and experimental publication.
- [Virtual meter experiments](experiments/virtual-meter/README.md) — native solar meter integration research.

## Related projects

- [EcoFlow official Home Assistant integration](https://github.com/ecoflow-oasis-official/ha-ecoflow-official)
- [ToonSoftwareCollective](https://github.com/ToonSoftwareCollective)
- [Solar Panel plugins](https://github.com/chill-uk/solarpanel-plugins)

## License

MIT
