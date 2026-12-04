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
CdsDelegate cds; bool cdsSet=false;
class TextID { public: explicit TextID(unsigned); private: uint32_t s_[4]; };
TextID::TextID(unsigned){}
struct Q { long long at; Runnable* r; };
std::vector<Q> q; std::map<unsigned,ActionDelegate> h; std::vector<unsigned> events; std::map<unsigned,int> vis; bool started=false;
long long ms(){ timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000LL+t.tv_nsec/1000000; }
class PluginApp { public: PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&); ~PluginApp(); void post(Runnable*,unsigned); void triggerEvent(unsigned);
  void updateModel(unsigned,const TextID&); void addHandler(unsigned,unsigned,const ActionDelegate&); void setProperty(unsigned,unsigned,const Parcel&); bool start(); void cdsAddPropertyChangedEventHandler(BasicString<char>&,unsigned,const CdsDelegate&); private: uint32_t o_[1024]; };
PluginApp::PluginApp(IDispatcher&,BasicString<char>,const Bundle&,const Bundle&){} PluginApp::~PluginApp(){}
void PluginApp::post(Runnable* r,unsigned d){ Q x={ms()+d,r}; q.push_back(x); }
void PluginApp::triggerEvent(unsigned e){ printf("[%lld] triggerEvent %u\n",ms()%100000,e); events.push_back(e); }
void PluginApp::updateModel(unsigned,const TextID&){}
void PluginApp::setProperty(unsigned c,unsigned pr,const Parcel& v){ if(pr==3) vis[c]=v.v?1:0; }
void PluginApp::addHandler(unsigned st,unsigned ty,const ActionDelegate& d){ h[st*100+ty]=d; }
bool PluginApp::start(){ started=true; return true; }
void PluginApp::cdsAddPropertyChangedEventHandler(BasicString<char>&,unsigned,const CdsDelegate& d){ if(!cdsSet){ cds=d; cdsSet=true; } }
}
namespace hmi {
int findCode=-1, focusState=0; bool busyFlag=false, forceOk=true, thread=true; std::vector<int> forced;
int find(){ return findCode; } bool onThread(){ return thread; } int focus(){ return focusState; } bool busy(){ return busyFlag; }
bool force(int s){ printf("[%lld] force %d\n",bmw::ms()%100000,s); forced.push_back(s); if(forceOk)focusState=s; return forceOk; }
}
struct PluginAppInfo { uint16_t major,minor; const char* name; const char* vendor;
  bmw::IPluginApp*(*create)(bmw::IDispatcher&,const char*,const bmw::Bundle&,const bmw::Bundle&); void(*destroy)(bmw::IPluginApp*); };
