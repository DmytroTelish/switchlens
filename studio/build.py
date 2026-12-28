"""Build Studio Switch and optionally the standalone Studio Sound package."""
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

# The optional launcher and one-shot process are a separate artifact.
# In particular they have no boot2 flag and no presence in the video zip.
if "--with-sound" not in sys.argv:
    sys.exit(0)
run(sys.executable,"sound/verify.py")
worker=compile_target("worker","sound/worker.c","sound/capture.c")
launcher=compile_target("launcher","sound/launcher.c")
audio=root/"sound-sd"
process=audio/"atmosphere/contents/4200000000534441"
launch=audio/"switch/StudioSound"
audio_stage=root/"sound-exefs"
for p in (process,launch,audio_stage):
    p.mkdir(parents=True,exist_ok=True)
run(tools/"elf2nso",worker,audio_stage/"main")
run(tools/"npdmtool","sound/config.json",audio_stage/"main.npdm")
run(tools/"build_pfs0",audio_stage,process/"exefs.nsp")
run(tools/"nacptool","--create","Studio Sound","Switchlens fork","0.2.2",root/"sound.nacp")
run(tools/"elf2nro",launcher,launch/"StudioSound.nro","--icon="+str(nx/"default_icon.jpg"),
    "--nacp="+str(root/"sound.nacp"))
overlay=audio/"switch/.overlays/StudioSound.ovl"
overlay.parent.mkdir(parents=True,exist_ok=True)
gxx=dk/"devkitA64/bin/aarch64-none-elf-g++"
flags=[*arch,"-Os","-Wall","-D__SWITCH__","-ffunction-sections","-fdata-sections",
       "-I"+str(nx/"include")]
run(gcc,*flags,"-std=gnu11","-Werror","-DSOUND_OVERLAY","-c","sound/launcher.c",
    "-o",root/"panel.o")
run(gxx,*flags,"-std=gnu++20","-I"+str(root.parent/"libtesla/include"),
    "-c","sound/overlay.cpp","-o",root/"overlay.o")
run(gxx,*arch,"-specs="+str(nx/"switch.specs"),"-Wl,--gc-sections",root/"overlay.o",
    root/"panel.o","-L"+str(nx/"lib"),"-lnx","-lm","-o",root/"overlay.elf")
run(tools/"elf2nro",root/"overlay.elf",overlay,"--nacp="+str(root/"sound.nacp"))
run(sys.executable,"sound/verify.py",audio)
with ZipFile(root/"StudioSound.zip","w",ZIP_DEFLATED) as z:
    for f in sorted(audio.rglob("*")):
        if f.is_file():
            z.write(f,f.relative_to(audio).as_posix())
