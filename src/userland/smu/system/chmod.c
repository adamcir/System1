#include "permutil.h"
static int mode_parse(const char* s,unsigned old,unsigned*out){
    unsigned n=0,v=0,who=0,bits=0,mask=0;
    char op;
    const char*p=s;
    if(*p>='0'&&*p<='7'){
        for(;*p;++p){if(*p<'0'||*p>'7'||++n>4u)return -1;v=v*8u+(unsigned)(*p-'0');}
        if(v>0777u)return -1;*out=v;return 0;
    }
    while(*p=='u'||*p=='g'||*p=='o'||*p=='a'){
        if(*p=='u')who|=4u;else if(*p=='g')who|=2u;else if(*p=='o')who|=1u;else who=7u;
        ++p;
    }
    if(!who)who=7u;
    op=*p;if(op!='+'&&op!='-'&&op!='=')return -1;++p;
    while(*p){
        if(*p=='r')bits|=4u;else if(*p=='w')bits|=2u;else if(*p=='x')bits|=1u;else return -1;
        ++p;
    }
    if(who&4u){v|=bits<<6;mask|=0700u;}
    if(who&2u){v|=bits<<3;mask|=0070u;}
    if(who&1u){v|=bits;mask|=0007u;}
    *out=op=='+'?old|v:op=='-'?old&~v:(old&~mask)|v;
    return 0;
}
int main(int argc,char**argv){
    unsigned mode;system1_file_perm_t v;int i,failed=0;
    if(argc<3){u_err("usage: chmod MODE path... (e.g. 750, u+x, g+w, o-r)\n");return 2;}
    for(i=2;i<argc;++i){
        if(file_perm(argv[i],&v)<0||mode_parse(argv[1],v.mode,&mode)<0||file_chmod(argv[i],mode)<0){
            u_err("chmod: invalid mode, denied or unable to save: ");u_err(argv[i]);u_err("\n");failed=1;
        }
    }
    return failed;
}
