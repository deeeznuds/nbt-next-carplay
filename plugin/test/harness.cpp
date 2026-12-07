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
class Parcel { public: Parcel(){} explicit Parcel(bool); bool readBool(bool&) const; void setDataPos(unsigned); bool v; uint32_t pad_[5]; };
Parcel::Parcel(bool b){ v=b; } void Parcel::setDataPos(unsigned){}
bool Parcel::readBool(bool& o) const { o=v; return true; }
template<class R,class A1,class A2,class A3,class A4> struct Delegate { void* object; R (*stub)(void*,A1); };
typedef Delegate<bool,const Parcel&,void,void,void> ActionDelegate;
typedef Delegate<bool,const BasicString<unsigned short>&,void,void,void> CdsDelegate;
CdsDelegate cds; bool cdsSet=false; std::vector<CdsDelegate> cdsAll;
class TextID { public: explicit TextID(unsigned); private: uint32_t s_[4]; };
TextID::TextID(unsigned){}
struct Q { long long at; Runnable* r; };
std::vector<Q> q; std::map<unsigned,ActionDelegate> h; std::vector<unsigned> events; std::map<unsigned,int> vis; bool started=false;
long long ms(){ timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000LL+t.tv_nsec/1000000; }
class PluginApp { public: PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&); ~PluginApp(); void post(Runnable*,unsigned); void triggerEvent(unsigned); void triggerEvent(unsigned,const Parcel&);
  void updateModel(unsigned,const TextID&); void addHandler(unsigned,unsigned,const ActionDelegate&); void setProperty(unsigned,unsigned,const Parcel&); bool start(); void cdsAddPropertyChangedEventHandler(BasicString<char>&,unsigned,const CdsDelegate&); private: uint32_t o_[1024]; };
PluginApp::PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&){} PluginApp::~PluginApp(){}
void PluginApp::post(Runnable* r,unsigned d){ Q x={ms()+d,r}; q.push_back(x); }
std::vector<int> popup;
void PluginApp::triggerEvent(unsigned e,const Parcel& p){ if(e==190)popup.push_back(p.v?1:0); }
void PluginApp::triggerEvent(unsigned e){ if(e==190){popup.push_back(1);return;} printf("[%lld] triggerEvent %u\n",ms()%100000,e); events.push_back(e); }
void PluginApp::updateModel(unsigned,const TextID&){}
void PluginApp::setProperty(unsigned c,unsigned pr,const Parcel& v){ if(pr==3) vis[c]=v.v?1:0; }
void PluginApp::addHandler(unsigned st,unsigned ty,const ActionDelegate& d){ h[st*100+ty]=d; }
bool PluginApp::start(){ started=true; return true; }
void PluginApp::cdsAddPropertyChangedEventHandler(BasicString<char>&,unsigned,const CdsDelegate& d){ cdsAll.push_back(d); if(!cdsSet){ cds=d; cdsSet=true; } }
}
struct PluginAppInfo { uint16_t major,minor; const char* name; const char* vendor;
  bmw::IPluginApp*(*create)(bmw::IDispatcher&,const char*,const bmw::Bundle&,const bmw::Bundle&); void(*destroy)(bmw::IPluginApp*); };
extern "C" PluginAppInfo pluginAppInfo;
static void pump(int msec){ long long end=bmw::ms()+msec; while(bmw::ms()<end){ for(size_t i=0;i<bmw::q.size();++i) if(bmw::q[i].at<=bmw::ms()){ bmw::Runnable* r=bmw::q[i].r; bmw::q.erase(bmw::q.begin()+i); if(bmw::started) r->run(); break; } usleep(20000);} }
static void pdc(int v){ static unsigned short t[2][16]; const char* a=v==1?"{\"PDCStatus\":1}":"{\"PDCStatus\":2}"; unsigned short* b=t[v==1]; int i=0; for(;a[i];++i)b[i]=a[i]; b[i]=0; struct{const unsigned short* p;} bs={b}; bmw::cds.stub(bmw::cds.object,*(const bmw::BasicString<unsigned short>*)&bs); }
static void lights(const char* a){ static unsigned short b[40]; int i=0; for(;a[i]&&i<39;++i)b[i]=a[i]; b[i]=0; struct{const unsigned short* p;} bs={b}; bmw::CdsDelegate d=bmw::cdsAll[1]; d.stub(d.object,*(const bmw::BasicString<unsigned short>*)&bs); }
static void focus(unsigned st,bool v){ bmw::Parcel p; p.v=v; bmw::ActionDelegate d=bmw::h[st*100+1]; d.stub(d.object,p); }

