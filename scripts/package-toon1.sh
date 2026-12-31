#!/bin/sh
# Assemble a self-contained offline package using the verified ARMv5 build.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out="$root/dist/toon1"
# Never leave an older archive looking like the output of a failed packaging run.
rm -f "$out/toon-ecoflow-toon1.tar.gz" "$out/toon-ecoflow-toon1.tar.gz.new"
die() { echo "Package: $*" >&2; exit 1; }
test -x "$out/toon-ecoflow" || die "Build the ARM executable first."
test -s "$out/source.sha256" || die "Missing build provenance; run scripts/build-toon1.sh."
version=$(cat "$root/app/ecoFlow/version.txt")
# The Mac/Linux packaging host cannot necessarily execute ARM binaries.
strings "$out/toon-ecoflow" | grep -Fxq "toon-ecoflow $version" ||
    die "Executable version does not match app $version; rebuild."
if command -v sha256sum >/dev/null; then
    source_hash=$(sha256sum < "$root/toon-ecoflow.c" | cut -d' ' -f1)
else
    source_hash=$(shasum -a 256 < "$root/toon-ecoflow.c" | cut -d' ' -f1)
fi
test "$source_hash" = "$(cat "$out/source.sha256")" ||
    die "Driver source changed since build; rebuild."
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
