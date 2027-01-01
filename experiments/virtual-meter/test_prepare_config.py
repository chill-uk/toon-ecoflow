import os
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET

from prepare_config import PACKAGE, PARENT, EXPORT, ENTRY, registry_candidate, package_candidate, prepare
from meter import Meter

FIXTURE = b'''<?xml version="1.0"?>
<Hardware>
  <!-- unrelated settings must stay byte-for-byte unchanged -->
  <installedPackages>
    <package persistent="1" showItems="0">hcb_config</package>
    <package persistent="1" showItems="1">hdrv_p1</package>
    <package persistent="1" showItems="1">hdrv_zwave</package>
  </installedPackages>
  <otherSetting attr="keep">unchanged text</otherSetting>
</Hardware>
'''


class ConfigTest(unittest.TestCase):
    def test_inserts_only_entry(self):
        actual = registry_candidate(FIXTURE)
        self.assertEqual(actual.replace(b"    "+ENTRY+b"\n", b"", 1), FIXTURE)
        self.assertEqual([x.text for x in ET.fromstring(actual).findall("./installedPackages/package")],
                         ["hcb_config", "hdrv_p1", "hdrv_zwave", PACKAGE])

    def test_preserves_crlf_and_tabs(self):
        original = FIXTURE.replace(b"    ", b"\t\t").replace(b"  ", b"\t").replace(b"\n", b"\r\n")
        actual = registry_candidate(original)
        self.assertEqual(actual.replace(b"\t\t"+ENTRY+b"\r\n", b"", 1), original)

    def test_refuses_existing_package(self):
        with self.assertRaises(ValueError):
            registry_candidate(registry_candidate(FIXTURE))

    def test_refuses_missing_or_ambiguous_registry(self):
        for value in (b"<Hardware/>", FIXTURE.replace(b"hdrv_p1", b"other"),
                      FIXTURE.replace(b"</Hardware>", b"<installedPackages/></Hardware>"),
                      FIXTURE.replace(b"hdrv_p1", b"hdrv_zwave")):
            with self.subTest(value=value), self.assertRaises(ValueError):
                registry_candidate(value)

    def test_refuses_invalid_xml_and_dtd(self):
        for value in (b"<broken", b"<!DOCTYPE Hardware>"+FIXTURE.split(b"\n",1)[1]):
            with self.assertRaises(ValueError):
                registry_candidate(value)

    def test_device_graph_and_no_native_assignments(self):
        root = ET.fromstring(package_candidate())
        parent, child = root.findall("device")
        self.assertEqual([d.findtext("uuid") for d in (parent, child)], [PARENT, EXPORT])
        self.assertEqual(child.findtext("parent"), PARENT)
        self.assertIsNone(parent.find("parent"))
        self.assertEqual(parent.findtext("internalAddress"), "lab_solar")
        self.assertEqual(child.findtext("internalAddress"), "lab_solar.export")
        self.assertEqual(parent.findtext("visibility"), "1")
        self.assertEqual(child.findtext("visibility"), "0")
        self.assertEqual(child.findtext("type"), "ZMNHXD1_export")
        self.assertEqual(child.findtext("name"), "ZMNHXD1_export")
        self.assertTrue(all(node.find("flags") is None for node in (parent, child)))
        self.assertEqual([d.findtext("package") for d in (parent, child)], [PACKAGE]*2)
        for node in (parent, child):
            self.assertEqual(set(x.text for x in node.findall("profile")) &
                             {"ElectricityFlowMeter","ElectricityQuantityMeter"},
                             {"ElectricityFlowMeter","ElectricityQuantityMeter"})
            self.assertIsNone(node.find("dependency"))
            self.assertIsNone(node.find("measureTypes"))
        self.assertNotIn(b"hdrv_p1", package_candidate())
        self.assertNotIn(b"hdrv_zwave", package_candidate())

    def test_config_matches_discovery_fixture(self):
        config = ET.fromstring(package_candidate())
        discovery = ET.fromstring(Meter().discovery()[:-1])
        by_uuid = {d.get("uuid"): d for d in discovery.findall("device")}
        self.assertEqual(set(by_uuid), {PARENT, EXPORT})
        for d in config.findall("device"):
            peer = by_uuid[d.findtext("uuid")]
            self.assertEqual(peer.get("intAddr"), d.findtext("internalAddress"))
            self.assertEqual(peer.get("parent"), d.findtext("parent"))
            self.assertEqual(peer.get("type").rsplit(":", 1)[-1], d.findtext("type"))
            self.assertEqual({s.get("type") for s in peer.findall("service")},
                             {p.text for p in d.findall("profile")})

    def test_generation_is_offline_and_source_unchanged(self):
        with tempfile.TemporaryDirectory() as tmp:
            # macOS returns temporary directories under /var, which is a
            # symlink to /private/var. Canonicalize only the trusted fixture
            # root; the generator must still reject symlinked output paths.
            root = Path(tmp).resolve(strict=True)
            src = root/"original.xml"
            src.write_bytes(FIXTURE)
            out = root/"candidate"
            result = prepare(src, out)
            self.assertIn("not installed", result["status"])
            self.assertEqual(src.read_bytes(), FIXTURE)
            self.assertEqual(len(list(out.iterdir())), 3)
            with self.assertRaises(ValueError):
                prepare(src, out)
            target = root/"link"
            target.symlink_to(out)
            with self.assertRaisesRegex(ValueError, "symlinked output path"):
                prepare(src, target/"new")
            self.assertFalse((out/"new").exists())


if __name__ == "__main__":
    unittest.main()
