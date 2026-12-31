#!/bin/sh
# Install only our own paths. No package manager, RRD edits or GUI restart.
set -eu
umask 077
die() { echo "Install: $*" >&2; exit 1; }
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BASE=/mnt/data/tsc/toon-ecoflow
APPS=/qmf/qml/apps
INIT=/etc/init.d/toon-ecoflow
host= host_set=no state_from= upgrade=no oldtarget= previous_version=
while [ "$#" -gt 0 ]; do
    case "$1" in
        --host) [ "$#" -ge 2 ] || die "Missing host"; host=$2; host_set=yes; shift 2;;
        --upgrade) upgrade=yes; shift;;
        --state-from) [ "$#" -ge 2 ] || die "Missing state path"; state_from=$2; shift 2;;
        *) die "Usage: sh install.sh [--host IPv4] [--state-from PATH] [--upgrade]";;
    esac
done
[ "$(id -u)" = 0 ] || die "Run as root on Toon."
case "$(uname -m)" in armv5*) ;; *) die "This package targets Toon 1 ARMv5 only.";; esac
valid_host() { printf '%s\n' "$1" | awk -F. 'NF!=4{exit 1}{for(i=1;i<=4;i++)if($i!~/^[0-9]+$/||$i>255||length($i)>3||(length($i)>1&&substr($i,1,1)=="0"))exit 1} END{if(NR!=1)exit 1}' ; }
[ "$host_set" = no ] || valid_host "$host" || die "Specify a valid IPv4 address."
[ -d "$APPS" ] && [ -d /mnt/data/tsc ] && [ -d /etc/rc5.d ] || die "Expected rooted Toon layout not found."
which update-rc.d >/dev/null || die "SysV update-rc.d not found."
which sha256sum >/dev/null || die "sha256sum not found."
(cd "$here" && sha256sum -c SHA256SUMS) || die "Package checksum failed."
version=$(cat "$here/ecoFlow/version.txt")
case "$version" in ''|*[!0-9.]*) die "Invalid app version.";; esac
# An internally consistent checksum manifest is not proof of component compatibility.
binary_version=$("$here/toon-ecoflow" --version 2>/dev/null) ||
    die "Executable cannot report its version; obtain a freshly built package."
[ "$binary_version" = "toon-ecoflow $version" ] ||
    die "Executable version does not match app $version; obtain a freshly built package."
target="$APPS/ecoFlow-$version"
link="$APPS/ecoFlow"
# Refuse to overwrite any other app/version or a modified QML installation.
if [ -e "$link" ] || [ -L "$link" ]; then
    [ -L "$link" ] || die "Existing EcoFlow app is not a symlink."
    oldtarget=$(readlink "$link")
    if [ "$oldtarget" != "$target" ]; then
        case "$oldtarget" in
            "$APPS/ecoFlow-0.1.0") previous_version=0.1.0;;
            "$APPS/ecoFlow-0.2.0") previous_version=0.2.0;;
            "$APPS/ecoFlow-0.2.1") previous_version=0.2.1;;
            "$APPS/ecoFlow-0.2.2") previous_version=0.2.2;;
            "$APPS/ecoFlow-0.2.3") previous_version=0.2.3;;
            "$APPS/ecoFlow-0.2.4") previous_version=0.2.4;;
            "$APPS/ecoFlow-0.2.5") previous_version=0.2.5;;
            *) die "Unsupported existing EcoFlow app version.";;
        esac
        [ "$upgrade" = yes ] && [ -d "$oldtarget" ] && [ ! -L "$oldtarget" ] &&
            [ -f "$oldtarget/version.txt" ] && [ "$(cat "$oldtarget/version.txt")" = "$previous_version" ] &&
            [ -s "$BASE/counter.state" ] && [ -x "$BASE/toon-ecoflow" ] &&
            [ -f "$INIT" ] || die "Explicit --upgrade from an intact 0.1.0, 0.2.0, 0.2.1, 0.2.2, 0.2.3, 0.2.4 or 0.2.5 installation required."
    fi
fi
if [ -e "$target" ] || [ -L "$target" ]; then
    [ -d "$target" ] && [ ! -L "$target" ] || die "App target is not a real directory."
    for f in "$here/ecoFlow/"*; do
        cmp -s "$f" "$target/${f##*/}" || die "Existing app differs: ${f##*/}. Back it up before replacing."
    done
fi
# Detect the manual development driver or an already-running installed service.
# No killall: the operator must stop their own foreground session.
for proc in /proc/[0-9]*/exe; do
    exe=$(readlink "$proc" 2>/dev/null) || continue
    case "${exe##*/}" in toon-ecoflow|toon-ecoflow-*|toon-ecoflow\ *) die "Stop running EcoFlow driver first: $exe";; esac
done
[ ! -L "$BASE" ] || die "Unexpected service directory symlink."
[ ! -L "$INIT" ] || die "Unexpected init script symlink."
if [ -e "$INIT" ]; then
    if ! cmp -s "$INIT" "$here/toon-ecoflow.init"; then
        [ "$upgrade" = yes ] && [ -n "$previous_version" ] &&
            [ -x "$BASE/toon-ecoflow" ] || die "Existing init script differs; explicit upgrade required."
        # Only the previous shipped service script may be replaced automatically.
        set -- $(sha256sum "$INIT")
        case "$1" in
            27927e1d830204ebe43ea44561706c1b61e8277fc1f7ce87c62486345ae5f987|98ff6c908c20f2b51ec52791ddcf4dadc15423e13e993a9a3895775617b8cc20) :;;
            *)
            die "Previous init script was modified; review and back it up manually.";;
        esac
    fi
