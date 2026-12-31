"""Local FC03 fixture; no real hardware or BoxTalk access."""
import json
import socketserver
import select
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
                  0xAC45: struct.pack(">I", 1439240194 + int(self.server.change_group and len(self.server.requests)>6)),
                  0x9E4B: struct.pack(">f", 128.0),
                  0xA511: struct.pack(">f", self.server.kwh),
                  0x9E4D: struct.pack(">f", self.server.battery_power),
                  0x9E4F: struct.pack(">H", self.server.soc),
                  0x9E68: struct.pack(">I", self.server.capacity)}
        data = values[register]
        assert len(data) == 2*count
        if self.server.exception or register==self.server.failed_register:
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
        self.server.failed_register=None;self.server.change_group=False
        self.server.battery_power=8;self.server.soc=25;self.server.capacity=16528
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
        self.assertFalse(d["publishedTest"]);self.assertNotIn("battery",d)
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
    def test_battery_sample(self):
        p,d=self.run_driver("--battery")
        self.assertEqual(p.returncode,0,p.stderr)
        self.assertGreater(d["battery"].pop("sampledAt"),0)
        self.assertEqual(d["battery"],dict(status="ok",powerW=8,socPercent=25,
                                           fullCapacityWh=16528,estimatedStoredWh=4132))
        self.assertEqual([x[1] for x in self.server.requests],
                         [0xAC41,0xAC45,0x9E4B,0xA511,0xAC41,0xAC45,
                          0x9E4D,0x9E4F,0x9E68,0xAC41,0xAC45])
    def test_battery_negative_zero_soc(self):
        self.server.battery_power=-400;self.server.soc=0
        p,d=self.run_driver("--battery")
        self.assertEqual(p.returncode,0)
        self.assertEqual(d["battery"]["powerW"],-400)
        self.assertEqual(d["battery"]["estimatedStoredWh"],0)
    def test_battery_invalid(self):
        self.server.soc=101
        p,d=self.run_driver("--battery")
        self.assertEqual(p.returncode,0)
        self.assertEqual(d["battery"]["status"],"invalid")
        self.assertIsNone(d["battery"]["socPercent"])
    def test_battery_failure_keeps_solar(self):
        self.server.failed_register=0x9E68
        p,d=self.run_driver("--battery")
        self.assertEqual(p.returncode,0)
        self.assertEqual(d["status"],"baseline")
        self.assertEqual(d["pvPowerW"],128)
        self.assertEqual(d["battery"]["status"],"read-failed")
        self.assertIsNone(d["battery"]["powerW"])
    def test_battery_topology_change(self):
        self.server.change_group=True
        p,d=self.run_driver("--battery")
        self.assertEqual(p.returncode,0)
        self.assertEqual(d["battery"]["status"],"topology-changed")
        self.assertIsNone(d["battery"]["fullCapacityWh"])
    def test_battery_incomplete(self):
        self.server.online=4
        p,d=self.run_driver("--battery")
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(d["battery"]["status"],"incomplete")
        self.assertEqual(len(self.server.requests),6)
    def test_ram_snapshot(self):
        with tempfile.TemporaryDirectory(dir="/tmp") as tmp:
            snap=Path(tmp)/"live.json"
            p,d=self.run_driver("--battery","--snapshot",str(snap))
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertEqual(d,json.loads(snap.read_text()))
            self.assertEqual(d["schemaVersion"],1)
            self.assertGreater(d["sampledAt"],0)
            self.assertEqual(snap.stat().st_mode & 0o777,0o644)
            self.assertEqual(list(Path(tmp).iterdir()),[snap])
            self.server.exception=True
            p,d=self.run_driver("--battery","--snapshot",str(snap))
            self.assertNotEqual(p.returncode,0)
            self.assertEqual(d,json.loads(snap.read_text()))
            self.assertEqual(d["result"],"error")
            self.assertNotIn("battery",d)
    def test_daily_counter_restart_and_invalid_checkpoint(self):
        with tempfile.TemporaryDirectory() as tmp:
            state=Path(tmp)/"counter.state"
            args=("--state",str(state),"--daily-zone","UTC")
            p,d=self.run_driver(*args,"--init")
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertEqual(d["daily"]["wh"],0)
            self.assertTrue(d["daily"]["partial"])
            self.assertFalse(d["publishedTest"])
            day=Path(str(state)+".daily")
            checkpoint=day.read_bytes()
            self.server.kwh=3.801
            p,d=self.run_driver(*args)
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertEqual(d["daily"]["wh"],20)
            self.assertEqual(day.read_bytes(),checkpoint)
            self.server.online=4
            p,d=self.run_driver(*args)
            self.assertNotIn("daily",d)
            self.server.online=5
            day.write_text("corrupt")
            p,d=self.run_driver(*args)
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertNotIn("daily",d)
            self.assertEqual(day.read_text(),"corrupt")
    def test_service_recovers_without_restart(self):
        self.server.exception=True
        p=subprocess.Popen(["./toon-ecoflow","--host","127.0.0.1","--port",
                            str(self.server.server_address[1]),"--interval","5","--request-gap-ms","0"],
                           stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,text=True)
        try:
            self.assertTrue(select.select([p.stdout],[],[],10)[0])
            self.assertEqual(json.loads(p.stdout.readline())["result"],"error")
            self.server.exception=False
            self.assertTrue(select.select([p.stdout],[],[],12)[0])
            self.assertEqual(json.loads(p.stdout.readline())["result"],"ok")
            self.assertIsNone(p.poll())
        finally:
            p.terminate()
            p.communicate(timeout=10)

    def test_settings_change_and_rejection(self):
        for group, expected in [(1439240194,"saved"),(123,"different-group")]:
            with tempfile.TemporaryDirectory(dir="/tmp") as tmp:
                path=Path(tmp)
                host=path/"host"; request=path/"request"; settings=path/"settings.json"
                state=path/"state"; log=path/"log"
                host.write_text("127.0.0.2\n")
                request.write_text("127.0.0.1\n")
                original=f"STREAM1 {group} 5 3781 14 {int(time.time())-30} 0\n"
                state.write_text(original)
                log.write_text("X"*18000)
                p=subprocess.run(["./toon-ecoflow","--host-file",str(host),"--host-request",str(request),
                    "--settings",str(settings),"--state",str(state),"--log",str(log),"--port",
                    str(self.server.server_address[1]),"--once","--request-gap-ms","0"],
                    capture_output=True,text=True,timeout=20)
                result=json.loads(settings.read_text())
                self.assertEqual(result["status"],expected)
                self.assertEqual(host.read_text(),"127.0.0.1\n" if expected=="saved" else "127.0.0.2\n")
                self.assertEqual(state.read_text(),original)
                self.assertFalse(request.exists())
                self.assertLess(log.stat().st_size,16384)
                d=json.loads(p.stdout)
                if expected=="saved":
                    self.assertEqual(p.returncode,0)
                    self.assertEqual(d["adjustedSolarWh"],14)
                else:
                    self.assertEqual(d["result"],"error")

    def test_first_setup_and_restart(self):
        with tempfile.TemporaryDirectory(dir="/tmp") as tmp:
            root=Path(tmp); host=root/"host"; state=root/"state"; request=root/"request"; settings=root/"settings"
            args=["./toon-ecoflow","--host-file",str(host),"--state",str(state),
                  "--host-request",str(request),"--settings",str(settings),
                  "--port",str(self.server.server_address[1]),"--once","--request-gap-ms","0"]
            def run():
                p=subprocess.run(args,capture_output=True,text=True,timeout=20)
                return p, json.loads(p.stdout) if p.stdout else {}
            host.write_text("UNCONFIGURED\n")
            p,d=run()
            self.assertEqual(d["status"],"unconfigured")
            self.assertEqual(json.loads(settings.read_text())["status"],"unconfigured")
            self.assertFalse(state.exists());self.assertEqual(self.server.requests,[])
            self.server.exception=True
            request.write_text("127.0.0.1\n")
            p,d=run()
            self.assertEqual(json.loads(settings.read_text())["status"],"unreachable")
            self.assertEqual(host.read_text(),"UNCONFIGURED\n");self.assertFalse(state.exists())
            self.server.exception=False
            self.server.online=4
            request.write_text("127.0.0.1\n")
            p,d=run()
            self.assertEqual(json.loads(settings.read_text())["status"],"incomplete")
            self.assertEqual(host.read_text(),"UNCONFIGURED\n");self.assertFalse(state.exists())
            self.server.online=5
            request.write_text("127.0.0.1\n")
            p,d=run()
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertEqual(host.read_text(),"127.0.0.1\n")
            self.assertEqual(json.loads(settings.read_text())["status"],"saved")
            self.assertEqual(d["adjustedSolarWh"],0)
            self.assertTrue(state.read_text().startswith("STREAM1 1439240194 5 3781 0 "))
            self.server.kwh=3.801
            p,d=run();self.assertEqual(d["adjustedSolarWh"],20)
            # Missing state with established host must fail closed.
            state.unlink()
            p,d=run();self.assertEqual(p.returncode,2)
            # Missing state with existing daily data must also fail closed.
            host.write_text("UNCONFIGURED\n")
            Path(str(state)+".daily").write_text("existing")
            p,d=run();self.assertEqual(p.returncode,2)

    def test_setup_with_imported_checkpoint(self):
        with tempfile.TemporaryDirectory(dir="/tmp") as tmp:
            root=Path(tmp); host=root/"host"; state=root/"state"; request=root/"request"; settings=root/"settings"
            host.write_text("UNCONFIGURED\n")
            args=["./toon-ecoflow","--host-file",str(host),"--state",str(state),
                  "--host-request",str(request),"--settings",str(settings),
                  "--port",str(self.server.server_address[1]),"--once","--request-gap-ms","0"]
            for group,status in [(123,"different-group"),(1439240194,"saved")]:
                original=f"STREAM1 {group} 5 3781 91 {int(time.time())-30} 0\n"
                state.write_text(original)
                request.write_text("127.0.0.1\n")
                p=subprocess.run(args,capture_output=True,text=True,timeout=20)
                self.assertEqual(json.loads(settings.read_text())["status"],status)
                self.assertEqual(state.read_text(),original)
                if status=="saved":
                    self.assertEqual(p.returncode,0,p.stderr)
                    self.assertEqual(json.loads(p.stdout)["adjustedSolarWh"],91)
                else:
                    self.assertEqual(host.read_text(),"UNCONFIGURED\n")

    def test_snapshot_rejects_non_tmp_path(self):
        p,d=self.run_driver("--snapshot","/etc/toon-ecoflow-live.json")
        self.assertEqual(p.returncode,2)
        self.assertEqual(self.server.requests,[])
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
