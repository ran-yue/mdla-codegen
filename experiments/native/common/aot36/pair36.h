/* AOT36: identical reference-bound programs, alternate scalar / direct SIMD
   CPU bridges. No new MDLA instructions or addresses. */
typedef struct {u64 up,bridge,down,bias,wall;} Time36;
/* A failed unlock leaves ownership uncertain. Stop this isolated process;
   do not retry, submit device work, or release a potentially live mapping. */
static void unlock36(Api*a,Buf*b){int e=a->ahbUnlock(b->h,0);if(e){LOG("AHB_UNLOCK_FAILURE rc=%d\n",e);extern void abort(void);abort();}}
static int copy_in36(Api*a,Buf*b,const void*x){void*p=0;if(a->ahbLock(b->h,0x30,-1,0,&p))return 1;int rc=!p;if(p){if(x)memcpy(p,x,b->n);else memset(p,0xff,b->n);}unlock36(a,b);return rc;}
static int compute36(Api*a,Linear*l,Buf*b,u64*t){int rc=1;H e=0;QUIET(a->exec(l->c,&e));NEED(e);QUIET(a->inMem(e,0,0,b[0].mem,0,b[0].n));QUIET(a->outMem(e,0,0,b[1].mem,0,b[1].n));u64 s=now();int ce=a->compute(e);u64 z=now();NEED(!ce&&z>s);*t=z-s;rc=0;done:if(e)a->execFree(e);return rc;}
static int copied_call36(Api*a,Linear*l,Buf*b,const Half*x,Half*y,u64*t){
 if(copy_in36(a,&b[0],x)||copy_in36(a,&b[1],0)||compute36(a,l,b,t))return 1;
 void*p=0;if(a->ahbLock(b[1].h,3,-1,0,&p))return 1;
 int rc=!p;if(p)memcpy(y,p,b[1].n);unlock36(a,&b[1]);return rc;
}
static int scalar36(Api*a,const char*d,const char*tag,Linear*up,Linear*dn,Buf*ub,Buf*db,const Half*x,Half*u,Half*y,const Half*b,const Half*c,const Half*lut,int sample,Time36*t){
 u64 s=now(),p,q,r,z;int rc=1;memset(u,0xff,ub[1].n);memset(y,0xff,db[1].n);
 NEED(!copied_call36(a,up,ub,x,u,&t->up));p=now();if(sample>=0)NEED(!write_witness(d,tag,"up",sample,u,ub[1].n));
 NEED(!bridge(u,b,lut));q=now();if(sample>=0)NEED(!write_witness(d,tag,"mid",sample,u,db[0].n));
 NEED(!copied_call36(a,dn,db,u,y,&t->down));r=now();if(sample>=0)NEED(!write_witness(d,tag,"down",sample,y,db[1].n));
 NEED(!add_bias(y,c));z=now();if(sample>=0)NEED(!write_witness(d,tag,"final",sample,y,db[1].n));
 NEED(s<=p&&p<=q&&q<=r&&r<=z);t->bridge=q-p;t->bias=z-r;t->wall=z-s;rc=0;done:return rc;
}
static int direct36(Api*a,const char*d,const char*tag,Linear*up,Linear*dn,Buf*ub,Buf*db,const Half*x,Half*y,const Half*b,const Half*c,const Half*lut,int sample,int threads,Time36*t){
 int rc=1,ul=0,il=0,ol=0;void *u=0,*mid=0,*o=0;u64 s=now(),p,q,r,z;
 NEED(!copy_in36(a,&ub[0],x)&&!copy_in36(a,&ub[1],0));NEED(!compute36(a,up,ub,&t->up));p=now();
 QUIET(a->ahbLock(ub[1].h,3,-1,0,&u));ul=1;NEED(u);
 QUIET(a->ahbLock(db[0].h,0x33,-1,0,&mid));il=1;NEED(mid&&mid!=u);
 if(sample>=0)NEED(!write_witness(d,tag,"up",sample,u,ub[1].n));
 NEED(!dispatch36(u,mid,b,lut,M,F,threads,0));
 if(sample>=0)NEED(!write_witness(d,tag,"mid",sample,mid,db[0].n));
 unlock36(a,&db[0]);il=0;unlock36(a,&ub[1]);ul=0;
 q=now();NEED(!copy_in36(a,&db[1],0));NEED(!compute36(a,dn,db,&t->down));r=now();
 QUIET(a->ahbLock(db[1].h,0x33,-1,0,&o));ol=1;NEED(o);
 if(sample>=0)NEED(!write_witness(d,tag,"down",sample,o,db[1].n));
 NEED(!dispatch36(o,o,c,0,M,C,threads,1));memcpy(y,o,db[1].n);
 if(sample>=0)NEED(!write_witness(d,tag,"final",sample,y,db[1].n));
 unlock36(a,&db[1]);ol=0;z=now();NEED(s<=p&&p<=q&&q<=r&&r<=z);
 t->bridge=q-p;t->bias=z-r;t->wall=z-s;rc=0;
 done:if(il)unlock36(a,&db[0]);if(ul)unlock36(a,&ub[1]);if(ol)unlock36(a,&db[1]);return rc;
}
static int run_pair36(Api*a,const char*d,const char*g,int mask){
 int rc=1;Linear up={0},dn={0};Buf ub[2]={0},db[2]={0};char tag[64],ut[64],dt[64];Half *b=0,*c=0,*x=0,*u=0,*y=0,*last=0,*lut=0;
 const char*names[]={"SCALAR","SIMD1","SIMD4"};int threads[]={0,1,4};size_t xb=bytes(M,C),ubn=bytes(M,2*F);
 snprintf(ut,sizeof ut,"%s-%s-UP",g,mask&1?"OFF":"ON");snprintf(dt,sizeof dt,"%s-%s-DOWN",g,mask&2?"OFF":"ON");
 snapshot(g,"before_load");NEED((b=read_tensor(d,g,"up-bias",bytes(1,2*F)))&&(c=read_tensor(d,g,"down-bias",bytes(1,C))));
 NEED(!fp_mode36());NEED(!prepare_raw(a,&up,d,ut,C,2*F));NEED(!prepare_raw(a,&dn,d,dt,F,C));
 NEED(!raw_buf(a,up.c,0,C,&ub[0])&&!raw_buf(a,up.c,1,2*F,&ub[1])&&!raw_buf(a,dn.c,0,F,&db[0])&&!raw_buf(a,dn.c,1,C,&db[1]));
 snapshot(g,"compiled_pair");NEED((x=malloc(xb))&&(u=malloc(ubn))&&(y=malloc(xb))&&(last=malloc(xb))&&(lut=make_lut()));
 NEED(!selftest36(lut));LOG("BRIDGE_SELFTEST %s finite_fp16=63488 PASS\n",g);
 for(int sample=0;sample<2;sample++){
  input_fill(x,sample);
  for(int v=0;v<3;v++){Time36 t={0};snprintf(tag,sizeof tag,"%s-%s",g,names[v]);
   NEED(!(v?direct36(a,d,tag,&up,&dn,ub,db,x,y,b,c,lut,sample,threads[v],&t):scalar36(a,d,tag,&up,&dn,ub,db,x,u,y,b,c,lut,sample,&t)));
   if(!v)memcpy(last,y,xb);else NEED(!memcmp(last,y,xb));
  }
 }
 /* One untimed warmup each, then six rounds, balanced order (all 6 permutations).
    Each timed round uses same input, same pair and same AHB allocations. */
 input_fill(x,0);
 {Time36 t={0};NEED(!scalar36(a,d,g,&up,&dn,ub,db,x,u,y,b,c,lut,-1,&t));memcpy(last,y,xb);
 for(int v=1;v<3;v++){NEED(!direct36(a,d,g,&up,&dn,ub,db,x,y,b,c,lut,-1,threads[v],&t));NEED(!memcmp(last,y,xb));}}
 const int order[6][3]={{0,1,2},{1,2,0},{2,0,1},{0,2,1},{2,1,0},{1,0,2}};
 for(int round=0;round<6;round++)for(int j=0;j<3;j++){
  int v=order[round][j];Time36 t={0};snprintf(tag,sizeof tag,"%s-%s",g,names[v]);
  NEED(!(v?direct36(a,d,tag,&up,&dn,ub,db,x,y,b,c,lut,-1,threads[v],&t):scalar36(a,d,tag,&up,&dn,ub,db,x,u,y,b,c,lut,-1,&t)));
  NEED(!memcmp(last,y,xb));LOG("PAIR_TIMING %s round=%d slot=%d up_ns=%llu bridge_ns=%llu down_ns=%llu bias_ns=%llu wall_ns=%llu\n",tag,round,j,(unsigned long long)t.up,(unsigned long long)t.bridge,(unsigned long long)t.down,(unsigned long long)t.bias,(unsigned long long)t.wall);
 }
 snapshot(g,"after_executions");LOG("PAIR_PASS %s\n",g);rc=0;
 done:for(int i=0;i<2;i++){free_buf(a,&ub[i]);free_buf(a,&db[i]);}free_linear(a,&up);free_linear(a,&dn);free((void*)up.w);free((void*)dn.w);free(b);free(c);free(x);free(u);free(y);free(last);free(lut);snapshot(g,"after_release");LOG("PAIR_RELEASE %s rc=%d\n",g,rc);return rc;
}
