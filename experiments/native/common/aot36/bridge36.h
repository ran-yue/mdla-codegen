/* Exact-boundary bridge. Separate source/destination, disjoint row workers.
   ARM64 binary uses FP16 SIMD, not relaxed precision. No FPCR mutation. */
#ifdef __ANDROID__
#include <arm_neon.h>
typedef unsigned long Thread36;
extern int pthread_create(Thread36*,const void*,void*(*)(void*),void*);
extern int pthread_join(Thread36,void**);
#else
#include <pthread.h>
typedef pthread_t Thread36;
#endif
static int fp_mode36(void){
#ifdef __aarch64__
 u64 fpcr;__asm__ volatile("mrs %0, fpcr":"=r"(fpcr));
 /* FIZ/AH, FZ16, rounding mode, FZ, AHP. Require standard RN, gradual underflow. */
 return (fpcr & ((u64)3 | ((u64)1<<19) | ((u64)3<<22) | ((u64)1<<24) | ((u64)1<<26)))!=0;
#else
 return 0;
#endif
}
typedef struct {const Half *src,*bias,*lut;Half*dst;u32 begin,end,width;int is_bias,rc;} Work36;
#ifdef __ANDROID__
static uint16x8_t loadbits36(const Half*p){uint16x8_t v;__builtin_memcpy(&v,p,16);return v;}
static void storebits36(Half*p,uint16x8_t v){__builtin_memcpy(p,&v,16);}
static int finite8_36(uint16x8_t v){return vmaxvq_u16(vandq_u16(v,vdupq_n_u16(0x7c00)))!=0x7c00;}
static u16 bits36(Half h){u16 b;__builtin_memcpy(&b,&h,2);return b;}
#endif
static void* worker36(void*arg){Work36*w=arg;w->rc=1;if(fp_mode36())return 0;u32 f=w->width;
 for(u32 r=w->begin;r<w->end;r++){
  const Half*s=w->src+(size_t)r*f*(w->is_bias?1:2);Half*d=w->dst+(size_t)r*f;u32 j=0;
#ifdef __ANDROID__
  for(;j+8<=f;j+=8){
   uint16x8_t sv=loadbits36(s+j),bv=loadbits36(w->bias+j);if(!finite8_36(sv)||!finite8_36(bv))return 0;
   uint16x8_t v=vreinterpretq_u16_f16(vaddq_f16(vreinterpretq_f16_u16(sv),vreinterpretq_f16_u16(bv)));if(!finite8_36(v))return 0;
   if(!w->is_bias){
    uint16x8_t sg=loadbits36(s+f+j),bg=loadbits36(w->bias+f+j);if(!finite8_36(sg)||!finite8_36(bg))return 0;
    uint16x8_t g=vreinterpretq_u16_f16(vaddq_f16(vreinterpretq_f16_u16(sg),vreinterpretq_f16_u16(bg)));if(!finite8_36(g))return 0;
    uint16x8_t q={bits36(w->lut[vgetq_lane_u16(g,0)]),bits36(w->lut[vgetq_lane_u16(g,1)]),bits36(w->lut[vgetq_lane_u16(g,2)]),bits36(w->lut[vgetq_lane_u16(g,3)]),bits36(w->lut[vgetq_lane_u16(g,4)]),bits36(w->lut[vgetq_lane_u16(g,5)]),bits36(w->lut[vgetq_lane_u16(g,6)]),bits36(w->lut[vgetq_lane_u16(g,7)])};
    v=vreinterpretq_u16_f16(vmulq_f16(vreinterpretq_f16_u16(v),vreinterpretq_f16_u16(q)));if(!finite8_36(v))return 0;
   }storebits36(d+j,v);
  }
#endif
  for(;j<f;j++){
   if(!finite_half(s[j])||!finite_half(w->bias[j]))return 0;
   Half v=(Half)((float)s[j]+(float)w->bias[j]);if(!finite_half(v))return 0;
   if(!w->is_bias){if(!finite_half(s[f+j])||!finite_half(w->bias[f+j]))return 0;Half g=(Half)((float)s[f+j]+(float)w->bias[f+j]);u16 bits;if(!finite_half(g))return 0;memcpy(&bits,&g,2);v=(Half)((float)v*(float)w->lut[bits]);if(!finite_half(v))return 0;}d[j]=v;
  }
 }w->rc=0;return 0;
}
static int dispatch36(const Half*src,Half*dst,const Half*b,const Half*lut,u32 rows,u32 width,int n,int is_bias){
 if(!src||!dst||!b||(!is_bias&&!lut)||(!is_bias&&src==dst)||!rows||!width||rows>4096||width>5120||n<1||n>4||n>(int)rows)return 1;
 size_t sn=(size_t)rows*width*2*(is_bias?1:2),dn=(size_t)rows*width*2;
 __UINTPTR_TYPE__ sa=(__UINTPTR_TYPE__)src,da=(__UINTPTR_TYPE__)dst;
 if(sa+sn<sa||da+dn<da||((!is_bias||src!=dst)&&sa<da+dn&&da<sa+sn))return 1;
 /* Bounds above reflect actual GH/GL gate. Bias may be in-place; otherwise
    caller supplies distinct AHB ranges. No parallel in-place compaction. */
 Work36 w[4];Thread36 t[3];int started=0,rc=0;
 for(int i=0;i<n;i++)w[i]=(Work36){src,b,lut,dst,(u32)((u64)i*rows/n),(u32)((u64)(i+1)*rows/n),width,is_bias,1};
 for(int i=1;i<n;i++){if(pthread_create(&t[started],0,worker36,&w[i])){rc=1;break;}started++;}
 if(!rc)worker36(&w[0]);
 /* All successfully created workers have valid joinable handles. If join
    unexpectedly fails, abort instead of releasing their live buffers. */
 for(int i=0;i<started;i++)if(pthread_join(t[i],0)){
#ifdef __ANDROID__
  extern void abort(void);abort();
#else
  abort();
#endif
 }
 for(int i=0;i<n;i++)rc|=w[i].rc;return rc;
}

