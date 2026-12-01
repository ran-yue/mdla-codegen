/* Three stock Neuron cache restores. Only the GH input and final output are mapped on the host. */
#include "common/aot40/gate.c"

enum { X_BYTES=4096*640*2, GATE_BYTES=4096*2560*2 };
typedef struct { PairBuffer40 *buffer; size_t offset, length; } View;
typedef struct { u64 pre, gate, tail, wall; } Timing;

static int restore(Api *a, const char *dir, const char *name, PairPlan40 *p) {
    size_t len=0;
    int rc=1;
    NEED((p->payload=readfile(dir,name,&len)));
    TRY(a->restore(&p->model,&p->compilation,p->payload,len));
    NEED(p->model && p->compilation);
    rc=0;
done:
    return rc;
}

static int check_port(Api *a, H c, const char *stage, int index, int out, size_t bytes, u32 width) {
    size_t n=0;
    u32 d[8]={0};
    int rc=1;
    if(out) {
        TRY(a->outSize(c,index,&n));
        TRY(a->outDims(c,index,d));
    } else {
        TRY(a->inSize(c,index,&n));
        TRY(a->inDims(c,index,d));
    }
    LOG("PORT stage=%s role=%s index=%d bytes=%zu dims=%u,%u,%u,%u\n",stage,out?"out":"in",index,n,d[0],d[1],d[2],d[3]);
    NEED(bytes==n);
    if(width==0) {
        size_t product=1;
        for(unsigned i=0;i<4;i++) {
            NEED(d[i] && product<=bytes/d[i]);
            product*=d[i];
        }
        NEED(product==bytes);
        return 0;
    }
    /* Restored graphs may expose the original rank-3 shape or its rank-4 equivalent. */
    u32 i=0;
    while(i<4 && d[i]==1)i++;
    NEED(i+1<4 && d[i]==4096 && d[i+1]==width);
    for(i+=2;i<4;i++) NEED(d[i]==0 || d[i]==1);
    rc=0;
done:
    return rc;
}

static int submit(Api *a,H compilation,const View *in,const View *gate,View out) {
    H e=0;
    int rc=a->exec(compilation,&e);
    if(!rc) rc=a->inMem(e,0,0,in->buffer->memory,in->offset,in->length);
    if(!rc && gate) rc=a->inMem(e,1,0,gate->buffer->memory,gate->offset,gate->length);
    if(!rc) rc=a->outMem(e,0,0,out.buffer->memory,out.offset,out.length);
    if(!rc) rc=a->compute(e);
    if(rc) LOG("SUBMIT_FAILURE offset=%zu bytes=%zu rc=%d\n",in->offset,in->length,rc);
    if(e) a->execFree(e);
    return rc;
}

static int run_gh(Api *a,PairPlan40 *plans,PairBuffer40 *ports,size_t tile,
                  u8 *input,u8 *output,Timing *time) {
    const View x={ports,0,X_BYTES},pre={ports+1,0,GATE_BYTES},
               activated={ports+2,0,GATE_BYTES},final={ports+3,0,X_BYTES};
    u64 start=now();
    if(transfer_pair40(a,ports,input,1)) return 1;
    u64 t0=now();
    if(submit(a,plans[0].compilation,&x,0,pre)) return 1;
    u64 t1=now();
    for(size_t off=0;off<GATE_BYTES;off+=tile) {
        View src={pre.buffer,off,tile},dst={activated.buffer,off,tile};
        if(submit(a,plans[1].compilation,&src,0,dst)) return 1;
    }
    u64 t2=now();
    if(submit(a,plans[2].compilation,&x,&activated,final)) return 1;
    u64 t3=now();
    if(transfer_pair40(a,ports+3,output,2)) return 1;
    *time=(Timing){t1-t0,t2-t1,t3-t2,now()-start};
    return 0;
}

