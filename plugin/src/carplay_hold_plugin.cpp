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
#include <strings.h>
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
    void triggerEvent(unsigned,const Parcel&);
    void updateModel(unsigned,const TextID&);
    void updateModel(unsigned,bool);
    void updateModel(unsigned,const BasicString<unsigned short>&);
    void addHandler(unsigned,unsigned,const ActionDelegate&);
    void addHandler(unsigned,const ActionDelegate&);
    void setProperty(unsigned,unsigned,const Parcel&);
private:
    uint32_t opaque_[1024];
};
}
namespace {
const char* const kLive="/dev/shmem/cpd-live";
const char* const kLoading="/dev/shmem/cpd-loading";
const char* const kHold="/dev/shmem/cpd-hold";
const char* const kLeave="/dev/shmem/cpd-leave";
const char* const kRehold="/dev/shmem/cpd-rehold";
const char* const kShow="/dev/shmem/cpd-show";
const char* const kNight="/dev/shmem/cpd-night";
const char* const kHmiKey="/dev/shmem/cpd-hmikey";
const char* const kAdapter="/dev/shmem/cpd-adapter";
const char* const kCmd="/dev/shmem/cpd.cmd";
const char* const kDir="/var/opt/hmi/data/rw/Plugins/NbtCarPlay";
const unsigned kEntryState=10, kHoldState=13, kFocus=1, kVisible=11, kStatusModel=4;
const unsigned kOpenButton=12, kSeparator=14, kPropVisible=3;
const unsigned kRestartAskState=20, kRestartGoState=21;
const unsigned kPairState=720, kResetAskState=730, kResetGoState=731;
const unsigned kActDisconnect=700, kActDev=710, kActMic=740;
const unsigned kMdlMic=745, kMdlName=750, kMdlActive=751, kMdlPin=752, kMdlDev=760;
const unsigned kCmpFirst=800, kCmpCount=60;
const unsigned kCmpName=800, kCmpActive=803, kCmpNone=804, kCmpDisconnect=805, kCmpSaved=807, kCmpDev=810, kCmpMicCar=833, kCmpPairName=840, kCmpPin=841;
const int kDevs=8;
const unsigned kEvPoolFirst=200, kEvPoolCount=500, kEvPoolUses=1;
const unsigned kEvPriority=190;
const long long kKeptKeyMs=2000;
enum { kTxtNoPhone=2, kTxtRunning=3, kTxtLoading=10 };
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

void adCmd(const char* word) {
    const char* const tmp="/dev/shmem/cpd.cmd.new";
    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd<0)return;
    const bool ok=write(fd,word,strlen(word))==(ssize_t)strlen(word);
    close(fd);
    if(ok)rename(tmp,kCmd); else unlink(tmp);
}
size_t utf16(const char* s,unsigned short* out,size_t cap) {
    const unsigned char* p=(const unsigned char*)s;
    size_t n=0;
    while(*p&&n<cap-1){
        unsigned c=*p++;
        int more=c<0x80?0:(c&0xe0)==0xc0?1:(c&0xf0)==0xe0?2:(c&0xf8)==0xf0?3:-1;
        if(more<0)continue;
        if(more)c&=0x3fu>>more;
        bool good=true;
        while(more-->0){
            if((*p&0xc0)!=0x80){good=false;break;}
            c=(c<<6)|(*p++&0x3f);
        }
        if(!good||c<0x20||c>=0x10000||(c>=0xd800&&c<0xe000))continue;
        out[n++]=(unsigned short)c;
    }
    out[n]=0;
    return n;
}
char* adField(char*& p) {
    char* f=p;
    char* bar=strchr(p,'|');
    if(bar){*bar=0;p=bar+1;} else p+=strlen(p);
    return f;
}
void adJoin(char* out,size_t cap,const char* a,const char* b,const char* c) {
    const char* part[3]={a,b,c};
    size_t k=0;
    out[0]=0;
    for(int i=0;i<3;i++){
        if(!part[i]||!part[i][0]||k>=cap-1)continue;
        k+=(size_t)snprintf(out+k,cap-k,"%s%s",k?" / ":"",part[i]);
    }
}
const char* adKind(const char* type) {
    char low[24]; size_t i=0;
    for(;type[i]&&i<sizeof(low)-1;++i)low[i]=(type[i]>='A'&&type[i]<='Z')?(char)(type[i]+32):type[i];
    low[i]=0;
    if(strstr(low,"carplay"))return "CarPlay";
    if(strstr(low,"android"))return "Android Auto";
    return type;
}
struct AdView {
    char name[40], active[96], pin[24];
    char mac[kDevs][18], dev[kDevs][112];
    int mic, ndev;
};
void adRead(AdView& v) {
    memset(&v,0,sizeof(v));
    char b[1100];
    int fd=open(kAdapter,O_RDONLY);
    if(fd<0)return;
    const ssize_t n=read(fd,b,sizeof(b)-1);
    close(fd);
    if(n<=0)return;
    b[n]=0;
    char amodel[24]="",aos[24]="",amac[18]="";
    char type[kDevs][16];
    for(char* l=b;l&&*l;){
        char* e=strchr(l,'\n');
        if(e)*e=0;
        if(!strncmp(l,"name=",5))snprintf(v.name,sizeof(v.name),"%s",l+5);
        else if(!strncmp(l,"mic=",4))v.mic=!strcmp(l+4,"box")?1:!strcmp(l+4,"phone")?2:!strcmp(l+4,"car")?3:0;
        else if(!strncmp(l,"pin=",4)&&l[4])snprintf(v.pin,sizeof(v.pin),"PIN: %s",l+4);
        else if(!strncmp(l,"active=",7)){
            char* p=l+7;
            snprintf(amodel,sizeof(amodel),"%s",adField(p));
            snprintf(aos,sizeof(aos),"%s",adField(p));
            snprintf(amac,sizeof(amac),"%s",adField(p));
        }else if(!strncmp(l,"dev=",4)&&v.ndev<kDevs){
            char* p=l+4;
            const int i=v.ndev++;
            snprintf(v.mac[i],sizeof(v.mac[i]),"%s",adField(p));
            const char* name=adField(p);
            snprintf(type[i],sizeof(type[i]),"%s",adField(p));
            adJoin(v.dev[i],sizeof(v.dev[i]),name,v.mac[i],adKind(type[i]));
        }
        l=e?e+1:0;
    }
    if(!amac[0])return;
    bool android=false;
    for(int i=0;i<v.ndev;i++)if(!strcasecmp(v.mac[i],amac)&&!strcmp(adKind(type[i]),"Android Auto"))android=true;
    char os[40];
    if(aos[0]>='0'&&aos[0]<='9')snprintf(os,sizeof(os),"%s %s",android?"Android":"iOS",aos); else snprintf(os,sizeof(os),"%s",aos);
    adJoin(v.active,sizeof(v.active),amodel,os,amac);
}
class AdPage {
public:
    bmw::PluginApp* app;
    AdView shown;
    int vis[kCmpCount];
    int micShown, micWant, micWait;
    AdPage():app(0) { reset(); }
    void reset() {
        memset(&shown,0xff,sizeof(shown));
        shown.ndev=0;
        for(unsigned i=0;i<kCmpCount;i++)vis[i]=-1;
        micShown=-1;micWant=0;micWait=0;
    }
    void show(unsigned comp,bool on) {
        int& was=vis[comp-kCmpFirst];
        if(was==(on?1:0))return;
        was=on?1:0;
        static bmw::Parcel* value[2]={0,0};
        bmw::Parcel*& v=value[on?1:0];
        if(!v)v=new bmw::Parcel(on);
        v->setDataPos(0);app->setProperty(comp,kPropVisible,*v);
    }
    void text(unsigned model,const char* s,char* was,size_t cap) {
        if(!memcmp(s,was,strlen(s)+1))return;
        snprintf(was,cap,"%s",s);
        if(!s[0])return;
        unsigned short w[128];
        utf16(s,w,sizeof(w)/sizeof(w[0]));
        bmw::BasicString<unsigned short> value(w);
        app->updateModel(model,value);
    }
    void micAsked(int mode) { micWant=mode;micWait=6;micShown=-1;refresh(); }
    void refresh() {
        if(!app)return;
        AdView v;
        adRead(v);
        text(kMdlName,v.name,shown.name,sizeof(shown.name));
        show(kCmpName,v.name[0]!=0);
        show(kCmpPairName,v.name[0]!=0);
        text(kMdlActive,v.active,shown.active,sizeof(shown.active));
        show(kCmpActive,v.active[0]!=0);
        show(kCmpNone,v.active[0]==0);
        show(kCmpDisconnect,v.active[0]!=0);
        show(kCmpSaved,v.ndev>0);
        for(int i=0;i<kDevs;i++){
            if(i<v.ndev)text(kMdlDev+i,v.dev[i],shown.dev[i],sizeof(shown.dev[i]));
            show(kCmpDev+i,i<v.ndev);
            memcpy(shown.mac[i],v.mac[i],sizeof(shown.mac[i]));
        }
        shown.ndev=v.ndev;
        text(kMdlPin,v.pin,shown.pin,sizeof(shown.pin));
        show(kCmpPin,v.pin[0]!=0);
        int mic=v.mic;
        if(micWait>0){
            if(v.mic==micWant)micWait=0; else{--micWait;mic=micWant;}
        }
        if(mic!=micShown){
            micShown=mic;
            for(int i=0;i<3;i++)app->updateModel(kMdlMic+i,mic==i+1);
        }
        char p[160]; snprintf(p,sizeof(p),"%s/miccar",kDir);
        show(kCmpMicCar,access(p,F_OK)==0);
    }
};
AdPage g_ad;
bool g_pairArmed=false, g_resetAsked=false;
bool adDisconnect(void*,const bmw::Parcel&) {
    plogv("adapter: disconnect asked");
    adCmd("disconnect");
    return true;
}
bool adConnect(void* slot,const bmw::Parcel&) {
    const int i=(int)(intptr_t)slot;
    if(i<0||i>=g_ad.shown.ndev)return true;
    char w[40]; snprintf(w,sizeof(w),"connect=%s",g_ad.shown.mac[i]);
    plogv("adapter: saved phone asked, row",i);
    adCmd(w);
    return true;
}
bool adMic(void* slot,const bmw::Parcel&) {
    static const char* const word[3]={"mic=box","mic=phone","mic=car"};
    const int mode=(int)(intptr_t)slot;
    if(mode<1||mode>3)return true;
    plogv("adapter: microphone asked",mode);
    adCmd(word[mode-1]);
    g_ad.micAsked(mode);
    return true;
}
bool resetAskFocus(void*,const bmw::Parcel& p) {
    bool focused=false;p.readBool(focused);
    if(focused){g_resetAsked=true;plog("adapter reset: question page");}
    return true;
}
bool resetGoFocus(void*,const bmw::Parcel& p) {
    bool focused=false;p.readBool(focused);
    if(!focused)return true;
    if(!g_resetAsked){plogv("adapter reset: ignored, the question page was not opened first");return true;}
    g_resetAsked=false;
    plogv("adapter reset: confirmed");
    adCmd("factory");
    return true;
}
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
class Entry : public bmw::Runnable {
public:
    enum HoldResult { kSent, kLater, kRefused };
    bmw::PluginApp* app;
    bool stopping, polling, entryFocused, holdFocused, holdVisible, running;
    bool pairFocused, pairVisible, pairing;
    unsigned shownText, holds, evIdx, evUses;
    int buttonShown;
    bool answered, prioritySet, popupCloseAgain;
    long window; long long lastSideHoldMs, lastHoldMs;
    Checker checker;
    Watcher watcher;
    Entry():app(0),stopping(false),polling(false),entryFocused(false),holdFocused(false),holdVisible(false),running(false),
            pairFocused(false),pairVisible(false),pairing(false),
            shownText(0),holds(0),evIdx(0),evUses(0),buttonShown(-1),answered(true),prioritySet(false),popupCloseAgain(false),window(0),lastSideHoldMs(-100000),lastHoldMs(-100000) {
        checker.e=this; watcher.e=this;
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
        return hold("back: hold",false);
    }
    void closePopup() {
        static bmw::Parcel* off=0;
        if(!off)off=new bmw::Parcel(false);
        off->setDataPos(0);app->triggerEvent(kEvPriority,*off);
    }
    void raisePriority() {
        if(prioritySet||!app)return;
        prioritySet=true;popupCloseAgain=true;
        app->triggerEvent(kEvPriority);
        closePopup();
        plogv("priority: popup event sent and closed");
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
        if(!entryFocused&&!holdFocused&&!pairFocused){polling=false;return;}
        if(entryFocused||pairFocused)g_ad.refresh();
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
        if(focused){g_restartAsked=false;g_resetAsked=false;g_pairArmed=true;e->pairStop("adapter: pairing stopped, entry page opened");}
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
        }else{e->checker.late=false;e->check(0);}
        return true;
    }
    void pairStop(const char* why) {
        if(!pairing)return;
        pairing=false;
        plogv(why);
        adCmd("pairstop");
    }
    static bool pairFocus(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool focused=false;p.readBool(focused);
        e->pairFocused=focused;
        plog("pairing page focus",focused);
        if(!focused){if(!e->pairVisible)e->pairStop("adapter: pairing stopped, page left");return true;}
        if(e->stopping)return true;
        if(!e->pairing){
            if(!g_pairArmed)plogv("pairing page without the entry page first: nothing sent");
            else{g_pairArmed=false;e->pairing=true;plogv("adapter: pairing started");adCmd("pair");}
        }
        e->startPolling(50);
        return true;
    }
    static bool pairVisibility(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool visible=false;p.readBool(visible);
        e->pairVisible=visible;
        if(!visible&&!e->pairFocused)e->pairStop("adapter: pairing stopped, page hidden");
        return true;
    }
    static bool holdVisibility(void* self,const bmw::Parcel& p) {
        Entry* e=static_cast<Entry*>(self);
        bool visible=false;p.readBool(visible);
        e->holdVisible=visible;
        return true;
    }
};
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
    if(e->popupCloseAgain){e->popupCloseAgain=false;e->closePopup();}
    if(cur&&!g_pdcOn)e->raisePriority();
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
        if(backTries==3){touch(kHmiKey);plogv("back: not taken, MENU asked from the daemon");}
        if(backTries<=40||backTries%4==0)e->back("back: again");
        if(backTries==41)plogv("back: the HMI has not taken 20 requests, asking every 2 s now");
    }
    if(!g_back)backTries=0;
    e->app->post(this,500);
}
Entry entry;
void cdsText(const bmw::BasicString<unsigned short>& v,char* text,size_t size) {
    const unsigned short* p=*reinterpret_cast<const unsigned short* const*>(&v);
    size_t n=0;
    while(p&&p[n]&&n<size-1){text[n]=p[n]<0x80?(char)p[n]:'?';++n;}
    text[n]=0;
}
bool onHeadlights(void*,const bmw::BasicString<unsigned short>& v) {
    char text[64]; cdsText(v,text,sizeof(text));
    const char* const key="\"headlights\":";
    const char* d=strstr(text,key);
    if(!d)return true;
    const int on=atoi(d+strlen(key))!=0?1:0;
    static int last=-1;
    if(on==last)return true;
    last=on;
    plogv("headlights",on);
    if(on)touch(kNight); else unlink(kNight);
    return true;
}
bool onPdc(void*,const bmw::BasicString<unsigned short>& v) {
    char text[64]; cdsText(v,text,sizeof(text));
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
    }else if(g_pdcOn){
        g_pdcOn=false;
        plogv("parking view off, back wanted",g_back?1:0);
        if(g_back&&live()){
            if(entry.holdFocused){g_back=false;touch(kHold);plogv("parking view off: CarPlay shown again");}
            else{plogv("back: asking the HMI");if(entry.back("parking view off")!=Entry::kRefused)entry.watcher.backTries=1;}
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
        bmw::BasicString<char> lights("controls.headlights");
        bmw::CdsDelegate dl={app,&onHeadlights};
        fn(app,lights,0,dl);
        plog("lights: CDS handler for controls.headlights registered");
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
    entry.checker.e=&entry;entry.checker.pending=false;entry.checker.again=false;entry.buttonShown=-1;entry.prioritySet=false;entry.popupCloseAgain=false;
    entry.entryFocused=entry.holdFocused=entry.holdVisible=false;
    entry.pairFocused=entry.pairVisible=entry.pairing=false;
    g_ad.app=app;g_ad.reset();g_pairArmed=false;g_resetAsked=false;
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
    bmw::ActionDelegate onPair={&entry,&Entry::pairFocus};
    bmw::ActionDelegate onPairVisible={&entry,&Entry::pairVisibility};
    bmw::ActionDelegate onResetAsk={&entry,&resetAskFocus};
    bmw::ActionDelegate onResetGo={&entry,&resetGoFocus};
    app->addHandler(kPairState,kFocus,onPair);
    app->addHandler(kPairState,kVisible,onPairVisible);
    app->addHandler(kResetAskState,kFocus,onResetAsk);
    app->addHandler(kResetGoState,kFocus,onResetGo);
    bmw::ActionDelegate onDisconnect={0,&adDisconnect};
    app->addHandler(kActDisconnect,onDisconnect);
    for(int i=0;i<kDevs;i++){
        bmw::ActionDelegate onDev={(void*)(intptr_t)i,&adConnect};
        app->addHandler(kActDev+i,onDev);
    }
    for(int i=0;i<3;i++){
        bmw::ActionDelegate onMic={(void*)(intptr_t)(i+1),&adMic};
        app->addHandler(kActMic+i,onMic);
    }
    created=true;
    g_pdcOn=false;g_back=false;g_leftByHmi=false;
    entry.watcher.e=&entry;entry.watcher.prev=false;entry.watcher.later=false;entry.watcher.backTries=0;entry.answered=true;entry.checker.late=false;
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
    entry.pairStop("adapter: pairing stopped, plugin stops");
    entry.checker.e=0;entry.watcher.e=0;g_cds.app=0;g_ad.app=0;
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
