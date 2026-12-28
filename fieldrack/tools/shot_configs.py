#!/usr/bin/env python3
"""Writes the example configurations for the screenshots. Usage: shot_configs.py <fieldrack_run> <dir>"""
import json
import subprocess
import sys

run, out = sys.argv[1:]


def sample(role, **changes):
    config = json.loads(subprocess.check_output([run, "sample", str(role)]))
    config.update(changes)
    return config


def write(path, config):
    with open(f"{out}/{path}", "w") as f:
        json.dump(config, f)


# The controller expects FieldRack's own modules: 8 bytes in (0x108) and 8 bytes out (0x208).
write("plc.json", sample(5, name="Boiler PLC", device_name="fieldrack"))
with open(f"{out}/own.xml", "wb") as f:
    f.write(subprocess.check_output([run, "gsdml"]))
plc = json.loads(subprocess.check_output([run, "import", f"{out}/plc.json", f"{out}/own.xml", "1=0x108", "2=0x208"]))

write("home/FieldRack/configs/boiler-plc.json", plc)
write("home/FieldRack/configs/burner-drive.json", sample(2, name="Burner drive", unit=7))
write("home/FieldRack/configs/line-data.json", sample(7, name="Line data", endpoint="192.168.0.30:4840", signals=[]))
user = {"user": "osa", "password": "test"}
da, ae = "{8E4C51B6-3F0D-4B7E-9C1A-46524B530401}", "{11111111-2222-3333-4444-555555555555}"
write("home/FieldRack/configs/plant-alarms.json", sample(11, name="Plant alarms", server_ip="192.168.0.41", program="Plant.Alarms", **{"class": ae}, **user))
write("home/FieldRack/configs/tank-farm.json", sample(9, name="Tank farm", server_ip="192.168.0.40", program="FieldRack.Simulator.1", **{"class": da}, **user))
write("home/FieldRack/configs/pump-station.json", sample(0, name="Pump station"))
write("home/FieldRack/configs/remote-io.json", sample(4, name="Remote I/O", station="remote-io-1"))

# The other end of the cable.
write("peer-device.json", sample(4, interface="frshots"))
write("peer-opcua.json", sample(6, interface="frshots", ip="192.168.0.30"))
write("peer-opcda.json", sample(8, interface="frshots", ip="192.168.0.40", **user))
write("peer-client.json", sample(1, interface="frshots", ip="192.168.0.2"))
