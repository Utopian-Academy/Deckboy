#include "engine/loop_region_decode.hpp"
#include "core/loop_seam_commit.hpp"
#include <cstdlib>
#include <iostream>
#include <thread>
#include <chrono>
#include <atomic>
using namespace deckboy;
using namespace deckboy::engine::region;
void expect(bool ok, const char* why) {
  if (!ok) { std::cerr << why << '\n'; std::exit(1); }
}
constexpr int valuesPerTick=1920*2;
void readExact(libav::AudioPipeline& decoder, std::int16_t* out, int values) {
  for (int i=0;i<values;) {
    int n=decoder.read(out+i,values-i); expect(n>0,"short PCM"); i+=n;
  }
}
void check(const std::string& path) {
  libav::VideoOpenParams vp; vp.path=path; vp.format=FramePixelFormat::RGBA32; vp.randomAccess=true;
  libav::AudioOpenParams ap; ap.path=path; ap.sampleRate=48000;
  libav::VideoPipeline original;
  libav::AudioPipeline originalAudio;
  expect(original.open(vp) && originalAudio.open(ap),"baseline open");
  std::vector<std::vector<std::uint8_t>> frames;
  DecodedFrame frame;
  for(int i=0;i<100;++i) { expect(original.nextFrame(frame),"baseline picture"); frames.push_back(frame.pixels); }
  std::vector<std::int16_t> pcm(100*valuesPerTick);
  readExact(originalAudio,pcm.data(),static_cast<int>(pcm.size()));
  // Actual Desk opens a new decoder at cue-in + seek position. Its loop
  // restart origin must be the separate trimmed in-point, not that seek.
  {
    auto seekVp=vp;auto seekAp=ap;
    seekVp.startSeconds=seekAp.startSeconds=.8;
    seekVp.rewindSeconds=seekAp.rewindSeconds=.4;
    libav::VideoPipeline video;libav::AudioPipeline audio;
    expect(video.open(seekVp)&&audio.open(seekAp),"mid-cue open with explicit rewind origin");
    expect(video.nextFrame(frame)&&frame.pixels==frames[20],"open starts at actual seek point");
    std::vector<std::int16_t> samples(valuesPerTick);
    readExact(audio,samples.data(),valuesPerTick);
    expect(std::equal(samples.begin(),samples.end(),pcm.begin()+20*valuesPerTick),"PCM opens at seek point");
    expect(video.rewind()&&video.nextFrame(frame)&&frame.pixels==frames[10],"video loop restarts at cue in-point");
    expect(audio.rewind(),"audio loop seeks to cue in-point");
    readExact(audio,samples.data(),valuesPerTick);
    expect(std::equal(samples.begin(),samples.end(),pcm.begin()+10*valuesPerTick),"PCM loop restarts at cue in-point");
  }
  vp.startSeconds=ap.startSeconds=.4;
  for(bool finite:{true,false}) {
    libav::VideoPipeline video; libav::AudioPipeline audio;
    expect(video.open(vp) && audio.open(ap),"region open");
    auto p=*Plan::make({10,90},Region{{30,50},finite?3:0});
    Coordinator coordinator(p, 5); VideoReader reader(video,25,10);
    PcmReader sound(audio,{30,50},10,1920,2,1000000);
    expect(sound.valid(),"PCM cache");
    PcmReader tooLarge(audio,{30,50},10,1920,2,1);
    expect(!tooLarge.valid(),"bounded cache");
    std::vector<std::int16_t> actual;
    auto expected=*Plan::make({10,90},Region{{30,50},finite?3:2});
    Tick tick=0;
    for(;;++tick) {
      if(!finite && tick==45) expect(coordinator.exit(tick)==ExitResult::Armed,"DEVAMP exit");
      auto vr=coordinator.reserve(Stream::Video,1), ar=coordinator.reserve(Stream::Audio,1);
      expect(vr.state==ar.state,"stream end mismatch");
      if(vr.state==ReserveState::End)break;
      expect(vr.state==ReserveState::Ready&&vr.span&&ar.span,"paired reservation ready");
      const auto& vs=*vr.span; const auto& as=*ar.span;
      const auto source=expected.spanAt(tick)->sourceFirst;
      expect(vs.sourceFirst==source && as.sourceFirst==source,"timeline mismatch");
      expect(reader.read(vs,frame),"video read");
      expect(frame.index==static_cast<std::uint64_t>(tick) && frame.pixels==frames[static_cast<std::size_t>(source)],"video seam exact");
      expect(std::abs(frame.presentationSeconds-static_cast<double>(tick)/25.)<1e-9,"monotonic elapsed PTS");
      expect(sound.read(as,actual),"audio read");
      expect(std::equal(actual.begin(),actual.end(),pcm.begin()+source*valuesPerTick),"PCM seam exact");
    }
    expect(tick==(finite?120:100),"duration");
    expect(video.rewind() && video.nextFrame(frame) && frame.pixels==frames[10],"video rewind unchanged");
    expect(audio.seekTo(1.2),"audio mid-cue seek");
    expect(!audio.seekTo(1e300) && !video.seekTo(1e300),"absurd seek rejected");
    expect(audio.rewind(),"audio rewind");
    actual.resize(valuesPerTick); readExact(audio,actual.data(),valuesPerTick);
    expect(std::equal(actual.begin(),actual.end(),pcm.begin()+10*valuesPerTick),"audio rewind unchanged");
    video.requestStop(); audio.requestStop();
    expect(!video.seekTo(.4) && !audio.seekTo(.4),"interrupt respects seeks");
  }
  Coordinator late(*Plan::make({10,90},Region{{30,50},0}), 40);
  late.reserve(Stream::Video,20); late.reserve(Stream::Audio,20);
  late.reserve(Stream::Video,20); late.reserve(Stream::Video,5);
  expect(late.exit(39)==ExitResult::Deferred && late.duration()==100,"late shared exit");
  Coordinator bounded(*Plan::make({10,90},Region{{30,50},0}), 3);
  const auto first=bounded.reserve(Stream::Video,20);
  expect(first.state==ReserveState::Ready && first.span->count==3,"lead clips a large reservation");
  expect(bounded.reserve(Stream::Video,1).state==ReserveState::Wait,"backpressure is wait, not EOF");
  expect(bounded.reserve(Stream::Audio,2).span->count==2,"slower stream catches up");
  expect(bounded.reserve(Stream::Video,2).span->count==2,"lead recovers without restart");
  bounded.cancel();
  expect(bounded.reserve(Stream::Audio,1).state==ReserveState::Cancelled&&bounded.exit(0)==ExitResult::Invalid,"cancellation is terminal");
  Coordinator single(*Plan::make({0,20},std::nullopt),1,true,false);
  expect(single.reserve(Stream::Audio,1).state==ReserveState::Inactive,"silent cue has no audio waiter");
  expect(single.reserve(Stream::Video,20).span->count==20&&single.reserve(Stream::Video,1).state==ReserveState::End,"single stream reaches exact end");
  Coordinator broken(*Plan::make({0,20},std::nullopt),2);
  broken.reserve(Stream::Video,2);broken.fail();
  expect(broken.reserve(Stream::Audio,1).state==ReserveState::Failed,"decoder failure stops both timelines");
  // Actual decoder workers at different rates: one queue gets ahead on
  // purpose, then must wait. Every decoded frame/sample remains exact.
  libav::VideoPipeline video; libav::AudioPipeline audio;
  expect(video.open(vp)&&audio.open(ap),"concurrent decoder open");
  auto concurrentPlan=*Plan::make({10,90},Region{{30,50},3});
  Coordinator concurrent(concurrentPlan,5); VideoReader picture(video,25,10);
  PcmReader sound(audio,{30,50},10,1920,2,1000000);
  expect(sound.valid(),"concurrent PCM cache");
  std::atomic<int> waits{0};
  std::thread videoWorker([&]{
    DecodedFrame item;Tick tick=0;
    while(true){auto result=concurrent.reserve(Stream::Video,1);
      if(result.state==ReserveState::Wait){++waits;std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;}
      if(result.state==ReserveState::End)break;
      expect(result.state==ReserveState::Ready,"concurrent video reservation");
      expect(picture.read(*result.span,item),"concurrent picture read");
      const auto source=concurrentPlan.spanAt(tick)->sourceFirst;
      expect(item.index==static_cast<std::uint64_t>(tick)&&item.pixels==frames[static_cast<std::size_t>(source)],"concurrent exact video");++tick;
    }expect(tick==120,"concurrent picture duration");
  });
  // Force a bounded video lead before audio starts, without relying on IO speed.
  while(waits.load()==0)std::this_thread::sleep_for(std::chrono::milliseconds(1));
  std::thread audioWorker([&]{
    std::vector<std::int16_t> item;Tick tick=0;
    while(true){auto result=concurrent.reserve(Stream::Audio,3);
      if(result.state==ReserveState::Wait){++waits;std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;}
      if(result.state==ReserveState::End)break;
      expect(result.state==ReserveState::Ready,"concurrent audio reservation");
      expect(sound.read(*result.span,item),"concurrent audio read");
      const auto source=concurrentPlan.spanAt(tick)->sourceFirst;
      expect(std::equal(item.begin(),item.end(),pcm.begin()+source*valuesPerTick),"concurrent exact PCM");tick+=result.span->count;
    }expect(tick==120,"concurrent PCM duration");
  });
  videoWorker.join();audioWorker.join();
  expect(waits.load()>0&&concurrent.committed()==std::array<Tick,2>{120,120},"bounded asynchronous reservations complete");
  // The whole-cue worker change preserves the existing exact PCM/picture
  // rewind at the agreed boundary. Video commits a next pass before the
  // late request; sound must then replay that same pass and neither may loop
  // again. Exercise the actual two libav pipelines, not just gate arithmetic.
  {
    using deckboy::core::loop_seam::CommitFence;
    using SeamStream=deckboy::core::loop_seam::Stream;
    CommitFence seam;
    libav::VideoPipeline v;libav::AudioPipeline a;
    expect(v.open(vp)&&a.open(ap),"whole-cue seam open");
    auto readPicture=[&](int source){expect(v.nextFrame(frame)&&frame.pixels==frames[source],"whole-cue exact picture");};
    auto readSound=[&](int source){std::vector<std::int16_t> actual(valuesPerTick);readExact(a,actual.data(),valuesPerTick);expect(std::equal(actual.begin(),actual.end(),pcm.begin()+source*valuesPerTick),"whole-cue exact PCM");};
    for(int source=10;source<30;++source){readPicture(source);readSound(source);}
    expect(seam.claim(SeamStream::Video,1)&&v.rewind(),"video commits next pass");
    readPicture(10);
    expect(seam.armExit(0)==1,"late whole-cue devamp deferred");
    expect(seam.claim(SeamStream::Audio,1)&&a.rewind(),"audio follows committed picture pass");
    readSound(10);
    for(int source=11;source<30;++source){readPicture(source);readSound(source);}
    expect(!seam.claim(SeamStream::Video,2)&&!seam.claim(SeamStream::Audio,2),"both stop at exact agreed seam");
  }
  std::cout << path << ": exact picture+PCM, bounded async queues and DEVAMP checks passed\n";
}
int main(int argc,char** argv) {
  expect(argc>1,"provide FFV1/PCM fixture");
  for(int i=1;i<argc;++i) check(argv[i]);
}
