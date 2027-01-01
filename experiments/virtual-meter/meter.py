#!/usr/bin/env python3
"""Offline BoxTalk virtual solar-meter experiment. Never opens a socket."""
import argparse
import xml.etree.ElementTree as ET

ROOT = "00000000-ec0f-4000-8000-000000000001"
IMPORT = "00000000-ec0f-4000-8000-000000000002"
EXPORT = "00000000-ec0f-4000-8000-000000000003"
DRIVER = "offline-fixture:hdrv_p1"
DEVICE = "urn:schemas-hcb-hae-com:device:"
SERVICE = "urn:hcb-hae-com:serviceId:"
ACTION = "urn:hcb-hae-com:service:"
MAX_FRAME = 16384
# Synthetic values ONLY: not a real Qubino product ID, serial or firmware.
PRODUCT = "000000"
SERIAL = "LAB-ONLY"


class ProtocolError(ValueError):
    pass


def encode(node):
    return ET.tostring(node, encoding="utf-8") + b"\0"


def tag(name):
    return name.rsplit("}", 1)[-1]


def operation(node, service, name):
    # Match the native template: prefix and declaration on the operation.
    return ET.SubElement(node, "u:" + name, {"xmlns:u": ACTION + service + ":1"})


def fields(node, values):
    for key, value in values.items():
        ET.SubElement(node, key).text = str(value)
    return node


class Framer:
    """Bounded NUL-delimited framing, including fragmented/coalesced input."""
    def __init__(self):
        self.pending = bytearray()

    def feed(self, chunk):
        frames = []
        for part in chunk.split(b"\0")[:-1]:
            self._append(part)
            if self.pending:
                frames.append(bytes(self.pending))
            self.pending.clear()
        self._append(chunk.split(b"\0")[-1])
        return frames

    def _append(self, part):
        if len(self.pending) + len(part) > MAX_FRAME:
            self.pending.clear()
            raise ProtocolError("oversized frame")
        self.pending.extend(part)


class Meter:
    """Candidate message shapes; not a verified Z-Wave implementation."""
    def __init__(self):
        self.sample = None
        self.config = {}

    def set_sample(self, watts, wh):
        if type(watts) is not int or type(wh) is not int:
            raise ProtocolError("integer W and Wh required")
        if not (0 <= watts <= 100000 and 0 <= wh <= 2147483647):
            raise ProtocolError("sample outside fixture bounds")
        if self.sample is not None and wh < self.sample[1]:
            raise ProtocolError("cumulative counter regressed")
        self.sample = (watts, wh)

    def discovery(self):
        node = ET.Element("discovery", {
            "nts": "ssdp:alive", "uuid": ROOT,
            "type": DEVICE + "hdrv_zwave", "version": "v"})
        for uuid, suffix, services in (
            (IMPORT, "", ("ManufacturerSpecific", "Version", "Configuration",
                          "Meter", "ConnectedState", "ElectricityFlowMeter", "ElectricityQuantityMeter")),
            (EXPORT, "_export", ("Meter", "ElectricityFlowMeter",
                                 "ElectricityQuantityMeter"))):
            attrs = {"uuid": uuid, "type": DEVICE + "ZMNHXD1" + suffix,
                     "intAddr": "lab_solar" + (".export" if suffix else ""), "version": "1"}
            if suffix:
                attrs["parent"] = IMPORT
            child = ET.SubElement(node, "device", attrs)
            for service in services:
                ET.SubElement(child, "service", {"type": service, "version": "(null)"})
        return encode(node)

    def value(self, uuid, service):
        if service == "ConnectedState" and uuid == IMPORT:
            # Driver reads IsConnected as an integer; 1 is the lab assumption.
            return "IsConnected", int(self.sample is not None)
        if self.sample is None:
            raise ProtocolError("no valid fixture sample")
        if service == "ElectricityFlowMeter":
            return "CurrentElectricityFlow", self.sample[0] if uuid == EXPORT else 0
        if service == "ElectricityQuantityMeter":
            return "CurrentElectricityQuantity", self.sample[1] if uuid == EXPORT else 0
        raise ProtocolError("unknown measurement service")

    def notifications(self):
        return [
            encode(fields(ET.Element("notify", {
                "uuid": EXPORT, "serviceid": SERVICE + service}),
                dict([self.value(EXPORT, service)])))
            for service in ("ElectricityFlowMeter", "ElectricityQuantityMeter")
        ]

    def handle(self, payload):
        if len(payload) > MAX_FRAME or b"<!" in payload or b"\0" in payload:
            raise ProtocolError("invalid XML frame")
        try:
            request = ET.fromstring(payload)
        except ET.ParseError as exc:
            raise ProtocolError("malformed XML") from exc
        if (request.get("uuid") != DRIVER or request.get("class") != "invoke"
                or request.get("destuuid") not in (IMPORT, EXPORT)):
            raise ProtocolError("not a fixture request")
        uuid = request.get("destuuid")
        service = request.get("serviceid", "")
        if not service.startswith(SERVICE):
            raise ProtocolError("invalid service")
        service = service[len(SERVICE):]
        if len(request) != 1:
            raise ProtocolError("expected one operation")
        op = request[0]
        name = tag(op.tag)
        params = {}
        for child in op:
            key = tag(child.tag)
            if key in params or len(child):
                raise ProtocolError("invalid parameters")
            params[key] = child.text or ""
        response = ET.Element(request.tag, {
            "class": "response", "uuid": uuid, "destuuid": DRIVER,
            "serviceid": SERVICE + service})
        if "requestid" in request.attrib:
            response.set("requestid", request.attrib["requestid"])
        if request.tag == "query":
            key, value = self.value(uuid, service)
            namespace = "{" + ACTION + service + ":1}"
            if op.tag != namespace + "QueryStateVariable" or params != {"varName": key}:
                raise ProtocolError("unknown query")
            fields(operation(response, service, "QueryStateVariableResponse"),
                   {key: value})
        elif request.tag == "action":
            values = self.action(uuid, service, name, params)
            fields(operation(response, service, name + "Response"), values)
        else:
            raise ProtocolError("unsupported message")
        return encode(response)

    def action(self, uuid, service, name, params):
        if service == "Meter" and name == "MeterGet":
            if params not in ({"scale": "0"}, {"scale": "2"}):
                raise ProtocolError("unsupported meter scale")
            scale = params["scale"]
            _, value = self.value(uuid, "ElectricityQuantityMeter" if scale == "0"
                                  else "ElectricityFlowMeter")
            # Candidate meter report units: kWh for scale 0, W for scale 2.
            return {"scale": scale, "meterValue":
                    ("%d.%03d" % divmod(value, 1000)) if scale == "0" else value}
        if uuid != IMPORT:
            raise ProtocolError("configuration is parent-only")
        if service == "ManufacturerSpecific" and name == "DeviceSpecificGet":
            if params == {"deviceIdType": "0"}:
                return {"deviceId": PRODUCT}
            if params == {"deviceIdType": "1"}:
                return {"deviceId": SERIAL}
        if service == "Version" and name == "VersionGet" and not params:
            return {"firmware0Version": 8, "firmware0SubVersion": 0}
        if service == "Configuration" and name == "SetConfigurationInt":
            for number, value, size in (("40", "10", "1"), ("42", "600", "2")):
                if params == {"paramNumber": number, "value": value, "size": size}:
                    self.config[number] = value  # RAM only
                    return {}
        raise ProtocolError("unsupported fixture action or parameters")


