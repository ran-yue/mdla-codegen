/* Exact binary16 GELU on the qualified Q8 lookup kernel. CPU groups raw
   words by high byte and assembles returned bytes, without evaluating GELU. */
enum { LUT42_MODEL_BYTES=3297, LUT42_OFFSET=1409, LUT42_PAGE=256,
       LUT42_DOMAIN=63488, LUT42_GH=4096*2560, LUT42_CASES=4 };

typedef struct {
 u16 *input, *output;
 u32 *order, length, offsets[257];
 u64 route_ns, wall_ns, compute_ns;
 u32 calls;
} LookupCase42;

typedef struct {
 u8 *stock;
 u32 bytes, rows, width;
 PairBuffer40 ports[2];
} LookupProfile42;

static int group42(LookupCase42 *w){
 u64 start=now();
 u32 cursor[256]={0};
 w->order=malloc((size_t)w->length*sizeof *w->order);
 w->output=malloc((size_t)w->length*sizeof *w->output);
 if(!w->order||!w->output)return 1;
 for(u32 i=0;i<w->length;i++){
  u16 word=w->input[i];
  if((word&0x7c00u)==0x7c00u)return 1;
  cursor[word>>8]++;
 }
 for(u32 i=0;i<256;i++){
  w->offsets[i+1]=w->offsets[i]+cursor[i];
  cursor[i]=w->offsets[i];
 }
 for(u32 i=0;i<w->length;i++)w->order[cursor[w->input[i]>>8]++]=i;
 w->route_ns=now()-start;
 return 0;
}

static int compile_page42(Api *a, const LookupProfile42 *p, PairPlan40 *plan,
                          const u16 *page, unsigned plane){
 const char *extension="com.mediatek.compiled_network";
 const Op placeholder={3,0,0,0,0};
 const u32 inputs[]={0,1}, output=2;
 i32 encoded_type=0, operation=0;
 int rc=1;
 plan->payload=malloc(LUT42_MODEL_BYTES);
 NEED(plan->payload);
 memcpy(plan->payload,p->stock,LUT42_MODEL_BYTES);
 /* Both stock programs contain 256 U8 outputs stored as little-endian u32.
    Leave every field and the three reserved bytes of every word intact. */
 for(u32 i=0;i<256;i++)plan->payload[LUT42_OFFSET+4*i]=(u8)(page[i]>>(plane*8));
 TRY(a->model(&plan->model));
 NEED(plan->model);
 TRY(a->operand(plan->model,&placeholder));
 TRY(a->extOperand(plan->model,extension,0x0100,&encoded_type));
 TRY(add(a,plan->model,encoded_type,0,0));
 TRY(a->value(plan->model,1,plan->payload,LUT42_MODEL_BYTES));
 TRY(a->operand(plan->model,&placeholder));
 TRY(a->extOp(plan->model,extension,0,&operation));
 TRY(a->op(plan->model,operation,2,inputs,1,&output));
 TRY(a->io(plan->model,1,inputs,1,&output));
 TRY(a->finish(plan->model));
 TRY(a->compile(plan->model,&a->device,1,&plan->compilation));
 NEED(plan->compilation);
 TRY(a->pref(plan->compilation,1));
 TRY(a->compileFinish(plan->compilation));
 const u32 padded[]={1,1,p->rows,p->width};
 u32 dims[4]={0};
 size_t bytes=0;
 TRY(a->inSize(plan->compilation,0,&bytes));
 TRY(a->inDims(plan->compilation,0,dims));
 NEED(bytes==p->bytes&&!memcmp(dims,padded,sizeof dims));
 TRY(a->outSize(plan->compilation,0,&bytes));
 TRY(a->outDims(plan->compilation,0,dims));
 NEED(bytes==p->bytes&&!memcmp(dims,padded,sizeof dims));
 rc=0;
 done:return rc;
}

static int call_plane42(Api *a, const PairPlan40 *plan, LookupProfile42 *p,
                        LookupCase42 *work, u8 *result){
 H ex=0;
 int rc=1;
 NEED(!transfer_pair40(a,&p->ports[1],0,0));
 if(a->exec(plan->compilation,&ex)||!ex||
    a->inMem(ex,0,0,p->ports[0].memory,0,p->bytes)||
    a->outMem(ex,0,0,p->ports[1].memory,0,p->bytes))goto done;
 u64 start=now();
 int err=a->compute(ex);
 u64 end=now();
 NEED(!err&&end>=start);
 work->compute_ns+=end-start;
 work->calls++;
 NEED(!transfer_pair40(a,&p->ports[1],result,2));
 rc=0;
 done:if(ex)a->execFree(ex);return rc;
}

