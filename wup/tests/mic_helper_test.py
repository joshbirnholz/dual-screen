#!/usr/bin/env python3
"""Check virtual-source creation/cleanup with a fake pactl, touching no audio server."""
from pathlib import Path
import json, os, subprocess, sys, tempfile
root=Path(__file__).resolve().parents[2]
for status in (0,7):
    with tempfile.TemporaryDirectory(prefix='dualscreen-mic-helper-') as task_dir:
        directory=Path(task_dir)
        command=directory/'pactl'
        command.write_text('#!/usr/bin/env python3\nimport json,os,sys\nwith open(os.environ["DSWP_TEST_COMMANDS"],"a") as f: f.write(json.dumps(sys.argv[1:])+"\\n")\nif sys.argv[1]=="load-module": print(42)\n')
        command.chmod(0o755)
        logfile=directory/'commands.jsonl'
        env={**os.environ,'PATH':str(directory)+os.pathsep+os.environ['PATH'],
             'XDG_RUNTIME_DIR':str(directory),'DSWP_TEST_COMMANDS':str(logfile)}
        host='import os,stat,sys; p=os.environ["DUALSCREEN_GAMEPAD_MIC_FIFO"]; assert stat.S_ISFIFO(os.stat(p).st_mode); sys.exit('+str(status)+')'
        result=subprocess.run(['bash',str(root/'wup/run-with-microphone.sh'),sys.executable,'-c',host],env=env,capture_output=True,text=True,timeout=5)
        assert result.returncode==status,(result.stdout,result.stderr)
        commands=[json.loads(line) for line in logfile.read_text().splitlines()]
        assert commands[0][:2]==['load-module','module-pipe-source'],commands
        assert 'source_name=dualscreen_gamepad' in commands[0]
        assert commands[-1]==['unload-module','42'],commands
        assert not list(directory.glob('dualscreen-gamepad-mic.*')),'capture FIFO was left behind'
print('GamePad microphone helper: creation and cleanup on normal/error exits passed')
