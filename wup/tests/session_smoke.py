#!/usr/bin/env python3
"""Real HostSession + private encoder against loopback TCP/UDP GamePad stub."""
from pathlib import Path
import os, socket, struct, subprocess, time, math
root = Path(__file__).resolve().parents[2]
module = root / 'wup/build/host/libdualscreen_gamepad.dylib'
if os.name != 'nt' and not module.exists():
    module = root / 'wup/build/host/libdualscreen_gamepad.so'
with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as media:
    media.bind(('127.0.0.1',50000)); media.settimeout(.002)
    proc = subprocess.Popen([str(root/'build/tests/gamepad_host_driver')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,
        env={**os.environ,'DUALSCREEN_GAMEPAD_MODULE':str(module),'SDL_VIDEODRIVER':'dummy','SDL_AUDIODRIVER':'dummy','WUPSTREAM_DEBUG':'1'})
    receiver = subprocess.Popen([str(root/'wup/build/tests/control-driver')],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    control = None
    legacy_camera=bool(os.getenv('DSWP_TEST_LEGACY_CAMERA'))
    legacy_nfc=bool(os.getenv('DSWP_TEST_LEGACY_NFC'))
    kernel5=bool(os.getenv('DSWP_TEST_NFC_KERNEL5'))
    read_only_nfc=bool(os.getenv('DSWP_TEST_READ_ONLY_NFC'))
    try:
        begin=time.monotonic(); stream_begin=None; peer=None; feedback_at=0; sequence=0; frames=set(); keys=set(); healthy_keys=set(); audio=0
        menu_frames=0; sent_quit=False; sent_telemetry=False; audio_data=[]; mic_requested=False; mic_phase=0; mic_sequence=0; brightness=70; brightness_commands=0
        camera_requested=False; camera_started=False; camera_stopped=False; camera_next=0; camera_run=1; camera_frame=0; camera_dropped=False; camera_restarts=0
        nfc_requested=False; nfc_started=False; nfc_stopped=False; nfc_acks=0; nfc_next=0; nfc_write_packets=0; nfc_write_request=None
        tag=bytearray(532); tag[:8]=bytes([4,1,2,4^1^2^0x88,3,4,5,6]); tag[8]=3^4^5^6
        tag[10:16]=b'\x0f\xe0\xf1\x10\xff\xee'; tag[16]=0xa5; tag[0x208:0x214]=bytes([1,0,15,0xbd,0,0,0,4,0x5f,0,0,0])
        while time.monotonic()-begin<6:
            now=time.monotonic(); elapsed=now-stream_begin if stream_begin is not None else 0
            if peer and now-feedback_at>=.005:
                report=bytearray(128)
                struct.pack_into('<H',report,0,sequence&65535)
                for off in range(6,14,2): struct.pack_into('<H',report,off,0x800)
                # Calibrate at rest, press game A, open HOME, confirm in host menu.
                buttons=0x8000 if .65<elapsed<.9 or 1.6<elapsed<1.85 else 2 if 1.15<elapsed<1.4 else 8 if 1.45<elapsed<1.55 else 0
                struct.pack_into('>H',report,2,buttons)
                feedback=bytearray(struct.pack('<BBH4x',ord('I'),((not keys) or 2.2<elapsed<2.25)|(2<<1),int((now%.0166833)*997300))+report)
                feedback[5]=9 if legacy_camera else 10 if legacy_nfc else 11 if read_only_nfc else 12; feedback[4]=brightness
                feedback.extend(struct.pack("<I",int(now*1000000)&0xffffffff))
                media.sendto(feedback,peer); feedback_at=now; sequence+=1
                if mic_requested:
                    samples=[int(math.sin((mic_phase+i)*2*math.pi*330/48000)*9000) for i in range(240)]
                    media.sendto(b'M\x01\0\0'+struct.pack('<I',mic_sequence)+struct.pack('<240h',*samples),peer)
                    mic_phase+=240; mic_sequence+=1
            if peer and nfc_requested and now>=nfc_next:
                if kernel5: media.sendto(b'F\x01\x04\0'+struct.pack('<I',42),peer)
                elif nfc_acks<2: media.sendto(b'F\x01\x03\0'+struct.pack('<I',42)+tag,peer)
                nfc_next=now+.1
            if peer and camera_requested and now>=camera_next:
                # A missing dependent frame must request a new independent run.
                if camera_frame==3 and not camera_dropped:
                    camera_frame+=1; camera_dropped=True
                media.sendto(struct.pack('<BBBBI',ord('C'),camera_run,0,1,camera_frame)+b'\x5a'*17,peer)
                camera_frame+=1; camera_next=now+.02
            if peer and elapsed>.5 and not sent_telemetry:
                media.sendto(b'T\x01\0\0'+struct.pack('<12I',1,0,17,0,0,1,30,0x3d68a0,0x3fe310,0x3d6900,1440,0x1234),peer)
                sent_telemetry=True
            if peer and elapsed>2.8 and not sent_quit:
                media.sendto(b'Q',peer); sent_quit=True
            if proc.poll() is not None: break
            try: data,address=media.recvfrom(2048)
            except socket.timeout: continue
            if data[:1]==b'H':
                assert data[:3]==b'H\x01\x01' and data[3]<=7 and data[4:]==b'DSWP',data
                mic_requested=bool(data[3]&1)
                camera_requested=bool(data[3]&2)
                nfc_requested=bool(data[3]&4)
                if legacy_camera or legacy_nfc: assert not nfc_requested,'old receivers must not receive NFC commands'
                if nfc_requested: nfc_started=True
                elif nfc_started: nfc_stopped=True
                if legacy_camera: assert not camera_requested,'old receivers must not be asked for a camera'
                if camera_requested: camera_started=True
                elif camera_started: camera_stopped=True
                if stream_begin is None: stream_begin=now
                peer=address
            elif data[:1]==b'W':
                assert not (kernel5 or legacy_camera or legacy_nfc or read_only_nfc) and len(data)==1072,data[:8]
                assert data[:4]==b'W\x01\0\0' and struct.unpack('<I',data[4:8])[0]==777
                assert data[8:540]==tag
                expected=bytearray(tag); expected[160]^=0x5a
                assert data[540:]==expected
                if nfc_write_request is not None: assert nfc_write_request==data
                nfc_write_request=data; nfc_write_packets+=1
                # Lose the first request; duplicate requests produce one verified result.
                if nfc_write_packets>=2:
                    state=2 if nfc_write_packets==2 else 3
                    media.sendto(bytes([ord('Z'),1,state,0])+struct.pack('<II',777,107),peer)
            elif data[:1]==b'X':
                assert data==b'X\x01\0\0'+struct.pack('<I',777)
            elif data[:1]==b'J':
                assert data==b'J\x01\0\0'+struct.pack('<I',42) and not kernel5,data
                nfc_acks+=1 # Lose the first ACK: retransmission must not deliver the tag twice.
            elif data[:1]==b'K':
                assert data==b'K\0\0\0' and camera_requested,data
                camera_run+=1; camera_frame=0; camera_restarts+=1
            elif data[:1]==b'L':
                assert len(data)==4 and data[1]==1 and data[2]==35 and data[3]==0,data
                # Lose the first command to exercise retry before acknowledging.
                brightness_commands+=1
                if brightness_commands>=2: brightness=data[2]
            elif data[:1]==b'V':
                _,key,_,serial,offset,total=struct.unpack('<BBHIII',data[:16]); frames.add(serial)
                assert 0<total<=150*1024 and offset<total
                if key:
                    keys.add(serial)
                    if elapsed<2.15: healthy_keys.add(serial)
                if 1.3<elapsed<1.6: menu_frames+=1
            elif data[:1]==b'A':
                assert (len(data)-8)%16==0
                audio+=1; audio_data.extend(struct.unpack('<'+'h'*((len(data)-8)//2),data[8:]))
        out,err=proc.communicate(timeout=5)
        receiver_out,receiver_err=receiver.communicate(timeout=5)
        assert receiver.returncode==0,(receiver_out.decode(),receiver_err.decode(),out.decode(),err.decode())
        print(receiver_out.decode().strip())
        assert proc.returncode==0,(out.decode(),err.decode())
        assert len(frames)>60 and audio>100 and menu_frames>5,(len(frames),audio,menu_frames)
        assert brightness==35 and brightness_commands>=2,'brightness command was not retried and acknowledged'
        assert b'GamePad decoder: state' in err and b'uic-report=1234' in err,'decoder telemetry was not captured'
        assert len(healthy_keys)==1,'healthy stream was restarted without a receiver request'
        assert len(keys)>=2,'an explicitly requested recovery keyframe was missing'
        assert max(audio_data)>1000,'game audio was silent'
        if not legacy_camera: assert camera_started and camera_stopped and camera_restarts>0,(camera_started,camera_stopped,camera_restarts)
        if not legacy_camera and not legacy_nfc:
            assert nfc_started and nfc_stopped and (kernel5 or nfc_acks>=2),(nfc_started,nfc_stopped,nfc_acks)
        if not (kernel5 or legacy_camera or legacy_nfc or read_only_nfc): assert nfc_write_packets>=3
        print(out.decode().strip())
        print(f'normal session: {len(frames)} video frames, {audio} audio packets, continuous video while host menu open')
    finally:
        if control: control.close()
        if proc.poll() is None: proc.kill(); proc.communicate()
        if receiver.poll() is None: receiver.kill(); receiver.communicate()
