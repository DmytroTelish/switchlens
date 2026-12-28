"""Check the hardware build metadata and its exact SD footprint."""
import json
import struct
import sys
from pathlib import Path

TITLE="4200000000534450"
MODULE=f"atmosphere/contents/{TITLE}"
APP="switch/StudioSwitch"
FILES={MODULE+"/exefs.nsp", MODULE+"/flags/boot2.flag",
       APP+"/StudioSwitch.nro", APP+"/enabled.flag"}
config=json.loads(Path(__file__).with_name("config.json").read_text())
assert config["program_id"]=="0x"+TITLE
assert config["program_id_range_min"]==config["program_id"]==config["program_id_range_max"]
assert "audctl" not in config["service_access"], "video isolation must exclude audio service"
assert "audctl" not in Path(__file__).with_name("main.c").read_text()
assert "HidNpadButton_X" not in Path(__file__).with_name("controller.c").read_text()
assert set(config["service_access"])=={"sm:","set:sys","fsp-srv","omm","usb:pm","usb:hs",
                                       "i2c","psm","psc:m","time:u","spsm"}
code="".join((Path(__file__).with_name(f)).read_text() for f in ("main.c","wake_log.h"))
assert "serviceDispatchOut(spsmGetServiceSession(),2,raw)" in code
assert code.count("spsmGetServiceSession()")==1
assert all(bad not in code for bad in ("setsysSet", "spsmShutdown", "spsmPutErrorState", "timeSet", "psmSet"))
assert not config["service_host"]
assert not config["kernel_capabilities"][-1]["value"]["allow_debug"]
assert config["filesystem_access"]["permissions"]=="0x0000000000200000"
print("Service ID and permissions passed")
if len(sys.argv)>1:
    root=Path(sys.argv[1])
    assert {p.relative_to(root).as_posix() for p in root.rglob("*") if p.is_file()}==FILES
    assert (root/MODULE/"flags/boot2.flag").read_bytes()==b""
    assert (root/APP/"enabled.flag").read_bytes()==b"1"
    app=(root/APP/"StudioSwitch.nro").read_bytes()
    assert b"POWERED TV" in app and b"X  Audio" not in app
    assert app[16:20]==b"NRO0" and b"STUDIO SWITCH" in app
    off=struct.unpack_from("<I",app,24)[0]
    assert app[off:off+4]==b"ASET"
    nacp=struct.unpack_from("<Q",app,off+24)[0]+off
    assert app[nacp:nacp+14]==b"Studio Switch\0"
    assert app[nacp+0x3060:nacp+0x3070].rstrip(b"\0")==b"0.2.6"
    assert b"before boot" in app and b"Start unplugged" not in app
    raw=(root/MODULE/"exefs.nsp").read_bytes()
    magic,n,sz,_=struct.unpack_from("<4s3I",raw)
    assert magic==b"PFS0" and n==2
    base=16+24*n
    names=raw[base:base+sz]
    entries={}
    for i in range(n):
        offset,length,pos,_=struct.unpack_from("<QQII",raw,16+24*i)
        name=names[pos:].split(b"\0")[0]
        payload=raw[base+sz+offset:base+sz+offset+length]
        assert len(payload)==length
        entries[name]=payload
    assert entries[b"main"][:4]==b"NSO0"
    meta=entries[b"main.npdm"]
    assert b"audctl" not in meta
    assert meta[:4]==b"META" and b"ACI0" in meta
    assert struct.unpack_from("<Q",meta,meta.index(b"ACI0")+16)[0]==int(TITLE,16)
    print("NRO, NSO, NPDM, title ID and four-file package passed")
