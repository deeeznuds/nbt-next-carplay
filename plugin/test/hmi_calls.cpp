typedef long off_t; typedef long ssize_t;
#define O_RDONLY 0
#define SEEK_SET 0
static long sc(long n,long a,long b,long c){ long r; __asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory"); return r; }
static unsigned slen(const char* s){ unsigned n=0; while(s[n])++n; return n; }
static void say(const char* s){ sc(4,1,(long)s,slen(s)); }
static void num(const char* s,long v){ char b[24]; int i=23; b[i]=0; unsigned long u=v<0?-v:v; do{b[--i]='0'+u%10;u/=10;}while(u); if(v<0)b[--i]='-'; say(s); say(" "); say(b+i); say("\n"); }
static int bad=0;
static void ck(bool ok,const char* what){ say(ok?"ok  : ":"FAIL: "); say(what); say("\n"); if(!ok)bad=1; }
static int streq(const char* a,const char* b){ while(*a&&*a==*b){++a;++b;} return *a==*b; }
static int open(const char* p,int){ if(!streq(p,"/proc/self/as")){ say("unexpected open\n"); return -1; } return (int)sc(5,(long)"/proc/self/mem",0,0); }
static off_t lseek(int fd,off_t o,int w){ return sc(19,fd,o,w); }
static ssize_t read(int fd,void* b,unsigned n){ return sc(3,fd,(long)b,n); }
static int close(int fd){ return (int)sc(6,fd,0,0); }
static int memcmp(const void* a,const void* b,unsigned n){ const unsigned char* x=(const unsigned char*)a; const unsigned char* y=(const unsigned char*)b; for(unsigned i=0;i<n;++i) if(x[i]!=y[i]) return x[i]<y[i]?-1:1; return 0; }
namespace hmi {
#include "hmi_block.inc"
}
struct MapArgs { unsigned long addr,len,prot,flags,fd,off; };
static long map(unsigned long addr,unsigned long len,int fd,unsigned long off){ MapArgs a={addr,len,7,(fd<0?0x22:0x02)|0x10,(unsigned long)fd,off}; return sc(90,(long)&a,0,0); }
static unsigned g_sm[256], g_ctx[32], g_integrator[128], g_dispatcher[4], g_dispatcherVt[32], g_node[16];
static long g_threadOfDispatcher=1234;
static long dispatcherThread(void*){ return g_threadOfDispatcher; }
static int g_reqState=0, g_reqHist=0, g_reqFlag=0, g_reqTreeFlag=0, g_reqCalls=0; static void* g_reqThis=0; static bool g_reqAnswer=true;
static bool fakeRequest(void* self,int state,bool hist){
    ++g_reqCalls; g_reqThis=self; g_reqState=state; g_reqHist=hist;
    g_reqFlag=((unsigned char*)self)[0x33]; g_reqTreeFlag=((unsigned char*)self)[0x6c+0x7c];
    return g_reqAnswer; }
extern "C" void _start(void){
    int fd=(int)sc(5,(long)HMI_BIN,0,0);
    ck(fd>=0,"HmiMain3D opened");
    ck(map(0x08048000,0x180e000,fd,0)==0x08048000,"text and read-only data mapped at the link address");
    ck(map(0x09856000,0x69000,fd,0x180d000)==0x09856000,"data mapped at the link address");
    ck(map(0x098bf000,0xfe000,-1,0)==0x098bf000,"bss mapped");
    for(unsigned char* p=(unsigned char*)0x098befa0;p<(unsigned char*)0x098bf000;++p)*p=0;
    unsigned char* th=(unsigned char*)0x89ac16e; th[0]=0xb8; th[1]=0xd2; th[2]=0x04; th[3]=0; th[4]=0; th[5]=0xc3;
    for(int i=0;i<32;++i)g_dispatcherVt[i]=0; g_dispatcherVt[0x44/4]=(unsigned)&dispatcherThread; g_dispatcher[0]=(unsigned)g_dispatcherVt;
    g_integrator[0]=0x960bd00; g_integrator[0x198/4]=(unsigned)g_dispatcher;
    g_ctx[0]=0x96217a0; g_ctx[1+10]=(unsigned)g_sm;
    g_sm[0]=0x9619228; g_sm[(0x6c+0x78)/4]=(unsigned)g_node; g_node[0x20/4]=1300;
    ck(hmi::find()==1,"framework not initialised yet: transient code 1");
    *(unsigned char*)0x98c0f50=1;
    ck(hmi::find()==2,"no context yet: transient code 2");
    *(unsigned*)0x98c101c=(unsigned)g_ctx;
    ck(hmi::find()==3,"no integrator yet: transient code 3");
    *(unsigned*)0x99a17cc=(unsigned)g_integrator;
    g_integrator[0]=0x960bd04; ck(hmi::find()==-3,"integrator of another class: refused");
    g_integrator[0]=0x960bd00;
    g_threadOfDispatcher=99; ck(hmi::find()==-4,"called from another thread: refused");
    g_threadOfDispatcher=1234;
    g_ctx[0]=(unsigned)g_dispatcherVt; ck(hmi::find()==-5,"context with a vtable outside the HMI: refused");
    g_ctx[0]=0x96217a0;
    g_ctx[1+10]=0; ck(hmi::find()==4,"no state manager service yet: transient code 4");
    g_ctx[1+10]=(unsigned)g_sm;
    g_sm[0]=0x9619348; ck(hmi::find()==-7,"state manager of another class: refused");
    g_sm[0]=0x9619228;
    unsigned char keep=*(unsigned char*)0x8984890; *(unsigned char*)0x8984890=keep^1;
    ck(hmi::find()==-1,"another HmiMain3D (code differs): refused");
    *(unsigned char*)0x8984890=keep;
    ck(hmi::find()==0,"everything matches: state manager found");
    ck(hmi::g_stateManager==(void*)g_sm,"the state manager is the one the context returns");
    ck(hmi::onThread(),"HMI thread recognised");
    g_threadOfDispatcher=99; ck(!hmi::onThread(),"other thread recognised"); g_threadOfDispatcher=1234;
    ck(hmi::focus()==1300,"focus state read through the real getFocusStateID");
    g_node[0x20/4]=858; ck(hmi::focus()==858,"focus state follows the tree");
    g_sm[(0x6c+0x78)/4]=0; ck(hmi::focus()==0,"no focus node: 0"); g_sm[(0x6c+0x78)/4]=(unsigned)g_node;
    ck(!hmi::busy(),"state manager idle");
    ((unsigned char*)g_sm)[0x2f]=1; ck(hmi::busy(),"request in progress: busy"); ((unsigned char*)g_sm)[0x2f]=0;
    ((unsigned char*)g_sm)[0x30]=1; ck(hmi::busy(),"queued request in progress: busy"); ((unsigned char*)g_sm)[0x30]=0;
    *(unsigned*)(0x9619228+0x2c)=(unsigned)&fakeRequest;
    bool r=hmi::force(1300);
    ck(r&&g_reqCalls==1,"real forceState ran and called requestState once");
    ck(g_reqThis==(void*)g_sm&&g_reqState==1300&&g_reqHist==1,"requestState got the state manager, the state and history=1");
    ck(g_reqFlag==1&&g_reqTreeFlag==1,"priority check switched off during the request");
    ck(((unsigned char*)g_sm)[0x33]==0&&((unsigned char*)g_sm)[0x6c+0x7c]==0,"priority check switched on again afterwards");
    g_reqAnswer=false; r=hmi::force(77);
    ck(!r&&g_reqCalls==2&&g_reqState==77,"refused request: false comes back");
    say(bad?"RESULT: FAIL\n":"RESULT: PASS\n");
    sc(1,bad,0,0);
}
