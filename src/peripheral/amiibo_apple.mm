#include "peripheral/client_peripherals.hpp"
#if defined(__APPLE__)
#import <TargetConditionals.h>
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
#import <CoreNFC/CoreNFC.h>
using namespace ds::net;
using ds::peripheral::client;
@interface DSNfcReply : NSObject
@property(strong) NSData* bytes;
@property(strong) NSError* error;
@end
@implementation DSNfcReply
@end
@interface DSNfcReader : NSObject<NFCTagReaderSessionDelegate>
@property(strong) dispatch_queue_t delegateQueue;
@property(strong) dispatch_queue_t worker;
@property(strong) NFCTagReaderSession* session;
@property(strong) id<NFCMiFareTag> tag;
@property BOOL wanted;
@property uint32_t generation;
+ (instancetype)shared;
- (void)request:(BOOL)wanted generation:(uint32_t)generation;
- (void)write:(uint32_t)identifier epoch:(uint64_t)epoch;
- (void)performWrite:(uint32_t)identifier epoch:(uint64_t)epoch;
- (ds::peripheral::TagExchange)exchange:(id<NFCMiFareTag>)tag session:(NFCTagReaderSession*)session;
@end
@implementation DSNfcReader
+ (instancetype)shared { static DSNfcReader* reader; static dispatch_once_t once; dispatch_once(&once,^{reader=[DSNfcReader new];}); return reader; }
- (instancetype)init {
    if((self=[super init])) { _delegateQueue=dispatch_get_main_queue(); _worker=dispatch_queue_create("dualscreen.nfc.io",DISPATCH_QUEUE_SERIAL); }
    return self;
}
- (void)request:(BOOL)wanted generation:(uint32_t)generation {
    dispatch_async(dispatch_get_main_queue(),^{
        if(self.wanted==wanted && self.generation==generation) return;
        [self.session invalidateSession]; self.session=nil; self.tag=nil;
        self.generation=generation; // A cancelled sheet stays cancelled until a new scan request.
        self.wanted=wanted;
        if(!wanted) { [self.session invalidateSession]; self.session=nil; self.tag=nil; return; }
        if(!NFCTagReaderSession.readingAvailable) { client().state(generation,PeripheralNfc,PeripheralState::Unavailable); return; }
        self.session=[[NFCTagReaderSession alloc] initWithPollingOption:NFCPollingISO14443 delegate:self queue:self.delegateQueue];
        self.session.alertMessage=@"Hold an amiibo near the top of this iPhone. Keep it there while the game saves.";
        [self.session beginSession];
    });
}
- (void)tagReaderSessionDidBecomeActive:(NFCTagReaderSession*)session {
    if(session==self.session) client().state(self.generation,PeripheralNfc,PeripheralState::Active);
}
- (void)tagReaderSession:(NFCTagReaderSession*)session didInvalidateWithError:(NSError*)error {
    (void)error;
    if(session!=self.session) return;
    self.tag=nil; self.session=nil;
    if(self.wanted) client().state(self.generation,PeripheralNfc,PeripheralState::Interrupted);
}
- (void)tagReaderSession:(NFCTagReaderSession*)session didDetectTags:(NSArray<id<NFCTag>>*)tags {
    if(session!=self.session || !self.wanted) return;
    if(tags.count!=1 || tags.firstObject.type!=NFCTagTypeMiFare) { session.alertMessage=@"Hold one amiibo at a time."; [session restartPolling]; return; }
    id<NFCTag> tag=tags.firstObject;
    [session connectToTag:tag completionHandler:^(NSError* error){
        if(error || session!=self.session || !self.wanted) return;
        self.tag=tag.asNFCMiFareTag;
        const uint32_t generation=self.generation;
        auto detected=self.tag;
        dispatch_async(self.worker,^{
            auto exchange=[self exchange:detected session:session]; std::vector<uint8_t> bytes;
            if(ds::peripheral::read_amiibo(exchange,bytes) && session==self.session && self.wanted && self.generation==generation) {
                uint8_t expected[7]; dswn_uid(bytes.data(),expected);
                NSData* identity=detected.identifier;
                if(identity.length!=7 || memcmp(identity.bytes,expected,7)) return;
                client().tag(generation,bytes);
                const auto write=client().pending_write(); if(write.id) [self performWrite:write.id epoch:write.local_epoch];
            } else client().state(generation,PeripheralNfc,PeripheralState::Failed);
        });
    }];
}
- (ds::peripheral::TagExchange)exchange:(id<NFCMiFareTag>)tag session:(NFCTagReaderSession*)session {
    return [tag,session,self](const uint8_t* command,std::size_t count,uint8_t* output,std::size_t capacity)->int {
        if(!tag || session!=self.session || !self.wanted) return -1;
        DSNfcReply* reply=[DSNfcReply new]; dispatch_semaphore_t ready=dispatch_semaphore_create(0);
        [tag sendMiFareCommand:[NSData dataWithBytes:command length:count] completionHandler:^(NSData* data,NSError* error){reply.bytes=data; reply.error=error; dispatch_semaphore_signal(ready);}];
        if(dispatch_semaphore_wait(ready,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)) || reply.error || reply.bytes.length>capacity) return -1;
        [reply.bytes getBytes:output length:reply.bytes.length]; return static_cast<int>(reply.bytes.length);
    };
}
- (void)performWrite:(uint32_t)identifier epoch:(uint64_t)expectedEpoch {
    const auto write=client().pending_write(); if(write.id!=identifier || !identifier || write.local_epoch!=expectedEpoch) return;
    auto tag=self.tag; auto session=self.session;
    if(!tag || !session) { client().write_result(identifier,DSWN_WRITE_WAIT_TAG,write.local_epoch); return; }
    NSData* idBytes=tag.identifier;
    const auto* uid=static_cast<const uint8_t*>(idBytes.bytes);
    std::vector<uint8_t> identity(uid,uid+idBytes.length);
    client().write_result(identifier,DSWN_WRITE_WORKING,write.local_epoch);
    const auto epoch=write.local_epoch;
    const int result=ds::peripheral::write_amiibo([self exchange:tag session:session],identity,write.before,write.after,client().authentication_blocked,[identifier,epoch]{return client().write_cancelled(identifier,epoch);});
    client().write_result(identifier,result,epoch);
    if(result==DSWN_WRITE_VERIFIED) session.alertMessage=@"Amiibo save verified.";
}
- (void)write:(uint32_t)identifier epoch:(uint64_t)epoch {
    if(!identifier) return;
    dispatch_async(dispatch_get_main_queue(),^{
        if(self.wanted && !self.session) { self.wanted=NO; [self request:YES generation:self.generation]; }
        dispatch_async(self.worker,^{[self performWrite:identifier epoch:epoch];});
    });
}
@end
#endif
namespace ds::peripheral::platform {
uint32_t apple_nfc_capabilities() {
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
    return NFCTagReaderSession.readingAvailable?net::PeripheralNfc|net::PeripheralNfcWrite:0;
#else
    return 0;
#endif
}
void apple_nfc_request(uint8_t flags,uint32_t generation) {
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
    [[DSNfcReader shared] request:(flags&net::PeripheralNfc)!=0 generation:generation];
#else
    (void)flags; (void)generation;
#endif
}
void apple_nfc_write(const net::PeripheralWriteMessage& value) {
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
    [[DSNfcReader shared] write:value.id epoch:value.local_epoch];
#else
    (void)value;
#endif
}
}
#endif
