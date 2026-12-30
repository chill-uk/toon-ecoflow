#!/bin/sh
# Assemble a self-contained offline package using the verified ARMv5 build.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out="$root/dist/toon1"
test -x "$out/toon-ecoflow"
(cd "$out" && if command -v sha256sum >/dev/null; then sha256sum -c SHA256SUMS; else shasum -a 256 -c SHA256SUMS; fi)
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
pkg="$stage/toon-ecoflow-toon1"
mkdir "$pkg"
cp "$out/toon-ecoflow" "$pkg/"
cp "$root/packaging/install.sh" "$root/packaging/toon-ecoflow.init" "$pkg/"
cp -R "$root/app/ecoFlow" "$pkg/"
cp "$root/LICENSE" "$pkg/"
(
    cd "$pkg"
    if command -v sha256sum >/dev/null; then
        sha256sum toon-ecoflow install.sh toon-ecoflow.init LICENSE ecoFlow/* > SHA256SUMS
    else
        shasum -a 256 toon-ecoflow install.sh toon-ecoflow.init LICENSE ecoFlow/* > SHA256SUMS
    fi
)
tar -czf "$out/toon-ecoflow-toon1.tar.gz.new" -C "$stage" toon-ecoflow-toon1
mv "$out/toon-ecoflow-toon1.tar.gz.new" "$out/toon-ecoflow-toon1.tar.gz"
echo "Package: $out/toon-ecoflow-toon1.tar.gz"
