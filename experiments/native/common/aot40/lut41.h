/* The Java entry point authenticates both fixed-size programs. The candidate
   changes only the existing 256-entry unsigned lookup table. */
static int run_table41(Api *a, const char *dir, const char *model_name, unsigned model_id) {
 const u32 operands[]={0,1}, result_id=2;
 const Op placeholder={3,0,0,0,0};
 const char *extension="com.mediatek.compiled_network";
 const u32 padded[]={1,1,16,16};
 PairPlan40 plan={0};
 PairBuffer40 buffers[2]={0};
 H execution=0;
 u8 input[256], output[256];
 size_t size=0;
 char name[64];
 i32 data_type=0, op=0;
 int rc=1;
 NEED((plan.payload=readfile(dir,model_name,&size))&&size==3297);
 TRY(a->model(&plan.model));
 NEED(plan.model);
 TRY(a->operand(plan.model,&placeholder));
 TRY(a->extOperand(plan.model,extension,0x0100,&data_type));
 TRY(add(a,plan.model,data_type,0,0));
 TRY(a->value(plan.model,1,plan.payload,size));
 TRY(a->operand(plan.model,&placeholder));
 TRY(a->extOp(plan.model,extension,0,&op));
 TRY(a->op(plan.model,op,2,operands,1,&result_id));
 TRY(a->io(plan.model,1,operands,1,&result_id));
 TRY(a->finish(plan.model));
 TRY(a->compile(plan.model,&a->device,1,&plan.compilation));
 NEED(plan.compilation);
 TRY(a->pref(plan.compilation,1));
 TRY(a->compileFinish(plan.compilation));
 for(unsigned port=0;port<2;port++){
  size_t bytes=0;
  u32 dims[4]={0};
  if(port==0){TRY(a->inSize(plan.compilation,0,&bytes));TRY(a->inDims(plan.compilation,0,dims));}
  else {TRY(a->outSize(plan.compilation,0,&bytes));TRY(a->outDims(plan.compilation,0,dims));}
  NEED(bytes==256&&!memcmp(dims,padded,sizeof dims));
  NEED(!allocate_pair_buffer40(a,buffers+port,bytes));
 }
 for(unsigned sample=0;sample<2;sample++){
  for(unsigned i=0;i<256;i++)input[i]=(u8)(sample?(193*i+71):i);
  NEED(!transfer_pair40(a,buffers,input,1));
  NEED(!transfer_pair40(a,buffers+1,0,0));
  TRY(a->exec(plan.compilation,&execution));
  NEED(execution);
  TRY(a->inMem(execution,0,0,buffers[0].memory,0,256));
  TRY(a->outMem(execution,0,0,buffers[1].memory,0,256));
  TRY(a->compute(execution));
  a->execFree(execution);
  execution=0;
  NEED(!transfer_pair40(a,buffers+1,output,2));
  snprintf(name,sizeof name,"table-%u-output-%u.bin",model_id,sample);
  NEED(!writefile(dir,name,output,sizeof output));
 }
 LOG("TABLE_EXECUTED model=%u\n",model_id);
 rc=0;
 done:
 if(execution)a->execFree(execution);
 for(int i=1;i>=0;i--)free_pair_buffer40(a,&buffers[i]);
 free_pair_plan40(a,&plan);
 return rc;
}
