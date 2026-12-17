// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ── THE PICTURE ON THE DISPLAY'S OWN VIDEO LAYER (Linux, KMS) ────────────────
//
// On a Raspberry Pi 3 the hardware decoder keeps up with a 1080p film, but
// drawing each frame with the GPU does not: importing the decoder's buffer and
// drawing it full screen costs the Pi 3's GPU about three refreshes of a
// 60 Hz screen, so Mini showed 20 frames a second of a 24 fps film, with the
// decoder idle half the time (measured 12-17 on TV Pi: decoded 24.0/s at
// 1.2 ms each, loop 20/s at 1.4 ms of its own work). Kodi, on the same Pi,
// draws nothing: it hands the decoder's buffer to a hardware layer of the
// display, which scales it and shows it as it scans the screen out.
//
// This does the same, as Kodi does it, with two layers:
//
//   top     Mini's own drawing (subtitles, the panel, the cards), drawn by
//           SDL's renderer into a buffer of ours, transparent where nothing is
//   bottom  the decoder's frame, from its own buffer, placed and scaled by the
//           display, on the PRIMARY layer -- the one SDL's own frames are
//           flipped onto. SDL does not present while these are up.
//
// Not three: the video on an overlay between SDL's layer and the drawing was
// the first design, and a Pi 3's display refuses three full-screen 1080p layers
// (ENOSPC, its load limit; measured 12-17). And the primary layer must be the
// bottom one: its stacking position is fixed at 0 on this hardware.
//
// GIVING IT BACK: SDL flips its own buffers onto the primary layer, and the
// kernel refuses a flip that changes the pixel format, and keeps the layer's
// place and size. So hide() puts back the buffer SDL last showed, full screen,
// before SDL presents again.
//
// One atomic commit sets both, and paces the caller: it returns once the new
// picture is on screen. A frame is held until the next one has replaced it
// there, because the decoder reuses a buffer it gets back.
//
// No libdrm: the kernel's own interface (ioctls declared in Linux's uapi
// headers, which every build machine has) on SDL's DRM file. The top layer's
// buffers come from SDL's own GBM device (libgbm, loaded at run time: SDL has
// it loaded already on a KMS display), allocated for both drawing and the
// display, as SDL's own frames are. A plain DRM "dumb" buffer was the first
// try: the Pi's GPU cannot draw into a linear buffer, so it drew into a copy
// of its own and the display showed nothing (GL read the box back white; the
// buffer's memory stayed all zero, 12-17).

#if defined(__linux__) && __has_include(<drm/drm_mode.h>)

#define DECKBOY_HAS_KMS_LAYERS 1

#include <SDL3/SDL.h>
#include <SDL3/SDL_egl.h>
#include <SDL3/SDL_opengles2.h>

