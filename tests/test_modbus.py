"""Local FC03 fixture; no real hardware or BoxTalk access."""
import json
import socketserver
import struct
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

class Fixture(socketserver.BaseRequestHandler):
    def handle(self):
        req = b""
        while len(req) < 12:
            part = self.request.recv(12-len(req))
            if not part:
                return
            req += part
        tx, protocol, length, unit, fc, register, count = struct.unpack(">HHHBBHH", req)
        self.server.requests.append((fc, register, count))
        self.server.request_times.append(time.monotonic())
        assert (protocol, length, unit, fc) == (0, 6, 1, 3)
        values = {0xAC41: struct.pack(">HHH", 5, 1, self.server.online),
                  0xAC45: struct.pack(">I", 1439240194),
                  0x9E4B: struct.pack(">f", 128.0),
                  0xA511: struct.pack(">f", self.server.kwh)}
        data = values[register]
        assert len(data) == 2*count
        if self.server.exception:
            self.request.sendall(struct.pack(">HHHBBB", tx, 0, 3, 1, 0x83, 2))
            return
        if self.server.invalid or (self.server.fail_first and len(self.server.requests)==1):
            tx = (tx+1) % 65536
        response = struct.pack(">HHHBBB", tx, 0, len(data)+3, 1, 3, len(data))+data
        self.request.sendall(response[:5])
        self.request.sendall(response[5:])

class Test(unittest.TestCase):
    def setUp(self):
        self.server = socketserver.ThreadingTCPServer(("127.0.0.1",0), Fixture)
        self.server.requests=[]; self.server.request_times=[]
        self.server.online=5;self.server.kwh=3.781;self.server.invalid=False
        self.server.exception=False;self.server.fail_first=False
        self.thread = threading.Thread(target=self.server.serve_forever,daemon=True)
        self.thread.start()
    def tearDown(self):
        self.server.shutdown();self.server.server_close();self.thread.join()
    def run_driver(self,*args):
        p=subprocess.run(["./toon-ecoflow","--host","127.0.0.1","--port",
                          str(self.server.server_address[1]),"--once","--request-gap-ms","0",*args],
                         capture_output=True,text=True,timeout=20)
        return p, json.loads(p.stdout) if p.stdout else {}
    def test_valid(self):
        p,d=self.run_driver()
        self.assertEqual(p.returncode,0)
        self.assertEqual((d["rawSolarWh"],d["pvPowerW"],d["adjustedSolarWh"]),(3781,128,0))
        self.assertFalse(d["publishedTest"])
        self.assertEqual([x[1] for x in self.server.requests],[0xAC41,0xAC45,0x9E4B,0xA511,0xAC41,0xAC45])
    def test_stale_transaction(self):
        self.server.invalid=True
        p,d=self.run_driver()
        self.assertNotEqual(p.returncode,0);self.assertEqual(d["result"],"error")
        self.assertIn("invalid MBAP",p.stderr)
        self.assertEqual(len(self.server.requests),3)
    def test_retry_and_pacing(self):
        self.server.fail_first=True
        p,d=self.run_driver("--request-gap-ms","100","--verbose")
        self.assertEqual(p.returncode,0,p.stderr)
        self.assertEqual(len(self.server.requests),7)
        self.assertIn("invalid MBAP",p.stderr)
        self.assertIn("FC03 0xac41 OK",p.stderr)
        for a,b in zip(self.server.request_times,self.server.request_times[1:]):
            self.assertGreaterEqual(b-a,0.095)
    def test_exception(self):
        self.server.exception=True
        p,d=self.run_driver()
        self.assertNotEqual(p.returncode,0)
        self.assertIn("Modbus exception 0x02",p.stderr)
        self.assertEqual(len(self.server.requests),1)
    def test_incomplete(self):
        self.server.online=4
        p,d=self.run_driver()
        self.assertNotEqual(p.returncode,0);self.assertEqual(d["status"],"incomplete")
    def test_persistence(self):
        with tempfile.TemporaryDirectory() as tmp:
            state=str(Path(tmp)/"checkpoint")
            p,_=self.run_driver("--state",state);self.assertEqual(p.returncode,2)
            p,d=self.run_driver("--state",state,"--init");self.assertEqual(p.returncode,0)
            self.server.kwh=3.807
            p,d=self.run_driver("--state",state);self.assertEqual(p.returncode,0)
            self.assertEqual(d["adjustedSolarWh"],26)
            p,d=self.run_driver("--state",state);self.assertEqual(d["adjustedSolarWh"],26)
            Path(state).write_text("corrupt")
            p,_=self.run_driver("--state",state);self.assertEqual(p.returncode,2)
if __name__=="__main__":
    unittest.main()
