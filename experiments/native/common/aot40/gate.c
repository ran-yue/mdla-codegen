/* AOT33 paired static-weight gate. Ordinary app, no raw device access. Fixed bounded tensors only. */
#ifdef __ANDROID__
#include "jni.h"
#include <stddef.h>
struct ts {long sec,nsec;}; extern int clock_gettime(int,struct ts*); extern int memcmp(const void*,const void*,size_t);
typedef unsigned int u32; typedef unsigned char u8; typedef unsigned short u16; typedef int i32; typedef __UINT64_TYPE__ u64;
typedef struct FILE FILE;
extern FILE *fopen(const char*,const char*); extern int fclose(FILE*),fflush(FILE*),fprintf(FILE*,const char*,...),fseek(FILE*,long,int),snprintf(char*,size_t,const char*,...); extern long ftell(FILE*); extern size_t fread(void*,size_t,size_t,FILE*),fwrite(const void*,size_t,size_t,FILE*); extern void *malloc(size_t),*calloc(size_t,size_t),*memset(void*,int,size_t),*memcpy(void*,const void*,size_t); extern void free(void*); extern int strcmp(const char*,const char*); extern void *dlopen(const char*,int),*dlsym(void*,const char*); extern int dlclose(void*); extern char *dlerror(void);
#else
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <time.h>
typedef uint32_t u32; typedef uint8_t u8; typedef uint16_t u16; typedef int32_t i32; typedef uint64_t u64;
#endif
#ifndef NULL
#define NULL ((void*)0)
#endif
extern double erfc(double);
typedef _Float16 Half; typedef void *H; typedef _Bool Bool;
typedef struct {i32 type;u32 rank;const u32 *dims;float scale;i32 zp;} Op;
typedef struct {u32 width,height,layers,format;u64 usage;u32 stride,rfu0;u64 rfu1;} AHBDesc;
_Static_assert(sizeof(Op)==24,"operand ABI"); _Static_assert(sizeof(AHBDesc)==40,"AHB ABI");

#define MAXFILE (128u*1024*1024)
typedef struct {H lib,android,device;
 int (*version)(u8*),(*count)(u32*),(*deviceAt)(u32,H*),(*deviceName)(H,const char**);
 int (*model)(H*),(*operand)(H,const Op*),(*value)(H,i32,const void*,size_t),(*op)(H,i32,u32,const u32*,u32,const u32*),(*io)(H,u32,const u32*,u32,const u32*),(*finish)(H),(*support)(H,const H*,u32,Bool*); void (*modelFree)(H);
 int (*optstring)(H,const char*);
 int (*compile)(H,const H*,u32,H*),(*compileDefault)(H,H*),(*pref)(H,i32),(*compileFinish)(H),(*size)(H,size_t*),(*store)(H,void*,size_t),(*restore)(H*,H*,const void*,size_t); void (*compileFree)(H);
 int (*extOperand)(H,const char*,u16,i32*),(*extOp)(H,const char*,u16,i32*);
 int (*exec)(H,H*),(*input)(H,i32,const Op*,const void*,size_t),(*output)(H,i32,const Op*,void*,size_t),(*compute)(H); void (*execFree)(H);
 int (*inSize)(H,i32,size_t*),(*outSize)(H,i32,size_t*),(*inDims)(H,i32,u32*),(*outDims)(H,i32,u32*);
 int (*memory)(H,H*),(*inMem)(H,i32,const Op*,H,size_t,size_t),(*outMem)(H,i32,const Op*,H,size_t,size_t);void (*memFree)(H);
 int (*ahbAlloc)(const AHBDesc*,H*),(*ahbLock)(H,u64,i32,const void*,void**),(*ahbUnlock)(H,i32*);void (*ahbRelease)(H);
} Api;
static FILE *gate_log;

