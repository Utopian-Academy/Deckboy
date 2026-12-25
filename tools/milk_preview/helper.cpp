// SPDX-License-Identifier: GPL-3.0-or-later
// Deckboy experimental preview-only helper. Linux GLES/EGL prototype, not linked
// into the show engine; no automatic preset advance or external texture bundle.
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <projectM-4/projectM.h>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <filesystem>
#include <algorithm>

namespace {
constexpr unsigned W=320, H=180, MaxFrames=1600, MaxPresetBytes=256*1024;
struct Context {
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    projectm_handle project=nullptr;
    ~Context() {
        if(project) projectm_destroy(project);
        if(display!=EGL_NO_DISPLAY) {
            eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(context!=EGL_NO_CONTEXT) eglDestroyContext(display,context);
            if(surface!=EGL_NO_SURFACE) eglDestroySurface(display,surface);
            eglTerminate(display);
        }
    }
    bool init() {
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(display==EGL_NO_DISPLAY || !eglInitialize(display,nullptr,nullptr) || !eglBindAPI(EGL_OPENGL_ES_API)) return false;
        const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,
          EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
        EGLConfig config{}; EGLint n=0;
        if(!eglChooseConfig(display,attrs,&config,1,&n) || n!=1) return false;
        const EGLint size[]={EGL_WIDTH,W,EGL_HEIGHT,H,EGL_NONE};
        const EGLint vers[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        surface=eglCreatePbufferSurface(display,config,size);
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,vers);
        if(surface==EGL_NO_SURFACE || context==EGL_NO_CONTEXT || !eglMakeCurrent(display,surface,surface,context)) return false;
        project=projectm_create();
        if(!project) return false;
        projectm_set_window_size(project,W,H);
        projectm_set_fps(project,30);
        projectm_set_preset_locked(project,true);
        projectm_set_texture_search_paths(project,nullptr,0);
        return true;
    }
};
bool readWord(std::uint32_t& word) {
    std::array<unsigned char,4> b{};
    if(!std::cin.read(reinterpret_cast<char*>(b.data()),b.size())) return false;
    word=std::uint32_t(b[0]) | std::uint32_t(b[1])<<8 | std::uint32_t(b[2])<<16 | std::uint32_t(b[3])<<24;
    return true;
}
void writeWord(std::uint32_t word) {
    std::array<unsigned char,4> b{static_cast<unsigned char>(word),static_cast<unsigned char>(word>>8),
       static_cast<unsigned char>(word>>16),static_cast<unsigned char>(word>>24)};
    std::cout.write(reinterpret_cast<const char*>(b.data()),b.size());
}
bool readPreset(const std::filesystem::path& path,std::string& out) {
    std::error_code ec;
    if(path.extension()!=".milk" || !std::filesystem::is_regular_file(path,ec) || ec) return false;
    std::ifstream f(path,std::ios::binary);
    if(!f) return false;
    out.resize(MaxPresetBytes+1);
    f.read(out.data(),out.size());
    out.resize(static_cast<std::size_t>(f.gcount()));
    if(f.bad() || out.empty() || out.size()>MaxPresetBytes || out.find('\0')!=std::string::npos) return false;
    // Scope is standard source text, not MilkDrop3 double/binary containers.
    const auto pos=out.find("[preset00]");
    return pos!=std::string::npos && (pos==0 || out[pos-1]=='\n');
}
void failed(const char*,const char* msg,void* state) {
    *static_cast<bool*>(state)=true;
    std::cerr<<"preset load failed: "<<(msg?msg:"unknown")<<'\n';
}
}
int main(int argc,char** argv) {
    if(argc!=2) { std::cerr<<"Usage: milk-preview-helper local.milk (preview only)\n"; return 2; }
    std::string preset;
    if(!readPreset(argv[1],preset)) { std::cerr<<"Unsupported or malformed local .milk preset\n"; return 2; }
    bool loadFailed=false;
    Context ctx;
    if(!ctx.init()) { std::cerr<<"projectM/GL unavailable\n"; return 3; }
    projectm_set_preset_switch_failed_event_callback(ctx.project,failed,&loadFailed);
    projectm_load_preset_data(ctx.project,preset.c_str(),false);
    if(loadFailed) return 4;
    // No external preset collection, no program output, no caller-driven size.
    std::cout.write("DBM1",4); std::cout.flush();
    std::array<float,MaxFrames*2> audio{};
    std::array<unsigned char,W*H*4> pixels{};
    std::uint32_t seq=0, count=0;
    while(readWord(count)) {
        if(count==0) return 0;
        if(count>MaxFrames) return 5;
        for(unsigned i=0;i<count*2;++i) {
            std::uint32_t bits=0; if(!readWord(bits)) return 5;
            const float v=std::bit_cast<float>(bits);
            if(!std::isfinite(v) || std::abs(v)>1.0f) return 5;
            audio[i]=v;
        }
        const unsigned maxPcm=projectm_pcm_get_max_samples();
        if(maxPcm==0) return 5;
        for(unsigned at=0;at<count;) {
            const unsigned n=std::min(maxPcm,count-at);
            projectm_pcm_add_float(ctx.project,audio.data()+2*at,n,PROJECTM_STEREO);
            at+=n;
        }
        projectm_opengl_render_frame(ctx.project);
        if(loadFailed) return 4;
        glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        if(glGetError()!=GL_NO_ERROR) { std::cerr<<"GL preview error\n"; return 6; }
        writeWord(++seq);
        std::cout.write(reinterpret_cast<const char*>(pixels.data()),pixels.size());
        std::cout.flush();
        if(!std::cout) return 7;
    }
    return std::cin.eof() && std::cin.gcount()==0 ? 0 : 5;
}
