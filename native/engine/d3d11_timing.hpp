// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Native query backend, deliberately separate from SDL's renderer batching.
// A caller inserts a scope AFTER its existing SDL_FlushRenderer, and ends it
// after submitted compute/copy commands. This is coverage of those GPU passes,
// not total frame time, CPU submit time or presentation latency.
#if defined(_WIN32)
#include <d3d11.h>
#include "engine/gpu_timing.hpp"

namespace deckboy::gpu::timing {

template<std::size_t Depth> class D3D11Queries {
 public:
  D3D11Queries() = default;
  ~D3D11Queries() { reset(); }
  D3D11Queries(const D3D11Queries&) = delete;
  D3D11Queries& operator=(const D3D11Queries&) = delete;
  void attach(ID3D11Device* device, ID3D11DeviceContext* context) {
    reset();
    device_ = device;
    context_ = context;
  }
  bool begin(std::size_t index) {
    if (index >= Depth || !device_ || !context_) return false;
    auto& q = queries_[index];
    if (!q.disjoint) {
      D3D11_QUERY_DESC disjoint {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
      D3D11_QUERY_DESC stamp {D3D11_QUERY_TIMESTAMP, 0};
      if (FAILED(device_->CreateQuery(&disjoint, &q.disjoint)) ||
          FAILED(device_->CreateQuery(&stamp, &q.first)) ||
          FAILED(device_->CreateQuery(&stamp, &q.last))) {
        release(q);
        return false;
      }
    }
    context_->Begin(q.disjoint);
    context_->End(q.first);
    return true;
  }
  void end(std::size_t index) {
    const auto& q = queries_[index];
    context_->End(q.last);
    context_->End(q.disjoint);
  }
  QueryResult poll(std::size_t index) {
    if (index >= Depth || !context_) return {QueryState::Invalid};
    const auto& q = queries_[index];
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d {};
    UINT64 first = 0, last = 0;
    const HRESULT a = context_->GetData(q.disjoint, &d, sizeof(d), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (FAILED(a)) return {QueryState::Invalid};
    if (a != S_OK) return {};
    const HRESULT b = context_->GetData(q.first, &first, sizeof(first), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    const HRESULT c = context_->GetData(q.last, &last, sizeof(last), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (FAILED(b) || FAILED(c)) return {QueryState::Invalid};
    if (b != S_OK || c != S_OK) return {};
    return {QueryState::Ready, first, last, d.Frequency, d.Disjoint != FALSE};
  }
  void reset() {
    for (auto& q : queries_) release(q);
    context_ = nullptr;
    device_ = nullptr;
  }
 private:
  struct Queries { ID3D11Query* disjoint = nullptr; ID3D11Query* first = nullptr; ID3D11Query* last = nullptr; };
  static void release(Queries& q) {
    if (q.disjoint) q.disjoint->Release();
    if (q.first) q.first->Release();
    if (q.last) q.last->Release();
    q = {};
  }
  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;   // both borrowed, owner resets before destroying
  std::array<Queries, Depth> queries_ {};
};
using D3D11Ring = Ring<D3D11Queries<8>, 8>;

}  // namespace deckboy::gpu::timing
#endif