def request(uuid, service, name, params=None, kind="action"):
    node = ET.Element(kind, {"class": "invoke", "uuid": DRIVER,
                            "destuuid": uuid, "serviceid": SERVICE + service,
                            "requestid": "lab-1"})
    fields(operation(node, service, name), params or {})
    return encode(node)


def demo():
    meter = Meter()
    meter.set_sample(250, 1234)
    print("OFFLINE FIXTURE ONLY - not for transmission to Toon")
    print(meter.discovery()[:-1].decode())
    for service, name, params in (
        ("ManufacturerSpecific", "DeviceSpecificGet", {"deviceIdType": "0"}),
        ("Version", "VersionGet", {}),
        ("ManufacturerSpecific", "DeviceSpecificGet", {"deviceIdType": "1"}),
        ("Configuration", "SetConfigurationInt",
         {"paramNumber": "40", "value": "10", "size": "1"}),
        ("Configuration", "SetConfigurationInt",
         {"paramNumber": "42", "value": "600", "size": "2"}),
        ("Meter", "MeterGet", {"scale": "0"}),
        ("Meter", "MeterGet", {"scale": "2"}),
    ):
        frame = request(IMPORT, service, name, params)
        print("REQUEST ", frame[:-1].decode())
        print("RESPONSE", meter.handle(frame[:-1])[:-1].decode())
    for uuid, service, key in (
        (IMPORT, "ConnectedState", "IsConnected"),
        (EXPORT, "ElectricityFlowMeter", "CurrentElectricityFlow"),
        (EXPORT, "ElectricityQuantityMeter", "CurrentElectricityQuantity"),
    ):
        frame = request(uuid, service, "QueryStateVariable", {"varName": key}, "query")
        print("REQUEST ", frame[:-1].decode())
        print("RESPONSE", meter.handle(frame[:-1])[:-1].decode())
    for frame in meter.notifications():
        print("EXPORT  ", frame[:-1].decode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--demo", action="store_true", required=True)
    parser.parse_args()
    demo()
