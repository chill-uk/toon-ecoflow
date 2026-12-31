"""Loopback fake hub test. Run only on a development computer, never Toon."""
import os
import pathlib
import socket
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = "00000000-ec0f-4000-8000-000000000001"
PARENT = "00000000-ec0f-4000-8000-000000000002"
EXPORT = "00000000-ec0f-4000-8000-000000000003"
DRIVER = socket.gethostname() + ":hdrv_p1"
SERVICE = "urn:hcb-hae-com:serviceId:"
NS = "urn:hcb-hae-com:service:"


class ProbeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.bin = str(pathlib.Path(cls.tmp.name) / "probe")
        subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-o", cls.bin, str(pathlib.Path(__file__).with_name("probe.c")),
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

    def launch(self):
        p = subprocess.Popen([self.bin, "--live-registration",
                              "--ack-persistent-device", "10"],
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
            self.assertNotIn(b"<notify", stdout)


if __name__ == "__main__":
    if os.path.exists("/qmf/sbin/hdrv_p1"):
        raise SystemExit("Never run the fake hub test on Toon")
    unittest.main()
