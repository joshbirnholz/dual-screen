// Reproduce the native encoder's bare-slice format with the private patched
// encoder, then pass it through the actual camera reassembler/header builder.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <x264.h>
#include "../host/camera_stream.h"
static dswp_camera_rx camera;
int main(int argc,char **argv) {
    assert(argc==2);
    x264_param_t p; x264_param_default_preset(&p,"veryfast","zerolatency");
    const char *options[][2]={{"drh-mode","1"},{"ref","1"},{"bframes","0"},{"cabac","1"},
        {"constrained-intra","1"},{"weightp","0"},{"8x8dct","0"},{"chroma-qp-offset","0"},
        {"partitions","i4x4"},{"keyint","infinite"},{"threads","1"},{"slices","1"},{"ipratio","1.0"}};
    for(unsigned i=0;i<sizeof options/sizeof *options;++i) assert(!x264_param_parse(&p,options[i][0],options[i][1]));
    p.i_width=640; p.i_height=480; p.i_csp=X264_CSP_I420; p.i_fps_num=60; p.i_fps_den=1;
    p.rc.i_rc_method=X264_RC_CQP; p.rc.i_qp_constant=32;
    assert(!x264_param_apply_profile(&p,"main"));
    x264_t *encoder=x264_encoder_open(&p); assert(encoder);
    x264_picture_t image,output; assert(!x264_picture_alloc(&image,X264_CSP_I420,640,480));
    for(int y=0;y<480;++y) memset(image.img.plane[0]+y*image.img.i_stride[0],81,640);
    for(int y=0;y<240;++y) { memset(image.img.plane[1]+y*image.img.i_stride[1],90,320); memset(image.img.plane[2]+y*image.img.i_stride[2],240,320); }
    dswp_camera_reset(&camera);
    for(unsigned frame=0;frame<2;++frame) {
    image.i_pts=frame; image.i_type=frame?X264_TYPE_P:X264_TYPE_IDR;
    if(frame) for(int y=0;y<480;++y) memset(image.img.plane[0]+y*image.img.i_stride[0],110,640);
    x264_nal_t *nal; int count; assert(x264_encoder_encode(encoder,&nal,&count,&image,&output)>0);
    uint8_t raw[65536]; unsigned size=0;
    for(int i=0;i<count;++i) if(nal[i].i_type==(frame?NAL_SLICE:NAL_SLICE_IDR)) {
        const uint8_t *data=nal[i].p_payload; int start=data[2]==1?3:4,zeros=0;
        for(int k=start+1;k<nal[i].i_payload;++k) {
            if(zeros>=2 && data[k]==3) { zeros=0; continue; }
            zeros=data[k]?0:zeros+1; assert(size<sizeof raw); raw[size++]=data[k];
        }
    }
    assert(size);
    unsigned parts=(size+1023)/1024;
    for(unsigned i=0;i<parts;++i) {
        uint8_t packet[1032]={'C',1,(uint8_t)i,(uint8_t)parts}; unsigned n=size-i*1024; if(n>1024) n=1024;
        packet[4]=(uint8_t)frame; memcpy(packet+8,raw+i*1024,n); dswp_camera_packet(&camera,packet,n+8);
    }
    uint8_t annex[100000]; int n=dswp_camera_read(&camera,annex,sizeof annex); assert(n>0);
    char path[4096]; snprintf(path,sizeof path,"%s%s",argv[1],frame?".p":"");
    FILE *f=fopen(path,"wb"); assert(f && fwrite(annex,1,(unsigned)n,f)==(unsigned)n && !fclose(f));
    }
    x264_picture_clean(&image); x264_encoder_close(encoder);
    puts("Generated camera red-frame fixture through bare-slice reassembly");
}
