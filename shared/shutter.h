#pragma once
#include "shared/support.h"

// 250 is a manual INI override. Keep the spinner on Long without
// letting its initial binding write the preset back over the override.
static inline int shutter_index(int stored){return stored==250?2:stored;}
static volatile float *shutter_factor;
static void shutter_set(int index){
    static const float factors[]={0.5f,1.f,2.f};
    if(shutter_factor)*shutter_factor=index==250?2.5f:factors[(unsigned)index<3?index:1];
}

// The two vinsertps instructions preceding the store assemble z and w.
// Multiply only z, store the vector, then replay the z insert to restore
// xmm0. All instructions preserve flags for the following conditional branch.
static inline int shutter_install(unsigned char *site,const unsigned char *signature,unsigned size,int index){
    unsigned char original[29],jump[9]={0xe9,0,0,0,0,0x90,0x90,0x90,0x90};
    if(!memory_read(site-20,original,size+20) || !memory_equal(original,signature,size+20))return 0;
    unsigned char *code=NULL;
    uintptr_t start=((uintptr_t)site+0xffff)&~(uintptr_t)0xffff;
    for(uintptr_t offset=0;offset<0x70000000;offset+=0x10000){
        code=VirtualAlloc((void *)(start+offset),8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        if(code)break;
    }
    if(!code)return 0;
    float *scale=(float *)(code+4096);
    scale[0]=scale[1]=scale[2]=scale[3]=1.f;
    static const unsigned char multiply[]={0xc5,0xf8,0x59,0x05,0xf8,0x0f,0,0};
    memory_copy(code,multiply,8);
    memory_copy(code+8,original+20,size);
    memory_copy(code+8+size,original,10);
    code[18+size]=0xe9;
    int32_t back=(int32_t)((uintptr_t)(site+size)-(uintptr_t)(code+23+size));
    int32_t forward=(int32_t)((uintptr_t)code-(uintptr_t)(site+5));
    memory_copy(code+19+size,&back,4);
    memory_copy(jump+1,&forward,4);
    DWORD old;
    if(!VirtualProtect(code,4096,PAGE_EXECUTE_READ,&old) ||
       !VirtualProtect(site,size,PAGE_EXECUTE_READWRITE,&old)){
        VirtualFree(code,0,MEM_RELEASE);
        return 0;
    }
    shutter_factor=scale+2;
    shutter_set(index);
    FlushInstructionCache(GetCurrentProcess(),code,23+size);
    memory_copy(site,jump,size);
    VirtualProtect(site,size,old,&old);
    FlushInstructionCache(GetCurrentProcess(),site,size);
    return 1;
}