fi
rc=/etc/rc5.d/S95toon-ecoflow
if [ -e "$rc" ] || [ -L "$rc" ]; then
    [ -L "$rc" ] && [ "$(readlink "$rc")" = ../init.d/toon-ecoflow ] || die "Existing boot link conflicts."
fi
# Resolve existing configuration before writing anything. A configured
# installation cannot silently adopt a different group or reset its baseline.
for f in "$BASE/host" "$BASE/counter.state" "$BASE/counter.state.daily"; do
    [ ! -L "$f" ] || die "Unexpected checkpoint/configuration symlink."
done
existing=no
if [ -e "$BASE/host" ]; then
    [ -f "$BASE/host" ] || die "Invalid existing host configuration."
    saved_host=$(cat "$BASE/host")
    if [ "$saved_host" = UNCONFIGURED ]; then
        [ -e "$BASE/counter.state" ] || [ ! -e "$BASE/counter.state.daily" ] ||
            die "Checkpoint missing from existing installation; recover it manually."
    else
        valid_host "$saved_host" || die "Invalid existing host configuration."
        [ -s "$BASE/counter.state" ] || die "Checkpoint missing from existing installation; recover it manually."
    fi
    [ "$host_set" = no ] || [ "$host" = "$saved_host" ] ||
        die "Use Settings > EcoFlow to verify a new address."
    [ -z "$state_from" ] || die "Existing installation: omit --state-from to preserve it."
    existing=yes
    host=$saved_host
elif [ -e "$BASE/counter.state" ] || [ -e "$BASE/counter.state.daily" ]; then
    die "Host configuration missing; recover it manually."
fi
mkdir -p "$BASE"
chmod 700 "$BASE"
if [ "$existing" = no ]; then
    if [ -n "$state_from" ]; then
        [ -f "$state_from" ] && [ -s "$state_from" ] || die "Source checkpoint not found."
        # Validate exactly the driver's STREAM1 checkpoint syntax/ranges before importing.
        awk 'NR!=1||NF!=7||$1!="STREAM1"{exit 1} {for(i=2;i<=7;i++)if($i!~/^[0-9]+$/)exit 1;if($2<1||$2>4294967295||$3<1||$3>65535||$4>2147483647||$5>2147483647||$6<1||$7>4294967295)exit 1} END{if(NR!=1)exit 1}' "$state_from" || die "Invalid source checkpoint."
        cp "$state_from" "$BASE/counter.state.new"
        chmod 600 "$BASE/counter.state.new"
        mv "$BASE/counter.state.new" "$BASE/counter.state"
    elif [ "$host_set" = yes ]; then
        echo "Establishing initial baseline (requires online EcoFlow system)..."
        "$here/toon-ecoflow" --host "$host" --state "$BASE/counter.state" --init --once || die "Unable to initialize; inspect output."
        test -s "$BASE/counter.state" || die "No valid baseline; try again when all devices are online."
    fi
    if [ "$host_set" = no ]; then host=UNCONFIGURED; fi
fi
if [ -n "$previous_version" ]; then
    backup="$BASE/backup-$previous_version"
    [ ! -e "$backup" ] || die "Previous upgrade backup exists; review before retrying."
    mkdir "$backup"
    cp -p "$BASE/toon-ecoflow" "$BASE/host" "$BASE/counter.state" "$backup/"
    if [ -f "$BASE/counter.state.daily" ]; then
        cp -p "$BASE/counter.state.daily" "$backup/"
    fi
    cp -p "$INIT" "$backup/toon-ecoflow.init"
fi
if [ "$existing" = no ]; then
    printf '%s\n' "$host" > "$BASE/host.new"
    mv "$BASE/host.new" "$BASE/host"
fi
# Copy files only after all conflict checks and state preparation succeeded.
cp "$here/toon-ecoflow" "$BASE/toon-ecoflow.new"
chmod 700 "$BASE/toon-ecoflow.new"
mv "$BASE/toon-ecoflow.new" "$BASE/toon-ecoflow"
if [ ! -d "$target" ]; then
    mkdir "$target"
    chmod 755 "$target"
    for f in "$here/ecoFlow/"*; do
        cp "$f" "$target/${f##*/}"
        chmod 644 "$target/${f##*/}"
    done
fi
if [ -L "$link" ] && [ "$(readlink "$link")" != "$target" ]; then
    rm "$link"
fi
[ -L "$link" ] || ln -s "$target" "$link"
cp "$here/toon-ecoflow.init" "$INIT.new"
chmod 755 "$INIT.new"
mv "$INIT.new" "$INIT"
update-rc.d toon-ecoflow start 95 5 . stop 05 0 1 6 .
[ -L "$rc" ] || die "Boot link not created; do not assume autostart is enabled."
sync
"$INIT" start
echo "Installed. After a first installation or UI upgrade, reboot Toon to register the widgets."
if [ "$host" = UNCONFIGURED ]; then
    echo "Open Settings > EcoFlow and enter the STREAM master IP address."
fi
echo "Existing tiles need no reconfiguration. No production logger was changed."
