#!/bin/sh
# Separate experimental artifact. Does not touch dist/toon1 or the installer.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out="$root/dist/meter-probe"
mkdir -p "$out"
rm -f "$out/toon-ecoflow-meter-probe" "$out/SHA256SUMS"
image='php@sha256:a089cca89fc945c4a3fcbf425484985e1f121b06473bb1ae1f1e3afa3671f346'
docker pull --platform linux/arm/v5 "$image"
test "$(docker image inspect "$image" --format '{{.Os}}/{{.Architecture}}')" = linux/arm
docker run --rm --pull never --network none --read-only \
  --cap-drop ALL --security-opt no-new-privileges \
  --user "$(id -u):$(id -g)" --tmpfs /tmp:rw,exec,nosuid,size=64m \
  -v "$root:/src:ro" -v "$out:/out:rw" --entrypoint /bin/sh "$image" -ec '
    set -eu
    test "$(dpkg --print-architecture)" = armel
    test "$(getconf GNU_LIBC_VERSION)" = "glibc 2.19"
    gcc -Os -Wall -Wextra -Werror -std=c99 -march=armv5te -marm \
        -mfloat-abi=soft -static-libgcc -Wl,--hash-style=both \
        -o /tmp/toon-ecoflow-meter-probe /src/experiments/virtual-meter/probe.c -lrt
    /tmp/toon-ecoflow-meter-probe --self-test
    strip --strip-unneeded /tmp/toon-ecoflow-meter-probe
    sh /src/scripts/check-arm.sh /tmp/toon-ecoflow-meter-probe
    cp /tmp/toon-ecoflow-meter-probe /out/
    cd /out
    sha256sum toon-ecoflow-meter-probe > SHA256SUMS
'
