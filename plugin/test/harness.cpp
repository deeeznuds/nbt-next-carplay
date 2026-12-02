// native harness: fake bmw:: framework, runs the plugin's logic in real time
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <time.h>
#include <vector>
#include <map>
namespace bmw {
template<class T> class BasicString { public: BasicString(const T*); BasicString(const BasicString&); ~BasicString(); private: T* data_; };
template<> BasicString<char>::BasicString(const char*){} template<> BasicString<char>::BasicString(const BasicString&){} template<> BasicString<char>::~BasicString(){}
class Runnable { public: virtual ~Runnable(){} virtual void run()=0; };
class IDispatcher; class Bundle; class IPluginApp;
class Parcel { public: bool readBool(bool&) const; bool v; };
bool Parcel::readBool(bool& o) const { o=v; return true; }
template<class R,class A1,class A2,class A3,class A4> struct Delegate { void* object; R (*stub)(void*,A1); };
typedef Delegate<bool,const Parcel&,void,void,void> ActionDelegate;
typedef Delegate<bool,const BasicString<unsigned short>&,void,void,void> CdsDelegate;
CdsDelegate cds; bool cdsSet=false;
class TextID { public: explicit TextID(unsigned); private: uint32_t s_[4]; };
TextID::TextID(unsigned){}
struct Q { long long at; Runnable* r; };
std::vector<Q> q; std::map<unsigned,ActionDelegate> h; std::vector<unsigned> events; bool started=false;
long long ms(){ timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000LL+t.tv_nsec/1000000; }
class PluginApp { public: PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&); ~PluginApp(); void post(Runnable*,unsigned); void triggerEvent(unsigned);
  void updateModel(unsigned,const TextID&); void addHandler(unsigned,unsigned,const ActionDelegate&); bool start(); void cdsAddPropertyChangedEventHandler(BasicString<char>&,unsigned,const CdsDelegate&); private: uint32_t o_[1024]; };
PluginApp::PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&){} PluginApp::~PluginApp(){}
void PluginApp::post(Runnable* r,unsigned d){ Q x={ms()+d,r}; q.push_back(x); }
void PluginApp::triggerEvent(unsigned e){ printf("[%lld] triggerEvent %u\n",ms()%100000,e); events.push_back(e); }
void PluginApp::updateModel(unsigned,const TextID&){}
void PluginApp::addHandler(unsigned st,unsigned ty,const ActionDelegate& d){ h[st*100+ty]=d; }
bool PluginApp::start(){ started=true; return true; }
void PluginApp::cdsAddPropertyChangedEventHandler(BasicString<char>&,unsigned,const CdsDelegate& d){ if(!cdsSet){ cds=d; cdsSet=true; } }
}
struct PluginAppInfo { uint16_t major,minor; const char* name; const char* vendor;
  bmw::IPluginApp*(*create)(bmw::IDispatcher&,const char*,const bmw::Bundle&,const bmw::Bundle&); void(*destroy)(bmw::IPluginApp*); };
