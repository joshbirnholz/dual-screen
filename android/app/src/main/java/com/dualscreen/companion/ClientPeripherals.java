package com.dualscreen.companion;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.hardware.camera2.*;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.hardware.display.DisplayManager;
import android.media.*;
import android.nfc.NfcAdapter;
import android.nfc.Tag;
import android.nfc.tech.NfcA;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Range;
import android.util.Size;
import android.view.Surface;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Camera2/AudioRecord/raw NFC. Hardware work stays off the Activity thread. */
final class ClientPeripherals {
    static final int PERMISSIONS = 0x4453;
    private final Activity activity;
    private final CameraManager cameras;
    private HandlerThread cameraThread;
    private Handler handler;
    private final ExecutorService nfcWorker=Executors.newSingleThreadExecutor();
    private volatile int wanted, generation, nfcGeneration;
    private volatile boolean active=true, destroyed;
    private int asked;
    private final Map<String,Boolean> available=new HashMap<>();
    private CameraDevice camera;
    private String cameraId;
    private CameraCaptureSession session;
    private ImageReader images;
    private MediaCodec encoder;
    private byte[] parameters=new byte[0];
    private int width,height,encodedWidth,encodedHeight,rotation;
    private int cameraToken;
    private int cameraGeneration;
    private boolean opening;
    private volatile AudioRecord microphone;
    private volatile NfcA tag;
    private boolean nfcEnabled;
    private int enabledNfcGeneration;
    private CameraManager.AvailabilityCallback availabilityCallback;
    private DisplayManager.DisplayListener displayListener;
    private native void nativeCamera(int generation,byte[] bytes,boolean keyframe);
    private native void nativeMicrophone(int generation,short[] samples,int count,int rate);
    private native void nativeState(int generation,int capability,int state);
    private native void nativeReadTag(int generation,byte[] uid);
    private native void nativeWriteTag(int id,long epoch,byte[] uid,byte[] before,byte[] after);

