"""Loopback fake hub test. Run only on a development computer, never Toon."""
import json
import time
import os
import pathlib
import socket
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from prepare_config import package_candidate

ROOT = "00000000-ec0f-4000-8000-000000000001"
PARENT = "00000000-ec0f-4000-8000-000000000002"
EXPORT = "00000000-ec0f-4000-8000-000000000003"
PHYSICAL = "27e877a9-7887-4807-ab10-556739f891ab"
DRIVER = socket.gethostname() + ":hdrv_p1"
SERVICE = "urn:hcb-hae-com:serviceId:"
NS = "urn:hcb-hae-com:service:"


class ProbeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if os.path.exists("/qmf/sbin/hdrv_p1"):
            raise RuntimeError("Never run the fake hub test on Toon")
        cls.tmp = tempfile.TemporaryDirectory()
        cls.bin = str(pathlib.Path(cls.tmp.name) / "probe")
        cls.snapshot = pathlib.Path(cls.tmp.name) / "live.json"
        cls.state = pathlib.Path(cls.tmp.name) / "counter.state"
        cls.config = pathlib.Path(cls.tmp.name) / "config.xml"
        cls.legacy = pathlib.Path(cls.tmp.name) / "legacy.json"
        cls.legacy_app = pathlib.Path(cls.tmp.name) / "legacy-app"
        subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-DDIAGNOSTIC_STEP_MS=1000",
                        f'-DSNAPSHOT_PATH="{cls.snapshot}"', f'-DSTATE_PATH="{cls.state}"',
                        f'-DP1_PATH="{cls.config}"', f'-DLEGACY_SETTINGS="{cls.legacy}"',
                        f'-DLEGACY_APP="{cls.legacy_app}"', "-o", cls.bin,
                        str(pathlib.Path(__file__).with_name("probe.c")),
                        ] + ([] if sys.platform == "darwin" else ["-lrt"]), check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def hub(self):
        # If anything already owns the port (e.g. actual Toon), bind fails
        # and the probe is not launched. No fallback to a real service.
        server = socket.socket()
        self.addCleanup(server.close)
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(("127.0.0.1", 1337))
        server.listen(1)
        server.settimeout(8)
        return server

    def launch(self, mode="--live-registration"):
        args = [self.bin, mode, "--ack-persistent-device", "10"]
        if mode == "--live-synthetic-meter":
            args[-1] = "30"
            args += ["--ack-native-baseline-wh", "1674"]
        p = subprocess.Popen(args,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(lambda: p.kill() if p.poll() is None else None)
        return p

    def read_frame(self, stream):
        data = bytearray()
        while True:
            c = stream.read(1)
            if not c:
                self.fail("unexpected EOF")
            if c == b"\0":
                return ET.fromstring(data)
            data.extend(c)
            self.assertLess(len(data), 65536)

    def fixture(self):
        now = int(time.time())
        sample = dict(schemaVersion=1, sampledAt=now, result="ok",
                      groupId=123, deviceCount=5, onlineCount=5, pvPowerW=183.5,
                      rawSolarWh=4124, adjustedSolarWh=85, status="advanced",
                      resetCount=0, publishedTest=False,
                      battery=dict(status="ok", powerW=-3, sampledAt=now),
                      daily=dict(start=now-100, end=now+100, wh=5, partial=True))
        self.config.write_text("<Config/>")
        self.legacy.write_text('{"enablePolling":"No"}')
        self.state.write_text(f"STREAM1 123 5 4123 84 {now-30} 0\n")
        self.snapshot.write_text(json.dumps(sample, separators=(",", ":")))
        return sample

    def check_sample(self):
        return subprocess.run([self.bin, "--check-snapshot"], capture_output=True)

    def test_sample_validation(self):
        valid = self.fixture()
        result = self.check_sample()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"183.500 W, durable 84 Wh", result.stdout)
        for key, value in [("sampledAt", valid["sampledAt"]-121),
                           ("sampledAt", valid["sampledAt"]+10),
                           ("groupId", 124), ("onlineCount", 4),
                           ("pvPowerW", -3), ("adjustedSolarWh", 90),
                           ("resetCount", 1), ("status", "clock-regressed"),
                           ("publishedTest", True), ("publishedNative", False)]:
            with self.subTest(key=key, value=value):
                changed = dict(valid, **{key: value})
                self.snapshot.write_text(json.dumps(changed, separators=(",", ":")))
                self.assertNotEqual(self.check_sample().returncode, 0)
        self.fixture()
        self.config.write_text("<Config>"+PARENT+"</Config>")
        self.assertNotEqual(self.check_sample().returncode, 0)
        self.fixture()
        self.legacy.write_text('{"enablePolling":"Yes"}')
        self.assertNotEqual(self.check_sample().returncode, 0)
        self.fixture()
        self.state.write_text("STREAM1 123 5 4125 86 100 0\n")
        self.assertNotEqual(self.check_sample().returncode, 0)

    def test_measurement_dialogue(self):
        self.fixture()
        server = self.hub()
        p = self.launch("--live-measurements")
        with server.accept()[0] as client, client.makefile("rb") as stream:
            client.settimeout(8)
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:connect")
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:alive")
            def query(dest, service, key):
                client.sendall(('<query class="invoke" uuid="%s" destuuid="%s" serviceid="%s%s" requestid="q1">'
                    '<u:QueryStateVariable xmlns:u="%s%s:1"><varName>%s</varName><requestId>q1</requestId>'
                    '<timeout>10</timeout></u:QueryStateVariable></query>\0' %
                    (DRIVER, dest, SERVICE, service, NS, service, key)).encode())
            for dest, key, expected in [(EXPORT, "Flow", "183.500"), (EXPORT, "Quantity", "84"),
                                       (PARENT, "Quantity", "0")]:
                query(dest, "Electricity"+key+"Meter", "CurrentElectricity"+key)
                response = self.read_frame(stream)
                self.assertEqual(response.get("requestid"), "q1")
                self.assertEqual(response[0].findtext("CurrentElectricity"+key), expected)
            self.snapshot.write_text("{}")
            query(EXPORT, "ElectricityQuantityMeter", "CurrentElectricityQuantity")
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
            stdout, stderr = p.communicate(timeout=6)
            self.assertNotEqual(p.returncode, 0)
            self.assertNotIn(b"<notify", stdout)

    def assignment_config(self, physical_mask=18, solar=False):
        def device(id, mask):
            return f"<device><dependency>{id}</dependency><deviceId>0</deviceId><measureTypes>{mask}</measureTypes></device>"
        self.config.write_text("<Config>"+device(PHYSICAL, physical_mask)+
                               (device(PARENT, 64) if solar else "")+"</Config>")

    def assignment_dialogue(self, fail=False, bad_disk=False, unexpected=False, assigned=False,
                            async_meter=False, invalid_sample=False, changed_after=False,
                            synthetic=False, production_resumes=False, lifecycle_lost=False):
        sample = self.fixture()
        if synthetic:
            sample["pvPowerW"] = 0
            self.snapshot.write_text(json.dumps(sample, separators=(",", ":")))
            original_state = self.state.read_bytes()
            original_snapshot = self.snapshot.read_bytes()
        self.assignment_config()
        server = self.hub()
        p = self.launch("--live-synthetic-meter" if synthetic else "--live-meter-get" if async_meter else "--live-solar-assignment")
        with server.accept()[0] as client, client.makefile("rb") as stream:
            client.settimeout(8)
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:connect")
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:alive")
            def meter(dest, scale, sender=DRIVER, extra="", request_id=""):
                return (f'<action class="invoke" uuid="{sender}" destuuid="{dest}" serviceid="{SERVICE}Meter"{request_id}>'
                        f'<u:MeterGet xmlns:u="{NS}Meter:1"><scale>{scale}</scale>{extra}</u:MeterGet></action>\0').encode()
            if async_meter:
                # A pre-assignment request is not allowed to publish.
                client.sendall(meter(EXPORT, 2))
            for dest in (PARENT, EXPORT):
                for key in ("Flow", "Quantity"):
                    svc = "Electricity"+key+"Meter"
                    client.sendall((f'<query class="invoke" uuid="{DRIVER}" destuuid="{dest}" serviceid="{SERVICE}{svc}" requestid="q1">'
                        f'<u:QueryStateVariable xmlns:u="{NS}{svc}:1"><varName>CurrentElectricity{key}</varName>'
                        '<requestId>q1</requestId><timeout>10</timeout></u:QueryStateVariable></query>\0').encode())
                    response = self.read_frame(stream)
                    self.assertEqual(response.tag, "query")
                    if synthetic:
                        self.assertEqual(response[0].findtext("CurrentElectricity"+key),
                                         "1674" if dest == EXPORT and key == "Quantity" else "0.000" if key == "Flow" else "0")
            def reply(op, inner):
                client.sendall((f'<action class="response" uuid="{DRIVER}" destuuid="{ROOT}" serviceid="{SERVICE}default">'
                    f'<u:{op}Response xmlns:u="{NS}default:1">{inner}</u:{op}Response></action>\0').encode())
            def block(id, sensors):
                return "<device><sensors>"+"".join(f"<sensor>{s}</sensor>" for s in sensors)+f"</sensors><deviceUuid>{id}</deviceUuid></device>"
            physical = block(PHYSICAL, ["p1Elec", "p1Gas"])
            self.assertEqual(self.read_frame(stream)[0].tag, "{"+NS+"default:1}GetSensorConfiguration")
            if bad_disk:
                self.assignment_config(16)
            reply("GetSensorConfiguration", (block(PHYSICAL, ["p1Gas"]) if fail else physical) + "\n   " + block(PARENT, ["analogSolar"] if assigned else []) + (block(EXPORT, []) if unexpected else ""))
            if fail or bad_disk or unexpected or assigned:
                self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
                stdout, stderr = p.communicate(timeout=6)
                self.assertNotEqual(p.returncode, 0)
                self.assertNotIn(b"SetSensorConfiguration", stdout)
                return
            action = self.read_frame(stream)
            self.assertEqual(action[0].tag, "{"+NS+"default:1}SetSensorConfiguration")
            devices = action[0].find("devices")
            self.assertEqual(len(devices), 1)
            self.assertEqual(devices[0].findtext("deviceUuid"), PARENT)
            self.assertEqual(devices[0].findtext("sensors/sensor"), "analogSolar")
            if async_meter:
                # Native reinitialization may issue MeterGet while the
                # assignment handshake is in flight. No early notification.
                client.sendall(meter(EXPORT, 0) + meter(EXPORT, 0))
            reply("SetSensorConfiguration", "<success>true</success>")
            self.assertEqual(self.read_frame(stream)[0].tag, "{"+NS+"default:1}GetSensorConfiguration")
            self.assignment_config(solar=True)
            reply("GetSensorConfiguration", physical+block(PARENT, ["analogSolar"]))
            def notification(dest, key, value):
                notify = self.read_frame(stream)
                self.assertEqual(notify.tag, "notify")
                self.assertEqual(notify.get("uuid"), dest)
                self.assertEqual(notify.get("serviceid"), SERVICE+"Electricity"+key+"Meter")
                self.assertIsNone(notify.get("destuuid"))
                self.assertEqual(notify.findtext("CurrentElectricity"+key), value)
            if synthetic:
                notification(EXPORT, "Quantity", "1674")
                client.sendall(meter(EXPORT, 2))
                notification(EXPORT, "Flow", "10.000")
                notification(PARENT, "Flow", "0.000")
                if production_resumes:
                    sample["pvPowerW"] = 6
                    self.snapshot.write_text(json.dumps(sample, separators=(",", ":")))
                    self.assertEqual(self.read_frame(stream)[0].tag, "{"+NS+"default:1}GetSensorConfiguration")
                    reply("GetSensorConfiguration", physical+block(PARENT, ["analogSolar"]))
                    self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
                    stdout, stderr = p.communicate(timeout=6)
                    self.assertNotEqual(p.returncode, 0)
                    self.assertNotIn(b"DIAGNOSTIC STEP sent", stdout)
                    self.assertIn(b"real solar/topology/counter changed", stderr)
                    self.assertEqual(self.state.read_bytes(), original_state)
                    return
                # One timed step after a genuine MeterGet baseline, even if
                # the driver's next quantity request is many minutes away.
                self.assertEqual(self.read_frame(stream)[0].tag, "{"+NS+"default:1}GetSensorConfiguration")
                if lifecycle_lost:
                    # Driver discarded the lab device after acknowledging it.
                    # Keep persisted config unchanged to exercise live check.
                    client.sendall(meter(EXPORT, 0))
                    reply("GetSensorConfiguration", physical)
                    self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
                    stdout, stderr = p.communicate(timeout=6)
                    self.assertNotEqual(p.returncode, 0)
                    self.assertNotIn(b"DIAGNOSTIC STEP sent", stdout)
                    self.assertIn(b"virtual solar assignment lost", stderr)
                    self.assertEqual(self.state.read_bytes(), original_state)
                    return
                reply("GetSensorConfiguration", physical+block(PARENT, ["analogSolar"]))
                notification(EXPORT, "Quantity", "1675")
                for _ in range(2):
                    client.sendall(meter(EXPORT, 0))
                    notification(EXPORT, "Quantity", "1675")
                self.assertEqual(self.state.read_bytes(), original_state)
                self.assertEqual(self.snapshot.read_bytes(), original_snapshot)
            elif async_meter:
                notification(EXPORT, "Quantity", "84")
                # Repeated, unsupported or forged actions cannot generate
                # an acknowledgement or a report. A valid action is a marker.
                client.sendall(meter(EXPORT, 1) + meter(EXPORT, 2, sender="other:hdrv_p1")
                               + meter(PHYSICAL, 2) + meter(EXPORT, 2, extra="<scale>0</scale>")
                               + meter(EXPORT, 2, extra="<rateType>2</rateType>")
                               + meter(EXPORT, 2, extra="<timeout>10</timeout>")
                               + meter(EXPORT, 0, request_id=' requestid="q1"')
                               + meter(PARENT, 2))
                notification(EXPORT, "Flow", "183.500")
                notification(PARENT, "Flow", "0.000")
                client.sendall(meter(PARENT, 0))
                notification(PARENT, "Quantity", "0")
                # Re-read fresh telemetry and durable counter for each batch.
                now = int(time.time())
                updated = json.loads(self.snapshot.read_text())
                updated.update(sampledAt=now, rawSolarWh=4127, adjustedSolarWh=88, pvPowerW=201.25)
                self.snapshot.write_text(json.dumps(updated, separators=(",", ":")))
                self.state.write_text(f"STREAM1 123 5 4127 88 {now} 0\n")
                client.sendall(meter(EXPORT, 0))
                notification(EXPORT, "Quantity", "88")
                if invalid_sample or changed_after:
                    if invalid_sample:
                        self.snapshot.write_text("{}")
                    else:
                        self.assignment_config(16, solar=True)
                    client.sendall(meter(EXPORT, 2))
                    self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
                    stdout, stderr = p.communicate(timeout=6)
                    self.assertNotEqual(p.returncode, 0)
                    self.assertEqual(stdout.count(b"METER TX "), 5)
                    return
                if lifecycle_lost:
                    self.assertEqual(self.read_frame(stream)[0].tag, "{"+NS+"default:1}GetSensorConfiguration")
                    client.sendall(meter(EXPORT, 2))
                    reply("GetSensorConfiguration", physical)
                    self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
                    stdout, stderr = p.communicate(timeout=6)
                    self.assertNotEqual(p.returncode, 0)
                    self.assertIn(b"virtual solar assignment lost", stderr)
                    self.assertEqual(stdout.count(b"METER TX "), 5)
                    return
            else:
                for key, value in (("Flow", "183.500"), ("Quantity", "84")):
                    notification(EXPORT, key, value)
            p.terminate()
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
            stdout, stderr = p.communicate(timeout=6)
            self.assertEqual(p.returncode, 0, (stdout, stderr))
            self.assertIn(b"VERIFIED:", stdout)
            if synthetic:
                self.assertEqual(stdout.count(b"DIAGNOSTIC STEP sent"), 1)
                self.assertIn(b"DIAGNOSTIC complete=1", stdout)

    def native_readback_dialogue(self, quantity="1675"):
        solar = "5f49a24e-f065-40db-a0fd-75ba0457984b"
        server = self.hub()
        p = subprocess.Popen([self.bin, "--read-native-solar", solar],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(lambda: p.kill() if p.poll() is None else None)
        with server.accept()[0] as client, client.makefile("rb") as stream:
            client.settimeout(8)
            connect = self.read_frame(stream)
            self.assertEqual(connect.get("nts"), "ssdp:connect")
            observer = connect.get("uuid")
            self.assertNotIn(observer, (ROOT, PARENT, EXPORT))
            for i, (key, value) in enumerate((("Flow", "10"), ("Quantity", quantity))):
                q = self.read_frame(stream)
                self.assertEqual(q.tag, "query")
                self.assertEqual(q.get("destuuid"), solar)
                self.assertEqual(q.get("serviceid"), SERVICE+"Electricity"+key+"Meter")
                self.assertEqual(q[0].findtext("varName"), "CurrentElectricity"+key)
                rid = q.get("requestid")
                def response(sender, v):
                    return (f'<query class="response" uuid="{sender}" destuuid="{observer}" serviceid="{q.get("serviceid")}" requestid="{rid}">'
                            f'<u:QueryStateVariableResponse xmlns:u="{NS}Electricity{key}Meter:1"><CurrentElectricity{key}>{v}</CurrentElectricity{key}>'
                            f'<requestId>{rid}</requestId></u:QueryStateVariableResponse></query>\0').encode()
                client.sendall(response(EXPORT, "9999")+response(solar, value))
            self.assertEqual(stream.read(1), b"")
            stdout, stderr = p.communicate(timeout=6)
            self.assertEqual(p.returncode, 0 if quantity else 1, (stdout, stderr))
            self.assertIn(b"NATIVE Flow: 10.000 W", stdout)
            self.assertIn(b"NATIVE Quantity: 1675.000 Wh" if quantity else b"NATIVE Quantity: response without usable value", stdout)
            self.assertNotIn(b"9999", stdout)

    def test_native_readback_is_query_only(self):
        self.native_readback_dialogue()

    def test_native_readback_reports_missing_quantity(self):
        self.native_readback_dialogue(quantity="")

    def test_native_readback_rejects_virtual_uuid(self):
        for uuid in (PARENT, EXPORT, "not-a-uuid"):
            p = subprocess.run([self.bin, "--read-native-solar", uuid], capture_output=True)
            self.assertEqual(p.returncode, 2)

    def test_synthetic_meter_single_step(self):
        self.assignment_dialogue(async_meter=True, synthetic=True)

    def test_synthetic_meter_refuses_lost_live_assignment(self):
        self.assignment_dialogue(async_meter=True, synthetic=True, lifecycle_lost=True)

    def test_synthetic_meter_refuses_resumed_solar(self):
        self.assignment_dialogue(async_meter=True, synthetic=True, production_resumes=True)

    def test_synthetic_meter_requires_explicit_baseline_and_darkness(self):
        self.fixture()
        self.assignment_config()
        for args in [[], ["--ack-native-baseline-wh", "-1"],
                     ["--ack-native-baseline-wh", "2147483647"],
                     ["--ack-native-baseline-wh", "1674junk"]]:
            p = subprocess.run([self.bin, "--live-synthetic-meter", "--ack-persistent-device", "30"]+args, capture_output=True)
            self.assertEqual(p.returncode, 2)
        p = subprocess.run([self.bin, "--live-synthetic-meter", "--ack-persistent-device", "30",
                            "--ack-native-baseline-wh", "1674"], capture_output=True)
        self.assertEqual(p.returncode, 1)
        self.assertIn(b"real solar/topology/counter changed", p.stderr)

    def test_async_meter_get(self):
        self.assignment_dialogue(async_meter=True)

    def test_async_meter_get_refuses_lost_live_assignment(self):
        self.assignment_dialogue(async_meter=True, lifecycle_lost=True)

    def test_async_meter_get_refuses_invalid_snapshot(self):
        self.assignment_dialogue(async_meter=True, invalid_sample=True)

    def test_async_meter_get_refuses_changed_physical_assignment(self):
        self.assignment_dialogue(async_meter=True, changed_after=True)

    def test_async_meter_get_refuses_wrong_live_configuration(self):
        self.assignment_dialogue(async_meter=True, fail=True)

    def test_assignment_success(self):
        self.assignment_dialogue()

    def test_assignment_refuses_wrong_live_configuration(self):
        self.assignment_dialogue(fail=True)

    def test_assignment_refuses_changed_disk_configuration(self):
        self.assignment_dialogue(bad_disk=True)

    def test_assignment_refuses_extra_device(self):
        self.assignment_dialogue(unexpected=True)

    def test_assignment_refuses_already_assigned_meter(self):
        self.assignment_dialogue(assigned=True)

    def test_selftest_and_cli(self):
        subprocess.run([self.bin, "--self-test"], check=True)
        self.assertEqual(subprocess.run([self.bin, "--live-registration"],
                                        capture_output=True).returncode, 2)

    def test_collision_prevents_announcement(self):
        server = self.hub()
        p = self.launch()
        with server.accept()[0] as client, client.makefile("rb") as stream:
            client.settimeout(6)
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:connect")
            client.sendall(('<discovery nts="ssdp:alive" uuid="%s"/>\0' % ROOT).encode())
            stdout, stderr = p.communicate(timeout=6)
            self.assertNotEqual(p.returncode, 0)
            self.assertIn(b"refusing discovery", stderr)
            self.assertNotIn(b"ANNOUNCED", stdout)

    def test_registration_dialogue(self):
        server = self.hub()
        p = self.launch()
        with server.accept()[0] as client, client.makefile("rb") as stream:
            client.settimeout(8)
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:connect")
            client.sendall(b"BoxTalk Hub Ready.\n<discovery nts=\"ssdp:alive\" uuid=\"other\"/>\0")
            announcement = self.read_frame(stream)
            self.assertEqual(announcement.get("nts"), "ssdp:alive")
            self.assertEqual(announcement.find("device").get("uuid"), PARENT)
            candidate = ET.fromstring(package_candidate())
            peers = {d.get("uuid"): d for d in announcement.findall("device")}
            self.assertEqual(set(peers), {PARENT, EXPORT})
            for d in candidate.findall("device"):
                peer = peers[d.findtext("uuid")]
                self.assertEqual(peer.get("intAddr"), d.findtext("internalAddress"))
                self.assertEqual(peer.get("parent"), d.findtext("parent"))
                self.assertEqual(peer.get("type").rsplit(":", 1)[-1], d.findtext("type"))
                self.assertEqual({s.get("type") for s in peer.findall("service")},
                                 {prof.text for prof in d.findall("profile")})
            # A compatibility discovery root may receive actual Z-Wave
            # package data. Ignore it, even when it mentions a lab UUID.
            foreign = ('<action class="response" uuid="lab:hcb_config" destuuid="%s" '
                       'serviceid="%sConfigProvider"><u:GetPackageConfigResponse '
                       'xmlns:u="%sConfigProvider:1"><PackageName>hdrv_zwave</PackageName>'
                       '<Config><device><uuid>%s</uuid><name>PRIVATE-FIXTURE</name></device>'
                       '</Config></u:GetPackageConfigResponse></action>\0'
                       % (ROOT, SERVICE, NS, PARENT)).encode()
            client.sendall(foreign)
            def query(dest, service, key):
                return ('<query class="invoke" uuid="%s" destuuid="%s" serviceid="%s%s" requestid="q1">'
                        '<u:QueryStateVariable xmlns:u="%s%s:1"><varName>%s</varName><requestId>q1</requestId><timeout>10</timeout>'
                        '</u:QueryStateVariable></query>\0' %
                        (DRIVER, dest, SERVICE, service, NS, service, key)).encode()
            status = query(PARENT, "ConnectedState", "IsConnected")
            client.sendall(status[:30])
            client.sendall(status[30:] + query(EXPORT, "ElectricityQuantityMeter", "CurrentElectricityQuantity"))
            response = self.read_frame(stream)
            self.assertEqual(response.get("requestid"), "q1")
            self.assertEqual(response[0].findtext("requestId"), "q1")
            self.assertEqual(response[0].findtext("IsConnected"), "1")
            # No measurement response should be sent. A second status query
            # serves as a stream marker without relying on a socket timeout.
            client.sendall(status)
            second = self.read_frame(stream)
            self.assertEqual(second[0].findtext("IsConnected"), "1")
            p.terminate()
            self.assertEqual(self.read_frame(stream).get("nts"), "ssdp:byebye")
            stdout, stderr = p.communicate(timeout=6)
            self.assertEqual(p.returncode, 0, (stdout, stderr))
            self.assertIn(b"withheld=1", stdout)
            self.assertIn(b"IGNORED: ConfigProvider message", stdout)
            self.assertNotIn(b"PRIVATE-FIXTURE", stdout)
            self.assertNotIn(b"GetPackageConfigResponse", stdout)
            self.assertNotIn(b"<notify", stdout)


if __name__ == "__main__":
    if os.path.exists("/qmf/sbin/hdrv_p1"):
        raise SystemExit("Never run the fake hub test on Toon")
    unittest.main()
