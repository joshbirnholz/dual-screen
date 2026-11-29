// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded token reader for the existing Remote Start JSON protocol.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef struct { int start,end,next,children; char type; } dsj_token;
typedef struct { const char *s; int length,pos,count,capacity; dsj_token *tokens; } dsj_reader;
static inline void dsj_space(dsj_reader *r) { while(r->pos<r->length && (r->s[r->pos]==' ' || r->s[r->pos]=='\n' || r->s[r->pos]=='\r' || r->s[r->pos]=='\t')) ++r->pos; }
static int dsj_value(dsj_reader *r,int depth) {
    dsj_space(r);
    if(depth>24 || r->pos>=r->length || r->count>=r->capacity) return -1;
    int at=r->count++; dsj_token *t=&r->tokens[at]; *t=(dsj_token){r->pos,0,0,0,r->s[r->pos]};
    char kind=r->s[r->pos++];
    if(kind=='{' || kind=='[') {
        dsj_space(r); char end=kind=='{'?'}':']';
        if(r->pos<r->length && r->s[r->pos]==end) ++r->pos;
        else for(;;) {
            if(kind=='{') {
                dsj_space(r); if(r->pos>=r->length || r->s[r->pos]!='"' || dsj_value(r,depth+1)<0) return -1;
                ++t->children; dsj_space(r); if(r->pos>=r->length || r->s[r->pos++]!=':') return -1;
            }
            if(dsj_value(r,depth+1)<0) return -1;
            ++t->children; dsj_space(r); if(r->pos>=r->length) return -1;
            char c=r->s[r->pos++]; if(c==end) break; if(c!=',') return -1;
        }
    } else if(kind=='"') {
        int closed=0;
        while(r->pos<r->length) {
            unsigned char c=(unsigned char)r->s[r->pos++];
            if(c=='"') { closed=1; break; }
            if(c<32) return -1;
            if(c=='\\') {
                if(r->pos>=r->length) return -1;
                char e=r->s[r->pos++];
                if(e=='u') { for(int i=0;i<4;++i) { if(r->pos>=r->length) return -1; char h=r->s[r->pos++]; if(!((h>='0'&&h<='9')||(h>='a'&&h<='f')||(h>='A'&&h<='F'))) return -1; } }
                else if(!strchr("\"\\/bfnrt",e)) return -1;
            }
        }
        if(!closed) return -1;
    } else {
        while(r->pos<r->length && !strchr(",]} \n\r\t",r->s[r->pos])) ++r->pos;
        int n=r->pos-t->start;
        if(kind=='t' || kind=='f' || kind=='n') {
            const char *word=kind=='t'?"true":kind=='f'?"false":"null";
            if(n!=(int)strlen(word) || memcmp(r->s+t->start,word,(unsigned)n)) return -1;
        } else {
            // Remote Start only needs integer timestamps, ports and dimensions.
            int p=t->start; if(r->s[p]=='-') ++p;
            if(p>=r->pos) return -1;
            for(;p<r->pos;++p) if(r->s[p]<'0'||r->s[p]>'9') return -1;
        }
    }
    t->end=r->pos; t->next=r->count; return at;
}
static inline int dsj_parse(dsj_reader *r,const char *s,int n,dsj_token *tokens,int capacity) {
    *r=(dsj_reader){s,n,0,0,capacity,tokens};
    if(dsj_value(r,0)<0) return 0;
    dsj_space(r); return r->pos==n;
}
static inline int dsj_is(const dsj_reader *r,int at,const char *word) {
    return at>=0 && at<r->count && r->tokens[at].end-r->tokens[at].start==(int)strlen(word) && !memcmp(r->s+r->tokens[at].start,word,strlen(word));
}
static inline int dsj_get(const dsj_reader *r,int object,const char *key) {
    if(object<0 || object>=r->count || r->tokens[object].type!='{') return -1;
    for(int i=object+1;i<r->tokens[object].next;) {
        const dsj_token *t=&r->tokens[i]; int value=t->next;
        if(value>=r->count) return -1;
        if(t->type=='"' && t->end-t->start==(int)strlen(key)+2 && !memcmp(r->s+t->start+1,key,strlen(key))) return value;
        i=r->tokens[value].next;
    }
    return -1;
}
static inline int dsj_hex(char c) { return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c-'A'+10; }
static inline int dsj_string(const dsj_reader *r,int at,char *out,unsigned cap) {
    if(at<0 || at>=r->count || r->tokens[at].type!='"' || !cap) { if(cap) *out=0; return 0; }
    unsigned n=0;
    for(int p=r->tokens[at].start+1;p<r->tokens[at].end-1;) {
        unsigned char c=(unsigned char)r->s[p++];
        if(c=='\\') {
            c=(unsigned char)r->s[p++];
            if(c=='u') {
                unsigned code=0; for(int i=0;i<4;++i) code=(code<<4)|(unsigned)dsj_hex(r->s[p++]);
                unsigned char b[3]; int count=0;
                if(code<128) b[count++]=(unsigned char)code;
                else if(code<2048) { b[count++]=(unsigned char)(192|(code>>6)); b[count++]=(unsigned char)(128|(code&63)); }
                else { b[count++]=(unsigned char)(224|(code>>12)); b[count++]=(unsigned char)(128|((code>>6)&63)); b[count++]=(unsigned char)(128|(code&63)); }
                for(int i=0;i<count;++i) if(n+1<cap) out[n++]=(char)b[i];
                continue;
            }
            if(c=='n'||c=='r'||c=='t'||c=='b'||c=='f') c=' ';
        }
        if(n+1<cap && c) out[n++]=(char)c;
    }
    out[n]=0; return 1;
}
static inline int64_t dsj_integer(const dsj_reader *r,int at,int64_t fallback) {
    if(at<0 || at>=r->count) return fallback;
    const dsj_token *t=&r->tokens[at]; int p=t->start,negative=r->s[p]=='-'; if(negative) ++p;
    uint64_t n=0; if(p>=t->end) return fallback;
    for(;p<t->end;++p) { char c=r->s[p]; if(c<'0'||c>'9'||n>922337203685477580u) return fallback; n=n*10+(unsigned)(c-'0'); if(n>INT64_MAX) return fallback; }
    return negative?-(int64_t)n:(int64_t)n;
}
static inline int dsj_quote(char *out,unsigned cap,const char *s) {
    unsigned n=0; if(cap<3) return 0; out[n++]='"';
    while(*s) { unsigned char c=(unsigned char)*s++; if(c<32) return 0; if(c=='"'||c=='\\') { if(n+3>=cap) return 0; out[n++]='\\'; } if(n+2>=cap) return 0; out[n++]=(char)c; }
    out[n++]='"'; out[n]=0; return (int)n;
}
