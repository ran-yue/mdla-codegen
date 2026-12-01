/* The host proves full identity of both DLA payloads. Java checks both hashes
   again before native entry. This runner binds only the GH padded IO profile. */
enum { GH_ROWS=4096, GH_CHANNELS=640, GH_FEATURES=2560, PAIR_SAMPLE_COUNT=2 };
typedef struct { H model, compilation; u8 *payload; } PairPlan40;
typedef struct { H handle, memory; size_t bytes; } PairBuffer40;

static void free_pair_plan40(Api *a, PairPlan40 *p) {
 if(p->compilation) a->compileFree(p->compilation);
 if(p->model) a->modelFree(p->model);
 free(p->payload);
}
static void free_pair_buffer40(Api *a, PairBuffer40 *b) {
 if(b->memory) a->memFree(b->memory);
 if(b->handle) a->ahbRelease(b->handle);
}
static int prepare_pair40(Api *a, const char *dir, const char *name, PairPlan40 *p) {
 int rc=1;
 size_t size=0;
 i32 data_type=0, op_type=0;
 const u32 op_inputs[]={0,1,2}, output=3;
 const Op fake={3,0,0,0,0};
 const char *extension="com.mediatek.compiled_network";
 NEED((p->payload=readfile(dir,name,&size)));
 TRY(a->model(&p->model));
 NEED(p->model);
 TRY(a->operand(p->model,&fake));
 TRY(a->operand(p->model,&fake));
 TRY(a->extOperand(p->model,extension,0x0100,&data_type));
 TRY(add(a,p->model,data_type,0,0));
 TRY(a->value(p->model,2,p->payload,size));
 TRY(a->operand(p->model,&fake));
 TRY(a->extOp(p->model,extension,0,&op_type));
 TRY(a->op(p->model,op_type,3,op_inputs,1,&output));
 TRY(a->io(p->model,2,op_inputs,1,&output));
 TRY(a->finish(p->model));
 TRY(a->compile(p->model,&a->device,1,&p->compilation));
 NEED(p->compilation);
 TRY(a->pref(p->compilation,1));
 TRY(a->compileFinish(p->compilation));
 const u32 widths[]={GH_CHANNELS,GH_FEATURES,GH_CHANNELS};
 for(u32 i=0;i<3;i++){
  size_t n=0;
  u32 dims[4]={0};
  if(i<2){TRY(a->inSize(p->compilation,(i32)i,&n));TRY(a->inDims(p->compilation,(i32)i,dims));}
  else {TRY(a->outSize(p->compilation,0,&n));TRY(a->outDims(p->compilation,0,dims));}
  LOG("PAIR_PADDED %s port=%u bytes=%zu dims=%u,%u,%u,%u\n",
      name,i,n,dims[0],dims[1],dims[2],dims[3]);
  NEED(dims[0]==1 && dims[1]==1 && dims[2]==GH_ROWS && dims[3]==widths[i] &&
       n==(size_t)GH_ROWS*widths[i]*2);
 }
 rc=0;
 done:return rc;
}
static int allocate_pair_buffer40(Api *a, PairBuffer40 *b, size_t bytes) {
 int rc=1;
 const AHBDesc d={(u32)bytes,1,1,0x21,0x33,0,0,0};
 TRY(a->ahbAlloc(&d,&b->handle));
 NEED(b->handle);
 TRY(a->memory(b->handle,&b->memory));
 NEED(b->memory);
 b->bytes=bytes;
 rc=0;
 done:return rc;
}

/* AHB locks are synchronous here. On a failed unlock, end this isolated
   process rather than free a handle whose mapping state is unknown. */
