/* AOT38 bounded graph IR loader. Only public, documented operations. No raw
   command generation, physical address access, or execution of patched DLA. */
/* This identifier belongs to the host graph format; it is never submitted as
   a Neuron operation number. */
#define GELU_EXTENSION_40 0x47454c55u
enum { LOGISTIC_41=14, TANH_41=28, EXP_41=49, QUANT8_41=5 };
typedef struct {u32 type,rank,d[3],role,n,off;} V38;
typedef struct {u32 kind,ni,no,in[4],out[2];} O38;
typedef struct {u32 nv,no,ni,out;V38 v[256];O38 o[128];u32 inputs[2];const u8 *raw;size_t len;} G38;
static u32 rd38(const u8*b){return (u32)b[0]|(u32)b[1]<<8|(u32)b[2]<<16|(u32)b[3]<<24;}
static int arity38(u32 k,u32 ni,u32 no){switch(k){case 0:case 2:case 18:case 51:case 84:case 86:return ni==3&&no==1;case 38:case 45:case GELU_EXTENSION_40:case LOGISTIC_41:case TANH_41:case EXP_41:return ni==1&&no==1;case 54:case 65:case 66:return ni==2&&no==1;case 87:return ni==3&&no==2;case 102:return ni==4&&no==1;default:return 0;}}
static int parse38(G38*g,const u8*b,size_t n){
 if(n<24||n>MAXFILE||rd38(b)!=0x38334741u||rd38(b+4)!=1)return 1;
 g->nv=rd38(b+8);g->no=rd38(b+12);g->ni=rd38(b+16);g->out=rd38(b+20);g->raw=b;g->len=n;
 if(!g->nv||g->nv>256||!g->no||g->no>128||!g->ni||g->ni>2||g->out>=g->nv)return 1;
 size_t pos=24+(size_t)32*g->nv+(size_t)36*g->no;if(pos>n)return 1;
 u8 avail[256]={0},used[256]={0};u32 input_count=0,output_count=0;
 for(u32 i=0;i<g->nv;i++){
  V38*v=&g->v[i];const u8*p=b+24+i*32;v->type=rd38(p);v->rank=rd38(p+4);for(u32 j=0;j<3;j++)v->d[j]=rd38(p+8+4*j);v->role=rd38(p+20);v->n=rd38(p+24);v->off=rd38(p+28);
  u32 es=0;if(v->type==1||v->type==3||v->type==4)es=4;else if(v->type==8)es=2;else if(v->type==6||v->type==9||v->type==QUANT8_41)es=1;else return 1;
  if(v->rank>3||v->role>3||((v->type==1||v->type==6)!=(v->rank==0)))return 1;
  size_t bytes=es;for(u32 j=0;j<3;j++){if(j<v->rank){if(!v->d[j]||v->d[j]>65535||bytes>MAXFILE/v->d[j])return 1;bytes*=v->d[j];}else if(v->d[j])return 1;}
  if(bytes!=v->n||!bytes)return 1;
  if(v->role==1||v->role==2){size_t extent=bytes*(v->role==2?2:1);size_t aligned=(pos+3)&~(size_t)3;if(aligned>n)return 1;while(pos<aligned)if(b[pos++])return 1;if(v->off!=pos||extent>n-pos)return 1;pos+=extent;avail[i]=1;if(v->role==2){if(input_count>=g->ni)return 1;g->inputs[input_count++]=i;}}
  else if(v->off)return 1;
  if(v->role==3){if(i!=g->out)return 1;output_count++;}
 }
 if(pos!=n||input_count!=g->ni||output_count!=1)return 1;
 for(u32 i=0;i<g->no;i++){
  O38*o=&g->o[i];const u8*p=b+24+32*g->nv+36*i;o->kind=rd38(p);o->ni=rd38(p+4);o->no=rd38(p+8);if(!arity38(o->kind,o->ni,o->no))return 1;
  for(u32 j=0;j<4;j++){o->in[j]=rd38(p+12+4*j);if(j<o->ni){if(o->in[j]>=g->nv||!avail[o->in[j]])return 1;used[o->in[j]]=1;}else if(o->in[j])return 1;}
  for(u32 j=0;j<2;j++){o->out[j]=rd38(p+28+4*j);if(j<o->no){u32 k=o->out[j];if(k>=g->nv||avail[k]||g->v[k].role==1||g->v[k].role==2)return 1;avail[k]=1;}else if(o->out[j])return 1;}
 }
 if(!avail[g->out])return 1;for(u32 i=0;i<g->ni;i++)if(!used[g->inputs[i]])return 1;
 for(u32 i=0;i<g->nv;i++)if(g->v[i].type==QUANT8_41){
  /* The sole quantized probe uses the NNAPI logistic output scale. */
  if(g->nv!=2||g->no!=1||g->ni!=1||g->o[0].kind!=LOGISTIC_41||
     g->v[0].type!=QUANT8_41||g->v[1].type!=QUANT8_41||
     g->v[0].role!=2||g->v[1].role!=3||g->v[0].rank!=g->v[1].rank||
     memcmp(g->v[0].d,g->v[1].d,sizeof g->v[0].d))return 1;
 }
 return 0;
}
static int add_operand41(Api *a,H model,const V38 *v){
 if(v->type!=QUANT8_41)return add(a,model,(i32)v->type,v->rank,v->rank?v->d:0);
 const Op operand={QUANT8_41,v->rank,v->d,v->role==2?0.125f:0.00390625f,v->role==2?128:0};
 return a->operand(model,&operand);
}
/* MediaTek TFLite Neuron delegate, commit abb45cca4d22a7b02cdd87191d7c1fef44235c1c.
   See neuron/mtk/mtk_utils.cc PackOemScalarString and
   neuron/neuron_delegate_builder.h AddScalarExtensionOperand. */
