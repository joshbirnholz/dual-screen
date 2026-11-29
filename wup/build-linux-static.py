#!/usr/bin/env python3
"""Cross-build a static x86_64 Linux probe with Zig cc and NASM.
Set ZIG to the Zig executable. Native host-only builds use build-host.sh.
"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess

root=Path(__file__).resolve().parent
out=root/"build/linux-x86_64"
out.mkdir(parents=True,exist_ok=True)
zig=shutil.which(os.environ.get("ZIG","zig"))
if not zig:
    raise SystemExit("Set ZIG to a Zig executable (tested: 0.14.1)")
if not shutil.which("nasm"):
    raise SystemExit("NASM is needed to retain x264's x86 SIMD implementation")
src=out/"x264"
revision="b35605ace3ddf7c1a5d67a2eb553f034aef41d55"
def run(args,**kwargs):
    subprocess.run([str(x) for x in args],check=True,**kwargs)
if not (src/".patched").exists():
    run(["git","init","-q",src])
    run(["git","-C",src,"fetch","-q","--depth","1","https://code.videolan.org/videolan/x264.git",revision])
    run(["git","-C",src,"checkout","-q","FETCH_HEAD"])
    run(["git","-C",src,"apply",root/"third_party/wupstream/x264-drh-mode.patch"])
    (src/".patched").write_text(revision+"\n")
wrapper=out/"zig-cc"
wrapper.write_text("#!/bin/sh\nexec "+shlex.quote(zig)+" cc -target x86_64-linux-musl \"$@\"\n")
wrapper.chmod(0o755)
env={**os.environ,"CC":str(wrapper),"AR":zig+" ar","RANLIB":zig+" ranlib"}
if not (src/"libx264.a").exists():
    run(["./configure","--host=x86_64-linux-musl","--enable-static","--disable-cli", "--disable-opencl","--bit-depth=8","--extra-ldflags=-static"],cwd=src,env=env)
    run(["make","-j4","libx264.a"],cwd=src,env=env)
run([wrapper,"-static","-O2","-Wall","-Wextra","-I"+str(src),"-I"+str(root/"third_party/wupstream"),
     root/"host/sketch.c",root/"host/menu_render.c",root/"host/fonts.c",root/"third_party/wupstream/wupstream.c",
     src/"libx264.a","-lpthread","-lm","-Wl,-z,noexecstack","-o",out/"dualscreen-gamepad-probe"])
print(out/"dualscreen-gamepad-probe")
