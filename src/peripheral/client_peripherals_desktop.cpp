#include "peripheral/client_peripherals.hpp"
#if !defined(__APPLE__) && !defined(__ANDROID__)
#include <SDL.h>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <thread>
#include "video/video_encoder.hpp"
#if defined(__linux__)
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#endif
namespace ds::peripheral::platform {
#if defined(__SWITCH__)
uint32_t capabilities() { return 0; }
std::vector<std::string> camera_names() { return {}; }
void request(uint8_t,uint32_t,uint32_t) {}
void write(const net::PeripheralWriteMessage&) {}
void keyframe() {}
#else
namespace {
#if defined(_WIN32)
// SourceReader owns this callback; it never points at the capture owner.
// A disconnected webcam must not block device shutdown or a new request.
class CameraReply final:public IMFSourceReaderCallback {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out) override {
        if(!out) return E_POINTER;
        *out=nullptr;
        if(iid==IID_IUnknown || iid==IID_IMFSourceReaderCallback) { *out=static_cast<IMFSourceReaderCallback*>(this); AddRef(); return S_OK; }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left=--references_; if(!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE OnReadSample(HRESULT status,DWORD,DWORD,LONGLONG,IMFSample* sample) override {
        std::lock_guard<std::mutex> lock(mutex);
        pending=false;
        if(SUCCEEDED(status) && sample) { if(frame) frame->Release(); frame=sample; frame->AddRef(); }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnFlush(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnEvent(DWORD,IMFMediaEvent*) override { return S_OK; }
    ~CameraReply() { if(frame) frame->Release(); }
    std::mutex mutex; IMFSample* frame=nullptr; bool pending=false;
private:
    std::atomic<ULONG> references_{1};
};
#endif
class Camera {
public:
    ~Camera() { close(); }
    bool open();
    bool next(std::vector<uint32_t>& pixels,int& width,int& height);
    void close();
private:
#if defined(__linux__)
    int fd_=-1; int width_=0,height_=0,stride_=0;
    struct Buffer { void* data=nullptr; std::size_t size=0; } buffers_[4];
#elif defined(_WIN32)
    IMFSourceReader* reader_=nullptr;
    IMFMediaSource* source_=nullptr;
    int width_=0,height_=0; LONG stride_=0;
    CameraReply* reply_=nullptr;
#endif
};
// The camera Settings chose, or "" for whichever comes first.
std::string wanted_camera() {
    const std::string choice=client().camera_choice();
    return choice==kCameraOff?std::string():choice;
}
#if defined(__linux__)
// A capture device's name, or "" for a node that captures nothing (a
// webcam's second node, for its metadata, say).
std::string v4l2_name(int fd) {
    v4l2_capability cap{};
    if(ioctl(fd,VIDIOC_QUERYCAP,&cap)<0 || !((cap.device_caps?cap.device_caps:cap.capabilities)&V4L2_CAP_VIDEO_CAPTURE)) return {};
    std::string name(reinterpret_cast<const char*>(cap.card),strnlen(reinterpret_cast<const char*>(cap.card),sizeof cap.card));
    return name.empty()?std::string("Camera"):name;
}
bool Camera::open() {
    const std::string wanted=wanted_camera();
    for(int i=0;i<64;++i) {
        const std::string path="/dev/video"+std::to_string(i);
        fd_=::open(path.c_str(),O_RDWR|O_NONBLOCK);
        if(fd_<0) continue;
        const std::string name=v4l2_name(fd_);
        if(name.empty() || (!wanted.empty() && name!=wanted)) { close(); continue; }
        v4l2_format format{}; format.type=V4L2_BUF_TYPE_VIDEO_CAPTURE;
        format.fmt.pix.width=640; format.fmt.pix.height=480; format.fmt.pix.pixelformat=V4L2_PIX_FMT_YUYV; format.fmt.pix.field=V4L2_FIELD_ANY;
        if(ioctl(fd_,VIDIOC_S_FMT,&format)<0 || format.fmt.pix.pixelformat!=V4L2_PIX_FMT_YUYV || format.fmt.pix.width<2 || format.fmt.pix.width>1920 || format.fmt.pix.height<2 || format.fmt.pix.height>1080 || format.fmt.pix.width%2) { close(); continue; }
        width_=format.fmt.pix.width; height_=format.fmt.pix.height; stride_=format.fmt.pix.bytesperline;
        if(stride_<width_*2 || stride_>16384) { close(); continue; }
        v4l2_streamparm rate{}; rate.type=V4L2_BUF_TYPE_VIDEO_CAPTURE; rate.parm.capture.timeperframe={1,30}; ioctl(fd_,VIDIOC_S_PARM,&rate);
        v4l2_requestbuffers request{}; request.count=4; request.type=V4L2_BUF_TYPE_VIDEO_CAPTURE; request.memory=V4L2_MEMORY_MMAP;
        if(ioctl(fd_,VIDIOC_REQBUFS,&request)<0 || request.count<2 || request.count>4) { close(); continue; }
        bool ready=true;
        for(unsigned b=0;b<request.count;++b) {
            v4l2_buffer buffer{}; buffer.type=request.type; buffer.memory=request.memory; buffer.index=b;
            if(ioctl(fd_,VIDIOC_QUERYBUF,&buffer)<0 || buffer.length>16*1024*1024) { ready=false; break; }
            void* data=mmap(nullptr,buffer.length,PROT_READ|PROT_WRITE,MAP_SHARED,fd_,buffer.m.offset);
            if(data==MAP_FAILED) { ready=false; break; }
            buffers_[b]={data,buffer.length}; if(ioctl(fd_,VIDIOC_QBUF,&buffer)<0) { ready=false; break; }
        }
        auto type=V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if(ready && ioctl(fd_,VIDIOC_STREAMON,&type)==0) return true;
        close();
    }
    return false;
}
bool Camera::next(std::vector<uint32_t>& pixels,int& width,int& height) {
    v4l2_buffer buffer{}; buffer.type=V4L2_BUF_TYPE_VIDEO_CAPTURE; buffer.memory=V4L2_MEMORY_MMAP;
    if(fd_<0 || ioctl(fd_,VIDIOC_DQBUF,&buffer)<0) return false;
    bool valid=buffer.index<4 && buffers_[buffer.index].data && buffer.bytesused<=buffers_[buffer.index].size && buffer.bytesused>=static_cast<unsigned>((height_-1)*stride_+width_*2);
    if(valid) {
        width=width_; height=height_; pixels.resize(static_cast<std::size_t>(width)*height);
        const auto* data=static_cast<const uint8_t*>(buffers_[buffer.index].data);
        const auto clamp=[](int n){return static_cast<uint32_t>(n<0?0:n>255?255:n);};
        for(int y=0;y<height;++y) for(int x=0;x<width;x+=2) {
            const auto* p=data+y*stride_+x*2; const int u=p[1]-128,v=p[3]-128;
            for(int j=0;j<2;++j) {
                const int yy=298*(p[j*2]-16);
                pixels[y*width+x+j]=0xff000000u|clamp((yy+409*v+128)>>8)<<16|clamp((yy-100*u-208*v+128)>>8)<<8|clamp((yy+516*u+128)>>8);
            }
        }
    }
    ioctl(fd_,VIDIOC_QBUF,&buffer); return valid;
}
void Camera::close() {
    if(fd_>=0) { auto type=V4L2_BUF_TYPE_VIDEO_CAPTURE; ioctl(fd_,VIDIOC_STREAMOFF,&type); }
    for(auto& b:buffers_) { if(b.data) munmap(b.data,b.size); b={}; }
    if(fd_>=0) ::close(fd_);
    fd_=-1;
}
#elif defined(_WIN32)
// A camera's name as Windows shows it, in UTF-8.
std::string mf_name(IMFActivate* device) {
    WCHAR* wide=nullptr; UINT32 length=0;
    if(FAILED(device->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME,&wide,&length)) || !wide) return "Camera";
    std::string name;
    const int size=WideCharToMultiByte(CP_UTF8,0,wide,static_cast<int>(length),nullptr,0,nullptr,nullptr);
    if(size>0) { name.resize(size); WideCharToMultiByte(CP_UTF8,0,wide,static_cast<int>(length),name.data(),size,nullptr,nullptr); }
    CoTaskMemFree(wide);
    return name.empty()?std::string("Camera"):name;
}
bool Camera::open() {
    IMFAttributes* attributes=nullptr; IMFActivate** devices=nullptr; UINT32 count=0;
    if(FAILED(MFCreateAttributes(&attributes,1))) return false;
    attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    HRESULT result=MFEnumDeviceSources(attributes,&devices,&count); attributes->Release();
    if(FAILED(result)) return false;
    const std::string wanted=wanted_camera();
    for(UINT32 i=0;i<count;++i) {
        if(!source_ && (wanted.empty() || mf_name(devices[i])==wanted) &&
           SUCCEEDED(devices[i]->ActivateObject(IID_IMFMediaSource,reinterpret_cast<void**>(&source_)))) {
            IMFAttributes* settings=nullptr; MFCreateAttributes(&settings,2);
            reply_=new CameraReply;
            if(settings) { settings->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE); settings->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK,reply_); }
            result=MFCreateSourceReaderFromMediaSource(source_,settings,&reader_);
            if(settings) settings->Release();
            IMFMediaType* format=nullptr;
            if(SUCCEEDED(result)) result=MFCreateMediaType(&format);
            if(format) {
                format->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video); format->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_RGB32);
                result=reader_->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,format); format->Release(); format=nullptr;
                if(SUCCEEDED(result)) result=reader_->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,&format);
                UINT32 w=0,h=0;
                if(format) { MFGetAttributeSize(format,MF_MT_FRAME_SIZE,&w,&h); UINT32 stride=0; if(SUCCEEDED(format->GetUINT32(MF_MT_DEFAULT_STRIDE,&stride))) stride_=static_cast<LONG>(stride); else stride_=static_cast<LONG>(w*4); format->Release(); }
                if(SUCCEEDED(result) && settings && w>=2 && w<=1920 && h>=2 && h<=1080 && std::abs(stride_)>=static_cast<LONG>(w*4) && std::abs(stride_)<=16384) { width_=w; height_=h; }
                else close();
            } else close();
        }
        devices[i]->Release();
    }
    CoTaskMemFree(devices); return reader_!=nullptr;
}
bool Camera::next(std::vector<uint32_t>& pixels,int& width,int& height) {
    if(!reader_) return false;
    IMFSample* sample=nullptr; bool request=false;
    {
        std::lock_guard<std::mutex> lock(reply_->mutex);
        sample=reply_->frame; reply_->frame=nullptr;
        if(!reply_->pending) { reply_->pending=true; request=true; }
    }
    if(request && FAILED(reader_->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,nullptr,nullptr,nullptr,nullptr))) {
        std::lock_guard<std::mutex> lock(reply_->mutex); reply_->pending=false;
    }
    if(!sample) return false;
    IMFMediaBuffer* buffer=nullptr; HRESULT result=sample->ConvertToContiguousBuffer(&buffer); sample->Release();
    if(FAILED(result)) return false;
    BYTE* bytes=nullptr; LONG stride=stride_; IMF2DBuffer* image=nullptr; bool locked=false,valid=false;
    if(SUCCEEDED(buffer->QueryInterface(IID_IMF2DBuffer,reinterpret_cast<void**>(&image)))) {
        locked=SUCCEEDED(image->Lock2D(&bytes,&stride));
        valid=locked && std::abs(stride)>=width_*4 && std::abs(stride)<=16384;
    } else {
        DWORD length=0; locked=SUCCEEDED(buffer->Lock(&bytes,nullptr,&length));
        valid=locked && length>=static_cast<std::size_t>(std::abs(stride))*(height_-1)+width_*4;
        if(valid && stride<0) bytes+=static_cast<std::size_t>(-stride)*(height_-1);
    }
    if(valid) {
        width=width_; height=height_; pixels.resize(static_cast<std::size_t>(width)*height);
        for(int y=0;y<height;++y) std::memcpy(pixels.data()+y*width,bytes+static_cast<std::ptrdiff_t>(y)*stride,width*4);
    }
    if(locked) { if(image) image->Unlock2D(); else buffer->Unlock(); }
    if(image) image->Release();
    buffer->Release(); return valid;
}
void Camera::close() {
    if(reader_) { reader_->Flush(MF_SOURCE_READER_ALL_STREAMS); reader_->Release(); reader_=nullptr; }
    if(source_) { source_->Shutdown(); source_->Release(); source_=nullptr; }
    if(reply_) { reply_->Release(); reply_=nullptr; }
}
#else
bool Camera::open() { return false; }
bool Camera::next(std::vector<uint32_t>&,int&,int&) { return false; }
void Camera::close() {}
#endif
std::vector<std::string> list_cameras() {
    std::vector<std::string> names;
    const auto add=[&](const std::string& name){ if(!name.empty() && std::find(names.begin(),names.end(),name)==names.end()) names.push_back(name); };
#if defined(__linux__)
    for(int i=0;i<64;++i) {
        const int fd=::open(("/dev/video"+std::to_string(i)).c_str(),O_RDWR|O_NONBLOCK);
        if(fd<0) continue;
        add(v4l2_name(fd)); ::close(fd);
    }
#elif defined(_WIN32)
    const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(SUCCEEDED(MFStartup(MF_VERSION))) {
        IMFAttributes* attributes=nullptr; IMFActivate** devices=nullptr; UINT32 count=0;
        if(SUCCEEDED(MFCreateAttributes(&attributes,1))) {
            attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
            if(SUCCEEDED(MFEnumDeviceSources(attributes,&devices,&count))) {
                for(UINT32 i=0;i<count;++i) { add(mf_name(devices[i])); devices[i]->Release(); }
                CoTaskMemFree(devices);
            }
            attributes->Release();
        }
        MFShutdown();
    }
    if(SUCCEEDED(com)) CoUninitialize();
#endif
    return names;
}
class Desktop {
public:
    Desktop():worker_([this]{run();}) {}
    void request(uint8_t flags,uint32_t generation) { generation_=generation; flags_=flags; wake_.notify_one(); }
    std::atomic<bool> key{true};
private:
    static void audio(void* context,Uint8* bytes,int size) {
        auto& self=*static_cast<Desktop*>(context);
        client().microphone(self.audio_generation_,reinterpret_cast<int16_t*>(bytes),size/2,self.audio_rate_);
    }
    void run() {
#if defined(_WIN32)
        CoInitializeEx(nullptr,COINIT_MULTITHREADED); MFStartup(MF_VERSION);
#endif
        Camera camera; video::VideoEncoder encoder; std::vector<uint32_t> pixels;
        uint32_t previous=0; bool camera_open=false; SDL_AudioDeviceID mic=0;
        auto last_frame=std::chrono::steady_clock::now();
        for(;;) {
            const uint32_t generation=generation_; const uint8_t flags=flags_;
            if(previous!=generation) {
                camera.close(); encoder.close(); camera_open=false;
                if(mic) { SDL_CloseAudioDevice(mic); mic=0; }
                previous=generation; key=true; last_frame=std::chrono::steady_clock::now();
                if(flags&net::PeripheralCamera) {
                    camera_open=camera.open(); client().state(generation,net::PeripheralCamera,camera_open?net::PeripheralState::Active:net::PeripheralState::Unavailable);
                }
                if(flags&net::PeripheralMicrophone) {
                    SDL_AudioSpec want{},got{}; want.freq=32000; want.format=AUDIO_S16SYS; want.channels=1; want.samples=640; want.callback=audio; want.userdata=this;
                    mic=SDL_OpenAudioDevice(nullptr,SDL_TRUE,&want,&got,SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
                    if(mic) { audio_rate_=got.freq; audio_generation_=generation; SDL_PauseAudioDevice(mic,0); }
                    client().state(generation,net::PeripheralMicrophone,mic?net::PeripheralState::Active:net::PeripheralState::Unavailable);
                }
            }
            int width=0,height=0;
            if(camera_open && camera.next(pixels,width,height)) {
                last_frame=std::chrono::steady_clock::now();
                std::string error;
                if(!encoder.is_open()) {
                    video::EncoderConfig config; config.width=640; config.height=480; config.source_width=width; config.source_height=height; config.fps=30; config.bitrate_kbps=1500;
                    if(!encoder.open(config,&error)) { camera.close(); camera_open=false; client().state(generation,net::PeripheralCamera,net::PeripheralState::Failed); continue; }
                }
                if(key.exchange(false)) encoder.request_keyframe();
                video::EncodedFrame out;
                if(encoder.encode(pixels.data(),width,out,&error) && !out.empty()) client().camera(generation,out.bytes.data(),out.bytes.size(),out.keyframe);
            }
            if((flags&net::PeripheralCamera) && std::chrono::steady_clock::now()-last_frame>std::chrono::seconds(3)) {
                // Retry missing/hot-unplugged devices without blocking streaming.
                camera.close(); encoder.close(); camera_open=camera.open(); key=true;
                last_frame=std::chrono::steady_clock::now();
                client().state(generation,net::PeripheralCamera,camera_open?net::PeripheralState::Active:net::PeripheralState::Unavailable);
            }
            std::unique_lock<std::mutex> lock(mutex_); wake_.wait_for(lock,std::chrono::milliseconds(flags?5:100));
        }
    }
    std::atomic<uint32_t> generation_{0}; std::atomic<uint8_t> flags_{0};
    uint32_t audio_rate_=32000;
    uint32_t audio_generation_=0;
    std::mutex mutex_; std::condition_variable wake_; std::thread worker_;
};
Desktop& desktop() { static auto* instance=new Desktop; return *instance; }
}
uint32_t capabilities() {
    uint32_t flags=SDL_GetNumAudioDevices(SDL_TRUE)>0?net::PeripheralMicrophone:0;
#if defined(__linux__) || defined(_WIN32)
    if(video::have_h264_encoder()) flags|=net::PeripheralCamera;
#endif
    return flags;
}
std::vector<std::string> camera_names() { return list_cameras(); }
void request(uint8_t flags,uint32_t generation,uint32_t) { desktop().request(flags,generation); }
void keyframe() { desktop().key=true; }
void write(const net::PeripheralWriteMessage& value) { if(value.id) client().write_result(value.id,DSWN_WRITE_FAILED,value.local_epoch); }
#endif
}
#endif
