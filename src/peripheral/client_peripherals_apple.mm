#include "peripheral/client_peripherals.hpp"
#include "peripheral/front_camera.hpp"
#include "util/log.hpp"
#include <atomic>
#include <algorithm>
#include <cmath>
#if defined(__APPLE__)
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <CoreImage/CoreImage.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#endif

namespace ds::peripheral::platform {
uint32_t apple_nfc_capabilities();
void apple_nfc_request(uint8_t,uint32_t);
void apple_nfc_write(const net::PeripheralWriteMessage&);
}
using ds::peripheral::client;
using namespace ds::net;
namespace {
#if TARGET_OS_IOS
// Which display the app is on, for the iPhone Duo's front camera -- see
// select_constituent(). Read on the main thread, used on the capture queue.
std::atomic<int> displayKind{static_cast<int>(ds::peripheral::DisplayKind::Unknown)};
void readDisplayKind() {
    auto kind=ds::peripheral::DisplayKind::Unknown;
    for(UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if(![scene isKindOfClass:UIWindowScene.class] || scene.activationState!=UISceneActivationStateForegroundActive) continue;
        const CGRect bounds=((UIWindowScene*)scene).screen.bounds;
        kind=ds::peripheral::classify_display(bounds.size.width,bounds.size.height); break;
    }
    displayKind=static_cast<int>(kind);
}
// The physical camera to open in place of a virtual front camera made of
// several, or the device itself.
AVCaptureDevice* physicalCamera(AVCaptureDevice* device) {
    if(!device || !device.isVirtualDevice) return device;
    NSArray<AVCaptureDevice*>* parts=device.constituentDevices;
    std::vector<ds::peripheral::ConstituentCamera> candidates;
    for(AVCaptureDevice* part in parts) candidates.push_back({part.deviceType.UTF8String?part.deviceType.UTF8String:"",part.localizedName.UTF8String?part.localizedName.UTF8String:"",part.connected && !part.suspended});
    const auto chosen=ds::peripheral::select_constituent(candidates,static_cast<ds::peripheral::DisplayKind>(displayKind.load()));
    return chosen<parts.count?parts[chosen]:device;
}
#endif
#if TARGET_OS_OSX
// Every camera a Mac has: its own, and those plugged in.
NSArray<AVCaptureDevice*>* macCameras() {
    NSArray<AVCaptureDeviceType>* types=nil;
    if(@available(macOS 14.0,*)) types=@[AVCaptureDeviceTypeBuiltInWideAngleCamera,AVCaptureDeviceTypeExternal,AVCaptureDeviceTypeContinuityCamera];
    else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        types=@[AVCaptureDeviceTypeBuiltInWideAngleCamera,AVCaptureDeviceTypeExternalUnknown];
#pragma clang diagnostic pop
    }
    return [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionUnspecified].devices;
}
#endif
AVCaptureDevice* frontCamera() {
    AVCaptureDevice* preferred=nil;
    if(@available(iOS 17.0,macOS 13.0,tvOS 17.0,*)) preferred=AVCaptureDevice.systemPreferredCamera;
#if TARGET_OS_IOS
    // Reevaluate the OS's default front device rather than retaining an inner
    // display's physical camera across a fold. Never fall back to the rear.
    AVCaptureDevice* device=[AVCaptureDevice defaultDeviceWithDeviceType:AVCaptureDeviceTypeBuiltInWideAngleCamera mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionFront];
    auto discovery=[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[AVCaptureDeviceTypeBuiltInWideAngleCamera,AVCaptureDeviceTypeBuiltInTrueDepthCamera] mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionFront];
    NSMutableArray<AVCaptureDevice*>* devices=[discovery.devices mutableCopy];
    if(preferred && ![devices containsObject:preferred]) [devices addObject:preferred];
    if(device && ![devices containsObject:device]) [devices addObject:device];
    std::vector<ds::peripheral::FrontCameraCandidate> candidates;
    for(AVCaptureDevice* camera in devices) candidates.push_back({camera.uniqueID.UTF8String,camera.position==AVCaptureDevicePositionFront,camera.connected,camera.suspended});
    const auto selected=ds::peripheral::select_front_camera(candidates,preferred?preferred.uniqueID.UTF8String:"",device?device.uniqueID.UTF8String:"");
    return selected<devices.count?physicalCamera(devices[selected]):nil;
#else
#if TARGET_OS_OSX
    // A Mac's: the one chosen in Settings, by its name, and only that one
    // while it is chosen -- none, while it is unplugged.
    const std::string wanted=ds::peripheral::client().camera_choice();
    if(!wanted.empty() && wanted!=ds::peripheral::kCameraOff) {
        for(AVCaptureDevice* camera in macCameras()) {
            if(!camera.suspended && wanted==camera.localizedName.UTF8String) return camera;
        }
        return nil;
    }
#endif
    if(preferred && !preferred.suspended) return preferred;
    AVCaptureDevice* device=[AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
    return device.suspended?nil:device;
#endif
}
AVCaptureDevice* rearCamera() {
#if TARGET_OS_IOS
    AVCaptureDevice* device=[AVCaptureDevice defaultDeviceWithDeviceType:AVCaptureDeviceTypeBuiltInWideAngleCamera mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionBack];
    return device.connected && !device.suspended?device:nil;
#else
    return nil;
#endif
}
struct EncodeTicket { uint32_t generation; };
void encoded(void*,void* ticket,OSStatus status,VTEncodeInfoFlags flags,CMSampleBufferRef sample) {
    std::unique_ptr<EncodeTicket> frame(static_cast<EncodeTicket*>(ticket));
    if(status || (flags&kVTEncodeInfo_FrameDropped) || !sample || !CMSampleBufferDataIsReady(sample)) return;
    auto attachments=CMSampleBufferGetSampleAttachmentsArray(sample,false);
    bool key=true;
    if(attachments && CFArrayGetCount(attachments)) {
        auto entry=static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments,0));
        key=!CFDictionaryContainsKey(entry,kCMSampleAttachmentKey_NotSync);
    }
    std::vector<uint8_t> bytes;
    auto description=CMSampleBufferGetFormatDescription(sample);
    int header=0; size_t count=0,size=0; const uint8_t* parameter=nullptr;
    if(CMVideoFormatDescriptionGetH264ParameterSetAtIndex(description,0,&parameter,&size,&count,&header)!=noErr || header<1 || header>4) return;
    const auto append=[&](const uint8_t* p,size_t n) {
        if(!p || n>kCameraFrameBytes || bytes.size()+4+n>kCameraFrameBytes) return false;
        bytes.insert(bytes.end(),{0,0,0,1}); bytes.insert(bytes.end(),p,p+n); return true;
    };
    if(key) for(size_t i=0;i<count;++i) {
        if(CMVideoFormatDescriptionGetH264ParameterSetAtIndex(description,i,&parameter,&size,nullptr,nullptr)!=noErr || !append(parameter,size)) return;
    }
    auto block=CMSampleBufferGetDataBuffer(sample); if(!block) return;
    const size_t length=CMBlockBufferGetDataLength(block); if(length>kCameraFrameBytes) return;
    std::vector<uint8_t> avcc(length); if(CMBlockBufferCopyDataBytes(block,0,length,avcc.data())!=noErr) return;
    size_t at=0;
    while(at<length) {
        if(length-at<static_cast<size_t>(header)) return;
        size_t n=0; for(int i=0;i<header;++i) n=(n<<8)|avcc[at++];
        if(!n || n>length-at || !append(avcc.data()+at,n)) return; at+=n;
    }
    client().camera(frame->generation,bytes.data(),bytes.size(),key);
}
}

