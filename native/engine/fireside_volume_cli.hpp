// SPDX-License-Identifier: MIT
// Fixture-only owner/preflight bridge; not a live UI or runtime cache loader.
#pragma once
#include "fireside_volume.hpp"
#include <fstream>
#include <memory>
#include <atomic>
#include <mutex>
#include <cstdio>
#include <thread>
namespace deckboy::experimental::fireside {
// Prepared once by the application before App::init; no solver or file IO on a
// render/decode thread. Atomic publication permits any existing frame worker to
// read the complete immutable cache. Lifetime is the process, after all workers.
inline std::unique_ptr<const Cache> liveVolumeOwner;
inline std::atomic<const Cache*> liveVolume{nullptr};
inline std::once_flag liveVolumeOnce;
inline bool prepareLiveVolume() noexcept {
 try {
  std::call_once(liveVolumeOnce, [] {
   auto next=std::make_unique<Cache>();
   if(next->build(992)) {
    liveVolumeOwner=std::move(next);
    liveVolume.store(liveVolumeOwner.get(),std::memory_order_release);
   }
  });
 } catch (...) { return false; }
 return liveVolume.load(std::memory_order_acquire)!=nullptr;
}
// Makes it off to one side at the start of the app.
class BackgroundVolume {
 std::thread worker_;
public:
 BackgroundVolume() {
  try {
   worker_=std::thread([]{
    if(!prepareLiveVolume())std::fputs("Volumetric Fireside could not be prepared; the original hearth is used\n",stderr);
   });
  } catch(...) {}   // no thread: whoever needs it first makes it
 }
 ~BackgroundVolume(){if(worker_.joinable())worker_.join();}
 BackgroundVolume(const BackgroundVolume&)=delete;
 BackgroundVolume& operator=(const BackgroundVolume&)=delete;
};
inline const Cache* preparedLiveVolume() noexcept {
 return liveVolume.load(std::memory_order_acquire);
}
inline thread_local const Cache* cliVolume=nullptr;
// The referenced immutable cache must outlive this stack-only scope.
class ScopedVolume {
 const Cache* previous_;
public:
 explicit ScopedVolume(const Cache* cache):previous_(cliVolume){cliVolume=cache&&cache->valid()?cache:nullptr;}
 ~ScopedVolume(){cliVolume=previous_;}
 ScopedVolume(const ScopedVolume&)=delete;
 ScopedVolume& operator=(const ScopedVolume&)=delete;
};
template<class Path>
std::unique_ptr<Cache> loadPrepared(const Path& path,std::uint32_t expectedSeed){
 std::ifstream in(path,std::ios::binary|std::ios::ate);
 if(!in||in.tellg()!=static_cast<std::streamoff>(headerBytes+cacheBytes))return {};
 in.seekg(0);
 std::vector<std::uint8_t> bytes(headerBytes+cacheBytes);
 if(!in.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())))return {};
 auto result=std::make_unique<Cache>();
 if(!decode(*result,bytes,expectedSeed))return {};
 return result;
}
} // namespace deckboy::experimental::fireside
