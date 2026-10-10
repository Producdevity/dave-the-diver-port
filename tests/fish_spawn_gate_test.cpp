#include "../src/runtime/managed/fish_spawn_gate.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
static unsigned permitted;
static void* expected_owner;
static void* expected_iterator;
extern "C" unsigned dave_fish_spawn_ready(void* owner,void* iterator){
 assert(owner==expected_owner && iterator==expected_iterator);
 asm volatile("movi v0.16b, #0\n movi v1.16b, #0\n mov x2, #0\n mov x3, #0" ::: "v0","v1","x2","x3");
 return permitted;
}
extern "C" unsigned fixture_call(void*,void*);
extern "C" void fixture_resume(),fixture_default(),fixture_random(),fixture_yield();
extern "C" __attribute__((visibility("hidden"))) unsigned char fixture_vectors[512];
extern "C" __attribute__((visibility("hidden"))) uintptr_t fixture_registers[2];
unsigned char fixture_vectors[512];
uintptr_t fixture_registers[2];
asm(R"ASM(
.text
.type fixture_call,%function
fixture_call:
 stp x19,x20,[sp,#-96]!
 stp d8,d9,[sp,#32]
 stp d10,d11,[sp,#48]
 stp d12,d13,[sp,#64]
 stp d14,d15,[sp,#80]
 str x30,[sp,#16]
 mov x19,x0
 mov x20,x1
 movi v0.16b, #80
 movi v1.16b, #81
 movi v2.16b, #82
 movi v3.16b, #83
 movi v4.16b, #84
 movi v5.16b, #85
 movi v6.16b, #86
 movi v7.16b, #87
 movi v8.16b, #88
 movi v9.16b, #89
 movi v10.16b, #90
 movi v11.16b, #91
 movi v12.16b, #92
 movi v13.16b, #93
 movi v14.16b, #94
 movi v15.16b, #95
 movi v16.16b, #96
 movi v17.16b, #97
 movi v18.16b, #98
 movi v19.16b, #99
 movi v20.16b, #100
 movi v21.16b, #101
 movi v22.16b, #102
 movi v23.16b, #103
 movi v24.16b, #104
 movi v25.16b, #105
 movi v26.16b, #106
 movi v27.16b, #107
 movi v28.16b, #108
 movi v29.16b, #109
 movi v30.16b, #110
 movi v31.16b, #111
 mov x2, #0x2222
 mov x3, #0x3333
 bl dave_fish_spawn_gate
 ldr x30,[sp,#16]
 ldp d8,d9,[sp,#32]
 ldp d10,d11,[sp,#48]
 ldp d12,d13,[sp,#64]
 ldp d14,d15,[sp,#80]
 ldp x19,x20,[sp],#96
 ret
fixture_resume:
 mov w0, #1
 b 1f
fixture_default:
 mov w0, #2
 b 1f
fixture_random:
 mov w0, #3
 b 1f
fixture_yield:
 mov w0, #4
 b 1f
1:
 adrp x16, fixture_registers
 add x16, x16, :lo12:fixture_registers
 stp x2,x3,[x16]
 adrp x16, fixture_vectors
 add x16, x16, :lo12:fixture_vectors
 stp q0,q1,[x16,#0]
 stp q2,q3,[x16,#32]
 stp q4,q5,[x16,#64]
 stp q6,q7,[x16,#96]
 stp q8,q9,[x16,#128]
 stp q10,q11,[x16,#160]
 stp q12,q13,[x16,#192]
 stp q14,q15,[x16,#224]
 stp q16,q17,[x16,#256]
 stp q18,q19,[x16,#288]
 stp q20,q21,[x16,#320]
 stp q22,q23,[x16,#352]
 stp q24,q25,[x16,#384]
 stp q26,q27,[x16,#416]
 stp q28,q29,[x16,#448]
 stp q30,q31,[x16,#480]
 ret
)ASM");
static void test_install(){
 const auto size=size_t(sysconf(_SC_PAGESIZE));
 auto memory=static_cast<unsigned char*>(mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
 assert(memory!=MAP_FAILED && size>=4096);
 const auto base=reinterpret_cast<uintptr_t>(memory)-0x6ce2000;
 auto code=memory+0x27c;
 const uint32_t expected[]={0xb9402268,0x7100051f,0x54000820,0x34000a08};
 assert(!dave_install_fish_spawn_gate(0) && !dave_install_fish_spawn_gate(UINTPTR_MAX));
 assert(!dave_install_fish_spawn_gate(base+1));
 for(unsigned i=0;i<4;i++){
  memcpy(code,expected,sizeof expected);
  reinterpret_cast<uint32_t*>(code)[i]^=1;
  unsigned char before[16];memcpy(before,code,sizeof before);
  assert(!dave_install_fish_spawn_gate(base));
  assert(!memcmp(code,before,sizeof before));
  assert(!dave_fish_spawn_resume && !dave_fish_spawn_default && !dave_fish_spawn_random && !dave_fish_spawn_yield);
 }
 memcpy(code,expected,sizeof expected);
 assert(!mprotect(memory,size,PROT_READ|PROT_EXEC));
 assert(dave_install_fish_spawn_gate(base));
 const uint32_t jump[]={0x58000050,0xd61f0200};
 assert(!memcmp(code,jump,sizeof jump));
 uintptr_t destination;memcpy(&destination,code+8,sizeof destination);
 assert(destination==reinterpret_cast<uintptr_t>(dave_fish_spawn_gate));
 assert(dave_fish_spawn_resume==base+0x6ce228c && dave_fish_spawn_random==base+0x6ce2388);
 assert(dave_fish_spawn_default==base+0x6ce23c8 && dave_fish_spawn_yield==base+0x6ce2258);
 assert(!dave_install_fish_spawn_gate(base));
 auto maps=fopen("/proc/self/maps","r");assert(maps);bool protected_code=false;char line[256];
 while(fgets(line,sizeof line,maps)){
  unsigned long low,high;char permissions[5];
  if(sscanf(line,"%lx-%lx %4s",&low,&high,permissions)==3 && reinterpret_cast<uintptr_t>(code)>=low && reinterpret_cast<uintptr_t>(code)<high){
   assert(!strcmp(permissions,"r-xp"));protected_code=true;
  }
 }
 fclose(maps);assert(protected_code);assert(!munmap(memory,size));
}
int main(){
 test_install();
 alignas(16) unsigned char owner[64]{}, iterator[64]{};
 expected_owner=owner;expected_iterator=iterator;
 dave_fish_spawn_resume=reinterpret_cast<uintptr_t>(fixture_resume);
 dave_fish_spawn_default=reinterpret_cast<uintptr_t>(fixture_default);
 dave_fish_spawn_random=reinterpret_cast<uintptr_t>(fixture_random);
 dave_fish_spawn_yield=reinterpret_cast<uintptr_t>(fixture_yield);
 for(int pass=0;pass<100;pass++)for(int kind=0;kind<4;kind++)for(unsigned ready=0;ready<2;ready++){
  memcpy(owner+32,&kind,4);unsigned char before_owner[64],before_iterator[64];memcpy(before_owner,owner,64);memcpy(before_iterator,iterator,64);permitted=ready;
  assert(fixture_call(owner,iterator)==(!ready?4:kind==0?2:kind==1?3:1));
  assert(!memcmp(owner,before_owner,64) && !memcmp(iterator,before_iterator,64));
  assert(fixture_registers[0]==0x2222 && fixture_registers[1]==0x3333);
  for(unsigned v=0;v<32;v++)for(unsigned b=0;b<16;b++)assert(fixture_vectors[v*16+b]==80+v);
 }
 puts("ARM coroutine gate PASS: checked installation, original branches, owner/iterator, vector registers");
}
