#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
typedef CC_SHA256_CTX br_sha256_context;
static inline void br_sha256_init(br_sha256_context *c) { CC_SHA256_Init(c); }
static inline void br_sha256_update(br_sha256_context *c,const void *p,size_t n) { CC_SHA256_Update(c,p,(CC_LONG)n); }
static inline void br_sha256_out(br_sha256_context *c,void *p) { CC_SHA256_Final(p,c); }
#else
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/sha.h>
typedef SHA256_CTX br_sha256_context;
static inline void br_sha256_init(br_sha256_context *c) { SHA256_Init(c); }
static inline void br_sha256_update(br_sha256_context *c,const void *p,size_t n) { SHA256_Update(c,p,n); }
static inline void br_sha256_out(br_sha256_context *c,void *p) { SHA256_Final(p,c); }
#endif
typedef int (*wup_https_body_fn)(void *,const uint8_t *,size_t,long long);
typedef struct { const void *tas; size_t ntas; const char *headers; int timeout_ms; void (*idle)(void); } wup_https_opts;
enum { WUP_HTTPS_ENOTIME=-2 };
int wup_https_get(const char *,const wup_https_opts *,wup_https_body_fn,void *);

int wup_https_tls_error(void);
int wup_https_time(void);
