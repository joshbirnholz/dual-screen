#!/usr/bin/env python3
"""Actual native Remote Start client against the ordinary authenticated service."""
from pathlib import Path
import subprocess,os
root=Path(__file__).resolve().parents[2]
module=root/'wup/build/host/libdualscreen_gamepad.dylib'
if not module.exists(): module=root/'wup/build/host/libdualscreen_gamepad.so'
os.environ['DUALSCREEN_GAMEPAD_MODULE']=str(module)
server=subprocess.Popen([str(root/'build/tests/gamepad_remote_host_driver')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
try:
    for line in server.stdout:
        if line.startswith('PAIRED '):
            _,host_id,token=line.strip().split(); break
    else: raise AssertionError('Remote Start test service did not start')
    client=subprocess.run([str(root/'wup/build/tests/control-driver'),host_id,token],capture_output=True,text=True,timeout=8)
    rest,error=server.communicate(timeout=3)
    assert client.returncode==0,(client.stdout,client.stderr,rest,error)
    assert server.returncode==0,(rest,error)
    print(client.stdout.strip())
finally:
    if server.poll() is None: server.kill(); server.communicate()