/* Executed on the phone before using the optimized kernel for MDLA output.
   All finite half encodings exercise the exact LUT gather path; bias addition
   also exercises subnormals and midpoint/carry cases. No performance claim. */
static int selftest36(const Half*lut){
 const u32 rows=124,width=512;size_t n=(size_t)rows*width;int rc=1;
 Half *src=malloc(4*n),*dst=malloc(2*n),*b=calloc(2*width,2);
 if(!src||!dst||!b)goto done;
 size_t k=0;for(u32 i=0;i<65536;i++){if((i&0x7c00)==0x7c00)continue;u16 bits=(u16)i;Half h;memcpy(&h,&bits,2);size_t r=k/width,j=k%width;src[r*2*width+j]=(Half)1;src[r*2*width+width+j]=h;k++;}
 if(k!=n||dispatch36(src,dst,b,lut,rows,width,4,0))goto done;
 for(size_t i=0;i<n;i++){size_t r=i/width,j=i%width;Half h=(Half)((float)src[r*2*width+width+j]+0.0f);u16 bits;memcpy(&bits,&h,2);Half expected=(Half)((float)lut[bits]);if(memcmp(&expected,dst+i,2))goto done;}
 k=0;for(u32 i=0;i<65536;i++){if((i&0x7c00)==0x7c00)continue;u16 bits=(u16)i;memcpy(src+k++,&bits,2);}
 for(u32 j=0;j<width;j++){u16 bits=(u16)((j*129u)&0x3fffu);if(j&1)bits|=0x8000u;memcpy(b+j,&bits,2);}
 if(dispatch36(src,dst,b,0,rows,width,1,1))goto done;
 for(size_t i=0;i<n;i++){Half expected=(Half)((float)src[i]+(float)b[i%width]);if(memcmp(&expected,dst+i,2))goto done;}
 rc=0;done:free(src);free(dst);free(b);return rc;
}
