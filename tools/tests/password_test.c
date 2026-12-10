#include "password_core.h"
static int matches(const uint8_t* v,const char* hex) {
    unsigned i;const char* h="0123456789abcdef";
    for(i=0;i<32;++i)if(h[v[i]>>4]!=hex[2*i]||h[v[i]&15]!=hex[2*i+1])return 0;
    return 1;
}
int main(void) {
    uint8_t salt[16],hash[32];unsigned i;
    for(i=0;i<16;++i)salt[i]=(uint8_t)i;
    password_sha256("abc",3,hash);
    if(!matches(hash,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"))return 1;
    password_pbkdf2("password",8,salt,1,hash);
    if(!matches(hash,"e1b08f92be8174d9f442d95d89aa4ccdc311231a4d70d0b854d1548de8fabdfd"))return 2;
    password_pbkdf2("password",8,salt,2,hash);
    if(!matches(hash,"a0ffd34292e4e7d519ee0f25124e0c5b9481d88be40f4662eb6cb4b9e43f9f41"))return 3;
    password_pbkdf2("password",8,salt,4096,hash);
    if(!matches(hash,"91700e3c494e10071700866601efd486e43765fa8b42b9a129203386a5ca509b"))return 4;
    password_pbkdf2("password",8,salt,600000,hash);
    if(!matches(hash,"3bc37118e625093e9b79ed08930ea7af7389591233fdd92dddf369371e60dbc0"))return 5;
    password_wipe(hash,sizeof(hash));
    for(i=0;i<sizeof(hash);++i)if(hash[i])return 6;
    return 0;
}
