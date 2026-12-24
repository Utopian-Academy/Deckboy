"""Compile the actual VST3 constructor, open and destructor with protocol mocks.

Covers established and failed initialization stages without claiming a real
vendor plugin, OS or hardware compatibility test.
"""
import pathlib, subprocess, tempfile, sys, os, shlex
s=pathlib.Path(sys.argv[1] if len(sys.argv)>1 else 'native/platform/audio_plugin_vst3.inc').read_text(encoding='utf-8')
cls=s.index('class Vst3Instance final'); a=s.index('  Vst3Instance(std::shared_ptr<Vst3Module>',cls); b=s.index('  bool process(',a)
methods=s[a:b]; a=s.index('  std::shared_ptr<Vst3Module> module_;',cls); b=s.index('  int overruns_',a); members=s[a:b]
cpp=r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>
using TUID=unsigned char[16]; using int32=int;
constexpr int kResultOk=0,kResultFalse=1,kNotImplemented=-1;
std::vector<std::string> errors; std::string scenario;
void need(bool ok,const char* msg){if(!ok)errors.push_back(scenario+": "+msg);}
struct Config {bool split=true,headless=false,componentFactoryFail=false,componentInitFail=false,processorFail=false,controllerFactoryFail=false,controllerInitFail=false,componentPointFail=false,controllerPointFail=false,componentConnectFail=false,controllerConnectFail=false,noOutput=false,setupFail=false,activateFail=false,noProcessingNotification=false;};
struct State;struct MemoryStream{void rewind(){}};struct PluginParameter{};struct HostComponentHandler{};struct PluginDescriptor{bool isInstrument=false;};int& hostContext(){static int context;return context;}
namespace Vst{
  constexpr int kAudio=1,kEvent=2,kInput=0,kOutput=1,kRealtime=0,kSample32=0;
  using SpeakerArrangement=int;struct SpeakerArr {static constexpr int kStereo=2;};
  struct ProcessSetup{int processMode=0,symbolicSampleSize=0,maxSamplesPerBlock=0;double sampleRate=0;};
}
struct Mock {
  State* s;
  explicit Mock(State* p):s(p){}
  int initialize(void*);int terminate();int release();int queryInterface(int,void**);int getControllerClassId(TUID);
  int setComponentHandler(HostComponentHandler*);int connect(Mock*);int disconnect(Mock*);int getState(MemoryStream*);int setComponentState(MemoryStream*);
  int getBusCount(int,int);int setBusArrangements(Vst::SpeakerArrangement*,int,Vst::SpeakerArrangement*,int);int activateBus(int,int,int,bool);int setupProcessing(Vst::ProcessSetup&);int setActive(bool);int setProcessing(bool);
};
namespace Vst {
  struct IComponent:Mock{using Mock::Mock;static constexpr int iid=1;};
  struct IAudioProcessor:Mock{using Mock::Mock;static constexpr int iid=2;};
  struct IEditController:Mock{using Mock::Mock;static constexpr int iid=3;};
  struct IConnectionPoint:Mock{using Mock::Mock;static constexpr int iid=4;};
}
struct State {
  Config& c; bool editor;int refs=0,initCalls=0,successfulInits=0,terms=0,starts=0,stops=0,activations=0,deactivations=0,connectionCalls=0,successfulConnections=0,disconnects=0;
  bool initialized=false,active=false,notified=false,handler=false,connected=false,setup=false;
  Vst::IComponent component{this};Vst::IAudioProcessor processor{this};Vst::IEditController controller{this};Vst::IConnectionPoint point{this};
  State(Config& config,bool isEditor):c(config),editor(isEditor){}
};
int Mock::initialize(void*){++s->initCalls;need(!s->initialized,"double initialize");if(s->editor?s->c.controllerInitFail:s->c.componentInitFail)return kResultFalse;s->initialized=true;++s->successfulInits;return kResultOk;}
int Mock::terminate(){++s->terms;need(s->initialized&&!s->active&&!s->notified&&!s->connected&&!s->handler,"terminate outside initialized/stopped/detached state");s->initialized=false;return kResultOk;}
int Mock::release(){need(s->refs>0,"over-release");--s->refs;return s->refs;}
int Mock::queryInterface(int iid,void** out){need(s->initialized,"query on uninitialized object");*out=nullptr;
  if(iid==Vst::IAudioProcessor::iid&&!s->c.processorFail)*out=&s->processor;
  if(iid==Vst::IEditController::iid&&!s->editor&&!s->c.split&&!s->c.headless)*out=&s->controller;
  if(iid==Vst::IConnectionPoint::iid&&!(s->editor?s->c.controllerPointFail:s->c.componentPointFail))*out=&s->point;
  if(!*out){return kResultFalse;}++s->refs;return kResultOk;}
