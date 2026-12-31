#define DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION 1
#include "core/projection_calibration_session.hpp"
#include "core/masks.hpp"
#include "core/fs.hpp"   // dbfs: the Intel Mac build runs on 10.13, before std::filesystem
#include <cstdlib>
#include <iostream>
struct SDL_Rect {int x,y,w,h;};
struct SDL_FRect {float x,y,w,h;};
struct SDL_FPoint {float x,y;};
struct SDL_Color {unsigned char r,g,b,a;};
constexpr unsigned SDL_WINDOW_HIDDEN=1,SDL_WINDOW_FULLSCREEN=2;
struct SDL_Window {unsigned flags=SDL_WINDOW_HIDDEN;};
unsigned SDL_GetWindowFlags(SDL_Window* w){return w->flags;}
uint64_t tick=100;
uint64_t SDL_GetTicks(){return tick;}
unsigned previewCalls=0;
void SDL_SetRenderDrawColor(void*,int,int,int,int){}
void SDL_RenderLine(void*,float,float,float,float){++previewCalls;}
void SDL_RenderFillRect(void*,const SDL_FRect*){++previewCalls;}
namespace Primitives {void fillRect(void*,const SDL_Rect&,SDL_Color){++previewCalls;}}
struct OutputTarget {
 std::string outputId="first",outputType="window",displayName="display";
 int displayIndex=0,mirrorSourceOutputIndex=-1,outputOrientationDegrees=0;
 bool enabled=false,streamEnabled=false,ndiEnabled=false,ndiKeyEnabled=false,deckLinkEnabled=false,spoutEnabled=false,st2110Enabled=false;
 bool noScreen=false,outputFlipHorizontal=false,outputFlipVertical=false,outputTestCardEnabled=false,aoiPixelForPixel=false;
 float aoiLeft=0,aoiRight=0,aoiTop=0,aoiBottom=0;
 std::vector<int> slices;
 bool warpEnabled=false,warpGridSmooth=true;
 std::string warpMode="perspective";
 float warpTopLeftX=2,warpTopLeftY=0,warpTopRightX=0,warpTopRightY=0,
 warpBottomRightX=0,warpBottomRightY=0,warpBottomLeftX=0,warpBottomLeftY=0;
 int warpGridCols=3,warpGridRows=3;
 std::vector<float> warpGridOffsets=std::vector<float>(18,3);
 float edgeBlendLeft=.25f;
 std::string matteAspect="mask:keep",maskId;
};
struct Deck {bool ndiEnabled=false;};
struct Project {bool outputFollowDisplay=false,outputCanvasEnabled=false,webMonitorEnabled=false;
 unsigned hdrOutputs=0,hdrAutoOutputs=0;
 int focusedOutputIndex=0,outputRenderWidth=1920,outputRenderHeight=1080;
 std::vector<OutputTarget> outputs=std::vector<OutputTarget>(2);
 std::vector<Deck> decks{Deck{}};
 std::vector<deckboy::masks::Mask> masks;
};
struct OutputRuntime{SDL_Window* outputWindow=nullptr;};
struct Palette {SDL_Color dark{},light{200,200,200,255};};
struct App {
 using MaskModel=deckboy::masks::Mask;
 bool settingsOpen_=true,recording=false,remoteCallerIsNetwork_=false;int remoteDispatchDepth_=0;int settingsTab_=3,settingsVideoSubTab_=1;
 Project project_;
 std::vector<OutputRuntime> outputRuntimes_;
 dbfs::path currentProjectFile_="show";
 uint64_t projectEditSerial_=0;
 unsigned undoCount=0,dirtyCount=0;
 std::string lastToast;
 void* controlRenderer_=nullptr;Palette pal;
 static constexpr int kSettingsActionProjectionCalibrationArm=60110,kSettingsActionProjectionCalibrationPreview=60111,
 kSettingsActionProjectionCalibrationCapture=60112,kSettingsActionProjectionCalibrationApply=60113,kSettingsActionProjectionCalibrationCancel=60114,kSettingsActionProjectionCalibrationUndo=60115,
 kSettingsActionProjectionMaskPreview=60116,kSettingsActionProjectionMaskInclude=60117,kSettingsActionProjectionDepthPreview=60118,kSettingsActionProjectionGridPreview=60119;
 bool recordingActive() const{return recording;}
 const OutputTarget& focusedOutput()const{return project_.outputs[size_t(project_.focusedOutputIndex)];}
 OutputTarget& focusedOutputMutable(){return project_.outputs[size_t(project_.focusedOutputIndex)];}
 std::pair<int,int> fixedOutputRenderSize() const{return {project_.outputRenderWidth,project_.outputRenderHeight};}
 std::string nextMaskId()const{return "m1";}
 const MaskModel* findMask(const std::string& id)const{
  for(const auto& m:project_.masks)if(m.id==id)return &m;
  return nullptr;
 }
 int countMaskUses(const std::string& id)const{
  int n=0;for(const auto& o:project_.outputs)n+=o.maskId==id||o.matteAspect=="mask:"+id;return n;
 }
 void triggerToast(const char* s){lastToast=s;}
 void pushUndoSnapshot(bool){++undoCount;}
 void markProjectDirty(){++dirtyCount;++projectEditSerial_;}
#include "app/app_projection_calibration.ipp"
};
unsigned checks=0;
void ck(bool b,const char* why){++checks;if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
using namespace deckboy::projection;
int main(){
 App a;auto& first=a.project_.outputs[0];auto& second=a.project_.outputs[1];second.outputId="second";
 auto old=readWarp(first),other=readWarp(second);
 ck(a.projectionCalibrationEligible(),"inactive eligible");
 a.recording=true;ck(!a.projectionCalibrationEligible(),"recording rejects");a.recording=false;
 a.project_.webMonitorEnabled=true;ck(!a.projectionCalibrationEligible(),"web monitor rejects");a.project_.webMonitorEnabled=false;
 first.spoutEnabled=true;ck(!a.projectionCalibrationEligible(),"Spout rejects");first.spoutEnabled=false;
 first.ndiEnabled=true;ck(!a.projectionCalibrationEligible(),"NDI rejects");first.ndiEnabled=false;
 first.streamEnabled=true;ck(!a.projectionCalibrationEligible(),"stream rejects");first.streamEnabled=false;
 a.project_.decks[0].ndiEnabled=true;ck(!a.projectionCalibrationEligible(),"deck NDI rejects");a.project_.decks[0].ndiEnabled=false;
 a.project_.hdrOutputs=1;ck(!a.projectionCalibrationEligible(),"HDR rejects");a.project_.hdrOutputs=0;
 a.project_.outputFollowDisplay=true;ck(!a.projectionCalibrationEligible(),"native-follow raster rejects");a.project_.outputFollowDisplay=false;
 a.project_.outputCanvasEnabled=true;ck(!a.projectionCalibrationEligible(),"canvas rejects");a.project_.outputCanvasEnabled=false;
 first.aoiLeft=.1f;ck(!a.projectionCalibrationEligible(),"AOI rejects");first.aoiLeft=0;
 first.slices.push_back(1);ck(!a.projectionCalibrationEligible(),"slice rejects");first.slices.clear();
 first.outputFlipHorizontal=true;ck(!a.projectionCalibrationEligible(),"flip rejects");first.outputFlipHorizontal=false;
 first.outputOrientationDegrees=90;ck(!a.projectionCalibrationEligible(),"rotation rejects");first.outputOrientationDegrees=0;
 first.mirrorSourceOutputIndex=1;ck(!a.projectionCalibrationEligible(),"mirror rejects");first.mirrorSourceOutputIndex=-1;
 first.warpGridOffsets.resize(163);ck(!a.projectionCalibrationEligible(),"oversized grid rejects");installWarp(first,old);

 ck(a.handleProjectionCalibrationAction(60113)&&readWarp(first)==old&&a.undoCount==0,"unarmed apply no write");
 a.remoteDispatchDepth_=1;a.handleProjectionCalibrationAction(60110);ck(!a.projectionCalibration_.active(),"remote click arm blocked");
 a.remoteDispatchDepth_=0;a.remoteCallerIsNetwork_=true;a.handleProjectionCalibrationAction(60110);ck(!a.projectionCalibration_.active(),"remote network arm blocked");a.remoteCallerIsNetwork_=false;

 a.handleProjectionCalibrationAction(60110);ck(a.projectionCalibration_.phase()==Phase::Armed,"arm");
 a.drawProjectionCalibrationPreview({0,0,128,64});ck(previewCalls>1,"actual preview draw");
 a.handleProjectionCalibrationAction(60112);
 for(unsigned i=0;i<2*count({1920,1080});i++){++tick;a.projectionCalibrationTick();}
 ck(a.projectionCalibration_.phase()==Phase::Ready&&readWarp(first)==old,"ready no mutation");
 unsigned p=previewCalls;a.drawProjectionCalibrationPreview({0,0,128,64});ck(previewCalls>p,"actual proposal draw");
 a.handleProjectionCalibrationAction(60116);ck(a.projectionCalibration_.maskProposal()&&a.projectionCalibration_.maskView(),"real mask proposal");
 a.handleProjectionCalibrationAction(60117);ck(a.projectionCalibration_.includesMask(),"explicit include");
 a.handleProjectionCalibrationAction(60118);ck(a.projectionCalibration_.depthView(),"relative sweep preview");
 a.drawProjectionCalibrationPreview({0,0,128,64});auto depth=a.projectionCalibration_.disparity();tick+=901;a.projectionCalibrationTick();ck(a.projectionCalibration_.disparity()!=depth,"timed sweep advances");
 ck(first.maskId.empty()&&a.project_.masks.empty(),"preview never writes mask");
 a.remoteCallerIsNetwork_=true;a.handleProjectionCalibrationAction(60113);a.remoteCallerIsNetwork_=false;
 ck(readWarp(first)==old&&a.project_.masks.empty()&&a.undoCount==0,"remote apply blocked");

 a.handleProjectionCalibrationAction(60113);
 ck(a.projectionCalibration_.phase()==Phase::Applied&&first.warpEnabled&&readWarp(first)!=old&&a.undoCount==1&&a.dirtyCount==1,"explicit commit");
 ck(readWarp(second)==other&&first.edgeBlendLeft==.25f&&first.matteAspect=="mask:keep"&&!first.enabled,"other fields exact");
 ck(first.maskId=="m1"&&a.project_.masks.size()==1&&a.project_.masks[0].paths[0].points.size()==32,"actual native mask committed");
 auto raster=deckboy::masks::rasterizeMask(a.project_.masks[0],160,90);
 ck(raster.size()==14400&&std::count(raster.begin(),raster.end(),uint8_t(255))>50&&std::count(raster.begin(),raster.end(),uint8_t(0))>1000,"actual native mask raster");
 ck(second.maskId.empty(),"other mask exact");
 second.maskId=first.maskId;a.handleProjectionCalibrationAction(60115);
 ck(a.undoCount==1&&first.maskId=="m1","shared mask refuses rollback");second.maskId.clear();
 a.project_.masks[0].paths[0].points[0].x+=.001f;a.handleProjectionCalibrationAction(60115);
 ck(a.undoCount==1&&first.maskId=="m1","modified path refuses rollback");
 a.project_.masks[0].paths[0].points[0].x-=.001f;
 // Float addition/subtraction can round; restore the exact original point.
 a.project_.masks[0]=*a.projectionCalibrationMaskSnapshot_;

 a.handleProjectionCalibrationAction(60115);ck(readWarp(first)==old&&a.undoCount==2&&a.dirtyCount==2&&first.maskId.empty()&&a.project_.masks.empty(),"explicit exact combined undo");
 a.handleProjectionCalibrationAction(60110);a.handleProjectionCalibrationAction(60112);a.settingsOpen_=false;a.projectionCalibrationTick();
 ck(a.projectionCalibration_.phase()==Phase::Rejected,"close abort");
 a.settingsOpen_=true;a.handleProjectionCalibrationAction(60110);a.handleProjectionCalibrationAction(60112);
 second.enabled=true;a.projectionCalibrationTick();a.handleProjectionCalibrationAction(60113);
 ck(readWarp(first)==old&&readWarp(second)==other&&a.undoCount==2,"other active output rejects");
 second.enabled=false;SDL_Window w;w.flags=0;a.outputRuntimes_.push_back({&w});
 ck(!a.projectionCalibrationEligible(),"visible window rejects");w.flags=SDL_WINDOW_HIDDEN;ck(a.projectionCalibrationEligible(),"hidden only permits");
 a.handleProjectionCalibrationAction(60110);a.handleProjectionCalibrationAction(60112);first.displayIndex=2;a.projectionCalibrationTick();
 ck(a.projectionCalibration_.phase()==Phase::Rejected,"display identity change abort");
 first.displayIndex=0;
 a.handleProjectionCalibrationAction(60110);a.handleProjectionCalibrationAction(60112);++a.projectEditSerial_;a.projectionCalibrationTick();
 ck(a.projectionCalibration_.phase()==Phase::Rejected,"show edit abort");
 a.handleProjectionCalibrationAction(60110);a.handleProjectionCalibrationAction(60114);ck(!a.projectionCalibration_.active(),"explicit abort");
 ck(a.undoCount==2&&readWarp(first)==old,"no extra writes");
 first.maskId="preexisting";a.handleProjectionCalibrationAction(60110);a.handleProjectionCalibrationAction(60112);
 for(unsigned i=0;i<2*count({1920,1080});i++){++tick;a.projectionCalibrationTick();}
 a.handleProjectionCalibrationAction(60116);a.handleProjectionCalibrationAction(60117);
 ck(!a.projectionCalibration_.includesMask()&&first.maskId=="preexisting","pre-existing mask never replaced");
 a.handleProjectionCalibrationAction(60113);ck(first.maskId=="preexisting"&&a.project_.masks.empty(),"warp-only preserves mask reference");
 a.handleProjectionCalibrationAction(60115);ck(first.maskId=="preexisting"&&readWarp(first)==old,"warp-only undo preserves existing mask");

 std::cout<<"PASS "<<checks<<" actual App .ipp handler checks (SDL/project test doubles, not linked native app)\n";
}
