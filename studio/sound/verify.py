"""Enforce a separate, non-booting playback package and limited permissions."""
from pathlib import Path
import json,struct,sys
here=Path(__file__).resolve().parent
title='4200000000534441'
cfg=json.loads((here/'config.json').read_text())
assert all(cfg[k]=='0x'+title for k in ('program_id','program_id_range_min','program_id_range_max'))
assert set(cfg['service_access'])=={'sm:','set:sys','fsp-srv','usb:hs','audrec:u','psc:m','pm:shell'}
assert not cfg['service_host'] and cfg['filesystem_access']=={'permissions':'0x0000000000200000'}
assert not cfg['kernel_capabilities'][-1]['value']['allow_debug']
assert int(cfg['main_thread_stack_size'],16)>=0x10000
if len(sys.argv)>1:
    sd=Path(sys.argv[1])
    module=sd/'atmosphere'/'contents'/title/'exefs.nsp'
    launcher=sd/'switch/StudioSound/StudioSound.nro'
    overlay=sd/'switch/.overlays/StudioSound.ovl'
    assert {p for p in sd.rglob('*') if p.is_file()}=={module,launcher,overlay}
    for file,marker in [(launcher,b'GAME AUDIO TEST'),(overlay,b'Start game audio')]:
        app=file.read_bytes()
        assert app[16:20]==b'NRO0' and marker in app
        pos=struct.unpack_from('<I',app,24)[0]
        assert app[pos:pos+4]==b'ASET'
        meta=pos+struct.unpack_from('<Q',app,pos+24)[0]
        assert app[meta:meta+13]==b'Studio Sound\0' and app[meta+0x3060:meta+0x3066]==b'0.2.3\0'
    assert b'/control.ini' in overlay.read_bytes() and b'100% = +20 dB' in overlay.read_bytes()
    assert b'Game boost' not in overlay.read_bytes()
    raw=module.read_bytes()
    magic,n,sz,_=struct.unpack_from('<4s3I',raw)
    assert magic==b'PFS0' and n==2
    base=16+24*n
    entries={}
    for i in range(n):
        offset,length,name,_=struct.unpack_from('<QQII',raw,16+24*i)
        data=raw[base+sz+offset:base+sz+offset+length]
        assert len(data)==length
        entries[raw[base+name:base+sz].split(b'\0')[0]]=data
    assert entries[b'main'][:4]==b'NSO0'
    npdm=entries[b'main.npdm']
    assert npdm[:4]==b'META' and struct.unpack_from('<Q',npdm,npdm.index(b'ACI0')+16)[0]==int(title,16)
    assert b'audrec:u' in npdm and b'usb:hs' in npdm and b'pm:shell' in npdm
    assert not any(s in npdm for s in (b'audctl',b'audin:u',b'usb:pm',b'i2c',b'omm\0'))
print('Studio Sound opt-in package and permission checks passed.')