static int apply_page42(Api *a, LookupProfile42 *p, LookupCase42 *w,
                        u32 page, const PairPlan40 plans[2], u8 *keys, u8 *plane){
 u32 end=w->offsets[page+1];
 u64 start=now();
 for(u32 position=w->offsets[page];position<end;){
  u32 count=end-position;
  if(count>p->bytes)count=p->bytes;
  memset(keys,0,p->bytes);
  const u32 *indices=w->order+position;
  for(u32 j=0;j<count;j++)keys[j]=(u8)w->input[indices[j]];
  if(transfer_pair40(a,&p->ports[0],keys,1)||call_plane42(a,&plans[0],p,w,plane))return 1;
  for(u32 j=0;j<count;j++)w->output[indices[j]]=plane[j];
  if(call_plane42(a,&plans[1],p,w,plane))return 1;
  for(u32 j=0;j<count;j++)w->output[indices[j]]|=(u16)((u16)plane[j]<<8);
  position+=count;
 }
 w->wall_ns+=now()-start;
 return 0;
}

static int exact42(Api *a,const char *dir){
 const char *stock_names[]={"P10-small.dla","P10-large.dla"};
 const char *input_names[]={"P15-output-0.bin","P15-output-1.bin"};
 const char *output_names[]={"P10-domain-0.bin","P10-domain-1.bin","P10-GH-0.bin","P10-GH-1.bin"};
 LookupProfile42 profile[2]={{.bytes=256,.rows=16,.width=16},
                            {.bytes=65536,.rows=1024,.width=64}};
 LookupCase42 cases[LUT42_CASES]={{0}};
 PairPlan40 plans[2]={{0}};
 u16 *table=0;
 u8 *keys=0, *plane=0;
 u64 compile_ns=0;
 u32 programs=0;
 size_t size=0;
 int rc=1;
 NEED((table=(u16*)readfile(dir,"P10-table.f16le",&size)) && size==131072);
 NEED((keys=malloc(profile[1].bytes))&&(plane=malloc(profile[1].bytes)));
 for(unsigned i=0;i<2;i++){
  LookupProfile42 *p=&profile[i];
  NEED((p->stock=readfile(dir,stock_names[i],&size))&&size==LUT42_MODEL_BYTES);
  for(unsigned j=0;j<256;j++){
   const u8 *row=p->stock+LUT42_OFFSET+4*j;
   NEED(!(row[1]|row[2]|row[3]));
  }
  for(unsigned j=0;j<2;j++)NEED(!allocate_pair_buffer40(a,&p->ports[j],p->bytes));
 }
 for(unsigned i=0;i<LUT42_CASES;i++){
  LookupCase42 *w=&cases[i];
  if(i<2){
   w->length=LUT42_DOMAIN;
   NEED((w->input=malloc((size_t)w->length*2)));
   for(u32 j=0;j<w->length;j++){
    u32 idx=i?(193*j+71)%LUT42_DOMAIN:j;
    w->input[j]=(u16)(idx<31744?idx:idx+1024);
   }
  }else{
   w->length=LUT42_GH;
   NEED((w->input=(u16*)readfile(dir,input_names[i-2],&size)) && size==(size_t)w->length*2);
  }
  NEED(!group42(w));
 }
 for(u32 page=0;page<LUT42_PAGE;page++){
  u32 largest=0;
  for(unsigned i=0;i<LUT42_CASES;i++){
   u32 n=cases[i].offsets[page+1]-cases[i].offsets[page];
   if(n>largest)largest=n;
  }
  if(!largest)continue;
  LookupProfile42 *p=&profile[largest>256];
  u64 start=now();
  for(unsigned i=0;i<2;i++)NEED(!compile_page42(a,p,&plans[i],table+page*256,i));
  compile_ns+=now()-start;
  programs+=2;
  for(unsigned i=0;i<LUT42_CASES;i++)if(cases[i].offsets[page+1]!=cases[i].offsets[page])
   NEED(!apply_page42(a,p,&cases[i],page,plans,keys,plane));
  for(unsigned i=0;i<2;i++){
   free_pair_plan40(a,&plans[i]);
   plans[i]=(PairPlan40){0};
  }
 }
 for(unsigned i=0;i<LUT42_CASES;i++){
  LookupCase42 *w=&cases[i];
  NEED(!writefile(dir,output_names[i],w->output,(size_t)w->length*2));
  LOG("EXACT42 case=%u elements=%u calls=%u route_ns=%llu wall_ns=%llu compute_ns=%llu\n",
      i,w->length,w->calls,(unsigned long long)w->route_ns,
      (unsigned long long)w->wall_ns,(unsigned long long)w->compute_ns);
 }
 LOG("EXACT42_DONE programs=%u compile_ns=%llu\n",programs,(unsigned long long)compile_ns);
 rc=0;
 done:
 for(unsigned i=0;i<2;i++){
  free_pair_plan40(a,&plans[i]);
  for(unsigned j=0;j<2;j++)free_pair_buffer40(a,&profile[i].ports[j]);
  free(profile[i].stock);
 }
 for(unsigned i=0;i<LUT42_CASES;i++){
  free(cases[i].order);free(cases[i].input);free(cases[i].output);
 }
 free(plane);free(keys);free(table);
 return rc;
}