    ClientPeripherals(Activity activity) {
        this.activity=activity;
        cameras=(CameraManager)activity.getSystemService(Context.CAMERA_SERVICE);
    }
    int capabilities() {
        PackageManager packages=activity.getPackageManager(); int result=0;
        if(packages.hasSystemFeature(PackageManager.FEATURE_CAMERA_FRONT) || packages.hasSystemFeature(PackageManager.FEATURE_CAMERA)) {
            for(MediaCodecInfo codec:new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos())
                if(codec.isEncoder() && Arrays.asList(codec.getSupportedTypes()).contains("video/avc")) { result|=1; if(packages.hasSystemFeature(PackageManager.FEATURE_CAMERA)) result|=16; break; }
        }
        if(packages.hasSystemFeature(PackageManager.FEATURE_MICROPHONE)) result|=2;
        NfcAdapter adapter=NfcAdapter.getDefaultAdapter(activity);
        if(adapter!=null) result|=12;
        return result;
    }
    void request(int flags,int serial,int nfcSerial) {
        activity.runOnUiThread(()->{
            if(destroyed) return;
            boolean changed=generation!=serial;
            wanted=flags; generation=serial; nfcGeneration=nfcSerial;
            if(changed) { if(handler!=null) handler.post(this::closeCamera); stopMicrophone(); }
            java.util.ArrayList<String> permissions=new java.util.ArrayList<>();
            if((flags&1)!=0 && !allowed(Manifest.permission.CAMERA) && (asked&1)==0) { asked|=1; permissions.add(Manifest.permission.CAMERA); }
            if((flags&2)!=0 && !allowed(Manifest.permission.RECORD_AUDIO) && (asked&2)==0) { asked|=2; permissions.add(Manifest.permission.RECORD_AUDIO); }
            if(!permissions.isEmpty()) activity.requestPermissions(permissions.toArray(new String[0]),PERMISSIONS);
            reconcile();
        });
    }
    private boolean allowed(String permission) { return Build.VERSION.SDK_INT<23 || activity.checkSelfPermission(permission)==PackageManager.PERMISSION_GRANTED; }
    void permissionResult() { reconcile(); }
    void active(boolean value) {
        active=value;
        if(!value) { if((wanted&1)!=0) nativeState(generation,1,3); if((wanted&2)!=0) nativeState(generation,2,3); }
        reconcile();
    }
    void close() {
        destroyed=true; active=false; wanted=0; reconcile();
        if(handler!=null) handler.post(()->{
            closeCamera();
            if(availabilityCallback!=null) cameras.unregisterAvailabilityCallback(availabilityCallback);
            DisplayManager displays=(DisplayManager)activity.getSystemService(Context.DISPLAY_SERVICE);
            if(displays!=null && displayListener!=null) displays.unregisterDisplayListener(displayListener);
            cameraThread.quitSafely();
        });
        nfcWorker.shutdown();
    }
    private void submitNfc(Runnable task) {
        if(destroyed) return;
        try { nfcWorker.execute(task); } catch(java.util.concurrent.RejectedExecutionException ignored) {}
    }
    private synchronized void ensureCameraThread() {
        if(handler!=null) return;
        cameraThread=new HandlerThread("Dualscreen camera"); cameraThread.start(); handler=new Handler(cameraThread.getLooper());
        availabilityCallback=new CameraManager.AvailabilityCallback() {
            @Override public void onCameraAvailable(String id) { available.put(id,true); reconcileCamera(); }
            @Override public void onCameraUnavailable(String id) { available.put(id,false); }
        };
        cameras.registerAvailabilityCallback(availabilityCallback,handler);
        DisplayManager displays=(DisplayManager)activity.getSystemService(Context.DISPLAY_SERVICE);
        displayListener=new DisplayManager.DisplayListener() {
            public void onDisplayAdded(int id) { reconcileCamera(); }
            public void onDisplayRemoved(int id) { reconcileCamera(); }
            public void onDisplayChanged(int id) { reconcileCamera(); }
        };
        if(displays!=null) displays.registerDisplayListener(displayListener,handler);
    }
    private void reconcile() {
        if((wanted&1)!=0 && active && !destroyed && allowed(Manifest.permission.CAMERA)) {
            ensureCameraThread(); handler.post(this::reconcileCamera);
        } else {
            if(handler!=null) handler.post(this::closeCamera);
            if((wanted&1)!=0 && active && !allowed(Manifest.permission.CAMERA)) nativeState(generation,1,2);
        }
        if((wanted&2)!=0 && active && !destroyed && allowed(Manifest.permission.RECORD_AUDIO)) startMicrophone();
        else {
            stopMicrophone();
            if((wanted&2)!=0 && active && !allowed(Manifest.permission.RECORD_AUDIO)) nativeState(generation,2,2);
        }
        reconcileNfc();
    }
    private int cameraRotation(CameraCharacteristics characteristics) {
        Integer sensor=characteristics.get(CameraCharacteristics.SENSOR_ORIENTATION);
        int display=activity.getWindowManager().getDefaultDisplay().getRotation();
        Integer facing=characteristics.get(CameraCharacteristics.LENS_FACING);
        boolean rear=facing!=null && facing==CameraCharacteristics.LENS_FACING_BACK;
        return ((sensor==null?0:sensor)+(rear?-display:display)*90+360)%360;
    }
    private void reconcileCamera() {
        if(destroyed || !active || (wanted&1)==0 || !allowed(Manifest.permission.CAMERA)) { closeCamera(); return; }
        try {
            if(camera!=null) {
                int current=cameraRotation(cameras.getCameraCharacteristics(cameraId));
                if(current!=rotation) { closeCamera(); } else return;
            }
            if(opening) return;
            String selected=null;
            for(String id:cameras.getCameraIdList()) {
                CameraCharacteristics c=cameras.getCameraCharacteristics(id);
                Integer facing=c.get(CameraCharacteristics.LENS_FACING);
                if(facing!=null && facing==((wanted&16)!=0?CameraCharacteristics.LENS_FACING_BACK:CameraCharacteristics.LENS_FACING_FRONT) && !Boolean.FALSE.equals(available.get(id))) { selected=id; break; }
            }
            if(selected==null) { nativeState(generation,1,0); return; }
            cameraId=selected; CameraCharacteristics c=cameras.getCameraCharacteristics(selected);
            cameraGeneration=generation;
            StreamConfigurationMap map=c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            Size best=null; long cost=Long.MAX_VALUE;
            if(map!=null) for(Size size:map.getOutputSizes(ImageFormat.YUV_420_888)) {
                if(size.getWidth()>1280 || size.getHeight()>720 || (size.getWidth()&1)!=0 || (size.getHeight()&1)!=0) continue;
                long difference=Math.abs((long)size.getWidth()*size.getHeight()-640*480);
                if(difference<cost) { best=size; cost=difference; }
            }
            if(best==null) { nativeState(generation,1,0); return; }
            width=best.getWidth(); height=best.getHeight(); rotation=cameraRotation(c);
            images=ImageReader.newInstance(width,height,ImageFormat.YUV_420_888,2);
            images.setOnImageAvailableListener(reader->{
                Image image=null;
                try { image=reader.acquireLatestImage(); if(image!=null && encoder!=null) encode(image); }
                catch(Exception error) { closeCamera(); nativeState(generation,1,4); }
                finally { if(image!=null) image.close(); }
            },handler);
            opening=true; final int token=++cameraToken;
            cameras.openCamera(selected,new CameraDevice.StateCallback() {
                @Override public void onOpened(CameraDevice device) {
                    if(token!=cameraToken || cameraGeneration!=generation || destroyed || !active || (wanted&1)==0) { device.close(); return; }
                    opening=false; camera=device; configureCamera(token);
                }
                @Override public void onDisconnected(CameraDevice device) { device.close(); if(token==cameraToken) { closeCamera(); handler.postDelayed(()->reconcileCamera(),300); } }
                @Override public void onError(CameraDevice device,int error) { onDisconnected(device); nativeState(generation,1,3); }
            },handler);
        } catch(Exception error) { closeCamera(); nativeState(generation,1,4); }
    }
    private void configureCamera(int token) {
        try {
            encodedWidth=640; encodedHeight=480; // Match the existing Cemu VGA camera contract.
            MediaFormat format=MediaFormat.createVideoFormat("video/avc",encodedWidth,encodedHeight);
            format.setInteger(MediaFormat.KEY_COLOR_FORMAT,MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible);
            format.setInteger(MediaFormat.KEY_BIT_RATE,1500000); format.setInteger(MediaFormat.KEY_FRAME_RATE,30);
            format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL,1);
            format.setInteger(MediaFormat.KEY_PROFILE,MediaCodecInfo.CodecProfileLevel.AVCProfileBaseline);
            if(Build.VERSION.SDK_INT>=29) format.setInteger(MediaFormat.KEY_MAX_B_FRAMES,0);
            encoder=MediaCodec.createEncoderByType("video/avc"); encoder.configure(format,null,null,MediaCodec.CONFIGURE_FLAG_ENCODE); encoder.start(); parameters=new byte[0];
            camera.createCaptureSession(java.util.Collections.singletonList(images.getSurface()),new CameraCaptureSession.StateCallback() {
                @Override public void onConfigured(CameraCaptureSession configured) {
                    if(token!=cameraToken || cameraGeneration!=generation || camera==null) { configured.close(); return; }
                    session=configured;
                    try {
                        CaptureRequest.Builder request=camera.createCaptureRequest(CameraDevice.TEMPLATE_RECORD);
                        request.addTarget(images.getSurface());
                        request.set(CaptureRequest.CONTROL_MODE,CaptureRequest.CONTROL_MODE_AUTO);
                        session.setRepeatingRequest(request.build(),null,handler); nativeState(generation,1,1);
                    } catch(Exception error) { closeCamera(); nativeState(generation,1,4); }
                }
                @Override public void onConfigureFailed(CameraCaptureSession failed) { failed.close(); closeCamera(); nativeState(generation,1,4); }
            },handler);
        } catch(Exception error) { closeCamera(); nativeState(generation,1,4); }
    }
    private void rotatePlane(Image.Plane source,int w,int h,Image.Plane destination) {
        ByteBuffer from=source.getBuffer().duplicate(),to=destination.getBuffer().duplicate();
        int origin=from.position(),target=to.position();
        int outW=w==width?640:320,outH=w==width?480:240;
        int rotatedW=rotation%180==0?w:h,rotatedH=rotation%180==0?h:w;
        double scale=Math.max((double)outW/rotatedW,(double)outH/rotatedH);
        for(int dy=0;dy<outH;++dy) for(int dx=0;dx<outW;++dx) {
            int rx=(int)((dx-outW/2.0)/scale+rotatedW/2.0),ry=(int)((dy-outH/2.0)/scale+rotatedH/2.0);
            rx=Math.max(0,Math.min(rotatedW-1,rx)); ry=Math.max(0,Math.min(rotatedH-1,ry));
            int x=rx,y=ry;
            if(rotation==90) { x=ry; y=h-1-rx; }
            else if(rotation==180) { x=w-1-rx; y=h-1-ry; }
            else if(rotation==270) { x=w-1-ry; y=rx; }
            to.put(target+dy*destination.getRowStride()+dx*destination.getPixelStride(),from.get(origin+y*source.getRowStride()+x*source.getPixelStride()));
        }
    }
    private void encode(Image image) {
        int input=encoder.dequeueInputBuffer(0);
        if(input>=0) {
            ByteBuffer inputBytes=encoder.getInputBuffer(input);
            int byteCount=inputBytes==null?encodedWidth*encodedHeight*3/2:inputBytes.capacity();
            Image target=encoder.getInputImage(input);
            if(target==null) { encoder.queueInputBuffer(input,0,0,image.getTimestamp()/1000,0); return; }
            Image.Plane[] a=image.getPlanes(),b=target.getPlanes();
            for(int i=0;i<3;++i) rotatePlane(a[i],i==0?width:width/2,i==0?height:height/2,b[i]);
            target.close(); encoder.queueInputBuffer(input,0,byteCount,image.getTimestamp()/1000,0);
        }
        MediaCodec.BufferInfo info=new MediaCodec.BufferInfo();
        for(int budget=0;budget<4;++budget) {
            int index=encoder.dequeueOutputBuffer(info,0);
            if(index==MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat format=encoder.getOutputFormat(); ByteBuffer sps=format.getByteBuffer("csd-0"),pps=format.getByteBuffer("csd-1");
                java.io.ByteArrayOutputStream bytes=new java.io.ByteArrayOutputStream();
                if(sps!=null) { byte[] data=new byte[sps.remaining()]; sps.get(data); bytes.write(data,0,data.length); }
                if(pps!=null) { byte[] data=new byte[pps.remaining()]; pps.get(data); bytes.write(data,0,data.length); }
                parameters=bytes.toByteArray(); continue;
            }
            if(index<0) break;
            try {
                ByteBuffer bytes=encoder.getOutputBuffer(index);
                if(bytes!=null && info.size>0 && info.size<=100000 && (info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)==0) {
                    boolean key=(info.flags&MediaCodec.BUFFER_FLAG_KEY_FRAME)!=0;
                    byte[] packet=new byte[info.size+(key?parameters.length:0)];
                    if(key) System.arraycopy(parameters,0,packet,0,parameters.length);
                    bytes.position(info.offset); bytes.limit(info.offset+info.size); bytes.get(packet,key?parameters.length:0,info.size);
                    if(packet.length<=100000) nativeCamera(cameraGeneration,packet,key);
                }
            } finally { encoder.releaseOutputBuffer(index,false); }
        }
    }
    void keyframe() { if(handler!=null) handler.post(()->{if(encoder!=null) { Bundle request=new Bundle(); request.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME,0); try { encoder.setParameters(request); } catch(Exception ignored) {} }}); }
    private void closeCamera() {
        ++cameraToken; opening=false;
        if(session!=null) { session.close(); session=null; }
        if(camera!=null) { camera.close(); camera=null; }
        if(images!=null) { images.close(); images=null; }
        if(encoder!=null) { try { encoder.stop(); } catch(Exception ignored) {} encoder.release(); encoder=null; }
        parameters=new byte[0];
    }
    private synchronized void startMicrophone() {
        if(microphone!=null) return;
        AudioRecord created=null;
        try {
            int minimum=AudioRecord.getMinBufferSize(32000,android.media.AudioFormat.CHANNEL_IN_MONO,android.media.AudioFormat.ENCODING_PCM_16BIT);
            if(minimum<=0) { nativeState(generation,2,0); return; }
            AudioRecord record=new AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION,32000,android.media.AudioFormat.CHANNEL_IN_MONO,android.media.AudioFormat.ENCODING_PCM_16BIT,Math.max(minimum,2560));
            created=record;
            if(record.getState()!=AudioRecord.STATE_INITIALIZED) { record.release(); created=null; nativeState(generation,2,4); return; }
            final int recordGeneration=generation;
            microphone=record; record.startRecording(); nativeState(recordGeneration,2,1);
            Thread thread=new Thread(()->{
                short[] samples=new short[640];
                try { while(microphone==record && active && (wanted&2)!=0) {
                    int count; try { count=record.read(samples,0,samples.length); } catch(Exception error) { break; }
                    if(count<=0) break; nativeMicrophone(recordGeneration,samples,count,32000);
                } } finally {
                    synchronized(ClientPeripherals.this) {
                        if(microphone==record) {
                            microphone=null;
                            try { record.stop(); } catch(Exception ignored) {}
                            record.release(); nativeState(recordGeneration,2,3);
                        }
                    }
                }
            },"Dualscreen microphone"); thread.setDaemon(true); thread.start();
        } catch(Exception error) { microphone=null; if(created!=null) { try { created.stop(); } catch(Exception ignored) {} created.release(); } nativeState(generation,2,4); }
    }
    private synchronized void stopMicrophone() {
        AudioRecord old=microphone; microphone=null;
        if(old!=null) { try { old.stop(); } catch(Exception ignored) {} old.release(); }
    }
    private void reconcileNfc() {
        NfcAdapter adapter=NfcAdapter.getDefaultAdapter(activity); if(adapter==null) return;
        boolean enable=active && !destroyed && (wanted&4)!=0;
        if(enable==nfcEnabled && (!enable || enabledNfcGeneration==nfcGeneration)) return;
        if(nfcEnabled) adapter.disableReaderMode(activity);
        nfcEnabled=enable; enabledNfcGeneration=nfcGeneration;
        if(!enable) {
            adapter.disableReaderMode(activity); NfcA previous=tag; tag=null;
            if(previous!=null) try { previous.close(); } catch(Exception ignored) {}
            return;
        }
        if(!adapter.isEnabled()) { nfcEnabled=false; nativeState(nfcGeneration,4,0); return; }
        final int scanGeneration=nfcGeneration;
        adapter.enableReaderMode(activity,(Tag found)->{
            if(destroyed || scanGeneration!=nfcGeneration) return;
            submitNfc(()->{
            if(!active || (wanted&4)==0 || scanGeneration!=nfcGeneration) return;
            NfcA reader=NfcA.get(found); if(reader==null) { nativeState(nfcGeneration,4,0); return; }
            try {
                NfcA previous=tag; if(previous!=null) previous.close(); reader.connect(); reader.setTimeout(750); tag=reader;
                nativeReadTag(scanGeneration,found.getId());
            } catch(Exception error) { tag=null; nativeState(nfcGeneration,4,4); }
        });},NfcAdapter.FLAG_READER_NFC_A|NfcAdapter.FLAG_READER_SKIP_NDEF_CHECK|NfcAdapter.FLAG_READER_NO_PLATFORM_SOUNDS,null);
        nativeState(nfcGeneration,4,1);
    }
    byte[] nfcExchange(byte[] command) {
        NfcA reader=tag; if(reader==null || !active || (wanted&4)==0) return null;
        try { return reader.transceive(command); } catch(Exception error) { return null; }
    }
    void write(int id,long epoch,byte[] before,byte[] after) {
        if(id==0) return;
        submitNfc(()->{
            NfcA reader=tag;
            if(reader!=null) nativeWriteTag(id,epoch,reader.getTag().getId(),before,after);
        });
    }
}
