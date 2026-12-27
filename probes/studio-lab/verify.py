"""Check the standalone build's allowed surface and embedded identity."""
import sys
from pathlib import Path
root=Path(__file__).parent
code="\n".join((root/p).read_text() for p in ("main.c","lab.c","audio.c"))
for forbidden in ("setVolume","SetVolume","SetAudio","psmSet","psmEnable","psmDisable",
                  "audctl","usbHsAcquire","usbHsIf","boot2.flag","i2csessionReceive","audoutPlayBuffer"):
    assert forbidden not in code, forbidden
assert code.count("i2csessionSendAuto(")==1
assert code.count("serviceDispatchIn(&omm,10,")==1
assert "audout:u" in code and "usbHsQueryAllInterfaces" in code
assert "actionFresh(" in code and "WaitReplug" in code and "linkCanAct(" in code
assert "StudioLab" in code and "O_EXCL" in code
if len(sys.argv)>1:
    data=Path(sys.argv[1]).read_bytes()
    assert data[16:20]==b"NRO0" and b"STUDIO LAB" in data
    off=int.from_bytes(data[24:28],"little")
    assert data[off:off+4]==b"ASET"
    pos=off+int.from_bytes(data[off+24:off+32],"little")
    assert data[pos:pos+11]==b"Studio Lab\0"
    print("Studio Lab NRO and metadata verified")
print("Standalone adapter checks passed")
