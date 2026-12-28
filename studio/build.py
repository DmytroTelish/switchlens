"""Build only Studio Switch with the pinned devkitA64 environment."""
import os
import subprocess
import sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

here=Path(__file__).resolve().parent
os.chdir(here)
dk=Path(os.environ.get("DEVKITPRO","/opt/devkitpro"))
nx=dk/"libnx"
tools=dk/"tools/bin"
gcc=dk/"devkitA64/bin/aarch64-none-elf-gcc"
arch=["-march=armv8-a+crc+crypto","-mtune=cortex-a57","-mtp=soft","-fPIE"]
root=here.parent/"build/studio-switch"
out=root/"sd"
title=out/"atmosphere/contents/4200000000534450"
app=out/"switch/StudioSwitch"
stage=root/"exefs"
for p in (title/"flags",app,stage):
    p.mkdir(parents=True,exist_ok=True)
def run(*args):
    subprocess.run(args,check=True)
def compile_target(name,*sources):
    dst=root/(name+".elf")
    run(gcc,*arch,"-std=gnu11","-Os","-Wall","-Wextra","-Werror","-D__SWITCH__",
        "-ffunction-sections","-fdata-sections","-I"+str(nx/"include"),
        "-specs="+str(nx/"switch.specs"),"-Wl,--gc-sections",*sources,
        "-L"+str(nx/"lib"),"-lnx","-lm","-o",dst)
    return dst

run(sys.executable,"verify.py")
service=compile_target("service","main.c","engine.c","../probes/studio-link/link_test.c")
run(tools/"elf2nso",service,stage/"main")
run(tools/"npdmtool","config.json",stage/"main.npdm")
run(tools/"build_pfs0",stage,title/"exefs.nsp")
control=compile_target("control","controller.c")
run(tools/"nacptool","--create","Studio Switch","Switchlens fork","0.2.6",root/"control.nacp")
run(tools/"elf2nro",control,app/"StudioSwitch.nro","--icon="+str(nx/"default_icon.jpg"),
    "--nacp="+str(root/"control.nacp"))
(app/"enabled.flag").write_bytes(b"1")
(title/"flags/boot2.flag").write_bytes(b"")
run(sys.executable,"verify.py",out)
with ZipFile(root/"StudioSwitch.zip","w",ZIP_DEFLATED) as z:
    for f in sorted(out.rglob("*")):
        if f.is_file():
            z.write(f,f.relative_to(out).as_posix())
