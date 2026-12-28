"""Verify scope of the Studio Lab standalone speaker probe."""
from pathlib import Path
import sys
root=Path(__file__).resolve().parent
code=''.join((root/name).read_text() for name in ('main.c','transport.h','transfer.h'))+(root/'../studio-lab/audio.c').read_text()
for unsafe in ("usbHsIfReset", "audctl", "i2c", '"omm"', "psm", "SetVolume", "SetAudio", "usbHsIfCtrlXfer("):
    assert unsafe not in code
assert "usbHsQueryAvailableInterfaces" in code and "running && appletMainLoop()" in code
assert "HidNpadButton_X" in code and "speakerTrial(" in code
assert code.count("usbHsIfSetInterface(")==2
assert "usbHsIfSetInterface(&play,&info,1)" in code and "usbHsIfSetInterface(&play,&info,0)" in code
assert "usbHsIfOpenUsbEp(&play,&ep,QueueDepth,576,&endpoint)" in code
assert "usbHsEpClose(&ep)" in code and "usbHsEpBatchBufferAsync(" in code
assert "usbHsEpPostBufferAsync(" not in code and "usbHsIfGetCurrentFrame(&play" in code
assert "usbHsIfClose(&play)" in code and "usbHsIfClose(&control)" in code
assert "eventWait(&ep.eventXfer," in code and "eventWait(&s->eventCtrlXfer," in code
assert "eventWait(&ep.eventXfer,UINT64_MAX)" not in code
assert "{0x80,6,0x0200,0,bytes" in code and "{0xa1,1,0x0100,0x2902,4" in code
assert "fetch(s,9,false)" in code and "sameHeader(header,cache,*size)" in code
assert "fetch(&play,1116" not in code and "fetch(s,*size,false)" in code
assert "speakerLayout(cache," in code and "rateOK(" in code
if len(sys.argv)>1:
    data=Path(sys.argv[1]).read_bytes()
    assert data[16:20]==b"NRO0" and b"STUDIO LAB" in data and b"USB speaker test" in data
    off=int.from_bytes(data[24:28],"little")
    assert data[off:off+4]==b"ASET"
    pos=off+int.from_bytes(data[off+24:off+32],"little")
    assert data[pos:pos+11]==b"Studio Lab\0" and b"0.3.3" in data[pos:pos+16384]
    assert b"ommpolicy" not in data
    print("Standalone speaker test NRO and metadata passed")
print("Standalone speaker adapter checks passed")
