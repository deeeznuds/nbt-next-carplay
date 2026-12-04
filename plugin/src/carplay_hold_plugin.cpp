// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Based on aa_entry_plugin.cpp of nbt-android-auto (https://github.com/mbalous/nbt-android-auto) and NBT-AAD's rhmiapp (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto).
// Required Notice: Copyright (c) 2026 the NBT Android Auto contributors
// Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <pthread.h>
#include <dlfcn.h>
#include <signal.h>
#ifdef __QNXNTO__
#include <spawn.h>
#endif
namespace bmw {
template<class T> class BasicString {
public:
    BasicString(const T*);
    BasicString(const BasicString&);
    ~BasicString();
private:
    T* data_;
};
class Runnable {
public:
    virtual ~Runnable() {}
    virtual void run() = 0;
};
class IDispatcher; class Bundle; class IPluginApp;
class Parcel {
public:
    explicit Parcel(bool);
    bool readBool(bool&) const;
    void setDataPos(unsigned);
private:
    uint32_t storage_[5];
};
template<class R,class A1,class A2,class A3,class A4> struct Delegate {
    void* object;
    R (*stub)(void*,A1);
};
typedef Delegate<bool,const Parcel&,void,void,void> ActionDelegate;
typedef Delegate<bool,const BasicString<unsigned short>&,void,void,void> CdsDelegate;
class TextID {
public:
    explicit TextID(unsigned id);
private:
    uint32_t storage_[4];
};
class PluginApp {
public:
    PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&);
    ~PluginApp();
    void post(Runnable*,unsigned);
    void triggerEvent(unsigned);
    void updateModel(unsigned,const TextID&);
    void addHandler(unsigned,unsigned,const ActionDelegate&);
    void setProperty(unsigned,unsigned,const Parcel&);
private:
    uint32_t opaque_[1024];
};
}
namespace hmi {
#ifdef __QNXNTO__
const unsigned kFwGuard=0x98c0f50, kFwContext=0x98c101c, kIntegrator=0x99a17cc;
const unsigned kStateManagerVtable=0x9619228, kIntegratorVtable=0x960bd00;
const unsigned kForceState=0x8984888, kRequestState=0x8989ab8, kFocusStateId=0x898d916, kOtherThread=0x891acfe;
const unsigned kTextFirst=0x805b5e0, kTextEnd=0x94472a0, kRodataFirst=0x94472c0, kRodataEnd=0x985f444;
const unsigned kStateManagerService=10, kTreeOffset=0x6c, kBusyOffset=0x2f, kQueuedOffset=0x30;
const int kFocusRoot=-0x400;
const unsigned kCodeBytes=24;
const unsigned char kForceStateCode[kCodeBytes]={0x55,0x89,0xe5,0x53,0x83,0xec,0x1c,0x8b,0x5d,0x08,0x6a,0x01,0x53,0xe8,0xcc,0xff,0xff,0xff,0x83,0xc4,0x0c,0x8b,0x03,0x6a};
const unsigned char kRequestStateCode[kCodeBytes]={0x55,0x89,0xe5,0x57,0x56,0x53,0x81,0xec,0xac,0x00,0x00,0x00,0x8b,0x5d,0x08,0x8a,0x45,0x10,0x88,0x85,0x57,0xff,0xff,0xff};
const unsigned char kFocusStateIdCode[kCodeBytes]={0x55,0x89,0xe5,0x83,0xec,0x08,0x8b,0x55,0x08,0x8b,0x45,0x0c,0x83,0xf8,0xfb,0x74,0x23,0x7f,0x0e,0x3d,0x00,0xfc,0xff,0xff};
const unsigned char kOtherThreadCode[kCodeBytes]={0x55,0x89,0xe5,0x53,0x83,0xec,0x04,0xe8,0x64,0x14,0x09,0x00,0x89,0xc3,0x8b,0x45,0x08,0x8b,0x80,0x98,0x01,0x00,0x00,0x83};
void* g_stateManager=0;
void* g_integrator=0;
bool peek(unsigned at,void* out,unsigned n) {
    int fd=open("/proc/self/as",O_RDONLY);
    if(fd<0)return false;
    const bool ok=lseek(fd,(off_t)at,SEEK_SET)==(off_t)at&&read(fd,out,n)==(ssize_t)n;
    close(fd);
    return ok;
}
bool same(unsigned at,const unsigned char* code) {
    unsigned char b[kCodeBytes];
    if(!peek(at,b,kCodeBytes))return false;
    for(unsigned i=0;i<kCodeBytes;++i)if(b[i]!=code[i])return false;
    return true;
}
bool slot(unsigned vtable,unsigned offset,unsigned fn) { unsigned v=0; return peek(vtable+offset,&v,4)&&v==fn; }
int find() {
    if(g_stateManager)return 0;
    if(!same(kForceState,kForceStateCode)||!same(kRequestState,kRequestStateCode))return -1;
    if(!same(kFocusStateId,kFocusStateIdCode)||!same(kOtherThread,kOtherThreadCode))return -1;
    if(!slot(kStateManagerVtable,0x34,kForceState)||!slot(kStateManagerVtable,0x2c,kRequestState))return -2;
    if(!slot(kIntegratorVtable,0x7c,kOtherThread))return -2;
    unsigned char guard=0; unsigned ctx=0,integrator=0,vt=0,get=0;
    if(!peek(kFwGuard,&guard,1)||!guard)return 1;
    if(!peek(kFwContext,&ctx,4)||!ctx)return 2;
    if(!peek(kIntegrator,&integrator,4)||!integrator)return 3;
    if(!peek(integrator,&vt,4)||vt!=kIntegratorVtable)return -3;
    if(((bool(*)(void*))kOtherThread)((void*)integrator))return -4;
    if(!peek(ctx,&vt,4)||vt<kRodataFirst||vt>=kRodataEnd)return -5;
    if(!peek(vt+0x10,&get,4)||get<kTextFirst||get>=kTextEnd)return -6;
    void* const sm=((void*(*)(void*,unsigned))get)((void*)ctx,kStateManagerService);
    if(!sm)return 4;
    if(!peek((unsigned)sm,&vt,4)||vt!=kStateManagerVtable)return -7;
    g_integrator=(void*)integrator;
    g_stateManager=sm;
    return 0;
}
bool onThread() { return g_integrator&&!((bool(*)(void*))kOtherThread)(g_integrator); }
int focus() { return ((int(*)(void*,int))kFocusStateId)((char*)g_stateManager+kTreeOffset,kFocusRoot); }
bool busy() { const unsigned char* const s=(const unsigned char*)g_stateManager; return s[kBusyOffset]||s[kQueuedOffset]; }
bool force(int state) { return ((bool(*)(void*,int))kForceState)(g_stateManager,state); }
#else
int find(); bool onThread(); int focus(); bool busy(); bool force(int);
#endif
}
namespace {
const char* const kLive="/dev/shmem/cpd-live";
const char* const kLoading="/dev/shmem/cpd-loading";
const char* const kHold="/dev/shmem/cpd-hold";
const char* const kLeave="/dev/shmem/cpd-leave";
const char* const kRehold="/dev/shmem/cpd-rehold";
const char* const kShow="/dev/shmem/cpd-show";
const char* const kDir="/var/opt/hmi/data/rw/Plugins/NbtCarPlay";
const unsigned kEntryState=10, kHoldState=13, kFocus=1, kVisible=11, kStatusModel=4;
const unsigned kOpenButton=12, kSeparator=14, kPropVisible=3;
const unsigned kRestartAskState=20, kRestartGoState=21;
const unsigned kEvPoolFirst=200, kEvPoolCount=500, kEvPoolUses=1;
const long long kKeptKeyMs=2000;
enum { kTxtNoPhone=2, kTxtRunning=3, kTxtLoading=10 };
void touch(const char* path) { int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0644); if(fd>=0)close(fd); }
void touchSynced(const char* path) { int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0644); if(fd>=0){fsync(fd);close(fd);} }
long now_s() { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (long)t.tv_sec; }
long long now_ms() { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (long long)t.tv_sec*1000+t.tv_nsec/1000000; }
void plog(const char* what,int a=0) {
    const char* const path="/dev/shmem/cpd-plugin.log";
    struct stat st;
    int flags=O_WRONLY|O_CREAT|O_APPEND;
    if(stat(path,&st)==0&&st.st_size>65536)flags=O_WRONLY|O_CREAT|O_TRUNC;
    int fd=open(path,flags,0644);
    if(fd<0)return;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    char line[96]; int n=snprintf(line,sizeof(line),"%ld.%03ld %s %d\n",(long)t.tv_sec,t.tv_nsec/1000000,what,a);
    if(n>0&&write(fd,line,(size_t)n)<0){}
    close(fd);
}
void plogv(const char* what,int a=0) {
    plog(what,a);
    int fd=open("/var/carplay.log",O_WRONLY|O_APPEND);
    if(fd<0)return;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    char line[112]; int n=snprintf(line,sizeof(line),"[%4ld.%02ld] plugin: %s %d\n",(long)t.tv_sec,t.tv_nsec/10000000,what,a);
    if(n>0&&write(fd,line,(size_t)n)<0){}
    close(fd);
}
bool live() { return access(kLive,F_OK)==0; }
bool keptKey() {
    char b[24];
    int fd=open(kRehold,O_RDONLY);
    if(fd<0)return false;
    ssize_t n=read(fd,b,sizeof(b)-1);
    close(fd);
    if(n<=0){unlink(kRehold);return true;}
    b[n]=0;
    const long long age=now_ms()-atoll(b);
    return age>=0&&age<=kKeptKeyMs;
}
int readBoots() {
    char p[160],b[16]; snprintf(p,sizeof(p),"%s/boots",kDir);
    int fd=open(p,O_RDONLY); if(fd<0)return 0;
    ssize_t n=read(fd,b,sizeof(b)-1); close(fd); if(n<=0)return 0; b[n]=0; return atoi(b);
}
void writeBoots(int v) {
    char p[160],b[16]; snprintf(p,sizeof(p),"%s/boots",kDir);
    int fd=open(p,O_WRONLY|O_CREAT|O_TRUNC,0644); if(fd<0)return;
    int n=snprintf(b,sizeof(b),"%d\n",v); if(write(fd,b,(size_t)n)<0){} close(fd);
}
void launchCpd() {
#ifdef __QNXNTO__
    const char* const bin="/fs/sda0/carplay/cpd";
    { struct stat st; if(stat("/var/carplay.log",&st)==0&&st.st_size>1024*1024){truncate("/var/carplay.log",0);plog("log over 1 MB, emptied");} }
    char p[160]; snprintf(p,sizeof(p),"%s/nostart",kDir);
    if(access(p,F_OK)==0){plog("cpd not started: 'nostart' file");return;}
    if(access("/var/carplay_off",F_OK)==0){plog("cpd not started: /var/carplay_off");return;}
    if(access(bin,X_OK)!=0){plog("cpd not started: no binary");return;}
    int nul=open("/dev/null",O_RDONLY);
    int log=open("/var/carplay.log",O_WRONLY|O_CREAT|O_APPEND,0644);
    if(nul<0||log<0){if(nul>=0)close(nul);if(log>=0)close(log);plog("cpd not started: cannot open log");return;}
    int fdmap[3]={nul,log,log};
    struct inheritance inh;
    memset(&inh,0,sizeof(inh));
    inh.flags=SPAWN_SETGROUP|SPAWN_SETSIGDEF|SPAWN_SETSIGMASK|SPAWN_NOZOMBIE;
    inh.pgroup=SPAWN_NEWPGROUP;
    sigfillset(&inh.sigdefault);
    sigemptyset(&inh.sigmask);
    char* argv[]={(char*)bin,(char*)"1280",(char*)"480",(char*)"30",(char*)"cam=1052",0};
    char* envp[]={(char*)"PATH=/bin:/usr/bin:/sbin:/usr/sbin:/opt/sys/bin",(char*)"LD_LIBRARY_PATH=/fs/sda0/lib:/opt/sys/lib",0};
    pid_t pid=spawn(bin,3,fdmap,&inh,argv,envp);
    close(nul);close(log);
    plog("cpd started from the plugin, pid",(int)pid);
#endif
}
bool g_restartAsked=false;
void restartNbt() {
    sync();
#ifdef __QNXNTO__
    const char* const bin="/opt/car/bin/OnOffDSICommander";
    if(access(bin,X_OK)!=0){plogv("restart: no OnOffDSICommander on this head unit");return;}
    int nul=open("/dev/null",O_RDONLY);
    int log=open("/var/carplay.log",O_WRONLY|O_CREAT|O_APPEND,0644);
    if(nul<0||log<0){if(nul>=0)close(nul);if(log>=0)close(log);plog("restart: cannot open log");return;}
    int fdmap[3]={nul,log,log};
    struct inheritance inh;
    memset(&inh,0,sizeof(inh));
    inh.flags=SPAWN_SETGROUP|SPAWN_SETSIGDEF|SPAWN_SETSIGMASK|SPAWN_NOZOMBIE;
    inh.pgroup=SPAWN_NEWPGROUP;
    sigfillset(&inh.sigdefault);
    sigemptyset(&inh.sigmask);
    char* argv[]={(char*)bin,(char*)"appreset",0};
    pid_t pid=spawn(bin,3,fdmap,&inh,argv,environ);
    close(nul);close(log);
    plogv("restart: OnOffDSICommander appreset started, pid",(int)pid);
#else
    touch("/dev/shmem/cpd-restart");
#endif
}
bool restartAskFocus(void*,const bmw::Parcel& p) {
    bool focused=false;p.readBool(focused);
    if(focused){g_restartAsked=true;plog("restart: question page");}
    return true;
}
bool restartGoFocus(void*,const bmw::Parcel& p) {
    bool focused=false;p.readBool(focused);
    if(!focused)return true;
    if(!g_restartAsked){plogv("restart: ignored, the question page was not opened first");return true;}
    g_restartAsked=false;
    plogv("restart: confirmed");
    restartNbt();
    return true;
}
void* bootOkThread(void*) { launchCpd(); sleep(45); writeBoots(0); plog("start survived 45 s, counter cleared"); return 0; }
bool noAuto() { char p[160]; snprintf(p,sizeof(p),"%s/noauto",kDir); return access(p,F_OK)==0; }
bool disabled() { char p[160]; snprintf(p,sizeof(p),"%s/off",kDir); return access(p,F_OK)==0; }

