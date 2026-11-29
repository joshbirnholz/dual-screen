#include <assert.h>
#include <stdio.h>
#include "../probe/video_submit.h"
static int running=1,stops,submitted,fail;
static int decoder(const void *data,unsigned size,int key) {
    if(!size) { assert(!data && key); running=0; ++stops; return -1; }
    // Model the SDK's copy-before-stop implementation: replacing the ring
    // while the hardware is reading it is unsafe.
    assert(data && (!key || !running));
    ++submitted; if(fail) return -2;
    running=1; return 0;
}
int main(void) {
    const unsigned char picture[]={1,2,3};
    assert(!dswp_video_submit(decoder,picture,sizeof picture,1));
    assert(stops==1 && submitted==1 && running);
    assert(!dswp_video_submit(decoder,picture,sizeof picture,0));
    assert(stops==1 && submitted==2);
    assert(!dswp_video_submit(decoder,picture,sizeof picture,1));
    assert(stops==2 && submitted==3);
    fail=1; assert(dswp_video_submit(decoder,picture,sizeof picture,1)==-2);
    assert(stops==3 && !running);
    assert(dswp_video_submit(decoder,NULL,0,1)==-1 && stops==3);
    puts("GamePad video: stop-before-keyframe ring replacement and error propagation passed");
}
