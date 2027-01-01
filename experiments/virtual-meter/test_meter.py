import unittest
import xml.etree.ElementTree as ET
from meter import (Meter, Framer, ProtocolError, request, IMPORT, EXPORT,
                   MAX_FRAME, DEVICE, ACTION, DRIVER)


class MeterTests(unittest.TestCase):
    def setUp(self):
        self.m = Meter()
        self.m.set_sample(250, 1234)

    def call(self, uuid, service, op, params=None, kind="action"):
        return ET.fromstring(self.m.handle(request(uuid, service, op, params, kind)[:-1])[:-1])

    def test_discovery(self):
        children = ET.fromstring(self.m.discovery()[:-1]).findall("device")
        self.assertEqual(len(children), 2)
        self.assertEqual(children[1].get("parent"), IMPORT)
        self.assertEqual(children[1].get("type"), DEVICE + "ZMNHXD1_export")
        self.assertEqual(children[1].get("intAddr"), children[0].get("intAddr") + ".export")

    def test_initialization_sequence(self):
        for kind in ("0", "1"):
            r = self.call(IMPORT, "ManufacturerSpecific", "DeviceSpecificGet",
                          {"deviceIdType": kind})
            self.assertTrue(r[0].findtext("deviceId"))
            self.assertEqual(r.get("requestid"), "lab-1")
        self.assertEqual(self.call(IMPORT, "Version", "VersionGet")[0]
                         .findtext("firmware0Version"), "8")
        for number, value, size in (("40", "10", "1"), ("42", "600", "2")):
            self.call(IMPORT, "Configuration", "SetConfigurationInt",
                      {"paramNumber": number, "value": value, "size": size})
        self.assertEqual(self.m.config, {"40": "10", "42": "600"})

    def test_export_meter_units(self):
        for scale, value in (("0", "1.234"), ("2", "250")):
            self.assertEqual(self.call(EXPORT, "Meter", "MeterGet",
                                       {"scale": scale})[0].findtext("meterValue"), value)

    def test_export_queries_and_notifications(self):
        for uuid, expected in ((IMPORT, "0"), (EXPORT, "250")):
            r = self.call(uuid, "ElectricityFlowMeter", "QueryStateVariable",
                          {"varName": "CurrentElectricityFlow"}, kind="query")
            self.assertEqual(r[0].tag, "{" + ACTION + "ElectricityFlowMeter:1}QueryStateVariableResponse")
            self.assertEqual(r[0].findtext("CurrentElectricityFlow"), expected)
        frames = [ET.fromstring(f[:-1]) for f in self.m.notifications()]
        self.assertTrue(all(f.get("uuid") == EXPORT for f in frames))
        self.assertEqual(frames[1].findtext("CurrentElectricityQuantity"), "1234")

    def test_captured_query_shape(self):
        # Actual request shape captured on Toon; replace real IDs with lab IDs.
        wire = ('<query class="invoke" uuid="%s" destuuid="%s" '
                'serviceid="urn:hcb-hae-com:serviceId:ElectricityFlowMeter">'
                '<u:QueryStateVariable xmlns:u="urn:hcb-hae-com:service:ElectricityFlowMeter:1">'
                '<varName>CurrentElectricityFlow</varName></u:QueryStateVariable></query>'
                % (DRIVER, EXPORT)).encode()
        response = ET.fromstring(self.m.handle(wire)[:-1])
        self.assertEqual(response.get("class"), "response")
        self.assertEqual(response.get("uuid"), EXPORT)
        self.assertEqual(response.get("destuuid"), DRIVER)
        self.assertNotIn("requestid", response.attrib)
        self.assertEqual(response[0].tag, "{" + ACTION + "ElectricityFlowMeter:1}QueryStateVariableResponse")
        self.assertEqual(response[0].findtext("CurrentElectricityFlow"), "250")
        with self.assertRaises(ProtocolError):
            self.m.handle(wire.replace(b"CurrentElectricityFlow", b"OtherVariable"))

    def test_connected_state(self):
        for meter, expected in ((self.m, "1"), (Meter(), "0")):
            frame = request(IMPORT, "ConnectedState", "QueryStateVariable",
                            {"varName": "IsConnected"}, "query")
            response = ET.fromstring(meter.handle(frame[:-1])[:-1])
            self.assertEqual(response[0].findtext("IsConnected"), expected)
        with self.assertRaises(ProtocolError):
            self.call(EXPORT, "ConnectedState", "QueryStateVariable",
                      {"varName": "IsConnected"}, "query")

    def test_monotonic_energy(self):
        self.m.set_sample(0, 1234)
        self.m.set_sample(100, 1235)
        for w, wh in ((-1, 1235), (10, 1234), (True, 1235), (0, 2**31)):
            with self.assertRaises(ProtocolError):
                self.m.set_sample(w, wh)
        self.assertEqual(self.m.sample, (100, 1235))

    def test_no_sample(self):
        with self.assertRaises(ProtocolError):
            Meter().notifications()

    def test_reject_unsafe_configuration(self):
        for dest, params in ((IMPORT, {"paramNumber": "99", "value": "1", "size": "1"}),
                             (EXPORT, {"paramNumber": "40", "value": "10", "size": "1"})):
            with self.assertRaises(ProtocolError):
                self.call(dest, "Configuration", "SetConfigurationInt", params)
        self.assertEqual(self.m.config, {})

    def test_reject_other_peers_and_bad_xml(self):
        good = request(IMPORT, "Version", "VersionGet")[:-1]
        for frame in (good.replace(b"offline-fixture:", b"real-toon:"),
                      good.replace(IMPORT.encode(), b"other-device"),
                      b"<bad", b"<!DOCTYPE x><x/>", b"x" * (MAX_FRAME + 1)):
            with self.assertRaises(ProtocolError):
                self.m.handle(frame)

    def test_framing(self):
        f = Framer()
        self.assertEqual(f.feed(b"ab"), [])
        self.assertEqual(f.feed(b"c\0de\0f"), [b"abc", b"de"])
        self.assertEqual(f.feed(b"g\0"), [b"fg"])
        with self.assertRaises(ProtocolError):
            f.feed(b"x" * (MAX_FRAME + 1))
        self.assertEqual(f.feed(b"ok\0"), [b"ok"])


if __name__ == "__main__":
    unittest.main()
