#include "engine/fireside_volume_cli.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>
using namespace deckboy::experimental::fireside;
static unsigned checks=0;
static void require(bool v,const char* what){++checks;if(!v){std::cerr<<"FAIL "<<what<<"\n";std::exit(1);}}
static double diff(std::span<const std::uint8_t> a,std::span<const std::uint8_t> b){double s=0;for(std::size_t i=0;i<a.size();++i)s+=std::abs(int(a[i])-int(b[i]));return s/double(a.size());}
int main(int argc,char** argv){
 if(argc!=2)return 2;
 const auto start=std::chrono::steady_clock::now();Cache a,b,c;
 require(a.build(992),"cache builds");const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
 require(a.valid()&&a.bytes().size()==cacheBytes,"bounded cache");
 require(b.build(992)&&std::equal(a.bytes().begin(),a.bytes().end(),b.bytes().begin()),"deterministic same seed bytes");
 require(c.build(1234)&&checksum(a.bytes())!=checksum(c.bytes()),"different seed");
 auto f=a.field(0),g=a.field(6),h=a.field(6000006),i=a.field(-1),j=a.field(std::numeric_limits<double>::quiet_NaN());
 require(f.a==g.a&&f.a==h.a&&f.a==i.a&&f.a==j.a,"loop and invalid clock policy");
 const auto before=a.field(4.123);const auto v0=ray(before,.4f,.3f,1.f);
 (void)a.field(1.2);(void)a.field(5.9);const auto after=a.field(4.123);const auto v1=ray(after,.4f,.3f,1.f);
 require(before.a==after.a&&before.b==after.b&&before.blend==after.blend&&v0.r==v1.r&&v0.a==v1.a,"reverse and forward seek independence");
 const auto bad=ray(f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN());
 require(std::isfinite(bad.r)&&std::isfinite(bad.a),"non-finite render arguments safe");
 const auto left=ray(a.field(5.9999),.5f,.2f,1.f),right=ray(a.field(.0001),.5f,.2f,1.f);
 require(std::fabs(left.r-right.r)<.01f&&std::fabs(left.a-right.a)<.01f,"fractional wrap continuous");
 std::vector<std::uint8_t> bin=encode(a);Cache round;
 require(bin.size()==headerBytes+cacheBytes&&decode(round,bin,992),"cache roundtrip");
 require(checksum(round.bytes())==checksum(a.bytes()),"exact roundtrip payload");
 require(!decode(round,bin,1234),"wrong seed rejected");
 auto damaged=bin;damaged.back()^=1;require(!decode(round,damaged,992),"corruption rejected");
 damaged=bin;damaged.pop_back();require(!decode(round,damaged,992),"truncation rejected");
 damaged=bin;damaged.push_back(0);require(!decode(round,damaged,992),"trailing data rejected");
 damaged=bin;damaged[4]^=1;require(!decode(round,damaged,992),"revision mismatch rejected");
 require(checksum(round.bytes())==checksum(a.bytes()),"bad cache preserves last good cache");
 damaged=bin;damaged[12]^=1;require(!decode(round,damaged,992),"grid mismatch rejected");
 double average=0;for(unsigned k=0;k+1<frames;++k){auto p=a.bytes().subspan(std::size_t(k)*frameBytes,frameBytes),q=a.bytes().subspan(std::size_t(k+1)*frameBytes,frameBytes);average+=diff(p,q);}
 average/=frames-1;const double edge=diff(a.bytes().last(frameBytes),a.bytes().first(frameBytes));
 require(average>.02&&edge<=average*2.5+.1,"seam and moving volume");
 unsigned bright=0;for(unsigned k=0;k<12;++k){for(int y=0;y<40;++y)for(int x=0;x<24;++x){auto p=ray(a.field(k*.5),float(x)/23,float(y)/39,1);require(std::isfinite(p.r)&&std::isfinite(p.g)&&std::isfinite(p.b)&&std::isfinite(p.a)&&p.a>=0&&p.a<=1&&p.r>=0&&p.r<=1,"finite/bounded rays");bright+=p.r>.3f;}}
 require(bright>40,"visible fire");
 RayGrid projected; const auto gridStart=std::chrono::steady_clock::now();
 for(unsigned epoch=0;epoch<12;++epoch){
  const auto pair=a.field(epoch*.5); projected.render(pair,1.f);
  require(RayGrid::count==1536,"fixed ray bound");
  const auto probe=projected.at(1.f,1.f), exact=ray(pair,1.f,1.f,1.f);
  require(probe.r==exact.r&&probe.a==exact.a,"grid edge exact");
  for(unsigned yy=0;yy<19;++yy)for(unsigned xx=0;xx<31;++xx){
   const auto value=projected.at(float(xx)/30.f,float(yy)/18.f);
   require(std::isfinite(value.r)&&value.r>=0&&value.r<=1&&std::isfinite(value.a)&&value.a>=0&&value.a<=1,"bounded reconstructed ray");
  }
 }
 std::cout<<"12 projected grids wall seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-gridStart).count()<<"\n";

 GpuResidency gpu;auto upload=gpu.plan(a,0,1);require(upload.valid&&upload.upload[0]&&upload.upload[1],"initial two textures");gpu.commit(upload,true);
 upload=gpu.plan(a,.01,1);require(!upload.upload[0]&&!upload.upload[1]&&upload.blend>0,"same pair no upload");
 upload=gpu.plan(a,1.01/rate,1);require(!upload.upload[1]&&upload.upload[0]&&upload.bindA==1&&upload.bindB==0,"adjacent pair swaps binding updates one");gpu.commit(upload,true);
 upload=gpu.plan(a,1.03/rate,1);require(!upload.upload[0]&&!upload.upload[1],"shared preview and program no duplicate upload");
 upload=gpu.plan(a,4,1);require(upload.upload[0]&&upload.upload[1],"far seek uploads both");gpu.commit(upload,false);
 upload=gpu.plan(a,4,1);require(upload.upload[0]&&upload.upload[1],"failed native upload invalidates pair");gpu.commit(upload,true);
 upload=gpu.plan(a,4,2);require(upload.upload[0]&&upload.upload[1],"renderer generation invalidates pair");gpu.commit(upload,true);
 upload=gpu.plan(c,4,2);require(upload.upload[0]&&upload.upload[1],"changed field invalidates pair");
 Cache empty;require(!gpu.plan(empty,0,2).valid,"empty preflight cannot upload");
 auto older=gpu.plan(a,2,2),newer=gpu.plan(a,3,2);gpu.commit(newer,true);gpu.commit(older,true);
 upload=gpu.plan(a,3,2);require(upload.upload[0]&&upload.upload[1],"stale upload completion cannot masquerade as current pair");
 std::string root=argv[1];
 {std::ofstream cache(root+"/volume-992.dbfv",std::ios::binary);cache.write(reinterpret_cast<const char*>(bin.data()),static_cast<std::streamsize>(bin.size()));require(bool(cache),"cache write");}
 auto loaded=loadPrepared(root+"/volume-992.dbfv",992);require(loaded&&checksum(loaded->bytes())==checksum(a.bytes()),"actual file preflight exact");
 require(!loadPrepared(root+"/volume-992.dbfv",1234)&&!loadPrepared(root+"/absent.dbfv",992),"wrong seed and absent file refuse");
 require(preparedLiveVolume()==nullptr,"no live cache until startup preflight");
 require(prepareLiveVolume(),"startup preflight succeeds");
 const Cache* published=preparedLiveVolume();
 require(published&&published->valid()&&checksum(published->bytes())==checksum(a.bytes()),"published same-toolchain field exactly");
 std::array<const Cache*,4> readers{};
 std::array<std::thread,4> workers;
 for(unsigned ri=0;ri<workers.size();++ri) workers[ri]=std::thread([&,ri]{readers[ri]=preparedLiveVolume();});
 for(auto& worker:workers) worker.join();
 for(auto* seen:readers) require(seen==published,"all render threads see immutable publication");
 require(prepareLiveVolume()&&preparedLiveVolume()==published,"preflight cannot rebuild or replace the published cache");
 require(cliVolume==nullptr,"default no volume");{ScopedVolume outer(loaded.get());require(cliVolume==loaded.get(),"explicit scoped enable");{ScopedVolume inner(nullptr);require(cliVolume==nullptr,"nested disarm");}require(cliVolume==loaded.get(),"restore enclosing scope");}require(cliVolume==nullptr,"scope cleanup");
 for(unsigned n=0;n<12;++n){
  std::ofstream out(root+"/fire-"+std::to_string(n)+".ppm",std::ios::binary);
  constexpr int w=100,hgt=144;out<<"P6\n"<<w<<" "<<hgt<<"\n255\n";
  for(int y=0;y<hgt;++y)for(int x=0;x<w;++x){auto p=ray(a.field(n*.5),float(x)/float(w-1),1.f-float(y)/float(hgt-1),1);std::array<std::uint8_t,3> rgb{byte(p.r),byte(p.g),byte(p.b)};out.write(reinterpret_cast<const char*>(rgb.data()),3);}
 }
 std::cout<<"PASS "<<checks<<" assertions; grid "<<nx<<"x"<<ny<<"x"<<nz<<" frames "<<frames<<" cache bytes "<<cacheBytes<<" CPU preflight "<<elapsed<<" sec; adj mean "<<average<<" seam "<<edge<<" bright samples "<<bright<<" checksum "<<std::hex<<checksum(a.bytes())<<"\n";
}