static int run(const char *dir,u32 tile,u32 rounds,int profile) {
    Api a={0};
    PairPlan40 plans[3]={0};
    PairBuffer40 ports[4]={0};
    const size_t sizes[]={X_BYTES,GATE_BYTES,GATE_BYTES,X_BYTES};
    const char *names[]={"P15.cache","gelu.cache","P10.cache"};
    u8 *input=0,*output=0;
    size_t len=0;
    int rc=1;
    NEED(tile && !(tile%2) && GATE_BYTES%tile==0);
    NEED(!openapi(&a,"/system_ext/lib64/libneuronusdk_adapter.mtk.so",1));
    for(unsigned i=0;i<3;i++) NEED(!restore(&a,dir,names[i],plans+i));
    NEED(!check_port(&a,plans[0].compilation,"P15",0,0,X_BYTES,640));
    NEED(!check_port(&a,plans[0].compilation,"P15",0,1,GATE_BYTES,2560));
    NEED(!check_port(&a,plans[1].compilation,"GELU",0,0,tile,0));
    NEED(!check_port(&a,plans[1].compilation,"GELU",0,1,tile,0));
    NEED(!check_port(&a,plans[2].compilation,"P10",0,0,X_BYTES,640));
    NEED(!check_port(&a,plans[2].compilation,"P10",1,0,GATE_BYTES,2560));
    NEED(!check_port(&a,plans[2].compilation,"P10",0,1,X_BYTES,640));
    for(unsigned i=0;i<4;i++) NEED(!allocate_pair_buffer40(&a,ports+i,sizes[i]));
    NEED((input=readfile(dir,"bridge-inputs.bin",&len)) && len==4*X_BYTES);
    NEED((output=malloc(X_BYTES)));
    unsigned count=profile?1:2+rounds;
    for(unsigned pass=0;pass<count;pass++) {
        unsigned sample=pass%2;
        u8 *x=input+2*sample*X_BYTES;
        const u16 *want=(const u16 *)(x+X_BYTES);
        Timing t;
        NEED(!run_gh(&a,plans,ports,tile,x,output,&t));
        unsigned misses=0,first=0;
        const u16 *got=(const u16*)output;
        for(unsigned i=0;i<X_BYTES/2;i++) if(got[i]!=want[i]) {
            if(!misses) first=i;
            misses++;
        }
        LOG("GH pass=%u kind=%s sample=%u elements=%d mismatches=%u first=%u got=%04x want=%04x chunks=%u pre_ns=%llu gate_ns=%llu tail_ns=%llu wall_ns=%llu\n",
            pass,profile?"profile":pass<2?"verify":"timed",sample,X_BYTES/2,misses,first,got[first],want[first],
            GATE_BYTES/tile,(unsigned long long)t.pre,(unsigned long long)t.gate,(unsigned long long)t.tail,
            (unsigned long long)t.wall);
        if(pass<2) NEED(!writefile(dir,sample?"GH-output-1.bin":"GH-output-0.bin",output,X_BYTES));
        NEED(!misses);
    }
    rc=0;
done:
    for(unsigned i=0;i<4;i++) free_pair_buffer40(&a,ports+i);
    for(unsigned i=0;i<3;i++) free_pair_plan40(&a,plans+i);
    free(input);free(output);
    if(a.android) dlclose(a.android);
    if(a.lib) dlclose(a.lib);
    return rc;
}

static int number(const char *p,u32 limit,u32 *result) {
    u32 n=0;
    if(!*p) return 1;
    while(*p) {
        if(*p<'0'||*p>'9') return 1;
        n=n*10+(*p++-'0');
        if(n>limit) return 1;
    }
    *result=n;
    return 0;
}

int main(int argc,char **argv) {
    char logpath[1024];
    u32 tile=0,rounds=0;
    if(argc!=5 || number(argv[2],GATE_BYTES,&tile) || number(argv[3],100,&rounds) ||
       (strcmp(argv[4],"run") && strcmp(argv[4],"profile"))) return 64;
    if(!path(logpath,argv[1],"pipeline.log") || !(gate_log=fopen(logpath,"w"))) return 65;
    int rc=run(argv[1],tile,rounds,!strcmp(argv[4],"profile"));
    LOG("EXIT %d\n",rc);
    fclose(gate_log);
    return rc;
}