@interface DSPeripheralCapture : NSObject<AVCaptureVideoDataOutputSampleBufferDelegate,AVCaptureAudioDataOutputSampleBufferDelegate> {
    VTCompressionSessionRef _encoder;
    int _encoderWidth,_encoderHeight;
    std::atomic<bool> _forceKeyframe;
}
@property(strong) dispatch_queue_t queue;
@property(strong) dispatch_source_t timer;
@property(strong) AVCaptureSession* session;
@property(strong) AVCaptureVideoDataOutput* video;
@property(strong) AVCaptureAudioDataOutput* audio;
@property(strong) AVAudioConverter* audioConverter;
@property(strong) AVAudioFormat* inputAudioFormat;
@property(strong) CIContext* imageContext;
@property(strong) AVCaptureDevice* device;
@property(strong) AVCaptureDeviceRotationCoordinator* rotation API_AVAILABLE(ios(17.0),macos(14.0),tvos(17.0));
@property uint8_t wanted;
@property uint32_t generation;
@property uint8_t permissionPending;
@property BOOL background;
@property BOOL interrupted;
@property uint8_t configured;
@property CFAbsoluteTime lastPicture;
@property(strong) NSMutableDictionary<NSNumber*,NSNumber*>* states;
#if TARGET_OS_IPHONE
@property(strong) NSString* previousAudioCategory;
@property(strong) NSString* previousAudioMode;
@property AVAudioSessionCategoryOptions previousAudioOptions;
#endif
+ (instancetype)shared;
- (void)refresh;
- (void)configure:(uint8_t)flags generation:(uint32_t)generation;
- (void)forceKeyframe;
@end
@implementation DSPeripheralCapture
+ (instancetype)shared { static DSPeripheralCapture* capture; static dispatch_once_t once; dispatch_once(&once,^{capture=[DSPeripheralCapture new];}); return capture; }
- (instancetype)init {
    if((self=[super init])) {
        _queue=dispatch_queue_create("dualscreen.capture",DISPATCH_QUEUE_SERIAL); _states=[NSMutableDictionary new];
        NSNotificationCenter* notifications=NSNotificationCenter.defaultCenter;
        for(NSString* name in @[AVCaptureDeviceWasConnectedNotification,AVCaptureDeviceWasDisconnectedNotification,AVCaptureSessionInterruptionEndedNotification,AVCaptureSessionWasInterruptedNotification,AVCaptureSessionRuntimeErrorNotification]) {
            [notifications addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification* note){
                dispatch_async(self.queue,^{
                    if([note.name isEqualToString:AVCaptureSessionRuntimeErrorNotification]) self.configured=0;
                    if(note.object==self.session && [note.name isEqualToString:AVCaptureSessionWasInterruptedNotification]) self.interrupted=YES;
                    if(note.object==self.session && [note.name isEqualToString:AVCaptureSessionInterruptionEndedNotification]) self.interrupted=NO;
                    [self refresh];
                });
            }];
        }
        if(@available(iOS 17.0,macOS 13.0,tvOS 17.0,*)) [AVCaptureDevice.class addObserver:self forKeyPath:@"systemPreferredCamera" options:0 context:nullptr];
#if TARGET_OS_IPHONE
        [notifications addObserverForName:UIApplicationDidEnterBackgroundNotification object:nil queue:nil usingBlock:^(NSNotification*){dispatch_async(self.queue,^{self.background=YES; [self refresh];});}];
        [notifications addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){
#if TARGET_OS_IOS
            dispatch_async(dispatch_get_main_queue(),^{readDisplayKind(); dispatch_async(self.queue,^{self.background=NO; [self refresh];});});
#else
            dispatch_async(self.queue,^{self.background=NO; [self refresh];});
#endif
        }];