extern "C" PluginAppInfo pluginAppInfo;
static void pump(int msec){ long long end=bmw::ms()+msec; while(bmw::ms()<end){ for(size_t i=0;i<bmw::q.size();++i) if(bmw::q[i].at<=bmw::ms()){ bmw::Runnable* r=bmw::q[i].r; bmw::q.erase(bmw::q.begin()+i); if(bmw::started) r->run(); break; } usleep(20000);} }
static void pdc(int v){ static unsigned short t[2][16]; const char* a=v==1?"{\"PDCStatus\":1}":"{\"PDCStatus\":2}"; unsigned short* b=t[v==1]; int i=0; for(;a[i];++i)b[i]=a[i]; b[i]=0; struct{const unsigned short* p;} bs={b}; bmw::cds.stub(bmw::cds.object,*(const bmw::BasicString<unsigned short>*)&bs); }
static void focus(unsigned st,bool v){ bmw::Parcel p; p.v=v; bmw::ActionDelegate d=bmw::h[st*100+1]; d.stub(d.object,p); }
int main(){
  unlink("/dev/shmem/cpd-live"); unlink("/dev/shmem/cpd-hold"); unlink("/dev/shmem/cpd-plugin.log"); unlink("/dev/shmem/cpd-leave");
  bmw::IPluginApp* a=pluginAppInfo.create(*(bmw::IDispatcher*)0,"x",*(bmw::Bundle*)0,*(bmw::Bundle*)0);
  int bad=0;
  pump(6500); if(!bmw::events.empty()){puts("FAIL: event without session");bad=1;}
  fclose(fopen("/dev/shmem/cpd-live","w")); pump(1200);
  if(bmw::events.size()!=1||bmw::events[0]!=52){puts("FAIL: no first event 52");bad=1;}
  pump(7500); if(bmw::events.size()!=2||bmw::events[1]!=54){puts("FAIL: no retry with 54");bad=1;}
  if(access("/dev/shmem/cpd-hold",F_OK)==0){puts("FAIL: hold file without focus");bad=1;}
  focus(13,true); pump(600); if(access("/dev/shmem/cpd-hold",F_OK)!=0){puts("FAIL: no hold file on focus");bad=1;}
  pump(9000); if(bmw::events.size()!=2){puts("FAIL: events while held");bad=1;}
  fclose(fopen("/dev/shmem/cpd-leave","w")); focus(13,false); pump(1500);
  if(access("/dev/shmem/cpd-hold",F_OK)==0){puts("FAIL: hold file after leave");bad=1;}
  pump(9000); if(bmw::events.size()!=2){puts("FAIL: re-pulled after leave key");bad=1;}
  unlink("/dev/shmem/cpd-live"); pump(1200); fclose(fopen("/dev/shmem/cpd-live","w")); pump(1200);
  if(bmw::events.size()!=3){puts("FAIL: no event on new session");bad=1;}
  focus(13,true); pump(600); focus(13,false); pump(1500);            // camera took the screen: no key file -> hidden
  if(access("/dev/shmem/cpd-hold",F_OK)==0){puts("FAIL: hold file during camera");bad=1;}
  size_t n0=bmw::events.size(); fclose(fopen("/dev/shmem/cpd-show","w")); pump(1500);
  if(bmw::events.size()!=n0+1){puts("FAIL: no event after camera");bad=1;}
  if(!bmw::cdsSet){puts("FAIL: no CDS handler");bad=1;}
  else{
    focus(13,true); pump(600); if(access("/dev/shmem/cpd-hold",F_OK)!=0){puts("FAIL: not held before pdc");bad=1;}
    pdc(1); pump(300); if(access("/dev/shmem/cpd-hold",F_OK)==0){puts("FAIL: shown during pdc (popup case)");bad=1;}
    pdc(2); pump(300); if(access("/dev/shmem/cpd-hold",F_OK)!=0){puts("FAIL: not shown after pdc (popup case)");bad=1;}
    size_t n1=bmw::events.size();
    pdc(1); pump(100); focus(13,false); pump(4000); if(bmw::events.size()!=n1){puts("FAIL: event during pdc");bad=1;}
    if(access("/dev/shmem/cpd-hold",F_OK)==0){puts("FAIL: shown during pdc (view case)");bad=1;}
    pdc(2); pump(1500); if(bmw::events.size()!=n1+1){puts("FAIL: no event after pdc");bad=1;}
    focus(13,true); pump(600); if(access("/dev/shmem/cpd-hold",F_OK)!=0){puts("FAIL: not held after pdc");bad=1;}
    fclose(fopen("/dev/shmem/cpd-leave","w")); focus(13,false); pump(1000); size_t n2=bmw::events.size();
    pdc(1); pump(500); pdc(2); pump(1500); if(bmw::events.size()!=n2){puts("FAIL: pulled back after pdc although left by key");bad=1;}
  }
  pluginAppInfo.destroy(a); unlink("/dev/shmem/cpd-live"); unlink("/dev/shmem/cpd-hold");
  puts(bad?"RESULT: FAIL":"RESULT: PASS"); system("cat /dev/shmem/cpd-plugin.log"); return bad; }
