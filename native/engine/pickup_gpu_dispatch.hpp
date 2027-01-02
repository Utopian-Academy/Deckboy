// SPDX-License-Identifier: GPL-3.0-or-later
// Typed adapter for the PickupTube GPU plan. It does not choose the graphics
// backend. Concrete D3D11/SDL backends must provide half-float allocation,
// command encoding and deferred texture retirement (fence-safe) as documented.
#pragma once
#include "pickup_gpu_runtime.hpp"
#include <array>
namespace deckboy::pickup_gpu {
enum class TextureFormat { Rgba8, Rgba16Float };
// Backend contract: Handle is nullable/equality-comparable; allocate(extent,
// format) returns null on failure; retire(handle,bytes) returns true only if physically freed now; false transfers
// ownership and bytes to the backend's fence queue, which must call ledger.collect(bytes)
// after completion. encode(stage,src,aux,dst,extent,uniforms) records one
// dispatch with two sampled textures, one write texture, one uniform buffer.
// Caller passes the already-existing CUR and ALT RGBA8 backend textures.
// finish() must be called exactly once after successful submission; an aborted
// command buffer is false. No state is published from recording alone.
template<class Handle> struct Slot {
 History history;std::array<Handle,3> owned{};std::size_t reserved=0;bool pending=false;Plan plan{};
};
template<class Handle,class Backend> void releaseResources(Slot<Handle>& slot,BudgetLedger& budget,Backend& backend){
 const std::size_t each=slot.reserved/3u;std::size_t deferred=0;
 for(auto& tex:slot.owned)if(tex!=Handle{}){if(!backend.retire(tex,each))deferred+=each;tex=Handle{};}
 (void)budget.retire(slot.reserved,deferred);slot.reserved=0;
}
template<class Handle,class Backend> void retire(Slot<Handle>& slot,BudgetLedger& budget,Backend& backend){
 releaseResources(slot,budget,backend);slot.pending=false;slot.history.reset();slot.plan={};
}
template<class Handle,class Backend> bool encode(Slot<Handle>& slot,BudgetLedger& budget,Backend& backend,const Request& r,Capabilities caps,Handle src,Handle alternate){
 if(slot.pending||src==Handle{}||alternate==Handle{}||src==alternate)return false;
 const Plan p=slot.history.plan(r,caps,budget.availableIncluding(slot.reserved));
 if(!p.valid){if(p.releasePrevious)retire(slot,budget,backend);return false;}
 if(p.recreate){
  // Do not drop the pending plan ticket on resize. Retire old resources and
  // reserve new bytes before allocating; no over-budget simultaneous sets.
  releaseResources(slot,budget,backend);
  if(!budget.replace(0,p.bytes)){slot.history.reset();return false;}
  slot.reserved=p.bytes;const Extent g{p.uniforms.gridW,p.uniforms.gridH};
  for(auto& tex:slot.owned){tex=backend.allocate(g,TextureFormat::Rgba16Float);if(tex==Handle{}){retire(slot,budget,backend);return false;}}
 }
 const auto get=[&](Resource v)->Handle{switch(v){case Resource::Source:return src;case Resource::Alternate:return alternate;case Resource::Charge0:return slot.owned[0];case Resource::Charge1:return slot.owned[1];case Resource::Correction:return slot.owned[2];}return {};};
 for(unsigned i=0;i<p.count;++i){const Pass& job=p.passes[i];auto a=get(job.input),b=get(job.aux),c=get(job.dst);if(a==Handle{}||b==Handle{}||c==Handle{}||a==c||b==c||!backend.encode(job.stage,a,b,c,job.extent,p.uniforms)){retire(slot,budget,backend);return false;}}
 slot.plan=p;slot.pending=true;return true;
}
template<class Handle,class Backend> bool finish(Slot<Handle>& slot,BudgetLedger& budget,Backend& backend,bool submitted){
 if(!slot.pending)return false;
 slot.pending=false;const Plan p=slot.plan;slot.plan={};if(!slot.history.commit(p,submitted)){retire(slot,budget,backend);return false;}return true;
}
} // namespace deckboy::pickup_gpu
