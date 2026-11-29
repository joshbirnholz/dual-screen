#include <assert.h>
#include <stdio.h>
#include "../probe/decoder_guard.h"
#include "../host/decoder_telemetry.h"
int main(void) {
    dswp_decoder_guard g={0};
    assert(!dswp_decoder_failed(&g,10));
    assert(!dswp_decoder_failed(&g,2010));
    assert(!dswp_decoder_failed(&g,2260));
    assert(!dswp_decoder_failed(&g,2510));
    assert(dswp_decoder_failed(&g,2760));
    g.failures=0;
    assert(!dswp_decoder_failed(&g,UINT32_MAX-100));
    assert(!dswp_decoder_failed(&g,50));
    assert(!dswp_decoder_failed(&g,300));
    assert(dswp_decoder_failed(&g,550));
    uint32_t values[12]; for(unsigned i=0;i<12;++i) values[i]=0x10203040u+i;
    uint8_t packet[DSWP_DECODER_TELEMETRY_SIZE];
    assert(dswp_decoder_telemetry(packet,1,values)==sizeof packet);
    assert(packet[0]=='T' && packet[1]==1 && packet[2]==1 && !packet[3]);
    for(unsigned i=0;i<12;++i) assert(packet[4+i*4]==0x40+i && packet[7+i*4]==0x10);
    puts("GamePad decoder guard: isolated/repeated failures, clock wrap and telemetry packing passed");
}
