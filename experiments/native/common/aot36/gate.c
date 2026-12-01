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
static u32 M=32,C=64,F=256;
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
static int openapi(Api*a,const char*lib,int raw){int rc=1; a->lib=dlopen(lib,2);if(!a->lib){LOG("DLOPEN %s\n",dlerror());goto done;}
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
static int constant(Api*a,H m,u32*next,i32 type,u32 rank,const u32*d,const void*v,size_t n,u32*out){*out=(*next)++;int rc=add(a,m,type,rank,d);return rc?rc:a->value(m,*out,v,n);}
static __attribute__((unused)) int tensorop(Api*a,H m,u32*next,i32 kind,u32 ni,const u32*in,const u32*d,u32*out){*out=(*next)++;int rc=add(a,m,8,3,d);return rc?rc:a->op(m,kind,ni,in,1,out);}

/* WAI topology, original FP16 weights and biases. Explicit FP16 boundaries.
   No guessed opcodes, no device address changes. */
typedef struct {H m,c;int dynamic;u32 in,out;const Half*w;char tag[64];} Linear;
typedef struct {H h,mem;size_t n;} Buf;
static int finite_half(Half v){u16 u;memcpy(&u,&v,2);return (u&0x7c00)!=0x7c00;}
static size_t bytes(u32 a,u32 b){return (size_t)a*b*2;}
static void input_fill(Half*x,int sample){for(u32 r=0;r<M;r++)for(u32 j=0;j<C;j++)x[(size_t)r*C+j]=(Half)((int)(((r%8)*11+j*5+(j>>4)*3+(u32)sample*7)%33)-16)/32;}
static Half* make_lut(void){Half*l=malloc(65536*2);if(!l)return 0;for(u32 i=0;i<65536;i++){u16 v=(u16)i;Half h;memcpy(&h,&v,2);double a=(double)h;l[i]=finite_half(h)?(Half)(0.5*a*erfc(-a*0.70710678118654752440)):h;}return l;}
static int bridge(Half*u,const Half*b,const Half*lut){
 /* Compact [M,2F] into its prefix [M,F], forward rows. The output never
    overwrites any unread gate or value element; original bias retained. */
 for(u32 r=0;r<M;r++){for(u32 j=0;j<F;j++){
  size_t i=(size_t)r*2*F+j;
  Half v=(Half)((float)u[i]+(float)b[j]),g=(Half)((float)u[i+F]+(float)b[j+F]);u16 bits;
  if(!finite_half(v)||!finite_half(g))return 1;memcpy(&bits,&g,2);
  Half y=(Half)((float)v*(float)lut[bits]);if(!finite_half(y))return 1;u[(size_t)r*F+j]=y;
 }}
 return 0;
}
static int add_bias(Half*y,const Half*b){for(u32 r=0;r<M;r++)for(u32 j=0;j<C;j++){size_t i=(size_t)r*C+j;y[i]=(Half)((float)y[i]+(float)b[j]);if(!finite_half(y[i]))return 1;}return 0;}
#include "bridge36.h"
static void free_linear(Api*a,Linear*l){if(l->c)a->compileFree(l->c);if(l->m)a->modelFree(l->m);l->c=l->m=0;}
static int prepare_linear(Api*a,Linear*l,const char*d,const char*tag,u32 in,u32 out,const Half*w,int mode){
 int rc=1;u32 xd[]={1,M,in},wd[]={1,out,in},yd[]={1,M,out},next=2,no,yes,y,ins[]={0,1};u8 b0=0,b1=1;Bool sup=0;char n[80];
 l->in=in;l->out=out;l->w=w;l->dynamic=mode==2;snprintf(l->tag,sizeof l->tag,"%s",tag);
 TRY(a->model(&l->m));NEED(l->m);TRY(add(a,l->m,8,3,xd));TRY(add(a,l->m,8,3,wd));if(!l->dynamic)TRY(a->value(l->m,1,w,bytes(in,out)));
 TRY(constant(a,l->m,&next,6,0,0,&b0,1,&no));TRY(constant(a,l->m,&next,6,0,0,&b1,1,&yes));
 u32 ii[]={0,1,no,yes};TRY(tensorop(a,l->m,&next,102,4,ii,yd,&y));TRY(a->io(l->m,l->dynamic?2:1,ins,1,&y));TRY(a->finish(l->m));TRY(a->support(l->m,&a->device,1,&sup));if(!sup){LOG("UNSUPPORTED %s\n",tag);rc=2;goto done;}
 TRY(a->compile(l->m,&a->device,1,&l->c));NEED(l->c);TRY(a->pref(l->c,1));
 if(mode==1){int e=a->optstring?a->optstring(l->c,"--mdla-no-wt-early-start"):-1;LOG("OPTION %s rc=%d\n",tag,e);if(e){rc=2;goto done;}}
 {u64 t=now();int e=a->compileFinish(l->c);u64 z=now();LOG("COMPILE %s rc=%d ns=%llu\n",tag,e,(unsigned long long)(z-t));if(e){rc=2;goto done;}}
 snprintf(n,sizeof n,"%s.cache",tag);NEED(!save(a,l->c,d,n));LOG("PREPARED %s\n",tag);return 0;
 done:free_linear(a,l);return rc;
}
#define QUIET(x) do{int e_=(x);if(e_){LOG("EXEC_API %s rc=%d\n",#x,e_);goto done;}}while(0)
static int call_linear(Api*a,Linear*l,const Half*x,Half*y,u64*t){
 int rc=1;H e=0;u64 b=now();QUIET(a->exec(l->c,&e));NEED(e);QUIET(a->input(e,0,0,x,bytes(M,l->in)));if(l->dynamic)QUIET(a->input(e,1,0,l->w,bytes(l->in,l->out)));QUIET(a->output(e,0,0,y,bytes(M,l->out)));u64 s=now();int ce=a->compute(e);u64 z=now();NEED(!ce&&b<=s&&z>s);*t=z-s;rc=0;
 done:if(e)a->execFree(e);return rc;
}
static int prepare_raw(Api*a,Linear*l,const char*d,const char*tag,u32 in,u32 out){
 int rc=1;char n[80];size_t sz=0;i32 ot=0,op=0;u32 ii[]={0,1},oo=2;Op fake={3,0,0,0,0};
 snprintf(n,sizeof n,"%s-bound.dla",tag);u8*b=readfile(d,n,&sz);NEED(b&&sz>bytes(in,out)&&sz<=MAXFILE);l->in=in;l->out=out;l->dynamic=0;snprintf(l->tag,sizeof l->tag,"%s",tag);
 TRY(a->model(&l->m));NEED(l->m);TRY(a->operand(l->m,&fake));TRY(a->extOperand(l->m,"com.mediatek.compiled_network",0x100,&ot));TRY(add(a,l->m,ot,0,0));TRY(a->value(l->m,1,b,sz));TRY(a->operand(l->m,&fake));TRY(a->extOp(l->m,"com.mediatek.compiled_network",0,&op));TRY(a->op(l->m,op,2,ii,1,&oo));TRY(a->io(l->m,1,ii,1,&oo));TRY(a->finish(l->m));TRY(a->compile(l->m,&a->device,1,&l->c));NEED(l->c);TRY(a->pref(l->c,1));TRY(a->compileFinish(l->c));rc=0;
 done:/* keep input DLA alive until compilation destroyed on uncertain lifetime?
            Adapter setOperandValue takes copies for small constants or retains memory internally;
            AOT33 frees after execution. Here retain b via l->w until free. */
 if(rc){free_linear(a,l);free(b);}else l->w=(const Half*)b;return rc;
}
static void free_buf(Api*a,Buf*b){if(b->mem)a->memFree(b->mem);if(b->h)a->ahbRelease(b->h);b->mem=b->h=0;}
static int raw_buf(Api*a,H c,int role,u32 ch,Buf*b){
 int rc=1;size_t n=0;u32 dims[4]={0};if(role){TRY(a->outSize(c,0,&n));TRY(a->outDims(c,0,dims));}else{TRY(a->inSize(c,0,&n));TRY(a->inDims(c,0,dims));}
 LOG("PADDED role=%d bytes=%zu dims=%u,%u,%u,%u\n",role,n,dims[0],dims[1],dims[2],dims[3]);
 NEED(n==bytes(M,ch)&&dims[0]==1&&dims[1]==1&&dims[2]==M&&dims[3]==ch&&n<=MAXFILE);AHBDesc desc={(u32)n,1,1,0x21,0x33,0,0,0};TRY(a->ahbAlloc(&desc,&b->h));NEED(b->h);TRY(a->memory(b->h,&b->mem));NEED(b->mem);b->n=n;rc=0;
 done:if(rc)free_buf(a,b);return rc;
}
static int raw_call(Api*a,Linear*l,Buf*b,const Half*x,Half*y,u64*t){
 int rc=1,locked=-1;void*p=0;H e=0;
 QUIET(a->ahbLock(b[0].h,0x30,-1,0,&p));locked=0;NEED(p);memcpy(p,x,b[0].n);QUIET(a->ahbUnlock(b[0].h,0));locked=-1;
 QUIET(a->ahbLock(b[1].h,0x30,-1,0,&p));locked=1;NEED(p);memset(p,0xff,b[1].n);QUIET(a->ahbUnlock(b[1].h,0));locked=-1;
 QUIET(a->exec(l->c,&e));NEED(e);QUIET(a->inMem(e,0,0,b[0].mem,0,b[0].n));QUIET(a->outMem(e,0,0,b[1].mem,0,b[1].n));u64 s=now();int ce=a->compute(e);u64 z=now();NEED(!ce&&z>s);*t=z-s;a->execFree(e);e=0;
 QUIET(a->ahbLock(b[1].h,3,-1,0,&p));locked=1;NEED(p);memcpy(y,p,b[1].n);QUIET(a->ahbUnlock(b[1].h,0));locked=-1;rc=0;
 done:if(locked>=0)a->ahbUnlock(b[locked].h,0);if(e)a->execFree(e);return rc;
}
static Half* read_tensor(const char*d,const char*g,const char*s,size_t n){char name[80];size_t len=0;snprintf(name,sizeof name,"%s-%s.f16le",g,s);Half*p=(Half*)readfile(d,name,&len);if(!p||len!=n){free(p);return 0;}for(size_t i=0;i<len/2;i++)if(!finite_half(p[i])){free(p);return 0;}return p;}
static int write_witness(const char*d,const char*tag,const char*s,int sample,const Half*p,size_t n){char name[96];snprintf(name,sizeof name,"%s-%s-%d.f16le",tag,s,sample);return writefile(d,name,p,n);}

static void snapshot(const char*tag,const char*stage){
 char b[8192];FILE*f=fopen("/proc/self/status","r");if(!f){LOG("MEM %s %s unavailable\n",tag,stage);return;}
 size_t n=fread(b,1,sizeof b-1,f);fclose(f);b[n]=0;
 const char*names[]={"VmRSS:","VmHWM:","VmSize:","RssAnon:","RssFile:","RssShmem:"};size_t lens[]={6,6,7,8,8,9};
 for(size_t i=0;i<n;){size_t j=i;while(j<n&&b[j]!='\n')j++;for(int k=0;k<6;k++)if(j-i>=lens[k]&&!memcmp(b+i,names[k],lens[k]))LOG("MEM %s %s %.*s\n",tag,stage,(int)(j-i),b+i);i=j+1;}
}

static __attribute__((unused)) int run_graph(Api*a,const char*d,const char*g,int mode,int raw,int mask){
 int rc=1;Linear up={0},dn={0};Buf ub[2]={0},db[2]={0};char tag[64],ut[64],dt[64];Half*w=0,*v=0,*b=0,*c=0,*x=0,*u=0,*y=0,*lut=0,*last=0;size_t wu=bytes(2*F,C),wd=bytes(C,F),xb=bytes(M,C),ubn=bytes(M,2*F),mb=bytes(M,F);
 snprintf(tag,sizeof tag,"%s-%s",g,raw?"RAWSELECT":(mode==0?"ON":mode==1?"OFF":"DYN"));
 int um=raw?(mask&1?1:0):mode,dm=raw?(mask&2?1:0):mode;
 snprintf(ut,sizeof ut,"%s-%s-UP",g,um==0?"ON":um==1?"OFF":"DYN");snprintf(dt,sizeof dt,"%s-%s-DOWN",g,dm==0?"ON":dm==1?"OFF":"DYN");
 LOG("SCHEDULE %s up=%s down=%s\n",tag,ut,dt);snapshot(tag,"before_load");
 LOG("PLAN %s M=%u C=%u F=%u source_weight_bytes=%zu scratch_bytes=%zu\n",tag,M,C,F,wu+wd+bytes(1,2*F+C),ubn+3*xb+131072);
 /* The owner keeps original weights alive through model and compilation lifetime. */
 NEED((b=read_tensor(d,g,"up-bias",bytes(1,2*F)))&&(c=read_tensor(d,g,"down-bias",bytes(1,C))));
 if(!raw){NEED((w=read_tensor(d,g,"up-weight",wu))&&(v=read_tensor(d,g,"down-weight",wd)));int r=prepare_linear(a,&up,d,ut,C,2*F,w,mode);if(r==2){LOG("SKIP %s UP\n",tag);rc=0;goto done;}NEED(!r);r=prepare_linear(a,&dn,d,dt,F,C,v,mode);if(r==2){LOG("SKIP %s DOWN\n",tag);rc=0;goto done;}NEED(!r);}
 else{NEED(!prepare_raw(a,&up,d,ut,C,2*F));NEED(!prepare_raw(a,&dn,d,dt,F,C));NEED(!raw_buf(a,up.c,0,C,&ub[0])&&!raw_buf(a,up.c,1,2*F,&ub[1])&&!raw_buf(a,dn.c,0,F,&db[0])&&!raw_buf(a,dn.c,1,C,&db[1]));}
 snapshot(tag,"compiled_pair");
 NEED((x=malloc(xb))&&(u=malloc(ubn))&&(y=malloc(xb))&&(last=malloc(xb))&&(lut=make_lut()));
 for(int it=0;it<6;it++){
  int sample=it==1?1:0;input_fill(x,sample);u64 t0=now(),t1=0,t2=0,t3=0,t4=0,up_ns=0,dn_ns=0;
  memset(u,0xff,ubn);memset(y,0xff,xb);
  NEED(!(raw?raw_call(a,&up,ub,x,u,&up_ns):call_linear(a,&up,x,u,&up_ns)));t1=now();
  if(it<2)NEED(!write_witness(d,tag,"up",sample,u,ubn));
  NEED(!bridge(u,b,lut));t2=now();
  if(it<2)NEED(!write_witness(d,tag,"mid",sample,u,mb));
  NEED(!(raw?raw_call(a,&dn,db,u,y,&dn_ns):call_linear(a,&dn,u,y,&dn_ns)));t3=now();
  if(it<2)NEED(!write_witness(d,tag,"down",sample,y,xb));
  NEED(!add_bias(y,c));t4=now();NEED(t0<=t1&&t1<=t2&&t2<=t3&&t3<=t4);
  if(it<2){NEED(!write_witness(d,tag,"final",sample,y,xb));if(!it)memcpy(last,y,xb);}
  else {NEED(!memcmp(last,y,xb));if(it>=3)LOG("TIMING %s round=%d up_ns=%llu bridge_ns=%llu down_ns=%llu bias_ns=%llu wall_ns=%llu\n",tag,it-3,(unsigned long long)up_ns,(unsigned long long)(t2-t1),(unsigned long long)dn_ns,(unsigned long long)(t4-t3),(unsigned long long)(t4-t0));}
 }
 snapshot(tag,"after_executions");LOG("GRAPH_PASS %s\n",tag);rc=0;
 done:for(int i=0;i<2;i++){free_buf(a,&ub[i]);free_buf(a,&db[i]);}free_linear(a,&up);free_linear(a,&dn);if(raw){free((void*)up.w);free((void*)dn.w);}free(w);free(v);free(b);free(c);free(x);free(u);free(y);free(last);free(lut);snapshot(tag,"after_release");LOG("RELEASE %s rc=%d\n",tag,rc);return rc;
}
#include "pair36.h"
int gate_main(const char*d,const char*lib,int phase,int mask){
 char p[1024],n[32];snprintf(n,sizeof n,"native-%d.log",phase);if(!path(p,d,n)||(gate_log=fopen(p,"w"))==0)return 90;Api a={0};int rc=1;
 NEED((phase==7||phase==8)&&mask>=0&&mask<=3);int hi=phase==7;M=hi?4096:1024;C=hi?640:1280;F=4*C;
 NEED(!openapi(&a,lib,1));NEED(!run_pair36(&a,d,hi?"GH":"GL",mask));rc=0;
 done:LOG("PHASE_EXIT %d\n",rc);if(a.android)dlclose(a.android);if(a.lib)dlclose(a.lib);fclose(gate_log);return rc;
}
#ifdef __ANDROID__
JNIEXPORT jint JNICALL Java_com_anima_dlageglu36_ProbeActivity_runNative(JNIEnv*env,jclass cls,jstring dir,jstring lib,jint phase,jint mask){(void)cls;const char*d=(*env)->GetStringUTFChars(env,dir,0);const char*l=(*env)->GetStringUTFChars(env,lib,0);int rc=90;if(d&&l)rc=gate_main(d,l,phase,mask);if(l)(*env)->ReleaseStringUTFChars(env,lib,l);if(d)(*env)->ReleaseStringUTFChars(env,dir,d);return rc;}
#endif
