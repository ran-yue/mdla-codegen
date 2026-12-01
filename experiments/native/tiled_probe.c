/* Three ordinary quantized convolutions per tile. Both public tensor ports carry raw
   binary16 words in little-endian byte order; each pixel is one half value. */
#include "common/aot36/gate.c"

typedef struct {Api *a;H model;u32 next;} Builder;
static int operand_q(Builder *b,int type,u32 rank,const u32 *shape,float scale,int zp,
                     const void *data,size_t n,u32 *id){
 Op operand={type,rank,shape,scale,zp};
 *id=b->next++;
 if(b->a->operand(b->model,&operand))return 1;
 return data?b->a->value(b->model,*id,data,n):0;
}
static int scalar_q(Builder *b,i32 value,u32 *id){
 return operand_q(b,1,0,0,0,0,&value,4,id);
}
static int reshape_q(Builder *b,u32 src,const u32 *dims,u32 *dst){
 u32 shape_id=0,four=4;
 if(operand_q(b,4,1,&four,0,0,dims,16,&shape_id)||
    operand_q(b,5,4,dims,1,0,0,0,dst))return 1;
 u32 inputs[]={src,shape_id};
 return b->a->op(b->model,22,2,inputs,1,dst);
}
static u32 word(const u8 *p){u32 w;memcpy(&w,p,4);return w;}

