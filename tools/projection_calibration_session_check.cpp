#include "core/projection_calibration_session.hpp"
#include <cstdlib>
#include <iostream>
using namespace deckboy::projection;
unsigned checks=0;
void ck(bool b,const char* msg){++checks;if(!b){std::cerr<<"FAIL "<<msg<<"\n";std::exit(1);}}
int main(){
 Identity id{"output-id","show",42,{1920,1080},"display-0"};
 WarpFields before;before.enabled=true;before.mode="perspective";before.cols=3;before.rows=3;before.offsets.assign(18,4);before.corners[0]=3;
 CalibrationSession s;ck(s.phase()==Phase::Idle,"default off");
 ck(!s.prepareApply(id,before,0,true),"idle cannot apply");
 ck(!s.start()&&!s.captureStep()&&!s.previewNext(),"idle no capture or preview");
 ck(s.arm(id,before,1,100),"arm explicit");ck(s.previewNext(),"manual static pattern");
 ck(!s.prepareApply(id,before,101,true),"armed no apply");
 ck(s.start(),"capture explicit");
 ck(!s.prepareApply(id,before,102,true),"partial no apply");
 for(unsigned n=0;n<2*count(id.raster);n++){
  ck(s.verify(id,before,103+n,true),"stable identity");
  ck(s.captureStep(),"bounded synthetic capture");
 }
 ck(s.phase()==Phase::Ready&&s.proposal(),"proposal without project write");
 ck(s.previewMask()&&s.maskProposal()->sourcePath.size()==32,"object A path");
 auto verifyMask=[&](const CalibrationSession& q){
  const auto& m=*q.maskProposal();const auto& p=*q.proposal();
  for(size_t k=0;k<m.sourcePath.size();k++){
   auto uv=m.sourcePath[k];auto re=warpPoint(p,uv);auto original=m.projectorPath[k];
   ck(re&&std::hypot(re->x-original.x,re->y-original.y)<.02,"exact bilinear inverse");
   // Existing Deckboy linear grid renderer tessellates at max(24,(cols-1)*8).
   // Approximate actual per-triangle texcoord/position interpolation.
   unsigned n=std::max(24u,(p.cols-1)*8);double gx=uv.x*n,gy=uv.y*n;
   unsigned ix=std::min(unsigned(gx),n-1),iy=std::min(unsigned(gy),n-1);
   double u=gx-ix,v=gy-iy;
   auto a=*warpPoint(p,{double(ix)/n,double(iy)/n});
   auto b=*warpPoint(p,{double(ix+1)/n,double(iy)/n});
   auto c=*warpPoint(p,{double(ix+1)/n,double(iy+1)/n});
   auto d=*warpPoint(p,{double(ix)/n,double(iy+1)/n});
   Point tess=u>=v?Point{a.x*(1-u)+b.x*(u-v)+c.x*v,a.y*(1-u)+b.y*(u-v)+c.y*v}
      :Point{a.x*(1-v)+c.x*u+d.x*(v-u),a.y*(1-v)+c.y*u+d.y*(v-u)};
   ck(std::hypot(tess.x-original.x,tess.y-original.y)<.05,"native linear tessellation host bound");
  }
 };
 verifyMask(s);ck(s.toggleMask()&&s.includesMask(),"operator includes A");
 ck(s.previewMask()&&s.maskRegion()==1&&!s.includesMask(),"switch region clears approval");
 verifyMask(s);ck(s.toggleMask()&&s.includesMask(),"include B");
 ck(s.previewDepth(200)&&s.disparity()==-12,"preview relative depth B");
 auto d0=s.depthPixels();ck(std::count(d0.begin(),d0.end(),uint8_t(255))>0,"relative band B observed");
 s.tickDepth(1100);ck(s.disparity()==-6&&s.depthPixels()!=d0,"relative band A distinct");
 auto d1=s.depthPixels();ck(std::count(d1.begin(),d1.end(),uint8_t(255))>0,"relative band A observed");
 s.tickDepth(2000);ck(s.disparity()==0&&s.depthPixels()!=d1,"background disparity distinct");
 s.previewGrid();ck(!s.depthView()&&!s.maskView(),"grid view explicit");

 auto current=before;
 auto result=s.prepareApply(id,current,200,true);ck(result&&current==before,"prepare must not mutate");
 ck(result->enabled&&result->mode=="linear"&&!result->smooth&&result->offsets.size()==50,"native warp-only fields");
 for(auto k:{0,4,20,24})ck(result->offsets[2*k]==0&&result->offsets[2*k+1]==0,"corner residual zero");
 auto newId=id;++newId.editSerial;
 s.markApplied(newId,*result);ck(s.phase()==Phase::Applied,"commit status");
 ck(!s.prepareUndo(id,*result,true),"old project edit serial rejects rollback");
 ck(!s.prepareUndo(newId,*result,false),"live or incompatible rejects rollback");
 auto changed=*result;changed.corners[2]+=1;ck(!s.prepareUndo(newId,changed,true),"changed geometry rejects rollback");
 auto undo=s.prepareUndo(newId,*result,true);ck(undo&&*undo==before,"exact geometry rollback");
 CalibrationSession x;ck(x.arm(id,before,2,100)&&x.start(),"arm another");auto switched=id;switched.outputId="different";
 ck(!x.verify(switched,before,101,true)&&x.phase()==Phase::Rejected,"identity change cancels");
 ck(!x.captureStep()&&!x.proposal(),"stale no capture");
 ck(x.arm(id,before,3,101)&&!x.verify(id,before,102,false),"eligible loss cancels");
 ck(x.arm(id,before,4,103)&&!x.verify(id,before,120104,true),"expired rejects");
 ck(x.arm(id,before,5,104),"rearm");x.cancel();ck(!x.start()&&!x.proposal(),"cancel safe");
 auto uhd=id;uhd.raster={3840,2160};
 ck(x.arm(uhd,before,6,110)&&x.start(),"UHD simulated offline arm");
 for(unsigned n=0;n<2*count(uhd.raster);n++)ck(x.captureStep(),"UHD simulated capture");
 ck(x.phase()==Phase::Ready,"UHD proposal");
 ck(x.previewMask(),"UHD object A");verifyMask(x);ck(x.previewMask(),"UHD object B");verifyMask(x);
 std::cout<<"PASS "<<checks<<" projection simulator session/approval/rollback checks\n";
}
