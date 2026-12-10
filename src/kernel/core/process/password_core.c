#include "password_core.h"

typedef struct { uint32_t h[8], used, bytes; uint8_t block[64]; } sha_t;
static const uint32_t k[64] = {
  0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
  0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
  0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
  0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
  0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
  0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
  0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
  0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
void password_wipe(void* data, uint32_t len) {
    volatile uint8_t* p = (volatile uint8_t*)data;
    while (len--) *p++ = 0u;
}
static uint32_t ror(uint32_t x, unsigned n) { return (x >> n) | (x << (32u-n)); }
static void transform(sha_t* s) {
    uint32_t w[64], a,b,c,d,e,f,g,h,t1,t2,i;
    for(i=0;i<16;++i) {
        const uint8_t* p=s->block+4*i;
        w[i]=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
    }
    for(;i<64;++i) {
        uint32_t x=w[i-15],y=w[i-2];
        w[i]=w[i-16]+(ror(x,7)^ror(x,18)^(x>>3))+w[i-7]+(ror(y,17)^ror(y,19)^(y>>10));
    }
    a=s->h[0];b=s->h[1];c=s->h[2];d=s->h[3];e=s->h[4];f=s->h[5];g=s->h[6];h=s->h[7];
    for(i=0;i<64;++i) {
        t1=h+(ror(e,6)^ror(e,11)^ror(e,25))+((e&f)^(~e&g))+k[i]+w[i];
        t2=(ror(a,2)^ror(a,13)^ror(a,22))+((a&b)^(a&c)^(b&c));
        h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
    }
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;
    s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
    password_wipe(w,sizeof(w));
}
static void init(sha_t* s) {
    static const uint32_t iv[8]={0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    unsigned i; for(i=0;i<8;++i)s->h[i]=iv[i]; s->bytes=s->used=0;
}
static void update(sha_t* s,const void* data,uint32_t n) {
    const uint8_t* p=data; s->bytes+=n;
    while(n--) { s->block[s->used++]=*p++; if(s->used==64){transform(s);s->used=0;} }
}
static void final(sha_t* s,uint8_t out[32]) {
    uint32_t lo=s->bytes<<3,hi=s->bytes>>29,i;
    s->block[s->used++]=0x80;
    if(s->used>56){while(s->used<64)s->block[s->used++]=0;transform(s);s->used=0;}
    while(s->used<56)s->block[s->used++]=0;
    for(i=0;i<4;++i){s->block[56+i]=(uint8_t)(hi>>(24-8*i));s->block[60+i]=(uint8_t)(lo>>(24-8*i));}
    transform(s);
    for(i=0;i<32;++i)out[i]=(uint8_t)(s->h[i/4]>>(24-8*(i%4)));
    password_wipe(s,sizeof(*s));
}
void password_sha256(const void* data,uint32_t len,uint8_t out[32]) {
    sha_t s; init(&s); update(&s,data,len); final(&s,out);
}
static void hmac(const sha_t* inner,const sha_t* outer,const void* p,uint32_t n,uint8_t out[32]) {
    sha_t s=*inner; uint8_t mid[32];
    update(&s,p,n);final(&s,mid);s=*outer;update(&s,mid,32);final(&s,out);
    password_wipe(mid,sizeof(mid));
}
void password_pbkdf2(const char* password,uint32_t len,const uint8_t salt[16],uint32_t rounds,uint8_t out[32]) {
    uint8_t key[64],pad[64],msg[20],u[32]; sha_t inner,outer; uint32_t i,j;
    for(i=0;i<64;++i)key[i]=0;
    if(len>64)password_sha256(password,len,key);
    else for(i=0;i<len;++i)key[i]=(uint8_t)password[i];
    for(i=0;i<64;++i)pad[i]=key[i]^0x36u;
    init(&inner);update(&inner,pad,64);
    for(i=0;i<64;++i)pad[i]=key[i]^0x5cu;
    init(&outer);update(&outer,pad,64);
    for(i=0;i<16;++i)msg[i]=salt[i];
    msg[16]=msg[17]=msg[18]=0;msg[19]=1;
    hmac(&inner,&outer,msg,20,u);
    for(i=0;i<32;++i)out[i]=u[i];
    for(i=1;i<rounds;++i){hmac(&inner,&outer,u,32,u);for(j=0;j<32;++j)out[j]^=u[j];}
    password_wipe(key,sizeof(key));password_wipe(pad,sizeof(pad));
    password_wipe(u,sizeof(u));password_wipe(&inner,sizeof(inner));password_wipe(&outer,sizeof(outer));
}
