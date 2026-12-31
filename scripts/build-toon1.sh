#!/bin/sh
# Use a digest-pinned legacy ARMv5 build environment, not a runtime container.
# Official php:7.1-jessie includes Debian Jessie GCC, libc-dev and binutils;
# we use only those build tools and never launch PHP or install old packages.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out="$root/dist/toon1"
mkdir -p "$out"
# Do not leave a stale apparently successful executable after a failed build.
rm -f "$out/toon-ecoflow" "$out/SHA256SUMS" "$out/abi.txt" "$out/source.sha256" "$out/toon-ecoflow-toon1.tar.gz"
image='php@sha256:a089cca89fc945c4a3fcbf425484985e1f121b06473bb1ae1f1e3afa3671f346'
docker pull --platform linux/arm/v5 "$image"
# Legacy image config does not declare an ARM variant. Inspect it, then use the
# pinned local image without a variant constraint. The compiler and ABI gate
# below enforce ARMv5TE regardless of the emulated kernel's uname.
test "$(docker image inspect "$image" --format '{{.Os}}/{{.Architecture}}')" = linux/arm
docker run --rm --pull never --network none --read-only \
    --cap-drop ALL --security-opt no-new-privileges \
    --user "$(id -u):$(id -g)" --tmpfs /tmp:rw,exec,nosuid,size=64m \
    -v "$root:/src:ro" -v "$out:/out:rw" --entrypoint /bin/sh "$image" -ec '
    set -eu
    flags="-Os -Wall -Wextra -Werror -std=c99 -march=armv5te -marm -mfloat-abi=soft -static-libgcc"
    gcc --version
    getconf GNU_LIBC_VERSION
    test "$(dpkg --print-architecture)" = armel
    test "$(getconf GNU_LIBC_VERSION)" = "glibc 2.19"
    gcc $flags -Wl,--hash-style=both -o /tmp/toon-ecoflow /src/toon-ecoflow.c -lm -lrt
    gcc $flags -Wl,--hash-style=both -o /tmp/test_counter /src/tests/test_counter.c -lm -lrt
    /tmp/test_counter
    strip --strip-unneeded /tmp/toon-ecoflow
    sh /src/scripts/check-arm.sh /tmp/toon-ecoflow
    # Smoke-test CLI under ARM emulation without connecting to any network.
    version=$(cat /src/app/ecoFlow/version.txt)
    test "$(/tmp/toon-ecoflow --version)" = "toon-ecoflow $version"
    /tmp/toon-ecoflow --version
    rc=0
    /tmp/toon-ecoflow || rc=$?
    test "$rc" = 2
    { gcc --version; getconf GNU_LIBC_VERSION; file /tmp/toon-ecoflow;
      readelf -h -A -l -n -V -d /tmp/toon-ecoflow;
      readelf --dyn-syms --wide /tmp/toon-ecoflow;
    } > /tmp/abi.txt
    cp /tmp/toon-ecoflow /out/toon-ecoflow
    cp /tmp/abi.txt /out/abi.txt
    cd /out
    sha256sum /src/toon-ecoflow.c | cut -d" " -f1 > source.sha256
    sha256sum toon-ecoflow source.sha256 > SHA256SUMS
'

sh "$root/scripts/package-toon1.sh"
