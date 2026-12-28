// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026
// Explicit opt-in standalone prototype. Never instantiates the Desk or touches
// existing output routes, cues, configuration, audio, MIDI or network.
#include "core/sdl_compat.hpp"
#include <SDL3/SDL_main.h>
#include "room.hpp"
#include "session_gate.hpp"
#include "ui_text.hpp"
#include "core/paths.hpp"
#include "render/font_fallbacks.hpp"
#include "render/text_shaper.hpp"
#include <map>
#include <tuple>
#include <sstream>
#include <SDL3_ttf/SDL_ttf.h>
#include <filesystem>
#include <cstdlib>
#include <iostream>
#include <string>

namespace p=deckboy::pixellandia;
namespace loc=deckboy::core::i18n;
namespace shape=deckboy::render::shaping;
using p::UiKey;
using p::pxText;
namespace {
constexpr int canvasW=960, canvasH=540;
constexpr float unit=60.f;
constexpr SDL_Color ink{194,220,236,255}, teal{35,227,211,255}, gold{255,165,83,255};
constexpr SDL_Color green{158,239,125,255}, magenta{247,100,177,255};
// Every label goes through the same UTF-8, glyph coverage, shaping and bidi
// implementation used by Deckboy. Font and text textures live only here.
TTF_Font* uiFont=nullptr;
struct UiFont {
 bool open(const dbfs::path& data) {
   if(!TTF_Init()){detail=SDL_GetError();return false;}
   initialized=true;
   const auto latin=data/"fonts"/"LiberationSans-Regular.ttf";
   std::string primary=latin.string(), found;
   for(const auto& name:loc::activeFontCandidates()) {
     for(const auto& path:{data/"fonts"/name,deckboy::core::Paths::systemFontDir()/name}) {
       std::error_code ec;
       if(dbfs::is_regular_file(path,ec)&&!ec){found=path.string();break;}
     }
     if(!found.empty()) break;
   }
   loc::noteFontResolved(!found.empty());
   if(!found.empty()&&!loc::activeIsCypher()) primary=found;
   uiFont=TTF_OpenFont(primary.c_str(),20.f);
   if(!uiFont&&primary!=latin.string()) {
     primary=latin.string();uiFont=TTF_OpenFont(primary.c_str(),20.f);
   }
   if(!uiFont){detail=SDL_GetError();return false;}
   shape::setFallbackChain(deckboy::render::scriptFallbacks(loc::activeCode(),data));
   shape::registerFace(uiFont,primary,20.f);
   const bool canShape=TTF_SetFontDirection(uiFont,TTF_DIRECTION_RTL);
   TTF_SetFontDirection(uiFont,TTF_DIRECTION_LTR);
   loc::noteShapingAvailable(canShape);
   loc::noteRtlSupported(loc::activeIsRtl()&&canShape);
   // Complex scripts require real shaping, not merely glyph coverage.
   const bool complex=loc::activeIsRtl()||loc::activeCode()=="hi"||loc::activeCode()=="lo";
   if(complex&&!canShape){detail=SDL_GetError();return false;}
   for(size_t i=0;i<p::uiEnglish.size();++i) {
     std::vector<char32_t> missing;
     if(!shape::covers(uiFont,pxText(static_cast<UiKey>(i)),&missing)){
       std::ostringstream diagnostic;diagnostic<<i;
       for(auto cp:missing)diagnostic<<" U+"<<std::uppercase<<std::hex<<static_cast<uint32_t>(cp);
       detail=diagnostic.str();return false;
     }
   }
   return shape::covers(uiFont,"Pixellandia");
 }
 ~UiFont(){
   if(uiFont){shape::forgetFace(uiFont);TTF_CloseFont(uiFont);uiFont=nullptr;}
   if(initialized) TTF_Quit();
 }
 bool initialized=false;
 std::string detail;
};
struct Surface {
 SDL_Window* win=nullptr; SDL_Renderer* draw=nullptr;
 struct Label{SDL_Texture* texture=nullptr;float w=0,h=0;};
 std::map<std::tuple<std::string,Uint8,Uint8,Uint8,Uint8>,Label> labels;
 bool textFailed=false;
 void text(const std::string& raw,float x,float y,SDL_Color color,float width=928,bool centre=false) {
   // Bidi isolates keep the literal CLI option and filename together in RTL
   // operator prose. The actual command/path and TSV key remain unchanged.
   std::string value=raw;
   if(loc::activeIsRtl()){
     constexpr std::string_view token="--room FILE.pixroom";
     const auto at=value.find(token);
     if(at!=std::string::npos) value.replace(at,token.size(),
       std::string("\xE2\x81\xA6")+std::string(token)+"\xE2\x81\xA9");
   }
   const auto key=std::make_tuple(value,color.r,color.g,color.b,color.a);
   auto it=labels.find(key);
   if(it==labels.end()){
     auto* pixels=shape::renderText(uiFont,value.c_str(),value.size(),color);
     if(!pixels){textFailed=true;return;}
     Label l{SDL_CreateTextureFromSurface(draw,pixels),float(pixels->w),float(pixels->h)};
     SDL_DestroySurface(pixels);
     if(!l.texture||l.w<=0||l.h<=0){if(l.texture) SDL_DestroyTexture(l.texture);textFailed=true;return;}
     it=labels.emplace(key,l).first;
   }
   const auto& l=it->second;
   // Preserve complete labels, including long translations. Fit within the
   // established one-line 14 px row; no character clipping or wrapping.
   const float k=std::min({1.f,width/l.w,24.f/l.h});
   SDL_FRect dst{centre?x-l.w*k/2:x,y,l.w*k,l.h*k};
   if(!SDL_RenderTexture(draw,l.texture,nullptr,&dst)) textFailed=true;
 }
 bool open(const std::string& title,bool testing) {
   win=SDL_CreateWindow(title.c_str(),canvasW,canvasH,SDL_WINDOW_RESIZABLE|SDL_WINDOW_HIGH_PIXEL_DENSITY|(testing?SDL_WINDOW_HIDDEN:0));
   if(!win){return false;}
   draw=testing?SDL_CreateRenderer(win,"software"):deckboyCreateRenderer(win);
   if(!draw){close();return false;}
   if(!SDL_SetRenderLogicalPresentation(draw,canvasW,canvasH,SDL_LOGICAL_PRESENTATION_LETTERBOX)){close();return false;}
   return true;
 }
 void close(){for(auto& [key,label]:labels){SDL_DestroyTexture(label.texture);}labels.clear();textFailed=false;if(draw){SDL_DestroyRenderer(draw);draw=nullptr;}if(win){SDL_DestroyWindow(win);win=nullptr;}}
 ~Surface(){close();}
 Surface()=default;Surface(const Surface&)=delete;Surface& operator=(const Surface&)=delete;
 SDL_WindowID id() const {return win?SDL_GetWindowID(win):0;}
};
void color(SDL_Renderer* r,SDL_Color c){SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);}
struct Painter {
 SDL_Renderer* r;
 const p::Projection& projection;
 SDL_FPoint point(p::Vec v) const{
   const auto uv=projection.forward(v);
   return uv?SDL_FPoint{float(uv->x*canvasW),float(uv->y*canvasH)}:SDL_FPoint{-10000,-10000};
 }
 void line(p::Vec a,p::Vec b,SDL_Color c) const{
   color(r,c);const auto x=point(a),y=point(b);SDL_RenderLine(r,x.x,x.y,y.x,y.y);
 }
 void polygon(const p::Polygon& q,SDL_Color stroke,bool fill,SDL_Color fillColor={17,36,48,255}) const{
   if(q.size()<2||q.size()>p::maxVertices){return;}
   if(fill&&q.size()>=3){
     std::array<SDL_Vertex,p::maxVertices> v{};
     std::array<int,(p::maxVertices-2)*3> idx{};
     const SDL_FColor col{fillColor.r/255.f,fillColor.g/255.f,fillColor.b/255.f,fillColor.a/255.f};
     for(size_t i=0;i<q.size();++i){v[i].position=point(q[i]);v[i].color=col;}
     for(size_t i=1;i+1<q.size();++i){auto k=(i-1)*3;idx[k]=0;idx[k+1]=int(i);idx[k+2]=int(i+1);}
     SDL_RenderGeometry(r,nullptr,v.data(),int(q.size()),idx.data(),int((q.size()-2)*3));
   }
   for(size_t i=0;i<q.size();++i){line(q[i],q[(i+1)%q.size()],stroke);}
 }
 void rect(p::Vec a,double w,double h,SDL_Color c,bool fill=true) const{
   polygon({a,{a.x+w,a.y},{a.x+w,a.y+h},{a.x,a.y+h}},c,fill,c);
 }
 void diamond(p::Vec q,double radius,SDL_Color c) const{
   const std::array<p::Vec,4> pts{{{q.x,q.y-radius},{q.x+radius,q.y},{q.x,q.y+radius},{q.x-radius,q.y}}};
   for(size_t i=0;i<4;++i){line(pts[i],pts[(i+1)%4],c);}
 }
};
enum class RoomFile {Missing,Regular,Invalid};
RoomFile roomFile(const std::string& path){
 std::error_code ec;
 const auto status=std::filesystem::symlink_status(std::filesystem::path(std::u8string(path.begin(),path.end())),ec);
 if(ec==std::errc::no_such_file_or_directory){return RoomFile::Missing;}
 if(ec||std::filesystem::is_symlink(status)){return RoomFile::Invalid;}
 if(!std::filesystem::status_known(status)||status.type()==std::filesystem::file_type::not_found){return RoomFile::Missing;}
 return status.type()==std::filesystem::file_type::regular?RoomFile::Regular:RoomFile::Invalid;
}
std::optional<std::string> readRoomFile(const std::string& path){
 if(roomFile(path)!=RoomFile::Regular){return std::nullopt;}
 auto* io=SDL_IOFromFile(path.c_str(),"rb");if(!io){return std::nullopt;}
 const Sint64 size=SDL_GetIOSize(io);
 if(size<=0||size>Sint64(p::maxRoomBytes)){SDL_CloseIO(io);return std::nullopt;}
 std::string bytes(static_cast<size_t>(size),'\0');
 const bool read=SDL_ReadIO(io,bytes.data(),bytes.size())==bytes.size();
 const bool close=SDL_CloseIO(io);
 return read&&close?std::optional<std::string>{std::move(bytes)}:std::nullopt;
}
bool isRoomPath(const std::string& path){
 return path.size()>8&&path.ends_with(".pixroom");
}
bool writeRoomFile(const std::string& path,const p::Room& room){
 if(!isRoomPath(path)){return false;}
 const auto bytes=p::encodeRoom(room);if(!bytes){return false;}
 const auto kind=roomFile(path);if(kind==RoomFile::Invalid){return false;}
 // Only overwrite an existing file if it decodes as our exact room format.
 if(kind==RoomFile::Regular){
   const auto old=readRoomFile(path);if(!old||!p::decodeRoom(*old)){return false;}
 }
 const std::string temp=path+".tmp."+std::to_string(SDL_GetTicksNS());
 if(roomFile(temp)!=RoomFile::Missing){return false;}
 if(!SDL_SaveFile(temp.c_str(),bytes->data(),bytes->size())){SDL_RemovePath(temp.c_str());return false;}
 // Same directory replacement of closed, complete payload. Explicit F5 only.
 if(!SDL_RenamePath(temp.c_str(),path.c_str())){SDL_RemovePath(temp.c_str());return false;}
 return true;
}
struct Pad {SDL_Gamepad* handle=nullptr;SDL_JoystickID id=0;bool priorJump=false;};
struct App {
 p::Arena arena;
 p::Projection projection;
 std::string roomPath;
 Surface preview, output;
 SDL_DisplayID fullscreenDisplay=0;
 std::array<Pad,2> pads{};
 std::array<bool,SDL_SCANCODE_COUNT> keys{};
 std::array<bool,2> jumpEdge{};
 bool editing=false, calibrating=false, paused=false, running=true, testing=false;
 int pinDrag=-1,savedFrames=0;
 p::Polygon draft;
 int selectedPolygon=-1, selectedVertex=-1;
 p::Vec dragPosition{};
 bool dragging=false;
 int invalidFrames=0;
 ~App(){for(auto& slot:pads){if(slot.handle){SDL_CloseGamepad(slot.handle);}}}
 bool open(bool test){
   testing=test;if(!preview.open("Pixellandia: "+pxText(UiKey::Subtitle)+" - "+pxText(UiKey::Preview),test)){return false;}
   if(!testing){int n=0;SDL_JoystickID* ids=SDL_GetGamepads(&n);for(int i=0;i<n;++i){addPad(ids[i]);}SDL_free(ids);}
   return true;
 }
 void addPad(SDL_JoystickID id){
   for(const auto& slot:pads){if(slot.id==id&&slot.handle){return;}}
   for(auto& slot:pads){if(!slot.handle){slot.handle=SDL_OpenGamepad(id);if(slot.handle){slot.id=id;slot.priorJump=false;}return;}}
 }
 void removePad(SDL_JoystickID id){
   for(auto& slot:pads){if(slot.id==id&&slot.handle){SDL_CloseGamepad(slot.handle);slot={};return;}}
 }
 void closeOutput(){output.close();fullscreenDisplay=0;}
 void toggleOutput(){
   if(output.win){closeOutput();return;}
   if(!output.open("Pixellandia - "+pxText(UiKey::Projection),testing)){
     std::cerr<<pxText(UiKey::SeparatePreview)<<": "<<SDL_GetError()<<'\n';
   }
 }
 void invalidate(){invalidFrames=120;}
 void clearKeys(){keys.fill(false);jumpEdge.fill(false);}
 void toggleEdit(){calibrating=false;pinDrag=-1;editing=!editing;paused=false;draft.clear();dragging=false;selectedPolygon=-1;selectedVertex=-1;clearKeys();if(!editing){arena.reset();}}
 bool addMappedPolygon(const p::Polygon& polygon){
   p::Arena candidate=arena;
   if(!candidate.addPolygon(polygon)||!p::canonicalRoom(p::Room::from(candidate,projection))){return false;}
   arena.walls=std::move(candidate.walls);return true;
 }
 bool replaceMappedPolygon(size_t i,p::Polygon polygon){
   p::Arena candidate=arena;
   if(!candidate.replacePolygon(i,std::move(polygon))||!p::canonicalRoom(p::Room::from(candidate,projection))){return false;}
   arena.walls=std::move(candidate.walls);return true;
 }
 void nearest(p::Vec v){
   selectedPolygon=-1;selectedVertex=-1;double best=.27*.27;
   for(size_t i=0;i<arena.walls.size();++i){for(size_t j=0;j<arena.walls[i].size();++j){
      double d=p::distance2(v,arena.walls[i][j]);if(d<best){best=d;selectedPolygon=int(i);selectedVertex=int(j);}
   }}
 }
 bool loadRoom(const std::string& path,bool allowMissing=false){
   if(!isRoomPath(path)){return false;}
   if(allowMissing&&roomFile(path)==RoomFile::Missing){roomPath=path;return true;}
   auto bytes=readRoomFile(path);if(!bytes){return false;}
   auto room=p::decodeRoom(*bytes);if(!room||!p::applyRoom(*room,arena,projection)){return false;}
   roomPath=path;draft.clear();dragging=false;pinDrag=-1;selectedPolygon=selectedVertex=-1;
   return true;
 }
 bool saveRoom(){
   if(!writeRoomFile(roomPath,p::Room::from(arena,projection))){invalidate();return false;}
   savedFrames=120;return true;
 }
 void toggleCalibration(){
   if(editing){arena.reset();}
   calibrating=!calibrating;editing=false;draft.clear();dragging=false;
   selectedPolygon=selectedVertex=-1;pinDrag=-1;clearKeys();
 }
 void dragPin(float x,float y){
   if(pinDrag<0){return;}
   auto q=projection.corners;
   q[size_t(pinDrag)]={std::clamp(double(x/canvasW),0.,1.),std::clamp(double(y/canvasH),0.,1.)};
   auto candidate=p::Projection::make(q);
   if(candidate){projection=*candidate;}else{invalidate();}
 }
 std::optional<p::Vec> editPoint(float x,float y) const{
   // Invert the actual same projective transform used by both canvases.
   const auto v=projection.reverse({double(x/canvasW),double(y/canvasH)});
   if(!v||v->x< -1e-5||v->x>p::width+1e-5||v->y< -1e-5||v->y>p::floorY+1e-5){return std::nullopt;}
   return p::Vec{std::clamp(v->x,0.,p::width),std::clamp(v->y,0.,p::floorY)};
 }
 void event(SDL_Event e){
   if(e.type==SDL_EVENT_QUIT){running=false;return;}
   if(e.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED){
     if(e.window.windowID==preview.id()){running=false;}else if(e.window.windowID==output.id()){closeOutput();}
     return;
   }
   // Never migrate a live game projection to an unexpected display. F9
   // explicitly reopens a windowed preview after topology changes.
   if(e.type==SDL_EVENT_DISPLAY_REMOVED){if(output.win){closeOutput();}return;}
   if(e.type==SDL_EVENT_WINDOW_DISPLAY_CHANGED&&output.win&&
      e.window.windowID==output.id()&&fullscreenDisplay&&
      SDL_GetDisplayForWindow(output.win)!=fullscreenDisplay){closeOutput();return;}
   if(e.type==SDL_EVENT_WINDOW_FOCUS_LOST){clearKeys();dragging=false;pinDrag=-1;return;}
   if(e.type==SDL_EVENT_GAMEPAD_ADDED){addPad(e.gdevice.which);return;}
   if(e.type==SDL_EVENT_GAMEPAD_REMOVED){removePad(e.gdevice.which);return;}
   if(e.type==SDL_EVENT_KEY_DOWN||e.type==SDL_EVENT_KEY_UP){
     if(e.key.windowID!=preview.id()&&e.key.windowID!=output.id()){return;}
     const auto key=e.key.scancode;
     if(key>SDL_SCANCODE_UNKNOWN&&key<SDL_SCANCODE_COUNT){keys[key]=e.type==SDL_EVENT_KEY_DOWN;}
     if(e.type==SDL_EVENT_KEY_UP||e.key.repeat){return;}
     if(key==SDL_SCANCODE_W){jumpEdge[0]=true;}
     if(key==SDL_SCANCODE_UP){jumpEdge[1]=true;}
     if(key==SDL_SCANCODE_F9){toggleOutput();return;}
     if(key==SDL_SCANCODE_F10&&output.win){
       const bool full=(SDL_GetWindowFlags(output.win)&SDL_WINDOW_FULLSCREEN)!=0;
       if(full){if(SDL_SetWindowFullscreen(output.win,false)){fullscreenDisplay=0;}else{invalidate();}return;}
       const auto chosen=SDL_GetDisplayForWindow(output.win);
       const auto deskDisplay=SDL_GetDisplayForWindow(preview.win);
       // Explicit operator action on an independently identified display,
       // never fullscreen over the game operator preview's own display.
       if(!chosen||!deskDisplay||chosen==deskDisplay){
         std::cerr<<pxText(UiKey::MoveProjection)<<'\n';
         invalidate();return;
       }
       if(SDL_SetWindowFullscreen(output.win,true)){fullscreenDisplay=chosen;}else{invalidate();}
       return;
     }
     if(key==SDL_SCANCODE_C){toggleCalibration();return;}
     if(key==SDL_SCANCODE_F5){saveRoom();return;}
     if(key==SDL_SCANCODE_F6){if(roomPath.empty()||!loadRoom(roomPath)){invalidate();}else{savedFrames=120;}return;}
     if(key==SDL_SCANCODE_TAB){toggleEdit();return;}
     if(key==SDL_SCANCODE_P){paused=!paused;return;}
     if(key==SDL_SCANCODE_R&&!editing&&!calibrating){arena.reset();return;}
     if(key==SDL_SCANCODE_ESCAPE){if(calibrating){toggleCalibration();}else if(editing){draft.clear();dragging=false;}else{running=false;}return;}
     if(calibrating){if(key==SDL_SCANCODE_F2){projection=p::Projection{};pinDrag=-1;}return;}
     if(!editing){return;}
     if(key==SDL_SCANCODE_RETURN){
       if(addMappedPolygon(draft)){draft.clear();}else{invalidate();}
     }else if(key==SDL_SCANCODE_BACKSPACE){
       if(!draft.empty()){draft.pop_back();}
       else if(selectedPolygon>=0){dragging=false;arena.removePolygon(size_t(selectedPolygon));selectedPolygon=selectedVertex=-1;}
       else if(!arena.walls.empty()){arena.removePolygon(arena.walls.size()-1);}
     }else if(key==SDL_SCANCODE_DELETE&&selectedPolygon>=0){
       dragging=false;arena.removePolygon(size_t(selectedPolygon));selectedPolygon=selectedVertex=-1;
     }else if(key==SDL_SCANCODE_F2){arena.defaults();draft.clear();dragging=false;selectedPolygon=selectedVertex=-1;}
     return;
   }
   if(calibrating){
     if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.windowID==preview.id()&&e.button.button==SDL_BUTTON_LEFT){
       if(!SDL_ConvertEventToRenderCoordinates(preview.draw,&e)){return;}
       const p::Vec v{double(e.button.x/canvasW),double(e.button.y/canvasH)};
       pinDrag=-1;double best=.045*.045;
       for(size_t i=0;i<4;++i){const double d=p::distance2(v,projection.corners[i]);if(d<best){best=d;pinDrag=int(i);}}
     }else if(e.type==SDL_EVENT_MOUSE_MOTION&&e.motion.windowID==preview.id()&&pinDrag>=0){
       if(SDL_ConvertEventToRenderCoordinates(preview.draw,&e)){dragPin(e.motion.x,e.motion.y);}
     }else if(e.type==SDL_EVENT_MOUSE_BUTTON_UP&&e.button.windowID==preview.id()&&e.button.button==SDL_BUTTON_LEFT){
       if(SDL_ConvertEventToRenderCoordinates(preview.draw,&e)){dragPin(e.button.x,e.button.y);}pinDrag=-1;
     }
     return;
   }
   if(!editing){return;}
   if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.windowID==preview.id()){
      if(!SDL_ConvertEventToRenderCoordinates(preview.draw,&e)){return;}
      const auto v=editPoint(e.button.x,e.button.y);if(!v){return;}
      if(e.button.button==SDL_BUTTON_RIGHT){nearest(*v);dragging=selectedPolygon>=0;dragPosition=*v;}
      else if(e.button.button==SDL_BUTTON_LEFT&&draft.size()<p::maxVertices){draft.push_back(*v);}
   }else if(e.type==SDL_EVENT_MOUSE_MOTION&&e.motion.windowID==preview.id()&&dragging){
      if(SDL_ConvertEventToRenderCoordinates(preview.draw,&e)){if(auto v=editPoint(e.motion.x,e.motion.y)){dragPosition=*v;}}
   }else if(e.type==SDL_EVENT_MOUSE_BUTTON_UP&&e.button.windowID==preview.id()&&dragging&&e.button.button==SDL_BUTTON_RIGHT){
      if(!SDL_ConvertEventToRenderCoordinates(preview.draw,&e)){dragging=false;return;}
      if(auto v=editPoint(e.button.x,e.button.y)){dragPosition=*v;}else{dragging=false;invalidate();return;}
      auto q=arena.walls[size_t(selectedPolygon)];q[size_t(selectedVertex)]=dragPosition;
      if(!replaceMappedPolygon(size_t(selectedPolygon),std::move(q))){invalidate();}
      dragging=false;
   }
 }
 std::array<p::Input,2> inputs(){
   std::array<p::Input,2> in{{{double(keys[SDL_SCANCODE_D])-double(keys[SDL_SCANCODE_A]),jumpEdge[0]},
    {double(keys[SDL_SCANCODE_RIGHT])-double(keys[SDL_SCANCODE_LEFT]),jumpEdge[1]}}};
   jumpEdge.fill(false);
   for(size_t i=0;i<pads.size();++i){auto& s=pads[i];if(!s.handle){continue;}
      const double a=std::clamp(double(SDL_GetGamepadAxis(s.handle,SDL_GAMEPAD_AXIS_LEFTX))/32767.,-1.,1.);
      const double axis=std::abs(a)>.18?std::copysign((std::abs(a)-.18)/.82,a):0.;
      const int dpad=int(SDL_GetGamepadButton(s.handle,SDL_GAMEPAD_BUTTON_DPAD_RIGHT))-int(SDL_GetGamepadButton(s.handle,SDL_GAMEPAD_BUTTON_DPAD_LEFT));
      if(std::abs(axis)>.01||dpad){in[i].axis=dpad?double(dpad):axis;}
      const bool jump=SDL_GetGamepadButton(s.handle,SDL_GAMEPAD_BUTTON_SOUTH);
      in[i].jump=in[i].jump||(jump&&!s.priorJump);s.priorJump=jump;
   }
   return in;
 }
 void update(){
   const auto in=inputs();
   if(!editing&&!calibrating&&!paused){arena.advance(in);}
   if(invalidFrames>0){--invalidFrames;}if(savedFrames>0){--savedFrames;}
 }
 void paint(Surface& s,bool projected,bool present=true){
   auto* r=s.draw;if(!r){return;}
   const Painter draw{r,projection};
   color(r,projected?SDL_Color{0,0,0,255}:SDL_Color{8,14,28,255});SDL_RenderClear(r);
   if(calibrating){
     for(int i=0;i<=16;++i){draw.line({double(i),0},{double(i),p::height},SDL_Color{60,126,147,255});}
     for(int j=0;j<=9;++j){draw.line({0,double(j)},{p::width,double(j)},SDL_Color{60,126,147,255});}
     draw.polygon({{0,0},{p::width,0},{p::width,p::height},{0,p::height}},green,false);
     draw.line({0,0},{p::width,p::height},gold);draw.line({p::width,0},{0,p::height},gold);
     for(size_t i=0;i<4;++i){
       const auto uv=projection.corners[i];const float x=float(uv.x*canvasW),y=float(uv.y*canvasH);
       color(r,i==size_t(pinDrag)?gold:green);SDL_FRect mark{x-6,y-6,12,12};SDL_RenderRect(r,&mark);
     }
     if(!projected){s.text(pxText(UiKey::Calibration),16,18,ink);}
     if(!projected&&invalidFrames){s.text(pxText(UiKey::FoldedPin),16,44,gold);}
     if(present){SDL_RenderPresent(r);}return;
   }
   // Preview-only inset grid for mapping; projector stays dark except actual game geometry.
   if(!projected){for(int i=0;i<=16;++i){draw.line({double(i),0},{double(i),p::floorY},{20,35,50,255});}
     for(int j=0;j<=8;++j){draw.line({0,double(j)},{16,double(j)},{20,35,50,255});}}
   draw.line({0,p::floorY},{16,p::floorY},{118,157,178,255});
   for(size_t i=0;i<arena.walls.size();++i){
     const bool sel=selectedPolygon==int(i);
     draw.polygon(arena.walls[i],sel&&editing?gold:SDL_Color{80,143,160,255},!projected);
     if(editing){for(auto v:arena.walls[i]){draw.rect({v.x-.045,v.y-.045},.09,.09,sel?gold:ink);}}
   }
   if(editing){
     for(size_t i=0;i<draft.size();++i){draw.rect({draft[i].x-.045,draft[i].y-.045},.09,.09,green);if(i){draw.line(draft[i-1],draft[i],green);}}
     if(draft.size()>2){draw.line(draft.back(),draft.front(),green);}
     if(dragging){auto q=arena.walls[size_t(selectedPolygon)];q[size_t(selectedVertex)]=dragPosition;draw.polygon(q,gold,false);}
     for(size_t i=0;i<2;++i){draw.diamond(arena.spawns[i],.3,i?gold:teal);}
   }else{
     if(arena.tick%720>=540){const auto c=arena.pulseActive()?magenta:SDL_Color{117,46,99,255};draw.line({8,0.6},{8,p::floorY},c);if(arena.pulseActive()){draw.line({7.91,.6},{7.91,p::floorY},c);draw.line({8.09,.6},{8.09,p::floorY},c);}}
     for(size_t i=0;i<2;++i){
       const auto g=p::Arena::gates[i];const auto c=arena.gateEnabled(i)?magenta:SDL_Color{48,42,50,255};
       draw.diamond(g,.36,c);draw.diamond(g,.29,c);draw.diamond(g,.19,c);
     }
     if(arena.hasSignal){draw.diamond(arena.signal,.22,green);draw.diamond(arena.signal,.11,ink);}
     for(size_t i=0;i<2;++i){
       const auto& p1=arena.players[i];const auto c=i?gold:teal;
       // Original little signal avatars: sturdy geometric silhouettes, face pixels
       // and antenna highlights. No borrowed character art.
       if(p1.immunity&&p1.immunity%10>=5){continue;}
       draw.rect({p1.pos.x-p::halfW,p1.pos.y-p::halfH},2*p::halfW,2*p::halfH,c);
       draw.rect({p1.pos.x-.19,p1.pos.y-.23},.38,.25,{13,27,41,255});
       draw.rect({p1.pos.x-.12,p1.pos.y-.17},.07,.07,ink);draw.rect({p1.pos.x+.05,p1.pos.y-.17},.07,.07,ink);
       draw.rect({p1.pos.x-.04,p1.pos.y-.40},.08,.06,c);
     }
     for(size_t player=0;player<2;++player){
       for(unsigned i=0;i<3;++i){const double x=player?15.2-double(i)*.32:.8+double(i)*.32;draw.diamond({x,.32},.12,i<arena.players[player].score?(player?gold:teal):SDL_Color{89,113,122,255});}
     }
     const double progress=std::min(1.,double(arena.tick)/(120.*60.));
     draw.rect({6.2,.28},3.6,.08,{65,82,96,255});draw.rect({6.2,.28},3.6*(1.-progress),.08,green);
   }
   if(!projected){
     s.text("Pixellandia / "+pxText(UiKey::Subtitle),16,34,ink);
     s.text(pxText(editing?UiKey::Map:UiKey::Match),16,60,ink);
     s.text(pxText(UiKey::Controls),16,86,ink);
     if(editing) s.text(pxText(UiKey::MapControls),16,112,ink);
     if(invalidFrames) s.text(pxText(UiKey::InvalidGeometry),16,138,gold);
     if(!roomPath.empty()) s.text(pxText(savedFrames?UiKey::RoomSaved:UiKey::RoomControls),16,164,ink);
     else if(!editing) s.text(pxText(UiKey::RoomHint),16,164,ink);
     if(paused) s.text(pxText(UiKey::Paused),canvasW/2.f,190,gold,500,true);
   }
   if(!editing&&arena.winner>=0)
     s.text(pxText(arena.winner==2?UiKey::Draw:arena.winner==0?UiKey::TealWins:UiKey::AmberWins),
            canvasW/2.f,100,arena.winner==0?teal:arena.winner==1?gold:ink,600,true);
   if(present){SDL_RenderPresent(r);}
 }
};
bool require(bool b,const char* why){if(!b){std::cerr<<"FAIL "<<why<<": "<<SDL_GetError()<<'\n';}return b;}
bool saveFrame(App& app,Surface& surface,bool output,const std::string& file){
 app.paint(surface,output,false);if(!require(!surface.textFailed,"localized text texture")) return false;auto* frame=SDL_RenderReadPixels(surface.draw,nullptr);
 if(!require(frame!=nullptr,"native readback")){return false;}
 const bool ok=SDL_SaveBMP(frame,file.c_str());SDL_DestroySurface(frame);SDL_RenderPresent(surface.draw);
 return require(ok,"save BMP");
}
int localeTest(const std::string& proof){
 App app;
 if(!require(app.open(true),"localized SDL preview")) return 1;
 if(!require(std::string(SDL_GetWindowTitle(app.preview.win))==
    "Pixellandia: "+pxText(UiKey::Subtitle)+" - "+pxText(UiKey::Preview),"localized window title")) return 1;
 app.toggleOutput();
 if(!require(app.output.win&&std::string(SDL_GetWindowTitle(app.output.win))==
    "Pixellandia - "+pxText(UiKey::Projection),"localized output title")) return 1;
 // All operator labels (including long/help/error variants) produce real
 // SDL textures through the shared shaper, never an ASCII debug font.
 for(size_t i=0;i<p::uiEnglish.size();++i)
   app.preview.text(pxText(static_cast<UiKey>(i)),16,20,ink);
 if(!require(!app.preview.textFailed&&!app.preview.labels.empty(),"localized key texture coverage")) return 1;
 app.paint(app.preview,false,false);
 auto* pixels=SDL_RenderReadPixels(app.preview.draw,nullptr);
 if(!require(pixels!=nullptr,"localized readback")) return 1;
 unsigned count=0;
 for(int y=34;y<188;++y)for(int x=16;x<896;++x){
   Uint8 r=0,g=0,b=0,a=0;
   if(SDL_ReadSurfacePixel(pixels,x,y,&r,&g,&b,&a)&&r>135&&g>145&&b>145) ++count;
 }
 const bool proofOk=proof.empty()||SDL_SaveBMP(pixels,proof.c_str());
 SDL_DestroySurface(pixels);
 if(!require(proofOk&&count>200,"visible localized preview ink")) return 1;
 app.calibrating=true;app.invalidFrames=1;app.paint(app.preview,false);
 app.calibrating=false;app.editing=true;app.paint(app.preview,false);
 app.editing=false;app.paused=true;app.roomPath="fixture.pixroom";app.savedFrames=1;app.paint(app.preview,false);
 for(int winner=0;winner<3;++winner){app.arena.winner=winner;app.paint(app.output,true);}
 if(!require(!app.preview.textFailed&&!app.output.textFailed,"localized operator modes and winner")) return 1;
 int hbMajor=0,hbMinor=0,hbPatch=0;
 TTF_GetHarfBuzzVersion(&hbMajor,&hbMinor,&hbPatch);
 std::cout<<"SHAPING "<<hbMajor<<"."<<hbMinor<<"."<<hbPatch<<" "<<shape::stats().itemised<<'\n'
          <<"UI_TITLE "<<SDL_GetWindowTitle(app.preview.win)<<'\n'
          <<"PASS Pixellandia locale "<<loc::activeCode()<<", UTF-8 title, all key textures and visible readback\n";
 return 0;
}
int selfTest(const char* prefix){
 App app;if(!require(app.open(true),"SDL offscreen preview")){return 1;}
 // Route events through the real App event handler, never an alternative game loop.
 auto key=[&](SDL_Scancode sc,bool down=true){
   SDL_Event e{};e.type=down?SDL_EVENT_KEY_DOWN:SDL_EVENT_KEY_UP;e.key.windowID=app.preview.id();e.key.scancode=sc;app.event(e);
 };
 key(SDL_SCANCODE_TAB);key(SDL_SCANCODE_TAB,false);
 const size_t original=app.arena.walls.size();
 for(const auto v:std::array<p::Vec,3>{{{7,2},{9,2},{8,3}}}){
   SDL_Event e{};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.windowID=app.preview.id();e.button.button=SDL_BUTTON_LEFT;e.button.x=float(v.x*unit);e.button.y=float(v.y*unit);app.event(e);
 }
 key(SDL_SCANCODE_RETURN);key(SDL_SCANCODE_RETURN,false);
 if(!require(app.editing&&app.arena.walls.size()==original+1,"actual edit event")){return 1;}
 SDL_Event down{};down.type=SDL_EVENT_MOUSE_BUTTON_DOWN;down.button.windowID=app.preview.id();down.button.button=SDL_BUTTON_RIGHT;down.button.x=8*unit;down.button.y=3*unit;app.event(down);
 SDL_Event up=down;up.type=SDL_EVENT_MOUSE_BUTTON_UP;up.button.y=3.2f*unit;app.event(up);
 if(!require(std::abs(app.arena.walls.back()[2].y-3.2)<.01,"actual vertex drag")){return 1;}
 // A key that deletes a selected polygon during a drag must cancel the
 // gesture without a stale index. Re-add the same mapped triangle after.
 app.event(down);
 key(SDL_SCANCODE_DELETE);key(SDL_SCANCODE_DELETE,false);app.event(up);
 if(!require(!app.dragging&&app.arena.walls.size()==original,"delete while dragging")){return 1;}
 if(!require(app.addMappedPolygon({{7,2},{9,2},{8,3.2}}),"restore test diagram")){return 1;}
 key(SDL_SCANCODE_F9);key(SDL_SCANCODE_F9,false);
 if(!require(app.output.win&&app.output.id()!=app.preview.id(),"explicit separate preview")){return 1;}
 if(!saveFrame(app,app.preview,false,std::string(prefix)+"-mapping.bmp")||
    !saveFrame(app,app.output,true,std::string(prefix)+"-output-mapping.bmp")){return 1;}
 key(SDL_SCANCODE_TAB);key(SDL_SCANCODE_TAB,false);
 key(SDL_SCANCODE_D);key(SDL_SCANCODE_W);key(SDL_SCANCODE_LEFT);key(SDL_SCANCODE_UP);
 app.update();
 if(!require(app.arena.players[0].velocity.y<0&&app.arena.players[1].velocity.y<0,"keyboard simultaneous jump")){return 1;}
 for(int i=0;i<80;++i){app.update();}
 key(SDL_SCANCODE_D,false);key(SDL_SCANCODE_W,false);key(SDL_SCANCODE_LEFT,false);key(SDL_SCANCODE_UP,false);
 if(!require(app.arena.players[0].pos.x>app.arena.spawns[0].x&&app.arena.players[1].pos.x<app.arena.spawns[1].x,"two-keyboard movement")){return 1;}
 key(SDL_SCANCODE_R);key(SDL_SCANCODE_R,false);
 // Native SDL virtual pad test exercises actual joystick→gamepad→axis/button
 // path and stable removal without requiring connected physical controllers.
 SDL_VirtualJoystickDesc desc;SDL_INIT_INTERFACE(&desc);
 desc.type=SDL_JOYSTICK_TYPE_GAMEPAD;desc.naxes=SDL_GAMEPAD_AXIS_COUNT;desc.nbuttons=SDL_GAMEPAD_BUTTON_COUNT;
 desc.axis_mask=(1u<<SDL_GAMEPAD_AXIS_COUNT)-1;desc.button_mask=(1u<<SDL_GAMEPAD_BUTTON_COUNT)-1;desc.name="Pixellandia virtual fixture";
 SDL_JoystickID ids[2]{SDL_AttachVirtualJoystick(&desc),SDL_AttachVirtualJoystick(&desc)};
 if(!require(ids[0]&&ids[1],"two virtual gamepads attached")){return 1;}
 for(auto id:ids){app.addPad(id);}
 if(!require(app.pads[0].handle&&app.pads[1].handle,"two native gamepad handles")){return 1;}
 for(size_t i=0;i<2;++i){
   auto* joy=SDL_GetGamepadJoystick(app.pads[i].handle);
   if(!require(SDL_SetJoystickVirtualAxis(joy,SDL_GAMEPAD_AXIS_LEFTX,i?-29000:29000)&&
     SDL_SetJoystickVirtualButton(joy,SDL_GAMEPAD_BUTTON_SOUTH,true),"virtual axis/button")){return 1;}
 }
 SDL_UpdateJoysticks();auto in=app.inputs();
 if(!require(in[0].axis>.6&&in[1].axis<-.6&&in[0].jump&&in[1].jump,"native axes and jump edge")){return 1;}
 app.arena.advance(in);for(int i=0;i<110;++i){app.update();}
 if(!require(app.arena.players[0].pos.x>app.arena.spawns[0].x&&app.arena.players[1].pos.x<app.arena.spawns[1].x,"native two-pad movement")){return 1;}
 if(!saveFrame(app,app.preview,false,std::string(prefix)+"-play.bmp")||
    !saveFrame(app,app.output,true,std::string(prefix)+"-output-play.bmp")){return 1;}
 const auto remaining=app.pads[1].id;
 app.removePad(ids[0]);SDL_DetachVirtualJoystick(ids[0]);
 if(!require(!app.pads[0].handle&&app.pads[1].id==remaining,"disconnect stable other seat")){return 1;}
 app.removePad(ids[1]);SDL_DetachVirtualJoystick(ids[1]);
 // Real calibration/editor event path, not merely a matrix unit test.
 key(SDL_SCANCODE_C);key(SDL_SCANCODE_C,false);
 const p::Corners desired{{{.10,.14},{.91,.04},{.83,.91},{.04,.79}}};
 auto dragCorner=[&](size_t i,p::Vec to){
   const auto from=app.projection.corners[i];
   SDL_Event e{};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.windowID=app.preview.id();
   e.button.button=SDL_BUTTON_LEFT;e.button.x=float(from.x*canvasW);e.button.y=float(from.y*canvasH);app.event(e);
   SDL_Event move{};move.type=SDL_EVENT_MOUSE_MOTION;move.motion.windowID=app.preview.id();
   move.motion.x=float(to.x*canvasW);move.motion.y=float(to.y*canvasH);app.event(move);
   e.type=SDL_EVENT_MOUSE_BUTTON_UP;e.button.x=move.motion.x;e.button.y=move.motion.y;app.event(e);
 };
 for(size_t i=0;i<4;++i){dragCorner(i,desired[i]);}
 for(size_t i=0;i<4;++i){if(!require(p::distance2(app.projection.corners[i],desired[i])<1e-10,"calibrated corner via SDL mouse")){return 1;}}
 const auto locked=app.projection.corners[0];dragCorner(0,app.projection.corners[2]);
 if(!require(p::distance2(locked,app.projection.corners[0])==0.,"folded slider drag rejected")){return 1;}
 app.invalidFrames=0;
 if(!saveFrame(app,app.preview,false,std::string(prefix)+"-calibration.bmp")||
    !saveFrame(app,app.output,true,std::string(prefix)+"-output-calibration.bmp")){return 1;}
 // Directly measure actual output pixels of the mapped grid and black corners.
 app.paint(app.output,true,false);SDL_Surface* frame=SDL_RenderReadPixels(app.output.draw,nullptr);
 if(!require(frame!=nullptr,"calibration raster readback")){return 1;}
 Uint8 r=255,g=255,b=255,a=255;
 if(!require(SDL_ReadSurfacePixel(frame,0,0,&r,&g,&b,&a)&&r==0&&g==0&&b==0,"outside pinned quad remains black")){
   SDL_DestroySurface(frame);return 1;
 }
 const auto uv=app.projection.forward({6.,4.4}).value();
 const int rx=int(std::lround(uv.x*canvasW)),ry=int(std::lround(uv.y*canvasH));
 bool gridPixel=false;
 for(int dy=-2;dy<=2;++dy){for(int dx=-2;dx<=2;++dx){
    if(SDL_ReadSurfacePixel(frame,rx+dx,ry+dy,&r,&g,&b,&a)&&r==60&&g==126&&b==147){gridPixel=true;}
 }}
 SDL_DestroySurface(frame);SDL_RenderPresent(app.output.draw);
 if(!require(gridPixel,"native actual projected grid pixel at homography location")){return 1;}
 key(SDL_SCANCODE_C);key(SDL_SCANCODE_C,false);
 key(SDL_SCANCODE_TAB);key(SDL_SCANCODE_TAB,false);
 const auto beforeWall=app.arena.walls.size();
 const p::Polygon shape{{6.4,1.0},{7.5,1.0},{7.0,1.5}};
 for(auto v:shape){
   const auto q=app.projection.forward(v).value();
   SDL_Event e{};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.windowID=app.preview.id();e.button.button=SDL_BUTTON_LEFT;
   e.button.x=float(q.x*canvasW);e.button.y=float(q.y*canvasH);app.event(e);
 }
 SDL_Event margin{};margin.type=SDL_EVENT_MOUSE_BUTTON_DOWN;margin.button.windowID=app.preview.id();margin.button.button=SDL_BUTTON_LEFT;
 margin.button.x=0;margin.button.y=0;app.event(margin);
 if(!require(app.draft.size()==3,"outside projected quad click ignored")){return 1;}
 key(SDL_SCANCODE_RETURN);key(SDL_SCANCODE_RETURN,false);
 if(!require(app.arena.walls.size()==beforeWall+1,"inverse mapped polygon edited")){return 1;}
 for(size_t i=0;i<3;++i){if(!require(p::distance2(app.arena.walls.back()[i],shape[i])<1e-8,"inverse geometry mapping")){return 1;}}
 const std::string path=std::string(prefix)+"-room.pixroom";
 if(!require(roomFile(path)==RoomFile::Missing,"new explicit test room file")){return 1;}
 app.roomPath=path;key(SDL_SCANCODE_F5);key(SDL_SCANCODE_F5,false);
 const auto saved=readRoomFile(path);
 if(!require(saved&&p::decodeRoom(*saved),"actual F5 file save")){return 1;}
 // Mutate both obstacles and pin, then restore via actual F6 event.
 app.arena.defaults();app.projection=p::Projection{};
 key(SDL_SCANCODE_F6);key(SDL_SCANCODE_F6,false);
 if(!require(app.arena.walls.size()==beforeWall+1&&
    p::encodeRoom(p::Room::from(app.arena,app.projection))==saved,"actual F6 atomic room reload")){return 1;}
 key(SDL_SCANCODE_F5);key(SDL_SCANCODE_F5,false);
 if(!require(readRoomFile(path)==saved,"stable byte-identical repeated atomic save")){return 1;}
 const std::string invalid=std::string(prefix)+"-invalid.pixroom";
 const std::string nonsense="not a Pixellandia room";
 if(!require(roomFile(invalid)==RoomFile::Missing&&SDL_SaveFile(invalid.c_str(),nonsense.data(),nonsense.size()),"write isolated malformed fixture")){return 1;}
 const auto previous=p::encodeRoom(p::Room::from(app.arena,app.projection));
 if(!require(!app.loadRoom(invalid)&&p::encodeRoom(p::Room::from(app.arena,app.projection))==previous,
   "malformed file leaves live private room untouched")){return 1;}
 if(!require(!writeRoomFile(invalid,p::Room::from(app.arena,app.projection))&&readRoomFile(invalid)==nonsense,
   "malformed existing file not overwritten")){return 1;}
 if(!saveFrame(app,app.preview,false,std::string(prefix)+"-saved-mapping.bmp")||
    !saveFrame(app,app.output,true,std::string(prefix)+"-output-saved-mapping.bmp")){return 1;}
 key(SDL_SCANCODE_TAB);key(SDL_SCANCODE_TAB,false);
 if(!saveFrame(app,app.output,true,std::string(prefix)+"-output-calibrated-play.bmp")){return 1;}
 // Single-display offscreen fixture: fullscreen refused, simulated removal
 // closes only the game-owned output; explicit windowed reopen still works.
 key(SDL_SCANCODE_F10);key(SDL_SCANCODE_F10,false);
 if(!require(app.output.win&&!(SDL_GetWindowFlags(app.output.win)&SDL_WINDOW_FULLSCREEN),
             "no fullscreen on operator preview display")){return 1;}
 SDL_Event removed{};removed.type=SDL_EVENT_DISPLAY_REMOVED;app.event(removed);
 if(!require(!app.output.win&&app.preview.win,"display removal closes only game projection")){return 1;}
 key(SDL_SCANCODE_F9);key(SDL_SCANCODE_F9,false);
 if(!require(app.output.win&&app.preview.win,"explicit windowed projection reopen")){return 1;}
 key(SDL_SCANCODE_F9);key(SDL_SCANCODE_F9,false);
 if(!require(!app.output.win&&app.preview.win,"output closes independently")){return 1;}
 std::cout<<"PASS actual SDL3 preview, mapping+vertex event, separate projection, simultaneous keyboard and virtual native gamepads, disconnect; calibrated corner drags and folded rejection, actual projected pixels/inverse wall edit, F5/F6 stable byte save/reload, malformed file unchanged; same-display fullscreen refused, display removal/reopen isolated; nine BMP readbacks\n";
 return 0;
}
}
int main(int argc,char** argv){
 bool test=false,localeFixture=false,confirmed=false,valid=true;
 std::string room, prefix, proof, code="en";
 dbfs::path data=deckboy::core::Paths::dataDir();
 bool langGiven=false,dataGiven=false,roomGiven=false;
 for(int i=1;i<argc&&valid;++i){
   const std::string arg=argv[i];
   if(arg=="--confirm-decks-closed"&&!confirmed&&!test) confirmed=true;
   else if(arg=="--self-test"&&!confirmed&&!test&&i+1<argc){test=true;prefix=argv[++i];}
   else if(arg=="--locale-test"&&!confirmed&&!test){test=true;localeFixture=true;}
   else if(arg=="--proof"&&proof.empty()&&i+1<argc){proof=argv[++i];if(proof.empty()) valid=false;}
   else if(arg=="--room"&&!roomGiven&&i+1<argc){roomGiven=true;room=argv[++i];if(room.empty())valid=false;}
   else if(arg=="--lang"&&!langGiven&&i+1<argc){langGiven=true;code=argv[++i];}
   else if(arg=="--data-dir"&&!dataGiven&&i+1<argc){dataGiven=true;data=dbfs::path(argv[++i]);if(data.empty())valid=false;}
   else valid=false;
 }
 const bool safeCode=!code.empty()&&code.size()<=32&&
   code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-")==std::string::npos;
 std::string languageError;
 if(!safeCode||!loc::setLanguage(code,data,languageError)){
   std::cerr<<pxText(UiKey::LanguageFailed)<<": "<<code<<'\n';return 2;
 }
 if(!valid||(!test&&!confirmed)||(!localeFixture&&!proof.empty())||(test&&((!localeFixture&&prefix.empty())||!room.empty()))){
   std::cerr<<pxText(UiKey::InvalidCLI)<<'\n'<<pxText(UiKey::ConfirmClose)<<'\n'
            <<"  Pixellandia --confirm-decks-closed [--room FILE.pixroom] [--lang CODE] [--data-dir PATH]\n"
            <<pxText(UiKey::TestOnly)<<" Pixellandia --self-test BMP-prefix [--lang CODE] [--data-dir PATH]\n"
            <<"  Pixellandia --locale-test [--lang CODE] [--data-dir PATH] [--proof FILE.bmp]\n";
   return 2;
 }
 // This process owns the game and controller lifecycle. Never start it
 // alongside a qualifying Desk (shared gates, even multi-instance mode).
 // Legacy/default Desk builds do not participate: close them explicitly.
 p::SessionGate gate;
 if(gate.acquire(p::SessionMode::game)!=p::GateResult::acquired){
   std::cerr<<pxText(UiKey::GateBlocked)<<": "<<p::localizedGateReason(gate.reason())<<'\n';
   return 2;
 }
 // The hidden self-test has no foreground window. SDL otherwise suppresses
 // virtual controller state; do not enable background input in normal play.
 SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,test?"1":"0",SDL_HINT_OVERRIDE);
 SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS,"0");
 SDL_SetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE,"1");
 if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD)){std::cerr<<pxText(UiKey::InitFailed)<<": "<<SDL_GetError()<<'\n';return 1;}
 int result=0;
 {
 UiFont font;
 if(!font.open(data)){std::cerr<<pxText(UiKey::FontFailed)<<": "<<code<<" ("<<font.detail<<")\n";result=2;}
 else if(localeFixture){result=localeTest(proof);}
 else if(test){result=selfTest(prefix.c_str());}
 else{
   App app;if(!room.empty()&&!app.loadRoom(room,true)){std::cerr<<pxText(UiKey::InvalidRoom)<<'\n';result=2;}
   else if(!app.open(false)){std::cerr<<pxText(UiKey::InitFailed)<<": "<<SDL_GetError()<<'\n';result=1;}
   else{
     Uint64 last=SDL_GetTicksNS();double accumulator=0.;
     while(app.running){
       SDL_Event e;while(SDL_PollEvent(&e)){app.event(e);}
       const Uint64 now=SDL_GetTicksNS();
       accumulator+=std::min(.05,double(now-last)*1e-9);last=now;
       while(accumulator>=p::step){app.update();accumulator-=p::step;}
       app.paint(app.preview,false);app.paint(app.output,true);
       if(app.preview.textFailed||app.output.textFailed){std::cerr<<pxText(UiKey::FontFailed)<<'\n';result=2;break;}
       SDL_Delay(8);
     }
   }
 }
 } // destroy game font before SDL shutdown
 SDL_Quit();return result;
}