extern "C" {
#include <libavutil/hwcontext_drm.h>
}

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace deckboy::engine {

class KmsLayers {
 public:
  // How the display should read a YUV frame (the plane's COLOR_ENCODING and
  // COLOR_RANGE): 601, 709 or 2020, limited or full.
  struct Colour {
    int matrix = 709;
    bool fullRange = false;
  };

  ~KmsLayers() { close(); }

  // On SDL's KMSDRM window, before anything is shown. False, with the reason,
  // when this display cannot: then the caller draws as before.
  bool open(SDL_Window* window, SDL_Renderer* renderer, std::string& why) {
    close();
    auto no = [&](const std::string& reason) { why = reason; close(); return false; };
    if (!window || !renderer) return no("no window");
    const char* driver = SDL_GetCurrentVideoDriver();
    if (!driver || SDL_strcmp(driver, "kmsdrm") != 0) return no("not on a KMS display");
    const char* name = SDL_GetRendererName(renderer);
    if (!name || SDL_strcmp(name, "opengles2") != 0) return no("renderer is not opengles2");
    fd_ = static_cast<int>(SDL_GetNumberProperty(SDL_GetWindowProperties(window),
                                                 SDL_PROP_WINDOW_KMSDRM_DRM_FD_NUMBER, -1));
    if (fd_ < 0) return no("SDL gave no DRM file");
    renderer_ = renderer;
    drm_set_client_cap cap {};
    cap.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES;
    cap.value = 1;
    if (!io(DRM_IOCTL_SET_CLIENT_CAP, &cap)) return no("no universal planes");
    cap.capability = DRM_CLIENT_CAP_ATOMIC;
    if (!io(DRM_IOCTL_SET_CLIENT_CAP, &cap)) return no("no atomic modesetting");
    if (!findCrtc()) return no("no lit display");
    if (!findPlanes()) return no("no primary layer that takes video, or no free layer above it");
    if (!loadGl()) return no("GL lacks EGL image import");
    gbmDevice_ = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_KMSDRM_GBM_DEVICE_POINTER, nullptr);
    if (!gbmDevice_ || !loadGbm()) return no("no GBM device for the drawing layer");
    for (Ui& ui : ui_) {
      if (!makeUi(ui)) return no("could not make the drawing layer");
    }
    open_ = true;
    if (!drawingReachesDisplay()) return no("drawing does not reach the layer's buffer on this GPU");
    why = "ok";
    return true;
  }

  bool isOpen() const { return open_; }
  int width() const { return modeW_; }
  int height() const { return modeH_; }

  // DRAWING ON THE TOP LAYER: between beginUi() and endUi() the renderer draws
  // into the back buffer, cleared transparent; the next present() shows it.
  // Colours come out premultiplied (SDL's BLEND over transparent), which is
  // how the display composites this layer.
  bool beginUi() {
    if (!open_) return false;
    Ui& back = ui_[uiShown_ == 0 ? 1 : 0];
    SDL_SetRenderTarget(renderer_, back.texture);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
    SDL_RenderClear(renderer_);
    return true;
  }
  void endUi() {
    if (!open_) return;
    SDL_SetRenderTarget(renderer_, nullptr);
    SDL_FlushRenderer(renderer_);
    glFinish_();   // the display must not show a buffer the GPU is still writing
    uiDrawn_ = uiShown_ == 0 ? 1 : 0;
  }

  // One atomic commit: `frame` (when given) on the video layer at `dst` (screen
  // pixels) from `src` (frame pixels), `ref` holding it until it is replaced
  // on screen; the top layer as last drawn when `showUi`, else off. Returns
  // once it is on screen; false if the display refused (said once).
  bool present(const AVDRMFrameDescriptor* frame, std::shared_ptr<void> ref, int frameW, int frameH,
               SDL_Rect src, SDL_Rect dst, Colour colour, bool showUi) {
    if (!open_) return false;
    std::uint32_t fb = videoFb_;
    if (frame) {
      fb = addFrameFb(frame, frameW, frameH);
      if (!fb) return fail("the display would not take the decoder's buffer");
    }
    // A picture partly off screen is clipped to it, the source with it.
    clip(src, dst);
    const int ui = showUi ? (uiDrawn_ >= 0 ? uiDrawn_ : uiShown_) : -1;
    Atomic req;
    if (fb && dst.w > 0 && dst.h > 0) {
      setPlane(req, video_, fb, src, dst);
      if (video_.encoding && video_.encodingValue(colour.matrix) >= 0) {
        req.add(video_.id, video_.encoding, static_cast<std::uint64_t>(video_.encodingValue(colour.matrix)));
      }
      if (video_.range && video_.rangeValue(colour.fullRange) >= 0) {
        req.add(video_.id, video_.range, static_cast<std::uint64_t>(video_.rangeValue(colour.fullRange)));
      }
    } else {
      // Nothing to show: black (the screen's background) where the picture was.
      offPlane(req, video_);
    }
    if (ui >= 0) {
      setPlane(req, uiPlane_, ui_[ui].fb, SDL_Rect {0, 0, modeW_, modeH_}, SDL_Rect {0, 0, modeW_, modeH_});
      req.add(uiPlane_.id, uiPlane_.zpos, 1);
      if (uiPlane_.blend && uiPlane_.premultiplied >= 0) {
        req.add(uiPlane_.id, uiPlane_.blend, static_cast<std::uint64_t>(uiPlane_.premultiplied));
      }
    } else {
      offPlane(req, uiPlane_);
    }
    if (!commit(req)) {
      if (frame && fb != videoFb_) rmFb(fb);
      return fail("the display refused the layers (" + std::string(std::strerror(errno)) + ")");
    }
    // On screen now: what it replaced can go back to the decoder.
    if (frame && fb != videoFb_) {
      if (videoFb_) rmFb(videoFb_);
      videoFb_ = fb;
      videoRef_ = std::move(ref);
    }
    if (ui >= 0) uiShown_ = ui;
    uiDrawn_ = -1;
    shown_ = true;
    return true;
  }

  // SDL's own picture back on the primary layer, the top layer off, the held
  // frame released.
  void hide() {
    if (!open_ || !shown_) return;
    Atomic req;
    if (sdlFb_) {
      setPlane(req, video_, sdlFb_, SDL_Rect {0, 0, sdlW_, sdlH_}, SDL_Rect {0, 0, modeW_, modeH_});
    }
    offPlane(req, uiPlane_);
    commit(req);
    if (videoFb_) rmFb(videoFb_);
    videoFb_ = 0;
    videoRef_.reset();
    uiShown_ = -1;
    shown_ = false;
  }

  bool shown() const { return shown_; }
  const std::string& failure() const { return failure_; }

  // The top layer as drawn (read back through GL: the display's copy is in the
  // GPU's tiled layout). open() has already checked it reaches the display.
  bool dumpUi(const char* path) {
    const int which = uiShown_ >= 0 ? uiShown_ : uiDrawn_;
    if (which < 0) return false;
    SDL_SetRenderTarget(renderer_, ui_[which].texture);
    SDL_Surface* s = SDL_RenderReadPixels(renderer_, nullptr);
    SDL_SetRenderTarget(renderer_, nullptr);
    const bool ok = s && SDL_SaveBMP(s, path);
    if (s) SDL_DestroySurface(s);
    return ok;
  }

  // While SDL's renderer and window still exist.
  void close() {
    hide();
    for (Ui& ui : ui_) freeUi(ui);
    open_ = false;
    shown_ = false;
    uiShown_ = -1;
    uiDrawn_ = -1;
    fd_ = -1;
  }

 private:
  // The "type" property's values are the kernel's own, not in its uapi
  // headers: Overlay 0, Primary 1, Cursor 2.
  static constexpr std::uint64_t kOverlayPlane = 0;
  static constexpr std::uint64_t kPrimaryPlane = 1;

  struct Plane {
    std::uint32_t id = 0;
    std::uint32_t fbId = 0, crtcId = 0, srcX = 0, srcY = 0, srcW = 0, srcH = 0;
    std::uint32_t crtcX = 0, crtcY = 0, crtcW = 0, crtcH = 0, zpos = 0;
    std::uint32_t encoding = 0, range = 0, blend = 0;
    std::vector<std::pair<std::string, std::uint64_t>> encodings, ranges;
    long long premultiplied = -1;
    int encodingValue(int matrix) const {
      const char* want = matrix == 601 ? "601" : matrix == 2020 ? "2020" : "709";
      for (const auto& e : encodings) if (e.first.find(want) != std::string::npos) return static_cast<int>(e.second);
      return -1;
    }
    int rangeValue(bool full) const {
      for (const auto& r : ranges) {
        if (r.first.find(full ? "full" : "limited") != std::string::npos) return static_cast<int>(r.second);
      }
      return -1;
    }
  };
  struct Ui {
    void* bo = nullptr;   // struct gbm_bo*
    std::uint32_t fb = 0, pitch = 0;
    int dmabuf = -1;
    void* image = nullptr;
    GLuint texture_gl = 0;
    SDL_Texture* texture = nullptr;
  };
  struct Atomic {
    std::vector<std::uint32_t> objs, counts, props;
    std::vector<std::uint64_t> values;
    void add(std::uint32_t obj, std::uint32_t prop, std::uint64_t value) {
      if (!prop) return;
      if (objs.empty() || objs.back() != obj) {
        objs.push_back(obj);
        counts.push_back(0);
      }
      ++counts.back();
      props.push_back(prop);
      values.push_back(value);
    }
  };

  bool io(unsigned long request, void* arg) const {
    int r;
    do { r = ioctl(fd_, request, arg); } while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r == 0;
  }

  bool fail(const std::string& why) {
    if (failure_.empty()) {
      failure_ = why;
      SDL_Log("video layer: %s", why.c_str());
    }
    return false;
  }

  bool findCrtc() {
    drm_mode_card_res res {};
    if (!io(DRM_IOCTL_MODE_GETRESOURCES, &res)) return false;
    std::vector<std::uint32_t> crtcs(res.count_crtcs);
    drm_mode_card_res fill {};
    fill.count_crtcs = res.count_crtcs;
    fill.crtc_id_ptr = reinterpret_cast<std::uintptr_t>(crtcs.data());
    if (!io(DRM_IOCTL_MODE_GETRESOURCES, &fill)) return false;
    for (std::size_t i = 0; i < crtcs.size(); ++i) {
      drm_mode_crtc c {};
      c.crtc_id = crtcs[i];
      if (!io(DRM_IOCTL_MODE_GETCRTC, &c)) continue;
      // The one SDL lit: a mode set and a buffer on it.
      if (c.mode_valid && c.fb_id) {
        crtc_ = c.crtc_id;
        crtcIndex_ = static_cast<int>(i);
        modeW_ = c.mode.hdisplay;
        modeH_ = c.mode.vdisplay;
        return modeW_ > 0 && modeH_ > 0;
      }
    }
    return false;
  }

  std::uint32_t propertyId(std::uint32_t obj, std::uint32_t type, const char* want,
                           std::vector<std::pair<std::string, std::uint64_t>>* enums = nullptr,
                           std::uint64_t* current = nullptr) {
    drm_mode_obj_get_properties count {};
    count.obj_id = obj;
    count.obj_type = type;
    if (!io(DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &count)) return 0;
    std::vector<std::uint32_t> ids(count.count_props);
    std::vector<std::uint64_t> values(count.count_props);
    drm_mode_obj_get_properties fill {};
    fill.obj_id = obj;
    fill.obj_type = type;
    fill.count_props = count.count_props;
    fill.props_ptr = reinterpret_cast<std::uintptr_t>(ids.data());
    fill.prop_values_ptr = reinterpret_cast<std::uintptr_t>(values.data());
    if (!io(DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &fill)) return 0;
    for (std::size_t i = 0; i < ids.size(); ++i) {
      drm_mode_get_property p {};
      p.prop_id = ids[i];
      if (!io(DRM_IOCTL_MODE_GETPROPERTY, &p)) continue;
      if (std::strncmp(p.name, want, DRM_PROP_NAME_LEN) != 0) continue;
      if (current) *current = values[i];
      if (enums && p.count_enum_blobs > 0 && (p.flags & (DRM_MODE_PROP_ENUM | DRM_MODE_PROP_BITMASK))) {
        std::vector<drm_mode_property_enum> list(p.count_enum_blobs);
        drm_mode_get_property e {};
        e.prop_id = ids[i];
        e.count_enum_blobs = p.count_enum_blobs;
        e.enum_blob_ptr = reinterpret_cast<std::uintptr_t>(list.data());
        if (io(DRM_IOCTL_MODE_GETPROPERTY, &e)) {
          for (const auto& item : list) enums->emplace_back(item.name, item.value);
        }
      }
      return ids[i];
    }
    return 0;
  }

  bool planeHasFormat(const std::vector<std::uint32_t>& formats, std::uint32_t f) const {
    for (std::uint32_t x : formats) if (x == f) return true;
    return false;
  }

  bool findPlanes() {
    drm_mode_get_plane_res res {};
    if (!io(DRM_IOCTL_MODE_GETPLANERESOURCES, &res)) return false;
    std::vector<std::uint32_t> ids(res.count_planes);
    drm_mode_get_plane_res fill {};
    fill.count_planes = res.count_planes;
    fill.plane_id_ptr = reinterpret_cast<std::uintptr_t>(ids.data());
    if (!io(DRM_IOCTL_MODE_GETPLANERESOURCES, &fill)) return false;
    bool haveVideo = false, haveUi = false;
    for (std::uint32_t id : ids) {
      drm_mode_get_plane p {};
      p.plane_id = id;
      if (!io(DRM_IOCTL_MODE_GETPLANE, &p)) continue;
      if (!(p.possible_crtcs & (1u << crtcIndex_))) continue;
      std::vector<std::uint32_t> formats(p.count_format_types);
      drm_mode_get_plane withFormats {};
      withFormats.plane_id = id;
      withFormats.count_format_types = p.count_format_types;
      withFormats.format_type_ptr = reinterpret_cast<std::uintptr_t>(formats.data());
      if (!io(DRM_IOCTL_MODE_GETPLANE, &withFormats)) continue;
      std::uint64_t type = 0;
      if (!propertyId(id, DRM_MODE_OBJECT_PLANE, "type", nullptr, &type)) continue;
      Plane plane;
      if (!describe(id, plane)) continue;
      if (type == kPrimaryPlane && !haveVideo && p.crtc_id == crtc_ && p.fb_id &&
          planeHasFormat(formats, DRM_FORMAT_YUV420) && planeHasFormat(formats, DRM_FORMAT_NV12)) {
        video_ = plane;
        sdlFb_ = p.fb_id;   // SDL's picture now: what hide() puts back
        haveVideo = true;
      } else if (type == kOverlayPlane && !haveUi && !p.fb_id && planeHasFormat(formats, DRM_FORMAT_ARGB8888)) {
        uiPlane_ = plane;
        haveUi = true;
      }
    }
    if (haveVideo) {
      drm_mode_fb_cmd sdl {};
      sdl.fb_id = sdlFb_;
      if (io(DRM_IOCTL_MODE_GETFB, &sdl)) { sdlW_ = static_cast<int>(sdl.width); sdlH_ = static_cast<int>(sdl.height); }
      if (sdlW_ <= 0 || sdlH_ <= 0) { sdlW_ = modeW_; sdlH_ = modeH_; }
    }
    return haveVideo && haveUi;
  }

  bool describe(std::uint32_t id, Plane& p) {
    const std::uint32_t t = DRM_MODE_OBJECT_PLANE;
    p.id = id;
    p.fbId = propertyId(id, t, "FB_ID");
    p.crtcId = propertyId(id, t, "CRTC_ID");
    p.srcX = propertyId(id, t, "SRC_X");
    p.srcY = propertyId(id, t, "SRC_Y");
    p.srcW = propertyId(id, t, "SRC_W");
    p.srcH = propertyId(id, t, "SRC_H");
    p.crtcX = propertyId(id, t, "CRTC_X");
    p.crtcY = propertyId(id, t, "CRTC_Y");
    p.crtcW = propertyId(id, t, "CRTC_W");
    p.crtcH = propertyId(id, t, "CRTC_H");
    p.zpos = propertyId(id, t, "zpos");
    p.encoding = propertyId(id, t, "COLOR_ENCODING", &p.encodings);
    p.range = propertyId(id, t, "COLOR_RANGE", &p.ranges);
    std::vector<std::pair<std::string, std::uint64_t>> blends;
    p.blend = propertyId(id, t, "pixel blend mode", &blends);
    for (const auto& b : blends) if (b.first == "Pre-multiplied") p.premultiplied = static_cast<long long>(b.second);
    return p.fbId && p.crtcId && p.srcX && p.srcY && p.srcW && p.srcH && p.crtcX && p.crtcY && p.crtcW && p.crtcH;
  }

  void setPlane(Atomic& req, const Plane& p, std::uint32_t fb, SDL_Rect src, SDL_Rect dst) {
    req.add(p.id, p.fbId, fb);
    req.add(p.id, p.crtcId, crtc_);
    req.add(p.id, p.srcX, static_cast<std::uint64_t>(src.x) << 16);
    req.add(p.id, p.srcY, static_cast<std::uint64_t>(src.y) << 16);
    req.add(p.id, p.srcW, static_cast<std::uint64_t>(src.w) << 16);
    req.add(p.id, p.srcH, static_cast<std::uint64_t>(src.h) << 16);
    req.add(p.id, p.crtcX, static_cast<std::uint64_t>(static_cast<std::uint32_t>(dst.x)));
    req.add(p.id, p.crtcY, static_cast<std::uint64_t>(static_cast<std::uint32_t>(dst.y)));
    req.add(p.id, p.crtcW, static_cast<std::uint64_t>(dst.w));
    req.add(p.id, p.crtcH, static_cast<std::uint64_t>(dst.h));
  }
  void offPlane(Atomic& req, const Plane& p) {
    req.add(p.id, p.fbId, 0);
    req.add(p.id, p.crtcId, 0);
  }

  bool commit(Atomic& req) {
    drm_mode_atomic a {};
    a.flags = 0;   // blocking: back once it is on screen, which paces the caller
    a.count_objs = static_cast<std::uint32_t>(req.objs.size());
    a.objs_ptr = reinterpret_cast<std::uintptr_t>(req.objs.data());
    a.count_props_ptr = reinterpret_cast<std::uintptr_t>(req.counts.data());
    a.props_ptr = reinterpret_cast<std::uintptr_t>(req.props.data());
    a.prop_values_ptr = reinterpret_cast<std::uintptr_t>(req.values.data());
    return io(DRM_IOCTL_MODE_ATOMIC, &a);
  }

  void clip(SDL_Rect& src, SDL_Rect& dst) const {
    if (dst.w <= 0 || dst.h <= 0 || src.w <= 0 || src.h <= 0) { dst.w = dst.h = 0; return; }
    const double sx = static_cast<double>(src.w) / dst.w, sy = static_cast<double>(src.h) / dst.h;
    if (dst.x < 0) { const int cut = -dst.x; src.x += static_cast<int>(cut * sx); src.w -= static_cast<int>(cut * sx); dst.w -= cut; dst.x = 0; }
    if (dst.y < 0) { const int cut = -dst.y; src.y += static_cast<int>(cut * sy); src.h -= static_cast<int>(cut * sy); dst.h -= cut; dst.y = 0; }
    if (dst.x + dst.w > modeW_) { const int cut = dst.x + dst.w - modeW_; src.w -= static_cast<int>(cut * sx); dst.w -= cut; }
    if (dst.y + dst.h > modeH_) { const int cut = dst.y + dst.h - modeH_; src.h -= static_cast<int>(cut * sy); dst.h -= cut; }
    if (dst.w <= 0 || dst.h <= 0 || src.w <= 0 || src.h <= 0) dst.w = dst.h = 0;
  }

  // The decoder's buffer as a display framebuffer. The GEM handles are let go
  // at once: the framebuffer holds its own reference to the memory.
  std::uint32_t addFrameFb(const AVDRMFrameDescriptor* d, int w, int h) {
    if (d->nb_layers < 1 || d->nb_objects < 1) return 0;
    std::uint32_t handles[AV_DRM_MAX_PLANES] = {};
    for (int o = 0; o < d->nb_objects; ++o) {
      drm_prime_handle ph {};
      ph.fd = d->objects[o].fd;
      if (!io(DRM_IOCTL_PRIME_FD_TO_HANDLE, &ph)) { closeHandles(handles, o); return 0; }
      handles[o] = ph.handle;
    }
    drm_mode_fb_cmd2 cmd {};
    cmd.width = static_cast<std::uint32_t>(w);
    cmd.height = static_cast<std::uint32_t>(h);
    cmd.pixel_format = d->layers[0].format;
    const std::uint64_t modifier = d->objects[0].format_modifier;
    const bool withModifier = modifier != DRM_FORMAT_MOD_INVALID;
    if (withModifier) cmd.flags = DRM_MODE_FB_MODIFIERS;
    for (int i = 0; i < d->layers[0].nb_planes && i < 4; ++i) {
      const AVDRMPlaneDescriptor& pl = d->layers[0].planes[i];
      cmd.handles[i] = handles[pl.object_index];
      cmd.pitches[i] = static_cast<std::uint32_t>(pl.pitch);
      cmd.offsets[i] = static_cast<std::uint32_t>(pl.offset);
      if (withModifier) cmd.modifier[i] = d->objects[pl.object_index].format_modifier;
    }
    const bool ok = io(DRM_IOCTL_MODE_ADDFB2, &cmd);
    closeHandles(handles, d->nb_objects);
    return ok ? cmd.fb_id : 0;
  }
  void closeHandles(const std::uint32_t* handles, int count) {
    for (int i = 0; i < count; ++i) {
      if (!handles[i]) continue;
      bool seen = false;   // two objects of one buffer share a handle: close it once
      for (int j = 0; j < i; ++j) seen = seen || handles[j] == handles[i];
      if (seen) continue;
      drm_gem_close c {};
      c.handle = handles[i];
      io(DRM_IOCTL_GEM_CLOSE, &c);
    }
  }
  void rmFb(std::uint32_t fb) {
    std::uint32_t id = fb;
    io(DRM_IOCTL_MODE_RMFB, &id);
  }

  // ── The top layer's buffers ──
  using CreateImageFn = void* (*)(void*, void*, unsigned int, void*, const SDL_EGLAttrib*);
  using DestroyImageFn = unsigned int (*)(void*, void*);
  using ImageTargetFn = void (*)(GLenum, void*);
  using GenTexturesFn = void (*)(GLsizei, GLuint*);
  using DeleteTexturesFn = void (*)(GLsizei, const GLuint*);
  using BindTextureFn = void (*)(GLenum, GLuint);
  using TexParameteriFn = void (*)(GLenum, GLenum, GLint);
  using GetErrorFn = GLenum (*)();
  using FinishFn = void (*)();

  bool loadGl() {
    createImage_ = reinterpret_cast<CreateImageFn>(SDL_EGL_GetProcAddress("eglCreateImage"));
    destroyImage_ = reinterpret_cast<DestroyImageFn>(SDL_EGL_GetProcAddress("eglDestroyImage"));
    imageTarget_ = reinterpret_cast<ImageTargetFn>(SDL_GL_GetProcAddress("glEGLImageTargetTexture2DOES"));
    genTextures_ = reinterpret_cast<GenTexturesFn>(SDL_GL_GetProcAddress("glGenTextures"));
    deleteTextures_ = reinterpret_cast<DeleteTexturesFn>(SDL_GL_GetProcAddress("glDeleteTextures"));
    bindTexture_ = reinterpret_cast<BindTextureFn>(SDL_GL_GetProcAddress("glBindTexture"));
    texParameteri_ = reinterpret_cast<TexParameteriFn>(SDL_GL_GetProcAddress("glTexParameteri"));
    getError_ = reinterpret_cast<GetErrorFn>(SDL_GL_GetProcAddress("glGetError"));
    glFinish_ = reinterpret_cast<FinishFn>(SDL_GL_GetProcAddress("glFinish"));
    display_ = SDL_EGL_GetCurrentDisplay();
    if (!display_) {
      using CurrentDisplay = void* (*)();
      auto current = reinterpret_cast<CurrentDisplay>(SDL_EGL_GetProcAddress("eglGetCurrentDisplay"));
      display_ = current ? current() : nullptr;
    }
    return display_ && createImage_ && destroyImage_ && imageTarget_ && genTextures_ && deleteTextures_ &&
           bindTexture_ && texParameteri_ && getError_ && glFinish_;
  }

  bool makeUi(Ui& ui) {
    constexpr std::uint32_t kScanout = 1u << 0, kRendering = 1u << 2;   // GBM_BO_USE_*
    // TILED THE GPU'S OWN WAY. A linear buffer gets a tiled copy of its own the
    // moment GL uses it as a texture, and SDL's drawing went into that copy,
    // never reaching what the display reads (12-17, Pi 3). The VC4 T-tiled
    // layout is the GPU's own and the display scans it out.
    if (gbmCreateModifiers_) {
      const std::uint64_t tiled[] = {DRM_FORMAT_MOD_BROADCOM_VC4_T_TILED};
      ui.bo = gbmCreateModifiers_(gbmDevice_, static_cast<std::uint32_t>(modeW_), static_cast<std::uint32_t>(modeH_),
                                  DRM_FORMAT_ARGB8888, tiled, 1);
    }
    if (!ui.bo) {
      ui.bo = gbmCreate_(gbmDevice_, static_cast<std::uint32_t>(modeW_), static_cast<std::uint32_t>(modeH_),
                         DRM_FORMAT_ARGB8888, kScanout | kRendering);
    }
    if (!ui.bo) return false;
    const std::uint32_t handle = gbmHandle_(ui.bo).u32;   // on SDL's file: GBM's device is made on it
    const std::uint32_t pitch = gbmStride_(ui.bo);
    ui.pitch = pitch;
    const std::uint64_t modifier = gbmModifier_ ? gbmModifier_(ui.bo) : DRM_FORMAT_MOD_INVALID;
    drm_mode_fb_cmd2 cmd {};
    cmd.width = static_cast<std::uint32_t>(modeW_);
    cmd.height = static_cast<std::uint32_t>(modeH_);
    cmd.pixel_format = DRM_FORMAT_ARGB8888;
    cmd.handles[0] = handle;
    cmd.pitches[0] = pitch;
    if (modifier != DRM_FORMAT_MOD_INVALID) {
      cmd.flags = DRM_MODE_FB_MODIFIERS;
      cmd.modifier[0] = modifier;
    }
    if (!io(DRM_IOCTL_MODE_ADDFB2, &cmd)) return false;
    ui.fb = cmd.fb_id;
    ui.dmabuf = gbmFd_(ui.bo);
    if (ui.dmabuf < 0) return false;
    std::vector<SDL_EGLAttrib> attribs = {
      0x3057 /* EGL_WIDTH */, modeW_,
      0x3056 /* EGL_HEIGHT */, modeH_,
      0x3271 /* EGL_LINUX_DRM_FOURCC_EXT */, static_cast<SDL_EGLAttrib>(DRM_FORMAT_ARGB8888),
      0x3272 /* EGL_DMA_BUF_PLANE0_FD_EXT */, ui.dmabuf,
      0x3273 /* EGL_DMA_BUF_PLANE0_OFFSET_EXT */, 0,
      0x3274 /* EGL_DMA_BUF_PLANE0_PITCH_EXT */, static_cast<SDL_EGLAttrib>(pitch),
    };
    if (modifier != DRM_FORMAT_MOD_INVALID && eglModifiers_) {
      attribs.insert(attribs.end(), {0x3443 /* EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT */,
                                     static_cast<SDL_EGLAttrib>(modifier & 0xffffffffu),
                                     0x3444 /* EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT */,
                                     static_cast<SDL_EGLAttrib>(modifier >> 32)});
    }
    attribs.push_back(0x3038 /* EGL_NONE */);
    ui.image = createImage_(display_, nullptr, 0x3270 /* EGL_LINUX_DMA_BUF_EXT */, nullptr, attribs.data());
    if (!ui.image) return false;
    SDL_FlushRenderer(renderer_);
    genTextures_(1, &ui.texture_gl);
    bindTexture_(GL_TEXTURE_2D, ui.texture_gl);
    texParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    texParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    texParameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    texParameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    imageTarget_(GL_TEXTURE_2D, ui.image);
    const bool ok = getError_() == GL_NO_ERROR;
    bindTexture_(GL_TEXTURE_2D, 0);
    if (!ok) return false;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_ARGB8888);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, modeW_);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, modeH_);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER, ui.texture_gl);
    ui.texture = SDL_CreateTextureWithProperties(renderer_, props);
    SDL_DestroyProperties(props);
    if (!ui.texture) return false;
    // SDL gives a texture it is handed fresh storage (glTexImage2D) even so,
    // which cuts it loose from the buffer: everything drawn then went into
    // memory the display never reads (12-17). Attaching the buffer again
    // afterwards puts it back under the same texture, and so under SDL's
    // framebuffer, which refers to the texture, not to its storage.
    SDL_FlushRenderer(renderer_);
    bindTexture_(GL_TEXTURE_2D, ui.texture_gl);
    imageTarget_(GL_TEXTURE_2D, ui.image);
    const bool attached = getError_() == GL_NO_ERROR;
    bindTexture_(GL_TEXTURE_2D, 0);
    return attached;
  }

  void freeUi(Ui& ui) {
    if (ui.texture) SDL_DestroyTexture(ui.texture);   // SDL never deletes a GL texture it was handed
    if (ui.texture_gl && deleteTextures_) deleteTextures_(1, &ui.texture_gl);
    if (ui.image && destroyImage_ && display_) destroyImage_(display_, ui.image);
    if (ui.dmabuf >= 0) ::close(ui.dmabuf);
    if (ui.fb && fd_ >= 0) rmFb(ui.fb);
    if (ui.bo && gbmDestroy_) gbmDestroy_(ui.bo);   // GBM owns the handle
    ui = Ui {};
  }

  // WHAT IS DRAWN MUST BE IN THE MEMORY THE DISPLAY READS, THE RIGHT WAY UP.
  // A 32x32 block at the top-left is drawn into each buffer and the buffer's
  // own memory read (mmap of its dmabuf; gbm_bo_map did not return what GL
  // had written, 12-17). Whatever the layout -- linear, or the GPU's 32x32
  // tiles -- the top-left block lies within the first 32 rows' worth of bytes,
  // and an upside-down layer would put it in the last 32. Nothing found there:
  // the caller draws as before.
  bool drawingReachesDisplay() {
    for (int i = 0; i < 2; ++i) {
      SDL_SetRenderTarget(renderer_, ui_[i].texture);
      SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
      SDL_RenderClear(renderer_);
      SDL_SetRenderDrawColor(renderer_, 255, 255, 255, 255);
      const SDL_FRect block {0, 0, 32, 32};
      SDL_RenderFillRect(renderer_, &block);
      SDL_SetRenderTarget(renderer_, nullptr);
      SDL_FlushRenderer(renderer_);
      glFinish_();
      const std::size_t band = static_cast<std::size_t>(ui_[i].pitch) * 32;
      const std::size_t size = static_cast<std::size_t>(ui_[i].pitch) * static_cast<std::size_t>(modeH_);
      void* m = mmap(nullptr, size, PROT_READ, MAP_SHARED, ui_[i].dmabuf, 0);
      std::size_t top = 0, rest = 0;
      if (m != MAP_FAILED) {
        // Only the first and the last 32 rows: this memory is uncached, and
        // reading all 8 MB of a 1080p buffer twice cost seconds of CPU.
        const auto* bytes = static_cast<const std::uint8_t*>(m);
        for (std::size_t k = 0; k < band; ++k) top += bytes[k] != 0;
        for (std::size_t k = size - band; k < size; ++k) rest += bytes[k] != 0;
        munmap(m, size);
      }
      SDL_SetRenderTarget(renderer_, ui_[i].texture);
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
      SDL_RenderClear(renderer_);
      SDL_SetRenderTarget(renderer_, nullptr);
      SDL_FlushRenderer(renderer_);
      glFinish_();
      if (m == MAP_FAILED) return true;   // cannot look: trust the raw-GL measurement
      if (top < 32 * 32 * 4 || rest > 0) {
        SDL_Log("video layer: drawing check found %zu bytes in the top band, %zu elsewhere", top, rest);
        return false;
      }
    }
    return true;
  }

  // ── libgbm, by hand: only these, declared as gbm.h has them ──
  union GbmHandle { void* ptr; std::int32_t s32; std::uint32_t u32; std::int64_t s64; std::uint64_t u64; };
  using GbmCreateFn = void* (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t);
  using GbmCreateModifiersFn = void* (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, const std::uint64_t*,
                                         unsigned int);
  using GbmDestroyFn = void (*)(void*);
  using GbmHandleFn = GbmHandle (*)(void*);
  using GbmStrideFn = std::uint32_t (*)(void*);
  using GbmModifierFn = std::uint64_t (*)(void*);
  using GbmFdFn = int (*)(void*);
  using GbmMapFn = void* (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                             std::uint32_t*, void**);
  using GbmUnmapFn = void (*)(void*, void*);
  bool loadGbm() {
    if (!gbmLib_) gbmLib_ = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!gbmLib_) return false;
    gbmCreate_ = reinterpret_cast<GbmCreateFn>(dlsym(gbmLib_, "gbm_bo_create"));
    gbmCreateModifiers_ = reinterpret_cast<GbmCreateModifiersFn>(dlsym(gbmLib_, "gbm_bo_create_with_modifiers"));
    gbmDestroy_ = reinterpret_cast<GbmDestroyFn>(dlsym(gbmLib_, "gbm_bo_destroy"));
    gbmHandle_ = reinterpret_cast<GbmHandleFn>(dlsym(gbmLib_, "gbm_bo_get_handle"));
    gbmStride_ = reinterpret_cast<GbmStrideFn>(dlsym(gbmLib_, "gbm_bo_get_stride"));
    gbmModifier_ = reinterpret_cast<GbmModifierFn>(dlsym(gbmLib_, "gbm_bo_get_modifier"));
    gbmFd_ = reinterpret_cast<GbmFdFn>(dlsym(gbmLib_, "gbm_bo_get_fd"));
    gbmMap_ = reinterpret_cast<GbmMapFn>(dlsym(gbmLib_, "gbm_bo_map"));
    gbmUnmap_ = reinterpret_cast<GbmUnmapFn>(dlsym(gbmLib_, "gbm_bo_unmap"));
    using QueryString = const char* (*)(void*, int);
    auto query = reinterpret_cast<QueryString>(SDL_EGL_GetProcAddress("eglQueryString"));
    const char* ext = query ? query(display_, 0x3055 /* EGL_EXTENSIONS */) : nullptr;
    eglModifiers_ = ext && SDL_strstr(ext, "EGL_EXT_image_dma_buf_import_modifiers");
    return gbmCreate_ && gbmDestroy_ && gbmHandle_ && gbmStride_ && gbmFd_;
  }

  int fd_ = -1;
  SDL_Renderer* renderer_ = nullptr;
  std::uint32_t crtc_ = 0;
  int crtcIndex_ = 0;
  int modeW_ = 0, modeH_ = 0;
  Plane video_, uiPlane_;
  Ui ui_[2];
  int uiShown_ = -1;   // the buffer on screen
  int uiDrawn_ = -1;   // drawn since, not yet shown
  std::uint32_t videoFb_ = 0;
  std::uint32_t sdlFb_ = 0;   // SDL's buffer on the primary layer when we took it
  int sdlW_ = 0, sdlH_ = 0;
  std::shared_ptr<void> videoRef_;
  bool open_ = false;
  bool shown_ = false;
  std::string failure_;
  void* display_ = nullptr;
  void* gbmDevice_ = nullptr;   // SDL's
  void* gbmLib_ = nullptr;      // kept open for the process, as SDL keeps its own
  bool eglModifiers_ = false;
  GbmCreateFn gbmCreate_ = nullptr;
  GbmCreateModifiersFn gbmCreateModifiers_ = nullptr;
  GbmDestroyFn gbmDestroy_ = nullptr;
  GbmHandleFn gbmHandle_ = nullptr;
  GbmStrideFn gbmStride_ = nullptr;
  GbmModifierFn gbmModifier_ = nullptr;
  GbmFdFn gbmFd_ = nullptr;
  GbmMapFn gbmMap_ = nullptr;
  GbmUnmapFn gbmUnmap_ = nullptr;
  CreateImageFn createImage_ = nullptr;
  DestroyImageFn destroyImage_ = nullptr;
  ImageTargetFn imageTarget_ = nullptr;
  GenTexturesFn genTextures_ = nullptr;
  DeleteTexturesFn deleteTextures_ = nullptr;
  BindTextureFn bindTexture_ = nullptr;
  TexParameteriFn texParameteri_ = nullptr;
  GetErrorFn getError_ = nullptr;
  FinishFn glFinish_ = nullptr;
};

}  // namespace deckboy::engine

#endif