#if TARGET_OS_IOS
        [notifications addObserverForName:UIDeviceOrientationDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification*){dispatch_async(self.queue,^{[self refresh];});}];
        dispatch_async(dispatch_get_main_queue(),^{[UIDevice.currentDevice beginGeneratingDeviceOrientationNotifications];});
#endif
#endif
        _timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,_queue);
        dispatch_source_set_timer(_timer,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),NSEC_PER_SEC,NSEC_PER_SEC/10);
        // Some display/camera topology changes leave discovery's device list
        // unchanged. Re-resolve its default; unchanged inputs keep their session.
        dispatch_source_set_event_handler(_timer,^{
            if(!self.wanted) return;
#if TARGET_OS_IOS
            // A fold moves the app to the other display; which one it is now
            // can only be read on the main thread.
            dispatch_async(dispatch_get_main_queue(),^{readDisplayKind(); dispatch_async(self.queue,^{[self refresh];});});
#else
            [self refresh];
#endif
        }); dispatch_resume(_timer);
    }
    return self;
}
- (void)observeValueForKeyPath:(NSString*)path ofObject:(id)object change:(NSDictionary*)change context:(void*)context {
    (void)path;(void)object;(void)change;(void)context;
    dispatch_async(self.queue,^{[self refresh];});
}
- (void)report:(uint8_t)capability state:(PeripheralState)state {
    NSNumber* value=@(static_cast<uint8_t>(state));
    if(![self.states[@(capability)] isEqual:value]) { self.states[@(capability)]=value; client().state(self.generation,capability,state); }
}
- (void)configure:(uint8_t)flags generation:(uint32_t)generation {
    dispatch_async(self.queue,^{
        if(self.generation!=generation) { [self.states removeAllObjects]; self->_forceKeyframe=true; }
        self.wanted=flags; self.generation=generation; [self refresh];
    });
}
- (void)forceKeyframe { _forceKeyframe=true; }
- (BOOL)authorized:(NSString*)media capability:(uint8_t)capability {
    auto status=[AVCaptureDevice authorizationStatusForMediaType:media];
    if(status==AVAuthorizationStatusAuthorized) return YES;
    if(status==AVAuthorizationStatusNotDetermined && !(self.permissionPending&capability)) {
        self.permissionPending|=capability;
        [AVCaptureDevice requestAccessForMediaType:media completionHandler:^(BOOL allowed){
            (void)allowed; dispatch_async(self.queue,^{self.permissionPending&=~capability; [self refresh];});
        }];
    } else if(status==AVAuthorizationStatusDenied || status==AVAuthorizationStatusRestricted) [self report:capability state:PeripheralState::Denied];
    return NO;
}
- (void)closeEncoder {
    if(_encoder) { VTCompressionSessionCompleteFrames(_encoder,kCMTimeInvalid); VTCompressionSessionInvalidate(_encoder); CFRelease(_encoder); _encoder=nullptr; }
    _encoderWidth=_encoderHeight=0;
}
- (void)refresh {
    uint8_t flags=self.background?0:self.wanted;
    if((flags&PeripheralCamera) && ![self authorized:AVMediaTypeVideo capability:PeripheralCamera]) flags&=~PeripheralCamera;
    if((flags&PeripheralMicrophone) && ![self authorized:AVMediaTypeAudio capability:PeripheralMicrophone]) flags&=~PeripheralMicrophone;
    AVCaptureDevice* camera=(flags&PeripheralCamera)?((flags&PeripheralRearCamera)?rearCamera():frontCamera()):nil;
    if((flags&PeripheralCamera) && !camera) { [self report:PeripheralCamera state:PeripheralState::Unavailable]; flags&=~PeripheralCamera; }
    if(!(flags&PeripheralCamera)) flags&=~PeripheralRearCamera;
    if(self.background) {
        if(self.wanted&PeripheralCamera) [self report:PeripheralCamera state:PeripheralState::Interrupted];
        if(self.wanted&PeripheralMicrophone) [self report:PeripheralMicrophone state:PeripheralState::Interrupted];
    }
    if(self.interrupted && self.session) {
        if(flags&PeripheralCamera) [self report:PeripheralCamera state:PeripheralState::Interrupted];
        if(flags&PeripheralMicrophone) [self report:PeripheralMicrophone state:PeripheralState::Interrupted];
    }
    const BOOL sameCamera=(!camera && !self.device) || [camera.uniqueID isEqual:self.device.uniqueID];
    // A camera that is running but has sent no picture for a while is
    // started over, as leaving the app and coming back would.
    if(flags==self.configured && sameCamera && self.session && (flags&PeripheralCamera) && self.session.running && !self.interrupted
       && CFAbsoluteTimeGetCurrent()-self.lastPicture>3) {
        ds::log_warn("camera: no pictures for 3 seconds, starting it again");
        [self.session stopRunning]; self.session=nil; self.configured=0;
    }
    if(flags==self.configured && sameCamera && self.session) {
        if(!self.session.running && !self.interrupted && flags) [self.session startRunning];
        if(self.session.running && !self.interrupted) {
            if(flags&PeripheralCamera) [self report:PeripheralCamera state:PeripheralState::Active];
            if(flags&PeripheralMicrophone) [self report:PeripheralMicrophone state:PeripheralState::Active];
        }
        [self updateRotation]; return;
    }
    // Build a new graph first. Failed switching leaves the previous input
    // intact until a valid replacement is available.
    AVCaptureSession* candidate=flags?[AVCaptureSession new]:nil;
#if TARGET_OS_IPHONE
    candidate.automaticallyConfiguresApplicationAudioSession=NO;
#endif
    AVCaptureVideoDataOutput* video=nil; AVCaptureAudioDataOutput* audio=nil;
    NSError* error=nil; BOOL valid=YES;
    [candidate beginConfiguration];
    if([candidate canSetSessionPreset:AVCaptureSessionPreset640x480]) candidate.sessionPreset=AVCaptureSessionPreset640x480;
    if(flags&PeripheralCamera) {
        AVCaptureDeviceInput* input=[AVCaptureDeviceInput deviceInputWithDevice:camera error:&error];
        video=[AVCaptureVideoDataOutput new]; video.alwaysDiscardsLateVideoFrames=YES;
        video.videoSettings=@{(id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)};
        if(input && [candidate canAddInput:input] && [candidate canAddOutput:video]) {
            [candidate addInput:input]; [candidate addOutput:video]; [video setSampleBufferDelegate:self queue:self.queue];
        } else valid=NO;
    }
    if(flags&PeripheralMicrophone) {
        AVCaptureDeviceInput* input=[AVCaptureDeviceInput deviceInputWithDevice:[AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio] error:&error];
        audio=[AVCaptureAudioDataOutput new];
#if TARGET_OS_OSX
        audio.audioSettings=@{AVFormatIDKey:@(kAudioFormatLinearPCM),AVSampleRateKey:@32000,AVNumberOfChannelsKey:@1,AVLinearPCMBitDepthKey:@16,AVLinearPCMIsFloatKey:@NO,AVLinearPCMIsBigEndianKey:@NO,AVLinearPCMIsNonInterleaved:@NO};
#endif
        if(input && [candidate canAddInput:input] && [candidate canAddOutput:audio]) {
            [candidate addInput:input]; [candidate addOutput:audio]; [audio setSampleBufferDelegate:self queue:self.queue];
        } else valid=NO;
    }
    [candidate commitConfiguration];
    if(!valid) {
        if(flags&PeripheralCamera) [self report:PeripheralCamera state:PeripheralState::Failed];
        if(flags&PeripheralMicrophone) [self report:PeripheralMicrophone state:PeripheralState::Failed];
        return;
    }
    [self.session stopRunning]; [self closeEncoder];
    if(camera && ![camera.uniqueID isEqual:self.device.uniqueID]) ds::log_info(std::string("camera: using ")+(camera.localizedName.UTF8String?camera.localizedName.UTF8String:"a camera")+" ("+(camera.deviceType.UTF8String?camera.deviceType.UTF8String:"")+")");
    self.lastPicture=CFAbsoluteTimeGetCurrent();
    self.session=candidate; self.video=video; self.audio=audio; self.device=camera; self.configured=flags; self.interrupted=NO;
    self.audioConverter=nil; self.inputAudioFormat=nil;
#if TARGET_OS_IPHONE
    AVAudioSession* sound=AVAudioSession.sharedInstance;
    if((flags&PeripheralMicrophone) && !self.previousAudioCategory) {
        self.previousAudioCategory=sound.category; self.previousAudioMode=sound.mode; self.previousAudioOptions=sound.categoryOptions;
        AVAudioSessionCategoryOptions options=0;
#if TARGET_OS_IOS
        options|=AVAudioSessionCategoryOptionDefaultToSpeaker;
#endif
        // AllowBluetooth, renamed AllowBluetoothHFP in newer SDKs; the value is the same in both.
        options|=static_cast<AVAudioSessionCategoryOptions>(0x4);
        [sound setCategory:AVAudioSessionCategoryPlayAndRecord mode:AVAudioSessionModeDefault options:options error:nil];
        [sound setActive:YES error:nil];
    } else if(!(flags&PeripheralMicrophone) && self.previousAudioCategory) {
        [sound setCategory:self.previousAudioCategory mode:self.previousAudioMode options:self.previousAudioOptions error:nil]; self.previousAudioCategory=nil;
    }
#endif
    if(@available(iOS 17.0,macOS 14.0,tvOS 17.0,*)) self.rotation=camera?[[AVCaptureDeviceRotationCoordinator alloc] initWithDevice:camera previewLayer:nil]:nil;
    [self updateRotation]; if(flags) [candidate startRunning];
    if(flags&PeripheralCamera) [self report:PeripheralCamera state:PeripheralState::Active];
    if(flags&PeripheralMicrophone) [self report:PeripheralMicrophone state:PeripheralState::Active];
}
- (void)updateRotation {
    auto connection=[self.video connectionWithMediaType:AVMediaTypeVideo];
    if(!connection) return;
    if(connection.isVideoMirroringSupported) { connection.automaticallyAdjustsVideoMirroring=NO; connection.videoMirrored=NO; }
    if(@available(iOS 17.0,macOS 14.0,tvOS 17.0,*)) {
        const CGFloat angle=self.rotation.videoRotationAngleForHorizonLevelCapture;
        if([connection isVideoRotationAngleSupported:angle]) connection.videoRotationAngle=angle;
    }
}
- (void)captureOutput:(AVCaptureOutput*)output didOutputSampleBuffer:(CMSampleBufferRef)sample fromConnection:(AVCaptureConnection*)connection {
    (void)connection;
    if(self.background) return;
    if(output==self.audio && (self.wanted&PeripheralMicrophone)) {
        AVAudioFormat* format=[[AVAudioFormat alloc] initWithCMAudioFormatDescription:CMSampleBufferGetFormatDescription(sample)];
        const auto count=CMSampleBufferGetNumSamples(sample);
        if(!format || count<=0 || count>19200 || format.sampleRate<8000 || format.sampleRate>192000) return;
        AVAudioFormat* destination=[[AVAudioFormat alloc] initWithCommonFormat:AVAudioPCMFormatInt16 sampleRate:32000 channels:1 interleaved:YES];
        if(!self.audioConverter || ![format isEqual:self.inputAudioFormat]) {
            self.inputAudioFormat=format; self.audioConverter=[[AVAudioConverter alloc] initFromFormat:format toFormat:destination];
        }
        AVAudioPCMBuffer* input=[[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:static_cast<AVAudioFrameCount>(count)];
        input.frameLength=static_cast<AVAudioFrameCount>(count);
        if(CMSampleBufferCopyPCMDataIntoAudioBufferList(sample,0,static_cast<int32_t>(count),input.mutableAudioBufferList)!=noErr) return;
        const auto capacity=static_cast<AVAudioFrameCount>(std::ceil(count*32000.0/format.sampleRate)+64);
        AVAudioPCMBuffer* outputBuffer=[[AVAudioPCMBuffer alloc] initWithPCMFormat:destination frameCapacity:capacity];
        __block BOOL supplied=NO; NSError* error=nil;
        [self.audioConverter convertToBuffer:outputBuffer error:&error withInputFromBlock:^AVAudioBuffer*(AVAudioPacketCount,AVAudioConverterInputStatus* state){
            if(supplied) { *state=AVAudioConverterInputStatus_NoDataNow; return nil; }
            supplied=YES; *state=AVAudioConverterInputStatus_HaveData; return input;
        }];
        if(!error && outputBuffer.frameLength) client().microphone(self.generation,outputBuffer.int16ChannelData[0],outputBuffer.frameLength,32000);
        return;
    }
    if(output!=self.video || !(self.wanted&PeripheralCamera)) return;
    self.lastPicture=CFAbsoluteTimeGetCurrent();
    auto picture=CMSampleBufferGetImageBuffer(sample); if(!picture) return;
    const int width=640,height=480; // Cemu's camera decoder accepts at most VGA.
    if(!_encoder) {
        [self closeEncoder]; _forceKeyframe=true;
        NSDictionary* attributes=@{(id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_32BGRA),
            (id)kCVPixelBufferWidthKey:@640,(id)kCVPixelBufferHeightKey:@480,(id)kCVPixelBufferIOSurfacePropertiesKey:@{}};
        if(VTCompressionSessionCreate(kCFAllocatorDefault,width,height,kCMVideoCodecType_H264,nullptr,(__bridge CFDictionaryRef)attributes,nullptr,encoded,nullptr,&_encoder)!=noErr) return;
        _encoderWidth=width; _encoderHeight=height;
        VTSessionSetProperty(_encoder,kVTCompressionPropertyKey_RealTime,kCFBooleanTrue);
        VTSessionSetProperty(_encoder,kVTCompressionPropertyKey_AllowFrameReordering,kCFBooleanFalse);
        VTSessionSetProperty(_encoder,kVTCompressionPropertyKey_ProfileLevel,kVTProfileLevel_H264_Baseline_AutoLevel);
        VTSessionSetProperty(_encoder,kVTCompressionPropertyKey_AverageBitRate,(__bridge CFNumberRef)@1500000);
        VTSessionSetProperty(_encoder,kVTCompressionPropertyKey_MaxKeyFrameInterval,(__bridge CFNumberRef)@30);
        VTSessionSetProperty(_encoder,kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration,(__bridge CFNumberRef)@1);
        VTCompressionSessionPrepareToEncodeFrames(_encoder);
    }
    CVPixelBufferRef normalized=nullptr;
    auto pool=VTCompressionSessionGetPixelBufferPool(_encoder);
    if(!pool || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault,pool,&normalized)!=kCVReturnSuccess) return;
    if(!self.imageContext) self.imageContext=[CIContext contextWithOptions:@{kCIContextWorkingColorSpace:[NSNull null]}];
    CIImage* image=[CIImage imageWithCVPixelBuffer:picture]; CGRect extent=image.extent;
    const CGFloat scale=MAX(640.0/extent.size.width,480.0/extent.size.height);
    image=[image imageByApplyingTransform:CGAffineTransformMakeScale(scale,scale)];
    image=[image imageByApplyingTransform:CGAffineTransformMakeTranslation((640-image.extent.size.width)/2-image.extent.origin.x,(480-image.extent.size.height)/2-image.extent.origin.y)];
    CGColorSpaceRef color=CGColorSpaceCreateDeviceRGB();
    [self.imageContext render:image toCVPixelBuffer:normalized bounds:CGRectMake(0,0,640,480) colorSpace:color]; CGColorSpaceRelease(color);
    auto* ticket=new EncodeTicket{self.generation};
    NSDictionary* properties=_forceKeyframe.exchange(false)?@{(__bridge NSString*)kVTEncodeFrameOptionKey_ForceKeyFrame:@YES}:nil;
    const OSStatus result=VTCompressionSessionEncodeFrame(_encoder,normalized,CMSampleBufferGetPresentationTimeStamp(sample),kCMTimeInvalid,(__bridge CFDictionaryRef)properties,ticket,nullptr);
    CVPixelBufferRelease(normalized);
    if(result!=noErr) { delete ticket; _forceKeyframe=true; }
}
@end
extern "C" void ds_peripheral_camera_environment_changed(void) { auto capture=[DSPeripheralCapture shared]; dispatch_async(capture.queue,^{[capture refresh];}); }
namespace ds::peripheral::platform {
std::vector<std::string> camera_names() {
    std::vector<std::string> names;
#if TARGET_OS_OSX
    for(AVCaptureDevice* camera in macCameras()) {
        const std::string name=camera.localizedName.UTF8String?camera.localizedName.UTF8String:"Camera";
        if(std::find(names.begin(),names.end(),name)==names.end()) names.push_back(name);
    }
#endif
    return names;
}
uint32_t capabilities() {
    uint32_t value=apple_nfc_capabilities();
    #if TARGET_OS_IOS
    auto cameras=[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[AVCaptureDeviceTypeBuiltInWideAngleCamera,AVCaptureDeviceTypeBuiltInTrueDepthCamera] mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionFront];
    if(cameras.devices.count) value|=PeripheralCamera;
    if(rearCamera()) value|=PeripheralCamera|PeripheralRearCamera;
#else
    if([AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo]) value|=PeripheralCamera;
#endif
    if([AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio]) value|=PeripheralMicrophone;
    return value;
}
void request(uint8_t flags,uint32_t generation,uint32_t nfc_generation) { [[DSPeripheralCapture shared] configure:flags&(PeripheralCamera|PeripheralMicrophone|PeripheralRearCamera) generation:generation]; apple_nfc_request(flags,nfc_generation); }
void keyframe() { [[DSPeripheralCapture shared] forceKeyframe]; }
void write(const net::PeripheralWriteMessage& value) { apple_nfc_write(value); }
}
#endif
