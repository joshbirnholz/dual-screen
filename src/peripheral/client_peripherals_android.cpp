#include "peripheral/client_peripherals.hpp"
#include <algorithm>
#if defined(__ANDROID__)
#include <SDL.h>
#include <SDL_system.h>
#include <jni.h>
namespace {
using namespace ds::peripheral;
std::vector<uint8_t> bytes(JNIEnv* env,jbyteArray value,std::size_t maximum) {
    if(!value) return {};
    const auto n=env->GetArrayLength(value); if(n<0 || static_cast<std::size_t>(n)>maximum) return {};
    std::vector<uint8_t> out(n); env->GetByteArrayRegion(value,0,n,reinterpret_cast<jbyte*>(out.data()));
    if(env->ExceptionCheck()) { env->ExceptionClear(); return {}; } return out;
}
template<class Function> void activity(Function function) {
    auto* env=static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv()); if(!env) return;
    jobject owner=static_cast<jobject>(SDL_AndroidGetActivity()); if(!owner) return;
    jclass type=env->GetObjectClass(owner); function(env,owner,type);
    if(env->ExceptionCheck()) env->ExceptionClear(); env->DeleteLocalRef(type); env->DeleteLocalRef(owner);
}
jbyteArray array(JNIEnv* env,const std::vector<uint8_t>& bytes) {
    auto out=env->NewByteArray(static_cast<jsize>(bytes.size()));
    if(out && !bytes.empty()) env->SetByteArrayRegion(out,0,static_cast<jsize>(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));
    return out;
}
TagExchange exchange(JNIEnv* env,jobject owner) {
    jclass type=env->GetObjectClass(owner); jmethodID method=env->GetMethodID(type,"nfcExchange","([B)[B"); env->DeleteLocalRef(type);
    return [env,owner,method](const uint8_t* command,std::size_t count,uint8_t* out,std::size_t capacity)->int {
        if(!method) return -1;
        auto request=env->NewByteArray(static_cast<jsize>(count)); if(!request) return -1;
        env->SetByteArrayRegion(request,0,static_cast<jsize>(count),reinterpret_cast<const jbyte*>(command));
        auto reply=static_cast<jbyteArray>(env->CallObjectMethod(owner,method,request)); env->DeleteLocalRef(request);
        if(env->ExceptionCheck()) { env->ExceptionClear(); if(reply) env->DeleteLocalRef(reply); return -1; }
        if(!reply) return -1;
        const auto data=bytes(env,reply,capacity); env->DeleteLocalRef(reply);
        if(data.empty()) return -1; std::copy(data.begin(),data.end(),out); return static_cast<int>(data.size());
    };
}
void write(JNIEnv* env,jobject owner,uint32_t id,uint64_t expectedEpoch,const std::vector<uint8_t>& uid) {
    const auto job=client().pending_write(); if(!id || job.id!=id || job.local_epoch!=expectedEpoch) return;
    client().write_result(id,DSWN_WRITE_WORKING,job.local_epoch);
    const auto epoch=job.local_epoch;
    const int result=write_amiibo(exchange(env,owner),uid,job.before,job.after,client().authentication_blocked,[id,epoch]{return client().write_cancelled(id,epoch);});
    client().write_result(id,result,epoch);
}
}
namespace ds::peripheral::platform {
bool nfc_requires_tap() { return false; }
// Phones select the front or rear lens requested by the game, rather than a name.
std::vector<std::string> camera_names() { return {}; }
uint32_t capabilities() {
    uint32_t flags=0; activity([&](JNIEnv* env,jobject owner,jclass type){
        auto method=env->GetMethodID(type,"peripheralCapabilities","()I"); if(method) flags=env->CallIntMethod(owner,method);
    }); return flags&net::kPeripheralCapabilities;
}
void request(uint8_t flags,uint32_t generation,uint32_t nfc_generation) { activity([&](JNIEnv* env,jobject owner,jclass type){
    auto method=env->GetMethodID(type,"setPeripheralRequest","(III)V"); if(method) env->CallVoidMethod(owner,method,static_cast<jint>(flags),static_cast<jint>(generation),static_cast<jint>(nfc_generation));
}); }
void keyframe() { activity([](JNIEnv* env,jobject owner,jclass type){
    auto method=env->GetMethodID(type,"peripheralKeyframe","()V"); if(method) env->CallVoidMethod(owner,method);
}); }
void write(const net::PeripheralWriteMessage& value) { activity([&](JNIEnv* env,jobject owner,jclass type){
    auto method=env->GetMethodID(type,"writePeripheralTag","(IJ[B[B)V");
    if(method) { auto before=array(env,value.before),after=array(env,value.after); env->CallVoidMethod(owner,method,static_cast<jint>(value.id),static_cast<jlong>(value.local_epoch),before,after); if(before) env->DeleteLocalRef(before); if(after) env->DeleteLocalRef(after); }
}); }
}
extern "C" JNIEXPORT void JNICALL Java_com_dualscreen_companion_ClientPeripherals_nativeCamera(JNIEnv* env,jobject,jint generation,jbyteArray value,jboolean key) {
    auto data=bytes(env,value,ds::net::kCameraFrameBytes); ds::peripheral::client().camera(generation,data.data(),data.size(),key);
}
extern "C" JNIEXPORT void JNICALL Java_com_dualscreen_companion_ClientPeripherals_nativeMicrophone(JNIEnv* env,jobject,jint generation,jshortArray value,jint count,jint rate) {
    if(!value || count<1 || count>6400 || count>env->GetArrayLength(value)) return;
    std::vector<int16_t> samples(count); env->GetShortArrayRegion(value,0,count,reinterpret_cast<jshort*>(samples.data()));
    if(env->ExceptionCheck()) { env->ExceptionClear(); return; } ds::peripheral::client().microphone(generation,samples.data(),samples.size(),rate);
}
extern "C" JNIEXPORT void JNICALL Java_com_dualscreen_companion_ClientPeripherals_nativeState(JNIEnv*,jobject,jint generation,jint capability,jint state) {
    if(state<0 || state>4) return; ds::peripheral::client().state(generation,capability,static_cast<ds::net::PeripheralState>(state));
}
extern "C" JNIEXPORT void JNICALL Java_com_dualscreen_companion_ClientPeripherals_nativeReadTag(JNIEnv* env,jobject owner,jint generation,jbyteArray identity) {
    std::vector<uint8_t> dump; auto uid=bytes(env,identity,7);
    if(client().wanted(ds::net::PeripheralNfc,generation) && read_amiibo(exchange(env,owner),dump) && client().wanted(ds::net::PeripheralNfc,generation)) {
        uint8_t expected[7]; dswn_uid(dump.data(),expected);
        if(uid.size()!=7 || !std::equal(uid.begin(),uid.end(),expected)) return;
        auto& capture=ds::peripheral::client(); capture.tag(generation,dump);
        const auto job=capture.pending_write(); if(job.id) write(env,owner,job.id,job.local_epoch,uid);
    } else ds::peripheral::client().state(generation,ds::net::PeripheralNfc,ds::net::PeripheralState::Failed);
}
extern "C" JNIEXPORT void JNICALL Java_com_dualscreen_companion_ClientPeripherals_nativeWriteTag(JNIEnv* env,jobject owner,jint id,jlong epoch,jbyteArray identity,jbyteArray,jbyteArray) {
    write(env,owner,id,static_cast<uint64_t>(epoch),bytes(env,identity,7));
}
#endif
