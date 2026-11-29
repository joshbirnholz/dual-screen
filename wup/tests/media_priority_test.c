// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE 1
#else
#define _POSIX_C_SOURCE 200809L
#endif
#include "../host/media_priority.h"
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
int main(void) {
    int fd=socket(AF_INET,SOCK_DGRAM,0), ip, service;
    assert(fd>=0); dswp_media_priority(fd,&ip,&service); assert(ip==0);
#ifdef __APPLE__
    assert(service==0);
    int actual=-1; socklen_t n=sizeof actual;
    assert(getsockopt(fd,SOL_SOCKET,SO_NET_SERVICE_TYPE,&actual,&n)==0);
    assert(actual==NET_SERVICE_TYPE_VI);
    dswp_media_thread_priority();
    assert(qos_class_self()==QOS_CLASS_USER_INTERACTIVE);
#endif
    close(fd); puts("GamePad sender: media socket and thread priority checks passed");
}
