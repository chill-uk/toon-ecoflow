#!/usr/bin/env python3
"""Offline candidate generator. Never installs or edits a Toon configuration."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

PACKAGE = "toon_ecoflow"
PARENT = "00000000-ec0f-4000-8000-000000000002"
EXPORT = "00000000-ec0f-4000-8000-000000000003"
PARENT_ADDRESS = "lab_solar"
EXPORT_ADDRESS = PARENT_ADDRESS + ".export"
ENTRY = b'<package persistent="1" showItems="0" showDevices="0">toon_ecoflow</package>'
MAX_SIZE = 2 * 1024 * 1024


def xml(data: bytes):
    if len(data) > MAX_SIZE:
        raise ValueError("configuration exceeds size limit")
    if re.search(rb"<!\s*(DOCTYPE|ENTITY)\b", data, re.I):
        raise ValueError("DTD or entity declarations are not supported")
    try:
        return ET.fromstring(data)
    except ET.ParseError as exc:
        raise ValueError(f"invalid XML: {exc}") from exc


def registry_candidate(source: bytes) -> bytes:
    root = xml(source)
    registries = list(root.iter("installedPackages"))
    if len(registries) != 1:
        raise ValueError("expected exactly one installedPackages element")
    registry = registries[0]
    packages = [item.text.strip() for item in registry.findall("package")
                if item.text and item.text.strip()]
    if not {"hcb_config", "hdrv_p1", "hdrv_zwave"} <= set(packages):
        raise ValueError("expected Toon configuration packages missing")
    if len(packages) != len(set(packages)):
        raise ValueError("duplicate package names in original")
    if PACKAGE in packages:
        raise ValueError("EcoFlow package already present; review existing config")
    if PARENT.encode() in source or EXPORT.encode() in source:
        raise ValueError("lab UUID already present in hardware registry")
    # Insert exactly one line; preserve every original byte, including
    # comments, declaration, attributes, formatting and foreign elements.
    closes = list(re.finditer(rb"(?m)^[ \t]*</installedPackages>[ \t]*(?=\r?$)",
                              source))
    if len(closes) != 1:
        raise ValueError("expected one standalone installedPackages closing tag")
    pos = closes[0].start()
    closeline = closes[0].group()
    indent = closeline[:len(closeline) - len(closeline.lstrip(b" \t"))]
    newline = b"\r\n" if b"\r\n" in source else b"\n"
    child_indents = re.findall(rb"(?m)^([ \t]+)<package(?:\s|>)", source)
    child_indent = child_indents[-1] if child_indents else indent + b"\t"
    if not child_indent.startswith(indent) or child_indent == indent:
        child_indent = indent + b"\t"
    inserted = child_indent + ENTRY + newline
    result = source[:pos] + inserted + source[pos:]
    result_tree = xml(result)
    new_registry = list(result_tree.iter("installedPackages"))[0]
    added = [item for item in new_registry.findall("package")
             if item.text == PACKAGE]
    if len(added) != 1 or added[0].attrib != {
        "persistent": "1", "showItems": "0", "showDevices": "0"
    }:
        raise ValueError("candidate registry verification failed")
    # Original bytes remain exactly as supplied: remove the inserted span.
    if result[:pos] + result[pos+len(inserted):] != source:
        raise ValueError("original registry bytes were changed")
    return result


def package_candidate() -> bytes:
    # Derived from the investigated native device layout and existing
    # probe.c advertisements. No real Z-Wave IDs, meter counters, RRD
    # names, heating settings or physical P1 assignments are represented.
    root = ET.Element("Config", packageRevision="1")
    def add_device(uuid, kind, name, address, profiles, parent=None, visibility="1"):
        d = ET.SubElement(root, "device")
        fields = [("package", PACKAGE), ("uuid", uuid), ("type", kind),
                  ("name", name)]
        if parent:
            fields.append(("parent", parent))
        fields.extend([("internalAddress", address), ("visibility", visibility)])
        for key, value in fields:
            ET.SubElement(d, key).text = value
        for profile in profiles:
            ET.SubElement(d, "profile").text = profile
    add_device(PARENT, "ZMNHXD1", "EcoFlow Virtual Solar", PARENT_ADDRESS,
               ("ConnectedState", "ManufacturerSpecific", "Version",
                "Configuration", "Meter", "ElectricityFlowMeter",
                "ElectricityQuantityMeter"))
    add_device(EXPORT, "ZMNHXD1_export", "ZMNHXD1_export",
               EXPORT_ADDRESS,
               ("Meter", "ElectricityFlowMeter", "ElectricityQuantityMeter"),
               parent=PARENT, visibility="0")
    # Genuine children are hidden and use a dotted export internal address.
    # The temporary discovery-suppression flag 0x100 is cleared before save.
    # Meter remains a compatibility profile matching the probe advertisement.
    ET.indent(root, space="  ")
    return ET.tostring(root, encoding="utf-8", xml_declaration=True) + b"\n"


def prepare(hardware: Path, output: Path):
    # The tool must never target production paths or modify the source.
    # Require a brand-new output directory, reject symlinked ancestors.
    output = output.absolute()
    if any(p == Path("/qmf") or p == Path("/mnt/data/qmf") for p in (output, *output.parents)):
        raise ValueError("do not generate inside the live Toon configuration")
    if any(p.is_symlink() for p in (output, *output.parents) if p != Path("/")):
        raise ValueError("symlinked output path is not supported")
    if output.exists():
        raise ValueError("output must be a new directory")
    if not output.parent.is_dir():
        raise ValueError("output parent must exist")
    source = hardware.read_bytes()
    proposed = registry_candidate(source)
    config = package_candidate()
    output.mkdir(mode=0o700)
    files = {"qmf_hardware.xml.candidate": proposed,
             "config_toon_ecoflow.xml.candidate": config}
    for name, body in files.items():
        with (output / name).open("xb") as f:
            f.write(body)
    manifest = {
        "status": "offline candidate; not installed or validated on Toon",
        "source_sha256": hashlib.sha256(source).hexdigest(),
        "candidate_sha256": {name: hashlib.sha256(body).hexdigest()
                              for name, body in files.items()},
        "package": PACKAGE, "parent": PARENT, "export": EXPORT,
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hardware", type=Path, help="copy of qmf_hardware.xml")
    parser.add_argument("output", type=Path, help="new local candidate directory")
    args = parser.parse_args()
    try:
        print(json.dumps(prepare(args.hardware, args.output), indent=2))
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Refused: {exc}\n")


if __name__ == "__main__":
    main()
