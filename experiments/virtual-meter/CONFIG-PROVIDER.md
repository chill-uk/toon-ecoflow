# ConfigProvider registration (offline candidate)

## Observed failure

The virtual Qubino-style solar meter is accepted by `hdrv_p1`. Its
10 W measurement was received and native household power increased by 10 W.
The corresponding asset was removed 4–6 seconds after each registration
in 13 observed trials. The physical P1 electricity/gas assignments remained
unchanged. Native cumulative energy acceptance is still unresolved.

The virtual parent UUID is absent from ConfigProvider: the appliance's
read-only `getObjectConfig.json` returned "Requested object not found" after
the trial. This confirms absence at rest, not an observation of the precise
live orphan flag.

## Static analysis, tested Toon 1 firmware

| Binary and virtual address | Observed behaviour |
|---|---|
| hdrv_p1 0x3dcf0, 0x4d8e8 | Native DRM discovery creates connection device and adds discovered physical parent UUID as dependency. |
| hdrv_p1 0x63894 | Five-second debounced save; callback sends StoreConfig to ConfigProvider via libhcb_drv. |
| hcb_config 0x198cc, 0x19a04, 0x19a90 | Dependency lookup by UUID; absent object marks unresolved dependency and calls orphanObject. Existing zombie/orphan dependency is also rejected. |
| hcb_config 0x1960c, 0x167dc | Sets native orphan flag and serializes isOrphan in XML. |
| libhcb_drv 0x1f6e8, 0x1f9f8 | Parses isOrphan and sets flag bit 8. |
| hdrv_p1 0x57498, 0x57504, 0x53e34 | Reinitialization removes an orphan connection and clears the solar output if assigned. |
| hcb_config 0x37a3c, 0x3773c | Registry is loaded from installedPackages; each known package has config_<package>.xml. |
| hcb_config 0x381fc | Discovery only adds a listener for an already-known package. |
| hcb_config 0x1314c, 0x19d0c | SetPackageConfig and object initialization depend on a known package; discovery alone does not register one. |
| hcb_config 0x37ae8 | Startup rebuilds dependencies and removes old configs for unknown packages. |

SHA-256 of inspected binaries:
- hdrv_p1: 2bb0b6af4812860af6ac2c8116ff53dc94d7f28fc49086a496d50a5185c3d9c9
- hcb_config: 63cc51244cb143446e6ad17eb88c513fbb047dd68aba08bf1bf48a3824292cb8
- libhcb_drv.so.1: d70aa20f945e3e2c7ef66a02b88f3e38dd4abb1997b482ed00b1c16b1353d624

These findings explain the observed removal, but the live cause will be
established only after observing or preventing the missing-dependency state.

## Candidate, no live changes

The supplied registry stanza is from /qmf/etc/qmf_hardware.xml. The native
config_hdrv_zwave.xml has Config with packageRevision, then device elements
including package, uuid, type, name, optional parent, internalAddress,
visibility and profiles.

The offline generator adds one declaration for **toon_ecoflow** (not
hdrv_zwave or hdrv_p1) and writes a new dedicated package configuration.
The UUIDs and device profiles are aligned with the existing experimental
BoxTalk probe's parent/export advertisements. They are lab IDs only; no
device counters, meter assignments, physical identities, RRDs, or heating
settings are included. Whether ConfigProvider accepts this independent
package and matches its objects to the existing native discovery protocol
must be tested. The probe currently advertises hdrv_zwave as a compatibility
type, but must never store or respond with a real Z-Wave package config.

Run on the Mac or a development machine, with Python 3.9+:

    python3 prepare_config.py /path/to/copy/qmf_hardware.xml candidate
    python3 -m unittest -v test_prepare_config

The input is read only; output directory must be new. It produces:

- qmf_hardware.xml.candidate (only one new package declaration)
- config_toon_ecoflow.xml.candidate (new package containing two virtual device objects)
- manifest.json (original and candidate SHA-256 digests)

Inspect the registry diff against the copied input. The output is not an
installer and does not access the device or start any service. It must not
be deployed by the generator. Host tests verify source-byte preservation,
failure on duplicate/missing registry metadata, CRLF handling and the new
package's parent-child references. They do not prove native behaviour.

## Validation gates for a future approved live experiment

1. Confirm backups of registry, current P1 and Z-Wave config and energy
   history. Verify an independent SSH recovery path and normal thermostat
   and meter readings. Ensure no earlier probe is running. Stop if the
   virtual UUID already appears elsewhere.
2. Review exact registry diff and new package object XML. Determine the
   supported configuration reload/reboot mechanism and rollback before
   any live change; don't restart the heating path ad hoc.
3. With the new package registered, use read-only ConfigProvider object
   lookup for both virtual UUIDs before starting the probe. Require each
   one to be in toon_ecoflow and not marked orphan/zombie. Confirm physical
   P1 and Z-Wave configurations and thermostat behavior remain normal.
4. Only then run the separately opted-in registration-only probe; do not
   assign analogSolar or emit synthetic measurements. Observe the config
   after the save timer and beyond, inspect native asset lifecycle and
   ensure all real device records are preserved.
5. If stable, validate guarded live measurement and actual daylight
   cumulative Wh continuity. On failure roll back only the added package
   and recover the original configuration via an agreed procedure; never
   overwrite live P1/heat history or loop automatic reassignment.

No claim of a native fix or successful deployment is made by this patch.
