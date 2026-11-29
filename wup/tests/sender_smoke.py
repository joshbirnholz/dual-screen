#!/usr/bin/env python3
"""Exercise the real patched encoder/sender against a loopback GamePad stub.
This verifies packet flow and recovery, not decoding on GamePad hardware.
"""
import os
from pathlib import Path
import socket
import struct
import subprocess
import time

root = Path(__file__).resolve().parents[1]
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    sock.bind(("127.0.0.1", 50000))
    sock.settimeout(0.003)
    proc = subprocess.Popen([str(root / "build/host/dualscreen-gamepad-probe"), "127.0.0.1"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            env={**os.environ, "WUPSTREAM_DEBUG": "1", "DSWP_PROBE_STALL_MS": "250",
                                 **({"WUPSTREAM_DUMP": os.environ["DSWP_BITSTREAM_DUMP"]}
                                    if os.environ.get("DSWP_BITSTREAM_DUMP") else {})})
    try:
        begin = time.monotonic()
        peer = None
        sent_at = 0
        sequence = 0
        pieces = {}
        frames = set()
        keys = set()
        max_bytes = audio = 0
        audio_times = []
        audio_samples = []
        last_audio_sequence = None
        diagnostic_sent = False
        repaired = False
        requested = None
        second_key = False
        while time.monotonic() - begin < 3.5:
            now = time.monotonic()
            if peer and now - sent_at >= 0.005:
                report = bytearray(128)
                struct.pack_into("<H", report, 0, sequence & 65535)
                for off in range(6, 14, 2):
                    struct.pack_into("<H", report, off, 0x800)
                for off in range(36,76,4):
                    struct.pack_into("<HH", report, off, 0x8000|2000, 0x8000|2000)
                flags = (1 if not keys or (now-begin > 1.5 and not second_key) else 0) | (2 << 1)
                since = int((now % 0.0166833) * 997300)
                feedback=bytearray(struct.pack("<BBH4x",ord("I"),flags,since)+report)
                feedback[5]=6
                feedback[6]=int(1.0<now-begin<1.4)
                feedback[7]=int(now-begin>1.2)
                sock.sendto(feedback,peer)
                if not diagnostic_sent:
                    sock.sendto(b"D\x02\0\0"+struct.pack("<13I",123,0,0,0,0,2,1,0,0,7,1920,17,0),peer)
                    sock.sendto(b"D\x03\0\0"+struct.pack("<13I5i",124,0,0,0,0,2,1,0,0,7,1920,17,0,2,0,0,0,0),peer)
                    sock.sendto(b"D\x04\0\0"+struct.pack("<13I5i2I",125,0,0,0,0,2,1,0,0,7,1920,17,0,-1,-1,-23,0,-23,1000,12),peer)
                    sock.sendto(b"D\x05\0\0"+struct.pack("<14I",126,0,0,0,0,2,1,0,0,7,1920,17,0,5),peer)
                    sock.sendto(b"D\x06\0\0"+struct.pack("<14I",127,0,0,0,0,2,1,0,0,7,1920,17,1,5),peer)
                    diagnostic_sent = True
                sequence += 1
                sent_at = now
            try:
                data, address = sock.recvfrom(2048)
            except socket.timeout:
                continue
            if data[:1] == b"H":
                assert data == b"H\x01\0\0DSWP"
                peer = address
            elif data[:1] == b"V":
                assert len(data) <= 1416
                _, key, zero, serial, off, total = struct.unpack("<BBHIII", data[:16])
                assert not zero and 0 < total <= 150*1024 and off % 1400 == 0
                assert len(data)-16 == min(1400, total-off)
                max_bytes = max(max_bytes, total)
                if key:
                    keys.add(serial)
                    if now-begin > 1.5 and len(keys) >= 2:
                        second_key = True
                signature = (serial, off)
                if signature in pieces and signature == requested:
                    repaired = True
                pieces[signature] = data[16:]
                frames.add(serial)
                if requested is None:
                    requested = signature
                    sock.sendto(struct.pack("<BBHIHH", ord("N"), 1, 0, serial, off//1400, 0), peer)
            elif data[:1] == b"A":
                assert (len(data)-8) % 16 == 0
                seq = struct.unpack_from("<I",data,4)[0]
                if last_audio_sequence is not None:
                    assert seq == (last_audio_sequence+1)&0xffffffff
                last_audio_sequence = seq
                samples = struct.unpack("<"+"h"*((len(data)-8)//2),data[8:])
                audio_samples.extend(samples[::2])
                audio_times.append(time.monotonic())
                audio += 1
        assert len(frames)>60, len(frames)
        assert audio>10, audio
        # A 250 ms stall of picture production must leave the audio sample
        # clock running. This failed when samples were generated per picture.
        assert max(b-a for a,b in zip(audio_times,audio_times[1:])) < 0.12
        tail = audio_samples[-24000:]
        assert max(tail)>1000, "touch did not enable the tone"
        crossings = sum(a<=0<b for a,b in zip(tail,tail[1:]))
        frequency = crossings*48000/len(tail)
        assert abs(frequency-440)<3, frequency
        assert repaired, "sender did not answer a missing-piece request"
        assert second_key, "sender did not answer a fresh keyframe request"
        # Stop answering input: peer timeout must unblock the sketch and close it.
        stdout, stderr = proc.communicate(timeout=5)
        assert proc.returncode == 0, (stdout, stderr)
        assert b"GamePad live: frames=123" in stderr and b"audio-empty=7" in stderr, stderr
        assert b"Mac delivery:" in stderr and b"GamePad radio: PM=2->0" in stderr, stderr
        assert b"restart-submit=1000us restart-wait-max=12ms" in stderr, stderr
        assert b"receiver-mode=immediate kernel-api=5" in stderr, stderr
        assert b"receiver-mode=streamed-menu kernel-api=5" in stderr, stderr
        assert b"GamePad menu: opened (video continues)" in stderr, stderr
        assert b"GamePad menu: continued (video continues)" in stderr, stderr
        print(f"GamePad sender: {len(frames)} frames, {audio} audio packets, largest frame {max_bytes} bytes; repair, keyframe, continuous 440 Hz audio during a 250 ms video-source stall, and disconnect passed")
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.communicate(timeout=5)

# An explicit local-menu disconnect must also unblock the sender promptly.
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    sock.bind(("127.0.0.1", 50000))
    sock.settimeout(0.003)
    proc = subprocess.Popen([str(root / "build/host/dualscreen-gamepad-probe"), "127.0.0.1"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        begin = time.monotonic()
        peer = None
        last_input = 0
        disconnected = False
        while time.monotonic()-begin < 3:
            now = time.monotonic()
            if peer and now-last_input >= 0.005:
                report = bytearray(128)
                for off in range(6, 14, 2):
                    struct.pack_into("<H", report, off, 0x800)
                since = int((now % 0.0166833)*997300)
                sock.sendto(struct.pack("<BBH4x", ord("I"), 5, since)+report, peer)
                last_input = now
            try:
                data, address = sock.recvfrom(2048)
            except socket.timeout:
                continue
            if data[:1] == b"H":
                peer = address
            if data[:1] == b"V":
                sock.sendto(b"Q", peer)
                disconnected = True
                break
        assert disconnected, "no picture before explicit-disconnect test"
        stdout, stderr = proc.communicate(timeout=2)
        assert proc.returncode == 0, (stdout, stderr)
        print("GamePad sender: explicit menu disconnect passed")
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.communicate(timeout=5)