static int add_gelu40(Api *a, H model, const G38 *g, const O38 *op, u32 operand_id) {
 const V38 *input=&g->v[op->in[0]], *output=&g->v[op->out[0]];
 if(input->type!=8 || output->type!=8 || !input->rank ||
    input->rank!=output->rank || memcmp(input->d,output->d,sizeof input->d)) return -1;
 const char *extension="com.mediatek.general_operation";
 int (*operand_type)(H,const char*,u16,i32*)=0;
 int (*operation_type)(H,const char*,u16,i32*)=0;
 *(void**)(&operand_type)=dlsym(a->lib,"NeuronModel_getExtensionOperandType");
 *(void**)(&operation_type)=dlsym(a->lib,"NeuronModel_getExtensionOperationType");
 if(!operand_type||!operation_type) return -2;

 const char name[]="MTKEXT_GELU";
 enum {type_bytes=6, data_bytes=sizeof(name)-1};
 u8 encoded[type_bytes+data_bytes+2*sizeof(size_t)]={0};
 encoded[0]=type_bytes;
 memcpy(encoded+1,"string",type_bytes);
 encoded[1+type_bytes]=data_bytes;
 memcpy(encoded+1+type_bytes+4,name,data_bytes);
 u32 dims[]={sizeof encoded};
 i32 scalar_id=0, op_id=0;
 int rc=operand_type(model,extension,0x0100,&scalar_id);
 LOG("GELU_EXTENSION_OPERAND rc=%d type=%d\n",rc,scalar_id);
 if(rc) return rc;
 rc=operation_type(model,extension,0,&op_id);
 LOG("GELU_EXTENSION_OPERATION rc=%d type=%d\n",rc,op_id);
 if(rc) return rc;
 rc=add(a,model,scalar_id,1,dims);
 if(!rc) rc=a->value(model,(i32)operand_id,encoded,sizeof encoded);
 if(rc) return rc;
 const u32 args[]={op->in[0],operand_id};
 return a->op(model,op_id,2,args,1,op->out);
}
static int graph_model38(Api*a,const G38*g,H*m){int rc=1;TRY(a->model(m));NEED(*m);for(u32 i=0;i<g->nv;i++){const V38*v=&g->v[i];int e=add_operand41(a,*m,v);if(!e&&v->role==1)e=a->value(*m,(i32)i,g->raw+v->off,v->n);if(e){LOG("OPERAND %u type=%u rc=%d\n",i,v->type,e);rc=2;goto done;}}
 u32 operand_id=g->nv;for(u32 i=0;i<g->no;i++){const O38*o=&g->o[i];int e=o->kind==GELU_EXTENSION_40?add_gelu40(a,*m,g,o,operand_id++):a->op(*m,(i32)o->kind,o->ni,o->in,o->no,o->out);LOG("OP %u kind=%u rc=%d\n",i,o->kind,e);if(e){rc=2;goto done;}}
 {int e=a->io(*m,g->ni,g->inputs,1,&g->out);if(e){LOG("MODEL_IO rc=%d\n",e);rc=2;goto done;}}{int e=a->finish(*m);LOG("MODEL_FINISH rc=%d\n",e);if(e){rc=2;goto done;}}rc=0;done:return rc;
}
static int call38(Api*a,H c,const G38*g,int sample,u8*y,u64*ns){H e=0;int rc=1,x=0;
 if((x=a->exec(c,&e))||!e)goto done;
 for(u32 i=0;i<g->ni;i++){const V38*v=&g->v[g->inputs[i]];if((x=a->input(e,(i32)i,0,g->raw+v->off+(size_t)sample*v->n,v->n)))goto done;}
 if((x=a->output(e,0,0,y,g->v[g->out].n)))goto done;
 u64 t=now();x=a->compute(e);u64 z=now();if(x||z<t)goto done;*ns=z-t;rc=0;
 done:if(e)a->execFree(e);if(rc)LOG("EXEC_FAILURE rc=%d\n",x);return rc;}
