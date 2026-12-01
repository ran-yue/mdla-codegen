/* Paired whole-layer benchmark with alternate compiler early-start policies. */
#define main single_pipeline_main
#include "pipeline.c"
#undef main

static int benchmark(const char *dir,u32 tile){
 Api a={0};PairPlan40 plan[4]={{0}};
 PairBuffer40 ports[4]={{0}};u8 *input=0,*out=0;size_t size=0;int rc=1;
 const char *names[]={"P15.cache","gelu.cache","on.cache","off.cache"};
 const size_t n[]={X_BYTES,GATE_BYTES,GATE_BYTES,X_BYTES};
 NEED(!openapi(&a,"/system_ext/lib64/libneuronusdk_adapter.mtk.so",1));
 for(unsigned i=0;i<4;i++)NEED(!restore(&a,dir,names[i],plan+i));
 NEED(!check_port(&a,plan[0].compilation,"pre",0,1,GATE_BYTES,2560)&&
      !check_port(&a,plan[1].compilation,"gate",0,0,tile,0)&&!check_port(&a,plan[1].compilation,"gate",0,1,tile,0));
 for(unsigned id=2;id<4;id++){
  NEED(!check_port(&a,plan[id].compilation,"tail",0,0,X_BYTES,640)&&
       !check_port(&a,plan[id].compilation,"tail",1,0,GATE_BYTES,2560)&&
       !check_port(&a,plan[id].compilation,"tail",0,1,X_BYTES,640));
 }
 for(unsigned i=0;i<4;i++)NEED(!allocate_pair_buffer40(&a,ports+i,n[i]));
 NEED((input=readfile(dir,"bridge-inputs.bin",&size))&&size==4*X_BYTES&&(out=malloc(X_BYTES)));
 for(int round=-2;round<12;round++)for(unsigned slot=0;slot<2;slot++){
  unsigned sample=((unsigned)(round+2)/2)%2,arm=((unsigned)(round+2)%2)^slot;
  PairPlan40 use[]={plan[0],plan[1],plan[2+arm]};Timing t;
  u8 *x=input+2*sample*X_BYTES;
  NEED(!run_gh(&a,use,ports,tile,x,out,&t));
  NEED(memcmp(out,x+X_BYTES,X_BYTES)==0);
  LOG("PAIRED round=%d sample=%u arm=%u pre=%llu gate=%llu tail=%llu wall=%llu different=0\n",round,sample,arm,
      (unsigned long long)t.pre,(unsigned long long)t.gate,(unsigned long long)t.tail,(unsigned long long)t.wall);
 }
 rc=0;
 done:
 for(unsigned i=0;i<4;i++){free_pair_buffer40(&a,ports+i);free_pair_plan40(&a,plan+i);}
 free(input);free(out);if(a.android)dlclose(a.android);if(a.lib)dlclose(a.lib);return rc;
}
int main(int argc,char **argv){
 if(argc!=3)return 64;
 u32 t=0;char p[1024];
 if(number(argv[2],GATE_BYTES,&t)||!t||GATE_BYTES%t||!path(p,argv[1],"paired.log")||
    !(gate_log=fopen(p,"w")))return 65;
 int rc=benchmark(argv[1],t);LOG("EXIT %d\n",rc);fclose(gate_log);return rc;
}