#define LOG(...) do {fprintf(gate_log,__VA_ARGS__);fflush(gate_log);}while(0)
#define TRY(x) do{int e_=(x);LOG("API %s rc=%d\n",#x,e_);if(e_)goto done;}while(0)
#define NEED(x) do{if(!(x)){LOG("REJECT %s\n",#x);goto done;}}while(0)
#define LOAD(field,sym) do{*(void**)(&a->field)=dlsym(a->lib,sym);NEED(a->field);}while(0)
#define ALOAD(field,sym) do{*(void**)(&a->field)=dlsym(a->android,sym);NEED(a->field);}while(0)
static __attribute__((unused)) int openapi(Api*a,const char*lib,int raw){int rc=1; a->lib=dlopen(lib,2);if(!a->lib){LOG("DLOPEN %s\n",dlerror());goto done;}
 LOAD(version,"Neuron_getVersion");LOAD(count,"Neuron_getDeviceCount");LOAD(deviceAt,"Neuron_getDevice");LOAD(deviceName,"NeuronDevice_getName");LOAD(model,"NeuronModel_create");LOAD(modelFree,"NeuronModel_free");LOAD(operand,"NeuronModel_addOperand");LOAD(value,"NeuronModel_setOperandValue");LOAD(op,"NeuronModel_addOperation");LOAD(io,"NeuronModel_identifyInputsAndOutputs");LOAD(finish,"NeuronModel_finish");LOAD(support,"NeuronModel_getSupportedOperationsForDevices");LOAD(compile,"NeuronCompilation_createForDevices");LOAD(pref,"NeuronCompilation_setPreference");LOAD(compileFinish,"NeuronCompilation_finish");LOAD(compileFree,"NeuronCompilation_free");LOAD(size,"NeuronCompilation_getCompiledNetworkSize");LOAD(store,"NeuronCompilation_storeCompiledNetwork");LOAD(restore,"NeuronModel_restoreFromCompiledNetwork");LOAD(exec,"NeuronExecution_create");LOAD(execFree,"NeuronExecution_free");LOAD(input,"NeuronExecution_setInput");LOAD(output,"NeuronExecution_setOutput");LOAD(compute,"NeuronExecution_compute");
 u8 v[16]={0};u32 n=0;TRY(a->version(v));LOG("VERSION %u.%u.%u\n",v[0],v[1],v[2]);NEED(v[0]==7&&v[1]==3&&v[2]==2);TRY(a->count(&n));NEED(n<=64);for(u32 i=0;i<n;i++){H d=0;const char*s=0;TRY(a->deviceAt(i,&d));TRY(a->deviceName(d,&s));LOG("DEVICE %u %s\n",i,s?s:"null");if(s&&!strcmp(s,"mtk-mdla"))a->device=d;}NEED(a->device);LOG("SELECT mtk-mdla\n");
 if(raw){LOAD(compileDefault,"NeuronCompilation_create");LOAD(extOperand,"NeuronModel_getExtensionOperandType");LOAD(extOp,"NeuronModel_getExtensionOperationType");LOAD(inSize,"NeuronCompilation_getInputPaddedSize");LOAD(outSize,"NeuronCompilation_getOutputPaddedSize");LOAD(inDims,"NeuronCompilation_getInputPaddedDimensions");LOAD(outDims,"NeuronCompilation_getOutputPaddedDimensions");LOAD(memory,"NeuronMemory_createFromAHardwareBuffer");LOAD(memFree,"NeuronMemory_free");LOAD(inMem,"NeuronExecution_setInputFromMemory");LOAD(outMem,"NeuronExecution_setOutputFromMemory");a->android=dlopen("libandroid.so",2);NEED(a->android);ALOAD(ahbAlloc,"AHardwareBuffer_allocate");ALOAD(ahbLock,"AHardwareBuffer_lock");ALOAD(ahbUnlock,"AHardwareBuffer_unlock");ALOAD(ahbRelease,"AHardwareBuffer_release");}
 *(void**)(&a->optstring)=dlsym(a->lib,"NeuronCompilation_setOptimizationString");
 rc=0;done:return rc;}
static int path(char*p,const char*d,const char*n){int r=snprintf(p,1024,"%s/%s",d,n);return r>0&&r<1024;}
static __attribute__((unused)) u8* readfile(const char*d,const char*n,size_t*sz){char p[1024];FILE*f=0;u8*b=0;long l;if(!path(p,d,n)||(f=fopen(p,"rb"))==0)return 0;if(fseek(f,0,2)|| (l=ftell(f))<=0 ||l>MAXFILE||fseek(f,0,0))goto fail;b=malloc((size_t)l);if(!b||fread(b,1,(size_t)l,f)!=(size_t)l)goto fail;*sz=(size_t)l;fclose(f);return b;fail:free(b);fclose(f);return 0;}
static int writefile(const char*d,const char*n,const void*b,size_t s){char p[1024];if(!path(p,d,n))return 1;FILE*f=fopen(p,"wb");if(!f)return 1;int rc=fwrite(b,1,s,f)!=s;return fclose(f)||rc;}
static int save(Api*a,H c,const char*d,const char*n){size_t s=0;u8*b=0;int rc=1;TRY(a->size(c,&s));NEED(s&&s<=MAXFILE);b=malloc(s);NEED(b);TRY(a->store(c,b,s));NEED(!writefile(d,n,b,s));LOG("SAVED %s bytes=%zu\n",n,s);rc=0;done:free(b);return rc;}
static u64 now(void){
#ifdef __ANDROID__
 struct ts t;if(clock_gettime(1,&t))return 0;return (u64)t.sec*1000000000u+(u64)t.nsec;
#else
 struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (u64)t.tv_sec*1000000000u+(u64)t.tv_nsec;
#endif
}
static int add(Api*a,H m,i32 type,u32 rank,const u32*d){Op o={type,rank,d,0,0};return a->operand(m,&o);}
static __attribute__((unused)) int constant(Api*a,H m,u32*next,i32 type,u32 rank,const u32*d,const void*v,size_t n,u32*out){*out=(*next)++;int rc=add(a,m,type,rank,d);return rc?rc:a->value(m,*out,v,n);}
static __attribute__((unused)) int tensorop(Api*a,H m,u32*next,i32 kind,u32 ni,const u32*in,const u32*d,u32*out){*out=(*next)++;int rc=add(a,m,8,3,d);return rc?rc:a->op(m,kind,ni,in,1,out);}


#include "graph38.h"