bool g_pdcOn=false, g_back=false, g_leftByHmi=false;
class Entry;
class Watcher : public bmw::Runnable {
public:
    Entry* e; bool prev, later; int backTries;
    Watcher():e(0),prev(false),later(false),backTries(0) {}
    void run();
};
class Checker : public bmw::Runnable {
public:
    Entry* e; bool pending, again, late;
    Checker():e(0),pending(false),again(false),late(false) {}
    void run();
};
class Sampler : public bmw::Runnable {
public:
    Entry* e; bool pending;
    Sampler():e(0),pending(false) {}
    void run();
};
class Backer : public bmw::Runnable {
public:
    Entry* e; bool pending; const char* why;
    Backer():e(0),pending(false),why("") {}
    void run();
};
class Entry : public bmw::Runnable {
public:
    enum HoldResult { kSent, kLater, kRefused };
    enum ForceResult { kForced, kForceLater, kNotForced };
    bmw::PluginApp* app;
    bool stopping, polling, entryFocused, holdFocused, holdVisible, running;
    unsigned shownText, holds, evIdx, evUses;
    int buttonShown;
    bool answered;
    long window; long long lastSideHoldMs, lastHoldMs;
    int holdId, holdSeen, parkId, findTries, forces;
    long forceWindow;
    bool forceOff, forceFound;
    Checker checker;
    Watcher watcher;
    Sampler sampler;
    Backer backer;
    Entry():app(0),stopping(false),polling(false),entryFocused(false),holdFocused(false),holdVisible(false),running(false),
            shownText(0),holds(0),evIdx(0),evUses(0),buttonShown(-1),answered(true),window(0),lastSideHoldMs(-100000),lastHoldMs(-100000),
            holdId(0),holdSeen(0),parkId(0),findTries(0),forces(0),forceWindow(0),forceOff(false),forceFound(false) {
        checker.e=this; watcher.e=this; sampler.e=this; backer.e=this;
    }
    bool hmiReady() {
        if(forceOff)return false;
        const int r=hmi::find();
        if(r==0){
            if(!forceFound){forceFound=true;plogv("force: HMI state manager found");}
            return hmi::onThread();
        }
        if(r<0||++findTries>=120){forceOff=true;plogv("force: off, HMI check",r);}
        return false;
    }
    void noteHold() {
        if(!holdFocused||g_pdcOn||!hmiReady())return;
        const int f=hmi::focus();
        if(f<=0)return;
        if(f!=holdSeen){holdSeen=f;return;}
        if(f!=holdId){holdId=f;plogv("force: hold page state",f);}
    }
    void notePark() {
        if(holdFocused||!g_pdcOn||!hmiReady())return;
        const int f=hmi::focus();
        if(f>0&&f!=holdId&&f!=parkId){parkId=f;plogv("force: parking page state",f);}
    }
    void sampleSoon() { if(!sampler.pending&&!stopping&&app){sampler.pending=true;app->post(&sampler,0);} }
    void backSoon(const char* why) { if(!backer.pending&&!stopping&&app){backer.pending=true;backer.why=why;app->post(&backer,0);} }
    ForceResult force() {
        if(!hmiReady())return kNotForced;
        const int f=hmi::focus();
        if(holdId<=0||parkId<=0){plog("force: pages not known yet, focus state",f);return kNotForced;}
        if(f==holdId)return kForced;
        if(f!=parkId){plog("force: not on the parking page, state",f);return kNotForced;}
        if(hmi::busy()){plog("force: state manager busy");return kForceLater;}
        const long t=now_s();
        if(t-forceWindow>=60){forceWindow=t;forces=0;}
        if(++forces>3){plogv("force: more than 3 in a minute, not forced");return kNotForced;}
        char p[160]; snprintf(p,sizeof(p),"%s/force",kDir);
        touchSynced(p);
        const bool ok=hmi::force(holdId);
        unlink(p);
        plogv("force: hold page requested from the parking page, result",ok?1:0);
        return ok?kForced:kNotForced;
    }
    void showButton(bool on) {
        if(!app||buttonShown==(on?1:0))return;
        buttonShown=on?1:0;
        static bmw::Parcel* value[2]={0,0};
        bmw::Parcel*& v=value[on?1:0];
        if(!v)v=new bmw::Parcel(on);
        v->setDataPos(0);app->setProperty(kOpenButton,kPropVisible,*v);
        v->setDataPos(0);app->setProperty(kSeparator,kPropVisible,*v);
        plog("open button visible",on?1:0);
    }
    HoldResult back(const char* why) {
        if(!g_back||!live()||holdFocused||g_pdcOn)return kRefused;
        if(access(kLeave,F_OK)==0){g_back=false;plogv("back dropped: MENU was pressed");return kRefused;}
        plog(why);
        const ForceResult r=force();
        if(r==kForced)return kSent;
        if(r==kForceLater)return kLater;
        return hold("back: hold",false);
    }
    void check(unsigned delay) { if(!checker.pending&&!stopping&&app){checker.pending=true;app->post(&checker,delay);} }
    void hide(const char* why) { plog(why); unlink(kHold); }
    unsigned holdDelay() const { const long long d=1000-(now_ms()-lastHoldMs); return d<50?50u:(unsigned)d+20u; }
    HoldResult hold(const char* why,bool counted=true) {
        if(g_pdcOn){plog("hold skipped: parking view is on");g_back=true;return kRefused;}
        const long long tm=now_ms();
        if(!answered&&tm-lastHoldMs<1000){plog("hold postponed (one was just sent)");return kLater;}
        lastHoldMs=tm;answered=false;
        const long t=now_s();
        if(t-window>=60){window=t;holds=0;}
        if(counted&&++holds>10){hide("hold refused by loop guard (10/min)");return kRefused;}
        if(evUses>=kEvPoolUses){evIdx=(evIdx+1)%kEvPoolCount;evUses=0;}
        ++evUses;
        const unsigned ev=kEvPoolFirst+evIdx;
        plog(why,(int)holds);
        plog("  focus event",(int)ev);
        app->triggerEvent(ev);
        return kSent;
    }
    void run() {
        if(stopping||!app){polling=false;return;}
        if(!entryFocused&&!holdFocused){polling=false;return;}
        running=live();
        const unsigned text=running?kTxtRunning:access(kLoading,F_OK)==0?kTxtLoading:kTxtNoPhone;
        if(text!=shownText){bmw::TextID tx(text);app->updateModel(kStatusModel,tx);shownText=text;}
        showButton(running);
        if(holdFocused){
            const bool shown=access(kHold,F_OK)==0;
            if(running&&!g_pdcOn&&!shown){touch(kHold);plog("hold page: session is on, CarPlay shown");}
            else if(!running&&shown)hide("hold page: session ended -> hide");
        }
        app->post(this,500);
    }
    void startPolling(unsigned delay) { if(!polling&&!stopping){polling=true;app->post(this,delay);} }
    static bool entryFocus(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool focused=false;p.readBool(focused);
        e->entryFocused=focused;
        plog("entry focus",focused);
        if(focused)g_restartAsked=false;
        if(focused&&!e->stopping){
            unlink(kLeave);e->running=live();e->showButton(e->running);e->startPolling(50);
        }
        return true;
    }
    static bool holdFocus(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool focused=false;p.readBool(focused);
        e->holdFocused=focused;
        plog("hold focus",focused);
        if(focused){
            unlink(kLeave);e->checker.again=false;g_leftByHmi=false;e->answered=true;e->watcher.backTries=0;
            if(g_pdcOn)g_back=true; else{if(g_back)plogv("hold page has the focus, back done");g_back=false;if(live())touch(kHold);}
            e->startPolling(500);
            e->sampleSoon();
        }else{e->holdSeen=0;e->checker.late=false;e->check(0);}
        return true;
    }
    static bool holdVisibility(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool visible=false;p.readBool(visible);
        e->holdVisible=visible;
        return true;
    }
};
void Sampler::run() {
    pending=false;
    if(!e||e->stopping||!e->app)return;
    e->noteHold();e->notePark();
}
void Backer::run() {
    pending=false;
    if(!e||e->stopping||!e->app)return;
    e->back(why);
}
void Checker::run() {
    pending=false;
    if(!e||e->stopping||!e->app)return;
    if(e->holdFocused){again=false;return;}
    e->running=live();
    if(unlink(kLeave)==0){unlink(kRehold);again=false;g_back=false;g_leftByHmi=false;e->hide("check: leave key");return;}
    if(g_pdcOn){again=false;g_back=true;e->hide("check: parking view");return;}
    const bool kept=again||keptKey();
    again=false;
    if(e->running&&kept){
        if(e->hold("check: kept key -> hold",false)==Entry::kLater){again=true;e->check(e->holdDelay());}
        return;
    }
    if(e->running&&e->holdVisible){
        const long long tm=now_ms();
        if(tm-e->lastSideHoldMs>=1500){e->lastSideHoldMs=tm;e->hold("check: side panel/popup -> hold");}
        else plog("check: side panel/popup, waiting");
        return;
    }
    if(!late){late=true;e->check(150);return;}
    g_leftByHmi=true;
    plogv("hold page left without MENU");
    e->hide("check: page left");
}
void Watcher::run() {
    if(!e||e->stopping||!e->app)return;
    const bool cur=live();
    if(cur!=prev||e->buttonShown<0)e->showButton(cur);
    e->noteHold();e->notePark();
    if(cur&&!prev){
        plogv("auto: CarPlay session started");
        if(g_pdcOn)g_back=true;
        else if(!e->holdFocused&&access(kLeave,F_OK)!=0&&e->hold("auto: hold")==Entry::kLater)later=true;
    }
    if(!cur&&prev){g_back=false;g_leftByHmi=false;later=false;}
    prev=cur;
    if(unlink(kShow)==0&&cur){
        plogv("camera window closed, parking view on",g_pdcOn?1:0);
        if(!e->holdFocused){if(g_leftByHmi)g_back=true;if(e->back("camera gone")!=Entry::kRefused)backTries=1;}
    }
    if(later){later=false;if(!e->holdFocused&&!g_pdcOn&&access(kLeave,F_OK)!=0)e->hold("auto: hold");}
    if(g_back&&cur&&!g_pdcOn&&!e->holdFocused&&backTries>0){
        ++backTries;
        if(backTries<=40||backTries%4==0)e->back("back: again");
        if(backTries==41)plogv("back: the HMI has not taken 20 requests, asking every 2 s now");
    }
    if(!g_back)backTries=0;
    e->app->post(this,500);
}
Entry entry;
bool onPdc(void*,const bmw::BasicString<unsigned short>& v) {
    const unsigned short* p=*reinterpret_cast<const unsigned short* const*>(&v);
    char text[64]; size_t n=0;
    while(p&&p[n]&&n<sizeof(text)-1){text[n]=p[n]<0x80?(char)p[n]:'?';++n;}
    text[n]=0;
    const char* d=text; while(*d&&(*d<'0'||*d>'9'))++d;
    const int st=*d?atoi(d):-1;
    static int last=-100;
    if(st==last)return true;
    last=st;
    plogv("PDCStatus",st);
    if(st==1){
        g_pdcOn=true;
        if(access(kHold,F_OK)==0||entry.holdFocused||g_leftByHmi)g_back=true;
        plogv("parking view on, back wanted",g_back?1:0);
        if(access(kHold,F_OK)==0)entry.hide("parking view on -> hide");
        entry.sampleSoon();
    }else if(g_pdcOn){
        g_pdcOn=false;
        plogv("parking view off, back wanted",g_back?1:0);
        if(g_back&&live()){
            if(entry.holdFocused){g_back=false;touch(kHold);plogv("parking view off: CarPlay shown again");}
            else{plogv("back: asking the HMI");entry.watcher.backTries=1;entry.backSoon("parking view off");}
        }
    }
    return true;
}
class CdsSubscribe : public bmw::Runnable {
public:
    bmw::PluginApp* app;
    CdsSubscribe():app(0) {}
    void run() {
        if(!app)return;
        typedef void (*AddFn)(bmw::PluginApp*,bmw::BasicString<char>&,unsigned,const bmw::CdsDelegate&);
        const char* const sym="_ZN3bmw9PluginApp33cdsAddPropertyChangedEventHandlerERNS_11BasicStringIcEEjRKNS_8DelegateIbRKNS1_ItEEvvvEE";
        AddFn fn=(AddFn)dlsym(RTLD_DEFAULT,sym);
        if(!fn){void* h=dlopen("libAppFramework.A.so",RTLD_NOW);if(h)fn=(AddFn)dlsym(h,sym);}
        if(!fn){plog("parking sensors: no CDS handler function in this HMI");return;}
        bmw::BasicString<char> name("sensors.PDCStatus");
        bmw::CdsDelegate d={app,&onPdc};
        fn(app,name,0,d);
        plog("parking sensors: CDS handler for sensors.PDCStatus registered");
    }
};
CdsSubscribe g_cds;
bool created=false;
bmw::IPluginApp* create(bmw::IDispatcher& d,const char* name,const bmw::Bundle& p,const bmw::Bundle& c) {
    if(created)return 0;
    unlink(kHold);
    if(disabled()){plog("disabled by the 'off' file");return 0;}
    int boots=readBoots();
    if(boots>=3){plog("three short HMI runs in a row: plugin stays off (remove 'boots' to try again)",boots);return 0;}
    writeBoots(boots+1);
    plog("create, start count",boots+1);
    bmw::PluginApp* app=new bmw::PluginApp(d,bmw::BasicString<char>(name),p,c);
    entry.app=app;entry.stopping=false;entry.polling=false;
    entry.checker.e=&entry;entry.checker.pending=false;entry.checker.again=false;entry.buttonShown=-1;
    entry.entryFocused=entry.holdFocused=entry.holdVisible=false;
    bmw::ActionDelegate onEntry={&entry,&Entry::entryFocus};
    bmw::ActionDelegate onHold={&entry,&Entry::holdFocus};
    bmw::ActionDelegate onHoldVisible={&entry,&Entry::holdVisibility};
    app->addHandler(kEntryState,kFocus,onEntry);
    app->addHandler(kHoldState,kFocus,onHold);
    app->addHandler(kHoldState,kVisible,onHoldVisible);
    bmw::ActionDelegate onRestartAsk={&entry,&restartAskFocus};
    bmw::ActionDelegate onRestartGo={&entry,&restartGoFocus};
    app->addHandler(kRestartAskState,kFocus,onRestartAsk);
    app->addHandler(kRestartGoState,kFocus,onRestartGo);
    created=true;
    g_pdcOn=false;g_back=false;g_leftByHmi=false;
    entry.watcher.e=&entry;entry.watcher.prev=false;entry.watcher.later=false;entry.watcher.backTries=0;entry.answered=true;entry.checker.late=false;
    entry.sampler.e=&entry;entry.sampler.pending=false;entry.backer.e=&entry;entry.backer.pending=false;
    entry.holdId=entry.holdSeen=entry.parkId=entry.findTries=entry.forces=0;entry.forceWindow=0;entry.forceOff=false;entry.forceFound=false;
    {
        char fp[160];
        snprintf(fp,sizeof(fp),"%s/noforce",kDir);
        if(access(fp,F_OK)==0){entry.forceOff=true;plog("force: off ('noforce' file)");}
        snprintf(fp,sizeof(fp),"%s/force",kDir);
        if(access(fp,F_OK)==0){entry.forceOff=true;plogv("force: off, the last forced move did not finish ('force' file)");}
    }
    if(noAuto())plog("auto mode off ('noauto' file)");
    else{
        typedef bool (*StartFn)(bmw::PluginApp*);
        const char* const sym="_ZN3bmw9PluginApp5startEv";
        StartFn fn=(StartFn)dlsym(RTLD_DEFAULT,sym);
        if(!fn){void* h=dlopen("libAppFramework.A.so",RTLD_NOW);if(h)fn=(StartFn)dlsym(h,sym);}
        if(!fn)plog("auto mode off: no PluginApp::start in this HMI");
        else{
            plog("auto: PluginApp::start ->",fn(app)?1:0);
            app->post(&entry.watcher,5000);
            char np[160]; snprintf(np,sizeof(np),"%s/nopdc",kDir);
            if(access(np,F_OK)==0)plog("parking sensors: off ('nopdc' file)");
            else{g_cds.app=app;app->post(&g_cds,3000);}
        }
    }
    {
        pthread_attr_t at; pthread_t th;
        pthread_attr_init(&at); pthread_attr_setdetachstate(&at,PTHREAD_CREATE_DETACHED);
        pthread_create(&th,&at,bootOkThread,0);
        pthread_attr_destroy(&at);
    }
    return reinterpret_cast<bmw::IPluginApp*>(app);
}
void destroy(bmw::IPluginApp* p) {
    if(!created)return;
    entry.stopping=true;
    unlink(kHold);
    entry.checker.e=0;entry.watcher.e=0;entry.sampler.e=0;entry.backer.e=0;g_cds.app=0;
    delete reinterpret_cast<bmw::PluginApp*>(p);
    entry.app=0;
    created=false;
}
}
struct PluginAppInfo {
    uint16_t major,minor;const char* name;const char* vendor;
    bmw::IPluginApp*(*create)(bmw::IDispatcher&,const char*,const bmw::Bundle&,const bmw::Bundle&);
    void(*destroy)(bmw::IPluginApp*);
};
typedef char InfoSize[(sizeof(PluginAppInfo)==20)?1:-1];
extern "C" { PluginAppInfo pluginAppInfo={1,0,"NbtCarPlay","cpd",create,destroy}; }
