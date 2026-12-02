// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// libNbtCarPlay.so - "CarPlay" entry under Multimedia for the original BMW NBT (HMI plugin).
//
// Purpose: while the CarPlay picture of cpd is on screen, iDrive sits on an inert "hold" page, so controller
// turns / pushes / tilts do nothing in the BMW menus underneath. The picture is not drawn here (cpd draws its own
// window in front of the HMI). This page only tells cpd when it may show the picture and take the controller.
//
// Based on aa_entry_plugin.cpp of nbt-android-auto (https://github.com/mbalous/nbt-android-auto), which is in turn based on
// NBT-AAD's rhmiapp (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto). Both PolyForm Noncommercial 1.0.0.
// Required Notice: Copyright (c) 2026 the NBT Android Auto contributors
// Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)
// The hold-state logic (nested inert states 13..20, focus events 52 / 54, loop guard, checker / verifier) is theirs,
// car-proven on an F07 with HMI NBT_3D1407. Service start, picture modes and restart pages are left out.
//
// Files in /dev/shmem (RAM):
//   cpd-live    written by cpd: a CarPlay session is delivering video
//   cpd-hold    written here:   a hold page has the focus -> cpd shows the picture and takes the controller
//   cpd-leave   written by cpd: a key that leaves CarPlay was pressed (MENU, NAV, MAP, OPTION)
//   cpd-rehold  written by cpd: a key CarPlay keeps was pressed (MEDIA, COM): come back to the hold page
//   cpd-plugin.log   small log
// Safety: the plugin counts HMI starts in <plugin dir>/boots and clears the count 120 s after a start. Three starts
// in a row that did not live that long, or a file <plugin dir>/off, and the factory returns no application.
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
class Parcel { public: bool readBool(bool&) const; };
template<class R,class A1,class A2,class A3,class A4> struct Delegate {
    void* object;
    R (*stub)(void*,A1);
};
typedef Delegate<bool,const Parcel&,void,void,void> ActionDelegate;
typedef Delegate<bool,const BasicString<unsigned short>&,void,void,void> CdsDelegate;
class TextID {
public:
    explicit TextID(unsigned id);   // ID(id, 0x28): {u32 id, u32 type}, trivially destructible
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
private:
    uint32_t opaque_[1024];
};
}
namespace {
const char* const kLive="/dev/shmem/cpd-live";
const char* const kHold="/dev/shmem/cpd-hold";
const char* const kLeave="/dev/shmem/cpd-leave";
const char* const kRehold="/dev/shmem/cpd-rehold";
const char* const kShow="/dev/shmem/cpd-show";     // written by cpd: the camera is gone, CarPlay was on screen before it
const char* const kDir="/var/opt/hmi/data/rw/Plugins/NbtCarPlay";
const unsigned kEntryState=10, kHoldState=13, kEvHold=52, kEvHoldAlt=54, kFocus=1, kVisible=11, kStatusModel=4;
enum { kTxtNoPhone=2, kTxtRunning=3 };
const unsigned kHoldCount=8;
void touch(const char* path) { int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0644); if(fd>=0)close(fd); }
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
bool live() { return access(kLive,F_OK)==0; }
// --- start counter (see "Safety" above) ---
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
// Early start of cpd (2026-11-21): the plugin is created ~12 s after the head wakes, customer.sh runs ~35 s later.
// cpd is started from here, on its own thread (never the HMI thread), in a new process group, output to customer.sh's
// log. A cpd that is already running makes the new one exit at once (and so does customer.sh's later start).
// Not started when /var/carplay_off exists (customer.sh's switch) or a file 'nostart' lies in the plugin directory.
void launchCpd() {
#ifdef __QNXNTO__
    const char* const bin="/fs/sda0/carplay/cpd";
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
void* bootOkThread(void*) { launchCpd(); sleep(45); writeBoots(0); plog("start survived 45 s, counter cleared"); return 0; }
bool noAuto() { char p[160]; snprintf(p,sizeof(p),"%s/noauto",kDir); return access(p,F_OK)==0; }
bool disabled() { char p[160]; snprintf(p,sizeof(p),"%s/off",kDir); return access(p,F_OK)==0; }

// Parking sensors (CDS property sensors.PDCStatus, '{"PDCStatus":1}' = the parking view is on screen, as in
// nbt-android-auto): while it is on, CarPlay is hidden and no focus event goes out, so the BMW parking view stays
// visible; when it ends, CarPlay comes back if it was on screen before (not after a leaving key).
bool g_pdcOn=false, g_pdcFromCarPlay=false;
long long g_pageLeftMs=-100000;
class Entry;
// Automatic mode: every 500 ms on the HMI thread, from 5 s after the plugin is created. When cpd starts delivering video
// (cpd-live appears) and no hold page has the focus, the focus event is sent from wherever iDrive is; if the HMI did not
// take it, once more 7 s later with the other event number. Nothing after a leaving key: the driver comes back by the
// menu entry or MEDIA. (nbt-android-auto's "show request", car-proven there: PluginApp::start() in create(), then post().)
class Watcher : public bmw::Runnable {
public:
    Entry* e; bool prev, want; int tries; long long lastTryMs;
    Watcher():e(0),prev(false),want(false),tries(0),lastTryMs(0) {}
    void run();
};
class Checker : public bmw::Runnable {
public:
    Entry* e; bool pending;
    Checker():e(0),pending(false) {}
    void run();
};
class Verifier : public bmw::Runnable {
public:
    Entry* e; bool pending;
    Verifier():e(0),pending(false) {}
    void run();
};
struct HoldSlot { Entry* e; unsigned idx; };
class Entry : public bmw::Runnable {
public:
    bmw::PluginApp* app;
    bool stopping, polling, entryFocused, running;
    unsigned focusMask, visibleMask;
    unsigned shownText; long window; unsigned holds, ignoredHolds; long lastAutoHold; long long lastSideHoldMs, lastHoldMs, lastFocusMs;
    Checker checker;
    Verifier verifier;
    Watcher watcher;
    HoldSlot slots[kHoldCount];
    Entry():app(0),stopping(false),polling(false),entryFocused(false),running(false),focusMask(0),visibleMask(0),
            shownText(0),window(0),holds(0),ignoredHolds(0),lastAutoHold(0),lastSideHoldMs(-100000),lastHoldMs(-100000),lastFocusMs(0) {
        checker.e=this; verifier.e=this; watcher.e=this;
        for(unsigned i=0;i<kHoldCount;++i){slots[i].e=this;slots[i].idx=i;}
    }
    bool holdFocused() const { return focusMask!=0; }
    bool holdVisible() const { return visibleMask!=0; }
    void check(unsigned delay) { if(!checker.pending&&!stopping&&app){checker.pending=true;app->post(&checker,delay);} }
    void verify() { if(!verifier.pending&&!stopping&&app){verifier.pending=true;app->post(&verifier,5000);} }
    void hide(const char* why) { plog(why); unlink(kHold); }
    // One focus event per second at most, ten per minute at most (the HMI stops honouring a flood of them).
    void hold(const char* why) {
        if(g_pdcOn){plog("hold skipped: parking view is on");g_pdcFromCarPlay=true;return;}
        const long long tm=now_ms();
        if(tm-lastHoldMs<1000){plog("hold skipped (one was just sent)");return;}
        lastHoldMs=tm;lastAutoHold=now_s();
        long t=now_s();
        if(t-window>=60){window=t;holds=0;}
        if(++holds>10){hide("hold refused by loop guard (10/min)");return;}
        const unsigned ev=ignoredHolds%2?kEvHoldAlt:kEvHold;
        plog(why,(int)holds);
        plog("  focus event",(int)ev);
        app->triggerEvent(ev);
        verify();
    }
    // HMI thread, every 500 ms while one of our pages has the focus
    void run() {
        if(stopping||!app){polling=false;return;}
        if(!entryFocused&&!holdFocused()){polling=false;return;}
        running=live();
        unsigned text=running?kTxtRunning:kTxtNoPhone;
        if(text!=shownText){bmw::TextID tx(text);app->updateModel(kStatusModel,tx);shownText=text;}
        long t=now_s();
        if(running&&entryFocused&&!holdFocused()&&t-lastAutoHold>=10){lastAutoHold=t;hold("hold (entry page, retry)");}
        app->post(this,500);
    }
    void startPolling(unsigned delay) { if(!polling&&!stopping){polling=true;app->post(this,delay);} }
    static bool entryFocus(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool focused=false;p.readBool(focused);
        e->entryFocused=focused;e->lastFocusMs=now_ms();
        plog("entry focus",focused);
        if(focused&&!e->stopping){
            unlink(kLeave);unlink(kRehold);                 // the driver came here on purpose
            e->running=live();
            e->startPolling(50);if(e->running)e->check(30);
        }
        return true;
    }
    static bool holdFocus(void* self,const bmw::Parcel& p) {
        HoldSlot* s=static_cast<HoldSlot*>(self); Entry* e=s->e;
        bool focused=false;p.readBool(focused);
        if(focused)e->focusMask|=1u<<s->idx; else e->focusMask&=~(1u<<s->idx);
        e->lastFocusMs=now_ms();
        plog(focused?"hold focus 1, level":"hold focus 0, level",(int)s->idx);
        if(focused){unlink(kLeave);unlink(kRehold);if(g_pdcOn)g_pdcFromCarPlay=true;else touch(kHold);e->ignoredHolds=0;e->startPolling(500);}
        else e->check(150);            // decide after the HMI has finished its transition (see Checker)
        return true;
    }
    static bool holdVisibility(void* self,const bmw::Parcel& p) {
        HoldSlot* s=static_cast<HoldSlot*>(self); Entry* e=s->e;
        bool visible=false;p.readBool(visible);
        if(visible)e->visibleMask|=1u<<s->idx; else e->visibleMask&=~(1u<<s->idx);
        return true;
    }
};
// Shortly after a hold state lost the focus:
//   another hold state has it (BACK climbed a level)                  -> nothing
//   cpd saw a leaving key (MENU, NAV, MAP, OPTION)                    -> hide
//   cpd saw a key CarPlay keeps (MEDIA, COM)                          -> back to the hold page
//   a hold state is still visible (side panel / popup)               -> one re-hold (rate-limited), else wait
//   the entry page has the focus (all hold levels used up)           -> one re-hold
//   else                                                              -> hide
void Checker::run() {
    pending=false;
    if(!e||e->stopping||!e->app||e->holdFocused())return;
    e->running=live();
    if(unlink(kLeave)==0){unlink(kRehold);g_pdcFromCarPlay=false;e->hide("check: leave key");return;}
    if(g_pdcOn){g_pdcFromCarPlay=true;e->hide("check: parking view");return;}
    if(unlink(kRehold)==0&&e->running){e->hold("check: kept key -> hold");return;}
    if(e->running&&e->holdVisible()){
        long long tm=now_ms();
        if(tm-e->lastSideHoldMs>=1500){e->lastSideHoldMs=tm;e->hold("check: side panel/popup -> hold");}
        else plog("check: side panel/popup, waiting");
        return;
    }
    if(e->running&&e->entryFocused){e->hold("check: entry page reached -> hold");return;}
    g_pageLeftMs=now_ms();
    e->hide("check: page left");
}
// Safety net: 5 s after a hold attempt a hold state must have the focus; otherwise the picture is hidden, so turns and
// presses never drive an invisible iDrive page underneath.
void Verifier::run() {
    pending=false;
    if(!e||e->stopping||!e->app||e->holdFocused())return;
    ++e->ignoredHolds;
    e->hide("verify: no hold state focused -> hide");
}
void Watcher::run() {
    if(!e||e->stopping||!e->app)return;
    const bool cur=live();
    if(cur&&!prev){want=true;tries=0;lastTryMs=0;plog("auto: CarPlay session started");}
    if(g_pdcOn&&access(kShow,F_OK)==0){unlink(kShow);g_pdcFromCarPlay=true;plog("auto: camera gone, waiting for the parking view to end");}
    if(unlink(kShow)==0&&cur&&!e->holdFocused()){want=true;tries=0;lastTryMs=0;unlink(kLeave);plog("auto: back after the camera");}
    if(!cur)want=false;
    prev=cur;
    if(want&&e->holdFocused())want=false;
    if(want&&access(kLeave,F_OK)==0){want=false;plog("auto: dropped, a leaving key was pressed");}
    if(want&&!g_pdcOn){
        const long long tm=now_ms();
        if(tries==0||tm-lastTryMs>=7000){
            if(tries>=2){want=false;plog("auto: the HMI did not take the focus event twice, giving up");}
            else{++tries;lastTryMs=tm;e->hold("auto: hold");}
        }
    }
    e->app->post(this,500);
}
Entry entry;
bool onPdc(void*,const bmw::BasicString<unsigned short>& v) {
    const unsigned short* p=*reinterpret_cast<const unsigned short* const*>(&v);   // data_ = the UTF-16 text itself
    char text[64]; size_t n=0;
    while(p&&p[n]&&n<sizeof(text)-1){text[n]=p[n]<0x80?(char)p[n]:'?';++n;}
    text[n]=0;
    const char* d=text; while(*d&&(*d<'0'||*d>'9'))++d;
    const int st=*d?atoi(d):-1;
    static int last=-100;
    if(st==last)return true;
    last=st;
    plog("PDCStatus",st);
    if(st==1){
        g_pdcOn=true;
        g_pdcFromCarPlay=access(kHold,F_OK)==0||entry.holdFocused()||now_ms()-g_pageLeftMs<3000;
        plog("parking view on, CarPlay was on screen",g_pdcFromCarPlay?1:0);
        if(access(kHold,F_OK)==0)entry.hide("parking view on -> hide");
    }else if(g_pdcOn){
        g_pdcOn=false;
        if(g_pdcFromCarPlay&&live()&&access(kLeave,F_OK)!=0){
            if(entry.holdFocused()){touch(kHold);plog("parking view off: CarPlay shown again");}
            else{entry.watcher.want=true;entry.watcher.tries=0;entry.watcher.lastTryMs=0;plog("parking view off: back to CarPlay");}
        }
        g_pdcFromCarPlay=false;
    }
    return true;
}
// Survey of the car data the HMI offers (for the cluster dashboard): every change of the properties below goes to
// /dev/shmem/cpd-cds.log, at most one line per property and second, 200 KB at most. Off with a file 'nocdslog'.
struct CdsSlot { const char* name; long long lastMs; char last[120]; };
CdsSlot g_cdsSlots[]={
    {"engine.temperature",0,{0}},{"engine.RPMSpeed",0,{0}},{"engine.torque",0,{0}},{"engine.info",0,{0}},{"engine.status",0,{0}},
    {"engine.consumption",0,{0}},{"engine.powerclass",0,{0}},{"sensors.battery",0,{0}},{"sensors.fuel",0,{0}},
    {"sensors.temperatureExterior",0,{0}},{"sensors.temperatureInterior",0,{0}},{"driving.gear",0,{0}},{"driving.speedActual",0,{0}},
    {"driving.acceleratorPedal",0,{0}},{"driving.acceleration",0,{0}},{"driving.mode",0,{0}},{"driving.shiftIndicator",0,{0}},
    {"driving.averageConsumption",0,{0}},{"climate.ACSystemTemperatures",0,{0}},{"vehicle.units",0,{0}},{"controls.headlights",0,{0}}};
long g_cdsBytes=0;
bool onCdsLog(void* self,const bmw::BasicString<unsigned short>& v) {
    CdsSlot* sl=static_cast<CdsSlot*>(self);
    const unsigned short* p=*reinterpret_cast<const unsigned short* const*>(&v);
    char text[120]; size_t n=0;
    while(p&&p[n]&&n<sizeof(text)-1){text[n]=p[n]<0x80?(char)p[n]:'?';++n;}
    text[n]=0;
    const long long tm=now_ms();
    if(strcmp(text,sl->last)==0||tm-sl->lastMs<1000||g_cdsBytes>200000)return true;
    sl->lastMs=tm;strcpy(sl->last,text);
    int fd=open("/dev/shmem/cpd-cds.log",O_WRONLY|O_CREAT|O_APPEND,0644);
    if(fd<0)return true;
    char line[200]; int l=snprintf(line,sizeof(line),"%lld.%03lld %s = %s\n",tm/1000,tm%1000,sl->name,text);
    if(l>0&&write(fd,line,(size_t)l)>0)g_cdsBytes+=l;
    close(fd);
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
        char np[160]; snprintf(np,sizeof(np),"%s/nocdslog",kDir);
        if(access(np,F_OK)!=0){
            unlink("/dev/shmem/cpd-cds.log");g_cdsBytes=0;
            for(unsigned i=0;i<sizeof(g_cdsSlots)/sizeof(g_cdsSlots[0]);++i){
                bmw::BasicString<char> nm(g_cdsSlots[i].name);
                bmw::CdsDelegate dl={&g_cdsSlots[i],&onCdsLog};
                fn(app,nm,0,dl);
            }
            plog("car data survey: handlers registered",(int)(sizeof(g_cdsSlots)/sizeof(g_cdsSlots[0])));
        }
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
    entry.app=app;entry.stopping=false;entry.polling=false;entry.checker.e=&entry;entry.checker.pending=false;entry.verifier.e=&entry;entry.verifier.pending=false;
    entry.focusMask=entry.visibleMask=0;
    bmw::ActionDelegate onEntry={&entry,&Entry::entryFocus};
    app->addHandler(kEntryState,kFocus,onEntry);
    for(unsigned i=0;i<kHoldCount;++i){
        bmw::ActionDelegate onHold={&entry.slots[i],&Entry::holdFocus};
        bmw::ActionDelegate onHoldVisible={&entry.slots[i],&Entry::holdVisibility};
        app->addHandler(kHoldState+i,kFocus,onHold);
        app->addHandler(kHoldState+i,kVisible,onHoldVisible);
    }
    created=true;
    g_pdcOn=false;g_pdcFromCarPlay=false;
    entry.watcher.e=&entry;entry.watcher.prev=false;entry.watcher.want=false;
    if(noAuto())plog("auto mode off ('noauto' file)");
    else{
        // PluginApp::start() makes the HMI serve post()ed runnables before the page was ever opened. Looked up at run
        // time: a head without the symbol only loses the automatic mode.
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
    entry.checker.e=0;entry.verifier.e=0;entry.watcher.e=0;g_cds.app=0;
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