extern "C" PluginAppInfo pluginAppInfo;
static void pump(int msec){ long long end=bmw::ms()+msec; while(bmw::ms()<end){ for(size_t i=0;i<bmw::q.size();++i) if(bmw::q[i].at<=bmw::ms()){ bmw::Runnable* r=bmw::q[i].r; bmw::q.erase(bmw::q.begin()+i); if(bmw::started) r->run(); break; } usleep(20000);} }
static void pdc(int v){ static unsigned short t[2][16]; const char* a=v==1?"{\"PDCStatus\":1}":"{\"PDCStatus\":2}"; unsigned short* b=t[v==1]; int i=0; for(;a[i];++i)b[i]=a[i]; b[i]=0; struct{const unsigned short* p;} bs={b}; bmw::cds.stub(bmw::cds.object,*(const bmw::BasicString<unsigned short>*)&bs); }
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
  mk(L); pump(1300); ck(has(H),"session starts on the hold page: picture shown");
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
  pdc(2); pump(1500); ck(bmw::events.size()>=n1+1,"parking view off: event");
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
  pdc(1); pump(300); pdc(2); pump(700); ck(has(H),"parking view over the held page: shown again without an event");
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
  ck(hmi::forced.empty(),"HMI state manager not recognised: nothing forced in the whole run");
  pluginAppInfo.destroy(a); unlink(L); unlink(H); unlink(R); unlink(LV); unlink(SH);

  const char* D="/var/opt/hmi/data/rw/Plugins/NbtCarPlay"; char FM[200]; snprintf(FM,sizeof(FM),"%s/force",D);
  char cmd[300]; snprintf(cmd,sizeof(cmd),"mkdir -p %s && rm -f %s/force %s/noforce %s/boots %s/off",D,D,D,D,D); if(system(cmd)){}
  const int HOLD=1300, PARK=858;
  bmw::q.clear(); bmw::events.clear(); bmw::h.clear(); bmw::cdsSet=false; hmi::findCode=0;
  a=pluginAppInfo.create(*(bmw::IDispatcher*)0,"x",*(bmw::Bundle*)0,*(bmw::Bundle*)0);
  pump(6500); mk(L); pump(1300); ck(bmw::events.size()==1,"second run, session starts: one event");
  hmi::focusState=HOLD; focus(13,true); pump(1300); ck(has(H),"second run: hold page shown");
  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); ck(!has(H),"parking view on: hidden");
  size_t ev=bmw::events.size();
  pdc(2); ck(hmi::forced.empty(),"parking view off: nothing forced inside the sensor callback");
  pump(200); ck(hmi::forced.size()==1&&hmi::forced[0]==HOLD,"parking view off: the hold page is forced once, at once");
  ck(bmw::events.size()==ev,"forced return: no focus event sent");
  focus(13,true); pump(2500); ck(has(H)&&hmi::forced.size()==1&&bmw::events.size()==ev,"after the forced return: shown, nothing more sent");

  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); hmi::busyFlag=true; pdc(2); pump(700);
  ck(hmi::forced.size()==1&&bmw::events.size()==ev,"state manager busy: not forced, no event");
  hmi::busyFlag=false; pump(1200); ck(hmi::forced.size()==2,"state manager free again: forced on a later pass");
  focus(13,true); pump(600); ck(has(H),"return after a busy state manager: shown");

  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); hmi::focusState=777; pdc(2); pump(300);
  ck(hmi::forced.size()==2&&bmw::events.size()==ev+1,"another page after the parking view: not forced, plain request");
  hmi::focusState=HOLD; focus(13,true); pump(1200);

  hmi::thread=false;
  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); pdc(2); pump(300);
  ck(hmi::forced.size()==2&&bmw::events.size()==ev+2,"not on the HMI thread: not forced, plain request");
  hmi::thread=true; hmi::focusState=HOLD; focus(13,true); pump(1200);

  hmi::forceOk=false;
  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); pdc(2); pump(300);
  ck(hmi::forced.size()==3&&bmw::events.size()==ev+3,"forced move refused by the HMI: plain request follows");
  ck(!has(FM),"forced move returned: no 'force' file left");
  hmi::forceOk=true; hmi::focusState=HOLD; focus(13,true); pump(1200);

  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); pdc(2); pump(300);
  ck(hmi::forced.size()==3&&bmw::events.size()==ev+4,"fourth forced move in one minute: not forced, plain request instead");
  hmi::focusState=HOLD; focus(13,true); pump(600);

  hmi::focusState=PARK; pdc(1); pump(700); pdc(2); pump(700);
  ck(hmi::forced.size()==3&&bmw::events.size()==ev+4&&has(H),"parking view while the hold page keeps the focus: nothing forced, shown again");
  pluginAppInfo.destroy(a); unlink(L); unlink(H); unlink(R); unlink(LV); unlink(SH);

  mk(FM); bmw::q.clear(); bmw::events.clear(); bmw::h.clear(); bmw::cdsSet=false; hmi::forced.clear();
  a=pluginAppInfo.create(*(bmw::IDispatcher*)0,"x",*(bmw::Bundle*)0,*(bmw::Bundle*)0);
  pump(6500); mk(L); pump(1300); hmi::focusState=HOLD; focus(13,true); pump(1300);
  hmi::focusState=PARK; focus(13,false); pump(60); pdc(1); pump(700); ev=bmw::events.size(); pdc(2); pump(300);
  ck(hmi::forced.empty()&&bmw::events.size()==ev+1,"'force' file left by an unfinished move: never forced, plain request");
  pluginAppInfo.destroy(a); unlink(L); unlink(H); unlink(R); unlink(LV); unlink(SH);
  snprintf(cmd,sizeof(cmd),"rm -f %s/force %s/boots",D,D); if(system(cmd)){}
  puts(bad?"RESULT: FAIL":"RESULT: PASS"); return bad; }