static int run_q(const char *dir,u32 rows,u32 width,u32 flows,int compile_only){
 Api a={0};H m=0,c=0,e=0;u8 *network=0,*table=0,*input=0,*result=0,*cache=0;
 int rc=1;size_t n=0,net_bytes=0;const size_t count=(size_t)rows*width,sz=count*2;
 NEED(count>=256&&count<=2621440&&count%16==0&&rows%flows==0);
 NEED(!openapi(&a,"/system_ext/lib64/libneuronusdk_adapter.mtk.so",1));
 NEED((network=readfile(dir,"gelu.qlayers",&net_bytes))&&net_bytes>=64&&!memcmp(network,"QCV1",4));
 NEED((table=readfile(dir,"table.bin",&n))&&n==131072);
 NEED((input=malloc(sz))&&(result=malloc(sz)));
 if(!compile_only){NEED((cache=readfile(dir,"gelu.cache",&n))&&n>0);
  TRY(a.restore(&m,&c,cache,n));NEED(m&&c);goto ports;
 }
 TRY(a.model(&m));NEED(m);Builder b={&a,m,0};
 u32 first,one,zero,axis,startop,weights_id[3],bias_id[3],outputs[5]={0};
 const u32 tall=count>524288,dim=tall?1:2,tilesize=rows/flows;
 const u32 wire[]={1,tall?rows:1,tall?width/16:(u32)count/16,32};
 const u32 branch[]={1,tall?tilesize:1,tall?width/16:(u32)(count/flows/16),32},pixels[]={1,tilesize,width,2};
 NEED(!operand_q(&b,5,4,wire,1,0,0,0,&first));
 NEED(!scalar_q(&b,1,&one)&&!scalar_q(&b,0,&zero)&&!scalar_q(&b,(i32)dim,&axis));
 const u32 channels[]={2,520,183,2};size_t cursor=4;
 for(unsigned layer=0;layer<3;layer++){
  NEED(cursor+12<=net_bytes);
  const u32 in=word(network+cursor),out=word(network+cursor+4),zp=word(network+cursor+8);
  cursor+=12;
  NEED(in==channels[layer]&&out==channels[layer+1]&&zp<=255);
  const size_t weights=(size_t)in*out,bs=(size_t)out*4;
  NEED(cursor+weights+bs<=net_bytes);
  const u32 w_shape[]={out,1,1,in};
  NEED(!operand_q(&b,5,4,w_shape,1,(int)zp,network+cursor,weights,weights_id+layer));
  NEED(!operand_q(&b,4,1,&out,1,0,network+cursor+weights,bs,bias_id+layer));
  cursor+=weights+bs;
 }
 NEED(cursor==net_bytes);
 unsigned ops=0;
 for(unsigned f=0;f<flows;f++){
  u32 x=first,y;
  if(flows>1){
   u32 begin[]={0,0,0,0},four=4,begin_id,size_id;
   begin[dim]=f*branch[dim];
   NEED(!operand_q(&b,4,1,&four,0,0,begin,16,&begin_id)&&!operand_q(&b,4,1,&four,0,0,branch,16,&size_id));
   NEED(!operand_q(&b,5,4,branch,1,0,0,0,&y));u32 inputs[]={x,begin_id,size_id};
   TRY(a.op(m,86,3,inputs,1,&y));x=y;ops++;
  }
  NEED(!reshape_q(&b,x,pixels,&y));x=y;ops++;
  for(unsigned layer=0;layer<3;layer++){
   const u32 o_shape[]={1,tilesize,width,channels[layer+1]};
   NEED(!operand_q(&b,5,4,o_shape,1,0,0,0,&y));
   const u32 inputs[]={x,weights_id[layer],bias_id[layer],one,one,one,zero};
   TRY(a.op(m,3,7,inputs,1,&y));x=y;ops++;
  }
  NEED(!reshape_q(&b,x,branch,outputs+f));ops++;
 }
 if(flows==1)startop=outputs[0];
 else{
   NEED(!operand_q(&b,5,4,wire,1,0,0,0,&startop));outputs[flows]=axis;
   TRY(a.op(m,2,flows+1,outputs,1,&startop));ops++;
 }
 TRY(a.io(m,1,&first,1,&startop));TRY(a.finish(m));
 Bool support[32]={0};NEED(ops<=32);TRY(a.support(m,&a.device,1,support));
 for(unsigned i=0;i<ops;i++)LOG("SUPPORT %u %u\n",i,(unsigned)support[i]);
 for(unsigned i=0;i<ops;i++)NEED(support[i]);
 TRY(a.compile(m,&a.device,1,&c));TRY(a.pref(c,1));
 if(flows==4){NEED(a.optstring);TRY(a.optstring(c,"--gno=SMP --num-mdla=4"));}
 TRY(a.compileFinish(c));
 ports:
 for(unsigned port=0;port<2;port++){
  size_t padded=0;u32 dims[4]={0};
  if(!port){TRY(a.inSize(c,0,&padded));TRY(a.inDims(c,0,dims));}
  else {TRY(a.outSize(c,0,&padded));TRY(a.outDims(c,0,dims));}
  LOG("PORT %u %zu %u %u %u %u\n",port,padded,dims[0],dims[1],dims[2],dims[3]);
  NEED(padded==sz);
 }
 if(compile_only){NEED(!save(&a,c,dir,"gelu.cache"));rc=0;goto done;}
 for(unsigned order=0;order<2;order++){
  u32 errors=0,first_input=0,first_actual=0,first_expected=0;u64 total=0;
  for(unsigned base=0;base<63488;base+=(u32)count){
   for(u32 j=0;j<count;j++){
    u32 i=(base+j)%63488;
    if(order)i=(193*i+71)%63488;
    ((u16*)input)[j]=(u16)(i<31744?i:i+1024);
   }
   memset(result,0xa5,sz);TRY(a.exec(c,&e));
   TRY(a.input(e,0,0,input,sz));TRY(a.output(e,0,0,result,sz));
   u64 t=now();TRY(a.compute(e));total+=now()-t;a.execFree(e);e=0;
   for(u32 j=0;j<count;j++){
    u16 index=((u16*)input)[j],observed=((u16*)result)[j],gold=((u16*)table)[index];
    if(observed!=gold){if(!errors){first_input=index;first_actual=observed;first_expected=gold;}errors++;}
   }
   if(base==0){NEED(!writefile(dir,order?"sample1.bin":"sample0.bin",result,sz));}
  }
  LOG("TILE_AUDIT distinct_finite_inputs=63488 total_elements_checked=%zu\n",((63488+count-1)/count)*count);
  LOG("DOMAIN order=%u elements=63488 mismatches=%u first=%04x got=%04x want=%04x computes_ns=%llu\n",order,errors,
      first_input,first_actual,first_expected,(unsigned long long)total);
  NEED(!errors);
 }
 rc=0;
 done:if(e)a.execFree(e);if(c)a.compileFree(c);if(m)a.modelFree(m);
 free(cache);free(input);free(result);free(network);free(table);if(a.android)dlclose(a.android);if(a.lib)dlclose(a.lib);return rc;
}
int main(int argc,char **argv){
 if(argc!=5 || (strcmp(argv[3],"1") && strcmp(argv[3],"4")) ||
    (strcmp(argv[4],"compile") && strcmp(argv[4],"execute")))return 64;
 const char *shapes[]={"gh4","gh8","oct","huge","quad","large","medium","tiny"};
 unsigned i=0;while(i<sizeof(shapes)/sizeof(shapes[0]) && strcmp(argv[2],shapes[i]))i++;
 if(i==sizeof(shapes)/sizeof(shapes[0]))return 64;
 char p[1024];
 if(!path(p,argv[1],"pure.log")||!(gate_log=fopen(p,"w")))return 65;
 unsigned rows=!strcmp(argv[2],"gh4")?10240:!strcmp(argv[2],"gh8")?5120:!strcmp(argv[2],"oct")?2048:!strcmp(argv[2],"huge")?256:!strcmp(argv[2],"quad")?1024:!strcmp(argv[2],"large")?64:!strcmp(argv[2],"medium")?16:1;
 int rc=run_q(argv[1],rows,256,!strcmp(argv[3],"4")?4:1,!strcmp(argv[4],"compile"));LOG("EXIT %d\n",rc);fclose(gate_log);return rc;
}