static int execute38(Api*a,const char*d,int phase,int mode,const G38*g){
 H m=0,c=0;int rc=1;u8*y=0,*first=0;Bool supported[128]={0};char name[64];u32 l1=0;const char*opt=0;
 const char*opts[]={0,"--gno=SMP --num-mdla=4","--enable-ring-dma","--gno=SMP --num-mdla=4 --enable-ring-dma","--gno=SMP --num-mdla=4 --enable-ring-dma","--gno=SMP --num-mdla=2"};
 NEED(mode>=0&&mode<=5);opt=opts[mode];LOG("GRAPH phase=%d mode=%d operands=%u operations=%u\n",phase,mode,g->nv,g->no);
 int mr=graph_model38(a,g,&m);if(mr==2){LOG("SKIP MODEL_REJECTED\n");rc=0;goto done;}NEED(!mr);
 {int e=a->support(m,&a->device,1,supported);LOG("SUPPORT_QUERY rc=%d\n",e);if(e){LOG("SKIP SUPPORT_QUERY\n");rc=0;goto done;}u32 bad=0;for(u32 i=0;i<g->no;i++){LOG("SUPPORT %u kind=%u yes=%d\n",i,g->o[i].kind,(int)supported[i]);bad+=!supported[i];}if(bad){LOG("SKIP UNSUPPORTED count=%u\n",bad);rc=0;goto done;}}
 {int e=a->compile(m,&a->device,1,&c);LOG("COMPILE_CREATE rc=%d\n",e);if(e||!c){LOG("SKIP COMPILE_CREATE\n");rc=0;goto done;}}TRY(a->pref(c,1));
 if(opt){int e=a->optstring?a->optstring(c,opt):-1;LOG("OPTIONS %s rc=%d\n",opt,e);if(e){LOG("SKIP OPTION_REJECTED\n");rc=0;goto done;}}
 if(mode==4){int(*get)(u32*)=0;int(*set)(H,u32)=0;*(void**)(&get)=dlsym(a->lib,"Neuron_getL1MemorySizeKb");*(void**)(&set)=dlsym(a->lib,"NeuronCompilation_setL1MemorySizeKb");int e=get?get(&l1):-1;LOG("L1_QUERY rc=%d kb=%u\n",e,l1);if(e||l1<128||l1>65536||!set){LOG("SKIP L1_QUERY\n");rc=0;goto done;}e=set(c,l1/2);LOG("L1_HINT kb=%u rc=%d\n",l1/2,e);if(e){LOG("SKIP L1_HINT\n");rc=0;goto done;}}
 {u64 t=now();int e=a->compileFinish(c);LOG("COMPILE_FINISH rc=%d ns=%llu\n",e,(unsigned long long)(now()-t));if(e){LOG("SKIP COMPILE_REJECTED\n");rc=0;goto done;}}
 snprintf(name,sizeof name,"P%d.cache",phase);NEED(!save(a,c,d,name));size_t n=g->v[g->out].n;NEED((y=malloc(n))&&(first=malloc(n)));
 for(int s=0;s<2;s++){u64 ns=0;memset(y,0xff,n);NEED(!call38(a,c,g,s,y,&ns));snprintf(name,sizeof name,"P%d-output-%d.bin",phase,s);NEED(!writefile(d,name,y,n));if(!s)memcpy(first,y,n);}
 /* Only graph resource tests need timing; all reuse the same compilation. */
 if(phase>=6){for(int i=0;i<7;i++){u64 ns=0,t=now();memset(y,0xff,n);NEED(!call38(a,c,g,0,y,&ns));u64 elapsed=now()-t;NEED(!memcmp(first,y,n));if(i)LOG("TIMING phase=%d round=%d compute_ns=%llu wall_ns=%llu\n",phase,i-1,(unsigned long long)ns,(unsigned long long)elapsed);}}
 LOG("GRAPH_PASS phase=%d\n",phase);rc=0;
 done:free(y);free(first);if(c)a->compileFree(c);if(m)a->modelFree(m);LOG("GRAPH_RELEASE rc=%d\n",rc);return rc;
}
#include "pair40.h"
#include "lut41.h"
#include "exact42.h"
int gate_main(const char *dir,const char *lib,int phase,int mask){
 char filepath[1024],name[64];
 snprintf(name,sizeof name,"native-%d.log",phase);
 if(!path(filepath,dir,name)||(gate_log=fopen(filepath,"w"))==0)return 90;
 Api a={0};
 G38 *graph=0;
 u8 *blob=0;
 size_t size=0;
 int rc=1;
 NEED(phase>=1&&phase<=17&&mask>=0&&mask<=5);
 switch(phase){
 case 6:
 case 11:
  NEED(!openapi(&a,lib,1));
  NEED(!paired40(&a,dir,phase==6?"P6-inputs.bin":"P11-inputs.bin",phase==6?"pair":"chain"));
  break;
 case 7:
  NEED(!openapi(&a,lib,1));
  NEED(!run_table41(&a,dir,"P7-stock.dla",0));
  NEED(!run_table41(&a,dir,"P7-table.dla",1));
  break;
 case 10:
  NEED(!openapi(&a,lib,1));
  NEED(!exact42(&a,dir));
  break;
 default:
  snprintf(name,sizeof name,"P%d.graph",phase);
  NEED((graph=calloc(1,sizeof *graph))&&(blob=readfile(dir,name,&size))&&!parse38(graph,blob,size));
  NEED(!openapi(&a,lib,0));
  NEED(!execute38(&a,dir,phase,mask,graph));
 }
 rc=0;
 done:
 free(graph);free(blob);
 if(a.android)dlclose(a.android);
 if(a.lib)dlclose(a.lib);
 LOG("PHASE_EXIT %d\n",rc);
 fclose(gate_log);
 return rc;
}
#ifdef __ANDROID__
JNIEXPORT jint JNICALL Java_com_anima_dlagraph40_ProbeActivity_runNative(JNIEnv*env,jclass cls,jstring dir,jstring lib,jint phase,jint mask){(void)cls;const char*d=(*env)->GetStringUTFChars(env,dir,0);const char*l=(*env)->GetStringUTFChars(env,lib,0);int rc=90;if(d&&l)rc=gate_main(d,l,phase,mask);if(l)(*env)->ReleaseStringUTFChars(env,lib,l);if(d)(*env)->ReleaseStringUTFChars(env,dir,d);return rc;}
#endif