int Mock::getControllerClassId(TUID id){need(s->initialized,"controller id on uninitialized component");if(s->c.headless||!s->c.split)return kResultFalse;std::memset(id,0,16);id[0]=2;return kResultOk;}
int Mock::setComponentHandler(HostComponentHandler* p){need(s->initialized,"handler call on uninitialized controller");s->handler=p!=nullptr;return kResultOk;}
int Mock::connect(Mock* peer){++s->connectionCalls;need(s->initialized&&peer->s->initialized&&!s->connected,"invalid connect");if(s->editor?s->c.controllerConnectFail:s->c.componentConnectFail)return kResultFalse;s->connected=true;++s->successfulConnections;return kResultOk;}
int Mock::disconnect(Mock* peer){++s->disconnects;need(s->initialized&&peer->s->initialized&&s->connected&&!s->active,"disconnect unconnected/terminated object");s->connected=false;return kResultOk;}
int Mock::getState(MemoryStream*){need(s->initialized,"state read before initialize");return kResultOk;}
int Mock::setComponentState(MemoryStream*){need(s->initialized,"state given to failed controller");return kResultOk;}
int Mock::getBusCount(int type,int dir){need(s->initialized,"bus count before initialize");return type==Vst::kAudio?(dir==Vst::kOutput&&s->c.noOutput?0:1):0;}
int Mock::setBusArrangements(Vst::SpeakerArrangement*,int,Vst::SpeakerArrangement*,int){need(s->initialized&&!s->active,"bus arrangement in invalid phase");return kResultOk;}
int Mock::activateBus(int,int,int,bool){need(s->initialized&&!s->active,"activate bus in invalid phase");return kResultOk;}
int Mock::setupProcessing(Vst::ProcessSetup&){need(s->initialized&&!s->active,"setup in invalid phase");if(s->c.setupFail)return kResultFalse;s->setup=true;return kResultOk;}
int Mock::setActive(bool on){if(on){need(s->initialized&&s->setup&&!s->active,"activate before setup");if(s->c.activateFail)return kResultFalse;s->active=true;++s->activations;}else{need(s->initialized&&s->active&&!s->notified,"deactivate without successful activation");s->active=false;++s->deactivations;}return kResultOk;}
int Mock::setProcessing(bool on){need(s->initialized&&s->active,"processing notification while not active");if(on){need(!s->notified,"duplicate start");s->notified=true;++s->starts;}else{need(s->notified,"stop without start");s->notified=false;++s->stops;}return s->c.noProcessingNotification?kNotImplemented:kResultOk;}
struct IPluginFactory{State& a;State& b;int createInstance(const TUID,int iid,void** out){*out=nullptr;if(iid==Vst::IComponent::iid){if(a.c.componentFactoryFail)return kResultFalse;*out=&a.component;++a.refs;}else if(iid==Vst::IEditController::iid){if(b.c.controllerFactoryFail)return kResultFalse;*out=&b.controller;++b.refs;}return *out?kResultOk:kResultFalse;}};
struct Vst3Module{IPluginFactory f;Vst3Module(State& a,State& b):f{a,b}{}IPluginFactory* factory(){return &f;}};
struct AudioPluginInstance{virtual ~AudioPluginInstance()=default;};
class Vst3Instance final:public AudioPluginInstance{public:
''' + methods + r'''
private:
  void askLatency(){need(component_&&component_->s->active,"latency asks before activation");}
  void readParameters(){if(controller_)need(controller_->s->initialized,"read parameters from failed controller");}
''' + members + r'''
};
void run(std::string name,Config c,bool expected){scenario=std::move(name);auto before=errors.size();State a(c,false),b(c,true);bool opened=false;{Vst3Instance v(std::make_shared<Vst3Module>(a,b),{});TUID cid{};opened=v.open(cid,48000,64);}
   need(opened==expected,"open result differs");for(auto* p:{&a,&b}){need(p->refs==0,"leaked reference");need(p->terms==p->successfulInits,"terminate must match successful initialize exactly");need(p->activations==p->deactivations,"activation pair mismatch");need(p->starts==p->stops,"processing pair mismatch");need(p->successfulConnections==p->disconnects,"directional connection pair mismatch");}
   std::cout<<(errors.size()==before?"PASS ":"FAIL ")<<scenario<<'\n';}
int main(){Config c;run("split success",c,true);c={};c.split=false;run("single success",c,true);c={};c.headless=true;run("headless success",c,true);c={};c.noProcessingNotification=true;run("SDK default setProcessing result",c,true);
 c={};c.componentFactoryFail=true;run("factory refusal",c,false);c={};c.componentInitFail=true;run("component initialize refusal",c,false);c={};c.processorFail=true;run("processor query refusal",c,false);c={};c.noOutput=true;run("no output bus",c,false);c={};c.setupFail=true;run("setup refusal",c,false);c={};c.activateFail=true;run("activate refusal",c,false);
 c={};c.controllerFactoryFail=true;run("optional controller creation refusal",c,true);c={};c.controllerInitFail=true;run("optional controller initialize refusal",c,true);c={};c.componentConnectFail=true;run("component connection refusal",c,true);c={};c.controllerConnectFail=true;run("controller connection refusal",c,true);c={};c.componentConnectFail=c.controllerConnectFail=true;run("both connection refusals",c,true);c={};c.controllerPointFail=true;run("partial connection query",c,true);
 for(auto& e:errors) {std::cerr<<e<<'\n';}return errors.empty()?0:1;}
'''
with tempfile.TemporaryDirectory() as t:
    src=pathlib.Path(t)/'check.cpp';src.write_text(cpp,encoding='utf-8');exe=pathlib.Path(t)/'check'
    subprocess.run(shlex.split(os.getenv('CXX','c++'))+['-std=c++17','-Wall','-Wextra',str(src),'-o',str(exe)],check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