__attribute__((noreturn)) extern void _exit(int);
static int transfer_pair40(Api *a, PairBuffer40 *b, void *host, int direction) {
 int rc=1;
 void *mapped=0;
 TRY(a->ahbLock(b->handle,direction==2?3:0x30,-1,0,&mapped));
 if(mapped){
  if(direction==2)memcpy(host,mapped,b->bytes);
  else if(direction==1)memcpy(mapped,host,b->bytes);
  else memset(mapped,0xff,b->bytes);
  rc=0;
 }
 if(a->ahbUnlock(b->handle,0)){
  LOG("PAIR_UNLOCK_FAILED\n");
  _exit(71);
 }
 done:return rc;
}
static int pair_call40(Api *a, const PairPlan40 *p, PairBuffer40 *b,
                       u16 *result, u64 *compute_ns, u64 *wall_ns) {
 int rc=1;
 H execution=0;
 u64 start=now();
 NEED(!transfer_pair40(a,&b[2],0,0));
 TRY(a->exec(p->compilation,&execution));
 NEED(execution);
 TRY(a->inMem(execution,0,0,b[0].memory,0,b[0].bytes));
 TRY(a->inMem(execution,1,0,b[1].memory,0,b[1].bytes));
 TRY(a->outMem(execution,0,0,b[2].memory,0,b[2].bytes));
 u64 sent=now();
 int compute_rc=a->compute(execution);
 u64 done_compute=now();
 if(compute_rc){LOG("PAIR_COMPUTE_FAILED rc=%d\n",compute_rc);goto done;}
 NEED(done_compute>=sent);
 *compute_ns=done_compute-sent;
 a->execFree(execution);
 execution=0;
 NEED(!transfer_pair40(a,&b[2],result,2));
 *wall_ns=now()-start;
 rc=0;
 done:if(execution)a->execFree(execution);return rc;
}
static size_t pair_diff40(const u16 *actual, const u16 *expected, size_t elements){
 size_t misses=0;
 for(size_t i=0;i<elements;i++){
  if(actual[i]!=expected[i] && ((actual[i]|expected[i])&0x7fffu))misses++;
 }
 return misses;
}
static int paired40(Api *a, const char *dir, const char *input_name, const char *prefix) {
 const size_t xbytes=(size_t)GH_ROWS*GH_CHANNELS*2;
 const size_t gatebytes=(size_t)GH_ROWS*GH_FEATURES*2;
 const size_t sample_bytes=xbytes+gatebytes+xbytes;
 size_t input_bytes=0;
 PairPlan40 plans[2]={0};
 PairBuffer40 buf[3]={0};
 u8 *inputs=0;
 u16 *result=0;
 int rc=1;
 char name[64];
 const char *names[]={"P6-single.dla","P6-four.dla"};
 NEED((inputs=readfile(dir,input_name,&input_bytes)) && input_bytes==PAIR_SAMPLE_COUNT*sample_bytes);
 NEED((result=malloc(xbytes)));
 for(size_t i=0;i<input_bytes/2;i++)
  NEED((((const u16*)inputs)[i]&0x7c00u)!=0x7c00u);
 for(int i=0;i<2;i++)NEED(!prepare_pair40(a,dir,names[i],&plans[i]));
 NEED(!allocate_pair_buffer40(a,&buf[0],xbytes));
 NEED(!allocate_pair_buffer40(a,&buf[1],gatebytes));
 NEED(!allocate_pair_buffer40(a,&buf[2],xbytes));
 for(int sample=0;sample<PAIR_SAMPLE_COUNT;sample++){
  u8 *sample_start=inputs+sample*sample_bytes;
  NEED(!transfer_pair40(a,&buf[0],sample_start,1));
  NEED(!transfer_pair40(a,&buf[1],sample_start+xbytes,1));
  const u16 *expected=(const u16*)(sample_start+xbytes+gatebytes);
  for(int kind=0;kind<2;kind++){
   u64 compute=0,wall=0;
   NEED(!pair_call40(a,&plans[kind],buf,result,&compute,&wall));
   snprintf(name,sizeof name,"%s-%d-output-%d.bin",prefix,kind,sample);
   NEED(!writefile(dir,name,result,xbytes));
   size_t differences=pair_diff40(result,expected,xbytes/2);
   LOG("PAIR_CHECK model=%d sample=%d different=%zu\n",kind,sample,differences);
   NEED(!differences);
  }
 }
 /* The second input pair is already bound in shared buffers. The two
    compilations stay alive. Rotate the order across six paired rounds. */
 const u16 *expected=(const u16*)(inputs+sample_bytes+xbytes+gatebytes);
 for(int round=0;round<6;round++){
  for(int slot=0;slot<2;slot++){
   int kind=(round&1)^slot;
   u64 compute=0,wall=0;
   NEED(!pair_call40(a,&plans[kind],buf,result,&compute,&wall));
   NEED(!pair_diff40(result,expected,xbytes/2));
   LOG("PAIR_TIMING round=%d model=%d compute_ns=%llu wall_ns=%llu\n",
       round,kind,(unsigned long long)compute,(unsigned long long)wall);
  }
 }
 LOG("PAIR_PASS\n");
 rc=0;
 done:
 for(int i=2;i>=0;i--)free_pair_buffer40(a,&buf[i]);
 for(int i=1;i>=0;i--)free_pair_plan40(a,&plans[i]);
 free(result);
 free(inputs);
 return rc;
}
