// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/dmx_pixels.hpp"
#include <atomic>
#include <charconv>
#include <chrono>
#include <string>
#include <string_view>
#include <system_error>

namespace deckboy::dmx {
inline std::uint64_t pixelNowMs() {
  return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
}
inline std::optional<int> strictInt(std::string_view text) {
  if (text.empty()) return std::nullopt;
  int value = 0;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || end != text.data() + text.size()) return std::nullopt;
  return value;
}
// Source pin must be a literal IPv4 unicast address, not DNS or a subnet.
inline std::optional<std::uint32_t> pixelSourceAddress(std::string_view text) {
  std::uint32_t result = 0;
  for (int i=0; i<4; ++i) {
    const auto dot=text.find('.');
    if ((i==3)!=(dot==std::string_view::npos)) return std::nullopt;
    const auto field=text.substr(0,dot);
    if (field.empty() || field.size()>3) return std::nullopt;
    for (char c:field) if(c<'0'||c>'9') return std::nullopt;
    const auto octet=strictInt(field);
    if(!octet||*octet<0||*octet>255||(i==0&&(*octet==0||*octet>=224))) return std::nullopt;
    result=(result<<8)|static_cast<std::uint32_t>(*octet);
    if(dot!=std::string_view::npos) text.remove_prefix(dot+1);
  }
  return result;
}
inline std::string pixelAddressText(std::uint32_t address) {
  return std::to_string(address>>24)+"."+std::to_string((address>>16)&255u)+"."+
    std::to_string((address>>8)&255u)+"."+std::to_string(address&255u);
}
inline std::string_view pixelOrderText(PixelOrder order) {
  if(order==PixelOrder::GRB) return "GRB";
  if(order==PixelOrder::RGBW) return "RGBW";
  return "RGB";
}
// Command operands: sender, width, height, universe, channel, order, rows, sync.
inline std::optional<PixelMap> parsePixelRoute(std::span<const std::string_view> args) {
  if(args.size()!=8) return std::nullopt;
  const auto ip=pixelSourceAddress(args[0]);
  const auto w=strictInt(args[1]),h=strictInt(args[2]);
  const auto universe=strictInt(args[3]),channel=strictInt(args[4]);
  if(!ip||!w||!h||!universe||!channel) return std::nullopt;
  PixelMap map; map.source=*ip;map.width=*w;map.height=*h;
  map.firstUniverse=*universe;map.firstChannel=*channel;
  if(args[5]=="RGB") map.order=PixelOrder::RGB;
  else if(args[5]=="GRB") map.order=PixelOrder::GRB;
  else if(args[5]=="RGBW") map.order=PixelOrder::RGBW;
  else return std::nullopt;
  if(args[6]=="LINEAR") map.serpentine=false;
  else if(args[6]=="SERPENTINE") map.serpentine=true;
  else return std::nullopt;
  if(args[7]=="SYNC") map.synchronized=true;
  else if(args[7]=="UNSYNC") map.synchronized=false;
  else return std::nullopt;
  return makeMapping(map)?std::optional<PixelMap>{map}:std::nullopt;
}
// One commissioned live input per Desk process, immutable complete rasters.
// Copy only the native 1-64 pixel raster: no output-size allocation or socket
// operation in the render consumer. Session-local commissioning is explicit.
class PixelSourceMailbox {
 public:
  void publish(std::shared_ptr<const PixelFrame> f){frame_.store(std::move(f),std::memory_order_release);}
  std::shared_ptr<const PixelFrame> latest() const {return frame_.load(std::memory_order_acquire);}
  void raster(int& width,int& height,std::vector<std::uint8_t>& rgba) const {
    const auto f=latest();
    if(f&&f->width>=1&&f->width<=kMaxSide&&f->height>=1&&f->height<=kMaxSide&&
       f->rgba.size()==static_cast<std::size_t>(f->width)*f->height*4u) {
      width=f->width;height=f->height;rgba=f->rgba;
    } else {width=height=2;rgba={0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,255};}
  }
 private:
  std::atomic<std::shared_ptr<const PixelFrame>> frame_;
};
inline PixelSourceMailbox& programPixelSource(){static PixelSourceMailbox mailbox;return mailbox;}
inline std::string pixelSourceStatus(const std::optional<PixelMap>& config,bool running,
                                    const std::shared_ptr<const PixelFrame>& frame,std::uint64_t now) {
  if(!config) return "pixel_mode=off";
  const auto& c=*config;
  std::string text="pixel_mode=on receiver="+std::string(running?"running":"unavailable")+
    " triggers=off source="+pixelAddressText(c.source)+" raster="+std::to_string(c.width)+"x"+
    std::to_string(c.height)+" universe="+std::to_string(c.firstUniverse)+" channel="+
    std::to_string(c.firstChannel)+" order="+std::string(pixelOrderText(c.order))+
    " rows="+(c.serpentine?"serpentine":"linear")+" sync="+(c.synchronized?"on":"off");
  if(!running||!frame)return text+" signal=waiting frames=0";
  const auto age=now>=frame->publishedAtMs?now-frame->publishedAtMs:std::uint64_t{0};
  return text+" signal="+(age>1000?"stale_hold":"fresh")+" frames="+
    std::to_string(frame->generation)+" age_ms="+std::to_string(age);
}
} // namespace deckboy::dmx
