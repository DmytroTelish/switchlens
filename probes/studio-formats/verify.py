from pathlib import Path
import sys
root=Path(__file__).resolve().parent
code=(root/'main.c').read_text()+(root/'../studio-lab/audio.c').read_text()
for unsafe in ("usbHsIfSet", "usbHsIfReset","usbHsIfOpenUsbEp","audctl", "i2c", '"omm"', "psm", "SetVolume", "SetAudio"):
    assert unsafe not in code
assert code.count("usbHsAcquireUsbIf(")==1 and code.count("usbHsIfClose(")==1
assert "usbHsQueryAvailableInterfaces" in code and "req={0x80,6,0x0200,0,bytes" in code
assert "running && appletMainLoop()" in code and "while (running)" in code
assert "if (!u || !foreground())" in code and "if (timeout || !foreground()) return;" in code
if len(sys.argv)>1:
    data=Path(sys.argv[1]).read_bytes()
    assert data[16:20]==b"NRO0" and b"STUDIO LAB" in data and b"USB audio formats" in data
    off=int.from_bytes(data[24:28],"little")
    assert data[off:off+4]==b"ASET"
    pos=off+int.from_bytes(data[off+24:off+32],"little")
    assert data[pos:pos+11]==b"Studio Lab\0"
    assert b"ommpolicy" not in data
    print("Standalone audio inspector NRO and metadata passed")
print("Read-only audio inspection adapter checks passed")