static const char* L="/dev/shmem/cpd-live"; static const char* H="/dev/shmem/cpd-hold"; static const char* R="/dev/shmem/cpd-rehold";
static const char* LV="/dev/shmem/cpd-leave"; static const char* SH="/dev/shmem/cpd-show";
static void mk(const char* p){ fclose(fopen(p,"w")); }
static void stamp(long long off){ FILE* f=fopen(R,"w"); fprintf(f,"%lld\n",bmw::ms()+off); fclose(f); }
static bool has(const char* p){ return access(p,F_OK)==0; }
static int bad=0;
static void ck(bool ok,const char* what){ printf("%s: %s\n",ok?"ok  ":"FAIL",what); if(!ok)bad=1; }
int main(){
  unlink(L); unlink(H); unlink(R); unlink(LV); unlink(SH); unlink("/dev/shmem/cpd-plugin.log");
  bmw::IPluginApp* a=pluginAppInfo.create(*(bmw::IDispatcher*)0,"x",*(bmw::Bundle*)0,*(bmw::Bundle*)0);
  pump(6500); ck(bmw::events.empty(),"no event without a session");
  ck(bmw::vis[12]==0&&bmw::vis[14]==0&&bmw::vis.count(12),"no phone: open button and separator hidden");
  focus(10,true); pump(1500); ck(bmw::events.empty(),"entry page without a session: no event");
  focus(10,false); focus(13,true); pump(700); ck(!has(H),"hold page without a session: picture stays hidden");
  ck(bmw::popup.empty(),"no session: no priority event");
  mk(L); pump(1300); ck(has(H),"session starts on the hold page: picture shown");
  ck(bmw::popup.size()==3&&bmw::popup[0]==1&&bmw::popup[1]==0&&bmw::popup[2]==0,"session: priority popup shown once, closed, closed again");
  ck(bmw::vis[12]==1&&bmw::vis[14]==1,"phone connected: open button and separator shown");
  ck(bmw::events.empty(),"no event needed while the hold page has the focus");
  unlink(L); pump(700); ck(!has(H),"session ends on the hold page: picture hidden");
  mk(L); pump(700); ck(has(H),"session back: picture shown again");
  stamp(0); focus(13,false); focus(10,true); pump(400);
  ck(bmw::events.size()==1&&bmw::events[0]==200,"BACK: one event 200 brings the hold page back");
  ck(has(H),"BACK: picture never hidden");
  focus(10,false); focus(13,true); pump(300);
  stamp(0); focus(13,false); pump(400);
  ck(bmw::events.size()==2,"second BACK right after the first return: sent at once");
  pump(1200); ck(bmw::events.size()==2,"second BACK: one event only");
  ck(has(H),"second BACK: picture never hidden");
  focus(13,true); pump(300);
  stamp(-5000); focus(13,false); pump(400);
  ck(bmw::events.size()==2&&!has(H),"old key stamp + page left: hidden, not pulled back");
  focus(10,true); pump(2500); ck(bmw::events.size()==2,"entry page with a session: no automatic jump");
  focus(10,false); focus(13,true); pump(300); ck(has(H),"button -> hold page: picture shown");
  mk(LV); focus(13,false); pump(600); ck(!has(H),"MENU: hidden");
  pump(3000); ck(bmw::events.size()==2,"MENU: not pulled back");
  focus(13,true); pump(300); stamp(0); mk(LV); focus(13,false); pump(600);
  ck(!has(H)&&bmw::events.size()==2,"BACK then MENU: MENU wins");
  unlink(L); pump(1200); mk(L); pump(1500);
  ck(bmw::events.size()==3,"new session: one automatic event");
  focus(13,true); pump(600); focus(13,false); pump(600); ck(!has(H),"camera took the screen: hidden");
  size_t n0=bmw::events.size(); mk(SH); pump(1500); ck(bmw::events.size()>=n0+1,"camera gone: event");
  focus(13,true); pump(600); mk(LV); focus(13,false); pump(600); size_t nc=bmw::events.size(); mk(SH); pump(1500);
  ck(bmw::events.size()==nc,"camera gone after MENU: no return");
  focus(10,true); pump(300); focus(10,false);
  focus(13,true); pump(600); ck(has(H),"held before the parking view");
  pdc(1); pump(300); ck(!has(H),"parking view: hidden");
  pump(1500); ck(!has(H),"parking view: stays hidden while the hold page has the focus");
  pdc(2); pump(700); ck(has(H),"parking view off: shown again");
  size_t n1=bmw::events.size();
  pdc(1); pump(100); focus(13,false); pump(4000); ck(bmw::events.size()==n1&&!has(H),"parking view took the page: no event, hidden");
  const char* HK="/dev/shmem/cpd-hmikey"; unlink(HK);
  pdc(2); pump(400); ck(!has(HK),"parking view off: no MENU request at once");
  pump(1100); ck(bmw::events.size()>=n1+1,"parking view off: event");
  ck(has(HK),"request not taken for a second: MENU asked from the daemon");
  unlink(HK); pump(3000); ck(!has(HK),"MENU asked once for one parking view");
  focus(13,true); pump(600);
  size_t before=bmw::events.size();
  for(int i=0;i<14;i++){ stamp(0); focus(13,false); pump(1300); focus(13,true); pump(200); }
  ck(bmw::events.size()==before+14,"fourteen BACK presses in a row: fourteen events, no loop guard");
  ck(has(H),"fourteen BACK presses: picture still shown");
  ck(bmw::events.back()==200+(bmw::events.size()-1)%500&&bmw::events[bmw::events.size()-2]!=bmw::events.back(),"event pool: a new event for every request");
  size_t n4=bmw::events.size();
  pdc(1); pump(100); focus(13,false); pump(600); pdc(2); pump(300);
  ck(bmw::events.size()==n4+1,"parking view off: one event at once");
  pump(4000); ck(bmw::events.size()>=n4+3,"event not taken by the HMI: asked again until it is");
  focus(13,true); pump(300); size_t n4b=bmw::events.size(); pump(3000);
  ck(bmw::events.size()==n4b&&has(H),"hold page has the focus: no more requests, shown");
  focus(13,false); pump(700); pdc(1); pump(300); pdc(2); pump(300); pdc(1); pump(300); pdc(2); pump(1500);
  ck(bmw::events.size()>n4b,"sensors on and off twice: the return is still wanted");
  focus(13,true); pump(600); ck(has(H),"back on the hold page: shown");
  unlink(HK);
  pdc(1); pump(300); pdc(2); pump(700); ck(has(H),"parking view over the held page: shown again without an event");
  pump(1500); ck(!has(HK),"parking view over the held page: no MENU request");
  pdc(1); pump(100); focus(13,false); pump(600); pdc(2); pump(150); focus(13,true); pump(2000);
  ck(!has(HK),"request taken at once: no MENU request");
  size_t n5=bmw::events.size();
  pdc(1); pump(100); focus(13,false); pump(600); mk(LV); pdc(2); pump(1500);
  ck(bmw::events.size()==n5,"MENU during the parking view: no return");
  focus(10,true); pump(3000); ck(bmw::events.size()==n5,"entry page after MENU: no jump");
  unlink(L); pump(1200); ck(bmw::vis[12]==0,"phone gone: open button hidden");
  const char* RS="/dev/shmem/cpd-restart"; unlink(RS);
  focus(21,true); pump(200); ck(!has(RS),"restart page without the question (HMI restored it): nothing happens");
  focus(21,false); focus(10,true); pump(200); focus(10,false); focus(20,true); pump(200); focus(20,false); focus(10,true); pump(200);
  focus(10,false); focus(21,true); pump(200); ck(!has(RS),"question, cancel, then the restart page alone: nothing happens");
  focus(21,false); focus(20,true); pump(200); focus(20,false); focus(21,true); pump(200); ck(has(RS),"question then confirm: restart runs");
  unlink(RS); focus(21,false); focus(21,true); pump(200); ck(!has(RS),"restart page again without a new question: nothing happens");
  ck(bmw::popup.size()==3,"priority popup never sent again");
  const char* NI="/dev/shmem/cpd-night"; unlink(NI);
  ck(bmw::cdsAll.size()==2,"two car data handlers: parking sensors and headlights");
  lights("{\"headlights\":1}"); ck(has(NI),"headlights on: night file");
  lights("{\"error\":400}"); ck(has(NI),"error answer: night file kept");
  lights("{\"headlights\":0}"); ck(!has(NI),"headlights off: night file removed");
  lights("{\"headlights\":2}"); ck(has(NI),"headlights value 2: night file");
  unlink(NI);
  pluginAppInfo.destroy(a); unlink(L); unlink(H); unlink(R); unlink(LV); unlink(SH);
  puts(bad?"RESULT: FAIL":"RESULT: PASS"); return bad; }
