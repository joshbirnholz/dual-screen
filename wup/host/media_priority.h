// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#endif
#ifdef __APPLE__
#include <pthread.h>
#include <pthread/qos.h>
#endif
// Match src/net/transport.cpp::mark_as_interactive_media. Apple's local
// service class is needed as well as IP DSCP to reach its Wi-Fi driver.
static inline void dswp_media_priority(
#ifdef _WIN32
    SOCKET fd,
#else
    int fd,
#endif
    int *ip_result, int *service_result) {
    *ip_result=*service_result=-1;
#ifdef IP_TOS
    int tos=0xb8;
    *ip_result=setsockopt(fd,IPPROTO_IP,IP_TOS,(const char *)&tos,sizeof tos);
#endif
#if defined(SO_NET_SERVICE_TYPE) && defined(NET_SERVICE_TYPE_VI)
    int service=NET_SERVICE_TYPE_VI;
    *service_result=setsockopt(fd,SOL_SOCKET,SO_NET_SERVICE_TYPE,&service,sizeof service);
#endif
}
static inline void dswp_media_thread_priority(void) {
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0);
#endif
}
