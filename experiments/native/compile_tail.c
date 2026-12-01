/* Build debug variants of the very same four-branch inject-GELU GH tail. */
#include "common/aot40/gate.c"

int main(int argc,char **argv){
 if(argc!=3)return 64;
 Api a={0};H m=0,c=0;G38 *g=0;u8 *raw=0;size_t n=0;int rc=1;
 char logfile[1024];if(!path(logfile,argv[1],"compile.log")||!(gate_log=fopen(logfile,"w")))return 65;
 NEED(!openapi(&a,"/system_ext/lib64/libneuronusdk_adapter.mtk.so",0));
 NEED((g=calloc(1,sizeof(*g)))&&(raw=readfile(argv[1],"tail.graph",&n))&&!parse38(g,raw,n));
 NEED(g->ni==2&&g->v[g->out].n==5242880&&!graph_model38(&a,g,&m));
 Bool ok[128]={0};TRY(a.support(m,&a.device,1,ok));for(u32 i=0;i<g->no;i++)NEED(ok[i]);
 TRY(a.compile(m,&a.device,1,&c));TRY(a.pref(c,1));
 const char *flags="--gno=SMP --num-mdla=4 --gen-debug-info --mdla-dump-memory-info --profiling-level=3 --mdla-wt-to-l1";
 if(!strcmp(argv[2],"default"))flags="--gno=SMP --num-mdla=4 --gen-debug-info --mdla-dump-memory-info --profiling-level=3";
 else if(!strcmp(argv[2],"early-off"))flags="--gno=SMP --num-mdla=4 --gen-debug-info --mdla-dump-memory-info --profiling-level=3 --mdla-no-wt-early-start";
 else NEED(!strcmp(argv[2],"l1"));
 LOG("OPTIONS %s\n",flags);
 NEED(a.optstring);TRY(a.optstring(c,flags));TRY(a.compileFinish(c));
 NEED(!save(&a,c,argv[1],"tail.cache"));rc=0;
 done:if(c)a.compileFree(c);if(m)a.modelFree(m);if(a.lib)dlclose(a.lib);free(raw);free(g);
 LOG("EXIT %d\n",rc);fclose(gate_log);return rc;
}
